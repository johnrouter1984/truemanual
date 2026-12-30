#include "core/pause_menu_logic.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <span>
#include <vector>

namespace mt {
namespace {

constexpr InputMode kInputs[] = {InputMode::Auto, InputMode::Gamepad, InputMode::Keyboard};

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
    static constexpr Slider kLeft{&Config::hud_x, 0.0f, 0.5f, 200, 10, false};               // % of the screen
    static constexpr Slider kBottom{&Config::hud_y, 0.0f, 0.5f, 200, 10, false};
    switch (row) {
        case PauseRow::HudX: return &kLeft;
        case PauseRow::HudY: return &kBottom;
        case PauseRow::OverRevLimit: return &kOverRev;
        case PauseRow::CreepStrength: return &kCreep;
        case PauseRow::EngineDamageScale: return &kWear;
        case PauseRow::HudSize: return &kSize;
        default: return nullptr;
    }
}

// The clutch: 0 off, 1 optional, 2 needed.
int clutch_index(const Config& c) { return !c.use_clutch ? 0 : c.clutch_needed ? 2 : 1; }
void set_clutch(Config& c, int index) {
    c.use_clutch = index > 0;
    c.clutch_needed = index == 2;
}

bool Config::* toggle_of(PauseRow row) {
    switch (row) {
        case PauseRow::NeutralGear: return &Config::neutral_gear;
        case PauseRow::IdleCreep: return &Config::idle_creep;
        case PauseRow::ShiftThrottleCut: return &Config::shift_throttle_cut;
        case PauseRow::WarnVise: return &Config::warn_outdated_vise;
        case PauseRow::EngineDamage: return &Config::engine_damage;
        case PauseRow::StallEngine: return &Config::stall_engine;
        case PauseRow::Gauge: return &Config::hud;
        case PauseRow::CheckUpdates: return &Config::check_updates;
        case PauseRow::PauseMenuEntry: return &Config::pause_menu;
        default: return nullptr;
    }
}

std::uint32_t Config::* pad_of(PauseRow row) {
    switch (row) {
        case PauseRow::PadUp: return &Config::shift_up;
        case PauseRow::PadDown: return &Config::shift_down;
        case PauseRow::PadGauge: return &Config::gauge_toggle;
        case PauseRow::PadHandsOff: return &Config::hands_off;
        case PauseRow::PadClutch: return &Config::clutch;
        case PauseRow::PadRange: return &Config::truck_range;
        case PauseRow::PadSplit: return &Config::truck_split;
        default: return nullptr;
    }
}

std::uint8_t KeyBindings::* key_of(PauseRow row) {
    switch (row) {
        case PauseRow::KeyUp: return &KeyBindings::up;
        case PauseRow::KeyDown: return &KeyBindings::down;
        case PauseRow::KeyToggle: return &KeyBindings::toggle;
        case PauseRow::KeyGauge: return &KeyBindings::gauge;
        case PauseRow::KeyClutch: return &KeyBindings::clutch;
        case PauseRow::KeyThrottle: return &KeyBindings::throttle;
        case PauseRow::KeyBrake: return &KeyBindings::brake;
        case PauseRow::KeyRange: return &KeyBindings::range;
        case PauseRow::KeySplit: return &KeyBindings::split;
        case PauseRow::KeyPark: return &KeyBindings::park;
        default: return nullptr;
    }
}

constexpr PauseRow kPadRows[] = {PauseRow::PadUp, PauseRow::PadDown, PauseRow::PadGauge, PauseRow::PadHandsOff,
                                 PauseRow::PadClutch, PauseRow::PadRange, PauseRow::PadSplit};
constexpr PauseRow kKeyRows[] = {PauseRow::KeyUp, PauseRow::KeyDown, PauseRow::KeyToggle, PauseRow::KeyGauge,
                                 PauseRow::KeyClutch, PauseRow::KeyThrottle, PauseRow::KeyBrake,
                                 PauseRow::KeyRange, PauseRow::KeySplit, PauseRow::KeyPark};

bool is_shift(PauseRow r) {
    return r == PauseRow::PadUp || r == PauseRow::PadDown || r == PauseRow::KeyUp || r == PauseRow::KeyDown;
}

// Whether two rows can't have the same button. The gauge's is pressed with Hands-Off held, when
// the others do nothing.
bool clash(PauseRow a, PauseRow b) {
    if (a == PauseRow::PadGauge) return b == PauseRow::PadHandsOff;
    if (b == PauseRow::PadGauge) return a == PauseRow::PadHandsOff;
    return true;
}

template <typename Get>
bool all_apart(std::span<const PauseRow> rows, Get get) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (get(rows[i]) == 0 && is_shift(rows[i])) return false;
        for (std::size_t j = i + 1; j < rows.size(); ++j)
            if (get(rows[i]) != 0 && get(rows[i]) == get(rows[j]) && clash(rows[i], rows[j])) return false;
    }
    return true;
}

