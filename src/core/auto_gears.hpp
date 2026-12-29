// The optional features that work on the gearbox: automatic with a selector (P, R, N, D),
// automatic's own gears held or hurried, and the heavy trucks' extra ratios. The ideas are
// NativeTransmission's by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "core/config.hpp"
#include "core/gear_logic.hpp"

namespace mt {

// ---- P, R, N, D (real_auto_mode) ----

// Held like kNeutral, and the car stands still by itself.
inline constexpr std::int32_t kPark = -3;

// The selector's place after `pending` presses (+ towards D, - towards P). D is held as first gear,
// whatever forward gear the gearbox picks. Into P and R only when `slow` (nearly stopped), and R only
// if the car has one. `held`: as in decide(); none held yet: R if the car is in it, else D.
inline GearChoice select_prnd(const GearboxView& b, std::int32_t held, std::int32_t pending, bool slow) {
    const bool rev = has_reverse_gear(b);
    enum : int { P, R, N, D };
    int at = held == kPark ? P : held == kNeutral ? N : rev && held == b.reverse ? R : D;
    if (held == -1 && rev && b.engaged == b.reverse) at = R;
    GearChoice c;
    for (; pending > 0; --pending)
        if (at < D) at += at == P && !rev ? 2 : 1;
    for (; pending < 0; ++pending) {
        if (at == P) continue;
        if (at != D && !slow) {
            ++c.refused;
            continue;
        }
        at -= at == N && !rev ? 2 : 1;
    }
    c.gear = at == P ? kPark : at == R ? b.reverse : at == N ? kNeutral : b.first;
    return c;
}

// The limits that leave the gearbox its choice among the forward gears.
inline GearLimits forward_limits(const GearboxView& b) { return {std::max(b.highest, b.first), b.first}; }

// key_park: into P, or out of it into D. Into P only when `slow`.
inline GearChoice toggle_park(const GearboxView& b, std::int32_t held, bool slow) {
    if (held == kPark) return {b.first};
    if (slow) return {kPark};
    GearChoice c{held};
    c.refused = 1;
    return c;
}

// auto_hold_gear: the limits with the throttle let go. No gear up; with LockGear none down either while
// the revs (a share of the limiter) are well above idle. nullopt: the gearbox is free.
inline std::optional<GearLimits> coasting_limits(HoldGear mode, const GearboxView& b, float throttle, float speed, float revs) {
    if (mode == HoldGear::Off || throttle >= 0.05f || !(speed > 4.0f) || b.engaged < b.first || b.engaged > b.top()) return std::nullopt;
    return GearLimits{b.engaged, mode == HoldGear::LockGear && revs >= 0.28f ? b.engaged : std::min(b.lowest, b.engaged)};
}

// auto_fast_shifts: the gear to put in at once, or -1: one step towards the one wanted, and
// then none for a moment, so it can't hunt. Not thread-safe.
class FastShift {
public:
    std::int32_t next(const GearboxView& b, std::uint64_t now) {
        if (b.wanted == b.engaged || b.wanted < b.first || b.engaged < b.first || b.wanted > b.top() || b.engaged > b.top()) return -1;
        if (last_ != 0 && now - last_ < 140) return -1;
        last_ = now;
        return b.engaged + (b.wanted > b.engaged ? 1 : -1);
    }

private:
    std::uint64_t last_ = 0;
};

// auto_downshift_first: whether to go into first by itself, just before the engine would stall.
// `idles_at`: the speed at which the gear in idles, 0 = unknown.
inline bool drops_to_first(std::int32_t held, std::int32_t first, float speed, float idles_at) {
    return held > first && speed >= 0.0f && speed < std::fmax(1.0f, std::fmin(0.65f * idles_at, 5.0f));
}

// ---- Truck ranges (truck_range_splitter) ----

// The final drive as the game has it, for each gearbox it was changed in. Not thread-safe.
class FinalDrives {
public:
    // What to write in a gearbox whose final drive now reads `now`, for that multiple of the
    // game's own. 1 gives the game's own back, and forgets the gearbox.
    float apply(std::uintptr_t gearbox, float now, float times) {
        Slot* s = find(gearbox);
        // Not as we left it: the game wrote its own, or the address is another car's now.
        const float own = s != nullptr && std::fabs(now - s->written) < 1e-4f ? s->own : now;
        if (!(own > 0.05f && own < 100.0f) || std::fabs(times - 1.0f) < 1e-4f) {
            if (s != nullptr) *s = {};
            return own;
        }
        if (s == nullptr) s = find(0);
        if (s == nullptr) return now;  // full: leave it be
        *s = {gearbox, own, own * times};
        return s->written;
    }
    bool has(std::uintptr_t gearbox) const {
        for (const Slot& s : slots_)
            if (s.gearbox == gearbox && gearbox != 0) return true;
        return false;
    }

private:
    struct Slot {
        std::uintptr_t gearbox = 0;
        float own = 0.0f, written = 0.0f;
    };
    Slot* find(std::uintptr_t gearbox) {
        for (Slot& s : slots_)
            if (s.gearbox == gearbox) return &s;
        return nullptr;
    }
    std::array<Slot, 4> slots_{};
};

}  // namespace mt
