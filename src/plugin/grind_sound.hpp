// Plays the noise of a gear forced in without the clutch (core/grind_sound.hpp).
#pragma once

namespace mt::plugin {

// `volume` 0..1, 0 = silent; `revs`: the engine speed as a share of its limiter. One thread.
void play_grind(float volume, float revs);

// Stops it: Windows reads the sound from this module's memory.
void stop_grind();

}  // namespace mt::plugin
