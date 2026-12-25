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
    ShiftThrottleCut,
    EngineDamage,
    EngineDamageScale,
    StallEngine,
    Gauge,
    HudSize,
    SpeedUnit,
    CheckUpdates,
    WarnVise,
    PauseMenuEntry,
    ResetDefaults,
    // The second tab, the controls.
    Input,
    UseClutch,
    ResetControls,
    PadUp,
    PadDown,
    PadGauge,
    PadHandsOff,
    PadClutch,
    KeyUp,
    KeyDown,
    KeyToggle,
    KeyGauge,
    KeyClutch,
    KeyThrottle,
    KeyBrake,
};

inline constexpr std::size_t kPauseRowCount = static_cast<std::size_t>(PauseRow::KeyBrake) + 1;
inline constexpr std::size_t kPauseTabCount = 2;

// A tab's rows: the first, and one past the last.
constexpr std::pair<std::size_t, std::size_t> pause_tab_rows(std::size_t tab) {
    constexpr auto kSplit = static_cast<std::size_t>(PauseRow::Input);
    return tab == 0 ? std::pair{std::size_t{0}, kSplit} : std::pair{kSplit, kPauseRowCount};
}
constexpr std::size_t pause_tab_of(std::size_t row) { return row < pause_tab_rows(0).second ? 0 : 1; }

enum class PauseActionKind : std::uint8_t { Up, Down, Left, Right, Accept, Back, Clear, TabLeft, TabRight };

struct PauseAction {
    PauseActionKind kind = PauseActionKind::Up;
    bool fast = false;  // Shift: larger step
};

struct PauseRowMeta {
    std::string_view label;
    std::string_view title;
    std::string_view desc1;
    std::string_view desc2;
    bool is_slider = false;
    bool is_toggle = false;
    bool is_selector = false;
    bool is_pad_bind = false;  // a controller button to set
    bool is_key_bind = false;  // a key to set
    bool is_bind() const { return is_pad_bind || is_key_bind; }
};

PauseRowMeta pause_row_meta(PauseRow row);

struct PauseMenuState {
    bool open = false;
    std::size_t selected = 0;
    bool dirty = false;
    bool close_requested = false;

    bool capturing = false;    // the selected row waits for its new button or key
    int capture_left = 0;      // whole seconds it still waits, for the page
    std::string_view notice;   // what came of the last one, if there is something to say

    Config values;  // as shown; what has no row stays as it was

    void load_from(const Config& c);
    void apply_to(Config& c) const;
    void open_with(const Config& c);
    void close();
    void apply(PauseAction action);
    void select(std::size_t row);
    // The new button or key for the selected row. One in use elsewhere swaps places with it; one
    // that can't be is refused. Either way the waiting is over.
    void bind_pad(std::uint32_t button);
    void bind_key(std::uint8_t vk);
    void cancel_capture();
    std::uint32_t pad_bind(std::size_t row_idx) const;  // 0 = none
    std::uint8_t key_bind(std::size_t row_idx) const;
    bool can_clear(std::size_t row_idx) const;
    bool in_use(std::size_t row_idx) const;  // false: the settings make it do nothing now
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
