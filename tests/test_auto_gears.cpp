#include <doctest/doctest.h>

#include "core/auto_gears.hpp"
#include "core/drive_cut.hpp"
#include "core/gear_memory.hpp"
#include "core/shared_state.hpp"
#include "core/widget_layout.hpp"

using namespace mt;

namespace {
GearboxView box(std::int32_t engaged = 1) { return {engaged, engaged, 7, 6, 0, 0, 1}; }
}  // namespace

TEST_CASE("P R N D: one place a press, and it ends at P and D") {
    const auto b = box();
    std::int32_t held = b.first;
    const auto press = [&](std::int32_t by, bool slow = true) {
        const auto c = select_prnd(b, held, by, slow);
        held = c.gear;
        return c.refused;
    };
    press(1);
    CHECK(held == b.first);
    press(-1);
    CHECK(held == kNeutral);
    press(-1);
    CHECK(held == b.reverse);
    press(-1);
    CHECK(held == kPark);
    press(-1);
    CHECK(held == kPark);
    press(3);
    CHECK(held == b.first);
}

TEST_CASE("P R N D: neither R nor P goes in on the move, N always does") {
    const auto b = box(4);
    const auto n = select_prnd(b, b.first, -1, false);
    CHECK(n.gear == kNeutral);
    CHECK(n.refused == 0);
    const auto r = select_prnd(b, kNeutral, -1, false);
    CHECK(r.gear == kNeutral);
    CHECK(r.refused == 1);
    CHECK(select_prnd(b, b.reverse, -1, false).gear == b.reverse);
}

TEST_CASE("P R N D: taken over from the gear in; a car without reverse has no R") {
    CHECK(select_prnd(box(0), -1, 0, true).gear == 0);
    CHECK(select_prnd(box(5), -1, 0, true).gear == 1);
    GearboxView b{0, 0, 5, 4, 0, -1, 0};
    CHECK(select_prnd(b, kNeutral, -1, true).gear == kPark);
    CHECK(select_prnd(b, kPark, 1, true).gear == kNeutral);
    // The game's own limits closed to forwards while it means to back up.
    CHECK(forward_limits({0, 0, 7, 0, 0, 0, 1}) == GearLimits{1, 1});
    CHECK(forward_limits(box(3)) == GearLimits{6, 1});
}

TEST_CASE("automatic: a gear held off the throttle, and hurried shifts") {
    CHECK(coasting_limits(HoldGear::LockGear, box(4), 0.0f, 20.0f, 0.6f) == GearLimits{4, 4});
    CHECK_FALSE(coasting_limits(HoldGear::Off, box(4), 0.0f, 20.0f, 0.6f));
    CHECK_FALSE(coasting_limits(HoldGear::LockGear, box(4), 0.5f, 20.0f, 0.6f));
    CHECK_FALSE(coasting_limits(HoldGear::LockGear, box(4), 0.0f, 2.0f, 0.6f));
    CHECK(coasting_limits(HoldGear::LockGear, box(4), 0.0f, 20.0f, 0.2f)->lowest < 4);  // slow enough for a lower one
    CHECK(coasting_limits(HoldGear::NoUpshift, box(4), 0.0f, 20.0f, 0.6f)->lowest < 4);
    CHECK(coasting_limits(HoldGear::NoUpshift, box(4), 0.0f, 20.0f, 0.6f)->highest == 4);
    CHECK_FALSE(coasting_limits(HoldGear::LockGear, box(0), 0.0f, 20.0f, 0.6f));  // reverse

    FastShift f;
    GearboxView b = box(2);
    CHECK(f.next(b, 0.5f, 0.97f, 1000) == -1);
    b.wanted = 4;
    CHECK(f.next(b, 0.5f, 0.80f, 1000) == -1);  // up: near the redline only
    CHECK(f.next(b, 0.5f, 0.97f, 1000) == 3);
    b.engaged = 3;
    CHECK(f.next(b, 0.5f, 0.97f, 1050) == -1);
    CHECK(f.next(b, 0.5f, 0.97f, 1210) == 4);
    b.engaged = 4;
    b.wanted = 3;
    CHECK(f.next(b, 0.5f, 0.6f, 2000) == -1);  // down: only when floored
    CHECK(f.next(b, 0.9f, 0.6f, 2000) == 3);
    b.wanted = b.reverse;
    CHECK(f.next(b, 0.9f, 0.6f, 3000) == -1);
}

