#include "plugin/extras_tick.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

#include "core/drivetrain_assist.hpp"
#include "core/exhaust_logic.hpp"
#include "core/game_facts.hpp"
#include "core/telemetry_logic.hpp"
#include "core/vehicle_filter.hpp"
#include "plugin/exhaust_fx.hpp"
#include "plugin/host_log.hpp"
#include "plugin/mid_hooks.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vehicle_ecs.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

namespace native = game::native;
constexpr auto kRelaxed = std::memory_order_relaxed;
constexpr float kNan = std::numeric_limits<float>::quiet_NaN();

const vise_host_api_v1* g_host = nullptr;

// Of the car driven, until it is another.
struct Car {
    std::uint64_t lo = 0, hi = 0;
    bool turbo = false, truck = false, scooter = false;
    EcsVehicleInfo ecs;
    std::uint64_t ecs_ms = 0, fuel_ms = 0, sensors_ms = 0, armed_ms = 0;
    bool turbo_heard = false, jake_pulse = false;
    std::uint32_t limiter_pops = 0;
    KinematicsTracker motion;
    BoostTracker boost;
    DragTimerState drag;
    ExhaustController exhaust;
} g_car;
bool g_idle = true;

bool ask(std::uint64_t hash, vise_native_ctx_v1& c, std::uint32_t returns) {
    return call_native(g_host, hash, c) && c.return_count >= returns;
}

vise_native_ctx_v1 about(std::uint64_t lo, std::uint64_t hi, std::uint32_t args = 2) {
    vise_native_ctx_v1 c{};
    c.arg_count = args;
    c.args[0] = lo;
    c.args[1] = hi;
    return c;
}

void meet(const ExtrasCar& car) {
    g_car = {};
    g_car.lo = car.lo;
    g_car.hi = car.hi;
    g_car.limiter_pops = shared().limiter_pops.load(kRelaxed);
    exhaust_fx_invalidate_cache();
    auto m = about(car.lo, car.hi);
    std::uint64_t model = 0;
    if (ask(native::kGetEntityModel, m, 1)) model = m.returns[0];
    g_car.turbo = is_factory_turbo_model(model);
    g_car.scooter = is_excluded_non_geared_model(model);
    auto k = about(car.lo, car.hi);
    if (ask(native::kGetVehicleClass, k, 1)) {
        const auto cls = static_cast<std::int32_t>(static_cast<std::uint32_t>(k.returns[0]));
        g_car.truck = cls == 10 || cls == 11 || cls == 20;  // industrial, utility, commercial
    }
}

// The velocity in the car's own directions: sideways and ahead, m/s.
bool velocity(const ExtrasCar& car, float& side, float& ahead) {
    auto c = about(car.lo, car.hi, 3);
    c.args[2] = 1;
    if (!ask(native::kGetEntitySpeedVector, c, 2)) return false;
    side = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0]));
    ahead = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0] >> 32));
    return std::isfinite(side) && std::isfinite(ahead);
}

// Where the nose points, radians, + to the left; NaN when the game doesn't say.
float heading_of(const ExtrasCar& car) {
    auto c = about(car.lo, car.hi);
    if (!ask(native::kGetEntityForwardVector, c, 2)) return kNan;
    const float x = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0]));
    const float y = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0] >> 32));
    return std::atan2(-x, y);
}

void read_fuel(const ExtrasCar& car, Telemetry& t) {
    alignas(16) float tank[4]{}, level[4]{};
    auto c = about(car.lo, car.hi, 4);
    c.args[2] = reinterpret_cast<std::uint64_t>(tank);
    c.args[3] = reinterpret_cast<std::uint64_t>(level);
    const bool ok = ask(native::kGetVehiclePetrolCapAndLevel, c, 0) && std::isfinite(tank[0]) && std::isfinite(level[0]) &&
                    tank[0] > 0.0f && level[0] >= 0.0f;
    if (ok) t.fuel.store(std::min(1.0f, level[0] / tank[0]) * 100.0f);
    t.fuel_known.store(ok, kRelaxed);
}

