// Electric cars as real ones are (realistic_electric): a selector and no gears to shift, no creep, nothing of an
// engine, and the motor slows the car as the throttle is let go. Their modes: SharedState::set_electric.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/config.hpp"
#include "core/shared_state.hpp"

namespace mt {

// The settings as they apply to one: what only an engine or a gearbox has is off.
inline Config electric_version(Config c) {
    c.idle_creep = false;
    c.use_clutch = c.clutch_needed = false;
    c.clutch_bite = 0.0f;
    c.stall_engine = c.engine_damage = false;
    c.rev_retention = c.shift_throttle_cut = false;
    c.rev_limiter = RevLimiterMode::Stock;
    c.engine_braking = EngineBrakeMode::Off;  // RegenBrake instead
    c.free_rev_audio = c.launch_turbo_spool = false;
    // No gears to hold, hurry or pick, so no manual for a weapon to switch off either.
    c.auto_sport_mode = c.auto_fast_shifts = c.auto_temp_manual = c.auto_downshift_first = false;
    c.auto_hold_gear = HoldGear::Off;
    c.auto_switch_weapon_manual = false;
    c.truck_range_splitter = TruckMode::Off;
    c.jake_brake = false;
    c.exhaust_pops = c.overrun_burble = false;
    c.exhaust_flames = ExhaustFlameMode::Off;
    c.exhaust_smoke = ExhaustSmokeMode::Off;
    c.exhaust_volume_boost = 0.0f;
    c.hud_shift_preview = c.hud_boost_gauge = c.hud_engine_sensors = false;
    return c;
}

// Tells the mode switch whether the car driven is an electric one. One thread.
class ElectricWatch {
public:
    // Every tick at the wheel. `looked`: the game's word on it was got, at any time since getting in.
    void drive(SharedState& s, std::uint64_t lo, std::uint64_t hi, bool looked, bool electric, bool realistic) {
        // Until known a new car is taken for one with an engine, and this one for what it was.
        const bool told = told_ && lo_ == lo && hi_ == hi;
        if (!looked && told) return;
        s.set_electric(looked && electric && realistic, told);
        told_ = looked;
        lo_ = lo;
        hi_ = hi;
    }
    // Out of the car. After everyone knows it: the gearbox may still run, and must not be taken for one in manual.
    void leave(SharedState& s) {
        told_ = false;
        s.set_electric(false, false);
    }

private:
    bool told_ = false;
    std::uint64_t lo_ = 0, hi_ = 0;
};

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
