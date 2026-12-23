#include "plugin/hud.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string_view>

#include "core/font_metrics.hpp"
#include "core/hud.hpp"
#include "plugin/gauge_draw.hpp"
#include "plugin/gauge_fonts.hpp"
#include "plugin/host_log.hpp"
#include "plugin/pad_reader.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_ui_bridge.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

vise_handle_t g_hud{};
vise_handle_t g_watch{};

// The gauge's settings, live: set at install, then again whenever the ini is
// saved (the script tick watches it), read by the overlay thread.
struct Live {
    AtomicFloat size, x, y, prompt_x, prompt_y;
    std::atomic<bool> mph{false};
    void set(const Config& c) {
        size.store(c.hud_size);
        x.store(c.hud_x);
        y.store(c.hud_y);
        prompt_x.store(c.prompt_x);
        prompt_y.store(c.prompt_y);
        mph.store(c.speed_unit == SpeedUnit::Mph, kRelaxed);
    }
} g_live;

// The ini watch (script tick only).
std::wstring g_ini;
FILETIME g_ini_written{};
double g_since_check = 0;

// The gauge's fonts, written from the plugin into VISE's scripts folder (VISE
// loads fonts only from there). A file already there is kept, so a player may put
// another font in its place. Without them, ImGui's own small font, scaled up.
struct FontFile {
    const char* relative;
    std::string_view bytes;
    std::optional<FontMetrics> metrics{};  // the font's ink; set at install, before the overlay draws
    bool ready = false;                    // the file is in place
    std::uint32_t id = 0;                  // overlay thread only
};
template <std::size_t N>
std::string_view bytes_of(const unsigned char (&a)[N]) {
    return {reinterpret_cast<const char*>(a), N};
}
FontFile g_gear_font{"ManualTransmission/gauge-gear.ttf", bytes_of(kGearFont)};
FontFile g_speed_font{"ManualTransmission/gauge-speed.ttf", bytes_of(kSpeedFont)};
FontFile g_unit_font{"ManualTransmission/gauge-unit.ttf", bytes_of(kUnitFont)};
constexpr std::array<FontFile*, 3> kFonts = {&g_gear_font, &g_speed_font, &g_unit_font};
ViseUiBridge g_bridge{};
bool g_bridge_ready = false;    // the bridge is there
bool g_fonts_asked = false;     // overlay thread only
AtomicFloat g_view_w, g_view_h;  // the screen, as the overlay last saw it

// What the line and the speed show, eased toward the readings (overlay thread only).
float g_rpm_shown = std::numeric_limits<float>::quiet_NaN();
float g_speed_shown = std::numeric_limits<float>::quiet_NaN();
GaugeMotion g_motion;
std::chrono::steady_clock::time_point g_last_frame{};

// One line above the gauge: how to start the engine once the throttle did nothing, and, the
// first few times, why a shift failed. Also with the gauge itself hidden.
void draw_hint(const vise_draw_api_v1* d, float vw, float vh) {
    const SharedState& s = shared();
    const std::uint64_t now = now_ms();
    if (s.vehicle() != InVehicle::Yes || !s.manual.load(kRelaxed) || s.screen_hidden.load(kRelaxed) || s.menu_open(now)) return;
    std::string_view text;
    if (s.engine_off.load(kRelaxed)) {
        if (!recent(s.start_hint_ms.load(kRelaxed), now, 4000)) return;
        text = clutch_in_use(config()) ? "Hold the clutch and press the throttle to start"
                                       : "Shift down to 1st or N and press the throttle to start";
    } else if (s.grinds.load(kRelaxed) <= 3 && recent(s.grind_ms.load(kRelaxed), now, 2500)) {
        text = "Hold the clutch to shift";
    } else {
        return;
    }
    if (d->size < offsetof(vise_draw_api_v1, measure_text_px) + sizeof(void*) || !d->draw_text_px || !d->measure_text_px) return;
    const GaugeBox box = gauge_box(vw, vh, g_live.size.load(), g_live.x.load(), g_live.y.load());
    const float u = std::clamp(vh / 1080.0f, 0.6f, 3.0f);
    const float px = 17.0f * u, pad = 12.0f * u, high = 32.0f * u;
    float w = 0.0f, h = 0.0f;
    d->measure_text_px(d->ctx, sv(text), px, VISE_TEXT_WEIGHT_BOLD, &w, &h);
    const float x = std::clamp(box.left, 0.0f, std::max(0.0f, vw - w - 2.0f * pad));
    const float y = std::max(0.0f, box.top - high - 8.0f * u);
    d->draw_rect(d->ctx, x, y, w + 2.0f * pad, high, 0.05f, 0.05f, 0.07f, 0.80f, 6.0f * u);
    d->draw_text_px(d->ctx, x + pad, y + (high - h) * 0.5f, sv(text), px, VISE_TEXT_WEIGHT_BOLD, 1.0f, 1.0f, 1.0f, 1.0f,
                    VISE_TEXT_ALIGN_LEFT);
}

