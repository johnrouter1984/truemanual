// State shared between the plugin's threads: the input thread (the runner's
// SDL thread), the physics thread(s) running the gearbox update, and the
// script tick. Atomics only: no locks anywhere, and nothing here blocks.
// What "driving" and "in a car" mean, as pure functions so they are tested.
#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>

#include "core/config.hpp"
#include "core/triggers.hpp"

namespace mt {

// The game's word on whether the player sits at the wheel of a vehicle (spike S4), or
// unknown while the probe has no answer (natives not live, a call failed).
enum class InVehicle : std::int8_t { Unknown = -1, No = 0, Yes = 1 };

// Who the game says is in the driver's seat; Unknown when a call failed.
enum class Driver : std::int8_t { Unknown, Player, NotPlayer };

// The vehicle probe's answer: seated and not on foot, and nobody else driving. Getting
// in or out, both read false: that counts as not in a vehicle. So does a passenger (or
// someone in a truck's bed): the car isn't theirs to shift, and there is no gauge.
inline InVehicle in_vehicle_from(bool sitting, bool on_foot, Driver driver = Driver::Unknown) {
    return sitting && !on_foot && driver != Driver::NotPlayer ? InVehicle::Yes : InVehicle::No;
}

// The probe's answer, steadied: out of the car only once it has said so for 300 ms, so a
// single odd answer doesn't let the car go (gauge, gears, triggers). One thread.
class SeatWatch {
public:
    InVehicle update(InVehicle now_in, std::uint64_t now_ms) {
        if (now_in == InVehicle::Yes) yes_ms_ = now_ms;
        else if (out_ == InVehicle::Yes && now_ms - yes_ms_ < 300) return out_;
        return out_ = now_in;
    }

private:
    InVehicle out_ = InVehicle::Unknown;
    std::uint64_t yes_ms_ = 0;
};

// On once it has been so for `ms`, off at once. One thread.
class Steady {
public:
    bool update(bool on, std::uint64_t now_ms, std::uint64_t ms) {
        if (!on) since_ = 0;
        else if (since_ == 0) since_ = now_ms;
        return on && now_ms - since_ >= ms;
    }

private:
    std::uint64_t since_ = 0;
};

// Whether the game has loaded: no loading screen, and the picture not faded out, for a while. Until then the mod
// leaves the game alone. Later loading screens stop it again. One thread.
class GameLoaded {
public:
    bool update(bool loading, bool faded, std::uint64_t now_ms) {
        if (loading) {
            loaded_ = false;
            clear_since_ = lit_since_ = 0;
            return false;
        }
        if (loaded_) return true;
        if (clear_since_ == 0) clear_since_ = now_ms;
        if (faded) lit_since_ = 0;
        else if (lit_since_ == 0) lit_since_ = now_ms;
        const bool lit = lit_since_ != 0 && now_ms - lit_since_ >= (once_ ? kAgainMs : kFirstMs);
        // The fade alone doesn't keep it waiting for ever.
        loaded_ = lit || now_ms - clear_since_ >= kFadedMs;
        once_ = once_ || loaded_;
        return loaded_;
    }