// Puts `to` on `row`; any it can't share it with get what `row` had. Whether one did that is in use.
template <typename T, typename Get, typename Used>
bool swap_in(std::span<const PauseRow> rows, PauseRow row, T to, Get get, Used used) {
    const T before = get(row);
    bool swapped = false;
    for (const PauseRow r : rows) {
        if (r == row || get(r) != to || !clash(r, row)) continue;
        get(r) = before;
        swapped = swapped || used(r);
    }
    get(row) = to;
    return swapped;
}

constexpr std::string_view kSwapped = "It was in use, so the two have swapped places.";
constexpr std::string_view kKeyClutchOnly = "Now only the clutch key works the clutch. To shift without one, turn Clutch off above.";
constexpr std::string_view kRefused = "That one is needed by another control. Change that one first.";

std::string upper(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}

// Puts a setting's row back to how it came. False: the row is no setting, or it is so already.
bool reset_row(Config& c, std::size_t i, bool try_only) {
    static const Config kFresh;
    const auto row = static_cast<PauseRow>(i);
    Config next = c;
    bool changed = false;
    if (const Extra* e = extra_of(i)) {
        changed = !e->equal(c, kFresh);
        e->copy(kFresh, next);
        if (e->key.empty() && e->kind == Extra::Kind::Number) {  // the place or size of the widget picked
            changed = std::fabs(e->number(next) - e->off) > 0.001f;
            e->number(next) = e->off;
        }
    } else if (const Slider* s = slider_of(row)) {
        changed = std::fabs(c.*(s->field) - kFresh.*(s->field)) > 0.001f;
        next.*(s->field) = kFresh.*(s->field);
    } else if (const auto t = toggle_of(row)) {
        changed = c.*t != kFresh.*t;
        next.*t = kFresh.*t;
    } else if (row == PauseRow::Input) {
        changed = c.input != kFresh.input;
        next.input = kFresh.input;
    } else if (row == PauseRow::StartMode) {
        changed = c.start_mode != kFresh.start_mode;
        next.start_mode = kFresh.start_mode;
    } else if (row == PauseRow::UseClutch) {
        changed = clutch_index(c) != clutch_index(kFresh);
        set_clutch(next, clutch_index(kFresh));
    }
    if (changed && !try_only) c = next;
    return changed;
}

}  // namespace

const Extra* extra_of(std::size_t row) {
    return row >= kFirstExtraRow && row < kPauseRowCount ? &extras()[row - kFirstExtraRow] : nullptr;
}

