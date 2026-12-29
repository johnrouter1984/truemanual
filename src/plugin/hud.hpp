// The gauge (Phase 4), drawn with VISE's register_hud beside the minimap while
// the player drives: the revs as a line around a dial with a red zone, the gear
// (white in manual, green with the clutch, dimmed in automatic) and the speed. Needs
// VISE's overlay ("overlay_draw"); without it, one log line and nothing is
// drawn. The draw callback runs on the overlay render thread: it reads
// SharedState's atomics only and never calls the game.
#pragma once

#include <string>

#include <vise.h>

#include "core/config.hpp"
#include "core/native_page.hpp"

namespace mt::plugin {

// `ini_path`: ManualTransmission.ini; VISE's scripts folder is beside its
// folder. Saving the ini applies its settings at once (watched from a script tick), but
// for the buttons and keys used and reverse_gear.
void hud_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini_path);
// The gauge's part of new settings. Any thread.
void hud_apply(const Config& c);
// The gauge and the widgets as they will look, with made-up readings, while a setting for them is looked at
// in the menu. The overlay thread.
void hud_draw_preview(const vise_draw_api_v1* d, const Config& c, NativePreview what);
void hud_shutdown(const vise_host_api_v1* host);

// For the gauge button's prompt (game_prompt.*): the screen as the overlay
// last saw it and the live prompt_x / prompt_y. Any thread.
struct PromptPlace {
    float vw = 0, vh = 0, x_pct = 0, y_pct = 0;
};
PromptPlace hud_prompt_place();

}  // namespace mt::plugin
