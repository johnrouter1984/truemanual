#include "core/gear_logic.hpp"

#include <algorithm>
#include <cmath>

namespace mt {

bool is_sane(const GearboxView& b) {
    return has_sane_gears(b) && b.highest < b.count && b.lowest >= 0 && b.lowest <= b.highest;
}

bool has_sane_gears(const GearboxView& b) {
    return b.count >= 2 && b.count <= 16 && b.first >= 0 && b.first < b.count && b.engaged >= 0 && b.engaged < b.count;
}

std::int32_t driver_gear(const GearboxView& b) {
    if (b.reverse >= 0 && b.engaged == b.reverse) return -1;
    if (b.engaged < b.first) return 0;
    return b.engaged - b.first + 1;
}

bool is_trusted(const EngineReading& e, float engaged_ratio) {
    return engaged_ratio > 0.0f && e.top > e.idle && e.idle > 0.0f && e.speed >= 0.0f &&
           e.speed <= 1.5f * e.top;
}

std::optional<float> revs_share_after(const GearboxView& b, std::span<const float> ratios,
                                      const EngineReading& e, std::int32_t to) {
    if (b.engaged < 0 || static_cast<std::size_t>(b.engaged) >= ratios.size()) return std::nullopt;
    if (to < 0 || static_cast<std::size_t>(to) >= ratios.size()) return std::nullopt;
    const float now = ratios[static_cast<std::size_t>(b.engaged)];
    const float r = ratios[static_cast<std::size_t>(to)];
    if (!is_trusted(e, now) || !(r > 0.0f)) return std::nullopt;
    const float share = e.speed * r / now / e.top;
    if (!std::isfinite(share)) return std::nullopt;
    return share;
}

GearChoice decide(const GearboxView& b, std::int32_t held, std::int32_t pending, float over_rev_limit,
                  std::span<const float> ratios, const EngineReading& e, const GearOptions& opt) {
    return decide(
        b, held, pending, over_rev_limit, [&](std::int32_t g) { return revs_share_after(b, ratios, e, g); }, opt);
}

GearLimits limits_for(const GearboxView& b, std::int32_t gear, bool reverse_gear) {
    if (reverse_gear && has_reverse_gear(b) && gear == b.reverse)
        return {b.reverse, b.reverse};
    const bool neutral = gear == kNeutral;
    if (neutral) gear = b.first;
    const std::int32_t lo = std::max(b.lowest, b.first);
    const std::int32_t hi = std::max(b.highest, b.first);
    gear = std::clamp(gear, lo, std::max(lo, hi));
    const bool keep_reverse = !reverse_gear && !neutral && gear == b.first && b.reverse >= 0 && b.reverse < b.first;
    return {gear, keep_reverse ? std::min(b.lowest, b.reverse) : gear};
}

std::int32_t SideKeeper::check(const GearboxView& b, std::uint64_t gearbox, bool held_reverse, std::int32_t target) {
    if (target < 0 || target >= b.count || target != target_ || gearbox != gearbox_) reached_ = false;
    target_ = target;
    if (target >= 0 && target < b.count) {
        reached_ = reached_ || b.engaged == target;
        if (reached_ && (b.engaged != target || b.wanted != target)) return target;
    }
    if (!has_reverse_gear(b)) {
        gearbox_ = gearbox;
        in_ = -1;
        return -1;
    }
    if (gearbox != gearbox_ || held_reverse != reverse_) {
        gearbox_ = gearbox;
        reverse_ = held_reverse;
        in_ = -1;
    }
    if (held_reverse ? b.engaged == b.reverse : b.engaged >= b.first) {
        in_ = b.engaged;
        // In gear, but the game is on its way across: stay.
        const bool leaving = held_reverse ? b.wanted >= b.first : b.wanted == b.reverse;
        return leaving ? in_ : -1;
    }
    return in_ >= 0 && in_ < b.count ? in_ : -1;
}

}  // namespace mt