    static constexpr std::uint64_t kFirstMs = 1500, kAgainMs = 500, kFadedMs = 20000;

private:
    bool loaded_ = false, once_ = false;
    std::uint64_t clear_since_ = 0, lit_since_ = 0;
};

// Whether something stamped `at` (0: never) happened less than `within` ms ago. Another
// thread may have stamped it just after `now` was taken: that counts as now.
inline bool recent(std::uint64_t at, std::uint64_t now, std::uint64_t within) {
    return at != 0 && (at > now ? at - now < 100 : now - at < within);
}

// A player gearbox not updated for this long no longer counts as driving.
// Past the game's stutters: they reach a third of a second, and hid the gauge.
inline constexpr std::uint64_t kPlayerFreshMs = 600;

// Whether the player drives a car with a gearbox right now: the game does
// not say they're out of a vehicle, and their gearbox was found and updated
// recently. (Manual-6's driving().)
inline bool is_driving(InVehicle in, std::uint64_t player, std::uint64_t player_seen_ms, std::uint64_t now_ms) {
    return in != InVehicle::No && player != 0 && recent(player_seen_ms, now_ms, kPlayerFreshMs);
}

// Whether the gauge shows: while driving, and not while the game shows a
// loading screen, plays a cutscene or has faded the screen out (spike S5: the player is seated
// and the car updating before the loading screen goes), and not when the
// player hid it (the gauge button in the hold-DOWN view).
inline bool gauge_shown(bool driving, bool screen_hidden, bool switched_on = true) {
    return driving && !screen_hidden && switched_on;
}

// Something that is so with the car parked: standing for a second with RT let go. It lasts
// until it is no longer so or the car moves. One thread.
class Parked {
public:
    bool update(bool on, float speed, float rt, std::uint64_t now) {
        if (!on || !(speed < 0.5f) || (!in_ && rt > kThrottlePressed)) {
            in_ = false;
            since_ = now;
        } else if (now - since_ >= 1000) {
            in_ = true;
        }
        return in_;
    }

private:
    bool in_ = false;
    std::uint64_t since_ = 0;
};

// Whether the player is in a shop with the car (mod shop, Pay 'n' Spray): parked inside a
// building, seen in both. (The game's word on the controls is no use: it always says taken;
// its own camera comes only as the car leaves.) One thread.
class ShopWatch {
public:
    bool update(bool indoors, float speed, float rt, std::uint64_t now) {
        // Believed once it has said outdoors while driving: else it may just always be on.
        if (speed > 5.0f && !indoors) outdoors_ = true;
        return parked_.update(indoors && outdoors_, speed, rt, now);
    }

private:
    Parked parked_;
    bool outdoors_ = false;
};

// Whether the player sits in a car, for the clutch button: the game's word
// when it has one, else whether they drive.
inline bool is_in_car(InVehicle in, bool driving) {
    return in == InVehicle::Unknown ? driving : in == InVehicle::Yes;
}

// The clutch replaces the gearbox's drive state only when it holds a state
// the game itself uses (0..4); anything else is left alone.
inline bool clutch_may_replace(std::int32_t drive_state) {
    return drive_state >= 0 && drive_state <= 4;
}

// A float in an atomic word (std::atomic<float> is fine too, but this keeps
// every field lock-free on every compiler).
class AtomicFloat {
public:
    void store(float v) { bits_.store(std::bit_cast<std::uint32_t>(v), std::memory_order_relaxed); }
    float load() const { return std::bit_cast<float>(bits_.load(std::memory_order_relaxed)); }

private:
    std::atomic<std::uint32_t> bits_{0};
};

// Whether the phone has the shift buttons: open, and not merely on a call (one can
// drive and talk). A call still ringing is answered or declined with them.
inline bool phone_has_buttons(bool open, bool on_call) { return open && !on_call; }

// Whether the phone is in use. VISE sees its home screen only, which may go while an app
// is open: so once seen, the phone counts as open for as long as the player has it out.
// Not past a call: one can shift during it, also when its own screen goes. One thread.
class PhoneWatch {
public:
    bool open(bool home, bool has_it_out, bool on_call) {
        in_use_ = !on_call && (home || (in_use_ && has_it_out));
        return home || in_use_;
    }

private:
    bool in_use_ = false;
};

// Whether the game's frame count stands still, as in the pause menu (VISE
// docs/re-deep/world-time-density). One thread.
class FrameWatch {
public:
    bool frozen(std::uint32_t frame, std::uint64_t now_ms) {
        if (!seen_ || frame != frame_) {
            seen_ = true;
            frame_ = frame;
            since_ = now_ms;
        }
        return now_ms - since_ >= 100;
    }

private:
    bool seen_ = false;
    std::uint32_t frame_ = 0;
    std::uint64_t since_ = 0;
};

// What the widgets beside the gauge show: script tick → overlay thread (each value on its own).
struct Telemetry {
    AtomicFloat boost, coolant, oil, outside, volts, load, fuel;  // psi, °C, V, % (NaN: not known)
    std::atomic<bool> turbo{false}, fuel_known{false}, sensors{false};
    AtomicFloat drift_deg, drift_s, g_side, g_ahead;
    std::atomic<bool> drag_armed{false}, drag_running{false};
    AtomicFloat to_60, to_100, quarter, quarter_speed, brake_m;  // s, m/s, m
    std::atomic<bool> tcs{false}, esc{false}, line_lock{false}, jake{false}, drift_assist{false};
};

struct SharedState {
    Telemetry telemetry;

    // Whether this car has a low range and a splitter to switch.
    bool has_truck_range(const Config& c) const {
        return c.truck_range_splitter == TruckMode::Always ||
               (c.truck_range_splitter == TruckMode::Auto && heavy_truck.load(std::memory_order_relaxed));
    }
    void switch_range() { truck_low.store(!truck_low.load(std::memory_order_relaxed), std::memory_order_relaxed); }
    void switch_split() { truck_split.store(!truck_split.load(std::memory_order_relaxed), std::memory_order_relaxed); }

