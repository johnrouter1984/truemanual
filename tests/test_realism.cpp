#include <doctest/doctest.h>

#include "core/pad.hpp"
#include "core/pad_source.hpp"
#include "core/realism.hpp"

using namespace mt;

TEST_CASE("engine wear: only after a while on the limiter, and dips don't start it over") {
    RedlineWear w;
    float lost = 0.0f;
    for (int i = 0; i < 240; ++i) lost += w.update(7000, 7000, 1.0f, 0.01f);
    CHECK(lost == 0.0f);
    lost += w.update(6000, 7000, 1.0f, 0.01f);
    for (int i = 0; i < 100; ++i) lost += w.update(7000, 7000, 1.0f, 0.01f);
    CHECK(lost > 0.002f);
    CHECK(lost < 0.005f);
    for (int i = 0; i < 1000; ++i) w.update(3000, 7000, 1.0f, 0.01f);
    CHECK(w.update(7000, 7000, 1.0f, 0.01f) == 0.0f);
    CHECK(w.update(7000, 0.0f, 1.0f, 0.01f) == 0.0f);
}

TEST_CASE("engine wear: downshifts, and never below the floor") {
    CHECK(downshift_wear(0, 0.9f, 1.0f) == 0.0f);
    CHECK(downshift_wear(1, 0.0f, 1.0f) == doctest::Approx(0.002f));
    CHECK(downshift_wear(0, 1.15f, 2.0f) == doctest::Approx(0.02f));
    CHECK(worn_health(0.5f, 0.1f) == doctest::Approx(0.4f));
    CHECK(worn_health(0.15f, 0.1f) == doctest::Approx(kWearFloor));
    CHECK(worn_health(0.05f, 0.1f) == doctest::Approx(0.05f));
}

TEST_CASE("stalling: standing in 2nd stalls, 1st and neutral don't, the throttle in 1st starts it") {
    StallWatch s;
    StallIn in{true, true, false, 2, 0.0f, 0.0f};
    CHECK(s.update(in, 0.3f) == EngineCmd::None);
    CHECK(s.update(in, 0.31f) == EngineCmd::KeepOff);
    CHECK(s.stalled());
    in.rt = 1.0f;
    CHECK(s.update(in, 0.01f) == EngineCmd::KeepOff);
    in.gear = 1;
    CHECK(s.update(in, 0.01f) == EngineCmd::Restart);
    CHECK_FALSE(s.stalled());
    in.rt = 0.0f;
    for (const int gear : {1, 0, -1}) {
        in.gear = gear;
        for (int i = 0; i < 50; ++i) CHECK(s.update(in, 0.1f) == EngineCmd::None);
    }
}

TEST_CASE("stalling: never stuck when the gearbox stands still with the engine") {
    StallWatch s;
    StallIn in{true, true, false, 3, 0.0f, 1.0f};
    for (int i = 0; i < 10; ++i) s.update(in, 0.1f);
    REQUIRE(s.stalled());
    in.driving = false;
    CHECK(s.update(in, 0.1f) == EngineCmd::KeepOff);  // the same press: no
    in.rt = 0.0f;
    s.update(in, 0.1f);
    in.rt = 1.0f;
    CHECK(s.update(in, 0.1f) == EngineCmd::Restart);
}

TEST_CASE("idle creep: 1st, 2nd and reverse, none with the brake or the clutch or at speed") {
    CHECK(creep_throttle(1, false, 0, 0, 1) == doctest::Approx(kCreepTrigger));
    CHECK(creep_throttle(2, false, 0, 0, 1) > 0.0f);
    CHECK(creep_throttle(-1, false, 0, 0, 1) > 0.0f);
    CHECK(creep_throttle(3, false, 0, 0, 1) == 0.0f);
    CHECK(creep_throttle(0, false, 0, 0, 1) == 0.0f);
    CHECK(creep_throttle(1, true, 0, 0, 1) == 0.0f);
    CHECK(creep_throttle(1, false, 0.02f, 0, 1) == 0.0f);
    CHECK(creep_throttle(1, false, 0, 2.2f, 1) == 0.0f);
    CHECK(creep_throttle(1, false, 0, 0, 2) <= kCreepMaxTrigger);
    CHECK(add_creep({0, 0.5f}, false, 0.16f) == TriggersOut{0, 0.5f});
    CHECK(add_creep({0, 0}, true, 0.1f) == TriggersOut{0.1f, 0});
}

TEST_CASE("the pad's source: SDL3 unless the game gets input SDL3 had none of") {
    PadSource p;
    // A pad through SDL3: GameInput shows the same input a little later.
    for (std::uint64_t t = 1000; t < 9000; t += 10) {
        p.sdl_active(t);
        CHECK_FALSE(p.gameinput_reads(true, t + 5));
    }
    CHECK_FALSE(p.gameinput_reads(true, 9100));
    CHECK_FALSE(p.gameinput_reads(false, 9500));
    // One stale reading after a stutter.
    CHECK_FALSE(p.gameinput_reads(true, 12000));
    CHECK_FALSE(p.gameinput_reads(false, 12400));
    // A pad SDL3 doesn't have.
    bool ours = false;
    for (std::uint64_t t = 20000; t < 20200; t += 8) ours = p.gameinput_reads(true, t);
    CHECK(ours);
    CHECK(p.gameinput());
    CHECK(p.gameinput_reads(false, 30000));
}

TEST_CASE("GameInput is only looked for when SDL3 is silent while driving") {
    CHECK_FALSE(wants_gameinput(true, 10, 0, 1000, 2000));
    CHECK(wants_gameinput(true, 10, 0, 1000, 3000));
    CHECK_FALSE(wants_gameinput(true, 10, 9000, 1000, 10000));
    CHECK_FALSE(wants_gameinput(false, 10, 0, 1000, 90000));
    CHECK_FALSE(wants_gameinput(true, 1, 0, 1000, 90000));
    CHECK(wants_gameinput(true, 10, 500, 1000, 21000));
}

TEST_CASE("GameInput's buttons map both ways") {
    for (int i = 0; i < 14; ++i) {
        const std::uint32_t bit = 1u << i;
        CHECK(gameinput_to_pad_buttons(bit) != 0);
        CHECK(pad_to_gameinput_buttons(gameinput_to_pad_buttons(bit)) == bit);
    }
}
