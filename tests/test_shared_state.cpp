#include <doctest/doctest.h>

#include "core/shared_state.hpp"

using namespace mt;

TEST_CASE("in a vehicle means seated and not on foot; getting in or out is not") {
    CHECK(in_vehicle_from(true, false) == InVehicle::Yes);
    CHECK(in_vehicle_from(false, true) == InVehicle::No);
    CHECK(in_vehicle_from(false, false) == InVehicle::No);  // climbing in or out (S4)
    CHECK(in_vehicle_from(true, true) == InVehicle::No);
    CHECK(in_vehicle_from(true, false, Driver::Player) == InVehicle::Yes);
    CHECK(in_vehicle_from(true, false, Driver::Unknown) == InVehicle::Yes);   // the call failed: as before
    CHECK(in_vehicle_from(true, false, Driver::NotPlayer) == InVehicle::No);  // someone else drives
    CHECK(in_vehicle_from(false, false, Driver::Player) == InVehicle::No);
}

TEST_CASE("the gauge shows while driving, not over a loading screen or a fade-out") {
    CHECK(gauge_shown(true, false));
    CHECK_FALSE(gauge_shown(true, true));
    CHECK_FALSE(gauge_shown(false, false));
    CHECK_FALSE(gauge_shown(false, true));
}

TEST_CASE("the mod waits until the game has loaded, and again at every loading screen") {
    GameLoaded g;
    CHECK_FALSE(g.update(true, true, 1000));
    CHECK_FALSE(g.update(false, true, 5000));  // the loading screen gone, still black
    CHECK_FALSE(g.update(false, false, 6000));
    CHECK_FALSE(g.update(false, true, 7000));  // black once more: from the start
    CHECK_FALSE(g.update(false, false, 7100));
    CHECK_FALSE(g.update(false, false, 7100 + GameLoaded::kFirstMs - 1));
    CHECK(g.update(false, false, 7100 + GameLoaded::kFirstMs));
    CHECK(g.update(false, true, 9000));  // a fade while playing is no loading
    CHECK_FALSE(g.update(true, false, 20000));
    CHECK_FALSE(g.update(false, false, 21000));
    CHECK(g.update(false, false, 21000 + GameLoaded::kAgainMs));
}

TEST_CASE("a picture that says it is faded for ever doesn't keep the mod waiting") {
    GameLoaded g;
    CHECK_FALSE(g.update(true, true, 1000));
    CHECK_FALSE(g.update(false, true, 2000));
    CHECK_FALSE(g.update(false, true, 2000 + GameLoaded::kFadedMs - 1));
    CHECK(g.update(false, true, 2000 + GameLoaded::kFadedMs));
}

TEST_CASE("driving needs a recent player gearbox and no 'on foot' from the game") {
    CHECK(is_driving(InVehicle::Yes, 0x1000, 1000, 1100));
    CHECK(is_driving(InVehicle::Unknown, 0x1000, 1000, 1100));  // no probe: throttle-only, as Manual-6
    CHECK_FALSE(is_driving(InVehicle::No, 0x1000, 1000, 1100));
    CHECK_FALSE(is_driving(InVehicle::Yes, 0, 1000, 1100));
    CHECK_FALSE(is_driving(InVehicle::Yes, 0x1000, 1000, 1000 + kPlayerFreshMs));
    CHECK(is_driving(InVehicle::Yes, 0x1000, 1000, 1000 + kPlayerFreshMs - 1));
    CHECK_FALSE(is_driving(InVehicle::Yes, 0x1000, 1200, 1100));  // seen "later" than now: not trusted
}

TEST_CASE("in a car for the clutch: the game's word, else driving") {
    CHECK(is_in_car(InVehicle::Yes, false));
    CHECK_FALSE(is_in_car(InVehicle::No, true));
    CHECK(is_in_car(InVehicle::Unknown, true));
    CHECK_FALSE(is_in_car(InVehicle::Unknown, false));
}

TEST_CASE("the clutch only replaces drive states the game uses") {
    for (int s = 0; s <= 4; ++s) CHECK(clutch_may_replace(s));
    CHECK_FALSE(clutch_may_replace(-1));
    CHECK_FALSE(clutch_may_replace(5));
}

TEST_CASE("the switch flips manual and forgets the held gear and pending shifts") {
    SharedState s;
    s.held = 3;
    s.pending = 2;
    s.toggle();
    CHECK(s.manual);
    CHECK(s.held == -1);
    CHECK(s.pending == 0);
    CHECK(s.toggles == 1u);
    s.toggle();
    CHECK_FALSE(s.manual);
    CHECK_FALSE(s.selecting());
}

