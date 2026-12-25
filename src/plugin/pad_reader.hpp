// What both input paths (SDL3, GameInput) do with the player's pad: the shift buttons
// through core ShiftInput and the triggers through map_triggers and idle creep. No locks,
// no logging: called from the runner's SDL thread and the game's input thread.
#pragma once

#include <cstdint>

#include "core/pad_source.hpp"
#include "core/shift_input.hpp"
#include "core/triggers.hpp"

namespace mt::plugin {

// What the shift buttons and keys may do now.
ShiftContext shift_context(bool driving, std::uint64_t now);

// Which path has the pad.
PadSource& pad_source();

// Reads the buttons to use from the settings. Once, before any path is hooked.
void pad_reader_setup();

std::uint32_t pad_watched();   // buttons that may be held back from the game
std::uint32_t pad_listened();  // buttons only listened to, for the phone

// One reading of the pad (button:: bits). What the game may have of the watched ones.
std::uint32_t pad_buttons(std::uint32_t raw, std::uint64_t now);

// The pad's triggers (0..1) → what the game gets.
TriggersOut pad_triggers(float lt, float rt, std::uint64_t now);

}  // namespace mt::plugin
