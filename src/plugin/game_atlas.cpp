#include "plugin/game_atlas.hpp"

#include <windows.h>

#include <atomic>
#include <cstddef>

#include <vise/game_ui.hpp>

#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

using GetGameUiFn = int(VISE_CALL*)(void* out_api, std::uint32_t api_size);

vise_handle_t g_tick{};
vise_gameui_api_v1 g_ui{};
double g_wait = 0.0;  // seconds until the next ask
std::atomic<const GameAtlas*> g_atlas{nullptr};  // never freed: the overlay thread reads it
std::atomic<bool> g_never{false};

const GameAtlas* copy(const vise_gameui_atlas& a) {
    if (a.width == 0 || a.height == 0 || a.font_count == 0 || a.fonts == nullptr) return nullptr;
    auto* out = new GameAtlas;
    out->key = a.key;
    out->texture = a.texture_hash;
    out->w = static_cast<float>(a.width);
    out->h = static_cast<float>(a.height);
    for (std::uint32_t i = 0; i < a.font_count; ++i) {
        const auto& f = a.fonts[i];
        AtlasFont c;
        c.face = f.face != nullptr ? f.face : "plain";
        c.size = f.size;
        c.line = f.line;
        c.pad = f.pad;
        c.cap_top = f.cap_top;
        c.cap = f.cap;
        for (std::uint32_t g = 0; f.glyphs != nullptr && g < f.glyph_count; ++g) {
            const auto& s = f.glyphs[g];
            c.glyphs.push_back({s.code, s.x, s.y, s.w, s.h, s.xoff, s.advance});
        }
        out->fonts.push_back(std::move(c));
    }
    const auto add = [&](const vise_gameui_atlas_rect* r, std::uint32_t n) {
        for (std::uint32_t i = 0; r != nullptr && i < n; ++i)
            if (r[i].name != nullptr) out->pictures.push_back({r[i].name, {r[i].x, r[i].y, r[i].w, r[i].h}});
    };
    add(a.icons, a.icon_count);
    add(a.shapes, a.shape_count);
    return out;
}

void VISE_CALL tick(void* /*user*/, double dt) {
    if (g_atlas.load(std::memory_order_relaxed) != nullptr || g_never.load(std::memory_order_relaxed)) return;
    if (!shared().game_loaded.load(std::memory_order_relaxed)) return;  // it makes a picture of its own for the game
    g_wait -= dt;
    if (g_wait > 0.0) return;
    g_wait = 1.0;
    const vise_gameui_atlas* atlas = nullptr;
    const char* reason = nullptr;
    const vise_status_t st = g_ui.game_atlas(g_ui.ctx, &atlas, &reason);
    if (st == VISE_OK && atlas == nullptr) return;  // building
    if (st == VISE_ERR_NOT_FOUND) {                  // an archive isn't open yet: VISE tries again later
        g_wait = 11.0;
        return;
    }
    if (st == VISE_ERR_UNAVAILABLE) return;
    const GameAtlas* mine = st == VISE_OK ? copy(*atlas) : nullptr;
    if (mine != nullptr) {
        g_atlas.store(mine, std::memory_order_release);
        MT_INFO("ui: the game's own font and buttons are ready");
        return;
    }
    g_never.store(true, std::memory_order_relaxed);
    MT_INFO("ui: the game's own font isn't to be had (%s)", st == VISE_OK ? "empty" : (reason ? reason : vise_status_name(st)));
}

}  // namespace

const GameAtlas* game_atlas() { return g_atlas.load(std::memory_order_acquire); }

void game_atlas_install(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) return;
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    const auto get = core ? reinterpret_cast<GetGameUiFn>(
                                reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_gameui_api")))
                          : nullptr;
    vise_gameui_api_v1 ui{};
    constexpr std::size_t kNeeded = offsetof(vise_gameui_api_v1, game_atlas) + sizeof(ui.game_atlas);
    if (get == nullptr || get(&ui, sizeof(ui)) == 0 || ui.size < kNeeded || ui.version != VISE_GAMEUI_API_VERSION ||
        ui.game_atlas == nullptr) {
        g_never.store(true, std::memory_order_relaxed);
        MT_INFO("ui: VISE has no game UI table with the game's font");
        return;
    }
    g_ui = ui;
    g_wait = 0.0;
    if (host->register_tick(host->ctx, &tick, nullptr, &g_tick) != VISE_OK) g_tick = {};
}

void game_atlas_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
}

}  // namespace mt::plugin
