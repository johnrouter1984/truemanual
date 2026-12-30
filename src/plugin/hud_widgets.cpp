#include "plugin/hud_widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

#include "core/widget_layout.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr auto kRelaxed = std::memory_order_relaxed;

struct Rgba {
    float r, g, b, a = 1.0f;
};
constexpr Rgba kWhite{0.98f, 0.98f, 0.98f}, kDim{0.98f, 0.98f, 0.98f, 0.62f}, kRed{0.95f, 0.27f, 0.27f}, kGreen{0.35f, 0.85f, 0.45f},
    kYellow{0.98f, 0.80f, 0.25f}, kBlue{0.35f, 0.62f, 0.98f}, kPink{0.99f, 0.54f, 0.71f};

struct Pen {
    const vise_draw_api_v1* d;
    float px;  // one 1080p pixel

    void rect(float x, float y, float w, float h, Rgba c, float round = 0.0f) const {
        if (w > 0.0f && h > 0.0f) d->draw_rect(d->ctx, x, y, w, h, c.r, c.g, c.b, c.a, round);
    }
    void panel(const WidgetBox& b) const { rect(b.x, b.y, b.w, b.h, {0.04f, 0.04f, 0.06f, 0.55f}, 4.0f * px); }
    // `y`: the text's middle.
    void text(std::string_view t, float x, float y, float size, Rgba c, std::int32_t align = VISE_TEXT_ALIGN_LEFT) const {
        const float s = size * px;
        float w = 0.0f, h = s;
        d->measure_text_px(d->ctx, sv(t), s, VISE_TEXT_WEIGHT_SEMIBOLD, &w, &h);
        d->draw_text_px(d->ctx, x, y - h * 0.5f, sv(t), s, VISE_TEXT_WEIGHT_SEMIBOLD, c.r, c.g, c.b, c.a, align);
    }
    // A name on the left, its value on the right.
    void pair(const WidgetBox& b, float y, std::string_view name, std::string_view value, Rgba c = kWhite) const {
        text(name, b.x + 8.0f * px, y, 13.0f, kDim);
        text(value, b.x + b.w - 8.0f * px, y, 14.0f, c, VISE_TEXT_ALIGN_RIGHT);
    }
    void bar(const WidgetBox& b, float share, Rgba c) const {
        const float x = b.x + 8.0f * px, w = b.w - 16.0f * px, h = 5.0f * px, y = b.y + b.h - 11.0f * px;
        rect(x, y, w, h, {1, 1, 1, 0.16f}, h * 0.5f);
        rect(x, y, w * std::clamp(share, 0.0f, 1.0f), h, c, h * 0.5f);
    }
};

template <class... A>
std::string say(const char* format, A... a) {
    char buf[64];
    const int n = std::snprintf(buf, sizeof(buf), format, a...);
    return std::string(buf, static_cast<std::size_t>(std::clamp(n, 0, static_cast<int>(sizeof(buf)) - 1)));
}
double num(float v) { return static_cast<double>(v); }

std::string degrees(float c, bool fahrenheit) {
    if (!std::isfinite(c)) return "--";
    return say("%.0f\xC2\xB0%s", num(fahrenheit ? c * 1.8f + 32.0f : c), fahrenheit ? "F" : "C");
}
std::string seconds(float s) { return s > 0.0f ? say("%.2f s", num(s)) : std::string("--"); }

std::string badges(const Config& c, const SharedState& s) {
    std::string out;
    const auto add = [&](bool on, std::string_view word) {
        if (!on) return;
        if (!out.empty()) out += "  ";
        out += word;
    };
    if (s.by_hand() && s.has_truck_range(c)) {
        add(true, s.truck_waits.load(kRelaxed) ? "TOO FAST" : s.truck_low.load(kRelaxed) ? "LOW" : "HIGH");
        add(s.truck_split.load(kRelaxed), "SPLIT");
    }
    add(s.selecting() && s.sport.load(kRelaxed), "SPORT");
    add(s.telemetry.line_lock.load(kRelaxed), "LINE LOCK");
    add(s.telemetry.tcs.load(kRelaxed), "TCS");
    add(s.telemetry.esc.load(kRelaxed), "ESC");
    add(s.telemetry.drift_assist.load(kRelaxed), "DRIFT ASSIST");
    add(s.telemetry.jake.load(kRelaxed), "JAKE");
    return out;
}

}  // namespace

