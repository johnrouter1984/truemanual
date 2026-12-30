#include "plugin/gearbox_hook.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

#include <vise.hpp>

#include "core/auto_gears.hpp"
#include "core/drive_cut.hpp"
#include "core/drivetrain_assist.hpp"
#include "core/electric.hpp"
#include "core/game_facts.hpp"
#include "core/gear_memory.hpp"
#include "core/gear_logic.hpp"
#include "core/grind_sound.hpp"
#include "core/hud.hpp"
#include "core/player_detect.hpp"
#include "core/player_gearbox.hpp"
#include "core/realism.hpp"
#include "core/rpm_match.hpp"
#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

namespace gb = game::gearbox;
constexpr auto kRelaxed = std::memory_order_relaxed;

// The gearbox update's full signature, read from its only caller (the
// drivetrain update, call at RVA 0x5198b80 through the wrapper at 0x51998f0,
// which tail-jumps here). That caller ignores rax and xmm0, so: void.
// Meanings of a6..a14: docs/facts/gearbox-update.md.
using GearboxUpdateFn = void(void* gearbox, float throttle, float idle, float top, float speed, std::uint8_t a6,
                             float a7, float a8, float a9, float a10, float a11, float a12, float a13, float a14);

GearboxUpdateFn* g_original = nullptr;
vise_handle_t g_hook{};
vise_handle_t g_tick{};

constexpr std::int32_t kMaxGears = 16;  // ratio table entries we read at most

// Finding the player's car. PlayerDetect is single-threaded: whoever holds the
// flag observes; an update on another thread at that moment never waits and
// just compares against the player found so far.
PlayerDetect g_detect;
std::atomic_flag g_detect_busy = ATOMIC_FLAG_INIT;

// The same by the engine speed the game gives for the player's car: this one is certain.
RpmMatch g_rpm;
std::atomic_flag g_rpm_busy = ATOMIC_FLAG_INIT;
std::atomic<std::uintptr_t> g_rpm_player{0};  // for the log and a busy step

// The clutch: the drive state it replaced after the player's last update, put
// back at that gearbox's next entry so the gearbox's own logic never sees ours.
DriveSaves g_saved;

// The player's gearbox as last updated, for the log (relaxed: a line may mix two steps).
struct Reading {
    std::atomic<std::int32_t> engaged{}, wanted{}, count{}, highest{}, lowest{}, drive{};
    AtomicFloat throttle, top, speed;
} g_reading;

// Undoes the game's own changes of direction. One player, one update at a time;
// the flag is only for the moment the player changes. A busy step is skipped.
SideKeeper g_side;
StuckDrive g_stuck;
IdleSpeed g_idle_speed;
FreeRevs g_free_revs;
std::uint32_t g_side_seat = 0;  // seat_changes when g_side last looked
std::atomic_flag g_side_busy = ATOMIC_FLAG_INIT;

// The gears cars were left in. Like g_side: one player, one update at a time.
GearMemory g_memory;
std::atomic_flag g_memory_busy = ATOMIC_FLAG_INIT;

// The optional features of the player's car. Like g_side: one player, one update at a time.
struct Extras {
    std::uintptr_t key = 0;
    std::uint64_t last = 0;
    LaunchController launch;
    RevLimiter limiter;
    ClutchBiteState bite;
    FastShift fast;
    RedlineHold redline;
    AutoTempManual brief;
    std::uint64_t shift_from = 0;  // when the shift under way began, 0 = none
} g_extras;
std::atomic_flag g_extras_busy = ATOMIC_FLAG_INIT;

// The slipping clutch, and the trucks' final drives, to put back.
Slip g_slip;
std::atomic<std::uintptr_t> g_slip_key{0};  // whose, 0 = none: the other cars needn't look
std::atomic<bool> g_slipping{false};
FinalDrives g_finals;
std::atomic<bool> g_finals_any{false};
std::atomic_flag g_back_busy = ATOMIC_FLAG_INIT;

// Which threads run the update (a fact for the docs, logged once each).
std::array<std::atomic<std::uint32_t>, 4> g_threads{};

template <typename T>
T field(const void* base, std::uint32_t off) {
    return *reinterpret_cast<const T*>(static_cast<const std::uint8_t*>(base) + off);
}
template <typename T>
void set_field(void* base, std::uint32_t off, T v) {
    *reinterpret_cast<T*>(static_cast<std::uint8_t*>(base) + off) = v;
}

bool pointer_ok(std::uintptr_t at) { return at >= 0x10000 && (at >> 47) == 0 && (at & 7) == 0; }

GearboxView view_of(const void* gearbox) {
    return {field<std::int32_t>(gearbox, gb::kEngaged), field<std::int32_t>(gearbox, gb::kWanted),
            field<std::int32_t>(gearbox, gb::kCount),   field<std::int32_t>(gearbox, gb::kHighest),
            field<std::int32_t>(gearbox, gb::kLowest),  field<std::int32_t>(gearbox, gb::kReverse),
            field<std::int32_t>(gearbox, gb::kFirst)};
}

// As the game leaves a finished shift: the clutch in, all the torque to the wheels.
void full_drive(void* gearbox) {
    set_field<float>(gearbox, gb::kClutchNow, 1.0f);
    set_field<float>(gearbox, gb::kClutchTarget, 1.0f);
    set_field<std::int32_t>(gearbox, gb::kDriveState, kFullDrive);
}

// The player's car revving at a standstill with no drive that nothing asked for: free it.
void free_stuck(void* gearbox, std::uintptr_t key, std::uint64_t now) {
    SharedState& s = shared();
    if (g_side_busy.test_and_set(std::memory_order_acquire)) return;
    const bool wants = s.throttle() > 0.3f && s.vehicle() == InVehicle::Yes && s.road_speed.load() < 2.0f &&
                       field<std::int32_t>(gearbox, gb::kEngaged) == field<std::int32_t>(gearbox, gb::kWanted) &&
                       !s.clutch.load(kRelaxed) && !s.neutral_held.load(kRelaxed) && !s.brake_hold.load(kRelaxed) &&
                       !s.launch_staged.load(kRelaxed);
    const bool stuck = g_stuck.check(key, wants, field<std::int32_t>(gearbox, gb::kDriveState), now);
    g_side_busy.clear(std::memory_order_release);
    if (!stuck) return;
    full_drive(gearbox);
    s.freed.fetch_add(1, kRelaxed);
}

// Which car the gearbox is in, 0 = unknown. Read between two looks, as the player may change cars.
std::uint64_t car_of(std::uintptr_t key, std::uint64_t now) {
    const SharedState& s = shared();
    if (s.own_gearbox_now(now) != key) return 0;
    const std::uint64_t car = s.own_car.load(std::memory_order_acquire);
    return s.own_gearbox.load(std::memory_order_acquire) == key ? car : 0;
}