PauseRowMeta pause_row_meta(PauseRow row) {
    if (const Extra* e = extra_of(static_cast<std::size_t>(row))) {
        static const auto kTitles = [] {
            std::vector<std::string> out;
            for (const Extra& x : extras()) out.push_back(upper(x.label));
            return out;
        }();
        return {e->label, kTitles[static_cast<std::size_t>(row) - kFirstExtraRow], e->desc1, e->desc2,
                e->kind == Extra::Kind::Number, e->kind == Extra::Kind::Flag, e->kind == Extra::Kind::Choice, false, false};
    }
    const bool slider = slider_of(row) != nullptr, toggle = toggle_of(row) != nullptr;
    const auto meta = [&](std::string_view label, std::string_view title, std::string_view a, std::string_view b) {
        return PauseRowMeta{label, title, a, b, slider, toggle, row == PauseRow::SpeedUnit || row == PauseRow::Input || row == PauseRow::UseClutch ||
                                row == PauseRow::StartMode,
                            pad_of(row) != nullptr, key_of(row) != nullptr};
    };
    switch (row) {
        case PauseRow::StartMode:
            return meta("Starting Mode", "STARTING MODE", "What you are in when the game starts: automatic, PRND or manual.",
                        "Applies the next time. With PRND off under DRIVING, that one starts in automatic.");
        case PauseRow::NeutralGear:
            return meta("Neutral Gear", "NEUTRAL GEAR", "Neutral between reverse and 1st: the engine revs free.",
                        "Off: down from 1st goes straight to reverse.");
        case PauseRow::OverRevLimit:
            return meta("Downshift Guard", "DOWNSHIFT GUARD", "Refuses a downshift that would rev past this share of the redline.",
                        "Default 1.15x. Adjust with {dpad_lr}. Off refuses none.");
        case PauseRow::IdleCreep:
            return meta("Idle Creep", "IDLE CREEP", "The car rolls off slowly in 1st, 2nd and R with both pedals let go.",
                        "Hold the brake or shift to neutral to stand still.");
        case PauseRow::CreepStrength:
            return meta("Creep Strength", "CREEP STRENGTH", "How strongly the car creeps, with Idle Creep on.",
                        "Default 1.0x. Adjust with {dpad_lr}.");
        case PauseRow::ShiftThrottleCut:
            return meta("Shift Throttle Cut", "SHIFT THROTTLE CUT", "The throttle shuts for a moment on every upshift.",
                        "The revs drop crisply, even with {throttle} held.");
        case PauseRow::WarnVise:
            return meta("Check VISE Version", "CHECK VISE VERSION", "Look on GitHub for a newer VISE when the game starts.",
                        "Only tells you about it: nothing is downloaded.");
        case PauseRow::EngineDamage:
            return meta("Engine Wear", "ENGINE WEAR", "Long redlining, bad downshifts and forcing reverse wear the engine.",
                        "Never below 10% health: it won't blow up. Not in electric cars.");
        case PauseRow::EngineDamageScale:
            return meta("Engine Wear Scale", "ENGINE WEAR SCALE", "How fast the engine wears, with Engine Wear on.",
                        "Default 1.0x. Adjust with {dpad_lr}.");
        case PauseRow::StallEngine:
            return meta("Stalling", "STALLING", "Going too slow for the gear you are in stalls the engine.",
                        "To start it: 1st, N or R and {throttle}. With Clutch on Needed: the clutch and {throttle}.");
        case PauseRow::Gauge:
            return meta("Gauge", "GAUGE", "Show the gear, speed and rev line while you drive.", "");
        case PauseRow::HudSize:
            return meta("Gauge Size", "GAUGE SIZE", "The gauge's size in pixels on a 1080p screen.",
                        "Default 150. Adjust with {dpad_lr}.");
        case PauseRow::HudX:
            return meta("Gauge Across", "GAUGE ACROSS", "Where the gauge's left edge is, in % of the screen.",
                        "Default 18.5%, beside the minimap. Adjust with {dpad_lr}.");
        case PauseRow::HudY:
            return meta("Gauge Down", "GAUGE DOWN", "Where the gauge's bottom edge is, in % of the screen from the top.",
                        "Default 96.5%. Adjust with {dpad_lr}.");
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
                        "Starting Mode, Speed Unit and the controls stay as you have them.");
        case PauseRow::Input:
            return meta("Shift With", "SHIFT WITH", "Whether the controller, the keyboard or both shift gears.",
                        "Choose with {dpad_lr}. What isn't in use is greyed out below.");
        case PauseRow::UseClutch:
            return meta("Clutch", "CLUTCH", "Optional: it works when you hold it, but you can shift without it.",
                        "Needed: like a real manual, no shift goes in without it. Off: the button does its normal job.");
        case PauseRow::ResetControls:
            return meta("Reset Controls", "RESET CONTROLS", "Puts every button and key here back to how it came.", "");
        case PauseRow::PadUp:
            return meta("Shift Up", "SHIFT UP", "Tap to shift up. Hold for the button's normal job.",
                        "Press both together to go through automatic, PRND and manual.");
        case PauseRow::PadDown:
            return meta("Shift Down", "SHIFT DOWN", "Tap to shift down. Hold for the button's normal job.",
                        "Press both together to go through automatic, PRND and manual.");
        case PauseRow::PadGauge:
            return meta("Show / Hide Gauge", "SHOW / HIDE GAUGE", "In a car, hold Hands-Off and press this.", "");
        case PauseRow::PadHandsOff:
            return meta("Hands-Off (Hold)", "HANDS-OFF", "While you hold it, every button does its normal job in the game.",
                        "");
        case PauseRow::PadClutch:
            return meta("Clutch (Hold)", "CLUTCH BUTTON", "Hold it to shift and to stop, and to start the engine.", "Needs Clutch turned on above.");
        case PauseRow::PadRange:
            return meta("Truck Range", "TRUCK RANGE", "Hold the clutch and press this to switch between low and high range.",
                        "Needs Clutch on and Range and Splitter, under DRIVING.");
        case PauseRow::PadSplit:
            return meta("Truck Splitter", "TRUCK SPLITTER", "Hold the clutch and press this to switch the half gear on or off.",
                        "Needs Clutch on and Range and Splitter, under DRIVING.");
        case PauseRow::KeyUp: return meta("Shift Up", "SHIFT UP", "Press to shift up.", "");
        case PauseRow::KeyDown: return meta("Shift Down", "SHIFT DOWN", "Press to shift down.", "");
        case PauseRow::KeyToggle:
            return meta("Manual / Automatic", "MANUAL / AUTOMATIC", "Press in a car to go through automatic, PRND and manual.", "");
        case PauseRow::KeyGauge: return meta("Show / Hide Gauge", "SHOW / HIDE GAUGE", "Press in a car.", "");
        case PauseRow::KeyClutch:
            return meta("Clutch (Hold)", "CLUTCH KEY", "Hold it to shift and to stop, and to start the engine.", "Needs Clutch turned on above.");
        case PauseRow::KeyThrottle:
            return meta("Throttle", "THROTTLE KEY", "The key you drive with. In reverse it backs the car up.",
                        "Set it to the key the game uses. This doesn't change the game's own key.");
        case PauseRow::KeyBrake:
            return meta("Brake", "BRAKE KEY", "The key you brake with. In manual it only ever brakes.",
                        "Set it to the key the game uses. This doesn't change the game's own key.");
        case PauseRow::KeyRange:
            return meta("Truck Range", "TRUCK RANGE", "Switches a heavy truck between low and high range.", "Needs Range and Splitter, under DRIVING.");
        case PauseRow::KeySplit:
            return meta("Truck Splitter", "TRUCK SPLITTER", "Switches a heavy truck's half gear.", "Needs Range and Splitter, under DRIVING.");
        case PauseRow::KeyPark:
            return meta("Park", "PARK", "With PRND: puts the selector in P, or from P in D.", "Needs PRND, under DRIVING.");
        case PauseRow::FirstExtra: break;
    }
    return {};
}

