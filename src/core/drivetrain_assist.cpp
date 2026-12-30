// From NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
#include "core/drivetrain_assist.hpp"

namespace mt {

namespace {

struct LaunchProfile {
    std::uint64_t ramp_ms;
    float throttle_floor;
    // How long the revs are kept up after the start, and until what speed (m/s).
    float hold_ms, fade_ms, speed_ms, peak;
};
LaunchProfile launch_profile(LaunchMode mode) {
    if (mode == LaunchMode::Sport) return {500, 0.88f, 280.0f, 380.0f, 13.0f, 0.94f};
    if (mode == LaunchMode::Aggressive) return {200, 1.00f, 440.0f, 460.0f, 16.0f, 1.00f};
    return {900, 0.70f, 150.0f, 300.0f, 10.0f, 0.85f};
}

// The revs while held: up to the target, then a bounce just below it.
float staged_rpm(float seed, float idle, float target, float top, std::uint64_t elapsed) {
    const float first = std::clamp(seed, idle, target);
    const auto rise = static_cast<std::uint64_t>(std::ceil((target - first) / 8.0f));
    if (elapsed < rise) return first + 8.0f * static_cast<float>(elapsed);
    const float at = static_cast<float>((elapsed - rise) % 65) / 65.0f;
    const float wave = at < 0.30f ? at / 0.30f : (1.0f - at) / 0.70f;
    return target - std::min(top * 0.03f, target - idle) * wave;
}

// The least revs after the start, 0 = over.
float release_floor(const LaunchProfile& p, float target, float idle, float top, float speed, std::uint64_t elapsed) {
    const float t = std::max((static_cast<float>(elapsed) - p.hold_ms) / p.fade_ms, (speed - 0.65f * p.speed_ms) / (0.35f * p.speed_ms));
    if (t >= 1.0f) return 0.0f;
    const float u = std::max(0.0f, t), peak = std::min(target * p.peak, top * 0.96f);
    return std::max(idle, peak - (peak - idle) * u * u * (3.0f - 2.0f * u));
}

}  // namespace

LaunchOutput LaunchController::step(LaunchMode mode, float rpm_pct, bool turbo_spool, bool in_first_or_auto,
                                    bool parked, bool neutral, float road_speed_ms, float raw_rt, float raw_lt,
                                    bool clutch_held, float rpm, float top_rpm, std::uint64_t now_ms,
                                    LaunchTrigger trigger, bool handbrake_held) {
    LaunchOutput out{};
    if (mode == LaunchMode::Off || parked || neutral || !in_first_or_auto || top_rpm <= 100.0f) {
        reset();
        return out;
    }

    const float idle = std::min(850.0f, top_rpm * 0.15f);
    const float target = std::clamp(top_rpm * std::clamp(rpm_pct, 0.30f, 0.90f), idle, top_rpm);
    const bool held = clutch_held || (trigger == LaunchTrigger::HandbrakeGas ? handbrake_held : raw_lt >= 0.40f);
    if (held && raw_rt >= 0.45f && road_speed_ms <= (staged ? 3.5f : 2.5f)) {
        if (!staged) {
            reset();
            staged = true;
            launch_started_ms = now_ms;
            seed_rpm = std::isfinite(rpm) ? rpm : idle;
        }
        out.staged = true;
        out.target_rpm = target;
        out.engine_rpm = staged_rpm(seed_rpm, idle, target, top_rpm, now_ms >= launch_started_ms ? now_ms - launch_started_ms : 0);
        out.ready = rpm >= target * 0.88f;
        out.spool_audio = turbo_spool && out.ready;
        out.throttle_cap = rpm >= target * 1.01f ? 0.0f : rpm >= target * 0.96f ? 0.15f : rpm >= target * 0.88f ? 0.45f : 1.0f;
        return out;
    }

    const LaunchProfile p = launch_profile(mode);
    if (staged) {
        staged = false;
        if (raw_rt >= 0.35f) {
            releasing = true;
            released_ms = now_ms;
            release_rpm = target;
            ramp_until_ms = now_ms + p.ramp_ms;
        }
    }
    if (releasing) {
        const float floor = raw_rt < 0.35f || raw_lt >= 0.15f || now_ms < released_ms
                                ? 0.0f
                                : release_floor(p, release_rpm, idle, top_rpm, road_speed_ms, now_ms - released_ms);
        releasing = floor > 0.0f;
        if (releasing && rpm < floor && !clutch_held) out.engine_rpm = floor;
    }
    if (now_ms < ramp_until_ms && raw_rt >= 0.25f) {
        const float left = std::clamp(static_cast<float>(ramp_until_ms - now_ms) / static_cast<float>(p.ramp_ms), 0.0f, 1.0f);
        out.throttle_cap = 1.0f - (1.0f - p.throttle_floor) * left;
    }
    return out;
}

BurnoutOutput evaluate_burnout(BurnoutMode mode, bool parked, bool neutral, bool in_reverse, float road_speed_ms,
                               float raw_rt, float raw_lt, bool clutch_held) {
    BurnoutOutput out{};
    if (mode == BurnoutMode::Off || parked || neutral || in_reverse || clutch_held) return out;
    const bool both_pedals = raw_rt >= 0.65f && raw_lt >= 0.55f;
    const bool low_speed = road_speed_ms <= 6.5f;  // allow rolling into a burnout up to ~14 mph
    if (both_pedals && low_speed) {
        out.active = true;
        out.suppress_reverse = true;
        out.lock_front_wheels = (mode == BurnoutMode::LineLock);
        out.rear_gas_floor = raw_rt;
    }
    return out;
}

RevLimiterOutput RevLimiter::step(RevLimiterMode mode, float rpm, float top_rpm, float raw_rt, std::uint64_t now_ms,
                                  bool direct) {
    RevLimiterOutput out{};
    if (mode == RevLimiterMode::Stock || top_rpm <= 100.0f || raw_rt < 0.15f) {
        cut_phase = false;
        return out;
    }
    const float share = rpm / top_rpm;
    if (mode == RevLimiterMode::Soft) {
        // Progressive smooth taper below redline (91%..94%) so revs hold steadily without
        // harsh bouncing and stay safely below the 94% redline engine-wear threshold.
        if (share >= 0.91f) {
            out.cutting = true;
            const float over = std::clamp((share - 0.91f) / 0.03f, 0.0f, 1.0f);
            out.throttle_mult = 1.0f - 0.92f * over;
        }
        if (direct && rpm > top_rpm) out.engine_rpm = top_rpm;
        return out;
    }
    // The engine itself bounces between 100% and 93%, with the throttle left alone.
    if (direct) {
        if (share < 0.92f) cut_phase = false;
        if (share < 0.99f && !(cut_phase && now_ms < next_bounce_ms)) return out;
        if (now_ms >= next_bounce_ms) {
            cut_phase = !cut_phase;
            next_bounce_ms = now_ms + (cut_phase ? 55u : 45u);
            if (!cut_phase) out.pop_trigger = true;
        }
        out.cutting = true;
        out.engine_rpm = cut_phase ? top_rpm * 0.93f : top_rpm;
        return out;
    }
    // Hard cut: crisp rhythmic fuel/ignition bounce at >= 95.5% redline (75 ms cut / 65 ms power).
    if (share >= 0.955f) {
        if (now_ms >= next_bounce_ms) {
            cut_phase = !cut_phase;
            next_bounce_ms = now_ms + (cut_phase ? 75u : 65u);
            if (!cut_phase) out.pop_trigger = true;
        }
        out.cutting = cut_phase;
        out.throttle_mult = cut_phase ? 0.0f : 1.0f;
    } else if (share < 0.90f) {
        cut_phase = false;
    }
    return out;
}

EngineBrakeOutput evaluate_engine_braking(EngineBrakeMode mode, bool jake_enabled, bool is_heavy_truck,
                                          bool controlled_mode, bool clutch, bool parked, bool neutral, bool in_reverse,
                                          float raw_rt, float raw_lt, float road_speed_ms, float rpm, float top_rpm,
                                          std::uint64_t now_ms) {
    EngineBrakeOutput out{};
    if (parked || neutral || clutch || in_reverse || raw_rt >= 0.06f || raw_lt >= 0.08f) return out;
    if (road_speed_ms < 2.5f || top_rpm <= 100.0f) return out;

    const float rpm_share = std::clamp(rpm / top_rpm, 0.0f, 1.2f);
    if (jake_enabled && is_heavy_truck && road_speed_ms >= 5.0f && rpm_share >= 0.30f) {
        out.jake_active = true;
        out.jake_pulse = ((now_ms / 65u) % 2u) == 0u;
        const float base_force = std::clamp(0.18f + 0.25f * rpm_share, 0.0f, 0.45f);
        out.brake_force = out.jake_pulse ? base_force : (base_force * 0.72f);
        return out;
    }

    if (mode == EngineBrakeMode::Off || !controlled_mode) return out;
    if (rpm_share < 0.28f) return out;
    const float base = (mode == EngineBrakeMode::Strong) ? 0.24f : 0.11f;
    out.brake_force = std::clamp(base * ((rpm_share - 0.25f) / 0.75f), 0.0f, 0.32f);
    return out;
}

void ClutchBiteState::step(bool clutch_held, bool neutral, float bite_point, bool rev_retention, float /*raw_rt*/,
                           float engine_rpm, float top_rpm, float dt_sec) {
    const float dt = std::clamp(dt_sec, 0.001f, 0.1f);
    const float bite = std::clamp(bite_point, 0.10f, 0.90f);
    // Match the game's engine audio mixer: 0.0 = idle, 1.0 = redline.
    const float idle_rpm = (top_rpm > 100.0f) ? std::min(850.0f, top_rpm * 0.15f) : 800.0f;
    const float live_norm =
        (top_rpm > idle_rpm + 100.0f) ? std::clamp((engine_rpm - idle_rpm) / (top_rpm - idle_rpm), 0.0f, 1.0f) : 0.0f;
    if (clutch_held || neutral) {
        // Fast disengagement
        engagement = std::max(0.0f, engagement - dt * 12.0f);
        // Track actual engine RPM so Park/Neutral/Clutch/Launch rev audio matches the tachometer 1:1
        // instead of jumping straight to redline on pedal input.
        const float rate = (live_norm > free_rev_norm) ? 14.0f : (rev_retention ? 4.5f : 11.0f);
        free_rev_norm += (live_norm - free_rev_norm) * std::min(1.0f, dt * rate);
        if (top_rpm > 100.0f) {
            if (rev_retention) {
                const float decayed = std::max(idle_rpm, retained_rpm - top_rpm * 0.35f * dt);
                retained_rpm = std::max(engine_rpm, decayed);
            } else {
                retained_rpm = engine_rpm;
            }
        }
    } else {
        // Progressive re-engagement scaled by bite point:
        // bite=0.10 -> crisp ~0.08 s lockup (rate 12.5/s); bite=0.35 -> ~0.22 s; bite=0.90 -> ~0.56 s slip.
        const float t = (bite - 0.10f) / 0.80f;
        const float catch_sec = 0.08f + t * 0.48f;
        const float engage_rate = 1.0f / catch_sec;
        engagement = std::min(1.0f, engagement + dt * engage_rate);
        free_rev_norm += (live_norm - free_rev_norm) * std::min(1.0f, dt * 12.0f);
        if (rev_retention && top_rpm > 100.0f) {
            const float decayed = std::max(idle_rpm, retained_rpm - top_rpm * 0.55f * dt);
            retained_rpm = std::max(engine_rpm, decayed);
        } else {
            retained_rpm = engine_rpm;
        }
    }
}

void ClutchBiteState::on_shift(float engine_rpm, std::uint64_t now_ms) {
    if (std::isfinite(engine_rpm) && engine_rpm > 0.0f) {
        retained_rpm = std::max(retained_rpm, engine_rpm);
    }
    shift_hang_until_ms = now_ms + 350u;
}

float ClutchBiteState::clutch_slip_scale() const {
    if (engagement >= 0.995f) return 1.0f;
    if (engagement <= 0.005f) return 0.0f;
    // Smooth friction-zone S-curve (starts biting gently at 0.12 and locks cleanly at 1.0).
    const float u = std::clamp(engagement, 0.0f, 1.0f);
    const float s = u * u * (3.0f - 2.0f * u);
    return std::clamp(0.12f + 0.88f * s, 0.0f, 1.0f);
}

float ClutchBiteState::rev_retention_throttle_floor(bool rev_retention, bool clutch_held, bool braking,
                                                    float road_speed_ms, float engine_rpm, float top_rpm,
                                                    std::uint64_t now_ms) const {
    if (!rev_retention || braking || top_rpm <= 100.0f || !std::isfinite(engine_rpm)) return 0.0f;
    const bool in_shift_hang = now_ms < shift_hang_until_ms;
    const bool slipping_catch = !clutch_held && engagement < 0.95f;
    const bool active = in_shift_hang || slipping_catch || (clutch_held && road_speed_ms > 0.5f);
    if (!active) return 0.0f;
    const float target = std::min(retained_rpm, top_rpm * 0.90f);
    const float deficit = target - engine_rpm;
    if (deficit <= 150.0f) return 0.0f;
    const float frac = std::clamp(deficit / (top_rpm * 0.45f), 0.0f, 1.0f);
    return std::clamp(0.08f + 0.30f * frac, 0.0f, 0.38f);
}

AssistOutput evaluate_driving_assists(AssistLevel esc, bool power_slide_protect, bool burnout_active,
                                      float road_speed_ms, float drift_angle_deg, float lateral_vel) {
    AssistOutput out{};
    if (burnout_active) return out;

    const float abs_angle = std::fabs(drift_angle_deg);

    // ESC / ESP (yaw / drift angle stabilization + per-wheel outer brake intervention)
    if (esc != AssistLevel::Off && road_speed_ms >= 5.0f) {
        const float angle_thresh = (esc == AssistLevel::Sport) ? 16.0f : 8.0f;
        if (abs_angle > angle_thresh) {
            out.esc_active = true;
            const float sev = std::clamp((abs_angle - angle_thresh) / 22.0f, 0.0f, 1.0f);
            const float cap = (esc == AssistLevel::Sport) ? (1.0f - 0.50f * sev) : (1.0f - 0.85f * sev);
            out.throttle_cap = std::min(out.throttle_cap, std::max(0.10f, cap));
            // Brake the outer front wheel to counter-yaw the slide: the one on the side it slides to (+ is right)
            out.brake_wheel_mask = (lateral_vel >= 0.0f) ? 0x02u : 0x01u;  // FR or FL
            out.brake_wheel_strength = std::clamp(0.25f + 0.65f * sev, 0.0f, 0.90f);
        }
    }

    // Power-Slide Protection (yields forced gear lock & trims torque in deep slide)
    if (power_slide_protect && road_speed_ms >= 6.0f && abs_angle >= 18.0f) {
        out.yield_gear_lock = true;
        out.throttle_cap = std::min(out.throttle_cap, 0.45f);
    }

    return out;
}

namespace {

constexpr float kMphPerMps = 2.2369363f;

struct DriftAssistTuning {
    float start_deg;
    float full_deg;
    float least_power;
    float least_steer;
};

DriftAssistTuning drift_assist_tuning(DriftAssistLevel level) noexcept {
    if (level == DriftAssistLevel::Light) return {45.0f, 75.0f, 0.70f, 0.85f};
    if (level == DriftAssistLevel::Strong) return {25.0f, 45.0f, 0.30f, 0.45f};
    return {35.0f, 60.0f, 0.50f, 0.65f};  // Balanced (DriveLab default level 3)
}

bool tcs_wheel_eligible(const WheelSample& w) noexcept {
    return w.valid && w.driven && w.grounded && std::isfinite(w.longitudinal_mps) && std::isfinite(w.rolling_mps) &&
           w.longitudinal_mps >= -0.3f && w.rolling_mps >= 0.0f;
}

}  // namespace

TcsOutput TractionControlState::step(AssistLevel level, bool burnout_active, float raw_rt, const WheelSpeeds& wheels,
                                     float dt_sec) {
    TcsOutput out{};
    if (burnout_active || !std::isfinite(dt_sec) || dt_sec <= 0.0f || dt_sec > 0.2f) {
        reset();
        return out;
    }

    float worst_slip = 0.0f;
    float min_driven_speed = 1e9f;
    int eligible = 0;
    const std::size_t n = std::min<std::size_t>(wheels.sample_count, wheels.samples.size());
    for (std::size_t i = 0; i < n; ++i) {
        const WheelSample& w = wheels.samples[i];
        if (!tcs_wheel_eligible(w)) continue;
        const float road = std::max(0.0f, w.longitudinal_mps);
        const float rolling = std::max(0.0f, w.rolling_mps);
        const float slip = std::clamp(std::max(0.0f, rolling - road) / std::max(0.5f, rolling), 0.0f, 1.0f);
        worst_slip = std::max(worst_slip, slip);
        min_driven_speed = std::min(min_driven_speed, road);
        ++eligible;
    }
    out.worst_slip = worst_slip;

    if (level == AssistLevel::Off || !std::isfinite(raw_rt) || raw_rt <= 0.05f || eligible == 0) {
        reset();
        return out;
    }
    // Standing-launch exemption below 20 MPH so launches never bog artificially.
    if (min_driven_speed * kMphPerMps < 20.0f) {
        reset();
        return out;
    }

    const float target = (level == AssistLevel::Sport) ? 0.28f : 0.14f;
    const float error = worst_slip - target;
    const float goal = (error <= 0.0f) ? 1.0f : std::max(0.0f, 1.0f - error * 4.0f);
    const float response = (goal < scale) ? 0.03f : 0.28f;
    scale += (goal - scale) * (1.0f - std::exp(-dt_sec / response));
    if (scale > 0.999f && goal >= 1.0f) scale = 1.0f;
    scale = std::clamp(scale, 0.0f, 1.0f);
    out.throttle_scale = scale;
    out.active = scale < 0.97f;
    return out;
}

float compute_body_slip_angle_deg(float local_vx, float local_vy) noexcept {
    if (!std::isfinite(local_vx) || !std::isfinite(local_vy)) return 0.0f;
    if (local_vy <= 0.0f) return 0.0f;  // Reverse parking stays completely inert
    const float speed = std::hypot(local_vx, local_vy);
    if (speed < 1.0f) return 0.0f;
    constexpr float kRadToDeg = 57.2957795f;
    return std::atan2(local_vx, local_vy) * kRadToDeg;
}

DriftAssistOutput DriftAssistState::step(DriftAssistLevel level, bool permitted, float raw_rt, float speed_ms,
                                         float slip_angle_deg, float steering_x, float dt_sec) {
    if (level == DriftAssistLevel::Off || !permitted || !std::isfinite(raw_rt) || !std::isfinite(dt_sec) ||
        dt_sec <= 0.0f || dt_sec > 0.2f || !std::isfinite(speed_ms) || !std::isfinite(slip_angle_deg)) {
        reset();
        return {};
    }
    const DriftAssistTuning t = drift_assist_tuning(level);
    const float body = std::fabs(slip_angle_deg);
    const float raw_rate = (last_body < 0.0f) ? 0.0f : std::clamp((body - last_body) / dt_sec, -160.0f, 160.0f);
    last_body = body;
    rate += (raw_rate - rate) * (1.0f - std::exp(-dt_sec / 0.08f));

    // Only project look-ahead once the car is genuinely sideways (> 60% of start angle).
    const float ahead = (body > t.start_deg * 0.6f) ? (std::max(0.0f, rate) * 0.25f) : 0.0f;
    float over = std::clamp((body + ahead - t.start_deg) / (t.full_deg - t.start_deg), 0.0f, 1.0f);
    // Smooth speed fade: inert below 25 MPH, full authority from 45 MPH.
    over *= std::clamp((speed_ms * kMphPerMps - 25.0f) / 20.0f, 0.0f, 1.0f);

    // Same sign between steering_x (+right) and slip_angle_deg (+right) means counter-steering out.
    const bool catching = (body >= 3.0f) && std::isfinite(steering_x) && (steering_x * slip_angle_deg > 0.0f);
    const float target_steer = catching ? 1.0f : (1.0f - (1.0f - t.least_steer) * over);
    const float target_throttle = 1.0f - (1.0f - t.least_power) * over * (catching ? 0.5f : 1.0f);

    const float steer_resp = (target_steer < steer_scale) ? 0.08f : (catching ? 0.04f : 0.20f);
    steer_scale += (target_steer - steer_scale) * (1.0f - std::exp(-dt_sec / steer_resp));
    const float thr_resp = (target_throttle < throttle) ? 0.08f : 0.15f;
    throttle += (target_throttle - throttle) * (1.0f - std::exp(-dt_sec / thr_resp));
    if (throttle > 0.999f && target_throttle >= 1.0f) throttle = 1.0f;
    if (steer_scale > 0.999f && target_steer >= 1.0f) steer_scale = 1.0f;

    steer_scale = std::clamp(steer_scale, 0.0f, 1.0f);
    throttle = std::clamp(throttle, 0.0f, 1.0f);
    active = (steer_scale < 0.995f) || (throttle < 0.995f);
    return {steer_scale, throttle, active};
}

std::int32_t AutoTempManual::step(bool enabled, bool is_manual_mode, std::int32_t shift_delta,
                                  std::int32_t current_gear, std::int32_t max_gear, float road_speed_ms, float raw_rt,
                                  std::uint64_t now_ms) {
    if (!enabled || is_manual_mode) {
        gear = 0;
        return 0;
    }
    if (shift_delta != 0) {
        const std::int32_t base = (gear > 0) ? gear : std::max(1, current_gear);
        gear = std::clamp(base + shift_delta, 1, std::max(1, max_gear));
        last_input_ms = now_ms;
        return gear;
    }
    if (gear > 0) {
        // Return cleanly to automatic D after 6s of steady cruising or coming to a stop
        const bool stopped_idle = road_speed_ms <= 0.5f && raw_rt < 0.05f;
        const bool timed_out = now_ms >= last_input_ms + 6000u;
        if (stopped_idle || timed_out) {
            gear = 0;
        }
    }
    return gear;
}

}  // namespace mt