    // Set once an input path hides buttons; without it the plugin never shifts.
    std::atomic<bool> input_ready{false};

    // Input thread → physics thread.
    std::atomic<bool> manual{false};
    std::atomic<bool> selector{false};     // automatic with P, R, N, D rather than the game's own
    std::atomic<bool> selector_offered{false};  // the switch goes through it too (real_auto_mode)
    std::atomic<bool> electric{false};     // the player's car has no engine to wear
    std::atomic<bool> one_speed{false};    // and is driven as a real one (realistic_electric): in PRND while the mode is manual
    std::atomic<bool> scooter{false};      // the player rides one, and those stay automatic (skip_scooters)
    std::atomic<bool> armed{false};        // a weapon is out, so the clutch button is the game's (auto_clutch_when_armed)
    // Manual, the selector, and either: the driver picks reverse and LT only brakes.
    bool by_hand() const {
        return manual.load(std::memory_order_relaxed) && !scooter.load(std::memory_order_relaxed) && !one_speed.load(std::memory_order_relaxed);
    }
    bool selecting() const {
        return (manual.load(std::memory_order_relaxed) ? one_speed.load(std::memory_order_relaxed) : selector.load(std::memory_order_relaxed)) &&
               !scooter.load(std::memory_order_relaxed);
    }
    bool lever() const { return by_hand() || selecting(); }
    std::atomic<std::int32_t> pending{0};  // shifts asked for and not yet applied: + up, - down
    std::atomic<bool> clutch{false};       // the clutch button or key is held (manual, in a car)
    std::atomic<bool> pad_clutch{false}, key_clutch{false};  // which of the two (hold_clutch)
    AtomicFloat creep;                     // the throttle idle creep gives now, on top of rt
    AtomicFloat nudge;                     // the touch of trigger the game gets that is no throttle (idle_nudge)
    AtomicFloat rt;                        // right trigger 0..1, for finding the player's car
    AtomicFloat steer_x;                   // the pad's left stick, -1 (left) to 1

    // Script tick → everyone: the pedals from the keyboard (KeyPedals), 0 with a pad.
    AtomicFloat key_throttle, key_brake;
    // The throttle, from the pad or the keyboard.
    float throttle() const { return std::max(rt.load(), key_throttle.load()); }

    // The runner's key thread → everyone (input_drive_keys): the driving keys as they are held.
    std::atomic<bool> throttle_key{false}, brake_key{false};
    std::atomic<std::uint64_t> drive_keys_ms{0};  // when the runner last asked for them
    bool drive_keys_live(std::uint64_t now_ms) const {
        return recent(drive_keys_ms.load(std::memory_order_relaxed), now_ms, 500);
    }

    // Input thread → HUD (overlay thread).
    std::atomic<bool> gauge_on{true};       // the player hasn't hidden the gauge
    std::atomic<bool> gauge_prompt{false};  // hands-off is held in a car: show the gauge button's prompt

    // HUD → input thread.
    std::atomic<bool> gauge_ready{false};  // a gauge is registered, so the gauge button has a job

    // Physics thread → everyone.
    std::atomic<std::uint64_t> player{0};          // the player's gearbox (its address), 0 = none
    std::atomic<std::uint64_t> player_seen_ms{0};  // when it was last updated
    std::atomic<std::uint64_t> physics_ms{0};      // when any car's gearbox was last updated (none while paused)
    std::atomic<std::int32_t> held{-1};            // gear index held in manual, -1 = none yet
    std::atomic<bool> reverse_held{false};         // manual holds reverse (reverse_gear): the triggers swap
    std::atomic<bool> adopt_gear{false};           // manual was just switched on: hold the gear the car is in
    std::atomic<bool> neutral_held{false};         // manual holds neutral (neutral_gear): the drive is cut

    // Launch control by the player's own handbrake (launch_trigger): the pad's button or the key is held. Only looked at.
    std::atomic<bool> pad_handbrake{false}, key_handbrake{false};
    bool handbrake() const { return pad_handbrake.load(std::memory_order_relaxed) || key_handbrake.load(std::memory_order_relaxed); }
    std::atomic<std::uint32_t> park_presses{0};    // key_park, not yet acted on