const std::string_view kPauseTabNames[kPauseTabCount] = {"SETTINGS", "CONTROLS", "DRIVING", "EXHAUST", "WIDGETS"};

std::string_view pause_heading(std::size_t i) {
    if (const Extra* e = extra_of(i)) return e->section;
    switch (static_cast<PauseRow>(i)) {
        case PauseRow::StartMode: return "GEARBOX";
        case PauseRow::IdleCreep: return "REALISM";
        case PauseRow::Gauge: return "GAUGE";
        case PauseRow::CheckUpdates: return "MOD";
        case PauseRow::Input: return "GENERAL";
        case PauseRow::PadUp: return "CONTROLLER";
        case PauseRow::KeyUp: return "KEYBOARD";
        default: return {};
    }
}

std::optional<SliderScale> pause_slider(std::size_t i) {
    if (const Extra* e = extra_of(i)) {
        if (e->kind != Extra::Kind::Number) return std::nullopt;
        return SliderScale{e->low, e->step, e->slots, e->off_first, e->shown, e->digits, e->unit};
    }
    const auto row = static_cast<PauseRow>(i);
    const Slider* s = slider_of(row);
    if (s == nullptr) return std::nullopt;
    const bool place = row == PauseRow::HudX || row == PauseRow::HudY;
    const int digits = row == PauseRow::OverRevLimit ? 2 : row == PauseRow::HudSize ? 0 : 1;
    return SliderScale{s->low, s->step, s->slots, s->off_first, 1.0f, digits, place ? "%" : row == PauseRow::HudSize ? "" : "x"};
}

void PauseMenuState::load_from(const Config& c) { values = c; }

void PauseMenuState::apply_to(Config& c) const {
    for (std::size_t i = 0; i < kPauseRowCount; ++i) {
        const auto row = static_cast<PauseRow>(i);
        if (const Slider* s = slider_of(row)) c.*(s->field) = values.*(s->field);
        if (const auto t = toggle_of(row)) c.*t = values.*t;
        if (const auto b = pad_of(row)) c.*b = values.*b;
        if (const auto k = key_of(row)) c.keys.*k = values.keys.*k;
    }
    c.start_mode = values.start_mode;
    c.speed_unit = values.speed_unit;
    c.input = values.input;
    set_clutch(c, clutch_index(values));
    copy_extras(values, c);
}

void PauseMenuState::open_with(const Config& c) {
    load_from(c);
    open = true;
    selected = 0;
    capturing = false;
    notice = {};
    dirty = false;
    close_requested = false;
}

void PauseMenuState::close() {
    open = false;
    capturing = false;
    close_requested = false;
}