// The gear the car was left in. False: busy just now.
bool recall_gear(void* gearbox, std::uintptr_t key, std::optional<std::int32_t>& gear) {
    if (g_memory_busy.test_and_set(std::memory_order_acquire)) return false;
    gear = g_memory.recall(key, field<std::uintptr_t>(gearbox, gb::kHandling), car_of(key, now_ms()));
    g_memory_busy.clear(std::memory_order_release);
    return true;
}

// Taking over a car, nothing held yet: the gear it was left in, never a reverse the game put in.
void start_in(void* gearbox, std::uintptr_t key, const GearboxView& b) {
    SharedState& s = shared();
    if (s.adopt_gear.exchange(false, kRelaxed)) return;
    if (std::optional<std::int32_t> left_in; recall_gear(gearbox, key, left_in)) s.held.store(starting_gear(b, left_in), kRelaxed);
}

void remember_gear(void* gearbox, std::uintptr_t key, std::int32_t gear) {
    if (g_memory_busy.test_and_set(std::memory_order_acquire)) return;
    g_memory.remember(key, field<std::uintptr_t>(gearbox, gb::kHandling), gear, car_of(key, now_ms()));
    g_memory_busy.clear(std::memory_order_release);
}

// Driven in the game's own automatic: the gear it was left in before that is no longer so.
void forget_gear(std::uintptr_t key, std::uint64_t now) {
    if (g_memory_busy.test_and_set(std::memory_order_acquire)) return;
    g_memory.forget(key, car_of(key, now));
    g_memory_busy.clear(std::memory_order_release);
}

// Before and after the update: the held gear back in if the game took it out, or crossed over.
void keep_side(void* gearbox, std::uintptr_t key, bool held_reverse, std::int32_t target) {
    if (g_side_busy.test_and_set(std::memory_order_acquire)) return;
    if (const auto seat = shared().seat_changes.load(kRelaxed); seat != g_side_seat) {
        g_side_seat = seat;
        g_side.reset();
    }
    const std::int32_t gear = g_side.check(view_of(gearbox), key, held_reverse, target);
    g_side_busy.clear(std::memory_order_release);
    if (gear < 0) return;
    set_field<std::int32_t>(gearbox, gb::kEngaged, gear);
    set_field<std::int32_t>(gearbox, gb::kWanted, gear);
    // The shift it was in will not finish now, so the drive wouldn't come back by itself.
    if (const auto d = field<std::int32_t>(gearbox, gb::kDriveState); d == kNoDrive || d == kDriveFading) full_drive(gearbox);
    shared().sides_kept.fetch_add(1, kRelaxed);
}

void note_thread() {
    const std::uint32_t id = GetCurrentThreadId();
    for (auto& t : g_threads) {
        std::uint32_t seen = t.load(kRelaxed);
        if (seen == id) return;
        if (seen == 0 && t.compare_exchange_strong(seen, id, kRelaxed)) return;
        if (seen == id) return;
    }
}

void keep(std::uintptr_t key, std::uint64_t now) {
    if (g_detect_busy.test_and_set(std::memory_order_acquire)) return;
    g_detect.keep(key, now);
    g_detect_busy.clear(std::memory_order_release);
}

bool observe(std::uintptr_t key, float throttle, float rt, bool cut, std::uint64_t now) {
    if (g_detect_busy.test_and_set(std::memory_order_acquire)) return shared().player.load(kRelaxed) == key;
    g_detect.seat(shared().vehicle() == InVehicle::Yes, shared().seat_changes.load(kRelaxed));
    const bool player = g_detect.observe(key, throttle, rt, cut, now, shared().pad_lt.load() > kBrakePressed);
    g_detect_busy.clear(std::memory_order_release);
    return player;
}

// Whether the gearbox is the player's by its engine speed; Unknown: it can't tell yet.
enum class Match { Unknown, Yes, No };
Match match_rpm(std::uintptr_t key, float speed, std::uint64_t now) {
    const SharedState& s = shared();
    if (s.vehicle() != InVehicle::Yes || !recent(s.car_rpm_ms.load(kRelaxed), now, 1000)) {
        g_rpm_player.store(0, kRelaxed);
        return Match::Unknown;
    }
    std::uintptr_t player = g_rpm_player.load(kRelaxed);
    bool out = false;
    if (!g_rpm_busy.test_and_set(std::memory_order_acquire)) {
        const std::uint32_t no = s.car_rpm_no.load(std::memory_order_acquire);
        g_rpm.seat(s.seat_changes.load(kRelaxed));
        g_rpm.update(key, speed * kRadPerSecToRpm, s.car_rpm.load(), no, now);
        player = g_rpm.player(now);
        if (player == 0) player = g_rpm.likely(now);  // one answer for every car: never two at once
        out = g_rpm.ruled_out(key);
        g_rpm_player.store(player, kRelaxed);
        g_rpm_busy.clear(std::memory_order_release);
    }
    if (player != 0) return player == key ? Match::Yes : Match::No;
    return out ? Match::No : Match::Unknown;
}

// A shift needs the clutch (clutch_required), and it isn't pressed, nor was a moment ago (a tap
// of the shift button shifts as it is let go). With the engine off any gear goes in.
bool clutch_missing(const Config& c, std::uint64_t now) {
    static std::atomic<std::uint64_t> pressed{0};
    SharedState& s = shared();
    if (s.clutch.load(kRelaxed)) pressed.store(now, kRelaxed);
    return clutch_required(c) && !s.armed.load(kRelaxed) && !recent(pressed.load(kRelaxed), now, 300) && !s.engine_off.load(kRelaxed);
}

// The revs a shift lands at with the clutch in, up to date. Busy just now: none known.
FreeRevs watch_revs(const void* gearbox, std::uintptr_t key, const GearboxView& b, std::span<const float> ratios,
                    const EngineReading& e, std::uint64_t now) {
    SharedState& s = shared();
    if (g_side_busy.test_and_set(std::memory_order_acquire)) return {};
    const auto drive = field<std::int32_t>(gearbox, gb::kDriveState);
    const bool in = b.engaged == b.wanted && drive >= kFullDrive && drive < kNoDrive && !s.neutral_held.load(kRelaxed) &&
                    !g_slipping.load(kRelaxed) && is_trusted(e, ratios[static_cast<std::size_t>(b.engaged)]);
    g_free_revs.update(key, e.speed, in ? ratios[static_cast<std::size_t>(b.engaged)] : 0.0f, s.road_speed.load(),
                       s.clutch.load(kRelaxed), now);
    const FreeRevs copy = g_free_revs;
    g_side_busy.clear(std::memory_order_release);
    return copy;
}