// Which of the hooks in the middle of the game's functions the settings need.
std::uint32_t hooks_for(const Config& c) {
    std::uint32_t h = 0;
    if (c.tcs_mode != AssistLevel::Off) h |= kHookWheels;
    if (c.esc_mode != AssistLevel::Off || c.line_lock) h |= kHookBrake;
    if (c.free_rev_audio) h |= kHookFreeRev;
    if (c.launch_control != LaunchMode::Off && c.launch_turbo_spool) h |= kHookTurbo;
    if (c.hud_engine_sensors) h |= kHookDash;
    if (c.exhaust_pops || c.overrun_burble || c.jake_brake || c.exhaust_flames != ExhaustFlameMode::Off) h |= kHookExhaust;
    return h;
}

void read_sensors(const Config& c, Telemetry& t, float dt) {
    if (!c.hud_engine_sensors && !c.hud_boost_gauge) return;
    const std::uint64_t now = now_ms();
    if (now - g_car.sensors_ms >= 100) {
        g_car.sensors_ms = now;
        const DirectEngineProbe e = ecs_probe_engine(g_car.ecs);
        const DashboardTelemetry dash = mid_hooks_poll_dashboard();
        t.sensors.store(e.valid || dash.valid, kRelaxed);
        if (e.valid) {
            t.coolant.store(e.coolant_c);
            t.outside.store(e.outside_c);
            t.load.store(e.load_pct);
        }
        t.oil.store(dash.valid ? dash.oil_temp_c : kNan);
        t.volts.store(dash.valid && std::isfinite(dash.voltage) ? dash.voltage : e.voltage);
    }
    if (!c.hud_boost_gauge || g_car.ecs.is_electric) return t.turbo.store(false, kRelaxed);
    const TurboProbe turbo = ecs_probe_turbo(g_car.ecs);
    if (turbo.fitted && turbo.signal > 0.02f) g_car.turbo_heard = true;
    const bool fitted = turbo.fitted && (g_car.turbo || g_car.turbo_heard);
    t.turbo.store(fitted, kRelaxed);
    g_car.boost.update(fitted, turbo.signal, t.load.load(), dt);
    t.boost.store(g_car.boost.psi);
}

}  // namespace

void extras_init(const vise_host_api_v1* host, std::uintptr_t image_base) {
    g_host = host;
    ecs_init(image_base);
    mid_hooks_init(image_base);
}

