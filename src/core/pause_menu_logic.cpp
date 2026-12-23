#include "core/pause_menu_logic.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace mt {
namespace {

std::string fixed(float v, int digits) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, static_cast<double>(v));
    return buf;
}

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string_view trim_view(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

// A slider moves over whole slots, so every value is a round number.
struct Slider {
    float Config::* field;
    float low, step;
    int slots;       // the last one
    int fast;        // slots a fast step takes
    bool off_first;  // slot 0 is "off" (0), and `low` is slot 1

    int slot(const Config& c) const {
        const float v = c.*field;
        if (off_first && v <= 0.0f) return 0;
        return std::clamp(static_cast<int>(std::lround((v - low) / step)) + (off_first ? 1 : 0), off_first ? 1 : 0, slots);
    }
    float value(int slot) const {
        if (off_first && slot <= 0) return 0.0f;
        return low + step * static_cast<float>(slot - (off_first ? 1 : 0));
    }
};

const Slider* slider_of(PauseRow row) {
    static constexpr Slider kOverRev{&Config::over_rev_limit, 1.0f, 0.05f, 21, 4, true};     // off, 1.00 .. 2.00
    static constexpr Slider kCreep{&Config::creep_strength, 0.2f, 0.1f, 18, 5, false};       // 0.2 .. 2.0
    static constexpr Slider kWear{&Config::engine_damage_scale, 0.1f, 0.1f, 49, 5, false};   // 0.1 .. 5.0
    static constexpr Slider kSize{&Config::hud_size, 75.0f, 5.0f, 65, 5, false};             // 75 .. 400
    switch (row) {
        case PauseRow::OverRevLimit: return &kOverRev;
        case PauseRow::CreepStrength: return &kCreep;
        case PauseRow::EngineDamageScale: return &kWear;
        case PauseRow::HudSize: return &kSize;
        default: return nullptr;
    }
}

bool Config::* toggle_of(PauseRow row) {
    switch (row) {
        case PauseRow::StartManual: return &Config::start_manual;
        case PauseRow::NeutralGear: return &Config::neutral_gear;
        case PauseRow::IdleCreep: return &Config::idle_creep;
        case PauseRow::EngineDamage: return &Config::engine_damage;
        case PauseRow::StallEngine: return &Config::stall_engine;
        case PauseRow::Gauge: return &Config::hud;
        case PauseRow::CheckUpdates: return &Config::check_updates;
        case PauseRow::PauseMenuEntry: return &Config::pause_menu;
        default: return nullptr;
    }
}

}  // namespace

PauseRowMeta pause_row_meta(PauseRow row) {
    const bool slider = slider_of(row) != nullptr, toggle = toggle_of(row) != nullptr;
    const auto meta = [&](std::string_view label, std::string_view title, std::string_view a, std::string_view b) {
        return PauseRowMeta{label, title, a, b, slider, toggle, row == PauseRow::SpeedUnit};
    };
    switch (row) {
        case PauseRow::StartManual:
            return meta("Start in Manual", "START IN MANUAL", "Start every session in manual instead of automatic.",
                        "Applies the next time the game starts.");
        case PauseRow::NeutralGear:
            return meta("Neutral Gear", "NEUTRAL GEAR", "Neutral between reverse and 1st: the engine revs free.",
                        "Off: down from 1st goes straight to reverse.");
        case PauseRow::OverRevLimit:
            return meta("Downshift Guard", "DOWNSHIFT GUARD", "Refuses a downshift that would rev past this share of the redline.",
                        "Default 1.15x. Adjust with {dpad_lr} or {fast_step}. Off refuses none.");
        case PauseRow::IdleCreep:
            return meta("Idle Creep", "IDLE CREEP", "The car rolls off slowly in 1st, 2nd and R with both pedals let go.",
                        "Hold the brake or shift to neutral to stand still.");
        case PauseRow::CreepStrength:
            return meta("Creep Strength", "CREEP STRENGTH", "How strongly the car creeps, with Idle Creep on.",
                        "Default 1.0x. Adjust with {dpad_lr} or {fast_step}.");
        case PauseRow::EngineDamage:
            return meta("Engine Wear", "ENGINE WEAR", "Long redlining and bad downshifts wear the engine.",
                        "Never below 10% health: it won't blow up.");
        case PauseRow::EngineDamageScale:
            return meta("Engine Wear Scale", "ENGINE WEAR SCALE", "How fast the engine wears, with Engine Wear on.",
                        "Default 1.0x. Adjust with {dpad_lr} or {fast_step}.");
        case PauseRow::StallEngine:
            return meta("Stalling", "STALLING", "Stopping in 2nd or higher stalls the engine.",
                        "Shift down to 1st, N or R and press {throttle} to start it.");
        case PauseRow::Gauge:
            return meta("Gauge", "GAUGE", "Show the gear, speed and rev line while you drive.", "");
        case PauseRow::HudSize:
            return meta("Gauge Size", "GAUGE SIZE", "The gauge's size in pixels on a 1080p screen.",
                        "Default 150. Adjust with {dpad_lr} or {fast_step}.");
        case PauseRow::SpeedUnit:
            return meta("Speed Unit", "SPEED UNIT", "Show the speed in MPH or KM/H.", "Choose with {dpad_lr}.");
        case PauseRow::CheckUpdates:
            return meta("Check for Updates", "CHECK FOR UPDATES", "Look on GitHub for a newer version when the game starts.",
                        "Only tells you about it: nothing is downloaded.");
        case PauseRow::PauseMenuEntry:
            return meta("Pause Menu Entry", "PAUSE MENU ENTRY", "Show this page in the pause menu.",
                        "To get it back once off: pause_menu = true in the ini.");
        case PauseRow::ResetDefaults:
            return meta("Reset to Defaults", "RESET TO DEFAULTS", "Puts the settings above back to how they came.",
                        "Start in Manual and Speed Unit stay as you have them.");
    }
    return {};
}