// How slow the car can go in the gear in, for stalling and idle creep.
void read_load(const void* gearbox, std::uintptr_t key, const GearboxView& b, std::span<const float> ratios,
               const EngineReading& e, std::uint64_t now) {
    SharedState& s = shared();
    if (g_side_busy.test_and_set(std::memory_order_acquire)) return;
    const float ratio = ratios[static_cast<std::size_t>(b.engaged)];
    const auto drive = field<std::int32_t>(gearbox, gb::kDriveState);
    const bool locked = b.engaged == b.wanted && drive >= kFullDrive && drive < kNoDrive && !s.clutch.load(kRelaxed) &&
                        !s.neutral_held.load(kRelaxed) && !s.brake_hold.load(kRelaxed) && s.rolling_now(now) == 1 &&
                        !g_slipping.load(kRelaxed) &&
                        s.throttle() < 0.8f && e.speed < 0.97f * e.top;
    g_idle_speed.update(key, e.speed, e.idle, ratio, ratios[static_cast<std::size_t>(b.first)], s.road_speed.load(), locked);
    s.idle_speed.store(g_idle_speed.in_gear(ratio));
    s.revs_of_idle.store(e.idle > 0.0f ? e.speed / e.idle : 0.0f);
    g_side_busy.clear(std::memory_order_release);
}

// After the update: the clutch held, neutral, launch control, or the car held still for the brake takes the torque
// off the wheels for the rest of this step (the drivetrain after the update reads the drive state). `grip`: less
// than 1 for a clutch that slips.
void clutch_after(void* gearbox, std::uintptr_t key, float grip = 1.0f) {
    SharedState& s = shared();
    if (s.player.load(kRelaxed) != key) return;
    const bool none = s.clutch.load(kRelaxed) || s.neutral_held.load(kRelaxed) || s.brake_hold.load(kRelaxed) ||
                      s.launch_staged.load(kRelaxed);
    g_slipping.store(!none && grip < 0.995f, kRelaxed);
    if (!none && !(grip < 0.995f)) return;
    const auto own = field<std::int32_t>(gearbox, gb::kDriveState);
    if (!clutch_may_replace(own) || own == kNoDrive) return;  // no drive already: not ours to give back
    if (none) {
        g_saved.save(key, own);
        set_field<std::int32_t>(gearbox, gb::kDriveState, gb::kDriveStateNone);
        return;
    }
    if (own == kDriveFading || g_back_busy.test_and_set(std::memory_order_acquire)) return;  // a shift works the clutch itself
    g_slip = {key, own, field<float>(gearbox, gb::kClutchNow), field<float>(gearbox, gb::kClutchTarget), grip};
    g_slip_key.store(key, kRelaxed);
    set_field<float>(gearbox, gb::kClutchNow, grip);
    set_field<float>(gearbox, gb::kClutchTarget, grip);
    set_field<std::int32_t>(gearbox, gb::kDriveState, kDriveFading);
    g_back_busy.clear(std::memory_order_release);
}

// What the slipping clutch replaced, back in.
void end_slip(void* gearbox, std::uintptr_t key) {
    if (g_slip_key.load(kRelaxed) != key) return;
    if (g_back_busy.test_and_set(std::memory_order_acquire)) return;
    if (g_slip.restores(key, field<std::int32_t>(gearbox, gb::kDriveState))) {
        set_field<float>(gearbox, gb::kClutchNow, g_slip.now);
        set_field<float>(gearbox, gb::kClutchTarget, g_slip.target);
        set_field<std::int32_t>(gearbox, gb::kDriveState, g_slip.drive);
    }
    if (g_slip.gearbox == key) g_slip = {};
    g_slip_key.store(0, kRelaxed);
    g_back_busy.clear(std::memory_order_release);
}

// A truck's range: the final drive times this much, 1 = the game's own. Returns what it is now.
float set_final_drive(void* gearbox, std::uintptr_t key, float times) {
    if (times == 1.0f && !g_finals_any.load(kRelaxed)) return 1.0f;
    static std::atomic<float> applied{1.0f};
    if (g_back_busy.test_and_set(std::memory_order_acquire)) return applied.load(kRelaxed);
    if (times != 1.0f || g_finals.has(key)) {
        const float now = field<float>(gearbox, gb::kFinalDrive);
        const float next = g_finals.apply(key, now, times);
        if (next != now) set_field<float>(gearbox, gb::kFinalDrive, next);
        applied.store(times, kRelaxed);
        g_finals_any.store(true, kRelaxed);
    }
    g_back_busy.clear(std::memory_order_release);
    return times;
}

// The range the player's truck is in now, as its final drive is changed: 1 = the game's own.
std::atomic<float> g_range{1.0f};
std::atomic<std::uintptr_t> g_range_key{0};  // whose, 0 = none

// The truck's range asked for, or the one it is in while the engine would over-rev in that.
float pick_range(std::uintptr_t key, const GearboxView& b, std::span<const float> ratios, const EngineReading& e, float asked,
                 float limit, std::uint64_t now) {
    SharedState& s = shared();
    const float had = g_range_key.load(kRelaxed) == key ? g_range.load(kRelaxed) : 1.0f;
    float out = asked;
    if (asked > had && e.top > 0.0f && !s.neutral_held.load(kRelaxed)) {
        // With the clutch in the engine turns by itself: go by the speed, as for a gear.
        std::optional<float> revs = e.speed / e.top * asked / had;
        if (g_side_busy.test_and_set(std::memory_order_acquire)) {
            revs = std::numeric_limits<float>::infinity();  // at the next step
        } else {
            const std::int32_t held = s.held.load(kRelaxed), gear = held >= b.first && held <= b.top() ? held : b.engaged;
            if (s.clutch.load(kRelaxed) || g_free_revs.free(now))
                revs = g_free_revs.share(ratios[static_cast<std::size_t>(gear)] * asked, s.road_speed.load(), e.top);
            g_side_busy.clear(std::memory_order_release);
        }
        if (revs && *revs > limit) out = had;
    }
    s.truck_waits.store(out != asked, kRelaxed);
    g_range.store(out, kRelaxed);
    g_range_key.store(key, kRelaxed);
    return out;
}

