#include "core/electric.hpp"

#include <cmath>

#include <doctest/doctest.h>

#include "core/gear_logic.hpp"
#include "core/shared_state.hpp"

using namespace mt;

TEST_CASE("electric: the other cars' mode, with PRND for manual") {
    for (const bool offered : {true, false}) {
        SharedState s;
        s.set_selector(offered);
        const auto visit = [&](bool selecting) {
            const bool by_hand = s.by_hand(), others = s.selecting();
            s.set_electric(true, false);
            CHECK(s.selecting() == selecting);
            CHECK(s.mode_now().selecting == selecting);
            CHECK_FALSE(s.by_hand());
            s.set_electric(false, false);
            CHECK(s.by_hand() == by_hand);
            CHECK(s.selecting() == others);
        };
        for (int i = 0; i < 3; ++i) visit(false);
        s.set_manual();
        for (int i = 0; i < 3; ++i) visit(true);
        s.set_automatic(false);
        visit(false);
        if (offered) s.toggle(), visit(true);
    }
}

TEST_CASE("electric: the switch goes between PRND and the game's automatic, and they keep the one picked") {
    for (const StartMode others : {StartMode::Automatic, StartMode::Selector, StartMode::Manual}) {
        SharedState s;
        s.set_selector(true);
        s.start_in(others);
        const bool by_hand = s.by_hand(), selecting = s.selecting();
        s.set_electric(true, false);
        bool prnd = others != StartMode::Automatic;
        for (int visit = 0; visit < 5; ++visit) {
            for (int press = 0; press <= visit; ++press) {
                CHECK(s.selecting() == prnd);
                CHECK_FALSE(s.by_hand());
                s.held = 0;
                s.toggle();
                prnd = !prnd;
                CHECK(s.selecting() == prnd);
                CHECK(s.held == -1);
            }
            s.set_electric(false, false);
            CHECK(s.by_hand() == by_hand);
            CHECK(s.selecting() == selecting);
            s.set_electric(true, false);
            CHECK(s.selecting() == prnd);
        }
        // Whatever the other cars are switched to since.
        s.set_electric(false, false);
        s.toggle();
        s.set_electric(true, false);
        CHECK(s.selecting() == prnd);
    }
}

TEST_CASE("electric: from the gear the car was left in, or the one in as the setting changes") {
    SharedState s;
    s.set_selector(true);
    s.set_manual();
    s.held = 3;
    s.set_electric(true, false);
    CHECK(s.held == -1);
    CHECK_FALSE(s.adopt_gear);
    s.held = 1;
    const auto before = s.toggles.load();
    s.set_electric(true, true);  // said every tick
    CHECK(s.held == 1);
    CHECK(s.toggles == before);
    s.set_electric(false, true);
    CHECK(s.held == -1);
    CHECK(s.adopt_gear);
    CHECK(s.by_hand());
    // PRND turned off in the settings meanwhile is for the other cars, if it was picked in this one.
    s.set_automatic(true);
    s.set_electric(true, false);
    s.toggle();
    s.toggle();
    s.held = kNeutral;
    s.set_selector(false);
    CHECK(s.selecting());
    CHECK(s.held == kNeutral);
    s.set_electric(false, false);
    CHECK_FALSE(s.lever());
    s.electric_mode = SharedState::ElectricMode::AsOthers;
    s.set_selector(true);
    s.set_automatic(true);
    s.set_electric(true, false);
    CHECK(s.selecting());
    s.set_selector(false);
    CHECK_FALSE(s.lever());
    s.set_electric(false, false);
    s.set_manual();
    // An electric scooter, with skip_scooters.
    s.set_electric(true, false);
    s.scooter = true;
    CHECK_FALSE(s.lever());
}

