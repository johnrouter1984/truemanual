// Watches for the phone, the pause menu and VISE's own menus: no shifting meanwhile,
// the shift buttons are the menu's (SharedState::menu_open_ms).
#pragma once

#include <vise.h>

namespace mt::plugin {

void menu_watch_install(const vise_host_api_v1* host);
void menu_watch_shutdown(const vise_host_api_v1* host);

}  // namespace mt::plugin
