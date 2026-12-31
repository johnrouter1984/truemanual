#include "plugin/hud.hpp"

#include <windows.h>

#include <array>
#include <chrono>
#include <cmath>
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
#include "plugin/hud_widgets.hpp"
#include "plugin/overlay.hpp"
#include "plugin/pad_reader.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_ui_bridge.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

bool g_drawn = false;  // the gauge is with the overlay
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
// another font in its place. Where VISE can't load a font (VISE Menu draws the overlay), the gauge
// fills in the characters itself, from `shapes`.
struct FontFile {
    const char* relative;
    std::string_view bytes;
    // Set at install, before the overlay draws: the file, and its ink.
    std::string shapes{};
    std::optional<FontMetrics> metrics{};
    bool ready = false;                    // the file is in place
    std::uint32_t id = 0;                  // overlay thread only
};
template <std::size_t N>
std::string_view bytes_of(const unsigned char (&a)[N]) {
    return {reinterpret_cast<const char*>(a), N};
}
FontFile g_gear_font{"ManualTransmission/gauge-gear3.ttf", bytes_of(kGearFont)};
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

// The gauge's fonts. Asked for once, at the size they are drawn now: VISE builds them for a later frame.
GaugeFonts gauge_fonts(const GaugeBox& box) {
    if (g_bridge_ready && !g_fonts_asked) {
        g_fonts_asked = true;
        const GaugeFontSizes px = gauge_font_sizes(box.unit);
        const auto load = [](FontFile& f, float size) {
            if (f.ready) f.id = g_bridge.load_font(g_bridge.ctx, f.relative, size);
            if (f.id == 0) MT_INFO("hud: VISE doesn't load %s here; %s", f.relative, f.metrics ? "the gauge draws it itself" : "using VISE's own font");
        };
        load(g_gear_font, px.gear);
        load(g_speed_font, px.speed);
        load(g_unit_font, px.unit);
    }
    const auto font = [](const FontFile& f) { return GaugeFont{f.id, f.metrics ? &*f.metrics : nullptr, f.shapes}; };
    return {g_bridge_ready ? &g_bridge : nullptr, font(g_gear_font), font(g_speed_font), font(g_unit_font)};
}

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

    const SharedState& s = shared();
    if (!s.game_loaded_once.load(kRelaxed)) return;
    const bool hidden = s.screen_hidden.load(kRelaxed);

    // Only while driving: the player's gearbox stops updating when the game
    // pauses (menus), so this also hides the gauge there.
    const Config& c = car_config();
    const bool mine = s.driving(now_ms());
    const bool riding = !mine && c.hud_passenger_mode && s.vehicle() == InVehicle::No && recent(s.ride_seen_ms.load(kRelaxed), now_ms(), 500);
    if (!gauge_shown(c.hud && (mine || riding), hidden, s.gauge_on.load(kRelaxed))) {
        g_rpm_shown = g_speed_shown = std::numeric_limits<float>::quiet_NaN();
        g_motion = {};
        if (const float hold = s.plane_gas.load(); hold > 0.0f && !hidden && s.in_plane.load(kRelaxed) && c.hud)
            draw_plane_hold(d, gauge_box(vw, vh, g_live.size.load(), g_live.x.load(), g_live.y.load()), hold);
        return;
    }

    const float top_rpm = s.top_rpm.load();
    const DialScale dial = dial_scale(top_rpm);
    g_rpm_shown = ease_toward(g_rpm_shown, mine && s.engine_off.load(kRelaxed) ? 0.0f : s.rpm.load(), dt, 18.0f);
    const SpeedUnit unit_of_speed = g_live.mph.load(kRelaxed) ? SpeedUnit::Mph : SpeedUnit::Kmh;
    float speed = speed_in(unit_of_speed, s.road_speed.load());
    if (!std::isfinite(speed) || speed < 0.0f) speed = 0.0f;
    g_speed_shown = ease_toward(g_speed_shown, speed, dt, 10.0f);

    const bool manual = mine && s.input_ready.load(kRelaxed) && s.lever();
    const GearColor color = !manual                    ? GearColor::Automatic
                            : recent(s.grind_ms.load(kRelaxed), now_ms(), 550) ? GearColor::Failed
                            : s.clutch.load(kRelaxed) ? GearColor::Clutch
                            : s.selecting() && s.sport.load(kRelaxed) ? GearColor::Sport
                            : s.selecting()           ? GearColor::Selector
                                                      : GearColor::Manual;
    const std::string_view units = unit_of_speed == SpeedUnit::Mph ? "mph" : "km/h";

    // An electric car has no gears to tell apart.
    const std::int32_t in = s.gear.load(kRelaxed);
    const std::string_view gear = manual && s.selecting() && s.one_speed.load(kRelaxed) && in > 0 ? "D" : gear_label(in);

    const GaugeBox box = gauge_box(vw, vh, g_live.size.load(), g_live.x.load(), g_live.y.load());
    if (!(box.unit > 0.0f)) return;

    draw_gauge(d, box, {dial, g_rpm_shown, g_speed_shown, units, gear, color,
                         !c.hud_gear_only, !c.hud_gear_only && c.hud_speedometer},
               gauge_fonts(box), g_motion, dt);
    draw_widgets(d, box, c, s, mine);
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
            "start_mode apply on the next start)",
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
    if (!f.ready) MT_INFO("hud: couldn't write %s; the gauge draws it itself", f.relative);
    const auto file = f.ready ? read_text_file(target.wstring()) : std::nullopt;
    f.shapes = file ? *file : std::string(f.bytes);
    f.metrics = read_font_metrics(f.shapes);
    if (!f.metrics) MT_INFO("hud: couldn't read the shapes in %s; its text is placed by estimate", f.relative);
}

