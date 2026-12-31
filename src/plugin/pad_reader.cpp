#include "plugin/pad_reader.hpp"

#include <algorithm>
#include <atomic>
#include <thread>

#include "core/pad.hpp"
#include "core/phone_use.hpp"
#include "core/realism.hpp"
#include "core/shift_input.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

PadSource g_source;
constexpr std::uint32_t kHandbrake = button::kA;  // in the game's own controls

// Set by pad_reader_setup.
std::atomic<std::uint32_t> g_watched{0};  // shift up | shift down | clutch | hands-off | gauge toggle | menus
std::atomic<std::uint32_t> g_listened{0};
std::atomic<bool> g_pad_shifts{false};  // the pad shifts and has the clutch
ShiftKeys g_shift_keys;                 // what g_shift goes by; under g_busy

ShiftInput g_shift{ShiftKeys{}};
PhoneKeys g_phone_keys;
std::atomic<std::uint32_t> g_out{0};  // watched buttons as the game last got them
// Whoever holds this runs ShiftInput; a second reader (VISE's Luau pad reader)
// arriving at the same moment never waits: it gets the last answer.
std::atomic_flag g_busy = ATOMIC_FLAG_INIT;

}  // namespace

ShiftContext shift_context(bool driving, std::uint64_t now) {
    const SharedState& s = shared();
    if (s.in_plane.load(kRelaxed)) return {true, false, true, false, s.buttons_taken(now), false, false, true};
    const bool shifts = s.lever() || (car_config().auto_temp_manual && !s.manual.load(kRelaxed));
    return {driving, s.in_car(now), shifts, s.gauge_ready.load(kRelaxed), s.buttons_taken(now),
            s.by_hand() && !s.armed.load(kRelaxed), s.by_hand() && s.has_truck_range(car_config())};
}

PadSource& pad_source() { return g_source; }
std::uint32_t pad_watched() { return g_watched.load(kRelaxed); }
std::uint32_t pad_listened() { return g_listened.load(kRelaxed); }

void pad_reader_setup() {
    // input = keyboard: the keys shift and show/hide the gauge (input_keyboard);
    // every pad button is the game's. Hands-off is only watched so the game's
    // hold-DOWN view still shows the gauge prompt (its glyph is the pad's
    // gauge_toggle button, not the key).
    const Config& c = config();
    const bool pad = uses_pad(c.input);
    const std::uint32_t up = pad ? c.shift_up : 0, down = pad ? c.shift_down : 0;
    const std::uint32_t clutch = pad && c.use_clutch ? c.clutch : 0;
    const std::uint32_t gauge = pad ? c.gauge_toggle : 0;
    const bool gauge_elsewhere = !pad && c.keys.gauge != 0;
    const bool trucks = clutch != 0 && c.truck_range_splitter != TruckMode::Off;
    // The game's in-car wheels and menus: open while LB or DPAD LEFT is held. Also with LB for the clutch:
    // it is that only while driving by hand.
    const std::uint32_t menus = pad ? (button::kLB | button::kLeft) & ~(up | down | c.hands_off | gauge) : 0;
    const std::uint32_t mode = !pad || c.hands_off == 0 || c.hands_off_mode_switch == HandsOffSwitch::Off ? 0
                               : (c.hands_off_mode_switch == HandsOffSwitch::A ? button::kA : button::kRS) & ~(c.hands_off | gauge);
    const ShiftKeys keys{up, down, clutch, c.hands_off, gauge, gauge_elsewhere, menus,
                         {trucks ? c.truck_range : 0, trucks ? c.truck_split : 0}, mode};
    // Held for moments only, by a reading of the pad.
    while (g_busy.test_and_set(std::memory_order_acquire)) std::this_thread::yield();
    if (!(keys == g_shift_keys)) {
        g_shift_keys = keys;
        g_shift = ShiftInput(keys);
    }
    const std::uint32_t watched = up | down | clutch | c.hands_off | gauge | menus | keys.trucks[0] | keys.trucks[1] | mode;
    g_watched.store(watched, kRelaxed);
    g_listened.store((PhoneKeys::kButtons | kHandbrake) & ~watched, kRelaxed);
    g_pad_shifts.store(pad, kRelaxed);
    if (!pad) shared().hold_clutch(shared().pad_clutch, false);
    g_busy.clear(std::memory_order_release);
}

