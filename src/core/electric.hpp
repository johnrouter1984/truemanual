// Electric cars as real ones are (realistic_electric): one gear forwards, no clutch, nothing to stall, wear or cut
// out, and the motor slows the car as the throttle is let go.
#pragma once

#include <algorithm>
#include <cmath>

#include "core/config.hpp"
#include "core/gear_logic.hpp"

namespace mt {

// The settings as they apply to one: what only an engine or a gearbox has is off.
inline Config electric_version(Config c) {
    c.use_clutch = c.clutch_needed = false;
    c.clutch_bite = 0.0f;
    c.stall_engine = c.engine_damage = false;
    c.rev_retention = c.shift_throttle_cut = c.auto_downshift_first = false;
    c.rev_limiter = RevLimiterMode::Stock;
    c.engine_braking = EngineBrakeMode::Off;  // RegenBrake instead
    c.truck_range_splitter = TruckMode::Off;
    c.jake_brake = false;
    return c;
}

// Its gearbox as the driver has it: 1 is the top. Should the game give the car more gears, it changes them itself.
inline GearboxView one_speed_view(GearboxView b) {
    b.count = std::min(b.count, b.first + 1);
    b.engaged = std::min(b.engaged, b.first);
    b.wanted = std::min(b.wanted, b.first);
    return b;
}

// How far the motor brakes the car, as a share of the brake pedal: full with the throttle let go, fading in over the
// last of its travel and out before the car stands still, and less at high speed, where the motor's power is the limit.
class RegenBrake {
public:
    // `strength` 0..1 (regen_strength), `road` in m/s.
    float step(float strength, float rt, float road, float dt) {
        constexpr float kMost = 0.5f, kLast = 0.10f, kFrom = 1.5f, kFull = 7.0f, kPowerSpeed = 30.0f, kPerSec = 4.0f;
        float want = 0.0f;
        if (strength > 0.0f && std::isfinite(rt) && std::isfinite(road) && road > kFrom) {
            want = kMost * std::min(strength, 1.0f) * std::clamp(1.0f - rt / kLast, 0.0f, 1.0f) *
                   std::clamp((road - kFrom) / (kFull - kFrom), 0.0f, 1.0f) * std::min(1.0f, kPowerSpeed / road);
        }
        // It comes in smoothly and goes at once.
        now_ = std::min(want, now_ + kPerSec * kMost * std::clamp(dt, 0.0f, 0.1f));
        return now_;
    }
    void reset() { now_ = 0.0f; }

private:
    float now_ = 0.0f;
};

}  // namespace mt