void VISE_CALL draw(void* /*user*/, const vise_draw_api_v1* d) {
    if (d == nullptr || d->size < sizeof(vise_draw_api_v1) || d->draw_rect == nullptr || d->draw_line == nullptr ||
        d->draw_text == nullptr || d->measure_text == nullptr)
        return;
    const float vw = d->viewport_width, vh = d->viewport_height;
    if (!(vw > 0.0f && vh > 0.0f && std::isfinite(vw) && std::isfinite(vh))) return;
    g_view_w.store(vw);
    g_view_h.store(vh);
    draw_hint(d, vw, vh);

    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float>(now - g_last_frame).count();
    g_last_frame = now;

    const SharedState& s = shared();
    const bool hidden = s.screen_hidden.load(kRelaxed);

    // Only while driving: the player's gearbox stops updating when the game
    // pauses (menus), so this also hides the gauge there.
    if (!gauge_shown(config().hud && s.driving(now_ms()), hidden, s.gauge_on.load(kRelaxed))) {
        g_rpm_shown = g_speed_shown = std::numeric_limits<float>::quiet_NaN();
        g_motion = {};
        return;
    }

    const float top_rpm = s.top_rpm.load();
    const DialScale dial = dial_scale(top_rpm);
    g_rpm_shown = ease_toward(g_rpm_shown, s.engine_off.load(kRelaxed) ? 0.0f : s.rpm.load(), dt, 18.0f);
    const SpeedUnit unit_of_speed = g_live.mph.load(kRelaxed) ? SpeedUnit::Mph : SpeedUnit::Kmh;
    float speed = speed_in(unit_of_speed, s.road_speed.load());
    if (!std::isfinite(speed) || speed < 0.0f) speed = 0.0f;
    g_speed_shown = ease_toward(g_speed_shown, speed, dt, 10.0f);

    const bool manual = s.input_ready.load(kRelaxed) && s.manual.load(kRelaxed);
    const GearColor color = !manual                    ? GearColor::Automatic
                            : recent(s.grind_ms.load(kRelaxed), now_ms(), 400) ? GearColor::Failed
                            : s.clutch.load(kRelaxed) ? GearColor::Clutch
                                                      : GearColor::Manual;
    const std::string_view units = unit_of_speed == SpeedUnit::Mph ? "mph" : "km/h";

    const GaugeBox box = gauge_box(vw, vh, g_live.size.load(), g_live.x.load(), g_live.y.load());
    if (!(box.unit > 0.0f)) return;

    if (g_bridge_ready && !g_fonts_asked) {
        g_fonts_asked = true;  // once, at the size they are drawn now: VISE builds them for a later frame
        const GaugeFontSizes px = gauge_font_sizes(box.unit);
        const auto load = [](FontFile& f, float size) {
            if (f.ready) f.id = g_bridge.load_font(g_bridge.ctx, f.relative, size);
            if (f.id == 0) MT_WARN("hud: VISE wouldn't load %s; using its own font", f.relative);
        };
        load(g_gear_font, px.gear);
        load(g_speed_font, px.speed);
        load(g_unit_font, px.unit);
    }
    const auto font = [](const FontFile& f) { return GaugeFont{f.id, f.metrics ? &*f.metrics : nullptr}; };
    draw_gauge(d, box, {dial, g_rpm_shown, g_speed_shown, units, gear_label(s.gear.load(kRelaxed)), color},
               {g_bridge_ready ? &g_bridge : nullptr, font(g_gear_font), font(g_speed_font), font(g_unit_font)}, g_motion,
               dt);
}

bool ini_written(FILETIME& out) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &a)) return false;
    out = a.ftLastWriteTime;
    return true;
}

// Twice a second: if the ini was saved since, apply its settings.
void VISE_CALL ini_watch(void* /*user*/, double dt) {
    g_since_check += dt;
    if (g_since_check < 0.5) return;
    g_since_check = 0;
    FILETIME written{};
    if (!ini_written(written) || CompareFileTime(&written, &g_ini_written) == 0) return;
    const auto text = read_text_file(g_ini);
    if (!text || text->empty()) return;  // being saved: try again next time
    g_ini_written = written;
    const ConfigResult r = parse_config(*text);
    for (const auto& w : r.warnings) MT_WARN("ini: %s", w.c_str());
    // Can't change under a gearbox that is held in reverse.
    Config next = r.config;
    next.reverse_gear = config().reverse_gear;
    set_config(next);
    pad_reader_setup();
    hud_apply(next);
    MT_INFO("hud: ini saved: size %.0f, x %.1f%%, y %.1f%%, %s, prompt x %.1f%% y %.1f%% (reverse_gear and "
            "start_manual apply on the next start)",
            static_cast<double>(r.config.hud_size), static_cast<double>(r.config.hud_x),
            static_cast<double>(r.config.hud_y), r.config.speed_unit == SpeedUnit::Mph ? "mph" : "km/h",
            static_cast<double>(r.config.prompt_x), static_cast<double>(r.config.prompt_y));
}

