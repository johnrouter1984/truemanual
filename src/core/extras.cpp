#include "core/extras.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace mt {
namespace {

using Kind = Extra::Kind;
using Tab = Extra::Tab;
using Words = std::string_view;

template <auto F>
bool& flag_at(Config& c) { return c.*F; }
template <auto F>
float& number_at(Config& c) { return c.*F; }
template <auto F>
int choice_at(const Config& c) { return static_cast<int>(c.*F); }
template <auto F>
void choose(Config& c, int v) {
    using T = std::remove_reference_t<decltype(c.*F)>;
    c.*F = static_cast<T>(v);
}
float& moved_x(Config& c) { return c.widget_x[static_cast<std::size_t>(c.widget_moved)]; }
float& moved_size(Config& c) { return c.widget_scale[static_cast<std::size_t>(c.widget_moved)]; }
float& moved_y(Config& c) { return c.widget_y[static_cast<std::size_t>(c.widget_moved)]; }

using Used = bool (*)(const Config&);

template <auto F>
constexpr Extra flag(Tab tab, Words section, Words key, Words label, Words a, Words b = {}, Used used = nullptr) {
    Extra e{tab, section, Kind::Flag, key, label, a, b};
    e.flag = &flag_at<F>;
    e.used = used;
    return e;
}

struct Range {
    float low, step;
    int slots;
    float shown = 1.0f;
    int digits = 0;
    Words unit{};
    bool off_first = false;
};
constexpr Range percent(float low, float step, int slots) { return {low, step, slots, 100.0f, 0, "%"}; }

template <auto F>
constexpr Extra number(Tab tab, Words section, Words key, Words label, Words a, Words b, Range r, Used used = nullptr) {
    Extra e{tab, section, Kind::Number, key, label, a, b};
    e.number = &number_at<F>;
    e.low = r.low;
    e.step = r.step;
    e.slots = r.slots;
    e.shown = r.shown;
    e.digits = r.digits;
    e.unit = r.unit;
    e.off_first = r.off_first;
    e.used = used;
    return e;
}

template <auto F>
constexpr Extra choice(Tab tab, Words section, Words key, Words label, Words a, Words b, std::span<const Words> words,
                       std::span<const Words> names, Used used = nullptr) {
    Extra e{tab, section, Kind::Choice, key, label, a, b};
    e.get = &choice_at<F>;
    e.set = &choose<F>;
    e.words = words;
    e.names = names;
    e.used = used;
    return e;
}

constexpr Extra place(Words label, Words a, float& (*at)(Config&)) {
    Extra e{Tab::Widgets, {}, Kind::Number, {}, label, a, "Auto puts it beside the gauge. Set both, or it stays there."};
    e.number = at;
    e.low = 0.0f;
    e.step = 0.5f;
    e.slots = 201;
    e.digits = 1;
    e.unit = "%";
    e.off_first = true;
    e.off = -1.0f;
    e.off_word = "Auto";
    return e;
}

constexpr Extra reset(Tab tab, Words a) { return {tab, "RESET", Kind::Reset, {}, "Reset This Page", a, {}}; }

constexpr Words kLimiter[] = {"stock", "soft", "hard"}, kLimiterN[] = {"Stock", "Soft", "Hard Cut"};
constexpr Words kBrake[] = {"off", "normal", "strong"}, kBrakeN[] = {"Off", "Normal", "Strong"};
constexpr Words kLaunch[] = {"off", "classic", "sport", "aggressive"}, kLaunchN[] = {"Off", "Classic", "Sport", "Aggressive"};
constexpr Words kTrigger[] = {"brake_gas", "handbrake_gas"}, kTriggerN[] = {"Brake", "Handbrake"};
constexpr Words kHold[] = {"off", "no_upshift", "lock_gear", "redline"},
                kHoldN[] = {"Off", "No Upshift", "Lock Gear", "To the Redline"};
constexpr Words kSwitch[] = {"off", "a", "rs"}, kSwitchN[] = {"Off", "A", "Right Stick"};
constexpr Words kDrift[] = {"off", "light", "balanced", "strong"}, kDriftN[] = {"Off", "Light", "Balanced", "Strong"};
constexpr Words kFeedback[] = {"off", "subtle", "realistic", "strong"}, kFeedbackN[] = {"Off", "Subtle", "Realistic", "Strong"};
constexpr Words kDynamics[] = {"off", "subtle", "realistic", "loud"}, kDynamicsN[] = {"Off", "Subtle", "Realistic", "Loud"};
constexpr Words kAssist[] = {"off", "sport", "full"}, kAssistN[] = {"Off", "Sport", "Full"};
constexpr Words kTruck[] = {"off", "auto", "always"}, kTruckN[] = {"Off", "Heavy Trucks", "Every Car"};
constexpr Words kFlames[] = {"off", "quickshift", "backfire"}, kFlamesN[] = {"Off", "Small", "Backfire"};
constexpr Words kSmoke[] = {"off", "free_rev", "under_load"}, kSmokeN[] = {"Off", "Free Revs", "Under Load"};
constexpr Words kTemp[] = {"c", "f"}, kTempN[] = {"Celsius", "Fahrenheit"};
constexpr Words kWidgetKeys[] = {"shift_light", "pedals", "boost", "fuel", "preview", "sensors", "drift", "gforce", "drag"};
constexpr Words kWidgetN[] = {"Shift Light", "Pedals", "Boost", "Fuel", "Next Gear", "Engine", "Drift", "G-Force", "Drag Timers"};
static_assert(std::size(kWidgetKeys) == kWidgetCount && std::size(kWidgetN) == kWidgetCount);

constexpr Words kOff = "Default: off.", kOn = "Default: on.";

constexpr auto kExtras = std::to_array<Extra>({
    // ---- DRIVING ----
    flag<&Config::real_auto_mode>(Tab::Driving, "AUTOMATIC", "real_auto_mode", "PRND",
        "A third mode, between automatic and manual: the shift buttons go through P, R, N and D.",
        "The brake only ever brakes and {throttle} drives, in reverse too. Off: only automatic and manual."),
    flag<&Config::auto_sport_mode>(Tab::Driving, {}, "auto_sport_mode", "Sport", "PRND gets an S after D.",
        "In S it shifts fast, holds each gear to the redline and the exhaust is louder.", [](const Config& c) { return c.real_auto_mode; }),
    flag<&Config::auto_fast_shifts>(Tab::Driving, {}, "auto_fast_shifts", "Fast Shifts", "Automatic changes gear at once: up near the redline, down when you floor it.", kOff),
    flag<&Config::auto_temp_manual>(Tab::Driving, {}, "auto_temp_manual", "Shift Yourself for a Moment",
        "In automatic a tap of a shift button holds the gear you pick.",
        "It goes back to automatic after 6 seconds, or when you stop. Not in PRND."),
    choice<&Config::auto_hold_gear>(Tab::Driving, {}, "auto_hold_gear", "Hold Gear off Throttle",
        "Automatic doesn't shift up while {throttle} is let go, as into a corner.", "Lock Gear doesn't shift down either. To the Redline holds it on the throttle too.", kHold, kHoldN),
    flag<&Config::auto_brake_lights>(Tab::Driving, {}, "auto_brake_lights", "Brake Lights at a Stop",
        "In automatic the brake lights stay on while the car stands still.", kOn),
    flag<&Config::auto_downshift_first>(Tab::Driving, "MANUAL", "auto_downshift_first", "Back to 1st at a Stop",
        "The car goes into 1st by itself as you come to a stop.", "Off: it stays in the gear you left it in."),
    number<&Config::clutch_bite>(Tab::Driving, {}, "clutch_bite", "Clutch Bite", "How long the clutch slips as you let it out.",
        "Default 35%. Off: it grips at once. Needs Clutch turned on.", {0.10f, 0.05f, 17, 100.0f, 0, "%", true},
        [](const Config& c) { return clutch_in_use(c); }),
    flag<&Config::rev_retention>(Tab::Driving, {}, "rev_retention", "Hold Revs Between Gears", "The revs fall slowly while you shift.", kOn),
    choice<&Config::engine_braking>(Tab::Driving, {}, "engine_braking", "Engine Braking",
        "The engine slows the car more with {throttle} let go, most at high revs.", "In manual and with PRND.", kBrake, kBrakeN),
    choice<&Config::rev_limiter>(Tab::Driving, {}, "rev_limiter", "Rev Limiter", "Soft holds the revs at the limit. Hard bounces off it.",
        "Stock is the game's own.", kLimiter, kLimiterN),
    flag<&Config::auto_clutch_when_armed>(Tab::Driving, {}, "auto_clutch_when_armed", "Clutch Button While Armed",
        "With a weapon out the clutch button is the game's again.", "The car works its own clutch until you put it away.",
        [](const Config& c) { return clutch_in_use(c); }),
    flag<&Config::auto_switch_weapon_manual>(Tab::Driving, {}, "auto_switch_weapon_manual", "Automatic While Armed",
        "With a weapon out the car goes into automatic.", "Manual comes back once you put it away."),
    flag<&Config::skip_scooters>(Tab::Driving, {}, "skip_scooters", "Scooters Stay Automatic", "Scooters and mopeds are never in manual.", kOff),
    choice<&Config::launch_control>(Tab::Driving, "LAUNCH AND BURNOUT", "launch_control", "Launch Control",
        "Standing in 1st, hold {throttle} with the brake (or handbrake) or the clutch: the revs hold. Let go to launch.",
        "Aggressive gives the power fastest. While it is on, both pedals at a standstill launch: no burnout.", kLaunch, kLaunchN),
    choice<&Config::launch_trigger>(Tab::Driving, {}, "launch_trigger", "Launch With", "What to hold with {throttle}: the brake, or your own press of the handbrake.",
        "With Handbrake both pedals still do a burnout. The clutch works with either.", kTrigger, kTriggerN,
        [](const Config& c) { return c.launch_control != LaunchMode::Off; }),
    number<&Config::launch_rpm_pct>(Tab::Driving, {}, "launch_rpm_pct", "Launch Revs", "Where the revs hold, as a share of the redline.",
        "Default 55%.", percent(0.30f, 0.05f, 12), [](const Config& c) { return c.launch_control != LaunchMode::Off; }),
    flag<&Config::launch_turbo_spool>(Tab::Driving, {}, "launch_turbo_spool", "Turbo Sound at Launch", "The turbo is heard spooling while the revs hold.",
        "Only cars with a turbo.", [](const Config& c) { return c.launch_control != LaunchMode::Off; }),
    flag<&Config::line_lock>(Tab::Driving, {}, "line_lock", "Line Lock", "Locks the front wheels for burnouts, with both pedals pressed.",
        "Off: the brake works on all four wheels."),
    choice<&Config::tcs_mode>(Tab::Driving, "ASSISTS", "tcs_mode", "Traction Control", "Takes some power away when the driven wheels spin.",
        "Sport lets them spin more.", kAssist, kAssistN),
    choice<&Config::esc_mode>(Tab::Driving, {}, "esc_mode", "Stability Control", "Takes power away and brakes one wheel to catch a slide.",
        "Sport lets it slide further. For drifting: off.", kAssist, kAssistN),
    flag<&Config::power_slide_protection>(Tab::Driving, {}, "power_slide_protection", "Slide Protection",
        "In a big slide on the throttle the gear is let go and the power cut, so the car doesn't spin.", kOff),
    choice<&Config::drift_assist>(Tab::Driving, {}, "drift_assist", "Drift Assist", "Eases the power and the steering before a drift turns into a spin.",
        "Steering out of the slide is never touched. Steering on a controller only.", kDrift, kDriftN),
    choice<&Config::trigger_grip_feedback>(Tab::Driving, {}, "trigger_grip_feedback", "Trigger Feedback",
        "The controller's triggers buzz as the tires spin or the brakes lock.", "Needs a controller with motors in its triggers, like an Xbox one.", kFeedback,
        kFeedbackN, [](const Config& c) { return uses_pad(c.input); }),
    flag<&Config::real_world_tunes>(Tab::Driving, "THE CAR", "real_world_tunes", "Real World Tunes",
        "176 cars get the gearing and the power of the real car each is based on.", "Turned off, the car goes back to the game's own."),
    flag<&Config::tyre_heat>(Tab::Driving, {}, "tyre_heat", "Tire Heat", "Tires heat up as they slide and lose up to 15% of their grip.", "They cool down again in a while."),
    flag<&Config::rear_wheel_steering>(Tab::Driving, {}, "rear_wheel_steering", "Rear Wheel Steering", "The rear wheels steer too, in cars whose real ones do.",
        "Ten cars, a Comet, the Neon, Paragon, Jubilee and Toros among them."),
    flag<&Config::realistic_electric>(Tab::Driving, {}, "realistic_electric", "Realistic Electric Cars",
        "Electric cars go into PRND when you get in, and have no manual. No idle creep, clutch or stalling.", "The switch goes between PRND and automatic. Off: they drive like any other car."),
    number<&Config::regen_strength>(Tab::Driving, {}, "regen_strength", "Regen Braking", "How hard an electric car slows down with {throttle} let go.",
        "Default 50%. Only electric cars have it, in PRND.", {0.05f, 0.05f, 20, 100.0f, 0, "%", true}, [](const Config& c) { return c.realistic_electric; }),
    choice<&Config::truck_range_splitter>(Tab::Driving, "TRUCKS", "truck_range_splitter", "Range and Splitter",
        "Low range and half gears for heavy trucks, on two keys (see CONTROLS).", "Low range pulls harder and goes slower.", kTruck, kTruckN),
    flag<&Config::jake_brake>(Tab::Driving, {}, "jake_brake", "Jake Brake", "Heavy trucks brake hard and loud on the engine with {throttle} let go.", kOff),
    choice<&Config::hands_off_mode_switch>(Tab::Driving, "CONTROLS", "hands_off_mode_switch", "Switch with Hands-Off",
        "Hold Hands-Off and press this to go to the next mode.", "Both shift buttons together still do it too.", kSwitch, kSwitchN,
        [](const Config& c) { return uses_pad(c.input) && c.hands_off != 0; }),
    flag<&Config::kb_soft_throttle>(Tab::Driving, {}, "kb_soft_throttle", "Soft Throttle Key", "The throttle key gives only part of the throttle.",
        "Press it twice quickly for all of it. Not in the game's own automatic.", [](const Config& c) { return c.keys.throttle != 0; }),
    number<&Config::kb_soft_throttle_cap>(Tab::Driving, {}, "kb_soft_throttle_cap", "Soft Throttle", "How much throttle the key gives.", "Default 45%.",
        percent(0.20f, 0.05f, 13), [](const Config& c) { return c.kb_soft_throttle; }),
    flag<&Config::plane_throttle_hold>(Tab::Driving, {}, "plane_throttle_hold", "Plane Throttle Hold",
        "In a plane, press what switches manual and automatic to hold the throttle.", "The shift buttons change it by 10%. The brake ends it."),
    number<&Config::plane_throttle_preset>(Tab::Driving, {}, "plane_throttle_preset", "Plane Throttle", "The throttle it starts from.", "Default 50%.",
        percent(0.20f, 0.05f, 14), [](const Config& c) { return c.plane_throttle_hold; }),
    reset(Tab::Driving, "Puts everything on this page back to how it came."),

    // ---- EXHAUST ----
    flag<&Config::free_rev_audio>(Tab::Exhaust, "SOUND", "free_rev_audio", "Free Rev Sound",
        "In neutral or with the clutch held, the engine is heard at the revs it has.", kOff),
    number<&Config::exhaust_volume_boost>(Tab::Exhaust, {}, "exhaust_volume_boost", "Exhaust Volume", "How much louder your exhaust is, and the engine a little.",
        "Default 0.0 dB, the game's own.", {0.0f, 0.5f, 16, 1.0f, 1, " dB"}),
    choice<&Config::exhaust_dynamics>(Tab::Exhaust, {}, "exhaust_dynamics", "Tunnel Echo",
        "Your exhaust's bangs echo in tunnels, garages and between walls.", "Default: realistic.", kDynamics, kDynamicsN),
    flag<&Config::exhaust_on_stock>(Tab::Exhaust, {}, "exhaust_on_stock", "On Stock Cars", "Pops, burble, flames and smoke on every car.",
        "Off: only on cars with an engine upgrade."),
    flag<&Config::exhaust_pops>(Tab::Exhaust, "POPS", "exhaust_pops", "Pops and Bangs", "The exhaust bangs on shifts at high revs and off the limiter.", kOff),
    number<&Config::exhaust_pop_min>(Tab::Exhaust, {}, "exhaust_pop_min", "Fewest Pops", "The least number of pops per shift.", "Default 1.",
        {0.0f, 1.0f, 6}, [](const Config& c) { return c.exhaust_pops; }),
    number<&Config::exhaust_pop_max>(Tab::Exhaust, {}, "exhaust_pop_max", "Most Pops", "The most pops per shift.", "Default 2.",
        {1.0f, 1.0f, 5}, [](const Config& c) { return c.exhaust_pops; }),
    number<&Config::exhaust_pop_interval_ms>(Tab::Exhaust, {}, "exhaust_pop_interval_ms", "Time Between Pops", "How fast they follow each other.",
        "Default 0.11 s.", {50.0f, 10.0f, 25, 0.001f, 2, " s"}, [](const Config& c) { return c.exhaust_pops && !c.exhaust_pop_interval_random; }),
    flag<&Config::exhaust_pop_interval_random>(Tab::Exhaust, {}, "exhaust_pop_interval_random", "Uneven Pops",
        "The time between pops is random, between the two below.", kOff, [](const Config& c) { return c.exhaust_pops; }),
    number<&Config::exhaust_pop_interval_min_ms>(Tab::Exhaust, {}, "exhaust_pop_interval_min_ms", "Shortest Time", "The least time between two pops.",
        "Default 0.06 s.", {50.0f, 10.0f, 25, 0.001f, 2, " s"}, [](const Config& c) { return c.exhaust_pops && c.exhaust_pop_interval_random; }),
    number<&Config::exhaust_pop_interval_max_ms>(Tab::Exhaust, {}, "exhaust_pop_interval_max_ms", "Longest Time", "The most time between two pops.",
        "Default 0.16 s.", {50.0f, 10.0f, 25, 0.001f, 2, " s"}, [](const Config& c) { return c.exhaust_pops && c.exhaust_pop_interval_random; }),
    number<&Config::exhaust_pop_min_rpm_pct>(Tab::Exhaust, {}, "exhaust_pop_min_rpm_pct", "Pops from Revs", "No pops below this share of the redline.",
        "Default 62%.", percent(0.30f, 0.01f, 65), [](const Config& c) { return c.exhaust_pops; }),
    number<&Config::exhaust_pop_chance>(Tab::Exhaust, {}, "exhaust_pop_chance", "Pop Chance", "How often a shift pops.", "Default 80%.",
        percent(0.10f, 0.05f, 18), [](const Config& c) { return c.exhaust_pops; }),
    flag<&Config::overrun_burble>(Tab::Exhaust, "BURBLE", "overrun_burble", "Burble", "The exhaust crackles as you let {throttle} go at high revs.", kOff),
    number<&Config::burble_max_pops>(Tab::Exhaust, {}, "burble_max_pops", "Burble Pops", "The most crackles each time.", "Default 6.",
        {1.0f, 1.0f, 11}, [](const Config& c) { return c.overrun_burble; }),
    number<&Config::burble_intensity>(Tab::Exhaust, {}, "burble_intensity", "Burble Strength", "How loud and dense it is.", "Default 65%.",
        percent(0.10f, 0.05f, 18), [](const Config& c) { return c.overrun_burble || c.exhaust_pops; }),
    number<&Config::burble_duration_ms>(Tab::Exhaust, {}, "burble_duration_ms", "Burble Length", "How long it goes on.", "Default 1.2 s.",
        {200.0f, 100.0f, 28, 0.001f, 1, " s"}, [](const Config& c) { return c.overrun_burble; }),
    number<&Config::burble_min_rpm_pct>(Tab::Exhaust, {}, "burble_min_rpm_pct", "Burble from Revs", "No burble below this share of the redline.",
        "Default 45%.", percent(0.20f, 0.05f, 13), [](const Config& c) { return c.overrun_burble; }),
    number<&Config::burble_min_speed_mph>(Tab::Exhaust, {}, "burble_min_speed_mph", "Burble from Speed", "No burble when slower than this.",
        "Default 15 mph.", {0.0f, 5.0f, 16, 1.0f, 0, " mph"}, [](const Config& c) { return c.overrun_burble; }),
    choice<&Config::exhaust_flames>(Tab::Exhaust, "FLAMES AND SMOKE", "exhaust_flames", "Flames", "Flames from the exhaust with the pops, and on hard shifts.", kOff,
        kFlames, kFlamesN),
    number<&Config::exhaust_flame_scale>(Tab::Exhaust, {}, "exhaust_flame_scale", "Flame Size", "How big they are.", "Default 1.00x.",
        {0.25f, 0.05f, 35, 1.0f, 2, "x"}, [](const Config& c) { return c.exhaust_flames != ExhaustFlameMode::Off; }),
    number<&Config::exhaust_flame_interval_ms>(Tab::Exhaust, {}, "exhaust_flame_interval_ms", "Time Between Flames", "The least time between two.",
        "Default 0.32 s.", {100.0f, 20.0f, 55, 0.001f, 2, " s"}, [](const Config& c) { return c.exhaust_flames != ExhaustFlameMode::Off; }),
    choice<&Config::exhaust_smoke>(Tab::Exhaust, {}, "exhaust_smoke", "Smoke", "Smoke from the exhaust, revving free or under load.", kOff, kSmoke, kSmokeN),
    reset(Tab::Exhaust, "Puts everything on this page back to how it came."),

    // ---- WIDGETS ----
    flag<&Config::hud_gear_only>(Tab::Widgets, "GAUGE", "hud_gear_only", "Gear Only", "The gauge shows the gear and nothing else.", kOff),
    flag<&Config::hud_speedometer>(Tab::Widgets, {}, "hud_speedometer", "Speed", "Show the speed on the gauge.", "Default: on.",
        [](const Config& c) { return !c.hud_gear_only; }),
    flag<&Config::hud_passenger_mode>(Tab::Widgets, {}, "hud_passenger_mode", "Gauge as Passenger", "Show the gauge while someone else drives.", kOff),
    flag<&Config::hud_shift_light>(Tab::Widgets, "WIDGETS", "hud_shift_light", "Shift Light", "Lights that fill up towards the redline.",
        "They also show when launch control is ready."),
    flag<&Config::hud_pedal_bars>(Tab::Widgets, {}, "hud_pedal_bars", "Pedals", "How far the clutch, the brake and the throttle are pressed.", kOff),
    flag<&Config::hud_boost_gauge>(Tab::Widgets, {}, "hud_boost_gauge", "Boost", "The turbo's boost, in cars with one.", kOff),
    flag<&Config::hud_fuel_gauge>(Tab::Widgets, {}, "hud_fuel_gauge", "Fuel", "How full the tank is.", kOff),
    number<&Config::hud_fuel_warn_pct>(Tab::Widgets, {}, "hud_fuel_warn_pct", "Low Fuel From", "Fuel turns red from here down.", "Default 15%.",
        {5.0f, 5.0f, 7, 1.0f, 0, "%"}, [](const Config& c) { return c.hud_fuel_gauge; }),
    flag<&Config::hud_shift_preview>(Tab::Widgets, {}, "hud_shift_preview", "Next Gear Revs", "The revs the next gear up would land at.",
        "And how long the last shift took."),
    flag<&Config::hud_engine_sensors>(Tab::Widgets, {}, "hud_engine_sensors", "Engine Readings", "Coolant, oil and outside temperature, and the battery.", kOff),
    choice<&Config::temp_unit>(Tab::Widgets, {}, "temp_unit", "Temperature Unit", "For the engine readings.", {}, kTemp, kTempN,
        [](const Config& c) { return c.hud_engine_sensors; }),
    flag<&Config::hud_drift_telemetry>(Tab::Widgets, {}, "hud_drift_telemetry", "Drift", "The drift's angle and how long it has lasted.", kOff),
    flag<&Config::hud_gforce_globe>(Tab::Widgets, {}, "hud_gforce_globe", "G-Force", "A dot that moves as the car pulls and turns.", kOff),
    flag<&Config::hud_drag_timers>(Tab::Widgets, {}, "hud_drag_timers", "Drag Timers", "0-60, 0-100 and the quarter mile, and braking from 60 mph.",
        "Stop to start over."),
    number<&Config::hud_widget_scale>(Tab::Widgets, "SIZE AND PLACE", "hud_widget_scale", "Widget Size", "How big the widgets are beside the gauge.",
        "Default 1.00x.", {0.75f, 0.05f, 25, 1.0f, 2, "x"}),
    choice<&Config::widget_moved>(Tab::Widgets, {}, {}, "Widget to Move", "Pick one, then size and place it with the rows below.", {}, kWidgetKeys, kWidgetN),
    []{ Extra e{Tab::Widgets, {}, Kind::Number, {}, "Its Size", "How big this one is, on top of Widget Size.", "Default 1.00x."};
        e.number = &moved_size; e.low = 0.5f; e.step = 0.05f; e.slots = 40; e.digits = 2; e.unit = "x"; e.off = 1.0f; return e; }(),
    place("Across", "Its left edge, in % of the screen.", &moved_x),
    place("Down", "Its top edge, in % of the screen.", &moved_y),
    []{ Extra e = reset(Tab::Widgets, "Puts every widget back beside the gauge."); e.section = {}; e.label = "Reset Places"; return e; }(),
    []{ Extra e = reset(Tab::Widgets, "Puts everything on this page back to how it came."); return e; }(),
});
static_assert(kExtras.size() == kExtraCount);

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string fixed(float v, int digits) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, static_cast<double>(v));
    return buf;
}