void PauseMenuState::apply(PauseAction action) {
    if (!open || capturing) return;
    const auto row = static_cast<PauseRow>(selected);
    switch (action.kind) {
        case PauseActionKind::Up:
        case PauseActionKind::Down: {
            const auto [low, end] = pause_tab_rows(pause_tab_of(selected));
            const std::size_t n = end - low;
            select(low + (selected - low + (action.kind == PauseActionKind::Up ? n - 1 : 1)) % n);
            return;
        }
        case PauseActionKind::TabLeft:
        case PauseActionKind::TabRight:
            select_tab((pause_tab_of(selected) + (action.kind == PauseActionKind::TabRight ? 1 : kPauseTabCount - 1)) % kPauseTabCount);
            return;
        case PauseActionKind::Clear:
            if (!can_clear(selected)) return;
            if (reset_row(values, selected, false)) {
                dirty = true;
                return;
            }
            if (const auto b = pad_of(row)) values.*b = 0;
            if (const auto k = key_of(row)) values.keys.*k = 0;
            notice = row == PauseRow::PadClutch && values.use_clutch && uses_keys(values.input) && values.keys.clutch != 0
                         ? kKeyClutchOnly
                         : std::string_view{};
            dirty = true;
            return;
        case PauseActionKind::Back: close_requested = true; return;
        case PauseActionKind::Accept:
            if (const Extra* e = extra_of(selected); e != nullptr && e->kind == Extra::Kind::Reset) {
                const Config fresh;
                const bool places = e->label == "Reset Places";
                for (const Extra& x : extras())
                    if (!places && x.tab == e->tab && !x.key.empty()) x.copy(fresh, values);
                if (e->tab == Extra::Tab::Widgets) {
                    values.widget_x = fresh.widget_x;
                    values.widget_y = fresh.widget_y;
                    if (!places) values.widget_scale = fresh.widget_scale;
                }
                dirty = true;
            } else if (e != nullptr) {
                if (e->kind != Extra::Kind::Number) apply({PauseActionKind::Right, false});
            } else if (row == PauseRow::ResetDefaults) {
                Config fresh;
                fresh.start_mode = values.start_mode;
                fresh.speed_unit = values.speed_unit;
                for (const PauseRow r : kPadRows) fresh.*pad_of(r) = values.*pad_of(r);
                fresh.keys = values.keys;
                fresh.input = values.input;
                set_clutch(fresh, clutch_index(values));
                copy_extras(values, fresh);  // their tabs have resets of their own
                PauseMenuState d;
                d.values = fresh;
                d.apply_to(values);
                dirty = true;
            } else if (row == PauseRow::ResetControls) {
                const Config fresh;
                for (const PauseRow r : kPadRows) values.*pad_of(r) = fresh.*pad_of(r);
                values.keys = fresh.keys;
                values.input = fresh.input;
                set_clutch(values, clutch_index(fresh));
                dirty = true;
            } else if (pad_of(row) != nullptr || key_of(row) != nullptr) {
                capturing = true;
                notice = {};
            } else if (slider_of(row) == nullptr) {
                apply({PauseActionKind::Right, false});
            }
            return;
        case PauseActionKind::Left:
        case PauseActionKind::Right: break;
    }
    const int dir = action.kind == PauseActionKind::Right ? 1 : -1;
    if (const Extra* e = extra_of(selected)) {
        if (e->kind == Extra::Kind::Flag) {
            e->flag(values) = !e->flag(values);
        } else if (e->kind == Extra::Kind::Choice) {
            const int n = static_cast<int>(e->names.size());
            e->set(values, (e->get(values) + dir + n) % n);
        } else if (e->kind == Extra::Kind::Number) {
            const int now = e->slot(values);
            const int next = std::clamp(now + dir * (action.fast ? std::max(2, e->slots / 8) : 1), 0, e->slots);
            if (next == now) return;
            e->number(values) = e->value(next);
        } else {
            return;
        }
    } else if (const Slider* s = slider_of(row)) {
        const int now = s->slot(values);
        const int next = std::clamp(now + dir * (action.fast ? s->fast : 1), 0, s->slots);
        if (next == now) return;
        values.*(s->field) = s->value(next);
    } else if (const auto t = toggle_of(row)) {
        values.*t = !(values.*t);
    } else if (row == PauseRow::SpeedUnit) {
        values.speed_unit = values.speed_unit == SpeedUnit::Mph ? SpeedUnit::Kmh : SpeedUnit::Mph;
    } else if (row == PauseRow::Input) {
        const auto [index, count] = selector_position(selected);
        values.input = kInputs[(index - 1 + count + static_cast<std::size_t>(dir + 1) - 1) % count];
    } else if (row == PauseRow::StartMode) {
        values.start_mode = static_cast<StartMode>((static_cast<int>(values.start_mode) + dir + 3) % 3);
    } else if (row == PauseRow::UseClutch) {
        set_clutch(values, (clutch_index(values) + dir + 3) % 3);
    } else {
        return;
    }
    dirty = true;
}

void PauseMenuState::select(std::size_t row) {
    if (row != selected) notice = {};
    selected = row;
}

void PauseMenuState::select_tab(std::size_t tab) {
    if (tab < kPauseTabCount && tab != pause_tab_of(selected)) select(pause_tab_rows(tab).first);
}

void PauseMenuState::cancel_capture() {
    capturing = false;
    notice = {};
}

