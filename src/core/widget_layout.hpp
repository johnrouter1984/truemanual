// Where the widgets beside the gauge go.
#pragma once

#include <array>
#include <cstddef>

#include "core/config.hpp"
#include "core/hud.hpp"

namespace mt {

struct WidgetBox {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;  // px
};

// The badges (assists at work, a truck's range) are no widget of their own: they come last.
inline constexpr std::size_t kBadges = kWidgetCount;
using WidgetsShown = std::array<bool, kWidgetCount + 1>;
using WidgetLayout = std::array<WidgetBox, kWidgetCount + 1>;

// Those turned on in the settings; the badges not.
WidgetsShown widgets_on(const Config& c);

// One 1080p pixel of a widget on this screen, px.
float widget_px(float vh, float size);
// How big widget `i` is, the size of all times its own. The badges have none of their own.
float widget_size(const Config& c, std::size_t i);

// Those shown, each at its own place if it has one, else beside the gauge: in columns from the
// gauge's bottom edge up, no higher than the gauge, to its right, or its left if there is no room.
WidgetLayout lay_widgets(float vw, float vh, const GaugeBox& gauge, const Config& c, const WidgetsShown& shown);

}  // namespace mt