// Takes the UI bridge for loading fonts and puts the gauge's fonts in VISE's
// scripts folder. False: no bridge, so VISE can't load them.
bool prepare_fonts(const std::wstring& plugins_dir) {
    for (FontFile* f : kFonts) place_font(std::filesystem::path(plugins_dir).parent_path() / L"scripts", *f);
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    const auto get = core ? reinterpret_cast<GetUiBridgeFn>(GetProcAddress(core, "vise_core_get_ui_bridge")) : nullptr;
    if (get == nullptr) {
        MT_INFO("hud: no VISE UI bridge; the gauge draws its font itself");
        return false;
    }
    ViseUiBridge b{};
    if (get(&b, sizeof(b)) == 0 || b.size < kUiBridgeNeeded || b.load_font == nullptr || b.push_font == nullptr ||
        b.pop_font == nullptr) {
        MT_INFO("hud: VISE's UI bridge has no fonts; the gauge draws its font itself");
        return false;
    }
    g_bridge = b;
    return true;
}

}  // namespace

void hud_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini_path) {
    if (g_drawn) return;
    if (!overlay_draw || host->register_hud == nullptr) {
        MT_INFO("hud: VISE offers no overlay_draw (enable_overlay = false in vise.ini?); no gauge");
        return;
    }
    g_bridge_ready = prepare_fonts(std::filesystem::path(ini_path).parent_path().wstring());
    g_live.set(config());
    g_fonts_asked = false;
    for (FontFile* f : kFonts) f->id = 0;
    g_last_frame = std::chrono::steady_clock::now();
    g_drawn = overlay_add(&draw);
    if (!g_drawn) {
        MT_WARN("hud: no gauge");
        return;
    }
    g_ini = ini_path;
    g_since_check = 0;
    if (!ini_written(g_ini_written)) g_ini_written = {};
    if (host->register_tick(host->ctx, &ini_watch, nullptr, &g_watch) != VISE_OK) g_watch = {};
    hud_apply(config());
    if (!config().hud) MT_INFO("hud: off in the ini");
    MT_INFO("hud: gauge ready (size %.0f px at 1080p, at x %.1f%% y %.1f%%; saving the ini moves it)",
            static_cast<double>(config().hud_size), static_cast<double>(config().hud_x),
            static_cast<double>(config().hud_y));
}