    // A plane's throttle hold (PlaneHold). The probe says when the player flies one with it turned on.
    std::atomic<bool> in_plane{false};
    std::atomic<std::uint32_t> plane_toggles{0};
    std::atomic<std::int32_t> plane_steps{0};
    AtomicFloat plane_gas;                         // the throttle held, 0 = none

    // What the shift controls did, from either device. In a plane they are the throttle hold's.
    void take(bool toggled, std::int32_t shift) {
        if (in_plane.load(std::memory_order_relaxed)) {
            if (toggled) plane_toggles.fetch_add(1, std::memory_order_relaxed);
            if (shift != 0) plane_steps.fetch_add(shift, std::memory_order_relaxed);
            return;
        }
        if (toggled) toggle();
        if (shift != 0) pending.fetch_add(shift, std::memory_order_relaxed);
    }

    // Physics thread → script tick: what the limits on the throttle come to, for the game's own pedal, and the speed
    // to set the engine to (rpm, 0 = leave it), as of power_ms.
    AtomicFloat pedal_cap, engine_set;
    std::atomic<std::uint64_t> power_ms{0};
    // Script tick → physics thread: when the engine's speed could be set; the most throttle the key gives, 0 = no limit.
    std::atomic<std::uint64_t> engine_direct_ms{0};
    AtomicFloat key_cap;

    // Physics thread → everyone, for the optional features.
    std::atomic<bool> parked{false};               // the selector is in P (neutral_held too)
    std::atomic<bool> sport{false};                // it is in S
    std::atomic<bool> launch_staged{false};        // launch control holds the revs, and the car
    std::atomic<bool> launch_ready{false};         // and they are up
    std::atomic<std::uint32_t> limiter_pops{0};    // times the hard limiter gave the power back
    std::atomic<std::int32_t> brief_gear{0};       // the gear picked in automatic (auto_temp_manual), 0 = none
    AtomicFloat free_rev;                          // the engine's revs from idle (0) to the limiter (1), for its sound
    AtomicFloat next_rpm;                          // what the next gear up would turn, 0 = none
    std::atomic<std::uint32_t> shift_ms{0};        // how long the last shift took
    std::atomic<std::uint64_t> ride_seen_ms{0};    // when the gearbox of the car ridden in was last updated
    // Script tick → physics thread.
    std::atomic<std::uint64_t> ride_gearbox{0};    // that of a car someone else drives, 0 = none (hud_passenger_mode)
    std::atomic<std::uint64_t> assist_ms{0};       // when these were last set
    AtomicFloat gas_cap;                           // the most throttle the assists allow
    // Script tick → input thread, as of assist_ms: how much of the steering the game gets (drift_assist), and what
    // the pad's triggers are to buzz with, 0..1 (trigger_grip_feedback).
    AtomicFloat steer_cut;                         // the share taken away
    AtomicFloat buzz_left, buzz_right;
    float steer_share(std::uint64_t now_ms) const {
        return recent(assist_ms.load(std::memory_order_relaxed), now_ms, 200) ? 1.0f - std::clamp(steer_cut.load(), 0.0f, 0.75f) : 1.0f;
    }
    // For the trigger as far as it is pressed now: one nobody presses doesn't buzz.
    float buzz(const AtomicFloat& of, float pressed, std::uint64_t now_ms) const {
        return pressed > 0.1f && recent(assist_ms.load(std::memory_order_relaxed), now_ms, 200) ? std::clamp(of.load(), 0.0f, 0.6f) : 0.0f;
    }
    std::atomic<bool> yield_gear{false};           // a big slide: the gearbox may pick its gear
    std::atomic<bool> heavy_truck{false};
    std::atomic<bool> truck_low{false}, truck_split{false};
    std::atomic<bool> truck_waits{false};  // the range asked for would over-rev the engine: not in yet

    // Input thread → input thread and the log (reverse_gear's trigger mapping).
    AtomicFloat pad_lt;                    // the pad's LT 0..1, also for keeping the player's car while braking
    std::atomic<std::uint64_t> pad_lt_ms{0};  // when it was last read
    AtomicFloat game_lt, game_rt;          // what the game got, for the log
    std::atomic<std::uint32_t> axis_reads{0};  // trigger reads by the game, for the log
    std::atomic<std::int32_t> gear{0};             // the player's driver gear (-1 R, 0 N, 1..), for the HUD
    AtomicFloat rpm;                               // the player's engine speed, rpm, for the HUD
    AtomicFloat top_rpm;                           // the player's limiter (top speed), rpm, for the HUD

