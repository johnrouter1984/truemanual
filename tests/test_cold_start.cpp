#include <doctest/doctest.h>

#include "core/cold_start.hpp"

using namespace mt;

namespace {
const auto on = [] { return true; };
const auto off = [] { return false; };
}  // namespace

TEST_CASE("cold start: a car found dead is, though its engine starts while getting in") {
    ColdStart<int> c;
    c.approach(7, off);
    c.approach(7, on);
    CHECK(c.at_wheel(7, on) == true);
    CHECK_FALSE(c.at_wheel(7, on));  // told once
}

TEST_CASE("cold start: a running car, one's own or a stolen one, isn't") {
    ColdStart<int> c;
    c.approach(7, on);
    c.approach(7, off);  // the driver pulled out
    CHECK(c.at_wheel(7, off) == false);
}

TEST_CASE("cold start: each time in is looked at anew") {
    ColdStart<int> c;
    c.approach(7, off);
    CHECK(c.at_wheel(7, on) == true);
    c.approach(7, on);  // getting out, the engine left running
    c.away();
    c.approach(7, on);
    CHECK(c.at_wheel(7, on) == false);
    c.approach(7, on);  // getting out, and now it shuts off
    c.away();
    c.approach(7, off);
    CHECK(c.at_wheel(7, on) == true);
    // Turned away from one car, into another.
    c.approach(7, off);
    c.approach(8, on);
    CHECK(c.at_wheel(8, on) == false);
}

TEST_CASE("cold start: already sitting there when first looked at") {
    ColdStart<int> c;
    CHECK(c.at_wheel(7, on) == false);
    ColdStart<int> d;
    CHECK(d.at_wheel(7, off) == true);
}
