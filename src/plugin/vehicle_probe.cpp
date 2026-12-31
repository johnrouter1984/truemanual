#include "plugin/vehicle_probe.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string_view>

#include "core/cold_start.hpp"
#include "core/game_facts.hpp"
#include "core/player_gearbox.hpp"
#include "core/realism.hpp"
#include "plugin/extras_tick.hpp"
#include "plugin/grind_sound.hpp"
#include "plugin/host_log.hpp"
#include "plugin/input_keyboard.hpp"
#include "plugin/memory.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

using namespace mt::game;

const vise_host_api_v1* g_host = nullptr;
vise_handle_t g_tick{};
bool g_natives_live = false;
InVehicle g_last = InVehicle::Unknown;
SeatWatch g_seat;
Steady g_hidden;
GameLoaded g_loaded;
std::uint64_t g_waits_since = 0;  // for the natives
bool g_last_hidden = false;
bool g_covered = false;  // a loading screen, a cutscene or faded out: hidden, but not for a shop

bool call(std::uint64_t hash, vise_native_ctx_v1& c) { return call_native(g_host, hash, c); }

// A ped is two 64-bit cells (lo, hi). False when the call failed.
bool ask_about_ped(std::uint64_t hash, std::uint64_t lo, std::uint64_t hi, bool& out) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = lo;
    c.args[1] = hi;
    if (!call(hash, c) || c.return_count < 1) return false;
    out = static_cast<std::uint32_t>(c.returns[0]) != 0;
    return true;
}

// Reads the speed in m/s of the car, or of the ped on foot. A call that fails
// leaves the last one: a 0 would read as stopped, which cuts the brake and lets reverse in.
void read_speed(std::uint64_t lo, std::uint64_t hi) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = lo;
    c.args[1] = hi;
    if (!call(native::kGetEntitySpeed, c) || c.return_count < 1) return;
    const float v = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0]));
    if (!(v >= 0.0f && v < 1000.0f)) return;
    shared().road_speed.store(v);
    shared().road_speed_ms.store(now_ms(), std::memory_order_relaxed);
}

bool ask_vector(std::uint64_t hash, std::uint64_t lo, std::uint64_t hi, std::uint32_t args, Vec3& out) {
    vise_native_ctx_v1 c{};
    c.arg_count = args;  // past the entity's two: false
    c.args[0] = lo;
    c.args[1] = hi;
    if (!call(hash, c) || c.return_count < 2) return false;
    const auto f = [](std::uint64_t bits) { return std::bit_cast<float>(static_cast<std::uint32_t>(bits)); };
    out = {f(c.returns[0]), f(c.returns[0] >> 32), f(c.returns[1])};
    return true;
}

// The car held still for the brake, its brake lights lit (0, 0: none).
struct Handle {
    std::uint64_t lo = 0, hi = 0;
    bool operator==(const Handle&) const = default;
} g_held;
bool g_held_lit = false;
Handle g_handbrake;            // the car whose handbrake the mod holds
bool g_handbrake_free = false;  // none is left on from before the mod was loaded again

bool set_flag(std::uint64_t hash, const Handle& car, bool on) {
    vise_native_ctx_v1 c{};
    c.arg_count = 3;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = on ? 1 : 0;
    return call(hash, c);
}
void set_brake_lights(const Handle& car, bool on) { set_flag(native::kSetVehicleBrakeLights, car, on); }

// Holds `car`'s handbrake, or with 0, 0 lets go of the one held.
void hold_handbrake(const Handle& car) {
    if (!(g_handbrake == Handle{}) && !(g_handbrake == car)) {
        set_flag(native::kSetVehicleHandbrake, g_handbrake, false);
        g_handbrake = {};
    }
    // Every time: the game may let go of it by itself.
    if (!(car == Handle{}) && set_flag(native::kSetVehicleHandbrake, car, true)) g_handbrake = car;
}

void let_go() {
    shared().brake_hold.store(false, std::memory_order_relaxed);
    if (g_held == Handle{}) return;
    if (g_held_lit) set_brake_lights(g_held, false);
    g_held = {};
    g_held_lit = false;
}

bool set_forward_speed(const Handle& car, float speed) {
    vise_native_ctx_v1 c{};
    c.arg_count = 4;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = std::bit_cast<std::uint32_t>(speed);
    c.args[3] = 0;
    return call(native::kSetVehicleForwardSpeed, c);
}

// The brake alone with the car nearly stopped: bring it to a stop and hold it there
// (core/triggers.hpp). The lights too: the game sees no brake then. In P they are for the brake only.
void hold_still(const Handle& car, float forward, float dt) {
    if (!set_forward_speed(car, hold_speed(forward, dt))) return let_go();
    if (!(g_held == car)) {
        let_go();
        g_held = car;
    }
    if (const bool lit = !shared().parked.load(std::memory_order_relaxed) || shared().braking(now_ms()); lit != g_held_lit) {
        g_held_lit = lit;
        set_brake_lights(car, lit);
    }
    shared().brake_hold.store(true, std::memory_order_relaxed);
}

