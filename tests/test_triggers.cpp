#include <doctest/doctest.h>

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

