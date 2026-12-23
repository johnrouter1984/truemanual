#include <doctest/doctest.h>

#include "core/gear_memory.hpp"

using namespace mt;

namespace {
GearboxView car_in(std::int32_t engaged) { return {engaged, engaged, 7, 6, 0, 0, 1}; }
}  // namespace

TEST_CASE("a car is taken over in the gear it was left in, whatever the game put in") {
    GearMemory m;
    for (const std::int32_t left : {0, 1, 3, kNeutral}) {
        m.remember(7, 70, left);
        CHECK(starting_gear(car_in(0), m.recall(7, 70)) == left);
        CHECK(starting_gear(car_in(1), m.recall(7, 70)) == left);
    }
}

TEST_CASE("a car not driven before never starts in a reverse the driver didn't pick") {
    const GearMemory m;
    CHECK(starting_gear(car_in(0), m.recall(7, 70)) == 1);
    CHECK(starting_gear(car_in(2), m.recall(7, 70)) == -1);
}

TEST_CASE("gears are kept by car, and forgotten when cleared") {
    GearMemory m;
    m.remember(7, 70, 0);
    m.remember(8, 80, 2);
    CHECK(m.recall(7, 70) == 0);
    CHECK(m.recall(8, 80) == 2);
    CHECK_FALSE(m.recall(7, 71));  // another model at that address
    CHECK_FALSE(m.recall(0, 0));
    for (std::uintptr_t i = 100; i < 116; ++i) m.remember(i, 1, 1);
    CHECK_FALSE(m.recall(7, 70));  // the oldest go
    m.clear();
    CHECK_FALSE(m.recall(115, 1));
}