// What the vehicle is. Other: a boat, an aircraft, a train or a bicycle, where LT and the clutch button
// mean something else. Unknown: a call failed, or none of them.
enum class Kind { Unknown, Car, Other };
bool g_plane_model = false;  // the last one kind_of looked at
Kind kind_of(const Handle& car) {
    static std::uint64_t model = 0, asked_ms = 0;
    static Kind answer = Kind::Unknown;
    // Asked several times a tick, and a car stays what it is.
    static Handle last;
    const std::uint64_t now = now_ms();
    if (last == car && !(car == Handle{}) && now - asked_ms < 1000) return answer;
    last = {};
    const auto known = [&] {
        if (answer != Kind::Unknown) last = car, asked_ms = now;
        return answer;
    };
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    if (!call(native::kGetEntityModel, c) || c.return_count < 1 || c.returns[0] == 0) return Kind::Unknown;
    if (c.returns[0] == model) return known();
    const std::uint64_t asked = c.returns[0];
    // Whether it is any of these; nothing when a call fails (asked again next time).
    const auto any = [asked](std::initializer_list<std::uint64_t> kinds) -> std::optional<bool> {
        for (const std::uint64_t kind : kinds) {
            vise_native_ctx_v1 k{};
            k.arg_count = 1;
            k.args[0] = asked;
            if (!call(kind, k) || k.return_count < 1) return std::nullopt;
            if ((k.returns[0] & 0xFF) != 0) return true;
        }
        return false;
    };
    const auto road = any({native::kIsThisModelACar, native::kIsThisModelABike, native::kIsThisModelAQuadbike});
    if (!road) return Kind::Unknown;
    Kind kind = *road ? Kind::Car : Kind::Unknown;
    bool plane = false;
    if (!*road) {
        const auto flies = any({native::kIsThisModelAPlane});
        const auto other = any({native::kIsThisModelABoat, native::kIsThisModelAHeli, native::kIsThisModelAJetski,
                                native::kIsThisModelATrain, native::kIsThisModelABicycle});
        plane = flies.value_or(false);
        if (plane || other.value_or(false)) kind = Kind::Other;
        g_plane_model = plane;
        if (!flies || !other) return kind;  // asked again
    }
    g_plane_model = plane;
    model = asked;
    answer = kind;
    if (config().log)
        MT_INFO("vehicle model %llx: %s", static_cast<unsigned long long>(asked),
                kind == Kind::Car ? "car or bike" : kind == Kind::Other ? "boat, aircraft or bicycle" : "other");
    return known();
}
bool has_pedals(const Handle& car) { return kind_of(car) == Kind::Car; }

// The vehicle the player is in (0, 0: none). False when the call failed.
bool vehicle_of(const Handle& ped, Handle& car) {
    vise_native_ctx_v1 c{};
    c.arg_count = 3;  // the last false: not the last car once out of it
    c.args[0] = ped.lo;
    c.args[1] = ped.hi;
    if (!call(native::kGetVehiclePedIsUsing, c) || c.return_count < 2) return false;
    car = {c.returns[0], c.returns[1]};
    return true;
}

// The engine speed of the player's car, to find its gearbox by (RpmMatch).
void read_engine(const Handle& car) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    if (!call(native::kGetVehicleEngineRpm, c) || c.return_count < 1) return;
    const float rpm = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0]));
    if (!(rpm >= 0.0f && rpm < 50000.0f)) return;
    SharedState& s = shared();
    s.car_rpm.store(rpm);
    s.car_rpm_ms.store(now_ms(), std::memory_order_relaxed);
    s.car_rpm_no.fetch_add(1, std::memory_order_release);
}

std::uintptr_t g_base = 0;  // the game's image; 0: the vehicle lookup isn't the function we know

struct ReadMemory {
    template <typename T>
    std::optional<T> operator()(std::uint64_t at) const {
        // Asked every time: a car may go at any moment, and the game's memory with it.
        const auto* p = reinterpret_cast<const T*>(static_cast<std::uintptr_t>(at));
        if (at % alignof(T) != 0 || !readable(p, sizeof(T))) return std::nullopt;
        return *p;
    }
};

// Looks up the gearbox of the player's car, engine on or off (core/player_gearbox.hpp).
void find_gearbox(const Handle& car) {
    if (g_base == 0) return;
    alignas(16) const Handle handle = car;
    const auto resolve = reinterpret_cast<std::uintptr_t (*)(const Handle*)>(g_base + vehicle::kResolveRva);
    const std::uintptr_t gearbox = gearbox_of_vehicle(g_base, resolve(&handle), ReadMemory{});
    SharedState& s = shared();
    if (gearbox == 0) return;
    s.own_car.store(car.lo ^ (car.hi * 0x9E3779B97F4A7C15ull), std::memory_order_relaxed);
    s.own_gearbox.store(gearbox, std::memory_order_release);
    s.own_gearbox_ms.store(now_ms(), std::memory_order_release);
}