TEST_CASE("a switch during a gearbox step counts, not the gear that step held") {
    SharedState s;
    s.set_selector(true);
    s.set_automatic(true);
    auto mode = s.mode_now();
    CHECK(mode.settled);
    CHECK(mode.selecting);
    s.adopt_gear = false;
    s.hold_after_step(mode.toggles, 1);
    CHECK(s.held == 1);
    CHECK_FALSE(s.adopt_gear);
    s.set_manual();
    s.adopt_gear = false;  // the step had begun on it
    s.hold_after_step(mode.toggles, 1);
    CHECK(s.held == -1);
    CHECK(s.adopt_gear);
    // An electric car found out during a step starts in the gear it was left in, not in the one in.
    for (const bool same_car : {false, true}) {
        mode = s.mode_now();
        s.set_electric(!s.one_speed, same_car);
        s.hold_after_step(mode.toggles, 1);
        CHECK(s.held == -1);
        CHECK(s.adopt_gear == same_car);
    }
    // In the middle of a switch neither mode is told.
    {
        const SharedState::Switching busy(s);
        CHECK_FALSE(s.mode_now().settled);
    }
    mode = s.mode_now();
    CHECK(mode.settled);
    CHECK(mode.by_hand);
}

TEST_CASE("a session starts in the mode picked") {
    SharedState s;
    s.set_selector(true);
    s.start_in(StartMode::Selector);
    CHECK(s.selecting());
    s.toggle();
    CHECK(s.by_hand());
    s.start_in(StartMode::Manual);
    CHECK(s.by_hand());
    s.start_in(StartMode::Automatic);
    CHECK_FALSE(s.lever());
    // Without P R N D there is only the game's own to start in.
    SharedState off;
    off.set_selector(false);
    off.start_in(StartMode::Selector);
    CHECK_FALSE(off.lever());
    off.toggle();
    CHECK(off.by_hand());
}

TEST_CASE("with P R N D the switch goes through automatic, that and manual") {
    SharedState s;
    s.set_selector(true);
    CHECK_FALSE(s.lever());  // it starts in the game's own
    for (int round = 0; round < 2; ++round) {
        s.toggle();
        CHECK(s.selecting());
        CHECK_FALSE(s.by_hand());
        s.parked = true;
        s.toggle();
        CHECK(s.by_hand());
        CHECK_FALSE(s.selecting());
        CHECK_FALSE(s.parked);
        s.toggle();
        CHECK_FALSE(s.lever());
    }
    // Turned off in the settings while in it: the game's own at once. Manual isn't touched.
    s.toggle();
    const auto before = s.toggles.load();
    s.set_selector(true);
    CHECK(s.toggles == before);
    s.set_selector(false);
    CHECK_FALSE(s.lever());
    CHECK(s.toggles == before + 1);
    s.toggle();
    s.set_selector(true);
    s.set_selector(false);
    CHECK(s.by_hand());
    CHECK(s.toggles == before + 2);
    s.toggle();
    CHECK_FALSE(s.lever());
}

TEST_CASE("a new player car starts from its own gear") {
    SharedState s;
    s.held = 4;
    s.pending = -1;
    s.new_player(0x2000);
    CHECK(s.player == 0x2000u);
    CHECK(s.held == -1);
    CHECK(s.pending == 0);
    CHECK(s.players_found == 1u);
}

TEST_CASE("AtomicFloat round-trips") {
    AtomicFloat f;
    f.store(0.42f);
    CHECK(f.load() == 0.42f);
}

TEST_CASE("the gauge stays hidden while the player has switched it off") {
    CHECK_FALSE(gauge_shown(true, false, false));
    CHECK(gauge_shown(true, false, true));
}

TEST_CASE("which way the car rolls counts only when read a moment ago") {
    SharedState s;
    s.rolling = -1;
    CHECK(s.rolling_now(1000) == 0);  // never read
    s.rolling_ms = 1000;
    CHECK(s.rolling_now(1100) == -1);
    CHECK(s.rolling_now(1250) == 0);
}

