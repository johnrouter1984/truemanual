// The second input path: a hook on the game's own IGameInputReading::GetGamepadState, for
// pads the runner does not read through SDL3 (PlayStation pads over HID). Hooked only once
// the player is driving and SDL3 has had no input (core wants_gameinput), and even then it
// only acts when the game gets input that SDL3 gave nothing of (core PadSource).
//
// Found the way NativeTransmission by 0xAuro does it (GPL-3.0-or-later).
#pragma once

#include <cstddef>
#include <cstdint>

#include <vise.h>

namespace mt::plugin {

// Watches from a script tick for the moment to hook. `on_ready` is called once when it has.
void gameinput_install(const vise_host_api_v1* host, std::uintptr_t image_base, std::size_t image_size, void (*on_ready)());
void gameinput_shutdown(const vise_host_api_v1* host);

}  // namespace mt::plugin
