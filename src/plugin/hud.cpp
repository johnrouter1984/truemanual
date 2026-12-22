#include "plugin/hud.hpp"

#include <windows.h>

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <string_view>

#include "core/font_metrics.hpp"
#include "core/hud.hpp"
#include "plugin/gauge_draw.hpp"
#include "plugin/host_log.hpp"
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

// The gauge's font, copied from Windows into VISE's scripts folder (VISE loads
// fonts only from there), rasterised at kFontPx and drawn scaled down:
// Bahnschrift (Windows 10 and later), an upright road-sign face, else Segoe UI
// Bold. A file already there is kept, so a player may put another font in its
// place. (Not gauge.ttf: up to 1.1 that was an italic, left by the old gauge.)
// Without it, ImGui's own small font, scaled up.
constexpr std::string_view kFontRelative = "ManualTransmission/gauge-upright.ttf";
constexpr std::array<const wchar_t*, 2> kFontSources = {L"bahnschrift.ttf", L"segoeuib.ttf"};
constexpr float kFontPx = 96.0f;
ViseUiBridge g_bridge{};
bool g_font_ready = false;      // the bridge is there and the font file is in place
bool g_font_asked = false;      // overlay thread only
std::uint32_t g_font = 0;       // overlay thread only
std::optional<FontMetrics> g_metrics;  // the font's ink; set at install, before the overlay draws
AtomicFloat g_view_w, g_view_h;  // the screen, as the overlay last saw it

// What the needle and the speed show, eased toward the readings (overlay thread only).
float g_rpm_shown = std::numeric_limits<float>::quiet_NaN();
float g_speed_shown = std::numeric_limits<float>::quiet_NaN();
float g_row_shown = std::numeric_limits<float>::quiet_NaN();  // the speed row's width
std::chrono::steady_clock::time_point g_last_frame{};

void VISE_CALL draw(void* /*user*/, const vise_draw_api_v1* d) {
    if (d == nullptr || d->size < sizeof(vise_draw_api_v1) || d->draw_rect == nullptr || d->draw_line == nullptr ||
        d->draw_text == nullptr || d->measure_text == nullptr)
        return;
    const float vw = d->viewport_width, vh = d->viewport_height;
    if (!(vw > 0.0f && vh > 0.0f && std::isfinite(vw) && std::isfinite(vh))) return;
    g_view_w.store(vw);
    g_view_h.store(vh);

    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float>(now - g_last_frame).count();
    g_last_frame = now;

    if (g_font_ready && !g_font_asked) {
        g_font_asked = true;  // once: VISE builds it for a later frame
        g_font = g_bridge.load_font(g_bridge.ctx, kFontRelative.data(), kFontPx);
        if (g_font == 0) MT_WARN("hud: VISE wouldn't load %s; using its own font", kFontRelative.data());
    }

    const SharedState& s = shared();
    const bool hidden = s.screen_hidden.load(kRelaxed);

    // Only while driving: the player's gearbox stops updating when the game
    // pauses (menus), so this also hides the gauge there.
    if (!gauge_shown(s.driving(now_ms()), hidden, s.gauge_on.load(kRelaxed))) {
        g_rpm_shown = g_speed_shown = g_row_shown = std::numeric_limits<float>::quiet_NaN();
        return;
    }

    const float top_rpm = s.top_rpm.load();
    const DialScale dial = dial_scale(top_rpm);
    g_rpm_shown = ease_toward(g_rpm_shown, s.rpm.load(), dt, 18.0f);
    const SpeedUnit unit_of_speed = g_live.mph.load(kRelaxed) ? SpeedUnit::Mph : SpeedUnit::Kmh;
    float speed = speed_in(unit_of_speed, s.road_speed.load());
    if (!std::isfinite(speed) || speed < 0.0f) speed = 0.0f;
    g_speed_shown = ease_toward(g_speed_shown, speed, dt, 10.0f);

    const bool manual = s.input_ready.load(kRelaxed) && s.manual.load(kRelaxed);
    const GearBoxColor color = !manual                    ? GearBoxColor::Automatic
                               : s.clutch.load(kRelaxed) ? GearBoxColor::Clutch
                                                         : GearBoxColor::Manual;
    const std::string_view units = unit_of_speed == SpeedUnit::Mph ? "MPH" : "KM/H";

    const GaugeBox box = gauge_box(vw, vh, g_live.size.load(), g_live.x.load(), g_live.y.load());
    if (!(box.unit > 0.0f)) return;

    const bool font = g_font != 0 && g_bridge.push_font(g_bridge.ctx, g_font) != 0;
    draw_gauge(d, box, {dial, g_rpm_shown, g_speed_shown, units, gear_label(s.gear.load(kRelaxed)), color,
                       font && g_metrics ? &*g_metrics : nullptr},
               g_row_shown, dt);
    if (font) g_bridge.pop_font(g_bridge.ctx);
}