    AtomicFloat idle_speed;                        // m/s at which the gear in turns the engine at idle, 0 = unknown
    AtomicFloat revs_of_idle;                      // the engine speed as a share of idle, 0 = unknown
    std::atomic<std::uint64_t> grind_ms{0};        // when a gear last wouldn't go in
    std::atomic<std::uint32_t> grinds{0};          // how many times
    std::atomic<std::uint8_t> grind_kind{0};       // and how (GrindKind)
    std::atomic<std::uint32_t> shift_wear{0};      // engine health lost to downshifts, in millionths, not yet taken

    // Script tick → everyone.
    std::atomic<bool> stalled{false};              // the engine is stalled (StallWatch)
    std::atomic<std::uint64_t> engine_off_ms{0};   // when that was last so
    std::atomic<bool> engine_off{false};           // that, or a dead car that waits for the clutch and the throttle
    std::atomic<std::int8_t> in_vehicle{static_cast<std::int8_t>(InVehicle::Unknown)};
    std::atomic<std::uint64_t> own_gearbox{0};     // the gearbox of the car the player sits in, looked up (0: unknown)
    std::atomic<std::uint64_t> own_gearbox_ms{0};  // when
    std::atomic<bool> own_gearbox_proven{false};   // such a gearbox was seen updating: the lookup is right
    std::atomic<std::uint64_t> own_car{0};         // which car that is (its handle, mixed), 0 = unknown
    std::atomic<std::uint64_t> script_ms{0};       // when the script tick last ran (not while paused), 0 = never
    std::atomic<bool> other_vehicle{false};        // the player sits in a boat, an aircraft, on a bicycle, ...: not ours
    std::atomic<bool> on_slope{false};             // the car points up or down one
    std::atomic<std::uint64_t> at_wheel_ms{0};  // when the player was last seen in the driver's seat of a car or bike
    std::atomic<std::uint64_t> getting_in_ms{0};  // when the player was last seen getting in or out of a car or bike
    AtomicFloat car_rpm;                        // the engine speed of the car the player drives, from the game
    std::atomic<std::uint32_t> car_rpm_no{0};   // counts those readings
    std::atomic<std::uint64_t> car_rpm_ms{0};   // when it was last read
    AtomicFloat road_speed;  // the player's speed in m/s (GET_ENTITY_SPEED), as last read; 0 until then
    std::atomic<std::uint64_t> road_speed_ms{0};  // when road_speed was last read successfully
    std::atomic<std::int8_t> rolling{0};       // which way the car rolls (rolling_from)
    std::atomic<std::uint64_t> rolling_ms{0};  // when that was last read successfully
    std::atomic<bool> brake_hold{false};       // the plugin holds the car still for the brake (hold_brake)
    // GameLoaded, as the script tick sees it: now, and whether it ever was. True where there is no script tick to ask.
    std::atomic<bool> game_loaded{true}, game_loaded_once{true};
    std::atomic<bool> screen_hidden{false};  // a loading screen, a cutscene, a shop, or the screen is faded out

    // When the phone, the pause menu or a VISE menu was last seen open; 0 = closed (menu_watch).
    std::atomic<std::uint64_t> menu_open_ms{0};

    std::atomic<bool> phone_keys{false};           // the phone in use, going by the buttons (PhoneKeys)
    std::atomic<std::uint64_t> phone_opened_ms{0}; // when its button last opened it
    std::atomic<bool> phone_known{false};          // the game itself tells when it is open (PhoneSignal)
    std::atomic<bool> on_call{false};              // a call is connected

    // When the player was last seen in a shop with the car (ShopWatch); 0 = not.
    std::atomic<std::uint64_t> shop_ms{0};

    // Times the player got in or out: the gearbox may have been reset meanwhile (SideKeeper).
    std::atomic<std::uint32_t> seat_changes{0};

    // Event counters for the log (the script tick logs what changed).
    std::atomic<std::uint32_t> toggles{0};
    std::atomic<bool> adopt_after{true};      // what the last switch made of adopt_gear
    std::atomic<std::uint32_t> switching{0};  // switches under way
    std::atomic<std::uint32_t> refused{0};
    std::atomic<std::uint32_t> freed{0};       // cars stuck without drive given it back (StuckDrive)
    std::atomic<std::uint32_t> sides_kept{0};  // direction changes by the game undone (SideKeeper)
    std::atomic<std::uint32_t> players_found{0};

    InVehicle vehicle() const { return static_cast<InVehicle>(in_vehicle.load(std::memory_order_relaxed)); }

