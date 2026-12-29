// The settings as a page of the game's own Settings screen, which VISE 1.2.0 and later can add
// (its settings pages): what each row is there, and what a change on it does. No Windows, no VISE.
// That there is one, and the idea of showing the gauge while it is placed, are from
// NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/pause_menu_logic.hpp"
#include "core/widget_layout.hpp"

namespace mt {

struct NativeValue {
    std::int32_t i = 0;  // switches (0, 1), whole numbers and lists (the place in it)
    float f = 0.0f;      // the other sliders
};

// One row beyond the settings page's own: whether the widget picked has a place of its own.
inline constexpr std::size_t kNativeByHand = kPauseRowCount;

struct NativeRow {
    enum class Kind : std::uint8_t { Switch, Whole, Decimal, List, Action };  // as VISE numbers them
    std::size_t row = 0;
    std::size_t tab = 0;
    std::string heading;  // a new one starts here
    Kind kind = Kind::Switch;
    std::string label;
    NativeValue fresh{}, low{}, high{}, step{};
    std::vector<std::string> options;
};

// Every row in its order, tab by tab.
std::vector<NativeRow> native_rows();

// The screen, for where a widget goes by itself.
struct NativeScreen {
    float w = 1920.0f, h = 1080.0f;
};

NativeValue native_value(const PauseMenuState& st, const NativeRow& row, NativeScreen screen);
// A new value for a row that is no button or key. Marks `st` dirty.
void native_change(PauseMenuState& st, const NativeRow& row, NativeValue to, NativeScreen screen);
bool native_same(const NativeRow& row, NativeValue a, NativeValue b);
// The text under the page, no longer than VISE takes.
std::string native_help(const PauseMenuState& st, const NativeRow& row, std::string_view notice);

// What is on the screen while a row that changes it is looked at.
enum class NativePreview : std::uint8_t { None, Gauge, Widgets, Picked };
NativePreview native_preview(std::size_t row);
// The settings to draw it with: the widget picked is shown, on or not.
Config preview_config(const Config& c, NativePreview what);

// What VISE does for the page. Rows by their place in native_rows().
class NativeBackend {
public:
    virtual ~NativeBackend() = default;
    virtual bool poll(std::size_t at, NativeValue& now) = 0;  // whether the player changed it since the last time
    virtual void set(std::size_t at, NativeValue to) = 0;
    virtual void help(std::size_t at, const std::string& text) = 0;
    // The row the player is on; nullopt: none, or VISE can't tell (can_tell_focus).
    virtual std::optional<std::size_t> focus() = 0;
    virtual bool can_tell_focus() const = 0;
};

// Keeps the page and the settings the same while it is open.
class NativeSession {
public:
    NativeSession();
    const std::vector<NativeRow>& rows() const { return rows_; }
    // The text each row was made with.
    void made(std::vector<std::string> help) { help_ = std::move(help); }
    // Just before the page opens.
    void open(PauseMenuState& st, NativeBackend& vise, NativeScreen screen);
    // Once a frame. `closing`: the last time.
    void step(PauseMenuState& st, NativeBackend& vise, NativeScreen screen, std::uint64_t now, bool closing);
    // What is to be shown now.
    NativePreview preview(NativeBackend& vise, std::uint64_t now) const;

private:
    // A new button or key swaps places with one in use, so it counts only once the player is done picking.
    struct Pick {
        std::size_t at = 0;
        std::int32_t to = 0;
        std::uint64_t since = 0;
    };
    void take(PauseMenuState& st, const Pick& pick);
    void level(PauseMenuState& st, NativeBackend& vise, NativeScreen screen);

    std::vector<NativeRow> rows_;
    std::vector<NativeValue> shown_;
    std::vector<std::string> help_;
    std::vector<Pick> picks_;
    std::size_t noticed_ = 0;  // the row a notice is about
    std::string notice_;
    std::size_t changed_ = 0;  // the last row changed
    std::uint64_t changed_ms_ = 0;
};

}  // namespace mt