// What the optional features make of the throttle, and how far the clutch grips.
struct PowerIn {
    float gas = 0.0f;
    bool first = false, neutral = false, parked = false;
    bool limiter = false;   // the gear can't change by itself, so the revs may stay at the limiter
    bool shifted = false;   // the driver's shift, just now
    bool shifting = false;  // a shift is under way
    bool cut = false;       // the throttle is shut for a shift
};
struct PowerOut {
    float gas = 0.0f, grip = 1.0f;
};
PowerOut power(std::uintptr_t key, const EngineReading& e, const PowerIn& in, std::uint64_t now) {
    SharedState& s = shared();
    const Config& c = car_config();
    PowerOut out{in.gas, 1.0f};
    if (s.engine_off.load(kRelaxed) || g_extras_busy.test_and_set(std::memory_order_acquire)) {
        s.launch_staged.store(false, kRelaxed);
        s.power_ms.store(0, kRelaxed);
        return out;
    }
    Extras& x = g_extras;
    if (x.key != key || now - x.last > 500) {
        const AutoTempManual brief = x.key == key ? x.brief : AutoTempManual{};
        x = {};
        x.brief = brief;
        x.key = key;
    }
    const float dt = x.last == 0 ? 0.005f : static_cast<float>(now - x.last) / 1000.0f;
    x.last = now;
    const float rpm = e.speed * kRadPerSecToRpm, top = e.top * kRadPerSecToRpm, road = s.road_speed.load();
    const float rt = s.throttle(), lt = std::max(s.pad_lt.load(), s.key_brake.load());
    const bool hand = s.by_hand(), clutch = s.clutch.load(kRelaxed);
    if (hand) x.brief = {};  // a gear picked in automatic isn't for the next time there

    const LaunchOutput l = x.launch.step(c.launch_control, c.launch_rpm_pct, c.launch_turbo_spool, in.first, in.parked, in.neutral,
                                         road, rt, lt, clutch, rpm, top, now, c.launch_trigger, s.handbrake());
    s.launch_staged.store(l.staged, kRelaxed);
    s.launch_ready.store(l.staged && l.ready, kRelaxed);
    float cap = 1.0f, set = l.engine_rpm;
    // The throttle key's part of the throttle; a burnout or a launch needs all of it.
    if (const float key = s.key_cap.load(); key > 0.0f && !l.staged && lt <= kBrakePressed && s.lever()) cap = std::min(cap, key);

    const bool bites = hand && clutch_in_use(c) && c.clutch_bite > 0.0f;
    x.bite.step(clutch || l.staged, in.neutral, bites ? c.clutch_bite : 0.1f, c.rev_retention, rt, rpm, top, dt);
    if (in.shifted && c.rev_retention) x.bite.on_shift(rpm, now);
    s.free_rev.store(x.bite.free_rev_norm);
    if (bites && !in.neutral) out.grip = x.bite.clutch_slip_scale();
    if (hand && !l.staged && !in.neutral && !in.cut)
        out.gas = std::max(out.gas, x.bite.rev_retention_throttle_floor(c.rev_retention, clutch, lt > kBrakePressed, road, rpm, top, now));

    if (in.limiter && !l.staged) {
        const RevLimiterOutput r = x.limiter.step(c.rev_limiter, rpm, top, rt, now, recent(s.engine_direct_ms.load(kRelaxed), now, 300));
        cap = std::min(cap, r.throttle_mult);
        if (r.engine_rpm > 0.0f) set = r.engine_rpm;
        if (r.pop_trigger) s.limiter_pops.fetch_add(1, kRelaxed);
    }
    if (recent(s.assist_ms.load(kRelaxed), now, 300)) cap = std::min(cap, s.gas_cap.load());
    out.gas = std::min({out.gas, cap, l.throttle_cap});
    s.pedal_cap.store(cap);
    s.engine_set.store(set);
    s.power_ms.store(now, kRelaxed);

    if (in.shifting && x.shift_from == 0) x.shift_from = now;
    if (!in.shifting && x.shift_from != 0) {
        if (now - x.shift_from < 3000) s.shift_ms.store(static_cast<std::uint32_t>(now - x.shift_from), kRelaxed);
        x.shift_from = 0;
    }
    g_extras_busy.clear(std::memory_order_release);
    return out;
}

// Whether a setting has something to do in the game's own automatic.
bool automatic_extras(const Config& c) {
    return c.auto_fast_shifts || c.auto_temp_manual || c.auto_hold_gear != HoldGear::Off || c.rev_limiter != RevLimiterMode::Stock ||
           c.launch_control != LaunchMode::Off || c.tcs_mode != AssistLevel::Off || c.esc_mode != AssistLevel::Off ||
           c.power_slide_protection || c.drift_assist != DriftAssistLevel::Off || c.free_rev_audio || c.hud_shift_preview;
}

