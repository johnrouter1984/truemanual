#include <doctest/doctest.h>

#include <array>
#include <cmath>

#include "core/rpm_match.hpp"

using namespace mt;

namespace {

// Several cars updated each step; every other step the game's word on car 1's engine.
struct Road {
    RpmMatch m;
    std::uint64_t now = 1000;
    std::uint32_t no = 0;
    float t = 0.0f;

    template <class Rpm>
    void run(int steps, Rpm&& rpm, float mine_said = -1.0f) {
        for (int i = 0; i < steps; ++i, now += 8, t += 0.008f) {
            if (i % 2 == 0) ++no;
            const float sample = mine_said >= 0.0f ? mine_said : said;
            for (std::uintptr_t car = 1; car <= 4; ++car) m.update(car, rpm(car, t), sample, no, now);
            said = rpm(1, t);
        }
    }
    float said = 800.0f;
};

float driving(std::uintptr_t car, float t) {
    if (car == 1) return 3000.0f + 1800.0f * std::sin(2.0f * t);
    if (car == 2) return 800.0f;                                  // idling
    if (car == 3) return 3000.0f + 1800.0f * std::sin(1.7f * t);  // another one driving
    return 2500.0f;
}

}  // namespace

TEST_CASE("the player's gearbox is the one whose engine follows the game's word") {
    Road r;
    CHECK(r.m.player(r.now) == 0);
    r.run(125, driving);  // a second
    CHECK(r.m.player(r.now) == 1);
    r.run(5000, driving);
    CHECK(r.m.player(r.now) == 1);
    CHECK(r.m.ruled_out(2));
    CHECK_FALSE(r.m.ruled_out(1));
}

TEST_CASE("standing at idle, the only match is likely, two alike are not") {
    Road r;
    const auto one = [](std::uintptr_t car, float) { return car == 1 ? 800.0f : 1000.0f * static_cast<float>(car); };
    r.run(60, one);
    CHECK(r.m.player(r.now) == 0);
    CHECK(r.m.likely(r.now) == 1);
    Road q;
    q.run(60, [](std::uintptr_t, float) { return 800.0f; });
    CHECK(q.m.likely(q.now) == 0);
    CHECK_FALSE(q.m.ruled_out(1));
}

TEST_CASE("misses don't lose the car; another seat, or its end, does") {
    Road r;
    r.run(250, driving);
    r.run(250, driving, 9000.0f);  // the game's word is off for two seconds
    CHECK(r.m.player(r.now) == 1);
    CHECK(r.m.player(r.now + 1000) == 0);
    r.run(250, driving);
    CHECK(r.m.player(r.now) == 1);
    r.m.seat(5);
    CHECK(r.m.player(r.now) == 0);
}

TEST_CASE("a wrong one gives way to the one that follows") {
    Road r;
    r.run(250, driving);
    REQUIRE(r.m.player(r.now) == 1);
    // The same seat, but now the game speaks of what was car 3.
    r.run(250, [](std::uintptr_t car, float t) { return driving(car == 1 ? 3 : car == 3 ? 1 : car, t); });
    CHECK(r.m.player(r.now) == 1);  // still what `said` follows
    for (int i = 0; i < 250; ++i, r.now += 8, r.t += 0.008f) {
        ++r.no;
        const float three = driving(1, r.t);
        r.m.update(1, driving(3, r.t), three, r.no, r.now);
        r.m.update(3, three, three, r.no, r.now);
    }
    CHECK(r.m.player(r.now) == 3);
}

TEST_CASE("the game's word some updates late, with revs jumping: still found and kept") {
    for (int late = 0; late <= 4; ++late) {
        CAPTURE(late);
        RpmMatch m;
        std::array<float, 8> past{};
        std::uint64_t now = 1000;
        const auto mine = [](float t) {  // to the limiter in 0.3 s, a shift, again
            const float x = std::fmod(t, 0.6f);
            return x < 0.3f ? 1000.0f + 11000.0f * x : 4300.0f - 9000.0f * (x - 0.3f);
        };
        for (int i = 0; i < 1000; ++i, now += 8) {
            const float t = 0.008f * static_cast<float>(i);
            past[static_cast<std::size_t>(i % 8)] = mine(t);
            const float said = past[static_cast<std::size_t>((i + 8 - late) % 8)];
            const auto no = static_cast<std::uint32_t>(i / 3 + 1);
            m.update(1, mine(t), said, no, now);
            m.update(2, 800.0f, said, no, now);
            m.update(3, 2500.0f + 900.0f * std::sin(3.0f * t), said, no, now);
            CHECK(m.player(now) != 2);
            CHECK(m.player(now) != 3);
            if (i > 125) CHECK(m.player(now) == 1);
        }
    }
}