std::uint32_t pad_buttons(std::uint32_t raw, std::uint64_t now) {
    if (g_busy.test_and_set(std::memory_order_acquire)) return g_out.load(kRelaxed);
    SharedState& s = shared();
    const bool driving = s.driving(now);
    s.pad_handbrake.store((raw & kHandbrake) != 0, kRelaxed);
    // First of all: D-pad up with the clutch held doesn't open the phone.
    const TruckButtons trucks = g_shift.take_trucks(raw, shift_context(driving, now));
    raw &= ~trucks.taken;
    if (trucks.range) s.switch_range();
    if (trucks.split) s.switch_split();
    s.phone_keys.store(g_phone_keys.update(raw, driving, now), kRelaxed);
    s.phone_opened_ms.store(g_phone_keys.opened(), kRelaxed);
    const ShiftContext ctx = shift_context(driving, now);
    const ShiftOutput o = g_shift.update(raw, now, ctx);
    s.take(o.toggled, o.shift);
    if (o.gauge_toggled) s.gauge_on.store(!s.gauge_on.load(kRelaxed), kRelaxed);
    s.gauge_prompt.store(o.gauge_prompt, kRelaxed);
    if (g_pad_shifts.load(kRelaxed)) s.hold_clutch(s.pad_clutch, o.clutch);
    g_out.store(o.buttons, kRelaxed);
    g_busy.clear(std::memory_order_release);
    return o.buttons;
}

TriggersOut pad_triggers(float lt, float rt, std::uint64_t now) {
    SharedState& s = shared();
    const Config& c = car_config();
    TriggersOut o{lt, rt};
    float creep = 0.0f, nudge = 0.0f;
    if (s.lever()) {
        const bool at_controls = s.at_controls(now);
        const bool reverse = s.reverse_held.load(kRelaxed);
        const bool reverse_gear = c.reverse_gear || s.selecting();
        if (reverse_gear) {
            if (!at_controls) {
                if (s.getting_in(now)) o.lt = 0.0f;
            } else {
                o = map_triggers({lt, rt, reverse, s.stopped(now) || s.brake_hold.load(kRelaxed), s.rolling_now(now),
                                  s.no_drive()});
            }
        }
        const bool shop = recent(s.shop_ms.load(kRelaxed), now, 500);
        const bool on_keys = s.key_throttle.load() > 0.0f || s.key_brake.load() > 0.0f;  // the pad only lies there
        const bool idles = at_controls && !on_keys && !s.handbrake() && s.driving(now) && !shop && !s.engine_off.load(kRelaxed) &&
                           !s.screen_hidden.load(kRelaxed) && recent(s.road_speed_ms.load(kRelaxed), now, 500);
        if (idles && c.idle_creep) {
            creep = creep_throttle(s.gear.load(kRelaxed), s.clutch.load(kRelaxed), lt, s.road_speed.load(), c.creep_strength,
                                   c.stall_engine ? s.idle_speed.load() : 0.0f);
            o = add_creep(o, reverse, creep);
        }
        if (idles && reverse_gear && !s.menu_open(now)) {
            nudge = idle_nudge(reverse, s.clutch.load(kRelaxed), lt, rt, s.stopped(now) || s.brake_hold.load(kRelaxed),
                               s.rolling_now(now), s.on_slope.load(kRelaxed));
            if (nudge > creep) o = add_creep(o, reverse, nudge);
            else nudge = 0.0f;
        }
    }
    s.creep.store(creep);
    s.nudge.store(nudge);
    if (s.in_plane.load(kRelaxed)) o.rt = std::max(o.rt, s.plane_gas.load());
    s.game_lt.store(o.lt);
    s.game_rt.store(o.rt);
    return o;
}

}  // namespace mt::plugin
