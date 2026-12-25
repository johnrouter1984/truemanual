#include <doctest/doctest.h>

#include <cmath>

#include "core/triggers.hpp"

using namespace mt;

TEST_CASE("forward gear: triggers pass while moving; LT stopped gives the game nothing") {
    CHECK(map_triggers({0.7f, 0.0f, false, false}) == TriggersOut{0.7f, 0.0f});
    CHECK(map_triggers({0.0f, 0.6f, false, false}) == TriggersOut{0.0f, 0.6f});
    CHECK(map_triggers({0.0f, 0.6f, false, true}) == TriggersOut{0.0f, 0.6f});
    CHECK(map_triggers({0.8f, 0.0f, false, true}) == TriggersOut{0.0f, 0.0f});
}

TEST_CASE("reverse: RT backs up (the game's LT), LT brakes, never drives forwards") {
    CHECK(map_triggers({0.0f, 0.9f, true, true}) == TriggersOut{0.9f, 0.0f});
    CHECK(map_triggers({0.0f, 0.9f, true, false}) == TriggersOut{0.9f, 0.0f});
    // Rolling backwards: LT is the game's RT, which brakes then.
    CHECK(map_triggers({0.5f, 0.0f, true, false}) == TriggersOut{0.0f, 0.5f});
    // Stopped: no RT for the game (it would drive forwards), and no handbrake.
    CHECK(map_triggers({0.5f, 0.0f, true, true}) == TriggersOut{0.0f, 0.0f});
}


TEST_CASE("brake and throttle together: the brake holds, stopped or not (donuts, burnouts)") {
    CHECK(map_triggers({1.0f, 1.0f, false, true}) == TriggersOut{1.0f, 1.0f});
    CHECK(map_triggers({0.6f, 0.8f, false, false}) == TriggersOut{0.6f, 0.8f});
    // In reverse, swapped: the game's LT backs up, its RT brakes.
    CHECK(map_triggers({1.0f, 1.0f, true, true}) == TriggersOut{1.0f, 1.0f});
    CHECK(map_triggers({0.7f, 0.3f, true, true}) == TriggersOut{0.3f, 0.7f});
    // A barely touched throttle is no throttle: the brake alone is cut, stopped.
    CHECK(map_triggers({0.8f, 0.02f, false, true}) == TriggersOut{0.0f, 0.02f});
}

TEST_CASE("rolling against the gear, the brake alone goes to the trigger that brakes that way") {
    // Slid round, rolling backwards in a forward gear: the game's RT brakes, its LT would drive on backwards.
    CHECK(map_triggers({0.8f, 0.0f, false, false, -1}) == TriggersOut{0.0f, 0.8f});
    // Rolling forwards in reverse: the game's LT brakes.
    CHECK(map_triggers({0.8f, 0.0f, true, false, 1}) == TriggersOut{0.8f, 0.0f});
    // Stopped: nothing, as ever.
    CHECK(map_triggers({0.8f, 0.0f, false, true, -1}) == TriggersOut{0.0f, 0.0f});
    // With the gear, unchanged.
    CHECK(map_triggers({0.8f, 0.0f, false, false, 1}) == TriggersOut{0.8f, 0.0f});
    CHECK(map_triggers({0.8f, 0.0f, true, false, -1}) == TriggersOut{0.0f, 0.8f});
    // The throttle pressed too (donuts), or alone: as it was.
    CHECK(map_triggers({1.0f, 1.0f, false, false, -1}) == TriggersOut{1.0f, 1.0f});
    CHECK(map_triggers({0.0f, 0.7f, false, false, -1}) == TriggersOut{0.0f, 0.7f});
}

TEST_CASE("the speed along the way the car faces") {
    CHECK(forward_speed({0.0f, 1.0f, 0.0f}, {3.0f, 10.0f, 0.0f}).value() == doctest::Approx(10.0f));
    CHECK(forward_speed({0.6f, 0.8f, 0.0f}, {-6.0f, -8.0f, 0.0f}).value() == doctest::Approx(-10.0f));
    CHECK(forward_speed({1.0f, 0.0f, 0.0f}, {0.0f, 20.0f, 0.0f}).value() == doctest::Approx(0.0f));  // sideways
    CHECK_FALSE(forward_speed({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}).has_value());
    CHECK_FALSE(forward_speed({0.0f, 1.0f, 0.0f}, {0.0f, std::nanf(""), 0.0f}).has_value());
}