TEST_CASE("the brake holds the car only in manual, driving, with a fresh pad and speed") {
    SharedState s;
    s.manual = true;
    s.player = 0x1000;
    s.player_seen_ms = s.pad_lt_ms = s.road_speed_ms = 1000;
    s.pad_lt.store(0.9f);
    CHECK(s.wants_hold(1100));
    CHECK(s.wants_hold(998));  // stamped by another thread just after
    CHECK_FALSE(s.wants_hold(2000));  // nothing read for a while (pad unplugged)
    s.pad_lt_ms = 400;
    CHECK_FALSE(s.wants_hold(1100));
    s.pad_lt_ms = 1000;
    s.rt.store(0.5f);
    CHECK_FALSE(s.wants_hold(1100));
    s.rt.store(0.0f);
    s.manual = false;
    CHECK_FALSE(s.wants_hold(1100));
}

TEST_CASE("LT only brakes from the driver's seat on, before the gearbox is found") {
    SharedState s;
    s.manual = true;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    s.physics_ms = s.pad_lt_ms = s.road_speed_ms = 1000;
    s.pad_lt.store(1.0f);
    CHECK_FALSE(s.at_controls(1000));  // a passenger, a plane
    s.at_wheel_ms = 1000;
    CHECK_FALSE(s.driving(1000));
    CHECK(s.at_controls(1000));
    CHECK(s.wants_hold(1000));
    CHECK(s.at_controls(1400));  // no car updated yet, the engine off
    s.menu_open_ms = s.at_wheel_ms = 1700;
    CHECK_FALSE(s.at_controls(1700));  // paused
    s.menu_open_ms = 0;
    CHECK(s.at_controls(1700));
    s.at_wheel_ms = 1400;
    s.physics_ms = 1400;
    CHECK(s.at_controls(1400));
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::No);
    CHECK_FALSE(s.at_controls(1400));
}

TEST_CASE("a time stamped by another thread just after now is recent") {
    CHECK(recent(1001, 1000, 300));
    CHECK(recent(1000, 1299, 300));
    CHECK_FALSE(recent(1000, 1300, 300));
    CHECK_FALSE(recent(5000, 1000, 300));
    CHECK_FALSE(recent(0, 10, 300));
}

TEST_CASE("a menu counts as open only while it is still seen; a frozen frame count is the pause menu") {
    SharedState s;
    CHECK_FALSE(s.menu_open(1000));
    s.menu_open_ms = 1000;
    CHECK(s.menu_open(1100));
    CHECK_FALSE(s.menu_open(1500));
    FrameWatch f;
    CHECK_FALSE(f.frozen(7, 5000));
    CHECK_FALSE(f.frozen(7, 5050));  // two ticks in one slow frame
    CHECK_FALSE(f.frozen(8, 5099));
    CHECK(f.frozen(8, 5200));
    CHECK_FALSE(f.frozen(9, 5210));
}

TEST_CASE("the phone takes the shift buttons, but not during a call") {
    CHECK(phone_has_buttons(true, false));
    CHECK_FALSE(phone_has_buttons(true, true));
    CHECK_FALSE(phone_has_buttons(false, false));
    CHECK_FALSE(phone_has_buttons(false, true));
}

TEST_CASE("getting in or out, the game gets no LT until the seat is taken") {
    SharedState s;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::No);
    CHECK_FALSE(s.getting_in(1000));  // on foot: LT aims
    s.getting_in_ms = 1000;
    CHECK(s.getting_in(1100));
    CHECK_FALSE(s.getting_in(1300));  // gave up
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    CHECK_FALSE(s.getting_in(1100));  // seated: the mapping has it
}

TEST_CASE("a shop is a building the car is parked in") {
    ShopWatch w;
    std::uint64_t now = 1000;
    const auto run = [&](bool indoors, float speed, float rt, int ms) {
        bool in = false;
        for (int t = 0; t < ms; t += 16, now += 16) in = w.update(indoors, speed, rt, now);
        return in;
    };
    CHECK_FALSE(run(true, 0.0f, 0.0f, 5000));  // never seen outdoors: may mean nothing
    CHECK_FALSE(run(false, 20.0f, 1.0f, 1000));
    CHECK_FALSE(run(false, 0.0f, 0.0f, 5000));  // a red light
    CHECK_FALSE(run(true, 3.4f, 0.3f, 3000));   // driving in
    CHECK_FALSE(run(true, 0.0f, 0.0f, 900));
    CHECK(run(true, 0.0f, 0.0f, 200));
    CHECK(run(true, 0.0f, 1.0f, 200));  // RT in its menu
    CHECK_FALSE(run(true, 0.6f, 0.0f, 100));  // the game drives it out
}

TEST_CASE("the phone stays in use inside an app, until it is put away") {
    PhoneWatch p;
    CHECK_FALSE(p.open(false, false, false));
    CHECK(p.open(true, true, false));
    CHECK(p.open(false, true, false));  // an app: the home screen is gone
    CHECK_FALSE(p.open(false, false, false));
    CHECK_FALSE(p.open(false, true, false));  // out for something else, never opened
}