void PauseMenuState::load_from(const Config& c) { values = c; }

void PauseMenuState::apply_to(Config& c) const {
    for (std::size_t i = 0; i < kPauseRowCount; ++i) {
        const auto row = static_cast<PauseRow>(i);
        if (const Slider* s = slider_of(row)) c.*(s->field) = values.*(s->field);
        if (const auto t = toggle_of(row)) c.*t = values.*t;
    }
    c.speed_unit = values.speed_unit;
}

void PauseMenuState::open_with(const Config& c) {
    load_from(c);
    open = true;
    selected = 0;
    dirty = false;
    close_requested = false;
}

void PauseMenuState::close() {
    open = false;
    close_requested = false;
}

void PauseMenuState::apply(PauseAction action) {
    if (!open) return;
    const auto row = static_cast<PauseRow>(selected);
    switch (action.kind) {
        case PauseActionKind::Up: selected = (selected + kPauseRowCount - 1) % kPauseRowCount; return;
        case PauseActionKind::Down: selected = (selected + 1) % kPauseRowCount; return;
        case PauseActionKind::Back: close_requested = true; return;
        case PauseActionKind::Accept:
            if (row == PauseRow::ResetDefaults) {
                Config fresh;
                fresh.start_manual = values.start_manual;
                fresh.speed_unit = values.speed_unit;
                PauseMenuState d;
                d.values = fresh;
                d.apply_to(values);
                dirty = true;
            } else if (slider_of(row) == nullptr) {
                apply({PauseActionKind::Right, false});
            }
            return;
        case PauseActionKind::Left:
        case PauseActionKind::Right: break;
    }
    const int dir = action.kind == PauseActionKind::Right ? 1 : -1;
    if (const Slider* s = slider_of(row)) {
        const int now = s->slot(values);
        const int next = std::clamp(now + dir * (action.fast ? s->fast : 1), 0, s->slots);
        if (next == now) return;
        values.*(s->field) = s->value(next);
    } else if (const auto t = toggle_of(row)) {
        values.*t = !(values.*t);
    } else if (row == PauseRow::SpeedUnit) {
        values.speed_unit = values.speed_unit == SpeedUnit::Mph ? SpeedUnit::Kmh : SpeedUnit::Mph;
    } else {
        return;
    }
    dirty = true;
}

float PauseMenuState::slider_fraction(std::size_t i) const {
    const Slider* s = slider_of(static_cast<PauseRow>(i));
    return s == nullptr ? 0.0f : static_cast<float>(s->slot(values)) / static_cast<float>(s->slots);
}

void PauseMenuState::set_slider_fraction(std::size_t i, float f) {
    const Slider* s = slider_of(static_cast<PauseRow>(i));
    if (s == nullptr) return;
    const int next = static_cast<int>(std::lround(std::clamp(f, 0.0f, 1.0f) * static_cast<float>(s->slots)));
    if (next == s->slot(values)) return;
    values.*(s->field) = s->value(next);
    dirty = true;
}

bool PauseMenuState::toggle_value(std::size_t i) const {
    const auto t = toggle_of(static_cast<PauseRow>(i));
    return t != nullptr && values.*t;
}

