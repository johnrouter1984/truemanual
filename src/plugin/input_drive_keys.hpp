// Driving with the keyboard. A runner that has the keyboard itself (VODKA) asks Windows for each
// key and hands them to the game, past the pad's triggers. Its two driving keys are answered
// here as the triggers are (SharedState::map_drive_keys): in reverse the throttle key backs
// the car up, and the brake key only ever brakes.
// Only the runner's own calls are changed (its import table), not those of other plugins.
#pragma once

namespace mt::plugin {

void drive_keys_install();
void drive_keys_shutdown();

}  // namespace mt::plugin
