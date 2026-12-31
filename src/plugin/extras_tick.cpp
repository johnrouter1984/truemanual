#include "plugin/extras_tick.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

#include "core/drivetrain_assist.hpp"
#include "core/electric.hpp"
#include "core/exhaust_logic.hpp"
#include "core/game_facts.hpp"
#include "core/telemetry_logic.hpp"
#include "core/trigger_haptics.hpp"
#include "core/vehicle_filter.hpp"
#include "core/vehicle_tunes.hpp"
#include "plugin/exhaust_fx.hpp"
#include "plugin/host_log.hpp"
#include "plugin/input_keyboard.hpp"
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
    bool ecs_now = false;  // `ecs` is from the last look, not an older one
    bool pedals = false;   // so are its pedals, which need no more than that
    std::uint64_t ecs_ms = 0, fuel_ms = 0, fuel_read_ms = 0, sensors_ms = 0, armed_ms = 0, mods_ms = 0, echo_ms = 0;
    bool turbo_heard = false, jake_pulse = false, armed = false;
    bool engine_mod = false, turbo_mod = false;
    float closed_in = 0.0f;
    std::uint32_t limiter_pops = 0;
    KinematicsTracker motion;
    BoostTracker boost;
    DragTimerState drag;
    ExhaustController exhaust;
    TractionControlState traction;
    RegenBrake regen;
    DriftAssistState drift;
    TriggerHapticsController buzz;
} g_car;
bool g_idle = true;
ElectricWatch g_electric;  // until out of the car
WeaponSwitch g_weapon;  // stays over a change of cars

// Manual to the game's automatic, or back.
void flip_for_weapon() {
    SharedState& s = shared();
    if (s.manual.load(kRelaxed)) s.set_automatic(false);
    else s.set_manual();
}

// real_world_tunes: the car that has one now, and the caps on its engine from before.
TuneMemory g_tunes;
struct Tuned {
    std::uint64_t lo = 0, hi = 0, ms = 0;
    std::uint32_t model = 0;  // 0 = none
    float engine_cap = 0.0f, drive_cap = 0.0f;
} g_tuned;

// The game's own gears and torque back. A car that is gone needs none: g_tunes knows what its model had.
void untune() {
    if (g_tuned.model == 0) return;
    const Tuned was = g_tuned;
    g_tuned = {};
    const EcsVehicleInfo car = ecs_inspect_vehicle(was.lo, was.hi);
    const TuneMemory::Own* const own = g_tunes.find(was.model);
    if (!car.valid || car.model_joaat != was.model || own == nullptr) return;
    EcsTune back = ecs_read_tune(car);
    if (!back.valid || back.count != own->count) return;
    std::copy_n(own->ratios.begin(), own->count, back.ratios);
    back.torque = own->torque;
    back.engine_cap = was.engine_cap;
    back.drive_cap = was.drive_cap;
    if (!ecs_write_tune(car, back)) return;
    g_tunes.put_back(was.model);
    MT_INFO("tune: the game's own back (0x%08X)", was.model);
}