void PauseMenuState::bind_pad(std::uint32_t to) {
    const auto row = static_cast<PauseRow>(selected);
    if (!capturing || pad_of(row) == nullptr) return;
    cancel_capture();
    if (values.*pad_of(row) == to) return;
    Config next = values;
    const auto get = [&next](PauseRow r) -> std::uint32_t& { return next.*pad_of(r); };
    const auto used = [this](PauseRow r) { return in_use(static_cast<std::size_t>(r)); };
    const bool swapped = swap_in(std::span<const PauseRow>(kPadRows), row, to, get, used);
    // Pressed together they switch manual and automatic, and L3 + R3 is the special ability.
    if ((next.shift_up | next.shift_down) == (button::kLS | button::kRS)) {
        notice = "Left stick and right stick can't be the two shift buttons: pressed together they can crash the game.";
        return;
    }
    if (!all_apart(kPadRows, get)) {
        notice = kRefused;
        return;
    }
    if (swapped) notice = kSwapped;
    values = next;
    dirty = true;
}

void PauseMenuState::bind_key(std::uint8_t to) {
    const auto row = static_cast<PauseRow>(selected);
    if (!capturing || key_of(row) == nullptr) return;
    cancel_capture();
    if (values.keys.*key_of(row) == to) return;
    KeyBindings next = values.keys;
    const auto get = [&next](PauseRow r) -> std::uint8_t& { return next.*key_of(r); };
    const auto used = [this](PauseRow r) { return in_use(static_cast<std::size_t>(r)); };
    const bool swapped = swap_in(std::span<const PauseRow>(kKeyRows), row, to, get, used);
    if (!all_apart(kKeyRows, get)) {
        notice = kRefused;
        return;
    }
    if (swapped) notice = kSwapped;
    values.keys = next;
    dirty = true;
}

void PauseMenuState::restore(std::size_t i) {
    static const Config kFresh;
    const auto row = static_cast<PauseRow>(i);
    if (const auto b = pad_of(row)) values.*b = kFresh.*b;
    else if (const auto k = key_of(row)) values.keys.*k = kFresh.keys.*k;
    else if (row == PauseRow::SpeedUnit) values.speed_unit = kFresh.speed_unit;
    else reset_row(values, i, false);
    dirty = true;
}

std::uint32_t PauseMenuState::pad_bind(std::size_t i) const {
    const auto b = pad_of(static_cast<PauseRow>(i));
    return b == nullptr ? 0 : values.*b;
}

std::uint8_t PauseMenuState::key_bind(std::size_t i) const {
    const auto k = key_of(static_cast<PauseRow>(i));
    return k == nullptr ? std::uint8_t{0} : values.keys.*k;
}

bool PauseMenuState::can_clear(std::size_t i) const {
    if (Config c = values; reset_row(c, i, true)) return true;
    return !is_shift(static_cast<PauseRow>(i)) && (pad_bind(i) != 0 || key_bind(i) != 0);
}

bool PauseMenuState::in_use(std::size_t i) const {
    const auto row = static_cast<PauseRow>(i);
    if (const Extra* e = extra_of(i)) return e->used == nullptr || e->used(values);
    if (row == PauseRow::KeyRange || row == PauseRow::KeySplit) return values.truck_range_splitter != TruckMode::Off;
    if (row == PauseRow::KeyPark) return values.real_auto_mode && uses_keys(values.input);
    if (row == PauseRow::PadRange || row == PauseRow::PadSplit)
        return values.truck_range_splitter != TruckMode::Off && uses_pad(values.input) && values.use_clutch && values.clutch != 0;
    if ((row == PauseRow::PadClutch || row == PauseRow::KeyClutch) && !values.use_clutch) return false;
    if (row == PauseRow::KeyThrottle || row == PauseRow::KeyBrake) return true;  // driven with, whatever shifts
    if (row == PauseRow::PadHandsOff) return true;  // the game's own view with the gauge's hint
    return pad_of(row) != nullptr ? uses_pad(values.input) : key_of(row) == nullptr || uses_keys(values.input);
}

int PauseMenuState::slider_slot(std::size_t i) const {
    if (const Extra* e = extra_of(i)) return e->kind == Extra::Kind::Number ? e->slot(values) : 0;
    const Slider* s = slider_of(static_cast<PauseRow>(i));
    return s == nullptr ? 0 : s->slot(values);
}

void PauseMenuState::set_slider_slot(std::size_t i, int slot) {
    const auto scale = pause_slider(i);
    if (!scale) return;
    slot = std::clamp(slot, 0, scale->slots);
    if (slot == slider_slot(i)) return;
    if (const Extra* e = extra_of(i)) {
        e->number(values) = e->value(slot);
    } else {
        const Slider* s = slider_of(static_cast<PauseRow>(i));
        values.*(s->field) = s->value(slot);
    }
    dirty = true;
}