bool ini_written(FILETIME& out) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &a)) return false;
    out = a.ftLastWriteTime;
    return true;
}

// Twice a second: if the ini was saved since, apply its gauge settings. Other
// settings stay as they were loaded (they are read without locks elsewhere).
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
    g_live.set(r.config);
    MT_INFO("hud: ini saved: size %.0f, x %.1f%%, y %.1f%%, %s, prompt x %.1f%% y %.1f%% (other settings apply on the "
            "next start)",
            static_cast<double>(r.config.hud_size), static_cast<double>(r.config.hud_x),
            static_cast<double>(r.config.hud_y), r.config.speed_unit == SpeedUnit::Mph ? "mph" : "km/h",
            static_cast<double>(r.config.prompt_x), static_cast<double>(r.config.prompt_y));
}

// Copies the gauge's font to scripts\ManualTransmission\gauge-upright.ttf unless
// a file is already there. False: the font isn't there.
bool place_font(const std::filesystem::path& scripts) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path target = scripts / fs::path(kFontRelative);
    if (fs::exists(target, ec)) return true;
    fs::create_directories(target.parent_path(), ec);
    wchar_t windir[MAX_PATH]{};
    const UINT n = GetWindowsDirectoryW(windir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        for (const wchar_t* name : kFontSources) {
            ec.clear();
            if (fs::copy_file(fs::path(std::wstring_view(windir, n)) / L"Fonts" / name, target, ec)) return true;
        }
    }
    MT_INFO("hud: couldn't copy the gauge's font; using VISE's own");
    return false;
}

// Takes the UI bridge for loading fonts and puts the gauge's font in VISE's
// scripts folder. False: no bridge or no font, VISE's own font.
bool prepare_font(const std::wstring& plugins_dir) {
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
    const fs::path scripts = fs::path(plugins_dir).parent_path() / L"scripts";
    if (!place_font(scripts)) return false;
    const auto file = read_text_file((scripts / fs::path(kFontRelative)).wstring());
    g_metrics = file ? read_font_metrics(*file) : std::nullopt;
    if (!g_metrics) MT_INFO("hud: couldn't read the shapes in %s; digits are placed by estimate", kFontRelative.data());
    g_bridge = b;
    return true;
}

}  // namespace

void hud_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini_path) {
    if (vise_handle_valid(g_hud)) return;
    if (!config().hud) {
        MT_INFO("hud: off in the ini");
        return;
    }
    if (!overlay_draw || host->register_hud == nullptr) {
        MT_INFO("hud: VISE offers no overlay_draw (enable_overlay = false in vise.ini?); no gauge");
        return;
    }
    g_font_ready = prepare_font(std::filesystem::path(ini_path).parent_path().wstring());
    g_live.set(config());
    g_font_asked = false;
    g_font = 0;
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
    shared().gauge_ready.store(true, kRelaxed);
    MT_INFO("hud: gauge registered (size %.0f px at 1080p, at x %.1f%% y %.1f%%; saving the ini moves it)",
            static_cast<double>(config().hud_size), static_cast<double>(config().hud_x),
            static_cast<double>(config().hud_y));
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
    g_font_ready = false;
}

}  // namespace mt::plugin
