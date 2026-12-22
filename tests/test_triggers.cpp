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