float PauseMenuState::slider_fraction(std::size_t i) const {
    const auto s = pause_slider(i);
    return s ? static_cast<float>(slider_slot(i)) / static_cast<float>(s->slots) : 0.0f;
}

void PauseMenuState::set_slider_fraction(std::size_t i, float f) {
    if (const auto s = pause_slider(i))
        set_slider_slot(i, static_cast<int>(std::lround(std::clamp(f, 0.0f, 1.0f) * static_cast<float>(s->slots))));
}

bool PauseMenuState::toggle_value(std::size_t i) const {
    if (const Extra* e = extra_of(i)) {
        Config c = values;
        return e->kind == Extra::Kind::Flag && e->flag(c);
    }
    const auto t = toggle_of(static_cast<PauseRow>(i));
    return t != nullptr && values.*t;
}

std::pair<std::size_t, std::size_t> PauseMenuState::selector_position(std::size_t i) const {
    if (const Extra* e = extra_of(i)) {
        if (e->kind != Extra::Kind::Choice) return {1u, 1u};
        return {static_cast<std::size_t>(e->get(values)) + 1u, e->names.size()};
    }
    if (static_cast<PauseRow>(i) == PauseRow::Input) {
        const auto at = std::find(std::begin(kInputs), std::end(kInputs), values.input);
        return {static_cast<std::size_t>(at - std::begin(kInputs)) + 1u, std::size(kInputs)};
    }
    if (static_cast<PauseRow>(i) == PauseRow::StartMode) return {static_cast<std::size_t>(values.start_mode) + 1u, 3u};
    if (static_cast<PauseRow>(i) == PauseRow::UseClutch) return {static_cast<std::size_t>(clutch_index(values)) + 1u, 3u};
    if (static_cast<PauseRow>(i) != PauseRow::SpeedUnit) return {1u, 1u};
    return {values.speed_unit == SpeedUnit::Mph ? 1u : 2u, 2u};
}

std::string PauseMenuState::value_label(std::size_t i, bool is_gamepad) const {
    const auto row = static_cast<PauseRow>(i);
    if (const Extra* e = extra_of(i)) {
        if (e->kind == Extra::Kind::Flag) return toggle_value(i) ? "On" : "Off";
        return e->kind == Extra::Kind::Reset ? (is_gamepad ? "Press A" : "Enter / Click") : e->shown_value(values);
    }
    if (toggle_of(row) != nullptr) return toggle_value(i) ? "On" : "Off";
    switch (row) {
        case PauseRow::OverRevLimit: return values.over_rev_limit <= 0.0f ? "Off" : fixed(values.over_rev_limit, 2) + "x";
        case PauseRow::CreepStrength: return fixed(values.creep_strength, 1) + "x";
        case PauseRow::EngineDamageScale: return fixed(values.engine_damage_scale, 1) + "x";
        case PauseRow::HudSize: return fixed(values.hud_size, 0);
        case PauseRow::HudX: return fixed(values.hud_x, 1) + "%";
        case PauseRow::HudY: return fixed(values.hud_y, 1) + "%";
        case PauseRow::SpeedUnit: return values.speed_unit == SpeedUnit::Mph ? "MPH" : "KM/H";
        case PauseRow::StartMode:
            return values.start_mode == StartMode::Manual ? "Manual" : values.start_mode == StartMode::Selector ? "PRND" : "Automatic";
        case PauseRow::UseClutch: return !values.use_clutch ? "Off" : values.clutch_needed ? "Needed" : "Optional";
        case PauseRow::Input:
            return values.input == InputMode::Auto ? "Both" : values.input == InputMode::Gamepad ? "Controller" : "Keyboard";
        default: return is_gamepad ? "Press A" : "Enter / Click";
    }
}