TEST_CASE("a call ends the phone being in use") {
    PhoneWatch p;
    CHECK(p.open(true, true, false));
    CHECK_FALSE(phone_has_buttons(p.open(true, true, true), true));
    CHECK_FALSE(p.open(false, true, false));  // the call screen gone, still talking
    CHECK(p.open(true, true, false));         // the home screen opened again
}

TEST_CASE("a shop and the phone have the shift buttons") {
    SharedState s;
    CHECK_FALSE(s.buttons_taken(1100));
    s.shop_ms = 1000;
    CHECK(s.buttons_taken(1100));
    CHECK_FALSE(s.buttons_taken(1600));
    s.pad_lt.store(1.0f);  // out of a garage: the brake, then reverse
    CHECK_FALSE(s.buttons_taken(1100));
    s.shop_ms = 0;
    s.phone_keys = true;
    CHECK(s.buttons_taken(1100));
    s.on_call = true;
    CHECK_FALSE(s.buttons_taken(1100));
    s.on_call = false;
    s.phone_known = true;  // the game tells, and says no
    CHECK_FALSE(s.buttons_taken(1100));
    s.menu_open_ms = 1000;
    CHECK(s.buttons_taken(1100));
}

TEST_CASE("one odd answer about the seat or the screen changes nothing") {
    SeatWatch w;
    CHECK(w.update(InVehicle::No, 1000) == InVehicle::No);
    CHECK(w.update(InVehicle::Yes, 1016) == InVehicle::Yes);
    CHECK(w.update(InVehicle::No, 1032) == InVehicle::Yes);
    CHECK(w.update(InVehicle::Unknown, 1048) == InVehicle::Yes);
    CHECK(w.update(InVehicle::Yes, 1064) == InVehicle::Yes);
    CHECK(w.update(InVehicle::No, 1300) == InVehicle::Yes);
    CHECK(w.update(InVehicle::No, 1364) == InVehicle::No);

    Steady s;
    CHECK_FALSE(s.update(true, 1000, 200));
    CHECK_FALSE(s.update(false, 1100, 200));
    CHECK_FALSE(s.update(true, 1200, 200));
    CHECK(s.update(true, 1400, 200));
    CHECK_FALSE(s.update(false, 1416, 200));
}

TEST_CASE("a boat or an aircraft isn't ours: no gears, and its buttons and triggers stay the game's") {
    SharedState s;
    s.manual = true;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    s.player = 1;
    s.player_seen_ms = 1000;
    CHECK(s.driving(1000));
    CHECK(s.in_car(1000));
    s.other_vehicle = true;
    CHECK_FALSE(s.driving(1000));
    CHECK_FALSE(s.in_car(1000));
    CHECK_FALSE(s.at_controls(1000));
}

TEST_CASE("a controller that goes away lets go of the clutch and the triggers") {
    SharedState s;
    CHECK_FALSE(s.drop_quiet_pad(5000));  // never read
    s.pad_lt_ms = 1000;
    s.rt.store(1.0f);
    s.hold_clutch(s.pad_clutch, true);
    CHECK_FALSE(s.drop_quiet_pad(1400));
    CHECK(s.clutch);
    CHECK(s.drop_quiet_pad(3000));
    CHECK_FALSE(s.clutch);
    CHECK(s.rt.load() == 0.0f);
    CHECK_FALSE(s.drop_quiet_pad(3016));  // once
    s.pad_lt_ms = 4000;
    s.hold_clutch(s.key_clutch, true);
    s.hold_clutch(s.pad_clutch, true);
    CHECK(s.drop_quiet_pad(9000));
    CHECK(s.clutch);  // the key still holds it
}

TEST_CASE("in the pause menu nothing ticks: its buttons, LB too, are its own") {
    SharedState s;
    CHECK_FALSE(s.buttons_taken(9000));  // the probe never ran: unknown
    s.script_ms = 1000;
    s.physics_ms = 1000;
    CHECK_FALSE(s.buttons_taken(1400));  // a stutter
    CHECK(s.buttons_taken(1600));
    s.script_ms = 1600;  // parked, no car near being updated
    CHECK_FALSE(s.buttons_taken(1700));
    s.script_ms = 1000;
    s.physics_ms = 1600;
    CHECK_FALSE(s.buttons_taken(1700));
}

