// From NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
// Pure drivetrain physics & driving assist state machines (no Win32 / VISE):
// Launch Control, Two-Pedal Burnout & Line-Lock, Rev Limiter, Engine Braking,
// Clutch Bite & Rev Retention, Auto-Mode Upgrades, TCS, ESC, Power-Slide
// Protection, Heavy Truck Range & Splitter + Jake Brake, and Struggle Grace.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/config.hpp"

namespace mt {

// ---- Full-duration suppression with post-release grace (carjack / grapple / phone) ----
struct HoldWithGrace {
    bool active = false;
    std::uint64_t release_until_ms = 0;

    bool update(std::uint64_t now_ms, bool raw_active, std::uint64_t grace_ms = 300) {
        if (raw_active) {
            active = true;
            release_until_ms = now_ms + grace_ms;
            return true;
        }
        if (active && now_ms < release_until_ms) {
            return true;
        }
        active = false;
        return false;
    }

    void reset() {
        active = false;
        release_until_ms = 0;
    }
};

// ---- Launch Control ---------------------------------------------------------
struct LaunchOutput {
    bool staged = false;
    bool ready = false;
    bool spool_audio = false;
    float throttle_cap = 1.0f;  // 0..1 cap during staging or controlled launch ramp
    float target_rpm = 0.0f;    // > 0 when holding staging RPM
    float engine_rpm = 0.0f;    // > 0: what to set the engine itself to (the bounce, or a floor so it doesn't bog)
};

struct LaunchController {
    bool staged = false;
    bool releasing = false;
    std::uint64_t launch_started_ms = 0;
    std::uint64_t released_ms = 0;
    std::uint64_t ramp_until_ms = 0;
    float seed_rpm = 0.0f;     // the revs as it began
    float release_rpm = 0.0f;  // those held as it was let go

    LaunchOutput step(LaunchMode mode, float rpm_pct, bool turbo_spool, bool in_first_or_auto, bool parked,
                      bool neutral, float road_speed_ms, float raw_rt, float raw_lt, bool clutch_held, float rpm,
                      float top_rpm, std::uint64_t now_ms, LaunchTrigger trigger = LaunchTrigger::BrakeGas,
                      bool handbrake_held = false);

    void reset() { *this = {}; }
};

// ---- Two-Pedal Burnout & Front-Wheel Line-Lock ------------------------------
struct BurnoutOutput {
    bool active = false;
    bool suppress_reverse = false;   // prevent brake+gas from flipping into reverse
    bool lock_front_wheels = false;  // line-lock: hold FL/FR while letting rear spin
    float rear_gas_floor = 0.0f;
};

BurnoutOutput evaluate_burnout(BurnoutMode mode, bool parked, bool neutral, bool in_reverse, float road_speed_ms,
                               float raw_rt, float raw_lt, bool clutch_held);

// ---- Rev Limiter (Stock / Soft / Hard Cut) ----------------------------------
struct RevLimiterOutput {
    bool cutting = false;
    float throttle_mult = 1.0f;
    float engine_rpm = 0.0f;  // > 0: what to set the engine itself to
    bool pop_trigger = false;
};

struct RevLimiter {
    std::uint64_t next_bounce_ms = 0;
    bool cut_phase = false;

    // `direct`: the engine's speed can be set, so the hard one bounces that and leaves the throttle alone.
    RevLimiterOutput step(RevLimiterMode mode, float rpm, float top_rpm, float raw_rt, std::uint64_t now_ms, bool direct = false);

    void reset() {
        next_bounce_ms = 0;
        cut_phase = false;
    }
};

// ---- Engine Braking & Jake Brake --------------------------------------------
struct EngineBrakeOutput {
    float brake_force = 0.0f;  // 0..0.45 gentle deceleration pedal/retarder
    bool jake_active = false;
    bool jake_pulse = false;
};

EngineBrakeOutput evaluate_engine_braking(EngineBrakeMode mode, bool jake_enabled, bool is_heavy_truck,
                                          bool controlled_mode, bool clutch, bool parked, bool neutral, bool in_reverse,
                                          float raw_rt, float raw_lt, float road_speed_ms, float rpm, float top_rpm,
                                          std::uint64_t now_ms);

// ---- Clutch Bite & Free-Rev Audio Pitch -------------------------------------
struct ClutchBiteState {
    float engagement = 1.0f;  // 0 = fully open, 1 = fully locked
    float free_rev_norm = 0.0f;
    float retained_rpm = 0.0f;
    std::uint64_t shift_hang_until_ms = 0;