// The gearbox of a car someone else drives, for its gauge (hud_passenger_mode).
void ride_along(const Handle& car) {
    std::uint64_t gearbox = 0;
    if (g_base != 0 && !(car == Handle{}) && has_pedals(car)) {
        alignas(16) const Handle handle = car;
        const auto resolve = reinterpret_cast<std::uintptr_t (*)(const Handle*)>(g_base + vehicle::kResolveRva);
        gearbox = gearbox_of_vehicle(g_base, resolve(&handle), ReadMemory{});
    }
    shared().ride_gearbox.store(gearbox, std::memory_order_relaxed);
}

// Whether the player sits in the vehicle's driver's seat.
Driver driver_of(const Handle& car, const Handle& ped) {
    if (car == Handle{}) return Driver::NotPlayer;
    vise_native_ctx_v1 c{};
    c.arg_count = 3;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = static_cast<std::uint32_t>(-1);
    if (!call(native::kGetPedInVehicleSeat, c) || c.return_count < 2) return Driver::Unknown;
    return Handle{c.returns[0], c.returns[1]} == ped ? Driver::Player : Driver::NotPlayer;
}

bool in_air(const Handle& car) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    return call(native::kIsEntityInAir, c) && c.return_count >= 1 && (c.returns[0] & 0xFF) != 0;
}

// The pedals as the game has them, for someone driving with the keyboard.
void read_keys() {
    static KeyPedals keys;
    const auto ask = [](std::uint32_t control) {
        vise_native_ctx_v1 c{};
        c.arg_count = 2;
        c.args[0] = 0;
        c.args[1] = control;
        if (!call(native::kGetControlNormal, c) || c.return_count < 1) return 0.0f;
        return std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0]));
    };
    SharedState& s = shared();
    if (s.drive_keys_live(now_ms())) {
        const bool here = game_has_focus();
        s.key_throttle.store(here && s.throttle_key.load(std::memory_order_relaxed) ? 1.0f : 0.0f);
        s.key_brake.store(here && s.brake_key.load(std::memory_order_relaxed) ? 1.0f : 0.0f);
        return;
    }
    const bool pad = s.rt.load() > 0.02f || s.pad_lt.load() > 0.02f;
    const auto p = keys.update(ask(native::kControlAccelerate), ask(native::kControlBrake), pad,
                               s.reverse_held.load(std::memory_order_relaxed), now_ms());
    s.key_throttle.store(p.throttle);
    s.key_brake.store(p.brake);
    static bool said = false;
    if (!said && p.throttle > 0.0f) {
        said = true;
        MT_INFO("driving with the keyboard: the pedals come from the game; in reverse its own keys are not swapped");
    }
}

// Whether the brake is ours to hold with: reverse is a gear, or something asked for holds the car.
bool may_hold() {
    const SharedState& s = shared();
    return config().reverse_gear || s.selecting() || s.launch_staged.load(std::memory_order_relaxed);
}

// Automatic, standing, the brake let go: the brake lights stay on (auto_brake_lights).
Handle g_lit;
void light_up(const Handle& car, bool held) {
    const SharedState& s = shared();
    // Just let go of: the hold's lights go out first, after this.
    const bool want = !held && !(g_held == car) && config().auto_brake_lights && !s.by_hand() && s.driving(now_ms()) && s.stopped(now_ms()) &&
                      !(s.throttle() > kThrottlePressed);
    if (g_lit == (want ? car : Handle{})) return;
    // Held now: the lights are the hold's.
    if (!(g_lit == Handle{}) && !(held && g_held_lit && g_lit == g_held)) set_brake_lights(g_lit, false);
    g_lit = want ? car : Handle{};
    if (want) set_brake_lights(car, true);
}

// Reads which way the player's car rolls, and holds it still when the brake asks. A
// call that fails leaves the last direction, which counts for a moment only.
// Whether the car is held.
bool roll_and_hold(const Handle& car, float dt) {
    SharedState& s = shared();
    // P doesn't hold it in a cutscene, which may drive the car.
    const bool wanted = may_hold() && (!g_covered || s.braking(now_ms())) && s.wants_hold(now_ms());
    Vec3 facing, velocity;
    std::optional<float> v;
    if (ask_vector(native::kGetEntityForwardVector, car.lo, car.hi, 2, facing) &&
        ask_vector(native::kGetEntitySpeedVector, car.lo, car.hi, 3, velocity))
        v = forward_speed(facing, velocity);
    if (!v) {
        // Unknown which way it moves, but the brake must hold: it is slow enough to just stop.
        if (!wanted) return false;
        hold_still(car, 0.0f, dt);
        return s.brake_hold.load(std::memory_order_relaxed);
    }
    s.on_slope.store(std::fabs(facing.z) > 0.03f, std::memory_order_relaxed);
    s.rolling.store(static_cast<std::int8_t>(rolling_from(s.rolling.load(std::memory_order_relaxed), *v)),
                    std::memory_order_relaxed);
    s.rolling_ms.store(now_ms(), std::memory_order_relaxed);
    // In the air nothing holds it: neither the brake nor the engine.
    if (dropping(facing, velocity, *v) && in_air(car)) return false;
    // Stalled in gear with the clutch out: the engine holds the wheels, so the car jerks to a stop and stays.
    if (s.stalled.load(std::memory_order_relaxed) && !s.clutch.load(std::memory_order_relaxed) &&
        s.gear.load(std::memory_order_relaxed) != 0 && std::fabs(*v) < 4.0f && s.road_speed.load() < 4.0f)
        set_forward_speed(car, hold_speed(*v, dt));
    if (!wanted) return false;
    hold_still(car, *v, dt);
    return s.brake_hold.load(std::memory_order_relaxed);
}

