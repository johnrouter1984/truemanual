// Pure pause-menu settings page logic (no Win32 / VISE / I/O): rows, stepping,
// slider fractions, display strings, and comment-preserving INI updates.
// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later), with this plugin's settings.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "core/config.hpp"
#include "core/extras.hpp"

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
    HudX,
    HudY,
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
    PadRange,
    PadSplit,
    KeyUp,
    KeyDown,
    KeyToggle,
    KeyGauge,
    KeyClutch,
    KeyThrottle,
    KeyBrake,
    KeyRange,
    KeySplit,
    KeyPark,
    // From here on the optional features, row by row as in extras(): the other tabs.
    FirstExtra,
};

inline constexpr std::size_t kFirstExtraRow = static_cast<std::size_t>(PauseRow::FirstExtra);
inline constexpr std::size_t kPauseRowCount = kFirstExtraRow + kExtraCount;
inline constexpr std::size_t kPauseTabCount = 5;

// The optional feature a row is, or null.
const Extra* extra_of(std::size_t row);

// A tab's rows: the first, and one past the last.
constexpr std::pair<std::size_t, std::size_t> pause_tab_rows(std::size_t tab) {
    constexpr std::size_t kEdges[kPauseTabCount + 1] = {0,
                                                        static_cast<std::size_t>(PauseRow::Input),
                                                        kFirstExtraRow,
                                                        kFirstExtraRow + kDrivingRows,
                                                        kFirstExtraRow + kDrivingRows + kExhaustRows,
                                                        kPauseRowCount};
    return {kEdges[tab], kEdges[tab + 1]};
}
constexpr std::size_t pause_tab_of(std::size_t row) {
    std::size_t tab = 0;
    while (tab + 1 < kPauseTabCount && row >= pause_tab_rows(tab).second) ++tab;
    return tab;
}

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

// The heading over a row, empty: the last one goes on.
std::string_view pause_heading(std::size_t row);
extern const std::string_view kPauseTabNames[kPauseTabCount];

// A slider's stops: `low` and up in `step`s, `slots` the last one; off_first: slot 0 is off.
struct SliderScale {
    float low = 0.0f, step = 0.0f;
    int slots = 0;
    bool off_first = false;
    float shown = 1.0f;  // the page shows the value times this,
    int digits = 0;      // with so many decimals
    std::string_view unit{};  // and this after it
};
std::optional<SliderScale> pause_slider(std::size_t row);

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
    void select_tab(std::size_t tab);  // its first row; nothing if it is the one shown
    // The new button or key for the selected row. One in use elsewhere swaps places with it; one
    // that can't be is refused. Either way the waiting is over.
    void bind_pad(std::uint32_t button);
    void bind_key(std::uint8_t vk);
    void restore(std::size_t row);  // as it came, a button or key too
    void cancel_capture();
    std::uint32_t pad_bind(std::size_t row_idx) const;  // 0 = none
    std::uint8_t key_bind(std::size_t row_idx) const;
    bool can_clear(std::size_t row_idx) const;  // Clear does something: a bind goes, a setting is as it came
    bool in_use(std::size_t row_idx) const;  // false: the settings make it do nothing now
    void set_slider_fraction(std::size_t row_idx, float frac);
    float slider_fraction(std::size_t row_idx) const;
    int slider_slot(std::size_t row_idx) const;
    void set_slider_slot(std::size_t row_idx, int slot);
    bool toggle_value(std::size_t row_idx) const;
    std::pair<std::size_t, std::size_t> selector_position(std::size_t row_idx) const;
    std::string value_label(std::size_t row_idx, bool is_gamepad) const;
};

// Updates existing key = value lines in-place (preserving comments, blank lines,
// and formatting) and appends any missing keys at the end.
std::string update_ini_from_pause_state(std::string_view ini_text, const PauseMenuState& st);

}  // namespace mt
