#include "plugin/menu_watch.hpp"

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include <vise.hpp>
#include <vise/game_ui.hpp>

#include "core/game_facts.hpp"
#include "core/phone_use.hpp"
#include "core/shared_state.hpp"
#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

using GetGameUiFn = int(VISE_CALL*)(void* out_api, std::uint32_t api_size);

const vise_host_api_v1* g_host = nullptr;
vise_handle_t g_tick{};
vise_gameui_api_v1 g_ui{};
bool g_vise_knows_phone = false, g_vise_knows_calls = false;
FrameWatch g_frames;
PhoneWatch g_phone;
PhoneSignal g_signal;
bool g_last_signal = false, g_last_keys = false;
bool g_last_phone = false, g_last_out = false, g_last_call = false, g_last_paused = false, g_last_vise = false;

// Whether the phone's home screen is up, as VISE follows it.
bool phone_home() {
    std::int32_t open = 0;
    return g_vise_knows_phone && g_ui.phone_is_open(g_ui.ctx, &open) == VISE_OK && open != 0;
}

// The game's word on whether the player has the phone out, calls included.
bool phone_out() {
    vise_native_ctx_v1 p{};
    if (!call_native(g_host, game::native::kPlayerPedId, p) || p.return_count < 2) return false;
    if (p.returns[0] == 0 && p.returns[1] == 0) return false;
    vise_native_ctx_v1 c{};
    c.arg_count = 3;
    c.args[0] = p.returns[0];
    c.args[1] = p.returns[1];
    return call_native(g_host, game::native::kIsPedRunningMobilePhoneTask, c) && c.return_count >= 1 &&
           (c.returns[0] & 0xFF) != 0;
}

// What the game says of the phone, for PhoneSignal. A call that fails: 0.
PhoneSignal::Values phone_values(bool out) {
    PhoneSignal::Values v{out ? 1 : 0, 0, 0};
    vise_native_ctx_v1 p{};
    if (!call_native(g_host, game::native::kPlayerPedId, p) || p.return_count < 2) return v;
    if (p.returns[0] == 0 && p.returns[1] == 0) return v;
    const auto ask = [&](std::uint64_t hash, std::uint32_t mask) {
        vise_native_ctx_v1 c{};
        c.arg_count = 2;
        c.args[0] = p.returns[0];
        c.args[1] = p.returns[1];
        if (!call_native(g_host, hash, c) || c.return_count < 1) return std::int32_t{0};
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(c.returns[0]) & mask);
    };
    v[1] = ask(game::native::kIsPedMobilePhoneActive, 0xFFu);
    v[2] = ask(game::native::kGetMobilePhoneStateForPed, 0xFFFFFFFFu);
    static PhoneSignal::Values last{};
    static int left = 300;  // logged without `log` too, up to a limit
    if (v != last && (config().log || (left > 0 && left-- > 0)))
        MT_INFO("phone, the game says: task %d, active %d, state %d", v[0], v[1], v[2]);
    last = v;
    return v;
}

// Whether a call is connected: the game's own flag on its call screen, as VISE reads it.
bool on_call() {
    if (!g_vise_knows_calls) return false;
    vise_gameui_phone_call_info_t info{};
    info.size = sizeof(info);
    return g_ui.phone_call_state(g_ui.ctx, &info) == VISE_OK && info.is_on_call != 0;
}

// The pause menu freezes the game's frame count while scripts go on.
bool paused(std::uint64_t now) {
    vise_native_ctx_v1 c{};
    if (!call_native(g_host, game::native::kGetFrameCount, c) || c.return_count < 1) return false;
    return g_frames.frozen(static_cast<std::uint32_t>(c.returns[0]), now);
}

void say(bool& last, bool now, const char* what) {
    if (now == last) return;
    last = now;
    if (config().log) MT_INFO("%s: %s", what, now ? "yes" : "no");
}

void VISE_CALL tick(void* /*user*/, double /*dt*/) {
    const std::uint64_t now = now_ms();
    const bool out = phone_out(), call = on_call();
    // An older VISE can't see the home screen: then the phone being out is all there is.
    const bool phone = g_phone.open(g_vise_knows_phone ? phone_home() : out, out, call);
    SharedState& s = shared();
    const bool fast = s.vehicle() == InVehicle::Yes && s.road_speed.load() > 10.0f && s.throttle() > 0.5f;
    const bool signal = g_signal.update(phone_values(out), s.phone_opened_ms.load(std::memory_order_relaxed), fast, now);
    const bool keys = s.phone_keys.load(std::memory_order_relaxed);
    s.phone_known.store(g_signal.proven(), std::memory_order_relaxed);
    s.on_call.store(call, std::memory_order_relaxed);
    const bool pause = paused(now), vise_menu = vise::Host(g_host).is_menu_open();
    if (phone_has_buttons(phone || signal, call) || pause || vise_menu) shared().menu_open_ms.store(now, std::memory_order_relaxed);
    else shared().menu_open_ms.store(0, std::memory_order_relaxed);
    say(g_last_phone, phone, "phone open");
    static int left = 300;
    if ((signal != g_last_signal || keys != g_last_keys) && (config().log || (left > 0 && left-- > 0)))
        MT_INFO("phone in use: by the game %d (proven %d), by the buttons %d", signal, g_signal.proven(), keys);
    g_last_signal = signal;
    g_last_keys = keys;
    say(g_last_out, out, "phone out");
    say(g_last_call, call, "on a phone call (shifting allowed)");
    say(g_last_paused, pause, "pause menu open");
    say(g_last_vise, vise_menu, "VISE menu open");
}

}  // namespace

void menu_watch_install(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick) || host->invoke_native == nullptr) return;
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    const FARPROC found = core ? GetProcAddress(core, "vise_core_get_gameui_api") : nullptr;
    const auto get = reinterpret_cast<GetGameUiFn>(reinterpret_cast<void*>(found));
    g_ui = {};
    constexpr std::size_t kNeeded = offsetof(vise_gameui_api_v1, phone_is_open) + sizeof(g_ui.phone_is_open);
    g_vise_knows_phone = get != nullptr && get(&g_ui, sizeof(g_ui)) != 0 && g_ui.size >= kNeeded &&
                         g_ui.version == VISE_GAMEUI_API_VERSION && g_ui.phone_is_open != nullptr;
    constexpr std::size_t kCalls = offsetof(vise_gameui_api_v1, phone_call_state) + sizeof(g_ui.phone_call_state);
    g_vise_knows_calls = g_vise_knows_phone && g_ui.size >= kCalls && g_ui.phone_call_state != nullptr;
    if (!g_vise_knows_calls) MT_INFO("menus: this VISE can't tell a phone call; no shifting during one");
    if (!g_vise_knows_phone) MT_INFO("menus: this VISE can't tell when the phone is open; asking the game");
    g_host = host;
    g_frames = {};
    g_phone = {};
    g_signal = {};
    if (host->register_tick(host->ctx, &tick, nullptr, &g_tick) != VISE_OK) {
        g_tick = {};
        g_host = nullptr;
        MT_WARN("menus: register_tick failed; the shift buttons also shift in the phone and menus");
    }
}

void menu_watch_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    g_host = nullptr;
    shared().menu_open_ms.store(0, std::memory_order_relaxed);
}

}  // namespace mt::plugin