    // Whether a menu has the buttons. Only while it is still being watched: never stuck.
    bool menu_open(std::uint64_t now_ms) const {
        return recent(menu_open_ms.load(std::memory_order_relaxed), now_ms, 500);
    }

    // Whether the game stands still, as in the pause menu: VISE ticks once a game frame, so then
    // nobody is there to say that a menu is open. Longer than the game's stutters.
    bool paused(std::uint64_t now_ms) const {
        const std::uint64_t script = script_ms.load(std::memory_order_relaxed);
        return script != 0 && !recent(script, now_ms, 500) && !recent(physics_ms.load(std::memory_order_relaxed), now_ms, 500);
    }

    // Whether the shift buttons are someone else's: a menu's, the phone's or a shop's. A
    // shop is just any building to park in, so there a trigger held gives them back:
    // hold the brake and shift into reverse to back out of a garage.
    bool buttons_taken(std::uint64_t now_ms) const {
        return menu_open(now_ms) || paused(now_ms) ||
               (phone_keys.load(std::memory_order_relaxed) && !phone_known.load(std::memory_order_relaxed) &&
                !on_call.load(std::memory_order_relaxed)) ||
               (recent(shop_ms.load(std::memory_order_relaxed), now_ms, 500) && pad_lt.load() <= kBrakePressed &&
                key_brake.load() <= kBrakePressed && throttle() <= kThrottlePressed);
    }

    // The road speed, if read recently (else nothing is known).
    bool stopped(std::uint64_t now_ms) const {
        return recent(road_speed_ms.load(std::memory_order_relaxed), now_ms, 1000) && road_speed.load() < kStoppedSpeed;
    }

    // Whether the throttle can't reach the wheels.
    bool no_drive() const {
        return clutch.load(std::memory_order_relaxed) || neutral_held.load(std::memory_order_relaxed) ||
               engine_off.load(std::memory_order_relaxed);
    }

    // The player's gearbox as looked up; 0: not known. Lasts past the moment of getting out (SeatWatch).
    std::uint64_t own_gearbox_now(std::uint64_t now_ms) const {
        return recent(own_gearbox_ms.load(std::memory_order_acquire), now_ms, 1000) ? own_gearbox.load(std::memory_order_relaxed) : 0;
    }

    // Whether to hold the car still for the brake now: manual, the pad and the speed read a moment ago.
    bool wants_hold(std::uint64_t now_ms) const {
        const auto fresh = [&](const std::atomic<std::uint64_t>& at) {
            return recent(at.load(std::memory_order_relaxed), now_ms, 500);
        };
        // In P it stands by itself, and launch control holds it with the throttle pressed.
        const float brake = std::max(fresh(pad_lt_ms) ? pad_lt.load() : 0.0f, key_brake.load());
        if (at_controls(now_ms) && fresh(road_speed_ms) && road_speed.load() < 2.0f * kStoppedSpeed &&
            ((parked.load(std::memory_order_relaxed) && selecting()) ||
             (launch_staged.load(std::memory_order_relaxed) && brake > kBrakePressed)))
            return true;
        return lever() && at_controls(now_ms) && (fresh(pad_lt_ms) || key_brake.load() > 0.0f) &&
               fresh(road_speed_ms) &&
               hold_brake(brake_hold.load(std::memory_order_relaxed), brake, throttle(), road_speed.load(), no_drive());
    }

    // Whether the car's handbrake is to be on, as in NativeTransmission by 0xAuro (GPL-3.0-or-later): in P, and
    // while launch control waits. Never while driving, so a slide or a turn with the handbrake stays the driver's.
    bool wants_handbrake(std::uint64_t now_ms) const {
        return at_controls(now_ms) && ((parked.load(std::memory_order_relaxed) && selecting()) ||
                                       launch_staged.load(std::memory_order_relaxed));
    }

    // Whether the driver brakes, by the pad or the keys.
    bool braking(std::uint64_t now_ms) const {
        return std::max(recent(pad_lt_ms.load(std::memory_order_relaxed), now_ms, 500) ? pad_lt.load() : 0.0f, key_brake.load()) >
               kBrakePressed;
    }

