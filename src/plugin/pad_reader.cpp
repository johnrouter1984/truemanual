#include "plugin/pad_reader.hpp"

#include <atomic>

#include "core/pad.hpp"
#include "core/phone_use.hpp"
#include "core/realism.hpp"
#include "core/shift_input.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

PadSource g_source;

// Set by pad_reader_setup, constant after.
std::uint32_t g_watched = 0;  // shift up | shift down | clutch | hands-off | gauge toggle | menus
std::uint32_t g_listened = 0;
bool g_pad_shifts = false;  // the pad shifts and has the clutch

ShiftInput g_shift{ShiftKeys{}};
PhoneKeys g_phone_keys;
std::atomic<std::uint32_t> g_out{0};  // watched buttons as the game last got them
// Whoever holds this runs ShiftInput; a second reader (VISE's Luau pad reader)
// arriving at the same moment never waits: it gets the last answer.
std::atomic_flag g_busy = ATOMIC_FLAG_INIT;

}  // namespace

PadSource& pad_source() { return g_source; }
std::uint32_t pad_watched() { return g_watched; }
std::uint32_t pad_listened() { return g_listened; }

void pad_reader_setup() {
    // input = keyboard: the keys shift and show/hide the gauge (input_keyboard);
    // every pad button is the game's. Hands-off is only watched so the game's
    // hold-DOWN view still shows the gauge prompt (its glyph is the pad's
    // gauge_toggle button, not the key).
    const Config& c = config();
    g_pad_shifts = uses_pad(c.input);
    const std::uint32_t up = g_pad_shifts ? c.shift_up : 0, down = g_pad_shifts ? c.shift_down : 0;
    const std::uint32_t clutch = g_pad_shifts ? c.clutch : 0;
    const std::uint32_t gauge = g_pad_shifts ? c.gauge_toggle : 0;
    const bool gauge_elsewhere = !g_pad_shifts && c.keys.gauge != 0;
    // The game's in-car wheels and menus: open while LB or DPAD LEFT is held.
    const std::uint32_t menus = g_pad_shifts ? (button::kLB | button::kLeft) & ~(up | down | clutch | c.hands_off | gauge) : 0;
    g_shift = ShiftInput(ShiftKeys{up, down, clutch, c.hands_off, gauge, gauge_elsewhere, menus});
    g_watched = up | down | clutch | c.hands_off | gauge | menus;
    g_listened = PhoneKeys::kButtons & ~g_watched;
}

std::uint32_t pad_buttons(std::uint32_t raw, std::uint64_t now) {
    if (g_busy.test_and_set(std::memory_order_acquire)) return g_out.load(kRelaxed);
    SharedState& s = shared();
    const bool driving = s.driving(now);
    s.phone_keys.store(g_phone_keys.update(raw, driving, now), kRelaxed);
    s.phone_opened_ms.store(g_phone_keys.opened(), kRelaxed);
    const ShiftContext ctx{driving, is_in_car(s.vehicle(), driving), s.manual.load(kRelaxed),
                           s.gauge_ready.load(kRelaxed), s.buttons_taken(now)};
    const ShiftOutput o = g_shift.update(raw, now, ctx);
    if (o.toggled) s.toggle();
    if (o.gauge_toggled) s.gauge_on.store(!s.gauge_on.load(kRelaxed), kRelaxed);
    s.gauge_prompt.store(o.gauge_prompt, kRelaxed);
    if (o.shift != 0) s.pending.fetch_add(o.shift, kRelaxed);
    if (g_pad_shifts) s.hold_clutch(s.pad_clutch, o.clutch);
    g_out.store(o.buttons, kRelaxed);
    g_busy.clear(std::memory_order_release);
    return o.buttons;
}

TriggersOut pad_triggers(float lt, float rt, std::uint64_t now) {
    SharedState& s = shared();
    const Config& c = config();
    TriggersOut o{lt, rt};
    float creep = 0.0f;
    if (s.manual.load(kRelaxed)) {
        const bool at_controls = s.at_controls(now);
        const bool reverse = s.reverse_held.load(kRelaxed);
        if (c.reverse_gear) {
            if (!at_controls) {
                if (s.getting_in(now)) o.lt = 0.0f;
            } else {
                o = map_triggers({lt, rt, reverse, s.stopped(now) || s.brake_hold.load(kRelaxed), s.rolling_now(now)});
            }
        }
        const bool shop = recent(s.shop_ms.load(kRelaxed), now, 500);
        if (c.idle_creep && at_controls && s.driving(now) && !shop && !s.stalled.load(kRelaxed) &&
            !s.screen_hidden.load(kRelaxed) && recent(s.road_speed_ms.load(kRelaxed), now, 500)) {
            creep = creep_throttle(s.gear.load(kRelaxed), s.clutch.load(kRelaxed), lt, s.road_speed.load(), c.creep_strength);
            o = add_creep(o, reverse, creep);
        }
    }
    s.creep.store(creep);
    s.game_lt.store(o.lt);
    s.game_rt.store(o.rt);
    return o;
}

}  // namespace mt::plugin
