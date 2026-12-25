#include "core/triggers.hpp"

#include <cmath>

namespace mt {

TriggersOut map_triggers(const TriggersIn& in) {
    // Stopped, the brake alone would change direction; with the throttle it holds.
    const bool burnout = in.rt > kThrottlePressed && !in.no_drive;
    const bool cut_brake = in.stopped && !burnout;
    const bool against = in.reverse ? in.rolling > 0 : in.rolling < 0;
    TriggersOut out;
    if (against && !burnout && (in.lt > kBrakePressed || !(in.rt > kThrottlePressed))) {
        const float brake = cut_brake ? 0.0f : in.lt;
        (in.rolling < 0 ? out.rt : out.lt) = brake;
        return out;
    }
    if (in.reverse) {
        out.lt = in.rt;
        out.rt = cut_brake ? 0.0f : in.lt;
    } else {
        out.lt = cut_brake ? 0.0f : in.lt;
        out.rt = in.rt;
    }
    return out;
}

bool hold_brake(bool was, float lt, float rt, float speed, bool no_drive) {
    return lt > kBrakePressed && (no_drive || !(rt > kThrottlePressed)) && speed < (was ? 2.0f * kStoppedSpeed : kStoppedSpeed);
}

float hold_speed(float v, float dt) {
    const float step = 8.0f * (dt > 0.0f && dt < 0.1f ? dt : 0.016f);
    return std::fabs(v) <= step ? 0.0f : v - std::copysign(step, v);
}

std::optional<float> forward_speed(const Vec3& facing, const Vec3& velocity) {
    const float length = std::sqrt(facing.x * facing.x + facing.y * facing.y + facing.z * facing.z);
    if (!(length > 0.5f && length < 2.0f)) return std::nullopt;  // it is a unit vector
    const float v = (facing.x * velocity.x + facing.y * velocity.y + facing.z * velocity.z) / length;
    if (!(std::fabs(v) < 1000.0f)) return std::nullopt;
    return v;
}

bool dropping(const Vec3& facing, const Vec3& velocity, float forward_speed) {
    return std::fabs(velocity.z - facing.z * forward_speed) > 0.12f;
}

int rolling_from(int was, float v) {
    if (v > (was > 0 ? 0.5f : 1.0f)) return 1;
    if (v < (was < 0 ? -0.5f : -1.0f)) return -1;
    return 0;
}

}  // namespace mt