void tune(const ExtrasCar& car, float road, std::uint64_t now) {
    if (g_tuned.model != 0 && (g_tuned.lo != car.lo || g_tuned.hi != car.hi)) untune();
    if (g_tuned.ms != 0 && now - g_tuned.ms < 100) return;
    g_tuned.ms = now;
    const EcsVehicleInfo info = ecs_inspect_vehicle(car.lo, car.hi);  // looked up anew: a repair may rebuild it
    const auto* const spec = info.valid && !(g_tuned.model != 0 && g_tuned.model != info.model_joaat) ? find_vehicle_tune(info.model_joaat) : nullptr;
    if (spec == nullptr) return;
    EcsTune t = ecs_read_tune(info);
    const bool first = g_tuned.model == 0;
    if (!t.valid) return;
    const auto* const own = g_tunes.meet(info.model_joaat, t.ratios, t.count, t.torque);
    if (own == nullptr) return;
    if (first) g_tuned = {car.lo, car.hi, now, info.model_joaat, t.engine_cap, t.drive_cap};
    const float times = eval_tune_torque_mult(*spec, road * 2.2369363f, own->ratios.data(), own->count, t.in_first);
    compute_tuned_ratios(own->ratios.data(), own->count, *spec, t.ratios);
    t.torque = own->torque * times;
    t.engine_cap = g_tuned.engine_cap * times;
    t.drive_cap = g_tuned.drive_cap * times;
    if (!ecs_write_tune(info, t)) return;
    g_tunes.gave(info.model_joaat, t.ratios, t.count, t.torque);
    if (first)
        MT_INFO("tune: 0x%08X, torque %.0f to %.0f (caps %.0f, %.0f), gears divided by %.3f", info.model_joaat, static_cast<double>(own->torque),
                static_cast<double>(t.torque), static_cast<double>(g_tuned.engine_cap), static_cast<double>(g_tuned.drive_cap),
                static_cast<double>(spec->gear_scale));
}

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
    shared().electric.store(false, kRelaxed);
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
    // One that fails now and then keeps the last, so the widget doesn't flicker.
    const std::uint64_t now = now_ms();
    if (ok) {
        g_car.fuel_read_ms = now;
        t.fuel.store(std::min(1.0f, level[0] / tank[0]) * 100.0f);
    }
    t.fuel_known.store(recent(g_car.fuel_read_ms, now, 3000), kRelaxed);
}

bool upgraded(const ExtrasCar& car, std::uint32_t slot, bool before) {
    auto c = about(car.lo, car.hi, 3);
    c.args[2] = slot;
    if (!ask(native::kGetCurrentModItemInSlotOnVehicle, c, 1)) return before;
    const auto item = static_cast<std::uint32_t>(c.returns[0]);
    return item != 0 && item != 0xFFFFFFFFu;
}

struct At {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
std::uint64_t two(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) | static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(b)) << 32;
}

