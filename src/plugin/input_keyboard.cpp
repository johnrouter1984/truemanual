#include "plugin/input_keyboard.hpp"

#include <windows.h>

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
    if (o.toggled) s.toggle();
    if (o.gauge_toggled) s.gauge_on.store(!s.gauge_on.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (o.shift != 0) s.pending.fetch_add(o.shift, std::memory_order_relaxed);
    s.hold_clutch(s.key_clutch, o.clutch);

    // A truck's range and splitter.
    static bool range_was = false, split_was = false;
    const bool trucks = c.truck_range_splitter != TruckMode::Off && game_has_focus() && driving && !ctx.menu;
    const bool range = trucks && held(k.range), split = trucks && held(k.split);
    if (range && !range_was) s.truck_low.store(!s.truck_low.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (split && !split_was) s.truck_split.store(!s.truck_split.load(std::memory_order_relaxed), std::memory_order_relaxed);
    range_was = range;
    split_was = split;
}

}  // namespace

// Whether the foreground window is one of this process's (the game's): keys
// pressed in another window are not ours.
bool game_has_focus() {
    HWND fg = GetForegroundWindow();
    if (fg == nullptr) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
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
    shared().hold_clutch(shared().key_clutch, false);
}

}  // namespace mt::plugin