std::optional<float> parse(std::string_view v) {
    float out = 0.0f;
    const auto* end = v.data() + v.size();
    const auto [ptr, ec] = std::from_chars(v.data(), end, out);
    if (ec != std::errc{} || ptr != end || !std::isfinite(out)) return std::nullopt;
    return out;
}

// The table only reads through these; the settings stay as they are.
Config& mut(const Config& c) { return const_cast<Config&>(c); }

}  // namespace

std::span<const Extra> extras() { return kExtras; }

int Extra::slot(const Config& c) const {
    const float v = number(mut(c));
    if (off_first && v < low - step * 0.5f) return 0;
    return std::clamp(static_cast<int>(std::lround((v - low) / step)) + (off_first ? 1 : 0), off_first ? 1 : 0, slots);
}

float Extra::value(int s) const {
    if (off_first && s <= 0) return off;
    return low + step * static_cast<float>(s - (off_first ? 1 : 0));
}

std::string Extra::shown_value(const Config& c) const {
    if (kind == Kind::Choice) return std::string(names[static_cast<std::size_t>(get(c))]);
    if (kind != Kind::Number) return {};
    if (off_first && slot(c) == 0) return std::string(off_word);
    return fixed(number(mut(c)) * shown, digits) + std::string(unit);
}

bool Extra::equal(const Config& a, const Config& b) const {
    switch (kind) {
        case Kind::Flag: return flag(mut(a)) == flag(mut(b));
        case Kind::Number: return std::fabs(number(mut(a)) - number(mut(b))) < 0.001f;
        case Kind::Choice: return get(a) == get(b);
        case Kind::Reset: break;
    }
    return true;
}