void draw_widgets(const vise_draw_api_v1* d, const GaugeBox& gauge, const Config& c, const SharedState& s, bool mine) {
    if (d->draw_text_px == nullptr || d->measure_text_px == nullptr) return;
    const Telemetry& t = s.telemetry;
    const std::string badge = mine ? badges(c, s) : std::string{};
    const float next = s.next_rpm.load();
    const std::uint32_t shift = s.shift_ms.load(kRelaxed);
    WidgetsShown shown{};
    const auto show = [&](Widget w, bool on) { shown[static_cast<std::size_t>(w)] = on; };
    // With one gear there is nothing to shift up to.
    const bool one_speed = mine && s.lever() && s.one_speed.load(kRelaxed);
    show(Widget::ShiftLight, c.hud_shift_light && (!one_speed || s.launch_staged.load(kRelaxed)));
    show(Widget::Pedals, c.hud_pedal_bars && mine);
    show(Widget::Boost, c.hud_boost_gauge && t.turbo.load(kRelaxed) && mine);
    show(Widget::Fuel, c.hud_fuel_gauge && t.fuel_known.load(kRelaxed) && mine);
    show(Widget::Preview, c.hud_shift_preview && mine && !one_speed);
    show(Widget::Sensors, c.hud_engine_sensors && t.sensors.load(kRelaxed) && mine);
    show(Widget::Drift, c.hud_drift_telemetry && mine);
    show(Widget::GForce, c.hud_gforce_globe && mine);
    show(Widget::Drag, c.hud_drag_timers && mine);
    shown[kBadges] = !badge.empty();
    if (std::ranges::none_of(shown, [](bool on) { return on; })) return;

    const WidgetLayout at = lay_widgets(d->viewport_width, d->viewport_height, gauge, c, shown);
    Pen p{d, 1.0f};
    const auto box = [&](Widget w) -> const WidgetBox* {
        const auto i = static_cast<std::size_t>(w);
        if (!shown[i]) return nullptr;
        p.px = widget_px(d->viewport_height, widget_size(c, i));
        if (w != Widget::GForce) p.panel(at[i]);
        return &at[i];
    };

    if (const auto* b = box(Widget::ShiftLight)) {
        const float top = s.top_rpm.load(), share = top > 100.0f ? s.rpm.load() / top : 0.0f;
        const bool staged = mine && s.launch_staged.load(kRelaxed), ready = staged && s.launch_ready.load(kRelaxed);
        if (staged) {
            p.text(ready ? "LAUNCH READY" : "HOLDING REVS", b->x + b->w * 0.5f, b->y + b->h * 0.5f, 13.0f, ready ? kGreen : kYellow,
                   VISE_TEXT_ALIGN_CENTER);
        } else {
            constexpr int kLights = 8;
            const float gap = 4.0f * p.px, pad = 8.0f * p.px, w = (b->w - 2.0f * pad - gap * (kLights - 1)) / kLights;
            for (int i = 0; i < kLights; ++i) {
                Rgba l = i < 4 ? kGreen : i < 6 ? kYellow : kRed;
                l.a = share >= 0.55f + 0.06f * static_cast<float>(i) ? 0.95f : 0.18f;
                p.rect(b->x + pad + static_cast<float>(i) * (w + gap), b->y + pad, w, b->h - 2.0f * pad, l, 2.0f * p.px);
            }
        }
    }
    if (const auto* b = box(Widget::Pedals)) {
        const float grip = s.by_hand() && clutch_in_use(c) && s.clutch.load(kRelaxed) ? 1.0f : 0.0f;
        const float values[3] = {grip, std::max(s.pad_lt.load(), s.key_brake.load()), s.throttle()};
        constexpr Rgba kColors[3] = {kBlue, kRed, kGreen};
        const float pad = 7.0f * p.px, w = (b->w - 4.0f * pad) / 3.0f, h = b->h - 2.0f * pad;
        for (int i = 0; i < 3; ++i) {
            const float x = b->x + pad + static_cast<float>(i) * (w + pad), full = h * std::clamp(values[i], 0.0f, 1.0f);
            p.rect(x, b->y + pad, w, h, {1, 1, 1, 0.14f}, 2.0f * p.px);
            p.rect(x, b->y + pad + h - full, w, full, kColors[i], 2.0f * p.px);
        }
    }
    if (const auto* b = box(Widget::Boost)) {
        const float psi = t.boost.load();
        p.pair(*b, b->y + 13.0f * p.px, "BOOST", say("%+.1f psi", num(psi)));
        p.bar(*b, (psi + 8.0f) / 30.0f, kBlue);
    }
    if (const auto* b = box(Widget::Fuel)) {
        const float pct = std::clamp(t.fuel.load(), 0.0f, 100.0f);
        const bool low = pct <= c.hud_fuel_warn_pct;
        p.pair(*b, b->y + 13.0f * p.px, "FUEL", say("%.0f%%", num(pct)), low ? kRed : kWhite);
        p.bar(*b, pct / 100.0f, low ? kRed : kGreen);
    }
    if (const auto* b = box(Widget::Preview)) {
        const float mid = b->y + b->h * 0.5f;
        const bool known = next > 100.0f;
        p.text(known ? say("NEXT %.1fk", num(next / 1000.0f)) : std::string("NEXT --"), b->x + 8.0f * p.px, mid, 13.0f, known ? kWhite : kDim);
        p.text(shift > 0 ? say("%u ms", shift) : std::string("--"), b->x + b->w - 8.0f * p.px, mid, 13.0f, kDim, VISE_TEXT_ALIGN_RIGHT);
    }
    if (const auto* b = box(Widget::Sensors)) {
        const bool f = c.temp_unit == TempUnit::Fahrenheit;
        const float left = b->x + 8.0f * p.px, right = b->x + b->w - 8.0f * p.px;
        const float volts = t.volts.load();
        p.text("WATER " + degrees(t.coolant.load(), f), left, b->y + 14.0f * p.px, 12.0f, kWhite);
        p.text("OIL " + degrees(t.oil.load(), f), right, b->y + 14.0f * p.px, 12.0f, kWhite, VISE_TEXT_ALIGN_RIGHT);
        p.text("AIR " + degrees(t.outside.load(), f), left, b->y + 32.0f * p.px, 12.0f, kDim);
        p.text(std::isfinite(volts) ? say("%.1f V", num(volts)) : std::string("--"), right, b->y + 32.0f * p.px, 12.0f, kDim,
               VISE_TEXT_ALIGN_RIGHT);
    }
    if (const auto* b = box(Widget::Drift)) {
        const float angle = std::fabs(t.drift_deg.load()), lasted = t.drift_s.load();
        const bool sliding = angle >= 6.0f || lasted > 0.1f;
        p.pair(*b, b->y + b->h * 0.5f, say("DRIFT %.0f\xC2\xB0", num(angle)), say("%.1f s", num(lasted)), sliding ? kPink : kDim);
    }
    if (const auto* b = box(Widget::GForce)) {
        // The outer ring is 1 G.
        const float r = b->w * 0.5f, cx = b->x + r, cy = b->y + r;
        const float side = std::clamp(t.g_side.load(), -2.0f, 2.0f), ahead = std::clamp(t.g_ahead.load(), -2.0f, 2.0f);
        const float g = std::hypot(side, ahead), scale = r * 0.86f / std::max(1.0f, g), dot = 5.0f * p.px;
        p.rect(b->x, b->y, 2 * r, 2 * r, {0.04f, 0.04f, 0.06f, 0.55f}, r);
        d->draw_rect_outline(d->ctx, b->x, b->y, 2 * r, 2 * r, 1, 1, 1, 0.38f, r, 1.0f);
        d->draw_rect_outline(d->ctx, cx - r * 0.43f, cy - r * 0.43f, r * 0.86f, r * 0.86f, 1, 1, 1, 0.2f, r * 0.43f, 1.0f);
        p.rect(cx + side * scale - dot, cy - ahead * scale - dot, 2 * dot, 2 * dot, kPink, dot);
        p.text(say("%.2f G", num(g)), cx, b->y + 2 * r + 7.0f * p.px, 12.0f, kWhite, VISE_TEXT_ALIGN_CENTER);
    }
    if (const auto* b = box(Widget::Drag)) {
        const bool armed = t.drag_armed.load(kRelaxed), running = t.drag_running.load(kRelaxed);
        const float quarter = t.quarter.load(), brake = t.brake_m.load();
        // 0-60 is in mph whatever the speed shown is in: that is what it is called.
        p.pair(*b, b->y + 11.0f * p.px, "0-60 mph", armed ? std::string("READY") : seconds(t.to_60.load()), armed ? kGreen : running ? kYellow : kWhite);
        p.pair(*b, b->y + 25.0f * p.px, "0-100 mph", seconds(t.to_100.load()));
        p.pair(*b, b->y + 39.0f * p.px, "1/4 mile", quarter > 0.0f ? say("%.2f s  %.0f", num(quarter), num(speed_in(c.speed_unit, t.quarter_speed.load())))
                                                                      : std::string("--"));
        p.pair(*b, b->y + 53.0f * p.px, "60-0 mph", brake > 0.5f ? say("%.1f m", num(brake)) : std::string("--"));
    }
    if (shown[kBadges]) {
        // As wide as its words, away from the gauge.
        WidgetBox b = at[kBadges];
        p.px = widget_px(d->viewport_height, widget_size(c, kBadges));
        float w = 0.0f, h = 0.0f;
        d->measure_text_px(d->ctx, sv(badge), 12.0f * p.px, VISE_TEXT_WEIGHT_SEMIBOLD, &w, &h);
        const float wide = std::max(b.w, w + 16.0f * p.px);
        if (b.x < gauge.left) b.x -= wide - b.w;
        b.w = wide;
        b.x = std::clamp(b.x, 0.0f, std::max(0.0f, d->viewport_width - wide));
        p.panel(b);
        p.text(badge, b.x + b.w * 0.5f, b.y + b.h * 0.5f, 12.0f, kPink, VISE_TEXT_ALIGN_CENTER);
    }
}

void draw_plane_hold(const vise_draw_api_v1* d, const GaugeBox& gauge, float share) {
    if (d->draw_text_px == nullptr || d->measure_text_px == nullptr) return;
    const Pen p{d, widget_px(d->viewport_height, 1.0f)};
    const WidgetBox b{gauge.left, gauge.top + 0.5f * gauge.unit, 170.0f * p.px, 34.0f * p.px};
    p.panel(b);
    p.pair(b, b.y + b.h * 0.5f, "THROTTLE HOLD", say("%.0f%%", num(share * 100.0f)));
}

}  // namespace mt::plugin
