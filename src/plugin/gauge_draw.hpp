// The gauge's drawing, on VISE's 2D overlay table and its font calls and nothing
// else: no Windows, no plugin state, so it can also be drawn to an image off the
// game.
#pragma once

#include <cstdint>
#include <limits>
#include <string_view>

#include <vise.h>

#include "core/font_metrics.hpp"
#include "core/hud.hpp"
#include "plugin/vise_ui_bridge.hpp"

namespace mt::plugin {

enum class GearColor { Automatic, Manual, Selector, Clutch, Failed, Sport };

struct GaugeReading {
    DialScale dial;
    float rpm = 0.0f;
    float speed = 0.0f;  // in the unit shown
    std::string_view units;
    std::string_view gear;
    GearColor color = GearColor::Automatic;
    bool show_dial = true, show_speed = true;
};

// A font VISE has been asked to load; id 0: none, VISE's own is used.
struct GaugeFont {
    std::uint32_t id = 0;
    const FontMetrics* metrics = nullptr;  // null: not known, estimated
    std::string_view file{};               // its bytes: drawn from them where VISE has not loaded it
};
struct GaugeFonts {
    const ViseUiBridge* bridge = nullptr;
    GaugeFont gear, speed, unit;
};

// The heights to load the fonts at for a dial `unit` px wide, so that they are
// drawn as they were made, not scaled.
struct GaugeFontSizes {
    float gear, speed, unit;
};
GaugeFontSizes gauge_font_sizes(float unit);

// What moves from frame to frame, kept by the caller: the speed's right end,
// eased, in dial units (NaN: not drawn yet).
struct GaugeMotion {
    float speed_end = std::numeric_limits<float>::quiet_NaN();
};

// `dt`: seconds since the last frame.
void draw_gauge(const vise_draw_api_v1* d, const GaugeBox& box, const GaugeReading& r, const GaugeFonts& fonts,
                GaugeMotion& motion, float dt);

}  // namespace mt::plugin
