// Asks GitHub once, when the game starts, whether there is a newer release of this plugin
// (check_updates), on a thread of its own. If so: a line in the log and a card on screen for
// a few seconds once the player is in the game. Nothing is downloaded, and nothing about the
// player is sent. No connection: silence.
#pragma once

#include <vise.h>

namespace mt::plugin {

void update_check_install(const vise_host_api_v1* host, bool overlay_draw);
void update_check_shutdown(const vise_host_api_v1* host);

}  // namespace mt::plugin