bool beside(const ExtrasCar& car, const At& offset, At& out) {
    auto c = about(car.lo, car.hi, 4);
    c.args[2] = two(offset.x, offset.y);
    c.args[3] = std::bit_cast<std::uint32_t>(offset.z);
    if (!ask(native::kGetOffsetFromEntityInWorld, c, 2)) return false;
    const auto f = [](std::uint64_t bits) { return std::bit_cast<float>(static_cast<std::uint32_t>(bits)); };
    out = {f(c.returns[0]), f(c.returns[0] >> 32), f(c.returns[1])};
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

// How far the map is from `from` toward `to`; NaN when there is nothing.
float wall(const ExtrasCar& car, const At& from, const At& to) {
    vise_native_ctx_v1 c{};
    c.arg_count = 8;
    c.args[0] = two(from.x, from.y);
    c.args[1] = std::bit_cast<std::uint32_t>(from.z);
    c.args[2] = two(to.x, to.y);
    c.args[3] = std::bit_cast<std::uint32_t>(to.z);
    c.args[4] = 1;  // the map alone
    c.args[5] = car.lo;
    c.args[6] = car.hi;
    c.args[7] = 4;  // not glass
    if (!ask(native::kStartSyncLosProbe, c, 1) || static_cast<std::uint32_t>(c.returns[0]) == 0) return kNan;
    std::int32_t hit = 0;
    alignas(16) float end[4]{}, normal[4]{};
    std::uint64_t what[2]{};
    vise_native_ctx_v1 r{};
    r.arg_count = 6;
    r.args[0] = static_cast<std::uint32_t>(c.returns[0]);
    r.args[1] = reinterpret_cast<std::uint64_t>(&hit);
    r.args[2] = reinterpret_cast<std::uint64_t>(end);
    r.args[3] = reinterpret_cast<std::uint64_t>(normal);
    r.args[4] = reinterpret_cast<std::uint64_t>(what);
    if (!ask(native::kGetShapeTestResult, r, 1) || static_cast<std::uint32_t>(r.returns[0]) != 2 || hit == 0) return kNan;
    return std::hypot(end[0] - from.x, end[1] - from.y, end[2] - from.z);
}

// How closed in the car stands: a roof counts most, then a wall on either side.
float closed_in(const ExtrasCar& car) {
    float out = 0.0f;
    if (auto c = about(car.lo, car.hi); ask(native::kGetInteriorFromEntity, c, 1)) {
        const auto interior = static_cast<std::int32_t>(static_cast<std::uint32_t>(c.returns[0]));
        if (interior != 0 && interior != -1) out = 0.90f;
    }
    At from, up, left, right;
    if (!beside(car, {0, 0, 1.2f}, from) || !beside(car, {0, 0, 19.2f}, up) || !beside(car, {-10.0f, 0, 1.2f}, left) ||
        !beside(car, {10.0f, 0, 1.2f}, right))
        return out;
    float score = 0.0f;
    if (const float d = wall(car, from, up); std::isfinite(d)) score += 0.55f + 0.15f * (1.0f - std::min(d / 18.0f, 1.0f));
    for (const At& side : {left, right})
        if (const float d = wall(car, from, side); std::isfinite(d)) score += 0.20f * (1.0f - 0.5f * std::min(d / 10.0f, 1.0f));
    return std::max(out, std::min(score, 1.0f));
}

// Which of the hooks in the middle of the game's functions the settings need.
std::uint32_t hooks_for(const Config& c) {
    std::uint32_t h = 0;
    if (c.tcs_mode != AssistLevel::Off || (c.trigger_grip_feedback != TriggerFeedbackMode::Off && uses_pad(c.input))) h |= kHookWheels;
    if (c.esc_mode != AssistLevel::Off || c.line_lock) h |= kHookBrake;
    if (c.free_rev_audio) h |= kHookFreeRev;
    if (c.launch_control != LaunchMode::Off && c.launch_turbo_spool) h |= kHookTurbo;
    if (c.hud_engine_sensors) h |= kHookDash;
    if (c.exhaust_pops || c.overrun_burble || c.jake_brake || c.exhaust_flames != ExhaustFlameMode::Off) h |= kHookExhaust;
    if (c.exhaust_dynamics != ExhaustDynamics::Off) h |= kHookEcho;
    if (c.exhaust_volume_boost > 0.0f || (c.real_auto_mode && c.auto_sport_mode)) h |= kHookVolume;
    if (c.tyre_heat) h |= kHookTyres;
    if (c.rear_wheel_steering) h |= kHookSteer;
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
    const bool fitted = g_car.turbo || g_car.turbo_mod || g_car.turbo_heard;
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

namespace {
// What the game has of the car, once a second.
void look(const ExtrasCar& car) {
    const std::uint64_t now = now_ms();
    if (now - g_car.ecs_ms < (g_car.ecs.ecs_id != 0 ? 1000u : 100u)) return;
    g_car.ecs_ms = now;
    const EcsVehicleInfo looked = ecs_inspect_vehicle(car.lo, car.hi);
    // One that fails keeps the last to go by; nothing is written to that one.
    g_car.ecs_now = looked.valid;
    g_car.pedals = looked.ecs_id != 0 && looked.control != 0;
    if (looked.valid || !g_car.ecs.valid) g_car.ecs = looked;
    else g_car.pedals = false;
}
}  // namespace

void extras_know(const ExtrasCar& car) {
    if (g_host == nullptr) return;
    if (g_idle || g_car.lo != car.lo || g_car.hi != car.hi) meet(car);
    g_idle = false;
    const Config& c = config();
    if (c.engine_damage || c.realistic_electric) look(car);
    // Its engine need not be found for that.
    const bool looked = g_car.ecs.ecs_id != 0;
    SharedState& s = shared();
    if (looked) s.electric.store(g_car.ecs.is_electric, kRelaxed);
    g_electric.drive(s, car.lo, car.hi, looked, g_car.ecs.is_electric, c.realistic_electric);
}

void extras_drive(const ExtrasCar& car, float dt) {
    if (g_host == nullptr) return;
    SharedState& s = shared();
    Telemetry& t = s.telemetry;
    const Config& c = car_config();
    const std::uint64_t now = now_ms();
    dt = dt > 0.0f && dt < 0.5f ? dt : 0.016f;

    s.heavy_truck.store(g_car.truck, kRelaxed);
    s.scooter.store(c.skip_scooters && g_car.scooter, kRelaxed);
    if (!c.auto_clutch_when_armed && !c.auto_switch_weapon_manual) {
        g_car.armed = false;
    } else if (now - g_car.armed_ms >= 100) {
        g_car.armed_ms = now;
        auto a = about(car.ped_lo, car.ped_hi, 3);
        a.args[2] = 6;  // firearms and thrown weapons
        g_car.armed = ask(native::kIsPedArmed, a, 1) && static_cast<std::uint32_t>(a.returns[0]) != 0;
    }
    s.armed.store(c.auto_clutch_when_armed && g_car.armed, kRelaxed);
    if (s.input_ready.load(kRelaxed) && g_weapon.step(c.auto_switch_weapon_manual, g_car.armed, s.manual.load(kRelaxed), now, s.selecting())) flip_for_weapon();

    const float road = s.road_speed.load(), rt = s.throttle(), lt = std::max(s.pad_lt.load(), s.key_brake.load());
    const bool driving = s.driving(now), engine = !s.engine_off.load(kRelaxed);
    const bool reverse = s.gear.load(kRelaxed) == -1, neutral = s.neutral_held.load(kRelaxed), clutch = s.clutch.load(kRelaxed);
    const bool staged = s.launch_staged.load(kRelaxed), shop = recent(s.shop_ms.load(kRelaxed), now, 500);

    // A shop works on the car as the game knows it.
    if (c.real_world_tunes && !shop) tune(car, road, now);
    else untune();

    float side = 0.0f, ahead = road;
    const bool slides = c.hud_drift_telemetry || c.hud_gforce_globe || c.esc_mode != AssistLevel::Off || c.power_slide_protection ||
                        c.drift_assist != DriftAssistLevel::Off || c.rear_wheel_steering;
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
    if (!s.screen_hidden.load(kRelaxed)) mid_hooks_want(hooks);  // not behind a fade or a cutscene, where the game may still be loading
    const bool needs_ecs = hooks != 0 || c.hud_boost_gauge || c.engine_braking != EngineBrakeMode::Off || c.exhaust_smoke != ExhaustSmokeMode::Off ||
                           c.launch_control != LaunchMode::Off || c.rev_limiter != RevLimiterMode::Stock || c.kb_soft_throttle ||
                           c.drift_assist != DriftAssistLevel::Off || c.power_slide_protection;
    if (needs_ecs) look(car);
    // The one the gearbox update runs for is certain.
    if (const std::uint64_t own = s.player.load(kRelaxed); own != 0 && driving && g_car.ecs.gearbox != 0) g_car.ecs.gearbox = own;
    const EcsVehicleInfo ecs = needs_ecs ? g_car.ecs : EcsVehicleInfo{};
    if ((c.hud_boost_gauge || !c.exhaust_on_stock) && (g_car.mods_ms == 0 || now - g_car.mods_ms >= 2000)) {
        g_car.mods_ms = now;
        g_car.engine_mod = upgraded(car, native::kEngineSlot, g_car.engine_mod);
        g_car.turbo_mod = upgraded(car, native::kInductionSlot, g_car.turbo_mod);
    }
    if (ecs.valid) read_sensors(c, t, dt);
    else t.sensors.store(false, kRelaxed), t.turbo.store(false, kRelaxed);

    const bool combustion = ecs.valid && !ecs.is_electric && engine && driving;
    mid_hooks_set_target(ecs.valid ? ecs.ecs_id : 0, ecs.valid ? ecs.gearbox : 0, ecs.valid ? ecs.engine : 0, ecs.valid ? ecs.audio_owner : 0,
                         c.free_rev_audio && combustion && (neutral || clutch || staged), s.free_rev.load(),
                         c.launch_turbo_spool && combustion && staged && s.launch_ready.load(kRelaxed), now);

    mid_hooks_set_louder(combustion && !shop ? c.exhaust_volume_boost + (s.selecting() && s.sport.load(kRelaxed) ? 3.5f : 0.0f) : 0.0f);
    ChassisCmd chassis;
    if (ecs.valid && !shop) chassis = {ecs.vehicle, ecs.model_joaat, c.tyre_heat, c.rear_wheel_steering, ahead, compute_body_slip_angle_deg(side, ahead)};
    mid_hooks_set_chassis(chassis);

    if (c.exhaust_dynamics != ExhaustDynamics::Off && combustion && now - g_car.echo_ms >= 100) {
        g_car.echo_ms = now;
        g_car.closed_in = closed_in(car);
    }
    mid_hooks_set_echo(c.exhaust_dynamics, g_car.closed_in);

    // What launch control, the limiter and the throttle key's part come to (gearbox_hook), on the engine and the pedal themselves.
    const bool writes = combustion && g_car.ecs_now;
    s.engine_direct_ms.store(writes ? now : 0, kRelaxed);
    if (recent(s.power_ms.load(kRelaxed), now, 100)) {
        if (const float rpm = s.engine_set.load(); writes && rpm > 0.0f) ecs_set_engine_rpm(ecs, rpm);
        // An electric motor goes by the pedal too.
        const bool pedal = needs_ecs && g_car.pedals && engine && driving && !reverse;
        if (const float cap = s.pedal_cap.load(); pedal && cap < 0.99f && rt > cap) ecs_write_pedal(ecs.control, game::ecs::kPedalGasAction, cap, 45);
    }

    // The assists. Launch control comes before a burnout.
    const BurnoutOutput burnout =
        staged || !driving ? BurnoutOutput{}
                           : evaluate_burnout(c.line_lock ? BurnoutMode::LineLock : BurnoutMode::TwoPedal, false, neutral, reverse, road, rt, lt, clutch);
    const AssistOutput a = driving ? evaluate_driving_assists(c.esc_mode, c.power_slide_protection && moved, burnout.active, road, rt,
                                                              moved ? g_car.motion.drift_angle_deg : 0.0f, side)
                                   : AssistOutput{};
    const WheelSpeeds wheels = driving ? mid_hooks_poll_wheels() : WheelSpeeds{};
    const TcsOutput tcs = g_car.traction.step(c.tcs_mode, burnout.active || reverse || neutral || !driving, rt, wheels, dt);
    const bool free = driving && moved && !burnout.active && !staged && !reverse && !neutral;
    const DriftAssistOutput drift = g_car.drift.step(c.drift_assist, free, rt, road, compute_body_slip_angle_deg(side, ahead), s.steer_x.load(), dt);
    s.steer_cut.store(1.0f - drift.steer_scale);
    const bool feels = driving && !shop && !burnout.active && !staged && !reverse && !s.screen_hidden.load(kRelaxed) && !s.menu_open(now) &&
                       !s.buttons_taken(now) && game_has_focus();
    const TriggerHapticsOut buzz = g_car.buzz.step(c.trigger_grip_feedback, feels, wheels, s.rt.load(), s.pad_lt.load(), tcs.active, tcs.throttle_scale, dt);
    s.buzz_left.store(buzz.left_trigger);
    s.buzz_right.store(buzz.right_trigger);
    s.gas_cap.store(std::min({a.throttle_cap, tcs.throttle_scale, drift.throttle_cap}));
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
    t.tcs.store(tcs.active, kRelaxed);
    t.drift_assist.store(drift.active, kRelaxed);
    t.esc.store(a.esc_active, kRelaxed);
    t.line_lock.store(brake.line_lock, kRelaxed);

    // Engine braking. Not while it rolls backwards: there the game drives on the brake.
    const EngineBrakeOutput eb =
        g_car.ecs_now && ecs.valid && engine && driving && !s.screen_hidden.load(kRelaxed)
            ? evaluate_engine_braking(c.engine_braking, c.jake_brake, g_car.truck, s.lever(), clutch, false, neutral, reverse || s.rolling_now(now) < 0, rt, lt, road,
                                      s.rpm.load(),
                                      s.top_rpm.load(), now)
            : EngineBrakeOutput{};
    // An electric car's motor. Never over the driver's own brake, nor in a handbrake turn.
    const bool regen = s.one_speed.load(kRelaxed) && g_car.pedals && engine && driving && !shop && s.lever() && !neutral && !reverse &&
                       !staged && !burnout.active && s.rolling_now(now) >= 0 && lt < 0.08f && !s.handbrake() && !s.screen_hidden.load(kRelaxed);
    const float slow = std::max(eb.brake_force, g_car.regen.step(regen ? c.regen_strength : 0.0f, rt, road, dt));
    if (slow > 0.01f) ecs_write_pedal(g_car.ecs.control, game::ecs::kPedalBrakeAction, slow, 45);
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
    if (!exhaust || !combustion || (!c.exhaust_on_stock && !g_car.engine_mod)) return g_car.exhaust.reset();
    if (c.exhaust_flames != ExhaustFlameMode::Off || c.exhaust_smoke != ExhaustSmokeMode::Off) exhaust_fx_preload(g_host);
    const auto whole = [](float v) { return static_cast<std::uint32_t>(std::max(0.0f, v) + 0.5f); };
    const ExhaustOutput ex = g_car.exhaust.step(
        c.exhaust_pops, c.overrun_burble, c.burble_intensity, whole(c.burble_duration_ms), c.burble_min_rpm_pct, c.burble_min_speed_mph, c.exhaust_flames,
        whole(c.exhaust_flame_interval_ms), c.exhaust_smoke, false, engine, limiter_pop, std::max(0, s.gear.load(kRelaxed)), rt, s.rpm.load(),
        s.top_rpm.load(), road, clutch || neutral, now, c.exhaust_pop_min_rpm_pct, c.exhaust_pop_chance, whole(c.exhaust_pop_min),
        whole(c.exhaust_pop_max), whole(c.exhaust_pop_interval_random ? c.exhaust_pop_interval_min_ms : c.exhaust_pop_interval_ms),
        whole(c.burble_max_pops), c.exhaust_pop_interval_random ? whole(c.exhaust_pop_interval_max_ms) : 0u);
    if (ex.trigger_pop) ecs_trigger_exhaust_pop(ecs.ecs_id, false, std::max(0.65f, c.burble_intensity));
    else if (ex.trigger_flame) ecs_trigger_exhaust_pop(ecs.ecs_id, false, c.exhaust_flames == ExhaustFlameMode::Quickshift ? 0.55f : 0.95f);
    else if (ex.trigger_lift) ecs_trigger_exhaust_pop(ecs.ecs_id, true, c.burble_intensity);
    if (ex.trigger_flame) exhaust_fx_trigger_flame(g_host, car.lo, car.hi, c.exhaust_flames, c.exhaust_flame_scale);
    if (ex.trigger_smoke) exhaust_fx_trigger_smoke(g_host, car.lo, car.hi, g_car.truck);
}

void extras_left() { g_electric.leave(shared()); }

void extras_idle() {
    if (g_idle) return;
    g_idle = true;
    untune();
    SharedState& s = shared();
    for (auto* flag : {&s.heavy_truck, &s.electric, &s.scooter, &s.armed, &s.yield_gear, &s.telemetry.tcs, &s.telemetry.esc, &s.telemetry.line_lock,
                       &s.telemetry.jake, &s.telemetry.drift_assist, &s.telemetry.turbo, &s.telemetry.fuel_known, &s.telemetry.sensors})
        flag->store(false, kRelaxed);
    s.assist_ms.store(0, kRelaxed);
    s.engine_direct_ms.store(0, kRelaxed);
    if (g_weapon.step(false, false, s.manual.load(kRelaxed), now_ms(), s.selecting())) {
        flip_for_weapon();
        s.adopt_gear.store(false, kRelaxed);  // on foot: not the gear the game has in, which may be reverse
    }
    mid_hooks_set_echo(ExhaustDynamics::Off, 0.0f);
    mid_hooks_set_target(0, 0, 0, 0, false, 0.0f, false, now_ms());
    mid_hooks_set_wheel_brake({});
    mid_hooks_set_louder(0.0f);
    mid_hooks_set_chassis({});
    s.steer_cut.store(0.0f);
    s.buzz_left.store(0.0f);
    s.buzz_right.store(0.0f);
    exhaust_fx_invalidate_cache();
}

void extras_shutdown() {
    // On another thread, or with the game on its way out, the car can't be looked up any more.
    if (auto m = about(g_tuned.lo, g_tuned.hi); g_tuned.model != 0 && !ask(native::kGetEntityModel, m, 1)) g_tuned = {};
    extras_idle();
    mid_hooks_remove();
    g_host = nullptr;
}

}  // namespace mt::plugin
