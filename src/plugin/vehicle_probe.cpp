#include "plugin/vehicle_probe.hpp"

#include <bit>
#include <cstdint>
#include <string_view>

#include "core/game_facts.hpp"
#include "plugin/host_log.hpp"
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
bool g_last_hidden = false;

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

void set_brake_lights(const Handle& car, bool on) {
    vise_native_ctx_v1 c{};
    c.arg_count = 3;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = on ? 1 : 0;
    call(native::kSetVehicleBrakeLights, c);
}

void let_go() {
    shared().brake_hold.store(false, std::memory_order_relaxed);
    if (g_held == Handle{}) return;
    set_brake_lights(g_held, false);
    g_held = {};
}

// The brake alone with the car nearly stopped: bring it to a stop and hold it there
// (core/triggers.hpp). The lights too: the game sees no brake then.
void hold_still(const Handle& car, float forward, float dt) {
    vise_native_ctx_v1 c{};
    c.arg_count = 4;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    c.args[2] = std::bit_cast<std::uint32_t>(hold_speed(forward, dt));
    c.args[3] = 0;
    if (!call(native::kSetVehicleForwardSpeed, c)) return let_go();
    if (!(g_held == car)) {
        let_go();
        g_held = car;
        set_brake_lights(car, true);
    }
    shared().brake_hold.store(true, std::memory_order_relaxed);
}

// Whether the vehicle is a car, motorbike or quad: LT means something else in a plane or boat.
bool has_pedals(const Handle& car) {
    static std::uint64_t model = 0;
    static bool answer = false;
    vise_native_ctx_v1 c{};
    c.arg_count = 2;
    c.args[0] = car.lo;
    c.args[1] = car.hi;
    if (!call(native::kGetEntityModel, c) || c.return_count < 1 || c.returns[0] == 0) return false;
    if (c.returns[0] == model) return answer;
    const std::uint64_t asked = c.returns[0];
    bool any = false;
    for (const std::uint64_t kind : {native::kIsThisModelACar, native::kIsThisModelABike, native::kIsThisModelAQuadbike}) {
        vise_native_ctx_v1 k{};
        k.arg_count = 1;
        k.args[0] = asked;
        if (!call(kind, k) || k.return_count < 1) return false;  // asked again next time
        any = any || (k.returns[0] & 0xFF) != 0;
    }
    model = asked;
    answer = any;
    if (config().log) MT_INFO("vehicle model %llx: %s", static_cast<unsigned long long>(asked), any ? "car or bike" : "other");
    return any;
}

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

// Reads which way the player's car rolls, and holds it still when the brake asks. A
// call that fails leaves the last direction, which counts for a moment only.
// Whether the car is held.
bool roll_and_hold(const Handle& car, float dt) {
    Vec3 facing, velocity;
    if (!ask_vector(native::kGetEntityForwardVector, car.lo, car.hi, 2, facing) ||
        !ask_vector(native::kGetEntitySpeedVector, car.lo, car.hi, 3, velocity))
        return false;
    const auto v = forward_speed(facing, velocity);
    if (!v) return false;
    SharedState& s = shared();
    s.rolling.store(static_cast<std::int8_t>(rolling_from(s.rolling.load(std::memory_order_relaxed), *v)),
                    std::memory_order_relaxed);
    s.rolling_ms.store(now_ms(), std::memory_order_relaxed);
    if (!config().reverse_gear || !s.wants_hold(now_ms())) return false;
    hold_still(car, *v, dt);
    return s.brake_hold.load(std::memory_order_relaxed);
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
ShopWatch::Answer in_shop() {
    ShopWatch::Signs g;
    vise_native_ctx_v1 id{}, c{}, t{}, ped{}, in{};
    if (call(native::kPlayerId, id) && id.return_count >= 1) {
        c.arg_count = 1;
        c.args[0] = static_cast<std::uint32_t>(id.returns[0]);
        g.control_off = call(native::kIsPlayerControlOn, c) && c.return_count >= 1 && (c.returns[0] & 0xFF) == 0;
    }
    bool driving = false, cinematic = false, idle = false;
    g.game_camera = ask_flag(native::kIsGameplayCamRendering, driving) &&
                    ask_flag(native::kIsCinematicCamRendering, cinematic) &&
                    ask_flag(native::kIsCinematicIdleCamRendering, idle) && !driving && !cinematic && !idle;
    t.arg_count = 1;  // false: any script's
    g.talking = call(native::kIsAnyConversationOngoing, t) && t.return_count >= 1 && (t.returns[0] & 0xFF) != 0;
    if (call(native::kPlayerPedId, ped) && ped.return_count >= 2 && (ped.returns[0] != 0 || ped.returns[1] != 0)) {
        in.arg_count = 2;
        in.args[0] = ped.returns[0];
        in.args[1] = ped.returns[1];
        const bool asked = call(native::kGetInteriorFromEntity, in) && in.return_count >= 1;
        const auto interior = static_cast<std::int32_t>(static_cast<std::uint32_t>(in.returns[0]));
        g.indoors = asked && interior != 0 && interior != -1;
    }
    static ShopWatch watch;
    static ShopWatch::Signs last{};
    static ShopWatch::Answer last_answer{};
    const float speed = shared().road_speed.load();
    const ShopWatch::Answer a = watch.update(g, speed, shared().rt.load(), now_ms());
    if (g_last == InVehicle::Yes && (!(g == last) || !(a == last_answer))) {
        last = g;
        last_answer = a;
        if (may_log())
            MT_INFO("shop: controls taken %d, own camera %d, talking %d, indoors %d, %.1f m/s -> hide gauge %d, its buttons %d",
                    g.control_off, g.game_camera, g.talking, g.indoors, static_cast<double>(speed), a.hide, a.menu);
    }
    return a;
}

// Whether the game shows a loading screen, plays a cutscene or has faded the screen
// out. A call that fails counts as not hidden.
bool screen_hidden() {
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
    return which != 0;
}

InVehicle probe(float dt, bool& held) {
    vise_native_ctx_v1 c{};
    if (!call(native::kPlayerPedId, c) || c.return_count < 2) return InVehicle::Unknown;
    const std::uint64_t lo = c.returns[0], hi = c.returns[1];
    if (lo == 0 && hi == 0) return InVehicle::Unknown;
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
        // On foot, only on the way in: the car named may be the last one, and LT aims.
        bool getting_into = false;
        if (on_foot && !ask_about_ped(native::kIsPedGettingIntoAVehicle, lo, hi, getting_into)) getting_into = false;
        if (known && (!on_foot || getting_into) && !(car == Handle{}) && has_pedals(car))
            shared().getting_in_ms.store(now_ms(), std::memory_order_relaxed);
        return InVehicle::No;
    }
    if (!known) return InVehicle::Yes;
    const Driver driver = driver_of(car, ped);
    const InVehicle in = in_vehicle_from(sitting, on_foot, driver);
    if (in != InVehicle::Yes) return in;
    // Into another car without getting out: a new seat too.
    static Handle last_car;
    if (!(car == Handle{}) && !(car == last_car)) {
        last_car = car;
        shared().seat_changes.fetch_add(1, std::memory_order_relaxed);
    }
    if (driver == Driver::Player && has_pedals(car)) shared().at_wheel_ms.store(now_ms(), std::memory_order_relaxed);
    if (!(car == Handle{})) read_engine(car);
    held = roll_and_hold(car, dt);
    return in;
}

