// ManualTransmission.ini → Config. The ini replaces Manual-6's VICTORY_MANUAL_*
// environment variables (D6: docs/decisions/0006-settings-ini.md).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/game_facts.hpp"
#include "core/keyboard.hpp"
#include "core/pad.hpp"

namespace mt {

// The unit road speed is shown in (the gauge and the log). The game gives m/s.
enum class SpeedUnit : std::uint8_t { Kmh, Mph };

inline float speed_in(SpeedUnit u, float metres_per_second) {
    return metres_per_second * (u == SpeedUnit::Mph ? 2.2369363f : 3.6f);
}
inline std::string_view speed_unit_name(SpeedUnit u) { return u == SpeedUnit::Mph ? "mph" : "km/h"; }

struct Config {
    bool enabled = true;                    // VICTORY_MANUAL=0 → enabled = false
    bool start_manual = false;              // VICTORY_MANUAL=1
    InputMode input = InputMode::Auto;      // where the shift controls are (not in Manual-6)
    KeyBindings keys;                       // input = keyboard: [ up, ] down, - clutch, = manual/auto
    // input = gamepad: shift_up, shift_down, clutch (hands_off and gauge_toggle work in both modes)
    std::uint32_t shift_up = button::kX;    // VICTORY_MANUAL_KEYS=up,down (Manual-6: B up, X down)
    std::uint32_t shift_down = button::kB;
    std::uint32_t clutch = button::kLB;     // VICTORY_MANUAL_CLUTCH; 0 = none; only with use_clutch
    bool use_clutch = true;                 // false: no clutch at all (clutch and key_clutch do nothing)
    std::uint32_t hands_off = button::kDown;  // held: all buttons are the game's; 0 = off (not in Manual-6)
    float over_rev_limit = game::kOverRevLimit;  // Manual-6 hard-codes 115%; 0 = never refuse a downshift
    // Manual: reverse is a gear below first, driven with RT; LT only ever brakes.
    // false: stock (LT brakes, then reverses once stopped in first).
    bool reverse_gear = true;
    // Manual: neutral is a gear just below first (R, N, 1, ...): the engine revs free and the car coasts.
    bool neutral_gear = true;
    bool hud = true;                        // on-screen gauge
    float hud_size = 150.0f;                // the gauge's dial in pixels on a 1080p screen (scales with height)
    float hud_x = 18.5f;                    // the gauge's left edge, % of the screen's width (beside the minimap)
    float hud_y = 96.5f;                    // the gauge's bottom edge, % of the screen's height
    std::uint32_t gauge_toggle = button::kB;  // in the hold-hands-off view, in a car: shows/hides the gauge; 0 = off
    float prompt_x = 98.0f;                 // that view's button column: right edge, % of the width
    float prompt_y = 86.4f;                 // the game's CINEMATIC row's centre, % of the height (ours goes above)
    SpeedUnit speed_unit = SpeedUnit::Kmh;  // not in Manual-6
    // From NativeTransmission by 0xAuro (core/realism.hpp).
    bool engine_damage = true;              // manual: redlining and bad downshifts wear the engine
    float engine_damage_scale = 1.0f;       // how much, 0.1 to 5
    float grind_volume = 70.0f;             // the noise of a shift without the clutch, 0 to 100
    bool stall_engine = true;               // manual: too slow for the gear in stalls the engine
    bool idle_creep = true;                 // manual: the car rolls off by itself in 1st, 2nd and R
    float creep_strength = 1.0f;            // how strongly, 0.2 to 2
    bool shift_throttle_cut = true;         // manual: the throttle shuts for a moment on an upshift
    float shift_throttle_cut_ms = 120.0f;   // for how long, 20 to 500
    bool pause_menu = true;                 // the settings page in the game's pause menu
    bool check_updates = true;              // asks GitHub for a newer release when the game starts
    bool warn_outdated_vise = true;         // and for a newer VISE
    bool log = false;                       // VICTORY_MANUAL_LOG=1
};

// Whether the clutch has to be worked by the driver: on, with a button or key that is in use.
// Without one nobody could press it, so then the car works its own clutch.
inline bool clutch_in_use(const Config& c) {
    return c.use_clutch && ((uses_pad(c.input) && c.clutch != 0) || (uses_keys(c.input) && c.keys.clutch != 0));
}

struct ConfigResult {
    Config config;
    std::vector<std::string> warnings;  // one line per ignored key or bad value
};

// Parses ini text: `key = value`, `;`/`#` comments, [sections] ignored,
// keys case-insensitive. Unknown keys and bad values keep the default and
// add a warning; parsing never fails.
ConfigResult parse_config(std::string_view text);

inline constexpr std::wstring_view kIniFileName = L"ManualTransmission.ini";

// Where the ini is, given the full path of the loaded .asi: ManualTransmission.ini
// in the same folder. With VISE's hot reload the .asi runs from a numbered shadow
// copy in plugins\.vise-hot\ (e.g. .vise-hot\ManualTransmission.1.22620.asi), so
// a module in a folder named .vise-hot looks in its parent: the real plugins folder.
std::wstring ini_path_for_module(std::wstring_view module_path);

}  // namespace mt
