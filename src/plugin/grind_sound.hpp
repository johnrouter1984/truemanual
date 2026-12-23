// Plays the noise of a gear that won't go in: a recording from the ManualTransmission-sounds
// folder beside the ini if there is one for it, else one built into the .asi (MT_SOUNDS_DIR),
// else one made on the spot (core/grind_sound.hpp).
#pragma once

#include <string>

#include "core/grind_sound.hpp"
#include "core/sound_place.hpp"

namespace mt::plugin {

// Reads the recordings: light*.wav, normal*.wav, hard*.wav and reverse*.wav in the folder,
// and for a kind it has none of, those built in.
void load_grinds(const std::wstring& folder);

// `volume` 0..1, 0 = silent; `revs`: the engine speed as a share of its limiter;
// `from`: where the engine is from the camera. One thread.
void play_grind(GrindKind kind, float volume, float revs, const SoundPlace& from);

// Stops it: Windows reads the sound from this module's memory.
void stop_grind();

}  // namespace mt::plugin