void VISE_CALL tick(void* /*user*/, double dt) {
    if (!g_natives_live) {
        // The script thread hook may come up after init: wait for it.
        int32_t live = 0;
        if (g_host->query_capability(g_host->ctx, sv("natives"), &live) != VISE_OK || !live)
            return;
        g_natives_live = true;
        MT_INFO("vehicle probe: natives live");
    }
    const ShopWatch::Answer shop = in_shop();
    shared().shop_ms.store(shop.menu ? now_ms() : 0, std::memory_order_relaxed);
    // Not for a moment's answer: real ones last.
    const bool hidden = g_hidden.update(screen_hidden(), now_ms(), 200) || shop.hide;
    shared().screen_hidden.store(hidden, std::memory_order_relaxed);
    if (hidden != g_last_hidden) {
        if (may_log()) MT_INFO("screen hidden (loading, cutscene, shop or faded out): %s", hidden ? "yes" : "no");
        g_last_hidden = hidden;
    }
    bool held = false;
    const InVehicle now = g_seat.update(probe(static_cast<float>(dt), held), now_ms());
    if (!held) let_go();
    shared().in_vehicle.store(static_cast<std::int8_t>(now), std::memory_order_relaxed);
    if (now != g_last) {
        shared().seat_changes.fetch_add(1, std::memory_order_relaxed);
        if (config().log)
            MT_INFO("driving a vehicle: %s", now == InVehicle::Yes ? "yes" : now == InVehicle::No ? "no" : "unknown");
        g_last = now;
    }
}

}  // namespace

void vehicle_probe_install(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) return;
    if (host->invoke_native == nullptr) {
        MT_WARN("vehicle probe: host can't call natives; finding the car from the throttle alone");
        return;
    }
    g_host = host;
    g_natives_live = false;
    g_last = InVehicle::Unknown;
    if (const vise_status_t st = host->register_tick(host->ctx, &tick, nullptr, &g_tick); st != VISE_OK) {
        MT_WARN("vehicle probe: register_tick failed (%s); finding the car from the throttle alone",
                vise_status_name(st));
        g_host = nullptr;
        return;
    }
    // Hidden until the probe can ask the game (the game loads before its scripts run).
    shared().screen_hidden.store(true, std::memory_order_relaxed);
    g_last_hidden = true;
}

void vehicle_probe_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    g_host = nullptr;
    g_held = {};
    shared().brake_hold.store(false, std::memory_order_relaxed);
    shared().in_vehicle.store(static_cast<std::int8_t>(InVehicle::Unknown), std::memory_order_relaxed);
    shared().screen_hidden.store(false, std::memory_order_relaxed);
    shared().shop_ms.store(0, std::memory_order_relaxed);
}

}  // namespace mt::plugin