    // Updates smooth clutch engagement ramp, RPM retention, and free-rev audio pitch (0..1).
    void step(bool clutch_held, bool neutral, float bite_point, bool rev_retention, float raw_rt, float engine_rpm,
              float top_rpm, float dt_sec);

    // Latches current engine RPM on a manual gear shift for a brief rev-hang window.
    void on_shift(float engine_rpm, std::uint64_t now_ms);

    // Smooth wheel-torque multiplier [0..1] for RAGE kDriveStateClutch (4) during clutch catch.
    float clutch_slip_scale() const;

    // Gentle rev-hang / rev-match throttle floor [0..0.38] to preserve RPM momentum across
    // shifts and clutch launches when rev_retention is enabled (0 when braking or disabled).
    float rev_retention_throttle_floor(bool rev_retention, bool clutch_held, bool braking, float road_speed_ms,
                                       float engine_rpm, float top_rpm, std::uint64_t now_ms) const;

    void reset() {
        engagement = 1.0f;
        free_rev_norm = 0.0f;
        retained_rpm = 0.0f;
        shift_hang_until_ms = 0;
    }
};

// ---- Traction Control (TCS / ASR) & ESC / Power-Slide Protection ------------
struct WheelSpeeds {
    float fl = 0.0f;
    float fr = 0.0f;
    float rl = 0.0f;
    float rr = 0.0f;
    bool valid = false;
};

struct AssistOutput {
    bool tcs_active = false;
    bool esc_active = false;
    bool yield_gear_lock = false;       // Power-Slide Protection: let gearbox yield during big slide
    float throttle_cap = 1.0f;          // 0..1 combined TCS/ESC throttle trim
    std::uint8_t brake_wheel_mask = 0;  // bit0=FL, bit1=FR, bit2=RL, bit3=RR
    float brake_wheel_strength = 0.0f;  // 0..1 per-wheel angular speed clamp
};

AssistOutput evaluate_driving_assists(AssistLevel tcs, AssistLevel esc, bool power_slide_protect, bool burnout_active,
                                      float road_speed_ms, float raw_rt, float drift_angle_deg, float lateral_vel,
                                      const WheelSpeeds& wheels);

// ---- Heavy Truck Range & Splitter Multiplier --------------------------------
inline float truck_final_drive_multiplier(TruckMode mode, bool is_heavy_truck, bool low_range, bool split_hi) {
    if (mode == TruckMode::Off) return 1.0f;
    if (mode == TruckMode::Auto && !is_heavy_truck) return 1.0f;
    float mult = low_range ? 1.55f : 1.0f;
    if (split_hi) mult *= 0.88f;
    return mult;
}

// ---- Automatic while armed (auto_switch_weapon_manual) ----------------------
struct WeaponSwitch {
    bool took = false;     // manual was on, and goes back on once the weapon is away
    bool refused = false;  // the player switched back to manual with it out: left alone until it is away
    std::uint64_t away_ms = 0;

    // Whether to flip manual and automatic now.
    bool step(bool enabled, bool armed, bool manual, std::uint64_t now_ms) {
        if (enabled && armed) {
            away_ms = 0;
            if (!manual) return false;
            if (took) {
                took = false;
                refused = true;
            }
            if (refused) return false;
            return took = true;
        }
        // Not for a moment's answer.
        if (away_ms == 0) away_ms = now_ms;
        if (enabled && now_ms - away_ms < 400) return false;
        refused = false;
        const bool back = took && !manual;
        took = false;
        return back;
    }
};

// ---- Automatic Mode Temporary Manual Override -------------------------------
struct AutoTempManual {
    std::int32_t gear = 0;  // 0 = pure auto, > 0 = held driver gear
    std::uint64_t last_input_ms = 0;

    std::int32_t step(bool enabled, bool is_manual_mode, std::int32_t shift_delta, std::int32_t current_gear,
                      std::int32_t max_gear, float road_speed_ms, float raw_rt, std::uint64_t now_ms);

    void reset() {
        gear = 0;
        last_input_ms = 0;
    }
};

}  // namespace mt
