#include <doctest/doctest.h>

#include "core/drive_cut.hpp"

using namespace mt;

namespace {

// One gearbox update as the plugin does it: the game's state back, then the cut.
void step(DriveSaves& saves, std::uintptr_t car, std::int32_t& field, bool cut) {
    if (std::int32_t own = 0; saves.take(car, own)) field = drive_to_restore(field, own);
    if (cut && field != kNoDrive) {
        saves.save(car, field);
        field = kNoDrive;
    }
}

}  // namespace

TEST_CASE("the drive is cut and comes back") {
    DriveSaves saves;
    std::int32_t field = 1;
    for (int i = 0; i < 5; ++i) step(saves, 7, field, true);
    CHECK(field == kNoDrive);
    step(saves, 7, field, false);
    CHECK(field == 1);
}

TEST_CASE("the engine stopped and started while the drive is cut: no car left without drive") {
    DriveSaves saves;
    std::int32_t field = 0;
    step(saves, 7, field, true);
    { std::int32_t gone = 0; saves.take(7, gone); }  // parked
    field = kNoDrive;             // the game's own, engine off
    step(saves, 7, field, true);  // back in, still in neutral or on the brake
    field = 0;                    // the engine starts
    step(saves, 7, field, true);
    CHECK(field == kNoDrive);
    step(saves, 7, field, false);
    CHECK(field == 0);
}

TEST_CASE("another car taken before the last one is updated again: both get their drive back") {
    DriveSaves saves;
    std::int32_t a = 0, b = 2;
    step(saves, 7, a, true);
    step(saves, 8, b, true);
    step(saves, 7, a, false);
    step(saves, 8, b, false);
    CHECK(a == 0);
    CHECK(b == 2);
    // Cars that are gone don't use the places up.
    for (std::uintptr_t car = 100; car < 120; ++car) {
        std::int32_t gone = 0;
        step(saves, car, gone, true);
    }
    step(saves, 7, a, true);
    step(saves, 7, a, false);
    CHECK(a == 0);
}

TEST_CASE("a car stuck without drive is freed, a shift or a driving car is left alone") {
    StuckDrive s;
    std::uint64_t now = 1000;
    // Updated every 10 ms for `ms`: how often it was freed.
    const auto run = [&](std::uintptr_t car, bool wants, std::int32_t drive, int ms) {
        int freed = 0;
        for (int t = 0; t < ms; t += 10, now += 10) freed += s.check(car, wants, drive, now);
        return freed;
    };
    CHECK(run(7, true, kFullDrive, 500) == 0);
    CHECK(run(7, true, kNoDrive, 900) == 0);
    CHECK(run(7, true, kNoDrive, 200) == 1);
    CHECK(run(7, true, kFullDrive, 500) == 0);
    for (int shift = 0; shift < 5; ++shift) {
        CHECK(run(7, true, kNoDrive, 300) == 0);
        CHECK(run(7, true, kDriveFading, 300) == 0);
        CHECK(run(7, true, 1, 100) == 0);
    }
    CHECK(run(7, false, kNoDrive, 5000) == 0);  // no throttle, neutral, the brake
    CHECK(run(7, true, kNoDrive, 600) == 0);
    now += 5000;  // paused in a shift: that time doesn't count
    CHECK(run(7, true, kNoDrive, 600) == 0);
    CHECK(run(8, true, kNoDrive, 600) == 0);  // another car
}