// ---- Engine wear and stalling (core/realism.hpp) ----

RedlineWear g_redline;
float g_wear = 0.0f;  // health lost and not yet taken off
StallWatch g_stall;
Handle g_stalled_car;
Handle g_dead_car;  // just got into, its engine off: stays off until the driver starts it (use_clutch)

void take_health(const Handle& car, float wear) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    if (!call(native::kGetVehicleEngineHealth, c) || c.return_count < 1) return;
    const float health = std::bit_cast<float>(static_cast<std::uint32_t>(c.returns[0]));
    if (!(health >= 0.0f && health <= 1.0f)) return;
    const float next = worn_health(health, wear);
    if (!(next < health)) return;
    vise_native_ctx_v1 w{};
    w.arg_count = 3;
    w.args[0] = car.lo;
    w.args[1] = car.hi;
    w.args[2] = std::bit_cast<std::uint32_t>(1.0f - (1.0f - next) / 5.0f);
    call(native::kSetVehicleEngineHealth, w);
    static bool said = false;
    if (!said || config().log) {
        said = true;
        MT_INFO("engine wear: health %.1f%% -> %.1f%%", static_cast<double>(health * 100.0f), static_cast<double>(next * 100.0f));
    }
}

void wear_engine(const Handle& car, bool driving, float dt) {
    SharedState& s = shared();
    const std::uint32_t shifts = s.shift_wear.exchange(0, std::memory_order_relaxed);
    const Config& c = config();
    if (!driving || !c.engine_damage || s.electric.load(std::memory_order_relaxed)) {
        g_redline.reset();
        g_wear = 0.0f;
        return;
    }
    g_wear += static_cast<float>(shifts) * 1e-6f + g_redline.update(s.rpm.load(), s.top_rpm.load(), c.engine_damage_scale, dt);
    if (g_wear < 0.001f) return;
    take_health(car, g_wear);
    g_wear = 0.0f;
}

// A native without an entity that returns a vector.
bool ask_world(std::uint64_t hash, std::uint32_t args, std::uint64_t arg, Vec3& out) {
    vise_native_ctx_v1 c{};
    c.arg_count = args;
    c.args[0] = arg;
    if (!call(hash, c) || c.return_count < 2) return false;
    const auto f = [](std::uint64_t bits) { return std::bit_cast<float>(static_cast<std::uint32_t>(bits)); };
    out = {f(c.returns[0]), f(c.returns[0] >> 32), f(c.returns[1])};
    return true;
}

// Where the car's engine is from the camera, so the noise comes from where the revving does.
SoundPlace engine_place(const Handle& car) {
    Vec3 camera, rotation, at, facing;
    if (!ask_world(native::kGetFinalRenderedCamCoord, 0, 0, camera) || !ask_world(native::kGetFinalRenderedCamRot, 1, 2, rotation) ||
        !ask_vector(native::kGetEntityCoords, car.lo, car.hi, 3, at))
        return kUsualPlace;
    const Vec3 middle = at;
    bool bone = false;
    vise_native_ctx_v1 c{};
    c.arg_count = 3;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = native::kEngineBone;
    if (call(native::kGetEntityBoneIndexByName, c) && c.return_count >= 1) {
        const auto index = static_cast<std::int32_t>(static_cast<std::uint32_t>(c.returns[0]));
        vise_native_ctx_v1 w{};
        w.arg_count = 3;
        w.args[0] = car.lo;
        w.args[1] = car.hi;
        w.args[2] = static_cast<std::uint32_t>(index);
        if (index >= 0 && call(native::kGetWorldPositionOfEntityBone, w) && w.return_count >= 2) {
            const auto f = [](std::uint64_t bits) { return std::bit_cast<float>(static_cast<std::uint32_t>(bits)); };
            const Vec3 p{f(w.returns[0]), f(w.returns[0] >> 32), f(w.returns[1])};
            bone = std::hypot(p.x - middle.x, p.y - middle.y, p.z - middle.z) < 8.0f;
            if (bone) at = p;
        }
    }
    // No engine bone: most have it in front.
    if (!bone && ask_vector(native::kGetEntityForwardVector, car.lo, car.hi, 2, facing))
        at = {middle.x + 1.3f * facing.x, middle.y + 1.3f * facing.y, middle.z + 1.3f * facing.z};
    const auto place = place_from(camera, rotation, at);
    static int left = 5;
    if (config().log || (left > 0 && left-- > 0)) {
        const SoundPlace p = place.value_or(kUsualPlace);
        MT_INFO("grind from %.1f m right, %.1f ahead, %.1f up of the camera (%s%s)", static_cast<double>(p.right),
                static_cast<double>(p.front), static_cast<double>(p.up), bone ? "engine bone" : "no engine bone", place ? "" : ", made no sense");
    }
    return place.value_or(kUsualPlace);
}