void hud_draw_preview(const vise_draw_api_v1* d, const Config& settings, NativePreview what) {
    if (d == nullptr || d->draw_rect == nullptr || d->draw_line == nullptr || d->draw_text == nullptr || d->measure_text == nullptr) return;
    const float vw = d->viewport_width, vh = d->viewport_height;
    if (!(vw > 0.0f && vh > 0.0f && std::isfinite(vw) && std::isfinite(vh))) return;
    const Config c = preview_config(settings, what);
    const GaugeBox box = gauge_box(vw, vh, c.hud_size, c.hud_x, c.hud_y);
    if (!(box.unit > 0.0f)) return;
    // A car that has it all, in 3rd.
    static SharedState car;
    static GaugeMotion motion;
    static bool made = false;
    if (!made) {
        made = true;
        car.rpm.store(4850.0f);
        car.top_rpm.store(7000.0f);
        car.next_rpm.store(3400.0f);
        car.shift_ms.store(142, kRelaxed);
        car.pad_lt.store(0.25f);
        car.rt.store(0.72f);
        Telemetry& t = car.telemetry;
        t.turbo.store(true, kRelaxed);
        t.boost.store(11.4f);
        t.fuel_known.store(true, kRelaxed);
        t.fuel.store(68.0f);
        t.sensors.store(true, kRelaxed);
        t.coolant.store(92.0f);
        t.oil.store(98.0f);
        t.outside.store(24.0f);
        t.volts.store(14.1f);
        t.drift_deg.store(18.0f);
        t.drift_s.store(2.4f);
        t.g_side.store(0.45f);
        t.g_ahead.store(0.30f);
        t.to_60.store(3.42f);
        t.to_100.store(7.81f);
        t.quarter.store(11.45f);
        t.quarter_speed.store(55.4f);
        t.brake_m.store(34.0f);
    }
    // The menu is behind it: something dark, so both can be read.
    const auto back = [&](float x, float y, float w, float h, bool picked) {
        const float edge = 8.0f * vh / 1080.0f;
        d->draw_rect(d->ctx, x - edge, y - edge, w + 2 * edge, h + 2 * edge, 0.04f, 0.04f, 0.06f, 0.86f, edge);
        if (picked && d->draw_rect_outline != nullptr)
            d->draw_rect_outline(d->ctx, x - edge, y - edge, w + 2 * edge, h + 2 * edge, 0.99f, 0.54f, 0.71f, 1.0f, edge, 2.0f);
    };
    if (c.hud) {
        back(box.left, box.top, kGaugeBoxW * box.unit, kGaugeBoxH * box.unit, what == NativePreview::Gauge);
        const SpeedUnit unit = c.speed_unit;
        draw_gauge(d, box, {dial_scale(7000.0f), 4850.0f, speed_in(unit, 28.6f), unit == SpeedUnit::Mph ? "mph" : "km/h", "3", GearColor::Manual,
                            !c.hud_gear_only, !c.hud_gear_only && c.hud_speedometer},
                   gauge_fonts(box), motion, 0.02f);
    }
    if (what == NativePreview::Gauge) return;
    const WidgetsShown shown = widgets_on(c);
    const WidgetLayout at = lay_widgets(vw, vh, box, c, shown);
    for (std::size_t i = 0; i < kWidgetCount; ++i)
        if (shown[i]) back(at[i].x, at[i].y, at[i].w, at[i].h, what == NativePreview::Picked && i == static_cast<std::size_t>(c.widget_moved));
    draw_widgets(d, box, c, car, true);
}

void hud_apply(const Config& c) {
    g_live.set(c);
    shared().gauge_ready.store(g_drawn && c.hud, kRelaxed);
}

PromptPlace hud_prompt_place() {
    return {g_view_w.load(), g_view_h.load(), g_live.prompt_x.load(), g_live.prompt_y.load()};
}

void hud_shutdown(const vise_host_api_v1* host) {
    shared().gauge_ready.store(false, kRelaxed);
    shared().gauge_prompt.store(false, kRelaxed);
    if (vise_handle_valid(g_watch)) host->unregister_tick(host->ctx, g_watch);
    g_watch = {};
    overlay_remove(&draw);
    g_drawn = false;
    g_bridge_ready = false;
}

}  // namespace mt::plugin
