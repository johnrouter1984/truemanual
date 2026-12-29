#include "core/widget_layout.hpp"

#include <algorithm>

namespace mt {
namespace {
struct Size {
    float w, h;
};
// In 1080p pixels, by Widget; the last one is the badges.
constexpr std::array<Size, kWidgetCount + 1> kSizes = {{
    {150, 26}, {56, 62}, {120, 34}, {120, 34}, {120, 26}, {150, 46}, {120, 26}, {72, 86}, {150, 64}, {120, 22},
}};
constexpr float kGap = 6.0f;
}  // namespace

WidgetsShown widgets_on(const Config& c) {
    return {c.hud_shift_light, c.hud_pedal_bars, c.hud_boost_gauge, c.hud_fuel_gauge, c.hud_shift_preview,
            c.hud_engine_sensors, c.hud_drift_telemetry, c.hud_gforce_globe, c.hud_drag_timers, false};
}

float widget_px(float vh, float size) { return vh / 1080.0f * std::clamp(size, 0.35f, 5.0f); }

float widget_size(const Config& c, std::size_t i) {
    return c.hud_widget_scale * (i < kWidgetCount ? c.widget_scale[i] : 1.0f);
}

WidgetLayout lay_widgets(float vw, float vh, const GaugeBox& gauge, const Config& c, const WidgetsShown& shown) {
    WidgetLayout out{};
    const float px = widget_px(vh, c.hud_widget_scale), gap = kGap * px;
    const float bottom = gauge.top + kGaugeBoxH * gauge.unit;
    const float room = std::max(kGaugeBoxH * gauge.unit, 90.0f * px);
    std::array<bool, kWidgetCount + 1> placed{};
    for (std::size_t i = 0; i < kWidgetCount; ++i) {
        if (!shown[i] || c.widget_x[i] < 0.0f || c.widget_y[i] < 0.0f) continue;
        const float own = widget_px(vh, widget_size(c, i)), w = kSizes[i].w * own, h = kSizes[i].h * own;
        out[i] = {std::clamp(c.widget_x[i] / 100.0f * vw, 0.0f, std::max(0.0f, vw - w)),
                  std::clamp(c.widget_y[i] / 100.0f * vh, 0.0f, std::max(0.0f, vh - h)), w, h};
        placed[i] = true;
    }
    // To the right first; then, if they don't all fit there, to the left.
    for (const float side : {1.0f, -1.0f}) {
        float edge = side > 0.0f ? gauge.left + kGaugeBoxW * gauge.unit + 2.0f * gap : gauge.left - 2.0f * gap;
        float up = 0.0f, wide = 0.0f;
        bool fits = true;
        for (std::size_t i = 0; i < out.size(); ++i) {
            if (!shown[i] || placed[i]) continue;
            const float own = widget_px(vh, widget_size(c, i)), w = kSizes[i].w * own, h = kSizes[i].h * own;
            if (up > 0.0f && up + h > room) {
                edge += side * (wide + gap);
                up = wide = 0.0f;
            }
            out[i] = {side > 0.0f ? edge : edge - w, bottom - up - h, w, h};
            up += h + gap;
            wide = std::max(wide, w);
            fits = fits && out[i].x >= 0.0f && out[i].x + w <= vw;
        }
        if (fits) return out;
    }
    // Neither side has room for all of them: on the screen at least.
    for (std::size_t i = 0; i < out.size(); ++i)
        if (shown[i] && !placed[i]) out[i].x = std::clamp(out[i].x, 0.0f, std::max(0.0f, vw - out[i].w));
    return out;
}

}  // namespace mt