// A gear that wouldn't go in: heard, and felt in the pad.
void grind(const Handle& car) {
    static std::uint32_t last = 0;
    SharedState& s = shared();
    const std::uint32_t count = s.grinds.load(std::memory_order_acquire);
    if (count == last) return;
    last = count;
    const float top = s.top_rpm.load();
    const auto kind = static_cast<GrindKind>(std::min<std::size_t>(s.grind_kind.load(std::memory_order_relaxed), kGrindKinds - 1));
    play_grind(kind, config().grind_volume / 100.0f, top > 0.0f ? s.rpm.load() / top : 0.0f, engine_place(car));
    vise_native_ctx_v1 c{};
    c.arg_count = 3;
    c.args[0] = 0;
    constexpr std::array<std::uint64_t, kGrindKinds> kMs = {180, 400, 650, 900}, kStrength = {130, 200, 255, 255};
    c.args[1] = kMs[static_cast<std::size_t>(kind)];
    c.args[2] = kStrength[static_cast<std::size_t>(kind)];
    call(native::kSetControlShake, c);
}

void set_engine(const Handle& car, bool on, bool instantly, bool no_auto_start) {
    vise_native_ctx_v1 c{};
    c.arg_count = 5;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = on ? 1 : 0;
    c.args[3] = instantly ? 1 : 0;
    c.args[4] = no_auto_start ? 1 : 0;
    call(native::kSetVehicleEngineOn, c);
}

bool engine_runs(const Handle& car) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    return !call(native::kGetIsVehicleEngineRunning, c) || c.return_count < 1 || (c.returns[0] & 0xFF) != 0;
}

// No longer stalled for a reason other than the throttle. `seated`: the engine runs again; else
// it stays off, but the game may start it when someone gets in.
void end_stall(bool seated) {
    if (g_stall.stalled()) set_engine(g_stalled_car, seated, !seated, false);
    g_stall.reset();
    g_stalled_car = {};
    shared().stalled.store(false, std::memory_order_relaxed);
    shared().engine_off.store(false, std::memory_order_relaxed);
}

void stall_engine(const Handle& car, bool manual, bool driving, float dt) {
    SharedState& s = shared();
    if (g_stall.stalled() && !(g_stalled_car == car)) end_stall(false);
    // In a cutscene the game may need the car to run. Not in a shop: that is any garage parked in.
    const Config& c = car_config();
    // With a weapon out the car may work its own clutch: then it stalls only as one without does.
    const bool own_clutch = clutch_required(c) && !s.armed.load(std::memory_order_relaxed);
    if ((!c.stall_engine && !own_clutch) || !manual || g_covered) {
        end_stall(true);
        g_dead_car = {};
        return;
    }
    static bool dead = false;  // off since getting in: the gear in is known only once its gearbox is
    if (!g_stall.stalled()) dead = false;
    if (!(g_dead_car == Handle{}) && g_last == InVehicle::Yes) {
        if (g_dead_car == car && own_clutch) {
            g_stall.stop();
            dead = true;
        }
        g_dead_car = {};
    }
    const bool was = g_stall.stalled();
    StallIn in;
    in.engine_on = was || engine_runs(car);
    in.driving = driving;
    in.clutch = s.clutch.load(std::memory_order_relaxed) || s.launch_staged.load(std::memory_order_relaxed);
    in.gear = s.gear.load(std::memory_order_relaxed);
    in.speed = s.road_speed.load();
    in.rt = s.throttle();
    if (was && !s.drive_keys_live(now_ms()))
        in.rt = std::max(in.rt, s.key_brake.load() * (in.gear < 0 ? 1.0f : 0.0f));  // in reverse either key starts it
    in.idle_speed = s.idle_speed.load();
    in.revs = s.revs_of_idle.load();
    // With the phone or a menu the clutch button is theirs: no stalling for that.
    in.can_stall = c.stall_engine && !s.buttons_taken(now_ms());
    in.needs_clutch = own_clutch;
    const EngineCmd cmd = g_stall.update(in, dt);
    const std::uint64_t own = s.own_gearbox_now(now_ms());
    const bool known = own != 0 && own == s.player.load(std::memory_order_relaxed);
    s.stalled.store(g_stall.stalled() && (!dead || known), std::memory_order_relaxed);
    s.engine_off.store(g_stall.stalled(), std::memory_order_relaxed);
    if (g_stall.stalled()) s.engine_off_ms.store(now_ms(), std::memory_order_relaxed);
    if (cmd == EngineCmd::None) return;
    g_stalled_car = car;
    set_engine(car, cmd == EngineCmd::Restart, cmd == EngineCmd::KeepOff, cmd == EngineCmd::KeepOff);
    if (was != g_stall.stalled()) MT_INFO("engine %s in gear %d", was ? "started" : "stalled", in.gear);
}

ColdStart<Handle> g_cold;

// A bicycle has no engine to be off.
bool is_bicycle(const Handle& car) {
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    if (!call(native::kGetEntityModel, c) || c.return_count < 1) return false;
    vise_native_ctx_v1 k{};
    k.arg_count = 1;
    k.args[0] = c.returns[0];
    return call(native::kIsThisModelABicycle, k) && k.return_count >= 1 && (k.returns[0] & 0xFF) != 0;
}