// Puts one of the gauge's fonts in VISE's scripts folder, unless a file is
// already there, and reads its shapes.
void place_font(const std::filesystem::path& scripts, FontFile& f) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path target = scripts / fs::path(f.relative);
    f.ready = fs::exists(target, ec);
    if (!f.ready) {
        fs::create_directories(target.parent_path(), ec);
        // Under another name first, so a write cut short never leaves half a font.
        fs::path part = target;
        part += L".part";
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(f.bytes.data(), static_cast<std::streamsize>(f.bytes.size()));
        out.close();
        ec.clear();
        if (out) fs::rename(part, target, ec);
        f.ready = out && !ec;
    }
    if (!f.ready) {
        MT_INFO("hud: couldn't write %s; using VISE's own font", f.relative);
        return;
    }
    const auto file = read_text_file(target.wstring());
    f.metrics = file ? read_font_metrics(*file) : std::nullopt;
    if (!f.metrics) MT_INFO("hud: couldn't read the shapes in %s; its text is placed by estimate", f.relative);
}

// Takes the UI bridge for loading fonts and puts the gauge's fonts in VISE's
// scripts folder. False: no bridge, VISE's own font.
bool prepare_fonts(const std::wstring& plugins_dir) {
    namespace fs = std::filesystem;
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    const auto get = core ? reinterpret_cast<GetUiBridgeFn>(GetProcAddress(core, "vise_core_get_ui_bridge")) : nullptr;
    if (get == nullptr) {
        MT_INFO("hud: no VISE UI bridge; using VISE's own font");
        return false;
    }
    ViseUiBridge b{};
    if (get(&b, sizeof(b)) == 0 || b.size < kUiBridgeNeeded || b.load_font == nullptr || b.push_font == nullptr ||
        b.pop_font == nullptr) {
        MT_INFO("hud: VISE's UI bridge has no fonts; using VISE's own font");
        return false;
    }
    for (FontFile* f : kFonts) place_font(fs::path(plugins_dir).parent_path() / L"scripts", *f);
    g_bridge = b;
    return true;
}

}  // namespace

void hud_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini_path) {
    if (vise_handle_valid(g_hud)) return;
    if (!overlay_draw || host->register_hud == nullptr) {
        MT_INFO("hud: VISE offers no overlay_draw (enable_overlay = false in vise.ini?); no gauge");
        return;
    }
    g_bridge_ready = prepare_fonts(std::filesystem::path(ini_path).parent_path().wstring());
    g_live.set(config());
    g_fonts_asked = false;
    for (FontFile* f : kFonts) f->id = 0;
    g_last_frame = std::chrono::steady_clock::now();
    if (const vise_status_t st = host->register_hud(host->ctx, &draw, nullptr, &g_hud); st != VISE_OK) {
        MT_WARN("hud: register_hud failed (%s); no gauge", vise_status_name(st));
        g_hud = {};
        return;
    }
    g_ini = ini_path;
    g_since_check = 0;
    if (!ini_written(g_ini_written)) g_ini_written = {};
    if (host->register_tick(host->ctx, &ini_watch, nullptr, &g_watch) != VISE_OK) g_watch = {};
    hud_apply(config());
    if (!config().hud) MT_INFO("hud: off in the ini");
    MT_INFO("hud: gauge registered (size %.0f px at 1080p, at x %.1f%% y %.1f%%; saving the ini moves it)",
            static_cast<double>(config().hud_size), static_cast<double>(config().hud_x),
            static_cast<double>(config().hud_y));
}

void hud_apply(const Config& c) {
    g_live.set(c);
    shared().gauge_ready.store(vise_handle_valid(g_hud) && c.hud, kRelaxed);
}

PromptPlace hud_prompt_place() {
    return {g_view_w.load(), g_view_h.load(), g_live.prompt_x.load(), g_live.prompt_y.load()};
}

void hud_shutdown(const vise_host_api_v1* host) {
    shared().gauge_ready.store(false, kRelaxed);
    shared().gauge_prompt.store(false, kRelaxed);
    if (vise_handle_valid(g_watch)) host->unregister_tick(host->ctx, g_watch);
    g_watch = {};
    if (vise_handle_valid(g_hud) && host->unregister_hud != nullptr) host->unregister_hud(host->ctx, g_hud);
    g_hud = {};
    g_bridge_ready = false;
}

}  // namespace mt::plugin