// The game's gearbox does the shifting: with the selector (P, R, N, D), or as it is with what the settings add.
template <class RunFn>
void automatic(void* gearbox, std::uintptr_t key, GearboxView b, std::span<const float> ratios, const EngineReading& e,
               std::int32_t pending, const SharedState::ModeNow& mode, std::uint64_t now, RunFn&& run) {
    SharedState& s = shared();
    const Config& c = car_config();
    const bool sel = mode.selecting;
    const float road = s.road_speed.load(), rt = s.throttle();
    GearLimits limits{b.highest, b.lowest};
    bool reverse = false, neutral = false, parked = false, sport = false, fixed = false;
    if (sel) {
        std::int32_t held = s.held.load(kRelaxed);
        // The place the car was left in; never a reverse the game put in.
        if (held == -1 && !s.adopt_gear.exchange(false, kRelaxed)) {
            held = b.first;
            if (std::optional<std::int32_t> left_in; recall_gear(gearbox, key, left_in)) held = left_in.value_or(b.first);
        }
        GearChoice g = select_prnd(b, held, pending, road < game::kReverseMaxSpeed, c.auto_sport_mode);
        if (s.park_presses.exchange(0, kRelaxed) % 2 != 0) g = toggle_park(b, g.gear, road < game::kReverseMaxSpeed);
        if (g.refused > 0) s.refused.fetch_add(static_cast<std::uint32_t>(g.refused), kRelaxed);
        s.hold_after_step(mode.toggles, g.gear);
        remember_gear(gearbox, key, g.gear);
        reverse = has_reverse_gear(b) && g.gear == b.reverse;
        parked = g.gear == kPark;
        sport = g.gear == kSport;
        const std::int32_t target = parked || g.gear == kNeutral ? kNeutral : sport ? b.first : g.gear;
        neutral = in_neutral(b, target, s.neutral_held.load(kRelaxed));
        limits = reverse || target == kNeutral ? limits_for(b, target, true) : forward_limits(b);
        keep_side(gearbox, key, reverse, reverse ? limits.highest : -1);
        b = view_of(gearbox);
        read_load(gearbox, key, b, ratios, e, now);
    }
    s.reverse_held.store(reverse, kRelaxed);
    s.neutral_held.store(neutral, kRelaxed);
    s.parked.store(parked, kRelaxed);
    s.sport.store(sport, kRelaxed);

    const bool forward = !reverse && !neutral && b.engaged >= b.first && b.engaged <= b.top();
    if (forward && !g_extras_busy.test_and_set(std::memory_order_acquire)) {
        if (g_extras.key != key) {  // another car: the gear picked for the last one isn't for it
            g_extras.brief = {};
            s.brief_gear.store(0, kRelaxed);
        }
        const std::int32_t in = b.engaged - b.first + 1;
        const float revs = e.top > 0.0f ? e.speed / e.top : 0.0f;
        if (pending < 0 && !sel) {
            const std::int32_t base = s.brief_gear.load(kRelaxed) > 0 ? s.brief_gear.load(kRelaxed) : in;
            const auto after = revs_share_after(b, ratios, e, std::max(b.first, b.first + base - 2));
            if (after && c.over_rev_limit > 0.0f && *after > c.over_rev_limit) pending = 0;
        }
        const std::int32_t brief = g_extras.brief.step(c.auto_temp_manual && !sel, false, std::clamp(pending, -1, 1), in,
                                                       b.top() - b.first + 1, road, rt, now);
        s.brief_gear.store(brief, kRelaxed);
        if (brief > 0) {
            limits = limits_for(b, b.first + brief - 1);
            fixed = true;
        } else if (const auto held = sport || c.auto_hold_gear == HoldGear::Redline
                                         ? (g_extras.redline.step(b, rt, std::max(s.pad_lt.load(), s.key_brake.load()), road, revs, now)
                                                ? std::optional<GearLimits>({b.engaged, b.first})
                                                : std::nullopt)
                                         : coasting_limits(c.auto_hold_gear, b, rt, road, revs)) {
            limits.highest = std::min(limits.highest, held->highest);
            if (held->lowest == b.engaged) limits.lowest = b.engaged;
            // The shift it was about to make, too, so fast shifts don't hurry it in.
            if (const std::int32_t to = std::clamp(b.wanted, held->lowest, held->highest); to != b.wanted) {
                set_field<std::int32_t>(gearbox, gb::kWanted, to);
                if (const auto d = field<std::int32_t>(gearbox, gb::kDriveState); to == b.engaged && (d == kNoDrive || d == kDriveFading))
                    full_drive(gearbox);
                b = view_of(gearbox);
            }
        }
        if (const std::int32_t next = (c.auto_fast_shifts || sport) && road > 2.0f ? g_extras.fast.next(b, rt, revs, now) : -1; next >= 0) {
            set_field<std::int32_t>(gearbox, gb::kEngaged, next);
            set_field<std::int32_t>(gearbox, gb::kWanted, next);
            if (const auto d = field<std::int32_t>(gearbox, gb::kDriveState); d == kNoDrive || d == kDriveFading) full_drive(gearbox);
            b = view_of(gearbox);
        }
        g_extras_busy.clear(std::memory_order_release);
    } else if (!forward) {
        s.brief_gear.store(0, kRelaxed);
    }
    const bool one_speed = sel && s.one_speed.load(kRelaxed);
    const auto show = [&](const GearboxView& v) {
        s.gear.store(parked ? kShownPark : shown_gear(one_speed ? one_speed_view(v) : v, neutral), kRelaxed);
    };
    show(b);
    const bool more = forward && b.engaged < b.top() && ratios[static_cast<std::size_t>(b.engaged)] > 0.0f;
    s.next_rpm.store(more ? e.speed * kRadPerSecToRpm * ratios[static_cast<std::size_t>(b.engaged + 1)] /
                                ratios[static_cast<std::size_t>(b.engaged)]
                          : 0.0f);

    PowerIn in;
    const bool key_held = s.brake_hold.load(kRelaxed) && s.key_brake.load() > 0.0f && !(rt > 0.0f);
    // An electric motor has nothing to rev with no gear in.
    in.gas = key_held || (neutral && s.one_speed.load(kRelaxed)) ? 0.0f : idle_throttle(e.throttle, s.nudge.load(), s.creep.load());
    in.first = forward && b.engaged == b.first;
    in.neutral = neutral;
    in.parked = parked;
    in.limiter = fixed || neutral || b.engaged == b.top();
    in.shifting = b.engaged != b.wanted;
    const PowerOut p = power(key, e, in, now);
    set_field<std::int32_t>(gearbox, gb::kHighest, limits.highest);
    set_field<std::int32_t>(gearbox, gb::kLowest, limits.lowest);
    run(p.gas);
    set_field<std::int32_t>(gearbox, gb::kHighest, b.highest);
    set_field<std::int32_t>(gearbox, gb::kLowest, b.lowest);
    if (sel) {
        keep_side(gearbox, key, reverse, reverse ? limits.highest : -1);
        show(view_of(gearbox));
        free_stuck(gearbox, key, now);
    }
    clutch_after(gearbox, key);
}

