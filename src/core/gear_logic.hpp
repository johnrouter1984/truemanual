// Gear decisions, as pure functions of numbers read from the game.
// Ported from Manual-6's mod.rs (decide, limits, Box_::sane) by jackonick,
// GPL-3.0-or-later. What the numbers mean: docs/facts/manual-6-method.md.
#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace mt {

// A gearbox as read at the gearbox update's entry (gear indices, not driver gears).
struct GearboxView {
    std::int32_t engaged = 0;   // index in gear now
    std::int32_t wanted = 0;    // index the game is shifting to
    std::int32_t count = 0;     // number of indices (reverse + forwards)
    std::int32_t highest = 0;   // highest allowed (the game's own, mission caps)
    std::int32_t lowest = 0;    // lowest allowed
    std::int32_t reverse = -1;  // reverse index, -1 for none
    std::int32_t first = 0;     // first forward index

    std::int32_t top() const { return count - 1; }
};

// The gearbox update's engine arguments. Speeds in rad/s.
struct EngineReading {
    float throttle = 0.0f;  // xmm1, 0..1
    float idle = 0.0f;      // xmm2
    float top = 0.0f;       // xmm3: the rev limiter ("redline")
    float speed = 0.0f;     // 5th argument: engine speed now
};

// Whether this looks like a gearbox with a forward range to pick in.
bool is_sane(const GearboxView& b);

// The same, the game's own limits aside: they may be odd for a step while it changes
// direction. Enough to go on holding a gear (limits_for copes with any limits).
bool has_sane_gears(const GearboxView& b);

// The gear a driver reads: -1 reverse, 0 neutral, 1.. forward gears.
std::int32_t driver_gear(const GearboxView& b);

// Whether the engine numbers look like an engine turning in a forward gear,
// so revs after a shift can be predicted from them.
bool is_trusted(const EngineReading& e, float engaged_ratio);

// Revs in gear `to` at the present road speed, as a share of top: they scale
// with the ratio (the wheels turn as fast in either gear). nullopt when the
// numbers are untrusted, `to` is out of range or its ratio is not forward.
std::optional<float> revs_share_after(const GearboxView& b, std::span<const float> ratios,
                                      const EngineReading& e, std::int32_t to);

struct GearChoice {
    std::int32_t gear = 0;     // index to hold
    std::int32_t refused = 0;  // downshifts refused for over-revving
    std::int32_t ground = 0;   // shifts that failed for want of the clutch
    bool operator==(const GearChoice&) const = default;
};

// Whether reverse can be picked as a gear in manual: the gearbox has one, below first.
inline bool has_reverse_gear(const GearboxView& b) { return b.reverse >= 0 && b.reverse < b.first; }

// A held "gear" that is no gear index: neutral (neutral_gear). The gearbox is
// held in first and the drive to the wheels is cut, as with the clutch held.
inline constexpr std::int32_t kNeutral = -2;

struct GearOptions {
    bool reverse_gear = false;  // reverse is a gear of its own, below first (or below neutral)
    bool reverse_ok = true;     // going down into reverse is allowed (the car is slow enough)
    bool neutral_gear = false;  // neutral is a gear of its own, just below first
    bool clutch_ok = true;      // false: no gear goes in (the clutch isn't pressed); out to neutral always works
};

// The gear to hold after `pending` shifts (+ up, - down). `held` is the gear
// held so far (kNeutral for neutral), or anything else outside [first, top]
// (and not reverse) for none: then the engaged gear (reverse if in reverse,
// else at least first). Up stops at top; a downshift landing above
// `over_rev_limit` x top revs is refused. `revs(g)` gives gear g's revs share
// (std::optional<float>, nullopt = unknown = allowed).
// The order below first: R, N, 1 with both options; N or R alone with one;
// with neither, down stops at first. Into reverse is refused unless reverse_ok.
template <class RevsFn>
GearChoice decide(const GearboxView& b, std::int32_t held, std::int32_t pending, float over_rev_limit,
                  RevsFn&& revs, const GearOptions& opt = {}) {
    const bool rev = opt.reverse_gear && has_reverse_gear(b);
    const bool neu = opt.neutral_gear;
    GearChoice c;
    if ((held >= b.first && held <= b.top()) || (rev && held == b.reverse) || (neu && held == kNeutral)) {
        c.gear = held;
    } else if (rev && b.engaged == b.reverse) {
        c.gear = b.reverse;
    } else {
        c.gear = b.engaged > b.first ? b.engaged : b.first;
    }
    auto into_reverse = [&] {
        if (opt.reverse_ok) c.gear = b.reverse;
        else ++c.refused;
    };
    for (; pending > 0; --pending) {
        if (!opt.clutch_ok && c.gear != b.top() && !(neu && rev && c.gear == b.reverse)) ++c.ground;
        else if (rev && c.gear == b.reverse) c.gear = neu ? kNeutral : b.first;
        else if (c.gear == kNeutral) c.gear = b.first;
        else if (c.gear < b.top()) ++c.gear;
    }
    for (; pending < 0; ++pending) {
        if (rev && c.gear == b.reverse) continue;
        if (!opt.clutch_ok && !(neu && c.gear == b.first) && (c.gear > b.first || rev)) {
            ++c.ground;
            continue;
        }
        if (c.gear == kNeutral) {
            if (rev) into_reverse();
            continue;
        }
        if (c.gear <= b.first) {
            if (neu) c.gear = kNeutral;
            else if (rev) into_reverse();
            continue;
        }
        const std::optional<float> r = revs(c.gear - 1);
        if (r && *r > over_rev_limit) {
            ++c.refused;
        } else {
            --c.gear;
        }
    }
    return c;
}

