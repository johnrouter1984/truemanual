// The widgets beside the gauge (WIDGETS in the settings), on VISE's 2D overlay table and
// nothing else. What they show and how is NativeTransmission's by 0xAuro (GPL-3.0-or-later),
// https://github.com/0xAuro/NativeTransmission.
#pragma once

#include <vise.h>

#include "core/config.hpp"
#include "core/hud.hpp"
#include "core/shared_state.hpp"

namespace mt::plugin {

// `mine`: the player drives; else only what is known of any car shows.
void draw_widgets(const vise_draw_api_v1* d, const GaugeBox& gauge, const Config& c, const SharedState& s, bool mine);

// The throttle held in a plane (0..1), where the gauge is in a car.
void draw_plane_hold(const vise_draw_api_v1* d, const GaugeBox& gauge, float share);

}  // namespace mt::plugin
