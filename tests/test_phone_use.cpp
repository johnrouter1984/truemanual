#include <doctest/doctest.h>

#include "core/phone_use.hpp"

using namespace mt;
using namespace mt::button;

TEST_CASE("the phone by its buttons: from D-pad up until it goes unused") {
    PhoneKeys p;
    CHECK_FALSE(p.update(kB, true, 1000));  // a shift
    CHECK_FALSE(p.update(0, true, 1100));
    CHECK(p.update(kUp, true, 2000));
    CHECK(p.opened() == 2000);
    CHECK(p.update(0, true, 9000));
    CHECK(p.update(kA, true, 9500));  // an app
    CHECK(p.update(0, true, 17000));
    CHECK(p.update(kB, true, 17400));  // back: this press is the phone's
    CHECK(p.update(0, true, 19800));
    CHECK_FALSE(p.update(0, true, 19900));
    CHECK_FALSE(p.update(kB, true, 20000));
    CHECK_FALSE(p.update(kUp, false, 21000));  // on foot
    CHECK(p.opened() == 2000);
}

TEST_CASE("the phone by the game: whatever changes with its button, until it is back") {
    PhoneSignal p;
    std::uint64_t now = 1000, opened = 0;
    const auto run = [&](PhoneSignal::Values v, int ms, bool busy = false) {
        bool open = false;
        for (int t = 0; t < ms; t += 20, now += 20) open = p.update(v, opened, busy, now);
        return open;
    };
    CHECK_FALSE(run({0, 1, 5}, 1000));
    CHECK_FALSE(run({0, 0, 5}, 1000));  // changes without the button: nothing
    opened = now;
    CHECK_FALSE(run({0, 0, 5}, 300));
    CHECK(run({0, 0, 7}, 1000));
    CHECK(run({0, 1, 8}, 60000));
    CHECK_FALSE(p.proven());
    CHECK_FALSE(run({0, 1, 5}, 100));
    CHECK(p.proven());
    // One that stays changed while really driving on is about something else.
    run({0, 1, 5}, 1000);
    opened = now;
    CHECK(run({0, 1, 9}, 5000, true));
    CHECK_FALSE(run({0, 1, 9}, 6000, true));
    CHECK_FALSE(p.proven());
    opened = now;
    CHECK_FALSE(run({0, 1, 5}, 1000));
}