// decide() with revs predicted from the ratio table and engine reading.
GearChoice decide(const GearboxView& b, std::int32_t held, std::int32_t pending, float over_rev_limit,
                  std::span<const float> ratios, const EngineReading& e, const GearOptions& opt = {});

// Whether the car is in neutral now: neutral held, or just left for a gear
// other than first (reverse) and that gear not in yet. Neutral holds first, so
// until the shift is done the gearbox is still in first: the drive stays cut
// and the gauge keeps N rather than flashing 1. `was_neutral`: the last step's answer.
inline bool in_neutral(const GearboxView& b, std::int32_t held, bool was_neutral) {
    if (held == kNeutral) return true;
    return was_neutral && held != b.first && b.engaged == b.first;
}

// The driver's gear for the gauge: N in neutral, else the gear actually in (driver_gear).
inline std::int32_t shown_gear(const GearboxView& b, bool neutral) { return neutral ? 0 : driver_gear(b); }

// Whether that was a shift up from one forward gear to another (shift_throttle_cut).
inline bool is_upshift(const GearboxView& b, std::int32_t before, std::int32_t gear) {
    return before >= b.first && gear > before && gear <= b.top();
}

// With the clutch in, the engine turns by itself: its revs say nothing of those after a shift.
// Then the road speed does, by how the wheels last turned the engine. Not thread-safe.
class FreeRevs {
public:
    static constexpr std::uint64_t kSettleMs = 400;  // the clutch let out: until the engine turns with the wheels

    // One update, before any shift. `ratio`: of the gear in, 0 when none is fully in; `road` in m/s.
    void update(std::uint64_t car, float engine, float ratio, float road, bool clutch, std::uint64_t now) {
        if (car != car_) {
            car_ = car;
            per_ratio_ = 0.0f;
            clutch_ms_ = 0;
        }
        if (clutch) clutch_ms_ = now;
        if (!free(now) && ratio > 0.0f && road > 3.0f && engine > 0.0f) per_ratio_ = engine / (ratio * road);
    }
    // Whether the engine turns by itself now, or did a moment ago.
    bool free(std::uint64_t now) const { return clutch_ms_ != 0 && now < clutch_ms_ + kSettleMs; }
    // The revs with that gear in at that speed, as a share of `top`; nullopt = unknown.
    std::optional<float> share(float ratio, float road, float top) const {
        if (!(per_ratio_ > 0.0f) || !(ratio > 0.0f) || !(road >= 0.0f) || !(top > 0.0f)) return std::nullopt;
        return per_ratio_ * ratio * road / top;
    }

private:
    std::uint64_t car_ = 0, clutch_ms_ = 0;
    float per_ratio_ = 0.0f;
};

struct GearLimits {
    std::int32_t highest = 0;
    std::int32_t lowest = 0;
    bool operator==(const GearLimits&) const = default;
};

// The limits to write for the update: the held gear inside what the game
// itself allows (mission caps win).
// Without `reverse_gear`: in first, reverse stays reachable so stopping and
// backing up on LT work as stock.
// With `reverse_gear`: reverse is never reachable from a forward gear (LT only
// brakes); held reverse is locked in, whatever the game's own limits say: it closes
// reverse when it means to drive forwards, as with both triggers pressed.
// Neutral (kNeutral) holds first, with reverse closed.
GearLimits limits_for(const GearboxView& b, std::int32_t gear, bool reverse_gear = false);

// Keeps the gear held in, once it has been in: at a standstill the game puts first in by
// itself, which the limits then undo with a real shift, over and over (1, 2, 1, 2, ...).
// Also keeps the gearbox on the held gear's side of reverse / forwards (reverse_gear). The
// game may change direction by itself (both triggers, the brake at a standstill) past
// the limits, which flashes R and 1 and shifts for real. Once the held side has been
// in, a step that crosses over is to be undone. Not thread-safe.
class SideKeeper {
public:
    // `held_reverse`: the gear held is reverse (neutral counts as forwards, it holds
    // first). `target`: the gear index held, -1 = only keep the side. The gear to put back,
    // or -1 to leave the gearbox be.
    std::int32_t check(const GearboxView& b, std::uint64_t gearbox, bool held_reverse, std::int32_t target = -1);
    void reset() {
        gearbox_ = 0;
        target_ = -1;
    }

private:
    std::uint64_t gearbox_ = 0;  // whose, 0 = none
    bool reverse_ = false;       // the side held
    std::int32_t target_ = -1;   // the gear held
    bool reached_ = false;       // it has been in
    std::int32_t in_ = -1;       // the last gear in on that side, -1 = not reached yet
};

}  // namespace mt
