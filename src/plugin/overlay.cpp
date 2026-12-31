#include "plugin/overlay.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <vector>

#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

struct Drawing {
    vise_hud_fn draw;
    vise_handle_t handle{};  // not valid: still waits
};

// Script thread only (and VISE's start and end of the plugin).
const vise_host_api_v1* g_host = nullptr;
std::vector<Drawing> g_drawings;
bool g_waits = false;
vise_handle_t g_tick{};

bool enter(Drawing& d) {
    const vise_status_t st = g_host->register_hud(g_host->ctx, d.draw, nullptr, &d.handle);
    if (st == VISE_OK) return true;
    d.handle = {};
    MT_WARN("overlay: register_hud failed (%s)", vise_status_name(st));
    return false;
}

void VISE_CALL tick(void* /*user*/, double /*dt*/) {
    if (!g_waits || !shared().game_loaded_once.load(std::memory_order_relaxed)) return;
    g_waits = false;
    std::erase_if(g_drawings, [](Drawing& d) { return !vise_handle_valid(d.handle) && !enter(d); });
    MT_INFO("overlay: drawing from now on, %s", GetModuleHandleW(L"vise-menu.asi") != nullptr ? "with VISE Menu" : "without VISE Menu");
}

// VISE Menu, and a VISE that hands it what is to be drawn.
bool drawn_by_menu(const std::wstring& plugins) {
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    return core != nullptr && GetProcAddress(core, "vise_core_poll_external_hud_v1") != nullptr &&
           GetFileAttributesW((plugins + L"\\vise-menu.asi").c_str()) != INVALID_FILE_ATTRIBUTES;
}

}  // namespace

void overlay_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& plugins) {
    g_drawings.clear();
    g_waits = false;
    g_host = overlay_draw && host->register_hud != nullptr ? host : nullptr;
    if (g_host == nullptr || !drawn_by_menu(plugins)) return;
    if (host->register_tick(host->ctx, &tick, nullptr, &g_tick) != VISE_OK) {
        g_tick = {};
        return;
    }
    g_waits = true;
    MT_INFO("overlay: drawing waits until the game has loaded, so VISE can leave DirectX 12 alone");
}

bool overlay_add(vise_hud_fn draw) {
    if (g_host == nullptr) return false;
    Drawing d{draw};
    if (!g_waits && !enter(d)) return false;
    g_drawings.push_back(d);
    return true;
}

void overlay_remove(vise_hud_fn draw) {
    const auto it = std::find_if(g_drawings.begin(), g_drawings.end(), [&](const Drawing& d) { return d.draw == draw; });
    if (it == g_drawings.end()) return;
    if (vise_handle_valid(it->handle) && g_host->unregister_hud != nullptr) g_host->unregister_hud(g_host->ctx, it->handle);
    g_drawings.erase(it);
}

void overlay_shutdown() {
    if (g_host == nullptr) return;
    while (!g_drawings.empty()) overlay_remove(g_drawings.back().draw);
    if (vise_handle_valid(g_tick)) g_host->unregister_tick(g_host->ctx, g_tick);
    g_tick = {};
    g_waits = false;
    g_host = nullptr;
}

}  // namespace mt::plugin
