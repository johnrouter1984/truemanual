// Pure pause-menu settings page logic (no Win32 / VISE / I/O): rows, stepping,
// slider fractions, display strings, and comment-preserving INI updates.
// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later), with this plugin's settings.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "core/config.hpp"

namespace mt {

enum class PauseRow : std::size_t {
    StartManual,
    NeutralGear,
    OverRevLimit,
    IdleCreep,
    CreepStrength,
    EngineDamage,
    EngineDamageScale,
    StallEngine,
    Gauge,
    HudSize,
    SpeedUnit,
    CheckUpdates,
    PauseMenuEntry,
    ResetDefaults,
};

inline constexpr std::size_t kPauseRowCount = static_cast<std::size_t>(PauseRow::ResetDefaults) + 1;

enum class PauseActionKind : std::uint8_t { Up, Down, Left, Right, Accept, Back };

struct PauseAction {
    PauseActionKind kind = PauseActionKind::Up;
    bool fast = false;  // Shift / LB / RB larger step
};

struct PauseRowMeta {
    std::string_view label;
    std::string_view title;
    std::string_view desc1;
    std::string_view desc2;
    bool is_slider = false;
    bool is_toggle = false;
    bool is_selector = false;
};

PauseRowMeta pause_row_meta(PauseRow row);

struct PauseMenuState {
    bool open = false;
    std::size_t selected = 0;
    bool dirty = false;
    bool close_requested = false;

    Config values;  // as shown; what has no row stays as it was

    void load_from(const Config& c);
    void apply_to(Config& c) const;
    void open_with(const Config& c);
    void close();
    void apply(PauseAction action);
    void set_slider_fraction(std::size_t row_idx, float frac);
    float slider_fraction(std::size_t row_idx) const;
    bool toggle_value(std::size_t row_idx) const;
    std::pair<std::size_t, std::size_t> selector_position(std::size_t row_idx) const;
    std::string value_label(std::size_t row_idx, bool is_gamepad) const;
};

// Updates existing key = value lines in-place (preserving comments, blank lines,
// and formatting) and appends any missing keys at the end.
std::string update_ini_from_pause_state(std::string_view ini_text, const PauseMenuState& st);

}  // namespace mt