TEST_CASE("driving with the keyboard: a garage gives the buttons back and the brake key holds the car") {
    SharedState s;
    s.shop_ms = 1000;
    CHECK(s.buttons_taken(1000));
    s.key_brake.store(1.0f);
    CHECK_FALSE(s.buttons_taken(1000));
    s.key_brake.store(0.0f);
    s.key_throttle.store(1.0f);
    CHECK_FALSE(s.buttons_taken(1000));

    s.manual = true;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    s.at_wheel_ms = 1000;
    s.road_speed_ms = 1000;
    CHECK_FALSE(s.wants_hold(1000));
    s.key_brake.store(1.0f);
    CHECK_FALSE(s.wants_hold(1000));  // both: a burnout
    s.key_throttle.store(0.0f);
    CHECK(s.wants_hold(1000));  // no pad was ever read
    s.road_speed.store(5.0f);
    CHECK_FALSE(s.wants_hold(1000));
}

TEST_CASE("the driving keys work as the triggers: forwards, in reverse, and where the car isn't driven") {
    SharedState s;
    constexpr DriveKeys none{}, w{true, false}, sk{false, true}, both{true, true};
    s.at_wheel_ms = s.road_speed_ms = s.rolling_ms = 1000;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    s.road_speed.store(5.0f);
    s.reverse_held = true;
    CHECK(s.map_drive_keys(w, 1000) == w);  // automatic: the game's own
    s.manual = true;
    CHECK(s.map_drive_keys(none, 1000) == none);
    CHECK(s.map_drive_keys(w, 1000) == sk);
    s.rolling = -1;
    CHECK(s.map_drive_keys(w, 1000) == sk);
    CHECK(s.map_drive_keys(sk, 1000) == w);  // brakes
    s.rolling = 1;                           // still rolling forwards
    CHECK(s.map_drive_keys(sk, 1000) == sk);
    s.rolling = 0;
    s.road_speed.store(0.0f);
    CHECK(s.map_drive_keys(w, 1000) == sk);
    CHECK(s.map_drive_keys(sk, 1000) == none);  // the plugin holds it
    CHECK(s.map_drive_keys(both, 1000) == both);

    s.reverse_held = false;
    CHECK(s.map_drive_keys(w, 1000) == w);
    CHECK(s.map_drive_keys(sk, 1000) == none);  // never backs up
    s.road_speed.store(5.0f);
    CHECK(s.map_drive_keys(sk, 1000) == sk);
    s.rolling = -1;
    CHECK(s.map_drive_keys(sk, 1000) == w);
    s.rolling = 0;

    // Menus and garages.
    s.reverse_held = true;
    s.shop_ms = 1000;
    s.road_speed.store(0.0f);
    CHECK(s.map_drive_keys(w, 1000) == sk);  // backs out
    s.reverse_held = false;
    CHECK(s.map_drive_keys(sk, 1000) == sk);
    s.shop_ms = 0;
    s.menu_open_ms = 1000;
    s.physics_ms = 1000;
    CHECK(s.map_drive_keys(sk, 1000) == sk);
    s.reverse_held = true;
    s.road_speed.store(5.0f);
    CHECK(s.map_drive_keys(w, 1000) == sk);  // on the phone, still driving
    s.script_ms = 1000;
    CHECK(s.map_drive_keys(w, 1700) == w);  // paused

    // On foot, and getting in.
    SharedState f;
    f.manual = true;
    f.in_vehicle = static_cast<std::int8_t>(InVehicle::No);
    CHECK(f.map_drive_keys(both, 1000) == both);
    f.getting_in_ms = 1000;
    CHECK(f.map_drive_keys(both, 1000) == w);
}

TEST_CASE("the handbrake is the mod's only in P and while launch control waits") {
    SharedState s;
    s.at_wheel_ms = s.road_speed_ms = 1000;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    s.manual = true;
    CHECK_FALSE(s.wants_handbrake(1000));
    s.neutral_held = true;
    s.pad_lt.store(1.0f);
    s.pad_lt_ms = 1000;
    CHECK_FALSE(s.wants_handbrake(1000));  // the brake holds by itself
    CHECK(s.braking(1000));
    s.launch_staged = true;
    CHECK(s.wants_handbrake(1000));
    s.launch_staged = false;
    s.parked = true;
    CHECK_FALSE(s.wants_handbrake(1000));  // there is no P in manual
    s.manual = false;
    s.selector = true;
    CHECK(s.wants_handbrake(1000));
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::No);
    CHECK_FALSE(s.wants_handbrake(1000));
}
