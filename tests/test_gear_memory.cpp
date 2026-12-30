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

TEST_CASE("gears are kept by car, and forgotten for the one driven in automatic") {
    GearMemory m;
    m.remember(7, 70, 0);
    m.remember(8, 80, 2);
    CHECK(m.recall(7, 70) == 0);
    CHECK(m.recall(8, 80) == 2);
    CHECK_FALSE(m.recall(7, 71));  // another model at that address
    CHECK_FALSE(m.recall(0, 0));
    for (std::uintptr_t i = 100; i < 116; ++i) m.remember(i, 1, 1);
    CHECK_FALSE(m.recall(7, 70));  // the oldest go
    m.forget(115);
    CHECK_FALSE(m.recall(115, 1));
    CHECK(m.recall(114, 1) == 1);
    m.remember(200, 1, 3, 5);
    m.forget(201, 5);  // the same car, its gearbox moved
    CHECK_FALSE(m.recall(200, 1, 5));
}

TEST_CASE("another car of the same model at the same address isn't taken for the one that was there") {
    GearMemory m;
    m.remember(7, 70, 4, 1001);
    CHECK(m.recall(7, 70, 1001) == 4);
    CHECK_FALSE(m.recall(7, 70, 1002));
    CHECK(m.recall(7, 70) == 4);  // which car isn't known: the address has to do
    m.remember(7, 70, 5);         // nor does that make it forget which
    CHECK_FALSE(m.recall(7, 70, 1002));
    m.remember(7, 70, 2, 1002);
    CHECK(m.recall(7, 70, 1002) == 2);
    CHECK_FALSE(m.recall(7, 70, 1001));
}

TEST_CASE("a car the game put away and brought back keeps its gear, wherever its gearbox is now") {
    GearMemory m;
    m.remember(7, 70, 3, 1001);
    CHECK(m.recall(9, 70, 1001) == 3);
    m.remember(9, 70, 2, 1001);
    CHECK(m.recall(9, 70, 1001) == 2);
    CHECK_FALSE(m.recall(7, 70));
}