TEST_CASE("P R N D S: S comes after D, on the move too, and only where it is on") {
    const auto b = box(4);
    CHECK(select_prnd(b, b.first, 1, false).gear == b.first);
    CHECK(select_prnd(b, b.first, 1, false, true).gear == kSport);
    CHECK(select_prnd(b, kSport, 1, false, true).gear == kSport);
    CHECK(select_prnd(b, kSport, 0, false, true).gear == kSport);
    CHECK(select_prnd(b, kSport, -1, false, true).gear == b.first);
    CHECK(select_prnd(b, kSport, -2, false, true).gear == kNeutral);
    CHECK(select_prnd(b, kPark, 9, true, true).gear == kSport);
    CHECK(select_prnd(b, kSport, 0, false, false).gear == b.first);  // switched off in it
    CHECK(select_prnd(b, kNeutral, 1, false, true).gear == b.first);
    CHECK(toggle_park(b, kSport, false).gear == kSport);  // on the move P is refused
    CHECK(starting_gear(b, kSport) == b.first);
    CHECK(starting_gear(b, kPark) == b.first);
}

TEST_CASE("held to the redline") {
    RedlineHold h;
    const auto b = box(3);
    CHECK(h.step(b, 0.0f, 0.0f, 20.0f, 0.5f, 1000));           // throttle let go
    CHECK(h.step(b, 0.6f, 0.0f, 20.0f, 0.80f, 1010));
    CHECK(h.step(b, 0.6f, 0.0f, 20.0f, 0.90f, 1100));
    CHECK_FALSE(h.step(b, 0.6f, 0.0f, 20.0f, 0.98f, 1200));
    CHECK_FALSE(h.step(b, 0.6f, 0.0f, 20.0f, 0.90f, 1250));    // the next gear is going in
    CHECK(h.step(box(4), 0.6f, 0.0f, 20.0f, 0.75f, 1300));
    CHECK_FALSE(h.step(b, 0.6f, 0.5f, 20.0f, 0.75f, 1400));    // braking
    CHECK_FALSE(h.step(b, 0.6f, 0.0f, 2.0f, 0.75f, 1500));     // hardly moving
    CHECK_FALSE(h.step(box(6), 0.6f, 0.0f, 20.0f, 0.75f, 1500));  // the top one
    CHECK_FALSE(h.step(box(0), 0.6f, 0.0f, 20.0f, 0.75f, 1500));  // reverse
    // An engine that never gets there isn't held for good.
    RedlineHold weak;
    std::uint64_t t = 5000;
    CHECK(weak.step(b, 1.0f, 0.0f, 30.0f, 0.88f, t));
    CHECK(weak.step(b, 1.0f, 0.0f, 30.0f, 0.881f, t + 500));
    CHECK_FALSE(weak.step(b, 1.0f, 0.0f, 30.0f, 0.882f, t + 800));
    // First, gently: not all the way.
    RedlineHold first;
    CHECK(first.step(box(1), 0.3f, 0.0f, 6.0f, 0.65f, 1000));
    CHECK_FALSE(first.step(box(1), 0.3f, 0.0f, 8.0f, 0.75f, 1100));
}

TEST_CASE("back to first as the car comes to a stop") {
    CHECK(drops_to_first(3, 1, 0.5f, 6.0f));
    CHECK_FALSE(drops_to_first(3, 1, 6.0f, 6.0f));
    CHECK_FALSE(drops_to_first(1, 1, 0.0f, 6.0f));
    CHECK_FALSE(drops_to_first(kNeutral, 1, 0.0f, 0.0f));
}