std::pair<std::size_t, std::size_t> PauseMenuState::selector_position(std::size_t i) const {
    if (static_cast<PauseRow>(i) != PauseRow::SpeedUnit) return {1u, 1u};
    return {values.speed_unit == SpeedUnit::Mph ? 1u : 2u, 2u};
}

std::string PauseMenuState::value_label(std::size_t i, bool is_gamepad) const {
    const auto row = static_cast<PauseRow>(i);
    if (toggle_of(row) != nullptr) return toggle_value(i) ? "On" : "Off";
    switch (row) {
        case PauseRow::OverRevLimit: return values.over_rev_limit <= 0.0f ? "Off" : fixed(values.over_rev_limit, 2) + "x";
        case PauseRow::CreepStrength: return fixed(values.creep_strength, 1) + "x";
        case PauseRow::EngineDamageScale: return fixed(values.engine_damage_scale, 1) + "x";
        case PauseRow::HudSize: return fixed(values.hud_size, 0) + " px";
        case PauseRow::SpeedUnit: return values.speed_unit == SpeedUnit::Mph ? "MPH" : "KM/H";
        default: return is_gamepad ? "Press A" : "Enter / Click";
    }
}

std::string update_ini_from_pause_state(std::string_view ini, const PauseMenuState& st) {
    struct Entry {
        std::string_view key;
        std::string value;
        bool seen = false;
    };
    const Config& c = st.values;
    // What the file says already is left exactly as it is written.
    const Config old = parse_config(ini).config;
    std::vector<Entry> entries;
    const auto flag = [&](std::string_view key, bool Config::* f) {
        if (c.*f != old.*f) entries.push_back({key, c.*f ? "true" : "false"});
    };
    const auto num = [&](std::string_view key, float Config::* f, int digits) {
        if (std::fabs(c.*f - old.*f) > 0.001f) entries.push_back({key, fixed(c.*f, digits)});
    };
    flag("start_manual", &Config::start_manual);
    flag("neutral_gear", &Config::neutral_gear);
    if (std::fabs(c.over_rev_limit - old.over_rev_limit) > 0.001f)
        entries.push_back({"over_rev_limit", c.over_rev_limit <= 0.0f ? "off" : fixed(c.over_rev_limit, 2)});
    flag("idle_creep", &Config::idle_creep);
    num("creep_strength", &Config::creep_strength, 1);
    flag("engine_damage", &Config::engine_damage);
    num("engine_damage_scale", &Config::engine_damage_scale, 1);
    flag("stall_engine", &Config::stall_engine);
    flag("hud", &Config::hud);
    num("hud_size", &Config::hud_size, 0);
    if (c.speed_unit != old.speed_unit) entries.push_back({"speed_unit", c.speed_unit == SpeedUnit::Mph ? "mph" : "kmh"});
    flag("check_updates", &Config::check_updates);
    flag("pause_menu", &Config::pause_menu);

    const std::string_view eol = ini.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    std::string out;
    out.reserve(ini.size() + 256);
    for (std::size_t pos = 0; pos < ini.size();) {
        const std::size_t nl = ini.find('\n', pos);
        const std::size_t end = nl == std::string_view::npos ? ini.size() : nl + 1;
        std::string_view line = ini.substr(pos, end - pos);
        pos = end;
        const auto text_end = line.find_last_not_of("\r\n");
        const std::string_view ending = line.substr(text_end == std::string_view::npos ? 0 : text_end + 1);
        const std::string_view code = line.substr(0, std::min(line.find_first_of(";#"), line.size() - ending.size()));
        const auto eq = code.find('=');
        Entry* found = nullptr;
        if (eq != std::string_view::npos && !trim_view(code).starts_with('[')) {
            const std::string key = lower_ascii(trim_view(code.substr(0, eq)));
            for (Entry& e : entries)
                if (key == e.key) found = &e;
        }
        if (found == nullptr) {
            out.append(line);
            continue;
        }
        // Every line with the key: the last one counts.
        found->seen = true;
        out.append(found->key).append(" = ").append(found->value);
        const std::string_view comment = line.substr(code.size(), line.size() - ending.size() - code.size());
        if (!comment.empty()) out.append(" ").append(comment);
        out.append(ending);
    }
    for (const Entry& e : entries) {
        if (e.seen) continue;
        if (!out.empty() && out.back() != '\n') out.append(eol);
        out.append(e.key).append(" = ").append(e.value).append(eol);
    }
    return out;
}

}  // namespace mt
