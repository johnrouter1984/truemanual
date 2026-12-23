// The settings page in the game's pause menu (pause_menu), under VISE's plugins: an entry
// registered with VISE, a page drawn over the menu in the style of the game's own settings,
// and its controls. Changes apply at once and go into the ini, comments kept.
//
// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later).
#pragma once

#include <string>

#include <vise.h>

namespace mt::plugin {

void pause_menu_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini_path);
void pause_menu_shutdown(const vise_host_api_v1* host);

}  // namespace mt::plugin