    // The driving keys as the driver holds them → as the game gets them: as the triggers (map_triggers).
    // A menu gets them as they are while the car stands, paused or not; so does a shop, where
    // the plugin holds the car, but reverse still works there, to back out of a garage.
    DriveKeys map_drive_keys(DriveKeys held, std::uint64_t now_ms) const {
        if (!lever() || paused(now_ms)) return held;
        if (!at_controls(now_ms)) return {held.throttle, held.brake && !getting_in(now_ms)};
        const bool reverse = reverse_held.load(std::memory_order_relaxed);
        const bool still = stopped(now_ms) || brake_hold.load(std::memory_order_relaxed);
        if (still && (menu_open(now_ms) || (!reverse && recent(shop_ms.load(std::memory_order_relaxed), now_ms, 500))))
            return held;
        const TriggersOut o = map_triggers({held.brake ? 1.0f : 0.0f, held.throttle ? 1.0f : 0.0f, reverse, still,
                                            rolling_now(now_ms), no_drive()});
        return {o.rt > 0.5f, o.lt > 0.5f};
    }

    // Which way the car rolls, if read a moment ago (else 0: unknown).
    int rolling_now(std::uint64_t now_ms) const {
        return recent(rolling_ms.load(std::memory_order_relaxed), now_ms, 250) ? rolling.load(std::memory_order_relaxed) : 0;
    }

    // With the engine stalled the gearbox may stand still: the seat is enough, or one couldn't shift
    // down to start it again.
    bool driving(std::uint64_t now_ms) const {
        if (other_vehicle.load(std::memory_order_relaxed)) return false;
        if (stalled.load(std::memory_order_relaxed) && vehicle() == InVehicle::Yes && !menu_open(now_ms) &&
            recent(at_wheel_ms.load(std::memory_order_relaxed), now_ms, 500) && player.load(std::memory_order_relaxed) != 0)
            return true;
        return is_driving(vehicle(), player.load(std::memory_order_relaxed),
                          player_seen_ms.load(std::memory_order_relaxed), now_ms);
    }

    // Whether the clutch button is the clutch's: not in a boat or an aircraft, where it does something else.
    bool in_car(std::uint64_t now_ms) const {
        return !other_vehicle.load(std::memory_order_relaxed) && is_in_car(vehicle(), driving(now_ms));
    }

    // Whether the triggers drive a car now, so LT may only brake. The game's word on the
    // driver's seat is enough: finding the gearbox takes a while after starting off or
    // standing, and LT must not back the car up meanwhile (no car may be updated yet, the
    // engine off). Not while paused.
    bool at_controls(std::uint64_t now_ms) const {
        return driving(now_ms) ||
               (vehicle() != InVehicle::No && recent(at_wheel_ms.load(std::memory_order_relaxed), now_ms, 500) &&
                (recent(physics_ms.load(std::memory_order_relaxed), now_ms, kPlayerFreshMs) || !menu_open(now_ms)));
    }

    // Getting in or out: the game may drive on LT before the player counts as seated, so it gets none.
    bool getting_in(std::uint64_t now_ms) const {
        return vehicle() != InVehicle::Yes && recent(getting_in_ms.load(std::memory_order_relaxed), now_ms, 250);
    }

    // The clutch, from the pad or the keys: either will do.
    void hold_clutch(std::atomic<bool>& which, bool down) {
        which.store(down, std::memory_order_relaxed);
        clutch.store(pad_clutch.load(std::memory_order_relaxed) || key_clutch.load(std::memory_order_relaxed),
                     std::memory_order_relaxed);
    }

    // The pad hasn't been read for a while (unplugged, its battery empty): nothing on it is held any more.
    // Whether that let go of something.
    bool drop_quiet_pad(std::uint64_t now_ms) {
        const std::uint64_t read = pad_lt_ms.load(std::memory_order_relaxed);
        if (read == 0 || recent(read, now_ms, 1500)) return false;
        const bool held = pad_clutch.load(std::memory_order_relaxed) || rt.load() > 0.0f || pad_lt.load() > 0.0f ||
                          pad_handbrake.load(std::memory_order_relaxed);
        if (!held) return false;
        rt.store(0.0f);
        pad_lt.store(0.0f);
        steer_x.store(0.0f);
        creep.store(0.0f);
        nudge.store(0.0f);
        pad_handbrake.store(false, std::memory_order_relaxed);
        hold_clutch(pad_clutch, false);
        return true;
    }

    // The switch was pressed: the game's automatic, PRND if it is offered, manual, and around again.
    // In an electric car PRND and manual are the same, so from either to automatic.
    void toggle() {
        if (manual.load(std::memory_order_relaxed) || (one_speed.load(std::memory_order_relaxed) && selector.load(std::memory_order_relaxed)))
            set_automatic(false);
        else if (selector_offered.load(std::memory_order_relaxed) && !selector.load(std::memory_order_relaxed)) set_automatic(true);
        else set_manual();
    }

