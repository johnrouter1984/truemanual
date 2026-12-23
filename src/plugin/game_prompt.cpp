#include "plugin/game_prompt.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

#include "core/game_facts.hpp"
#include "core/game_text.hpp"
#include "core/hud.hpp"
#include "core/pad.hpp"
#include "plugin/game_atlas.hpp"
#include "plugin/host_log.hpp"
#include "plugin/hud.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

const vise_host_api_v1* g_host = nullptr;
vise_handle_t g_tick{};

// What it takes of the atlas once that is there (script thread only).
enum class Atlas { Asking, Ready, Never };
Atlas g_state = Atlas::Asking;
std::uint64_t g_key = 0;
std::uint32_t g_texture = 0;
float g_atlas_w = 0, g_atlas_h = 0;
AtlasFont g_font;
AtlasRect g_button{}, g_button_a{};
std::uint32_t g_shown_button = 0;  // the one g_button is

float g_alpha = 0.0f;
std::int32_t g_last_frame = -1;
int g_skipped = 0;  // prompt frames VISE ticked past (logged once at 30)

constexpr std::string_view kWord = "CAR GAUGE";

// Takes what the prompt needs from the atlas. False: it lacks something.
bool take(const GameAtlas& a) {
    g_shown_button = config().gauge_toggle;
    // The hints' face, drawn big enough for 19 px capitals on a 4K screen.
    const int pick = pick_font(a.fonts, "heavy", kPromptCaps * 2.0f / 0.7f);
    const AtlasRect* button = a.find(atlas_button_icon(button_name(g_shown_button)));
    const AtlasRect* button_a = a.find("btn_a");
    if (pick < 0 || button == nullptr || button_a == nullptr) return false;
    g_font = a.fonts[static_cast<std::size_t>(pick)];
    g_button = *button;
    g_button_a = *button_a;
    g_key = a.key;
    g_texture = a.texture;
    g_atlas_w = a.w;
    g_atlas_h = a.h;
    return true;
}

bool call(std::uint64_t hash, vise_native_ctx_v1& c) { return call_native(g_host, hash, c); }

std::uint64_t f32(float v) { return std::bit_cast<std::uint32_t>(v); }
std::uint64_t i32(float v) {
    const auto n = static_cast<std::int32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
    return static_cast<std::uint32_t>(n);
}

// One sprite on a vw x vh screen. False: the call failed.
bool draw(const Sprite& s, float vw, float vh) {
    vise_native_ctx_v1 c{};
    c.arg_count = 15;
    c.args[0] = g_key;
    c.args[1] = g_texture;
    c.args[2] = f32((s.x + s.w * 0.5f) / vw);
    c.args[3] = f32((s.y + s.h * 0.5f) / vh);
    c.args[4] = f32(s.w / vw);
    c.args[5] = f32(s.h / vh);
    c.args[6] = f32(0.0f);
    c.args[7] = i32(s.r);
    c.args[8] = i32(s.g);
    c.args[9] = i32(s.b);
    c.args[10] = i32(s.a);
    c.args[11] = f32(s.u1);
    c.args[12] = f32(s.v1);
    c.args[13] = f32(s.u2);
    c.args[14] = f32(s.v2);
    return call(game::native::kDrawScriptSpriteWithUv, c);
}

void VISE_CALL tick(void* /*user*/, double dt) {
    if (config().gauge_toggle == 0) return;
    if (g_state == Atlas::Ready && config().gauge_toggle != g_shown_button) g_state = Atlas::Asking;  // changed in the menu
    if (g_state == Atlas::Asking) {
        if (const GameAtlas* a = game_atlas()) {
            g_state = take(*a) ? Atlas::Ready : Atlas::Never;
            if (g_state == Atlas::Never) MT_INFO("hud: the game's font or button picture is missing; no gauge button prompt");
        }
    }
    if (g_state != Atlas::Ready) return;

    const SharedState& s = shared();
    const bool want = s.gauge_prompt.load(kRelaxed) && !s.screen_hidden.load(kRelaxed);
    g_alpha = ease_toward(g_alpha, want ? 1.0f : 0.0f, static_cast<float>(std::min(dt, 0.1)), 22.0f);
    if (g_alpha < 0.02f) {
        g_last_frame = -1;
        return;
    }

    // A sprite lasts one game frame: once per frame (VISE may tick twice in
    // one). VISE ticks at most tick_hz times a second (vise.ini), so above that
    // frame rate some frames get no prompt: it flickers. Say so once.
    vise_native_ctx_v1 fc{};
    if (call(game::native::kGetFrameCount, fc) && fc.return_count >= 1) {
        const auto frame = static_cast<std::int32_t>(static_cast<std::uint32_t>(fc.returns[0]));
        if (frame == g_last_frame) return;
        if (g_last_frame >= 0 && frame - g_last_frame > 1 && ++g_skipped == 30)
            MT_INFO("hud: VISE's script ticks skip game frames, so the gauge button's prompt flickers; "
                    "tick_hz = 240 in vise.ini (the game's frame rate or more) draws it every frame");
        g_last_frame = frame;
    }

    PromptPlace place = hud_prompt_place();
    if (!(place.vw > 0.0f && place.vh > 0.0f)) place.vw = 1920.0f, place.vh = 1080.0f;
    const PromptRow row = prompt_row(place.vw, place.vh, place.x_pct, place.y_pct);
    const auto sprites = prompt_sprites(g_font, g_button, g_button_a, g_atlas_w, g_atlas_h, row, kWord, g_alpha);
    for (const Sprite& sp : sprites) {
        if (!draw(sp, place.vw, place.vh)) {
            // The game refused the call: no prompt for this session.
            g_state = Atlas::Never;
            MT_WARN("hud: the game's sprite call failed; no gauge button prompt from now on");
            return;
        }
    }
}

}  // namespace

void game_prompt_install(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) return;
    g_host = host;
    g_state = Atlas::Asking;
    g_alpha = 0.0f;
    g_last_frame = -1;
    g_skipped = 0;
    if (host->register_tick(host->ctx, &tick, nullptr, &g_tick) != VISE_OK) {
        g_tick = {};
        MT_WARN("hud: register_tick failed; no gauge button prompt");
    }
}

void game_prompt_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    g_state = Atlas::Asking;
}

}  // namespace mt::plugin
