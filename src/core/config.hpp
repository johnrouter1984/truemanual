// ManualTransmission.ini → Config. The ini replaces Manual-6's VICTORY_MANUAL_*
// environment variables (D6: docs/decisions/0006-settings-ini.md).
#pragma once

#include <array>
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

// What a session starts in, in the order the switch goes through them. Selector: P, R, N, D.
enum class StartMode : std::uint8_t { Automatic, Selector, Manual };


inline float speed_in(SpeedUnit u, float metres_per_second) {
    return metres_per_second * (u == SpeedUnit::Mph ? 2.2369363f : 3.6f);
}
inline std::string_view speed_unit_name(SpeedUnit u) { return u == SpeedUnit::Mph ? "mph" : "km/h"; }

// The choices of the optional features (core/extras.hpp), from NativeTransmission by 0xAuro.
enum class RevLimiterMode : std::uint8_t { Stock, Soft, Hard };
enum class EngineBrakeMode : std::uint8_t { Off, Normal, Strong };
enum class LaunchMode : std::uint8_t { Off, Classic, Sport, Aggressive };
enum class LaunchTrigger : std::uint8_t { BrakeGas, HandbrakeGas };
enum class HoldGear : std::uint8_t { Off, NoUpshift, LockGear, Redline };
enum class ExhaustDynamics : std::uint8_t { Off, Subtle, Realistic, Loud };
enum class BurnoutMode : std::uint8_t { Off, TwoPedal, LineLock };
enum class ExhaustFlameMode : std::uint8_t { Off, Quickshift, Backfire };
enum class ExhaustSmokeMode : std::uint8_t { Off, FreeRev, UnderLoad };
enum class AssistLevel : std::uint8_t { Off, Sport, Full };
enum class DriftAssistLevel : std::uint8_t { Off, Light, Balanced, Strong };
enum class TriggerFeedbackMode : std::uint8_t { Off, Subtle, Realistic, Strong };
enum class HandsOffSwitch : std::uint8_t { Off, A, RS };
enum class TruckMode : std::uint8_t { Off, Auto, Always };
enum class TempUnit : std::uint8_t { Celsius, Fahrenheit };

// What can be shown beside the gauge, each with a place of its own.
enum class Widget : std::uint8_t { ShiftLight, Pedals, Boost, Fuel, Preview, Sensors, Drift, GForce, Drag };
inline constexpr std::size_t kWidgetCount = 9;

struct Config {
    bool enabled = true;                    // VICTORY_MANUAL=0 → enabled = false
    StartMode start_mode = StartMode::Automatic;  // VICTORY_MANUAL=1: manual
    InputMode input = InputMode::Auto;      // where the shift controls are (not in Manual-6)
    KeyBindings keys;                       // input = keyboard: [ up, ] down, - clutch, = manual/auto
    // input = gamepad: shift_up, shift_down, clutch (hands_off and gauge_toggle work in both modes)
    std::uint32_t shift_up = button::kX;    // VICTORY_MANUAL_KEYS=up,down (Manual-6: B up, X down)
    std::uint32_t shift_down = button::kB;
    std::uint32_t clutch = button::kLB;     // VICTORY_MANUAL_CLUTCH; 0 = none; only with use_clutch
    bool use_clutch = true;                 // false: no clutch at all (clutch and key_clutch do nothing)
    bool clutch_needed = false;             // use_clutch = true, not optional: no shift without it. Never without use_clutch
    // With the clutch button held (truck_range_splitter): low / high range and the splitter; 0 = none.
    std::uint32_t truck_range = button::kUp;
    std::uint32_t truck_split = button::kRight;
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
    bool stall_engine = false;              // manual: too slow for the gear in stalls the engine
    bool idle_creep = true;                 // manual: the car rolls off by itself in 1st, 2nd and R
    float creep_strength = 1.0f;            // how strongly, 0.2 to 2
    bool shift_throttle_cut = true;         // manual: the throttle shuts for a moment on an upshift
    float shift_throttle_cut_ms = 120.0f;   // for how long, 20 to 500
    bool pause_menu = true;                 // the settings page in the game's pause menu
    bool check_updates = true;              // asks GitHub for a newer release when the game starts
    bool warn_outdated_vise = true;         // and for a newer VISE
    bool log = false;                       // VICTORY_MANUAL_LOG=1