// At the wheel: a car that stood there dead stays off until the driver starts it. It is in the gear it was left in.
void start_cold(const Handle& car) {
    const auto dead = g_cold.at_wheel(car, [&] { return engine_runs(car); });
    if (!dead) return;
    const bool cold = *dead && !is_bicycle(car);
    g_dead_car = cold ? car : Handle{};
    if (config().log) MT_INFO("got in; the engine was %s", *dead ? "off" : "running");
}

// A native with no arguments that returns a bool; false when the call fails.
bool ask_flag(std::uint64_t hash, bool& out) {
    vise_native_ctx_v1 c{};
    if (!call(hash, c) || c.return_count < 1) return false;
    out = static_cast<std::uint32_t>(c.returns[0]) != 0;
    return true;
}

// What hides the gauge is logged when it changes even without `log`, up to a limit.
bool may_log() {
    static int left = 400;
    return config().log || (left > 0 && left-- > 0);
}

// Whether the player is in a shop with the car (ShopWatch). A call that fails counts as no.
bool in_shop() {
    vise_native_ctx_v1 in{};
    bool indoors = false;
    if (player_ped(g_host, in.args[0], in.args[1])) {
        in.arg_count = 2;
        const bool asked = call(native::kGetInteriorFromEntity, in) && in.return_count >= 1;
        const auto interior = static_cast<std::int32_t>(static_cast<std::uint32_t>(in.returns[0]));
        indoors = asked && interior != 0 && interior != -1;
    }
    static ShopWatch watch;
    static bool last_indoors = false, last_shop = false;
    const float speed = shared().road_speed.load();
    const bool shop = watch.update(indoors, speed, shared().throttle(), now_ms());
    if (g_last == InVehicle::Yes && (indoors != last_indoors || shop != last_shop)) {
        last_indoors = indoors;
        last_shop = shop;
        if (may_log()) MT_INFO("indoors: %d, %.1f m/s -> shop: %d", indoors, static_cast<double>(speed), shop);
    }
    return shop && g_last == InVehicle::Yes;
}

// Whether the game shows a loading screen, plays a cutscene or has faded the screen
// out. A call that fails counts as not hidden.
bool screen_hidden(bool& up) {
    bool loading = false, faded = false, cutscene = false;
    const bool l = ask_flag(native::kGetIsLoadingScreenActive, loading);
    const bool f = ask_flag(native::kIsScreenFadedOut, faded);
    const bool s = ask_flag(native::kIsCutscenePlaying, cutscene);
    static bool said = false;
    if ((!l || !f || !s) && !said) {
        said = true;
        MT_WARN("vehicle probe: %s failed; the gauge may show over it",
                !l ? "GET_IS_LOADING_SCREEN_ACTIVE" : !f ? "IS_SCREEN_FADED_OUT" : "_IS_CUTSCENE_PLAYING");
    }
    static int last = 0;
    const int which = (l && loading ? 1 : 0) | (f && faded ? 2 : 0) | (s && cutscene ? 4 : 0);
    if (which != last && may_log())
        MT_INFO("loading screen: %d, faded out: %d, cutscene: %d", which & 1, which >> 1 & 1, which >> 2 & 1);
    last = which;
    up = g_loaded.update((which & 1) != 0, (which & 2) != 0, now_ms());
    return which != 0;
}

bool g_drove = false;  // the player was at a car's wheel in this tick
bool g_flew = false;   // or at a plane's controls, with plane_throttle_hold on

// The throttle held in a plane, for the game: the trigger alone does it only while the pad is read.
void hold_plane(const Handle& plane) {
    const SharedState& s = shared();
    const float hold = s.plane_gas.load();
    if (!(hold > 0.0f) || s.rt.load() >= hold) return;
    vise_native_ctx_v1 c{};
    c.arg_count = 5;
    c.args[0] = plane.lo;
    c.args[1] = plane.hi;
    c.args[2] = ecs::kPedalGasAction;
    c.args[3] = std::bit_cast<std::uint32_t>(hold);
    call(native::kSetVehicleControlInputFloat, c);
}

