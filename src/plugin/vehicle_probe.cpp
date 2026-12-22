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

// Reads the ped's speed in m/s (it follows the car it sits in, S4). A call that fails
// leaves the last one: a 0 would read as stopped, which cuts the brake and lets reverse in.
void read_ped_speed(std::uint64_t lo, std::uint64_t hi) {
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

// Reads which way the player's car rolls. A call that fails leaves the last answer,
// which counts for a moment only.
void read_rolling(std::uint64_t ped_lo, std::uint64_t ped_hi) {
    vise_native_ctx_v1 c{};
    c.arg_count = 3;  // the last false: not the last car once out of it
    c.args[0] = ped_lo;
    c.args[1] = ped_hi;
    if (!call(native::kGetVehiclePedIsUsing, c) || c.return_count < 2) return;
    const std::uint64_t lo = c.returns[0], hi = c.returns[1];
    if (lo == 0 && hi == 0) return;
    Vec3 facing, velocity;
    if (!ask_vector(native::kGetEntityForwardVector, lo, hi, 2, facing) ||
        !ask_vector(native::kGetEntitySpeedVector, lo, hi, 3, velocity))
        return;
    const auto v = forward_speed(facing, velocity);
    if (!v) return;
    SharedState& s = shared();
    s.rolling.store(static_cast<std::int8_t>(rolling_from(s.rolling.load(std::memory_order_relaxed), *v)),
                    std::memory_order_relaxed);
    s.rolling_ms.store(now_ms(), std::memory_order_relaxed);
}

// A native with no arguments that returns a bool; false when the call fails.
bool ask_flag(std::uint64_t hash, bool& out) {
    vise_native_ctx_v1 c{};
    if (!call(hash, c) || c.return_count < 1) return false;
    out = static_cast<std::uint32_t>(c.returns[0]) != 0;
    return true;
}

// Whether the game shows a loading screen or has faded the screen out. A call
// that fails counts as not hidden.
bool screen_hidden() {
    bool loading = false, faded = false;
    const bool l = ask_flag(native::kGetIsLoadingScreenActive, loading);
    const bool f = ask_flag(native::kIsScreenFadedOut, faded);
    static bool said = false;
    if ((!l || !f) && !said) {
        said = true;
        MT_WARN("vehicle probe: %s failed; the gauge may show over it",
                !l ? "GET_IS_LOADING_SCREEN_ACTIVE" : "IS_SCREEN_FADED_OUT");
    }
    return (l && loading) || (f && faded);
}

InVehicle probe() {
    vise_native_ctx_v1 c{};
    if (!call(native::kPlayerPedId, c) || c.return_count < 2) return InVehicle::Unknown;
    const std::uint64_t lo = c.returns[0], hi = c.returns[1];
    if (lo == 0 && hi == 0) return InVehicle::Unknown;
    read_ped_speed(lo, hi);
    bool sitting = false, on_foot = false;
    if (!ask_about_ped(native::kIsPedSittingInAnyVehicle, lo, hi, sitting) ||
        !ask_about_ped(native::kIsPedOnFoot, lo, hi, on_foot))
        return InVehicle::Unknown;
    const InVehicle in = in_vehicle_from(sitting, on_foot);
    if (in == InVehicle::Yes) read_rolling(lo, hi);
    return in;
}

void VISE_CALL tick(void* /*user*/, double /*dt*/) {
    if (!g_natives_live) {
        // The script thread hook may come up after init: wait for it.
        int32_t live = 0;
        if (g_host->query_capability(g_host->ctx, sv("natives"), &live) != VISE_OK || !live)
            return;
        g_natives_live = true;
        MT_INFO("vehicle probe: natives live");
    }
    const bool hidden = screen_hidden();
    shared().screen_hidden.store(hidden, std::memory_order_relaxed);
    if (hidden != g_last_hidden) {
        if (config().log) MT_INFO("screen hidden (loading or faded out): %s", hidden ? "yes" : "no");
        g_last_hidden = hidden;
    }
    const InVehicle now = probe();
    shared().in_vehicle.store(static_cast<std::int8_t>(now), std::memory_order_relaxed);
    if (now != g_last) {
        if (config().log)
            MT_INFO("in a vehicle: %s", now == InVehicle::Yes ? "yes" : now == InVehicle::No ? "no" : "unknown");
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
    shared().in_vehicle.store(static_cast<std::int8_t>(InVehicle::Unknown), std::memory_order_relaxed);
    shared().screen_hidden.store(false, std::memory_order_relaxed);
}

}  // namespace mt::plugin