    // The optional features, most off as they come. What each does: core/extras.cpp.
    bool real_auto_mode = true;            // the switch goes through PRND too
    bool auto_sport_mode = false;
    bool auto_fast_shifts = false;
    bool auto_temp_manual = false;
    HoldGear auto_hold_gear = HoldGear::Off;
    bool auto_brake_lights = true;
    bool auto_downshift_first = false;
    float clutch_bite = 0.35f;              // 0 = off, else 0.10 to 0.90
    bool rev_retention = true;
    EngineBrakeMode engine_braking = EngineBrakeMode::Off;
    RevLimiterMode rev_limiter = RevLimiterMode::Stock;
    bool auto_clutch_when_armed = true;
    bool auto_switch_weapon_manual = false;
    bool skip_scooters = false;
    LaunchMode launch_control = LaunchMode::Off;
    LaunchTrigger launch_trigger = LaunchTrigger::BrakeGas;
    float launch_rpm_pct = 0.55f;
    bool launch_turbo_spool = true;
    bool line_lock = false;
    AssistLevel tcs_mode = AssistLevel::Off;
    AssistLevel esc_mode = AssistLevel::Off;
    bool power_slide_protection = false;
    DriftAssistLevel drift_assist = DriftAssistLevel::Off;
    TriggerFeedbackMode trigger_grip_feedback = TriggerFeedbackMode::Off;
    bool real_world_tunes = false;
    bool tyre_heat = false;
    bool rear_wheel_steering = false;
    bool realistic_electric = true;         // core/electric.hpp
    float regen_strength = 0.5f;            // 0 = off, up to 1
    TruckMode truck_range_splitter = TruckMode::Off;
    bool jake_brake = false;
    HandsOffSwitch hands_off_mode_switch = HandsOffSwitch::Off;
    bool kb_soft_throttle = false;
    float kb_soft_throttle_cap = 0.45f;
    bool plane_throttle_hold = false;
    float plane_throttle_preset = 0.50f;
    bool free_rev_audio = false;
    float exhaust_volume_boost = 0.0f;      // dB, up to 8
    ExhaustDynamics exhaust_dynamics = ExhaustDynamics::Realistic;
    bool exhaust_on_stock = false;          // false: pops, burble, flames and smoke only in cars with an engine upgrade
    bool exhaust_pops = false;
    float exhaust_pop_min = 1.0f, exhaust_pop_max = 2.0f;
    float exhaust_pop_interval_ms = 110.0f;
    bool exhaust_pop_interval_random = false;
    float exhaust_pop_interval_min_ms = 60.0f, exhaust_pop_interval_max_ms = 160.0f;
    float exhaust_pop_min_rpm_pct = 0.62f;
    float exhaust_pop_chance = 0.80f;
    bool overrun_burble = false;
    float burble_max_pops = 6.0f;
    float burble_intensity = 0.65f;
    float burble_duration_ms = 1200.0f;
    float burble_min_rpm_pct = 0.45f;
    float burble_min_speed_mph = 15.0f;
    ExhaustFlameMode exhaust_flames = ExhaustFlameMode::Off;
    float exhaust_flame_scale = 1.0f;
    float exhaust_flame_interval_ms = 320.0f;
    ExhaustSmokeMode exhaust_smoke = ExhaustSmokeMode::Off;
    bool hud_gear_only = false;
    bool hud_speedometer = true;
    bool hud_passenger_mode = false;
    float hud_widget_scale = 1.0f;
    std::array<float, kWidgetCount> widget_scale{1, 1, 1, 1, 1, 1, 1, 1, 1};  // each one's own, on top of that
    bool hud_shift_light = false;
    bool hud_pedal_bars = false;
    bool hud_boost_gauge = false;
    bool hud_fuel_gauge = false;
    float hud_fuel_warn_pct = 15.0f;
    bool hud_shift_preview = false;
    bool hud_engine_sensors = false;
    TempUnit temp_unit = TempUnit::Celsius;
    bool hud_drift_telemetry = false;
    bool hud_gforce_globe = false;
    bool hud_drag_timers = false;
    // Where each is, its top left in % of the screen; -1 = beside the gauge by itself.
    std::array<float, kWidgetCount> widget_x{-1, -1, -1, -1, -1, -1, -1, -1, -1};
    std::array<float, kWidgetCount> widget_y{-1, -1, -1, -1, -1, -1, -1, -1, -1};
    Widget widget_moved = Widget::ShiftLight;  // the one the settings page moves; not in the ini
};

// Whether the clutch has to be worked by the driver: on, with a button or key that is in use.
// Without one nobody could press it, so then the car works its own clutch.
inline bool clutch_in_use(const Config& c) {
    return c.use_clutch && ((uses_pad(c.input) && c.clutch != 0) || (uses_keys(c.input) && c.keys.clutch != 0));
}

// Whether the gears and the engine start only with it.
inline bool clutch_required(const Config& c) { return c.clutch_needed && clutch_in_use(c); }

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