InVehicle probe(float dt, bool& held) {
    std::uint64_t lo = 0, hi = 0;
    if (!player_ped(g_host, lo, hi)) return InVehicle::Unknown;
    bool sitting = false, on_foot = false;
    if (!ask_about_ped(native::kIsPedSittingInAnyVehicle, lo, hi, sitting) ||
        !ask_about_ped(native::kIsPedOnFoot, lo, hi, on_foot))
        return InVehicle::Unknown;
    const bool seated = in_vehicle_from(sitting, on_foot) == InVehicle::Yes;
    const Handle ped{lo, hi};
    Handle car;  // also the one being got into
    const bool known = vehicle_of(ped, car);
    const Handle& moving = known && !(car == Handle{}) ? car : ped;
    read_speed(moving.lo, moving.hi);
    if (!seated) {
        ride_along(Handle{});
        // On foot, only on the way in: the car named may be the last one, and LT aims.
        bool getting_into = false;
        if (on_foot && !ask_about_ped(native::kIsPedGettingIntoAVehicle, lo, hi, getting_into)) getting_into = false;
        if (known && (!on_foot || getting_into) && !(car == Handle{}) && has_pedals(car)) {
            shared().getting_in_ms.store(now_ms(), std::memory_order_relaxed);
            g_cold.approach(car, [&] { return engine_runs(car); });
        } else if (on_foot && !getting_into) {
            g_cold.away();
            g_dead_car = {};
        }
        return InVehicle::No;
    }
    if (!known) return InVehicle::Yes;
    const Driver driver = driver_of(car, ped);
    const InVehicle in = in_vehicle_from(sitting, on_foot, driver);
    ride_along(in == InVehicle::No && driver == Driver::NotPlayer && config().hud_passenger_mode ? car : Handle{});
    if (in != InVehicle::Yes) return in;
    // Into another car without getting out: a new seat too.
    static Handle last_car;
    if (!(car == Handle{}) && !(car == last_car)) {
        last_car = car;
        shared().seat_changes.fetch_add(1, std::memory_order_relaxed);
    }
    shared().other_vehicle.store(!(car == Handle{}) && kind_of(car) == Kind::Other, std::memory_order_relaxed);
    if (driver == Driver::Player && has_pedals(car)) {
        extras_know({car.lo, car.hi, lo, hi});
        start_cold(car);
        shared().at_wheel_ms.store(now_ms(), std::memory_order_relaxed);
    }
    if (!(car == Handle{})) {
        find_gearbox(car);
        read_engine(car);
    }
    if (driver == Driver::Player && config().plane_throttle_hold && kind_of(car) == Kind::Other && g_plane_model) {
        g_flew = true;
        hold_plane(car);
    }
    if (driver == Driver::Player && has_pedals(car)) read_keys();
    held = roll_and_hold(car, dt);
    if (driver == Driver::Player && has_pedals(car)) {
        SharedState& s = shared();
        const bool manual = s.input_ready.load(std::memory_order_relaxed) && s.by_hand();
        // The gearbox's own word, not driving(): that also holds while stalled.
        const bool live = manual && s.player.load(std::memory_order_relaxed) != 0 &&
                          recent(s.player_seen_ms.load(std::memory_order_relaxed), now_ms(), kPlayerFreshMs);
        grind(car);
        wear_engine(car, live, dt);
        stall_engine(car, manual, live, dt);
        light_up(car, held);
        const bool handbrake = !g_covered && s.wants_handbrake(now_ms());  // a cutscene may drive the car
        if (!handbrake && !g_handbrake_free) set_flag(native::kSetVehicleHandbrake, car, false);
        g_handbrake_free = true;
        hold_handbrake(handbrake ? car : Handle{});
        extras_drive({car.lo, car.hi, lo, hi}, dt);
        g_drove = true;
    }
    return in;
}

void VISE_CALL tick(void* /*user*/, double dt) {
    if (!g_natives_live) {
        // The script thread hook may come up after init: wait for it.
        int32_t live = 0;
        if (g_host->query_capability(g_host->ctx, sv("natives"), &live) != VISE_OK || !live) {
            // They never come: then it is done without them, by the throttle.
            if (g_waits_since == 0) g_waits_since = now_ms();
            SharedState& s = shared();
            if (now_ms() - g_waits_since >= 60000 && !s.game_loaded.load(std::memory_order_relaxed)) {
                MT_WARN("vehicle probe: no natives; finding the car from the throttle alone");
                s.in_vehicle.store(static_cast<std::int8_t>(InVehicle::Unknown), std::memory_order_relaxed);
                s.screen_hidden.store(false, std::memory_order_relaxed);
                s.game_loaded.store(true, std::memory_order_relaxed);
                s.game_loaded_once.store(true, std::memory_order_relaxed);
            }
            return;
        }
        g_natives_live = true;
        MT_INFO("vehicle probe: natives live");
    }
    shared().script_ms.store(now_ms(), std::memory_order_relaxed);
    // Not for a moment's answer: real ones last.
    bool loaded = false;
    g_covered = g_hidden.update(screen_hidden(loaded), now_ms(), 200) || !loaded;
    if (loaded != shared().game_loaded.load(std::memory_order_relaxed)) {
        MT_INFO(loaded ? "the game has loaded: the mod starts" : "the game is loading: the mod waits");
        shared().game_loaded.store(loaded, std::memory_order_relaxed);
        if (loaded) shared().game_loaded_once.store(true, std::memory_order_relaxed);
    }
    const bool shop = loaded && in_shop();
    shared().shop_ms.store(shop ? now_ms() : 0, std::memory_order_relaxed);
    const bool hidden = g_covered || shop;
    shared().screen_hidden.store(hidden, std::memory_order_relaxed);
    if (hidden != g_last_hidden) {
        if (may_log()) MT_INFO("screen hidden (loading, cutscene, shop or faded out): %s", hidden ? "yes" : "no");
        g_last_hidden = hidden;
    }
    bool held = false;
    g_drove = g_flew = false;
    // While it loads nothing is asked about the player or a car: neither may be there yet.
    if (!loaded) g_seat = {};
    const InVehicle now = loaded ? g_seat.update(probe(static_cast<float>(dt), held), now_ms()) : InVehicle::No;
    shared().in_plane.store(g_flew, std::memory_order_relaxed);
    if (!held) let_go();
    if (!g_drove) hold_handbrake({});
    if (!g_drove && now != InVehicle::Yes) {
        light_up({}, held);
        extras_idle();
    }
    if (now == InVehicle::Yes) shared().ride_gearbox.store(0, std::memory_order_relaxed);
    if (now != InVehicle::Yes) {
        end_stall(false);
        shared().key_throttle.store(0.0f);
        shared().key_brake.store(0.0f);
        shared().other_vehicle.store(false, std::memory_order_relaxed);
    }
    shared().in_vehicle.store(static_cast<std::int8_t>(now), std::memory_order_relaxed);
    if (now == InVehicle::No) extras_left();
    if (now != g_last) {
        shared().seat_changes.fetch_add(1, std::memory_order_relaxed);
        if (config().log)
            MT_INFO("driving a vehicle: %s", now == InVehicle::Yes ? "yes" : now == InVehicle::No ? "no" : "unknown");
        g_last = now;
    }
}

}  // namespace

