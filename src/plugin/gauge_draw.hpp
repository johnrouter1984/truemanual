// The gauge's drawing, on VISE's 2D overlay table and nothing else: no Windows,
// no plugin state, so it can also be drawn to an image off the game.
#pragma once

#include <string_view>

#include <vise.h>

#include "core/font_metrics.hpp"
#include "core/hud.hpp"

namespace mt::plugin {

enum class GearBoxColor { Automatic, Manual, Clutch };

struct GaugeReading {
    DialScale dial;
    float rpm = 0.0f;
    float speed = 0.0f;  // in the unit shown
    std::string_view units;
    std::string_view gear;
    GearBoxColor color = GearBoxColor::Automatic;
    const FontMetrics* font = nullptr;  // the font being drawn with; null: not known, estimated
};

// `row_shown` is the middle row's width as last drawn (NaN: none yet), kept by the
// caller: it eases to the real one over `dt` seconds, so the row stays centred
// without twitching as digits change.
void draw_gauge(const vise_draw_api_v1* d, const GaugeBox& box, const GaugeReading& r, float& row_shown, float dt);

}  // namespace mt::plugin