TEST_CASE("which way the car rolls doesn't flicker near a standstill") {
    CHECK(rolling_from(0, 0.9f) == 0);
    CHECK(rolling_from(0, 1.1f) == 1);
    CHECK(rolling_from(1, 0.6f) == 1);
    CHECK(rolling_from(1, 0.4f) == 0);
    CHECK(rolling_from(0, -1.1f) == -1);
    CHECK(rolling_from(-1, -0.6f) == -1);
    CHECK(rolling_from(-1, -0.4f) == 0);
    CHECK(rolling_from(1, -5.0f) == -1);
}

TEST_CASE("the car is held still for the brake alone, nearly stopped, and let go for the throttle") {
    CHECK(hold_brake(false, 0.8f, 0.0f, 0.9f));
    CHECK_FALSE(hold_brake(false, 0.8f, 0.0f, 1.1f));
    CHECK(hold_brake(true, 0.8f, 0.0f, 1.5f));        // a little push: still held
    CHECK_FALSE(hold_brake(true, 0.8f, 0.0f, 2.1f));  // running off: the game's brake again
    CHECK_FALSE(hold_brake(true, 0.0f, 0.0f, 0.0f));
    CHECK_FALSE(hold_brake(true, 1.0f, 1.0f, 0.0f));  // donuts, pulling away
}

TEST_CASE("holding: down to a full stop, either way, and no flicker against a creeping engine") {
    CHECK(hold_speed(0.05f, 0.016f) == 0.0f);
    CHECK(hold_speed(-0.05f, 0.016f) == 0.0f);
    CHECK(hold_speed(1.0f, 0.05f) == doctest::Approx(0.6f));
    CHECK(hold_speed(-1.0f, 0.05f) == doctest::Approx(-0.6f));
    CHECK(hold_speed(1.0f, 0.0f) < 1.0f);  // no frame time: still slows
    // Rolling at 3 m/s, the game's brake then the hold, pushed at 3 m/s2 all along (a steep hill).
    float v = 3.0f;
    bool held = false;
    int changes = 0;
    for (int i = 0; i < 300; ++i) {
        v += 3.0f * 0.016f;
        const bool now = hold_brake(held, 1.0f, 0.0f, std::fabs(v));
        changes += now != held;
        held = now;
        v = held ? hold_speed(v, 0.016f) : v - 8.0f * 0.016f;
    }
    CHECK(changes == 1);
    CHECK(v == 0.0f);
}

TEST_CASE("a car in the air drops; one on a slope only rolls") {
    CHECK_FALSE(dropping({0, 1, 0}, {0, 0, 0}, 0));
    CHECK_FALSE(dropping({0, 0.95f, 0.3f}, {0, 0.95f, 0.3f}, 1));
    CHECK_FALSE(dropping({0, 0.95f, -0.3f}, {0, -0.95f, 0.3f}, -1));
    CHECK(dropping({0, 1, 0}, {0, 0.5f, -0.3f}, 0.5f));  // one step of falling
    CHECK(dropping({0, 1, 0}, {0, 0.5f, 0.8f}, 0.5f));
}

TEST_CASE("the keyboard's pedals come from the game, but never while the pad is used") {
    KeyPedals k;
    using P = KeyPedals::Pedals;
    CHECK(k.update(1, 0, false, false, 1000) == P{1, 0});
    CHECK(k.update(0, 1, false, false, 1010) == P{0, 1});
    CHECK(k.update(0, 1, false, true, 1020) == P{1, 0});  // in reverse the brake key drives
    CHECK(k.update(1, 0, false, true, 1030) == P{0, 1});
    CHECK(k.update(0.25f, 0.1f, false, false, 1040) == P{});  // idle creep, reverse lights
    CHECK(k.update(1, 0, true, false, 1050) == P{});
    CHECK(k.update(1, 0, false, false, 1300) == P{});  // the trigger just let go
    CHECK(k.update(1, 0, false, false, 1350) == P{1, 0});
}