bool player_ped(const vise_host_api_v1* host, std::uint64_t& lo, std::uint64_t& hi) {
    // Asked several times in one tick: the game once.
    static Handle last;
    static std::uint64_t asked_ms = 0;
    const std::uint64_t now = now_ms();
    if (last == Handle{} || now - asked_ms > 3) {
        last = {};
        vise_native_ctx_v1 c{};
        if (!call_native(host, native::kPlayerPedId, c) || c.return_count < 2) return false;
        last = {c.returns[0], c.returns[1]};
        asked_ms = now;
    }
    lo = last.lo;
    hi = last.hi;
    return !(last == Handle{});
}

void vehicle_probe_install(const vise_host_api_v1* host, std::uintptr_t image_base) {
    if (vise_handle_valid(g_tick)) return;
    const auto* resolve = reinterpret_cast<const void*>(image_base + vehicle::kResolveRva);
    const bool known = readable(resolve, vehicle::kResolvePrologue.size()) &&
                       std::memcmp(resolve, vehicle::kResolvePrologue.data(), vehicle::kResolvePrologue.size()) == 0;
    g_base = known ? image_base : 0;
    if (!known) MT_WARN("vehicle probe: the game's vehicle lookup differs; finding the player's gearbox by its engine");
    if (host->invoke_native == nullptr) {
        MT_WARN("vehicle probe: host can't call natives; finding the car from the throttle alone");
        return;
    }
    g_host = host;
    g_natives_live = false;
    g_waits_since = 0;
    g_loaded = {};
    g_last = InVehicle::Unknown;
    if (const vise_status_t st = host->register_tick(host->ctx, &tick, nullptr, &g_tick); st != VISE_OK) {
        MT_WARN("vehicle probe: register_tick failed (%s); finding the car from the throttle alone",
                vise_status_name(st));
        g_host = nullptr;
        return;
    }
    extras_init(host, g_base);
    // Hidden until the probe can ask the game (the game loads before its scripts run).
    shared().screen_hidden.store(true, std::memory_order_relaxed);
    g_last_hidden = true;
    shared().in_vehicle.store(static_cast<std::int8_t>(InVehicle::No), std::memory_order_relaxed);
    shared().game_loaded.store(false, std::memory_order_relaxed);
    shared().game_loaded_once.store(false, std::memory_order_relaxed);
    MT_INFO("the mod waits until the game has loaded");
}

void vehicle_probe_shutdown(const vise_host_api_v1* host) {
    stop_grind();
    // Where no native can be called any more, the next load does it (g_handbrake_free).
    hold_handbrake({});
    let_go();
    extras_shutdown();
    shared().ride_gearbox.store(0, std::memory_order_relaxed);
    shared().in_plane.store(false, std::memory_order_relaxed);
    g_stall.reset();
    g_dead_car = {};
    g_cold.away();
    shared().engine_off.store(false, std::memory_order_relaxed);
    shared().stalled.store(false, std::memory_order_relaxed);
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    g_host = nullptr;
    g_held = {};
    g_handbrake = {};
    g_held_lit = g_handbrake_free = false;
    g_base = 0;
    shared().own_gearbox_ms.store(0, std::memory_order_relaxed);
    shared().script_ms.store(0, std::memory_order_relaxed);
    shared().brake_hold.store(false, std::memory_order_relaxed);
    shared().key_throttle.store(0.0f);
    shared().key_brake.store(0.0f);
    shared().other_vehicle.store(false, std::memory_order_relaxed);
    shared().in_vehicle.store(static_cast<std::int8_t>(InVehicle::Unknown), std::memory_order_relaxed);
    shared().screen_hidden.store(false, std::memory_order_relaxed);
    shared().game_loaded.store(true, std::memory_order_relaxed);
    shared().game_loaded_once.store(true, std::memory_order_relaxed);
    shared().shop_ms.store(0, std::memory_order_relaxed);
}

}  // namespace mt::plugin