void extras_drive(const ExtrasCar& car, float dt) {
    if (g_host == nullptr) return;
    SharedState& s = shared();
    Telemetry& t = s.telemetry;
    const Config& c = config();
    const std::uint64_t now = now_ms();
    if (g_idle || g_car.lo != car.lo || g_car.hi != car.hi) meet(car);
    g_idle = false;
    dt = dt > 0.0f && dt < 0.5f ? dt : 0.016f;

    s.heavy_truck.store(g_car.truck, kRelaxed);
    s.scooter.store(c.skip_scooters && g_car.scooter, kRelaxed);
    if (!c.auto_clutch_when_armed) {
        s.armed.store(false, kRelaxed);
    } else if (now - g_car.armed_ms >= 100) {
        g_car.armed_ms = now;
        auto a = about(car.ped_lo, car.ped_hi, 3);
        a.args[2] = 6;  // firearms and thrown weapons
        s.armed.store(ask(native::kIsPedArmed, a, 1) && static_cast<std::uint32_t>(a.returns[0]) != 0, kRelaxed);
    }

    const float road = s.road_speed.load(), rt = s.throttle(), lt = std::max(s.pad_lt.load(), s.key_brake.load());
    const bool driving = s.driving(now), engine = !s.engine_off.load(kRelaxed);
    const bool reverse = s.gear.load(kRelaxed) == -1, neutral = s.neutral_held.load(kRelaxed), clutch = s.clutch.load(kRelaxed);
    const bool staged = s.launch_staged.load(kRelaxed);

    float side = 0.0f, ahead = road;
    const bool slides = c.hud_drift_telemetry || c.hud_gforce_globe || c.esc_mode != AssistLevel::Off || c.power_slide_protection;
    const bool moved = slides && velocity(car, side, ahead);
    if (moved) {
        g_car.motion.update(side, ahead, dt, c.hud_gforce_globe ? heading_of(car) : kNan);
        t.g_side.store(g_car.motion.g_lat);
        t.g_ahead.store(g_car.motion.g_lon);
        t.drift_deg.store(g_car.motion.drift_angle_deg);
        t.drift_s.store(g_car.motion.drift_timer_sec);
    }
    if (c.hud_drag_timers) {
        g_car.drag.update(road, rt, lt, dt);
        t.drag_armed.store(g_car.drag.armed, kRelaxed);
        t.drag_running.store(g_car.drag.running, kRelaxed);
        t.to_60.store(g_car.drag.t_0_60);
        t.to_100.store(g_car.drag.t_0_100);
        t.quarter.store(g_car.drag.t_qmile);
        t.quarter_speed.store(g_car.drag.qmile_trap_ms);
        t.brake_m.store(g_car.drag.last_brake_m);
    }
    if (c.hud_fuel_gauge && now - g_car.fuel_ms >= 250) {
        g_car.fuel_ms = now;
        read_fuel(car, t);
    }

    const std::uint32_t hooks = hooks_for(c);
    mid_hooks_want(hooks);
    const bool needs_ecs = hooks != 0 || c.hud_boost_gauge || c.engine_braking != EngineBrakeMode::Off || c.exhaust_smoke != ExhaustSmokeMode::Off;
    if (needs_ecs && now - g_car.ecs_ms >= 1000) {
        g_car.ecs_ms = now;
        g_car.ecs = ecs_inspect_vehicle(car.lo, car.hi);
        // The one the gearbox update runs for is certain.
        if (const std::uint64_t own = s.player.load(kRelaxed); own != 0 && driving) g_car.ecs.gearbox = own;
    }
    const EcsVehicleInfo ecs = needs_ecs ? g_car.ecs : EcsVehicleInfo{};
    if (ecs.valid) read_sensors(c, t, dt);
    else t.sensors.store(false, kRelaxed), t.turbo.store(false, kRelaxed);

    const bool combustion = ecs.valid && !ecs.is_electric && engine && driving;
    mid_hooks_set_target(ecs.valid ? ecs.ecs_id : 0, ecs.valid ? ecs.gearbox : 0, ecs.valid ? ecs.engine : 0,
                         c.free_rev_audio && combustion && (neutral || clutch || staged), s.free_rev.load(),
                         c.launch_turbo_spool && combustion && staged && s.launch_ready.load(kRelaxed), now);

    // The assists. Launch control comes before a burnout.
    const BurnoutOutput burnout =
        staged || !driving ? BurnoutOutput{}
                           : evaluate_burnout(c.line_lock ? BurnoutMode::LineLock : BurnoutMode::TwoPedal, false, neutral, reverse, road, rt, lt, clutch);
    const AssistOutput a = driving ? evaluate_driving_assists(c.tcs_mode, c.esc_mode, c.power_slide_protection && moved, burnout.active, road, rt,
                                                              moved ? g_car.motion.drift_angle_deg : 0.0f, side, mid_hooks_poll_wheels())
                                   : AssistOutput{};
    s.gas_cap.store(a.throttle_cap);
    s.yield_gear.store(a.yield_gear_lock, kRelaxed);
    s.assist_ms.store(now, kRelaxed);
    WheelBrakeCmd brake;
    if (ecs.valid && (burnout.lock_front_wheels || a.brake_wheel_mask != 0)) {
        brake.gearbox = ecs.gearbox;
        brake.engine = ecs.engine;
        brake.vehicle_speed_ms = road;
        brake.line_lock = burnout.lock_front_wheels;
        brake.wheel_mask = brake.line_lock ? std::uint8_t{3} : a.brake_wheel_mask;
        brake.esc_strength = a.brake_wheel_strength;
    }
    mid_hooks_set_wheel_brake(brake);
    t.tcs.store(a.tcs_active, kRelaxed);
    t.esc.store(a.esc_active, kRelaxed);
    t.line_lock.store(brake.line_lock, kRelaxed);

    // Engine braking.
    const EngineBrakeOutput eb =
        ecs.valid && engine && driving
            ? evaluate_engine_braking(c.engine_braking, c.jake_brake, g_car.truck, s.lever(), clutch, false, neutral, reverse, rt, lt, road, s.rpm.load(),
                                      s.top_rpm.load(), now)
            : EngineBrakeOutput{};
    if (eb.brake_force > 0.01f) ecs_write_pedal(ecs.control, game::ecs::kPedalBrakeAction, eb.brake_force, 45);
    if (const bool pulse = eb.jake_active && eb.jake_pulse; pulse != g_car.jake_pulse) {
        g_car.jake_pulse = pulse;
        const float top = s.top_rpm.load(), revs = top > 100.0f ? std::clamp(s.rpm.load() / top, 0.0f, 1.0f) : 0.5f;
        if (pulse && combustion) ecs_trigger_exhaust_pop(ecs.ecs_id, true, std::clamp(0.28f + 0.30f * revs, 0.25f, 0.60f));
    }
    t.jake.store(eb.jake_active, kRelaxed);

    // The exhaust.
    const bool exhaust = c.exhaust_pops || c.overrun_burble || c.exhaust_flames != ExhaustFlameMode::Off || c.exhaust_smoke != ExhaustSmokeMode::Off;
    const std::uint32_t pops = s.limiter_pops.load(kRelaxed);
    const bool limiter_pop = pops != g_car.limiter_pops;
    g_car.limiter_pops = pops;
    // With no clue whether it is electric, it has no exhaust.
    if (!exhaust || !combustion) return g_car.exhaust.reset();
    if (c.exhaust_flames != ExhaustFlameMode::Off || c.exhaust_smoke != ExhaustSmokeMode::Off) exhaust_fx_preload(g_host);
    const auto whole = [](float v) { return static_cast<std::uint32_t>(std::max(0.0f, v) + 0.5f); };
    const ExhaustOutput ex = g_car.exhaust.step(
        c.exhaust_pops, c.overrun_burble, c.burble_intensity, whole(c.burble_duration_ms), c.burble_min_rpm_pct, c.burble_min_speed_mph, c.exhaust_flames,
        whole(c.exhaust_flame_interval_ms), c.exhaust_smoke, false, engine, limiter_pop, std::max(0, s.gear.load(kRelaxed)), rt, s.rpm.load(),
        s.top_rpm.load(), road, clutch || neutral, now, c.exhaust_pop_min_rpm_pct, c.exhaust_pop_chance, whole(c.exhaust_pop_min),
        whole(c.exhaust_pop_max), whole(c.exhaust_pop_interval_ms), whole(c.burble_max_pops));
    if (ex.trigger_pop) ecs_trigger_exhaust_pop(ecs.ecs_id, false, std::max(0.65f, c.burble_intensity));
    else if (ex.trigger_flame) ecs_trigger_exhaust_pop(ecs.ecs_id, false, c.exhaust_flames == ExhaustFlameMode::Quickshift ? 0.55f : 0.95f);
    else if (ex.trigger_lift) ecs_trigger_exhaust_pop(ecs.ecs_id, true, c.burble_intensity);
    if (ex.trigger_flame) exhaust_fx_trigger_flame(g_host, car.lo, car.hi, c.exhaust_flames, c.exhaust_flame_scale);
    if (ex.trigger_smoke) exhaust_fx_trigger_smoke(g_host, car.lo, car.hi, g_car.truck);
}

void extras_idle() {
    if (g_idle) return;
    g_idle = true;
    SharedState& s = shared();
    for (auto* flag : {&s.heavy_truck, &s.scooter, &s.armed, &s.yield_gear, &s.telemetry.tcs, &s.telemetry.esc, &s.telemetry.line_lock,
                       &s.telemetry.jake, &s.telemetry.turbo, &s.telemetry.fuel_known, &s.telemetry.sensors})
        flag->store(false, kRelaxed);
    s.assist_ms.store(0, kRelaxed);
    mid_hooks_set_target(0, 0, 0, false, 0.0f, false, now_ms());
    mid_hooks_set_wheel_brake({});
    exhaust_fx_invalidate_cache();
}

void extras_shutdown() {
    extras_idle();
    mid_hooks_remove();
    g_host = nullptr;
}

}  // namespace mt::plugin