// Physics thread, every geared car, every step: no locks, no logging.
void detour(void* gearbox, float throttle, float idle, float top, float speed, std::uint8_t a6, float a7, float a8,
            float a9, float a10, float a11, float a12, float a13, float a14) {
    const auto key = reinterpret_cast<std::uintptr_t>(gearbox);
    if (!pointer_ok(key)) {
        g_original(gearbox, throttle, idle, top, speed, a6, a7, a8, a9, a10, a11, a12, a13, a14);
        return;
    }
    note_thread();

    // The game's own drive state back first, if the clutch replaced it last step.
    if (std::int32_t own = 0; g_saved.take(key, own))
        set_field<std::int32_t>(gearbox, gb::kDriveState,
                                drive_to_restore(field<std::int32_t>(gearbox, gb::kDriveState), own));

    end_slip(gearbox, key);

    GearboxView b = view_of(gearbox);
    const EngineReading e{throttle, idle, top, speed};
    SharedState& s = shared();
    const std::uint64_t now = now_ms();
    s.physics_ms.store(now, kRelaxed);

    // reverse_gear: in reverse the game's throttle follows the pad's LT, not its RT,
    // so finding the car by RT would lose it; the car found stays the player's
    // (and no other takes its place) until reverse is left or the car goes quiet.
    if (s.reverse_held.load(kRelaxed) && !recent(s.player_seen_ms.load(kRelaxed), now, kPlayerFreshMs))
        s.reverse_held.store(false, kRelaxed);
    const bool frozen = s.reverse_held.load(kRelaxed);
    // Looked up from the car the player sits in, this is certain, engine on or off. On foot the car
    // they left stays the player's: another one is only theirs once they sit in it.
    const std::uint64_t own = s.own_gearbox_now(now);
    LookedUp mine = looked_up(key, own, s.own_gearbox_proven.load(kRelaxed));
    if (mine == LookedUp::Yes && !s.own_gearbox_proven.load(kRelaxed)) s.own_gearbox_proven.store(true, kRelaxed);
    if (own == 0 && s.own_gearbox_proven.load(kRelaxed) && s.vehicle() == InVehicle::No)
        mine = s.player.load(kRelaxed) == key ? LookedUp::Yes : LookedUp::No;
    // Whatever moves near a boat or an aircraft the player sits in, it isn't theirs to shift.
    const bool other = s.other_vehicle.load(kRelaxed);
    if (other) mine = LookedUp::No;
    const bool guess = mine != LookedUp::Unknown ? mine == LookedUp::Yes
                       : frozen ? s.player.load(kRelaxed) == key
                              : observe(key, throttle, std::max(s.throttle(), s.creep.load()), throttle_may_be_cut(b, e), now);
    if (frozen && guess) keep(key, now);
    const Match match = mine != LookedUp::Unknown ? Match::Unknown : match_rpm(key, speed, now);
    const bool player = match == Match::Unknown ? guess : match == Match::Yes;
    const std::uint64_t ride = s.ride_gearbox.load(kRelaxed);
    const bool rides_other = ride != 0 && ride != key && s.vehicle() == InVehicle::No;
    if (player) {
        if (s.player.load(kRelaxed) != key) s.new_player(key);
        s.player_seen_ms.store(now, kRelaxed);
        g_reading.engaged.store(b.engaged, kRelaxed);
        g_reading.wanted.store(b.wanted, kRelaxed);
        g_reading.count.store(b.count, kRelaxed);
        g_reading.highest.store(b.highest, kRelaxed);
        g_reading.lowest.store(b.lowest, kRelaxed);
        g_reading.drive.store(field<std::int32_t>(gearbox, gb::kDriveState), kRelaxed);
        g_reading.throttle.store(throttle);
        g_reading.top.store(top);
        g_reading.speed.store(speed);
        // Not while the gauge is that of the car someone else drives: the player's own, left behind, still runs.
        if (!rides_other) {
            s.rpm.store(speed * kRadPerSecToRpm);
            s.top_rpm.store(top * kRadPerSecToRpm);
        }
    }

    // The car someone else drives, for its gauge.
    if (ride == key && s.vehicle() == InVehicle::No) {
        s.rpm.store(speed * kRadPerSecToRpm);
        s.top_rpm.store(top * kRadPerSecToRpm);
        s.gear.store(driver_gear(b), kRelaxed);
        s.ride_seen_ms.store(now, kRelaxed);
    }

    const SharedState::ModeNow mode = s.mode_now();
    const bool by_hand = mode.by_hand;
    if (player && mode.settled && !by_hand && !mode.selecting && s.input_ready.load(kRelaxed) && s.vehicle() == InVehicle::Yes) forget_gear(key, now);
    const bool act = player && s.player.load(kRelaxed) == key && s.input_ready.load(kRelaxed) &&
                     mode.settled && (by_hand || mode.selecting || automatic_extras(config())) && s.vehicle() != InVehicle::No &&
                     (is_sane(b) || (s.held.load(kRelaxed) != -1 && has_sane_gears(b))) && b.count <= kMaxGears;
    const auto* table = act ? field<const float*>(gearbox, gb::kRatios) : nullptr;
    if (table == nullptr || !pointer_ok(reinterpret_cast<std::uintptr_t>(table) & ~std::uintptr_t{7})) {
        if (player) {
            s.reverse_held.store(false, kRelaxed);
            s.neutral_held.store(false, kRelaxed);
            s.parked.store(false, kRelaxed);
            s.sport.store(false, kRelaxed);
            s.launch_staged.store(false, kRelaxed);
            s.brief_gear.store(0, kRelaxed);
            g_range_key.store(0, kRelaxed);
            // A shift asked for just before getting out isn't for the next time in.
            if (s.vehicle() == InVehicle::No) s.pending.store(0, kRelaxed);
            // Holding a gear, but not just now: the game's own choice meanwhile isn't shown.
            if (!rides_other && mode.settled && (!by_hand || s.held.load(kRelaxed) == -1)) s.gear.store(driver_gear(b), kRelaxed);
        }
        set_final_drive(gearbox, key, 1.0f);
        g_original(gearbox, throttle, idle, top, speed, a6, a7, a8, a9, a10, a11, a12, a13, a14);
        clutch_after(gearbox, key);
        return;
    }

    std::array<float, kMaxGears> ratios{};
    std::copy_n(table, b.count, ratios.begin());
    // A button pressed as the game paused was for its menu. With the engine off the gearbox may stand
    // still too, but there the shifts asked for meanwhile are meant.
    static std::atomic<std::uint64_t> last_step{0};
    const bool resumed = !recent(last_step.exchange(now, kRelaxed), now, 600) && !recent(s.engine_off_ms.load(kRelaxed), now, 5000);
    const std::int32_t asked = s.pending.exchange(0, kRelaxed), pending = resumed ? 0 : asked;
    const Config& cfg = car_config();
    // An electric car: R, N and 1. If the game gives it more gears it changes them itself.
    const bool one_speed = s.one_speed.load(kRelaxed);
    const bool reverse_gear = cfg.reverse_gear;
    const float over_rev_limit = cfg.over_rev_limit > 0.0f ? cfg.over_rev_limit : 1e9f;
    if (!by_hand) {
        g_range_key.store(0, kRelaxed);
        set_final_drive(gearbox, key, 1.0f);
        automatic(gearbox, key, b, {ratios.data(), static_cast<std::size_t>(b.count)}, e, pending, mode, now, [&](float gas) {
            g_original(gearbox, gas, idle, top, speed, a6, a7, a8, a9, a10, a11, a12, a13, a14);
        });
        return;
    }
    // A truck's range. Into the low one only when the engine can take it.
    const float asked_range = truck_final_drive_multiplier(cfg.truck_range_splitter, s.heavy_truck.load(kRelaxed),
                                                           s.truck_low.load(kRelaxed), s.truck_split.load(kRelaxed));
    float times = pick_range(key, b, {ratios.data(), static_cast<std::size_t>(b.count)}, e, asked_range,
                             std::min(over_rev_limit, 1.0f), now);
    times = set_final_drive(gearbox, key, times);
    // The learned speeds go by the whole reduction.
    for (float& r : ratios) r *= times;
    s.parked.store(false, kRelaxed);
    s.sport.store(false, kRelaxed);
    s.brief_gear.store(0, kRelaxed);
    const bool slides = s.yield_gear.load(kRelaxed) && recent(s.assist_ms.load(kRelaxed), now, 300) &&
                        s.held.load(kRelaxed) >= b.first && !s.neutral_held.load(kRelaxed);
    if (reverse_gear && s.held.load(kRelaxed) == -1) start_in(gearbox, key, b);
    // The gear held so far, before any new shift.
    if (const std::int32_t held = s.held.load(kRelaxed); reverse_gear && held != -1) {
        keep_side(gearbox, key, held == b.reverse, slides || (one_speed && held >= b.first) ? -1 : limits_for(b, held, true).highest);
        b = view_of(gearbox);
    }
    // Into reverse only when (nearly) stopped; 0 = speed never read, allowed.
    const GearOptions opt{reverse_gear, s.road_speed.load() < game::kReverseMaxSpeed, cfg.neutral_gear,
                          !clutch_missing(cfg, now)};
    const std::span<const float> ratio_span(ratios.data(), static_cast<std::size_t>(b.count));
    const std::int32_t before = s.held.load(kRelaxed);
    const FreeRevs free_revs = watch_revs(gearbox, key, b, ratio_span, e, now);
    const auto revs_in = [&](std::int32_t g) -> std::optional<float> {
        if (!free_revs.free(now) || s.engine_off.load(kRelaxed)) return revs_share_after(b, ratio_span, e, g);
        if (g < 0 || g >= b.count || !recent(s.road_speed_ms.load(kRelaxed), now, 500)) return std::nullopt;
        return free_revs.share(ratios[static_cast<std::size_t>(g)], s.road_speed.load(), top);
    };
    GearChoice c = decide(one_speed ? one_speed_view(b) : b, before, pending, over_rev_limit, revs_in, opt);
    // The game changes the forward gears.
    const bool yields = c.gear >= b.first && (slides || one_speed);
    if (cfg.auto_downshift_first && pending == 0 && c.gear == before && !s.engine_off.load(kRelaxed) &&
        recent(s.road_speed_ms.load(kRelaxed), now, 500) && drops_to_first(before, b.first, s.road_speed.load(), s.idle_speed.load()))
        c.gear = b.first;
    if ((c.ground > 0 || c.refused > 0) && !s.engine_off.load(kRelaxed) && !one_speed) {
        // Below first only reverse is left to be refused.
        const bool into_reverse = pending < 0 && c.gear <= b.first && !opt.reverse_ok;
        const bool again = recent(s.grind_ms.load(kRelaxed), now, 1800);
        s.grind_kind.store(static_cast<std::uint8_t>(grind_kind(into_reverse, c.ground == 0, top > 0.0f ? speed / top : 0.0f, again)),
                           kRelaxed);
        s.grind_ms.store(now, kRelaxed);
        s.grinds.fetch_add(1, std::memory_order_release);
    }
    static std::atomic<std::uint64_t> cut_until{0};
    if (cfg.shift_throttle_cut && is_upshift(b, before, c.gear))
        cut_until.store(now + static_cast<std::uint64_t>(cfg.shift_throttle_cut_ms), kRelaxed);
    if (c.ground > 0) {
        const float wear = kGrindWear * static_cast<float>(c.ground) * cfg.engine_damage_scale;
        s.shift_wear.fetch_add(static_cast<std::uint32_t>(wear * 1e6f), kRelaxed);
    }
    if (pending < 0 && cfg.engine_damage) {
        const bool down = before > c.gear && c.gear >= b.first;
        const float revs = down ? revs_in(c.gear).value_or(0.0f) : 0.0f;
        const bool slam = c.gear <= b.first && !opt.reverse_ok && (c.ground > 0 || c.refused > 0) && s.rolling_now(now) >= 0;
        const float wear = downshift_wear(c.refused, revs, cfg.engine_damage_scale) +
                           (slam ? reverse_slam_wear(s.road_speed.load(), cfg.engine_damage_scale) : 0.0f);
        s.shift_wear.fetch_add(static_cast<std::uint32_t>(wear * 1e6f), kRelaxed);
    }
    if (c.refused > 0) s.refused.fetch_add(static_cast<std::uint32_t>(c.refused), kRelaxed);
    s.hold_after_step(mode.toggles, c.gear);
    if (reverse_gear) remember_gear(gearbox, key, c.gear);
    s.reverse_held.store(reverse_gear && has_reverse_gear(b) && c.gear == b.reverse, kRelaxed);
    const GearLimits limits = yields ? forward_limits(b) : limits_for(b, c.gear, reverse_gear);
    read_load(gearbox, key, b, ratio_span, e, now);
    // The gear the gearbox is really sent to (the game may forbid the one held).
    const std::int32_t target = c.gear == kNeutral ? kNeutral : yields ? c.gear : limits.highest;
    const bool neutral = in_neutral(b, target, s.neutral_held.load(kRelaxed));
    s.neutral_held.store(neutral, kRelaxed);
    // Taking the car (back) over: the held gear shows at once, not the game's until it is in.
    static std::atomic<std::uint64_t> last_act{0}, settle_since{0};
    if (!recent(last_act.exchange(now, kRelaxed), now, 100)) settle_since.store(now, kRelaxed);
    if (b.engaged == limits.highest) settle_since.store(0, kRelaxed);
    const bool settling = !yields && recent(settle_since.load(kRelaxed), now, 1000);
    const auto show = [&](GearboxView v) {
        if (settling) v.engaged = limits.highest;
        s.gear.store(shown_gear(one_speed ? one_speed_view(v) : v, neutral), kRelaxed);
    };
    show(b);

    // Braking hard the game asks for a lower gear all the same: the shift wouldn't come, but its sound would.
    const auto stay = [&] {
        if (yields || neutral || c.gear < b.first || limits.highest != c.gear || field<std::int32_t>(gearbox, gb::kEngaged) != c.gear ||
            field<std::int32_t>(gearbox, gb::kWanted) == c.gear)
            return;
        set_field<std::int32_t>(gearbox, gb::kWanted, c.gear);
        set_field<float>(gearbox, gb::kShiftTimer, 0.0f);
        if (const auto d = field<std::int32_t>(gearbox, gb::kDriveState); d == kNoDrive || d == kDriveFading) full_drive(gearbox);
    };
    stay();
    b = view_of(gearbox);
    set_field<std::int32_t>(gearbox, gb::kHighest, limits.highest);
    set_field<std::int32_t>(gearbox, gb::kLowest, limits.lowest);
    // Held still for the brake key the game means to drive the other way: no revving for that.
    const bool key_held = s.brake_hold.load(kRelaxed) && s.key_brake.load() > 0.0f && !(s.throttle() > 0.0f);
    const float gas = now < cut_until.load(kRelaxed) || key_held || (neutral && one_speed) ? 0.0f : idle_throttle(throttle, s.nudge.load(), s.creep.load());
    const auto next_revs = c.gear >= b.first && c.gear < b.top() && !one_speed ? revs_in(c.gear + 1) : std::nullopt;
    s.next_rpm.store(next_revs ? *next_revs * top * kRadPerSecToRpm : 0.0f);
    PowerIn in;
    in.gas = gas;
    in.first = target == b.first && !neutral;
    in.neutral = neutral;
    in.limiter = true;
    in.shifted = before != c.gear && before != -1;
    in.shifting = one_speed && yields ? b.engaged != b.wanted : target >= 0 && b.engaged != target;
    in.cut = now < cut_until.load(kRelaxed) || key_held;
    const PowerOut out = power(key, e, in, now);
    g_original(gearbox, out.gas, idle, top, speed, a6, a7, a8, a9, a10, a11, a12, a13, a14);
    set_field<std::int32_t>(gearbox, gb::kHighest, b.highest);
    set_field<std::int32_t>(gearbox, gb::kLowest, b.lowest);
    stay();
    if (reverse_gear) {
        keep_side(gearbox, key, c.gear == b.reverse, yields ? -1 : limits.highest);
        show(view_of(gearbox));
    }
    free_stuck(gearbox, key, now);
    clutch_after(gearbox, key, out.grip);
}