TEST_CASE("electric: known car by car, from getting in to getting out") {
    SharedState s;
    s.set_selector(true);
    s.set_manual();
    s.adopt_gear = false;
    ElectricWatch w;
    w.drive(s, 1, 0, false, false, true);  // not known at once
    CHECK(s.by_hand());
    w.drive(s, 1, 0, true, true, true);
    CHECK(s.selecting());
    CHECK_FALSE(s.adopt_gear);
    s.held = kNeutral;
    w.drive(s, 1, 0, false, false, true);  // a look that fails changes nothing
    w.drive(s, 1, 0, true, true, true);
    CHECK(s.selecting());
    CHECK(s.held == kNeutral);
    // Out and in again: the gear it was left in, not the one in.
    w.leave(s);
    CHECK(s.by_hand());
    w.drive(s, 1, 0, true, true, true);
    CHECK(s.selecting());
    CHECK_FALSE(s.adopt_gear);
    // The setting off and on in the same car: from the gear in.
    w.drive(s, 1, 0, true, true, false);
    CHECK(s.by_hand());
    CHECK(s.adopt_gear);
    w.drive(s, 1, 0, true, true, true);
    CHECK(s.selecting());
    CHECK(s.adopt_gear);
    // Straight into one with an engine, also while that isn't known.
    w.drive(s, 2, 0, false, false, true);
    CHECK(s.by_hand());
    CHECK_FALSE(s.adopt_gear);
    s.held = 2;
    w.drive(s, 2, 0, true, false, true);
    w.leave(s);
    CHECK(s.by_hand());
    CHECK(s.held == 2);
}

TEST_CASE("electric: nothing of an engine or a gearbox, whatever is set; the rest stays") {
    Config c;
    c.idle_creep = c.use_clutch = c.clutch_needed = c.stall_engine = c.jake_brake = c.auto_downshift_first = true;
    c.auto_sport_mode = c.auto_fast_shifts = c.auto_temp_manual = c.auto_switch_weapon_manual = c.free_rev_audio = true;
    c.exhaust_pops = c.overrun_burble = c.hud_shift_preview = c.hud_boost_gauge = c.hud_engine_sensors = true;
    c.auto_hold_gear = HoldGear::Redline;
    c.engine_braking = EngineBrakeMode::Strong;
    c.truck_range_splitter = TruckMode::Always;
    c.rev_limiter = RevLimiterMode::Hard;
    c.launch_control = LaunchMode::Sport;
    c.regen_strength = 0.8f;
    const Config e = electric_version(c);
    CHECK_FALSE(clutch_in_use(e));
    CHECK_FALSE(clutch_required(e));
    for (const bool on : {e.idle_creep, e.stall_engine, e.engine_damage, e.jake_brake, e.auto_downshift_first, e.auto_sport_mode, e.auto_fast_shifts,
                          e.auto_temp_manual, e.auto_switch_weapon_manual, e.free_rev_audio, e.launch_turbo_spool, e.exhaust_pops, e.overrun_burble,
                          e.hud_shift_preview, e.hud_boost_gauge, e.hud_engine_sensors, e.rev_retention, e.shift_throttle_cut})
        CHECK_FALSE(on);
    CHECK(e.auto_hold_gear == HoldGear::Off);
    CHECK(e.engine_braking == EngineBrakeMode::Off);
    CHECK(e.truck_range_splitter == TruckMode::Off);
    CHECK(e.rev_limiter == RevLimiterMode::Stock);
    CHECK(e.launch_control == LaunchMode::Sport);
    CHECK(e.realistic_electric);
    CHECK(e.regen_strength == 0.8f);
}

TEST_CASE("electric: the motor slows the car with the throttle let go") {
    RegenBrake r;
    const auto settle = [&](float strength, float rt, float road) {
        r.reset();
        float v = 0.0f;
        for (int i = 0; i < 100; ++i) v = r.step(strength, rt, road, 0.016f);
        return v;
    };
    CHECK(settle(0.5f, 0.0f, 20.0f) == doctest::Approx(0.25f));
    CHECK(settle(1.0f, 0.0f, 20.0f) == doctest::Approx(0.5f));
    CHECK(settle(0.0f, 0.0f, 20.0f) == 0.0f);
    CHECK(settle(0.5f, 0.10f, 20.0f) == 0.0f);
    CHECK(settle(0.5f, 0.05f, 20.0f) == doctest::Approx(0.125f));
    CHECK(settle(0.5f, 0.0f, 60.0f) == doctest::Approx(0.125f));
    // It never holds the car, so the game never takes it for reverse.
    CHECK(settle(0.5f, 0.0f, 1.5f) == 0.0f);
    CHECK(settle(0.5f, 0.0f, 0.0f) == 0.0f);
    CHECK(settle(0.5f, std::nanf(""), 20.0f) == 0.0f);
    CHECK(settle(0.5f, 0.0f, std::nanf("")) == 0.0f);
    // In smoothly, out at once.
    r.reset();
    CHECK(r.step(0.5f, 0.0f, 20.0f, 0.016f) < 0.05f);
    settle(0.5f, 0.0f, 20.0f);
    CHECK(r.step(0.5f, 1.0f, 20.0f, 0.016f) == 0.0f);
}
