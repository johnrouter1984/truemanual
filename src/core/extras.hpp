// The optional features' settings: one table that the ini, the settings page and its texts
// all go by. The features come from NativeTransmission by 0xAuro (GPL-3.0-or-later),
// https://github.com/0xAuro/NativeTransmission, with its setting names and ranges.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "core/config.hpp"

namespace mt {

struct Extra {
    enum class Kind : std::uint8_t { Flag, Number, Choice, Reset };
    enum class Tab : std::uint8_t { Driving, Exhaust, Widgets };

    Tab tab;
    std::string_view section;  // the heading over it, empty: the last one goes on
    Kind kind;
    std::string_view key{};  // in the ini; empty: not there
    std::string_view label, desc1, desc2{};

    bool& (*flag)(Config&) = nullptr;

    float& (*number)(Config&) = nullptr;
    float low = 0.0f, step = 0.0f;
    int slots = 0;           // the last one
    bool off_first = false;  // slot 0 is "off", and `low` is slot 1
    float off = 0.0f;        // what off is
    std::string_view off_word = "Off";
    float shown = 1.0f;      // the page shows the value times this,
    int digits = 0;          // with so many decimals
    std::string_view unit{};  // and this after it

    int (*get)(const Config&) = nullptr;
    void (*set)(Config&, int) = nullptr;
    std::span<const std::string_view> words{};  // the choices in the ini
    std::span<const std::string_view> names{};  // and on the page

    bool (*used)(const Config&) = nullptr;  // false: other settings make it do nothing (null: always used)

    int slot(const Config& c) const;
    float value(int slot) const;
    std::string shown_value(const Config& c) const;
    bool equal(const Config& a, const Config& b) const;
    void copy(const Config& from, Config& to) const;
    std::string ini_value(const Config& c) const;
};

std::span<const Extra> extras();
// Rows of one tab stand together, in the tabs' order.
inline constexpr std::size_t kDrivingRows = 37, kExhaustRows = 24, kWidgetRows = 21;
inline constexpr std::size_t kExtraCount = kDrivingRows + kExhaustRows + kWidgetRows;

// The ini's name for a widget's place and size: "hud_" + this + "_x" / "_y" / "_scale".
std::string_view widget_key(Widget w);

// Reads one of these settings. nullopt: no such key; false: the value makes no sense.
std::optional<bool> read_extra(Config& c, std::string_view key, std::string_view value);

// All of them, the widgets' places too.
void copy_extras(const Config& from, Config& to);

}  // namespace mt