void Extra::copy(const Config& from, Config& to) const {
    switch (kind) {
        case Kind::Flag: flag(to) = flag(mut(from)); break;
        case Kind::Number: number(to) = number(mut(from)); break;
        case Kind::Choice: set(to, get(from)); break;
        case Kind::Reset: break;
    }
}

std::string Extra::ini_value(const Config& c) const {
    if (kind == Kind::Flag) return flag(mut(c)) ? "true" : "false";
    if (kind == Kind::Choice) return std::string(words[static_cast<std::size_t>(get(c))]);
    if (off_first && slot(c) == 0) return "off";
    return fixed(number(mut(c)), step < 0.99f ? 2 : 0);
}

std::string_view widget_key(Widget w) { return kWidgetKeys[static_cast<std::size_t>(w)]; }

std::optional<bool> read_extra(Config& c, std::string_view key, std::string_view value) {
    if (key.starts_with("hud_") && (key.ends_with("_x") || key.ends_with("_y"))) {
        const auto name = key.substr(4, key.size() - 6);
        for (std::size_t i = 0; i < kWidgetCount; ++i) {
            if (name != kWidgetKeys[i]) continue;
            const auto f = lower(value) == "auto" ? std::optional(-1.0f) : parse(value);
            if (!f || *f > 100.0f || (*f < 0.0f && *f != -1.0f)) return false;
            (key.ends_with("x") ? c.widget_x : c.widget_y)[i] = *f;
            return true;
        }
    }
    if (key.starts_with("hud_") && key.ends_with("_scale")) {
        const auto name = key.substr(4, key.size() - 10);
        for (std::size_t i = 0; i < kWidgetCount; ++i) {
            if (name != kWidgetKeys[i]) continue;
            const auto f = parse(value);
            if (!f || *f < 0.5f || *f > 2.5f) return false;
            c.widget_scale[i] = *f;
            return true;
        }
    }
    const auto e = std::ranges::find_if(kExtras, [&](const Extra& x) { return !x.key.empty() && x.key == key; });
    if (e == kExtras.end()) return std::nullopt;
    std::string v = lower(value);
    if (key == "auto_hold_gear") {  // was on or off once
        if (v == "true" || v == "1" || v == "on" || v == "yes") v = "lock_gear";
        else if (v == "false" || v == "0" || v == "no") v = "off";
    }
    if (key == "hands_off_mode_switch") {  // so was this, for the stick
        if (v == "true" || v == "1" || v == "on" || v == "yes" || v == "r3") v = "rs";
        else if (v == "false" || v == "0" || v == "no") v = "off";
    }
    switch (e->kind) {
        case Kind::Flag:
            if (v == "1" || v == "true" || v == "on" || v == "yes") e->flag(c) = true;
            else if (v == "0" || v == "false" || v == "off" || v == "no") e->flag(c) = false;
            else return false;
            return true;
        case Kind::Choice: {
            const auto at = std::ranges::find(e->words, std::string_view(v));
            if (at == e->words.end()) return false;
            e->set(c, static_cast<int>(at - e->words.begin()));
            return true;
        }
        case Kind::Number: {
            if (e->off_first && v == "off") {
                e->number(c) = e->off;
                return true;
            }
            const auto f = parse(value);
            const float high = e->value(e->slots);
            if (!f || *f < e->low - 0.0001f || *f > high + 0.0001f) return false;
            e->number(c) = std::clamp(*f, e->low, high);
            return true;
        }
        case Kind::Reset: break;
    }
    return std::nullopt;
}

void copy_extras(const Config& from, Config& to) {
    for (const Extra& e : kExtras)
        if (!e.key.empty()) e.copy(from, to);
    to.widget_x = from.widget_x;
    to.widget_y = from.widget_y;
    to.widget_scale = from.widget_scale;
    to.widget_moved = from.widget_moved;
}

}  // namespace mt