// ---- Script tick: the log -------------------------------------------------------

struct Seen {
    std::uint32_t toggles = 0, refused = 0, players = 0, grinds = 0;
    bool clutch = false;
    std::uint64_t player = 0;
    bool driving = false;
    std::array<std::uint32_t, 4> threads{};
} g_seen;
double g_since_line = 0;

void VISE_CALL log_tick(void* /*user*/, double dt) {
    SharedState& s = shared();
    const bool log = config().log;

    for (std::size_t i = 0; i < g_threads.size(); ++i) {
        const std::uint32_t id = g_threads[i].load(kRelaxed);
        if (id != 0 && id != g_seen.threads[i]) {
            g_seen.threads[i] = id;
            if (log) MT_INFO("gearbox update runs on thread %lu", static_cast<unsigned long>(id));
        }
    }
    if (const auto t = s.toggles.load(kRelaxed); t != g_seen.toggles) {
        g_seen.toggles = t;
        MT_INFO("switched to %s", s.manual.load(kRelaxed) ? "MANUAL" : s.selecting() ? "automatic with PRND" : "automatic");
    }
    if (const auto p = s.players_found.load(kRelaxed); p != g_seen.players) {
        g_seen.players = p;
        MT_INFO("the player's car found: gearbox %llx, held gear index %d of %d, looked up: %llx, by its engine: %llx (%.0f rpm, the game says %.0f)",
                static_cast<unsigned long long>(s.player.load(kRelaxed)), s.held.load(kRelaxed), g_reading.count.load(kRelaxed),
                static_cast<unsigned long long>(s.own_gearbox_now(now_ms())),
                static_cast<unsigned long long>(g_rpm_player.load(kRelaxed)),
                static_cast<double>(s.rpm.load()), static_cast<double>(s.car_rpm.load()));
    }
    if (const auto r = s.refused.load(kRelaxed); r != g_seen.refused) {
        MT_INFO("downshift refused (over-rev, or into reverse while moving), held gear index %d",
                s.held.load(kRelaxed));
        g_seen.refused = r;
    }
    if (const auto g = s.grinds.load(kRelaxed); g != g_seen.grinds) {
        g_seen.grinds = g;
        MT_INFO("a gear wouldn't go in: %s", s.clutch.load(kRelaxed) ? "refused" : "no clutch, or refused");
    }
    const bool driving = s.driving(now_ms());
    if (driving != g_seen.driving) {
        g_seen.driving = driving;
        static int left = 200;  // without `log` too, up to a limit: it hides the gauge
        if (log || (left > 0 && left-- > 0))
            MT_INFO("driving: %s (seated %d, gearbox %llx, by its engine %llx, last updated %lld ms ago)", driving ? "yes" : "no",
                    static_cast<int>(s.vehicle()), static_cast<unsigned long long>(s.player.load(kRelaxed)),
                    static_cast<unsigned long long>(g_rpm_player.load(kRelaxed)),
                    static_cast<long long>(now_ms()) - static_cast<long long>(s.player_seen_ms.load(kRelaxed)));
    }
    if (const bool clutch = s.clutch.load(kRelaxed); clutch != g_seen.clutch) {
        g_seen.clutch = clutch;
        if (log) MT_INFO("clutch %s", clutch ? "in" : "out");
    }

    g_since_line += dt;
    if (!log || !driving || g_since_line < 0.5) return;
    g_since_line = 0;
    const float top = g_reading.top.load();
    const float speed = g_reading.speed.load();
    MT_INFO("gb=%llx %s gear=%d->%d held=%d count=%d hi=%d lo=%d drive=%d thr=%.2f rt=%.2f rpm=%.0f top=%.0f "
            "(%.0f%%) speed=%.0f %.*s clutch=%d in_vehicle=%d reverse=%d pad_lt=%.2f game_lt=%.2f game_rt=%.2f "
            "stopped=%d rolling=%d hold=%d off=%d idles_at=%.1f wheel=%d kept=%u freed=%u trigger_reads=%u",
            static_cast<unsigned long long>(s.player.load(kRelaxed)), s.manual.load(kRelaxed) ? "manual" : s.selecting() ? "prnd" : "auto",
            g_reading.engaged.load(kRelaxed), g_reading.wanted.load(kRelaxed), s.held.load(kRelaxed),
            g_reading.count.load(kRelaxed), g_reading.highest.load(kRelaxed), g_reading.lowest.load(kRelaxed),
            g_reading.drive.load(kRelaxed), static_cast<double>(g_reading.throttle.load()),
            static_cast<double>(s.rt.load()), static_cast<double>(speed * kRadPerSecToRpm),
            static_cast<double>(top * kRadPerSecToRpm),
            top > 0.0f ? 100.0 * speed / top : 0.0,
            static_cast<double>(speed_in(config().speed_unit, s.road_speed.load())),
            static_cast<int>(speed_unit_name(config().speed_unit).size()), speed_unit_name(config().speed_unit).data(),
            s.clutch.load(kRelaxed),
            static_cast<int>(s.vehicle()), static_cast<int>(s.reverse_held.load(kRelaxed)),
            static_cast<double>(s.pad_lt.load()), static_cast<double>(s.game_lt.load()),
            static_cast<double>(s.game_rt.load()),
            static_cast<int>(s.stopped(now_ms())), s.rolling_now(now_ms()), static_cast<int>(s.brake_hold.load(kRelaxed)),
            static_cast<int>(s.engine_off.load(kRelaxed)), static_cast<double>(s.idle_speed.load()),
            static_cast<int>(recent(s.at_wheel_ms.load(kRelaxed), now_ms(), 500)), s.sides_kept.load(kRelaxed),
            s.freed.load(kRelaxed), s.axis_reads.exchange(0, kRelaxed));
}

}  // namespace

