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
    bool operator==(const GearChoice&) const = default;
};

// Whether reverse can be picked as a gear in manual: the gearbox has one, below first.
inline bool has_reverse_gear(const GearboxView& b) { return b.reverse >= 0 && b.reverse < b.first; }

// The gear to hold after `pending` shifts (+ up, - down). `held` is the gear
// held so far, or anything outside [first, top] (and not reverse) for none
// (then the engaged gear: reverse if in reverse, else at least first). Up stops
// at top, down at first; a downshift landing above `over_rev_limit` x top revs
// is refused. `revs(g)` gives gear g's revs share (std::optional<float>,
// nullopt = unknown = allowed).
// With `reverse_gear`, reverse is one step below first (down from first, up
// back to first); going down into it is refused unless `reverse_ok` (the car
// is slow enough).
template <class RevsFn>
GearChoice decide(const GearboxView& b, std::int32_t held, std::int32_t pending, float over_rev_limit,
                  RevsFn&& revs, bool reverse_gear = false, bool reverse_ok = true) {
    const bool rev = reverse_gear && has_reverse_gear(b);
    GearChoice c;
    if ((held >= b.first && held <= b.top()) || (rev && held == b.reverse)) {
        c.gear = held;
    } else if (rev && b.engaged == b.reverse) {
        c.gear = b.reverse;
    } else {
        c.gear = b.engaged > b.first ? b.engaged : b.first;
    }
    for (; pending > 0; --pending) {
        if (rev && c.gear == b.reverse) c.gear = b.first;
        else if (c.gear < b.top()) ++c.gear;
    }
    for (; pending < 0; ++pending) {
        if (rev && c.gear == b.reverse) continue;
        if (c.gear <= b.first) {
            if (!rev) continue;
            if (reverse_ok) c.gear = b.reverse;
            else ++c.refused;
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
                  std::span<const float> ratios, const EngineReading& e, bool reverse_gear = false,
                  bool reverse_ok = true);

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
// brakes); held reverse is locked in, unless the game itself forbids it (then first).
GearLimits limits_for(const GearboxView& b, std::int32_t gear, bool reverse_gear = false);

}  // namespace mt
