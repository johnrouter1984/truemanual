// What the plugin's parts share: the settings (read at load, and again
// when the ini is saved or the pause menu changes one) and the lock-free SharedState, plus one clock for every thread.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "core/config.hpp"
#include "core/shared_state.hpp"

namespace mt::plugin {

SharedState& shared();

// The settings now, from any thread. After changing the pad's buttons: pad_reader_setup.
const Config& config();
void set_config(const Config& c);
// The same, as they apply to the car the player drives now (core/electric.hpp). Never to be saved.
const Config& car_config();

// Monotonic milliseconds (QueryPerformanceCounter), safe on any thread.
std::uint64_t now_ms();

// A whole file's bytes (the ini); nothing when it can't be opened.
std::optional<std::string> read_text_file(const std::wstring& path);

}  // namespace mt::plugin