bool gearbox_install(const vise_host_api_v1* host) {
    const vise::Host api(host);
    const vise_status_t st = api.register_hook<GearboxUpdateFn>(
        game::kGearboxUpdateRva, &detour, &g_original, &g_hook,
        std::span<const std::uint8_t>(game::kGearboxUpdatePrologue));
    if (st != VISE_OK) {
        MT_WARN("gearbox hook not registered (%s); staying idle", vise_status_name(st));
        return false;
    }
    host->register_tick(host->ctx, &log_tick, nullptr, &g_tick);
    MT_INFO("gearbox hook registered");
    return true;
}

void gearbox_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    // A drive state the clutch replaced and the game hasn't had back yet: put it
    // back, but only if that car was updated a moment ago (so it still exists).
    SharedState& s = shared();
    const std::uintptr_t player = s.player.load(kRelaxed);
    std::int32_t own = 0;
    if (player == 0 || !recent(s.player_seen_ms.load(kRelaxed), now_ms(), 1000)) return;
    void* const gearbox = reinterpret_cast<void*>(player);
    end_slip(gearbox, player);
    set_final_drive(gearbox, player, 1.0f);
    if (g_saved.take(player, own)) {
        set_field<std::int32_t>(gearbox, gb::kDriveState,
                                drive_to_restore(field<std::int32_t>(gearbox, gb::kDriveState), own));
    }
}

}  // namespace mt::plugin