TEST_CASE("truck ranges: always from the game's own final drive, and back to it") {
    FinalDrives f;
    const float low = f.apply(0x1000, 4.0f, 1.55f);
    CHECK(low == doctest::Approx(6.2f));
    CHECK(f.apply(0x1000, low, 1.55f) == doctest::Approx(6.2f));
    const float split = f.apply(0x1000, low, 0.88f);
    CHECK(split == doctest::Approx(3.52f));
    CHECK(f.has(0x1000));
    CHECK(f.apply(0x1000, split, 1.0f) == doctest::Approx(4.0f));
    CHECK_FALSE(f.has(0x1000));
    // The address is another car's now.
    f.apply(0x2000, 4.0f, 1.55f);
    CHECK(f.apply(0x2000, 3.0f, 1.0f) == doctest::Approx(3.0f));
    CHECK(f.apply(0x3000, 0.0f, 1.55f) == 0.0f);
    // Trucks that went while in low range don't keep the next ones out of it.
    for (std::uintptr_t truck = 0x10000; truck < 0x20000; truck += 0x1000) {
        const float in_low = f.apply(truck, 4.0f, 1.55f);
        CHECK(in_low == doctest::Approx(6.2f));
        CHECK(f.apply(truck, in_low, 1.55f) == doctest::Approx(6.2f));
    }
    CHECK(f.apply(0x1F000, 6.2f, 1.0f) == doctest::Approx(4.0f));
}

TEST_CASE("a slipping clutch gives back only what it took") {
    const Slip s{0x1000, kFullDrive, 1.0f, 1.0f, 0.4f};
    CHECK(s.restores(0x1000, kDriveFading));
    CHECK_FALSE(s.restores(0x1000, kNoDrive));
    CHECK_FALSE(s.restores(0x2000, kDriveFading));
}

TEST_CASE("the selector maps the pedals as manual does, and P holds the car") {
    SharedState s;
    s.set_automatic(true);
    CHECK(s.selecting());
    CHECK(s.lever());
    s.in_vehicle.store(static_cast<std::int8_t>(InVehicle::Yes));
    s.player.store(1);
    s.player_seen_ms.store(1000);
    s.road_speed_ms.store(1000);
    CHECK_FALSE(s.wants_hold(1000));
    s.parked.store(true);
    CHECK(s.wants_hold(1000));
    s.road_speed.store(5.0f);
    CHECK_FALSE(s.wants_hold(1000));
    s.road_speed.store(0.0f);
    s.set_manual();
    CHECK(s.by_hand());
    CHECK_FALSE(s.parked.load());
    CHECK_FALSE(s.wants_hold(1000));
    s.scooter.store(true);
    CHECK_FALSE(s.lever());
}

TEST_CASE("widgets: beside the gauge, on the screen, never over it or each other") {
    for (const auto& [x, y] : {std::pair{18.5f, 96.5f}, {84.0f, 96.5f}, {50.0f, 50.0f}}) {
        for (const float vw : {1920.0f, 3840.0f, 2560.0f}) {
            const float vh = vw * 9.0f / 16.0f;
            Config c;
            const GaugeBox g = gauge_box(vw, vh, 150.0f, x, y);
            WidgetsShown all;
            all.fill(true);
            const auto at = lay_widgets(vw, vh, g, c, all);
            const auto apart = [](const WidgetBox& a, const WidgetBox& b) {
                return a.x + a.w <= b.x + 0.1f || b.x + b.w <= a.x + 0.1f || a.y + a.h <= b.y + 0.1f || b.y + b.h <= a.y + 0.1f;
            };
            const WidgetBox gauge{g.left, g.top, kGaugeBoxW * g.unit, kGaugeBoxH * g.unit};
            for (std::size_t i = 0; i < at.size(); ++i) {
                CAPTURE(i);
                CHECK(at[i].x >= 0.0f);
                CHECK(at[i].x + at[i].w <= vw);
                CHECK(at[i].y >= g.top - 1.0f);  // nothing above the gauge
                CHECK(apart(at[i], gauge));
                for (std::size_t k = 0; k < i; ++k) CHECK(apart(at[i], at[k]));
            }
            c.widget_x[0] = 40.0f;
            c.widget_y[0] = 100.0f;
            const auto own = lay_widgets(vw, vh, g, c, all);
            CHECK(own[0].x == doctest::Approx(0.4f * vw));
            CHECK(own[0].y + own[0].h == doctest::Approx(vh));
        }
    }
}

TEST_CASE("P R N D: the key for P goes to P and from there to D") {
    CHECK(toggle_park(box(3), 1, true).gear == kPark);
    CHECK(toggle_park(box(3), kPark, true).gear == box(3).first);
    CHECK(toggle_park(box(3), kPark, false).gear == box(3).first);
    const auto fast = toggle_park(box(3), 1, false);
    CHECK(fast.gear == 1);
    CHECK(fast.refused == 1);
}