namespace {

// `every_bind`: write all the buttons and keys, changed or not.
std::string updated_ini(std::string_view ini, const PauseMenuState& st, bool every_bind) {
    struct Entry {
        std::string key;
        std::string value;
        bool seen = false;
    };
    const Config& c = st.values;
    // What the file says already is left exactly as it is written.
    const ConfigResult parsed = parse_config(ini);
    const Config& old = parsed.config;
    std::vector<Entry> entries;
    const auto flag = [&](std::string_view key, bool Config::* f) {
        if (c.*f != old.*f) entries.push_back({std::string(key), c.*f ? "true" : "false"});
    };
    const auto num = [&](std::string_view key, float Config::* f, int digits) {
        if (std::fabs(c.*f - old.*f) > 0.001f) entries.push_back({std::string(key), fixed(c.*f, digits)});
    };
    if (c.start_mode != old.start_mode)
        entries.push_back({"start_mode", c.start_mode == StartMode::Manual ? "manual" : c.start_mode == StartMode::Selector ? "prnd" : "automatic"});
    flag("neutral_gear", &Config::neutral_gear);
    if (std::fabs(c.over_rev_limit - old.over_rev_limit) > 0.001f)
        entries.push_back({"over_rev_limit", c.over_rev_limit <= 0.0f ? "off" : fixed(c.over_rev_limit, 2)});
    flag("idle_creep", &Config::idle_creep);
    num("creep_strength", &Config::creep_strength, 1);
    flag("shift_throttle_cut", &Config::shift_throttle_cut);
    flag("engine_damage", &Config::engine_damage);
    num("engine_damage_scale", &Config::engine_damage_scale, 1);
    flag("stall_engine", &Config::stall_engine);
    flag("hud", &Config::hud);
    num("hud_size", &Config::hud_size, 0);
    num("hud_x", &Config::hud_x, 1);
    num("hud_y", &Config::hud_y, 1);
    if (c.speed_unit != old.speed_unit) entries.push_back({"speed_unit", c.speed_unit == SpeedUnit::Mph ? "mph" : "kmh"});
    flag("check_updates", &Config::check_updates);
    flag("warn_outdated_vise", &Config::warn_outdated_vise);
    flag("pause_menu", &Config::pause_menu);
    if (clutch_index(c) != clutch_index(old)) entries.push_back({"use_clutch", !c.use_clutch ? "false" : c.clutch_needed ? "true" : "optional"});
    if (c.input != old.input)
        entries.push_back({"input", c.input == InputMode::Auto ? "auto" : c.input == InputMode::Gamepad ? "gamepad" : "keyboard"});
    for (const Extra& e : extras())
        if (!e.key.empty() && !e.equal(c, old)) entries.push_back({std::string(e.key), e.ini_value(c)});
    for (std::size_t i = 0; i < kWidgetCount; ++i) {
        const std::string key = "hud_" + std::string(widget_key(static_cast<Widget>(i)));
        const auto put = [&](const char* axis, float now, float before) {
            if (std::fabs(now - before) > 0.001f) entries.push_back({key + axis, now < 0.0f ? "-1" : fixed(now, 1)});
        };
        put("_x", c.widget_x[i], old.widget_x[i]);
        put("_y", c.widget_y[i], old.widget_y[i]);
        if (std::fabs(c.widget_scale[i] - old.widget_scale[i]) > 0.001f) entries.push_back({key + "_scale", fixed(c.widget_scale[i], 2)});
    }
    // Buttons that clash in the file are read as others: once one changes, write them all.
    constexpr std::string_view kPadKeys[] = {"shift_up", "shift_down", "gauge_toggle", "hands_off", "clutch",
                                           "pad_truck_range", "pad_truck_split"};
    constexpr std::string_view kKeyKeys[] = {"key_up", "key_down", "key_toggle", "key_gauge", "key_clutch",
                                           "key_throttle", "key_brake", "key_truck_range", "key_truck_split", "key_park"};
    bool pads = every_bind, keys = every_bind;
    for (const PauseRow r : kPadRows) pads = pads || c.*pad_of(r) != old.*pad_of(r);
    for (const PauseRow r : kKeyRows) keys = keys || c.keys.*key_of(r) != old.keys.*key_of(r);
    const bool all = every_bind || !parsed.warnings.empty();
    for (std::size_t i = 0; i < std::size(kPadRows); ++i) {
        const auto b = pad_of(kPadRows[i]);
        if (pads && (all || c.*b != old.*b)) entries.push_back({std::string(kPadKeys[i]), c.*b == 0 ? "off" : std::string(button_name(c.*b))});
    }
    for (std::size_t i = 0; i < std::size(kKeyRows); ++i) {
        const auto k = key_of(kKeyRows[i]);
        if (keys && (all || c.keys.*k != old.keys.*k)) entries.push_back({std::string(kKeyKeys[i]), c.keys.*k == 0 ? "off" : key_name(c.keys.*k)});
    }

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

// Whether the buttons and keys are the same. The clutch's don't matter while it is off.
bool same_binds(const Config& a, const Config& b) {
    for (const PauseRow r : kPadRows)
        if (a.*pad_of(r) != b.*pad_of(r) && (r != PauseRow::PadClutch || a.use_clutch)) return false;
    for (const PauseRow r : kKeyRows)
        if (a.keys.*key_of(r) != b.keys.*key_of(r) && (r != PauseRow::KeyClutch || a.use_clutch)) return false;
    return true;
}

}  // namespace

std::string update_ini_from_pause_state(std::string_view ini, const PauseMenuState& st) {
    std::string out = updated_ini(ini, st, false);
    // Which buttons clash in the file depends on use_clutch: with that changed it may read as others.
    if (!same_binds(st.values, parse_config(out).config)) out = updated_ini(ini, st, true);
    return out;
}

}  // namespace mt