    // Either starts from the gear in.
    void set_manual() {
        const Switching busy(*this);
        manual.store(true, std::memory_order_relaxed);
        selector.store(false, std::memory_order_relaxed);
        start_over();
    }
    void set_automatic(bool with_selector) {
        const Switching busy(*this);
        selector.store(with_selector, std::memory_order_relaxed);
        manual.store(false, std::memory_order_relaxed);
        start_over();
    }

    // The player's car is an electric one now, or no longer: the mode stays, but what manual is changes. `same_car`: it
    // is the setting that changed, so from the gear in; else from the one the car was left in.
    void set_electric(bool on, bool same_car) {
        if (one_speed.load(std::memory_order_relaxed) == on) return;
        const Switching busy(*this);
        one_speed.store(on, std::memory_order_relaxed);
        start_over(same_car);
    }

    // What the session starts in; PRND only if the switch goes to it. Not a switch: nothing to forget yet.
    void start_in(StartMode mode) {
        selector.store(mode == StartMode::Selector && selector_offered.load(std::memory_order_relaxed), std::memory_order_relaxed);
        manual.store(mode == StartMode::Manual, std::memory_order_relaxed);
    }

    // PRND turned on or off in the settings: on, the switch gets to it; off, it is the game's automatic at once.
    void set_selector(bool offered) {
        selector_offered.store(offered, std::memory_order_relaxed);
        if (!offered && selector.load(std::memory_order_relaxed) && !manual.load(std::memory_order_relaxed)) set_automatic(false);
    }

    // A switch takes several stores, on another thread than the gearbox's.
    struct Switching {
        explicit Switching(SharedState& state) : s(state) {
            s.switching.fetch_add(1);
            s.toggles.fetch_add(1);
        }
        ~Switching() { s.switching.fetch_sub(1); }
        Switching(const Switching&) = delete;
        Switching& operator=(const Switching&) = delete;
        SharedState& s;
    };

    // The mode at the start of a gearbox step, never one in the middle of a switch: a new mode with the gear held in
    // the one before would shift to that. `settled` false: a switch is still under way, after a short wait.
    struct ModeNow {
        std::uint32_t toggles = 0;
        bool by_hand = false, selecting = false, settled = false;
    };
    ModeNow mode_now() const {
        ModeNow m;
        for (int i = 0; i < 1000 && !m.settled; ++i) {
            m.toggles = toggles.load();
            const bool idle = switching.load() == 0;  // any switch counted in `toggles` is over
            m.by_hand = by_hand();
            m.selecting = selecting();
            m.settled = idle && toggles.load() == m.toggles;
        }
        return m;
    }

    // `keep_gear`: from the gear the car is in now, else from the one it was left in.
    void start_over(bool keep_gear = true) {
        held.store(-1, std::memory_order_relaxed);
        reverse_held.store(false, std::memory_order_relaxed);
        neutral_held.store(false, std::memory_order_relaxed);
        parked.store(false, std::memory_order_relaxed);
        sport.store(false, std::memory_order_relaxed);
        launch_staged.store(false, std::memory_order_relaxed);
        pending.store(0, std::memory_order_relaxed);
        adopt_after.store(keep_gear, std::memory_order_relaxed);
        adopt_gear.store(keep_gear, std::memory_order_relaxed);
    }

    // The gear held after a gearbox step that began when `toggles` was `before`. A switch during it counts.
    void hold_after_step(std::uint32_t before, std::int32_t gear) {
        held.store(gear);
        if (toggles.load() == before) return;
        held.store(-1, std::memory_order_relaxed);
        adopt_gear.store(adopt_after.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }

    // A different gearbox became the player's: start from its gear in.
    void new_player(std::uint64_t gearbox) {
        player.store(gearbox, std::memory_order_relaxed);
        held.store(-1, std::memory_order_relaxed);
        reverse_held.store(false, std::memory_order_relaxed);
        neutral_held.store(false, std::memory_order_relaxed);
        parked.store(false, std::memory_order_relaxed);
        sport.store(false, std::memory_order_relaxed);
        launch_staged.store(false, std::memory_order_relaxed);
        truck_low.store(false, std::memory_order_relaxed);
        truck_split.store(false, std::memory_order_relaxed);
        truck_waits.store(false, std::memory_order_relaxed);
        pending.store(0, std::memory_order_relaxed);
        adopt_gear.store(false, std::memory_order_relaxed);
        players_found.fetch_add(1, std::memory_order_relaxed);
    }
};

}  // namespace mt
