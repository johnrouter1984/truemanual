#include "plugin/input_keyboard.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>

#include "core/keyboard.hpp"
#include "core/shared_state.hpp"
#include "plugin/host_log.hpp"
#include "plugin/pad_reader.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

vise_handle_t g_tick{};
KeyboardInput g_keys;
SoftThrottle g_soft;
PlaneHold g_plane;

bool held(std::uint8_t vk) { return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

void VISE_CALL tick(void* /*user*/, double /*dt*/) {
    SharedState& s = shared();
    if (!s.input_ready.load(std::memory_order_acquire)) return;
    const Config& c = config();
    const KeyBindings& k = c.keys;
    KeysDown down{};
    if (uses_keys(c.input) && game_has_focus())
        down = {held(k.up), held(k.down), c.use_clutch && held(k.clutch), held(k.toggle), held(k.gauge)};

    const std::uint64_t now = now_ms();
    if (s.drop_quiet_pad(now)) MT_INFO("input: the controller is gone; its clutch and triggers are let go");
    const bool driving = s.driving(now);
    const ShiftContext ctx = shift_context(driving, now);
    const ShiftOutput o = g_keys.update(down, ctx);
    s.take(o.toggled, o.shift);
    if (o.gauge_toggled) s.gauge_on.store(!s.gauge_on.load(std::memory_order_relaxed), std::memory_order_relaxed);
    s.hold_clutch(s.key_clutch, o.clutch);

    // A truck's range and splitter.
    static bool range_was = false, split_was = false;
    const bool trucks = s.has_truck_range(car_config()) && game_has_focus() && driving && !ctx.menu;
    const bool range = trucks && held(k.range), split = trucks && held(k.split);
    if (range && !range_was) s.switch_range();
    if (split && !split_was) s.switch_split();
    range_was = range;
    split_was = split;

    static bool park_was = false;
    const bool park = uses_keys(c.input) && s.selecting() && game_has_focus() && driving && !ctx.menu && held(k.park);
    if (park && !park_was) s.park_presses.fetch_add(1, std::memory_order_relaxed);
    park_was = park;

    // The game's handbrake key. Only looked at, for launch control.
    s.key_handbrake.store(driving && !ctx.menu && game_has_focus() && held(VK_SPACE), std::memory_order_relaxed);

    // Only the key's: a trigger does this by itself.
    const bool key_gas = s.key_throttle.load() > 0.0f && s.rt.load() < 0.05f;
    const float cap = g_soft.step(c.kb_soft_throttle && s.lever() && driving, key_gas, c.kb_soft_throttle_cap, now);
    s.key_cap.store(cap < 1.0f ? cap : 0.0f);

    if (s.in_plane.load(std::memory_order_relaxed)) {
        PlaneHold::In in;
        in.toggle = s.plane_toggles.exchange(0, std::memory_order_relaxed) % 2 != 0;
        in.steps = s.plane_steps.exchange(0, std::memory_order_relaxed);
        in.preset = c.plane_throttle_preset;
        const bool here = game_has_focus();
        in.gas = s.rt.load() > 0.35f || (here && held(k.throttle));
        in.brake = s.pad_lt.load() > 0.35f || (here && held(k.brake));
        s.plane_gas.store(g_plane.step(in, now));
    } else {
        g_plane.reset();
        s.plane_gas.store(0.0f);
        s.plane_toggles.store(0, std::memory_order_relaxed);
        s.plane_steps.store(0, std::memory_order_relaxed);
    }
}

}  // namespace

// Whether the foreground window is one of this process's (the game's): keys
// pressed in another window are not ours.
bool game_has_focus() {
    // Asked several times in one tick: Windows once.
    static std::atomic<std::uint64_t> last{0};  // when, times two, and the answer
    const std::uint64_t now = now_ms();
    if (const std::uint64_t l = last.load(std::memory_order_relaxed); l != 0 && now - (l >> 1) <= 3) return (l & 1) != 0;
    DWORD pid = 0;
    if (const HWND fg = GetForegroundWindow(); fg != nullptr) GetWindowThreadProcessId(fg, &pid);
    const bool ours = pid == GetCurrentProcessId();
    last.store(now << 1 | (ours ? 1u : 0u), std::memory_order_relaxed);
    return ours;
}

void keyboard_install(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) return;
    g_keys = KeyboardInput{};
    if (const vise_status_t st = host->register_tick(host->ctx, &tick, nullptr, &g_tick); st != VISE_OK) {
        MT_WARN("keyboard: register_tick failed (%s); the shift keys do nothing", vise_status_name(st));
        g_tick = {};
    }
}

void keyboard_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    SharedState& s = shared();
    s.hold_clutch(s.key_clutch, false);
    s.key_handbrake.store(false, std::memory_order_relaxed);
    s.key_cap.store(0.0f);
    s.plane_gas.store(0.0f);
}

}  // namespace mt::plugin
