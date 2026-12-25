#include <doctest/doctest.h>

#include <array>
#include <optional>

#include "core/game_facts.hpp"
#include "core/gear_logic.hpp"

using namespace mt;

namespace {

constexpr float kLimit = game::kOverRevLimit;

// Reverse at 0, first at 1, six forward gears (0..=6).
GearboxView gearbox() {
    GearboxView b;
    b.engaged = 2;
    b.wanted = 2;
    b.count = 7;
    b.highest = 6;
    b.lowest = 0;
    b.reverse = 0;
    b.first = 1;
    return b;
}

// Typical road car: 750 / 6000 rpm, ratios R, 1..6.
constexpr std::array<float, 7> kRatios = {-3.5f, 3.2f, 1.9f, 1.3f, 1.0f, 0.8f, 0.65f};
EngineReading engine(float speed) { return {0.5f, 78.54f, 628.3f, speed}; }

}  // namespace

// ---- Manual-6: shifts_stay_in_the_forward_range_and_refuse_over_rev ---------

TEST_CASE("shifts stay in the forward range and refuse over-rev") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    CHECK(decide(b, -1, 1, kLimit, free) == GearChoice{3, 0});
    CHECK(decide(b, 6, 2, kLimit, free) == GearChoice{6, 0});
    CHECK(decide(b, 1, -3, kLimit, free) == GearChoice{1, 0});
    // Down from 4 to 3 would land at 1.2 of 3rd's top revs: refused.
    auto hot = [](std::int32_t g) -> std::optional<float> { return g == 3 ? 1.2f : 0.6f; };
    CHECK(decide(b, 4, -1, kLimit, hot) == GearChoice{4, 1});
    // Unknown revs: allowed.
    auto unknown = [](std::int32_t) -> std::optional<float> { return std::nullopt; };
    CHECK(decide(b, 4, -1, kLimit, unknown) == GearChoice{3, 0});
    // In reverse (engaged 0), held unknown: starts from first.
    auto r = b;
    r.engaged = 0;
    CHECK(decide(r, -1, 0, kLimit, free) == GearChoice{1, 0});
}

TEST_CASE("a refused downshift does not stop the next one in the same batch from being checked") {
    const auto b = gearbox();
    auto hot = [](std::int32_t g) -> std::optional<float> { return g == 3 ? 1.2f : 0.6f; };
    CHECK(decide(b, 4, -2, kLimit, hot) == GearChoice{4, 2});
}

// ---- Manual-6: limits_keep_reverse_in_first_and_respect_the_games_own -------

TEST_CASE("limits keep reverse in first and respect the game's own") {
    const auto b = gearbox();
    CHECK(limits_for(b, 3) == GearLimits{3, 3});
    CHECK(limits_for(b, 1) == GearLimits{1, 0});
    auto capped = b;
    capped.highest = 2;  // a mission caps the car at second
    CHECK(limits_for(capped, 5) == GearLimits{2, 2});
    auto no_reverse = b;
    no_reverse.reverse = -1;
    CHECK(limits_for(no_reverse, 1) == GearLimits{1, 1});
}

TEST_CASE("limits never invert when the game's own range is odd") {
    auto b = gearbox();
    b.lowest = 4;
    b.highest = 2;  // not sane, but must not crash or invert
    const auto l = limits_for(b, 3);
    CHECK(l.lowest <= l.highest);
}

// ---- Revs prediction (the over-rev rule) ------------------------------------

TEST_CASE("revs after a downshift scale with the ratio") {
    auto b = gearbox();
    b.engaged = 3;  // 3rd (1.3) at 3000 rpm → 2nd (1.9): ≈ 4385 rpm, 0.73 of top
    const auto share = revs_share_after(b, kRatios, engine(314.16f), 2);
    REQUIRE(share.has_value());
    CHECK(*share == doctest::Approx(314.16f * 1.9f / 1.3f / 628.3f));
}

TEST_CASE("decide from the ratio table refuses a money shift") {
    auto b = gearbox();
    b.engaged = 2;  // 2nd (1.9) at 5000 rpm → 1st (3.2): ≈ 8421 rpm, 1.40 of top
    CHECK(decide(b, 2, -1, kLimit, kRatios, engine(523.6f)) == GearChoice{2, 1});
    // At 3000 rpm the same shift lands at ≈ 0.84 of top: allowed.
    CHECK(decide(b, 2, -1, kLimit, kRatios, engine(314.16f)) == GearChoice{1, 0});
}

TEST_CASE("the limit itself is allowed, just above it is not") {
    auto b = gearbox();
    b.engaged = 4;  // ratio 1.0
    const std::array<float, 7> flat = {-3.5f, 3.2f, 1.9f, 1.0f, 1.0f, 0.8f, 0.65f};
    // top = 1 rad/s keeps the arithmetic exact: the share is the speed itself.
    CHECK(decide(b, 4, -1, kLimit, flat, EngineReading{0.5f, 0.5f, 1.0f, kLimit}).refused == 0);
    CHECK(decide(b, 4, -1, kLimit, flat, EngineReading{0.5f, 0.5f, 1.0f, kLimit * 1.01f}).refused == 1);
}

TEST_CASE("untrusted numbers predict nothing") {
    auto b = gearbox();
    b.engaged = 3;
    CHECK_FALSE(revs_share_after(b, kRatios, {0.5f, 0.0f, 628.3f, 300.0f}, 2));  // no idle
    CHECK_FALSE(revs_share_after(b, kRatios, {0.5f, 78.54f, 50.0f, 300.0f}, 2));  // top below idle
    CHECK_FALSE(revs_share_after(b, kRatios, engine(-1.0f), 2));                  // negative speed
    CHECK_FALSE(revs_share_after(b, kRatios, engine(628.3f * 1.6f), 2));          // past 1.5 x top
    b.engaged = 0;                                                                 // in reverse
    CHECK_FALSE(revs_share_after(b, kRatios, engine(300.0f), 1));
    b.engaged = 3;
    CHECK_FALSE(revs_share_after(b, kRatios, engine(300.0f), 0));  // to reverse
    CHECK_FALSE(revs_share_after(b, kRatios, engine(300.0f), 7));  // out of range
}

// ---- Sanity and the driver's gear --------------------------------------------

TEST_CASE("a road car's gearbox is sane; nonsense is not") {
    CHECK(is_sane(gearbox()));
    auto b = gearbox();
    b.count = 1;
    CHECK_FALSE(is_sane(b));
    b = gearbox();
    b.count = 40;
    CHECK_FALSE(is_sane(b));
    b = gearbox();
    b.engaged = 7;
    CHECK_FALSE(is_sane(b));
    b = gearbox();
    b.lowest = 5;
    b.highest = 3;
    CHECK_FALSE(is_sane(b));
}

TEST_CASE("the driver's gear: R, N, then 1..") {
    auto b = gearbox();
    b.engaged = 0;
    CHECK(driver_gear(b) == -1);
    b.engaged = 1;
    CHECK(driver_gear(b) == 1);
    b.engaged = 6;
    CHECK(driver_gear(b) == 6);
    b.reverse = -1;
    b.first = 1;
    b.engaged = 0;
    CHECK(driver_gear(b) == 0);  // below first, not reverse: neutral
}

// ---- reverse_gear: reverse below first, LT never reverses --------------------

TEST_CASE("reverse_gear: down from first is reverse, up from reverse is first") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    CHECK(decide(b, 1, -1, kLimit, free, GearOptions{true}) == GearChoice{0, 0});
    CHECK(decide(b, 0, 1, kLimit, free, GearOptions{true}) == GearChoice{1, 0});
    CHECK(decide(b, 0, 2, kLimit, free, GearOptions{true}) == GearChoice{2, 0});
    CHECK(decide(b, 0, -1, kLimit, free, GearOptions{true}) == GearChoice{0, 0});  // nothing below reverse
    CHECK(decide(b, 3, -5, kLimit, free, GearOptions{true}) == GearChoice{0, 0});
    // Held reverse stays reverse.
    CHECK(decide(b, 0, 0, kLimit, free, GearOptions{true}) == GearChoice{0, 0});
    // Switching to manual while the game is in reverse: starts in reverse.
    auto r = b;
    r.engaged = 0;
    CHECK(decide(r, -1, 0, kLimit, free, GearOptions{true}) == GearChoice{0, 0});
    // Off: first is the bottom, as stock.
    CHECK(decide(b, 1, -1, kLimit, free, GearOptions{}) == GearChoice{1, 0});
}

TEST_CASE("reverse_gear: into reverse is refused while moving") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    CHECK(decide(b, 1, -1, kLimit, free, GearOptions{true, false}) == GearChoice{1, 1});
    // Out of reverse is always allowed.
    CHECK(decide(b, 0, 1, kLimit, free, GearOptions{true, false}) == GearChoice{1, 0});
}

TEST_CASE("reverse_gear: no reverse in the gearbox, first is the bottom") {
    auto b = gearbox();
    b.reverse = -1;
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    CHECK(decide(b, 1, -1, kLimit, free, GearOptions{true}) == GearChoice{1, 0});
    CHECK(limits_for(b, 1, true) == GearLimits{1, 1});
}

TEST_CASE("reverse_gear: limits never open reverse from first; held reverse is locked in") {
    const auto b = gearbox();
    CHECK(limits_for(b, 1, true) == GearLimits{1, 1});
    CHECK(limits_for(b, 3, true) == GearLimits{3, 3});
    CHECK(limits_for(b, 0, true) == GearLimits{0, 0});
    // The game closes reverse (it means to drive forwards, both triggers): still locked in.
    auto closed = b;
    closed.lowest = 1;
    CHECK(limits_for(closed, 0, true) == GearLimits{0, 0});
    // Odd limits for a step: no reason to let go of the gear.
    closed.highest = 0;
    CHECK_FALSE(is_sane(closed));
    CHECK(has_sane_gears(closed));
    CHECK(limits_for(closed, 0, true) == GearLimits{0, 0});
    CHECK(limits_for(closed, 1, true) == GearLimits{1, 1});
}

// ---- neutral_gear: R, N, 1 ----------------------------------------------------

TEST_CASE("neutral_gear: down from first is N, then R; up from R is N, then first") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    const GearOptions both{true, true, true};
    CHECK(decide(b, 1, -1, kLimit, free, both) == GearChoice{kNeutral, 0});
    CHECK(decide(b, kNeutral, -1, kLimit, free, both) == GearChoice{0, 0});
    CHECK(decide(b, 0, 1, kLimit, free, both) == GearChoice{kNeutral, 0});
    CHECK(decide(b, kNeutral, 1, kLimit, free, both) == GearChoice{1, 0});
    CHECK(decide(b, 0, 2, kLimit, free, both) == GearChoice{1, 0});
    CHECK(decide(b, 3, -5, kLimit, free, both) == GearChoice{0, 0});
    CHECK(decide(b, kNeutral, 0, kLimit, free, both) == GearChoice{kNeutral, 0});  // held
}

TEST_CASE("neutral_gear: N is always allowed; N into R only when slow") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    const GearOptions moving{true, false, true};
    CHECK(decide(b, 1, -1, kLimit, free, moving) == GearChoice{kNeutral, 0});
    CHECK(decide(b, kNeutral, -1, kLimit, free, moving) == GearChoice{kNeutral, 1});
}

TEST_CASE("neutral_gear without reverse_gear: N is the bottom") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    const GearOptions neutral_only{false, true, true};
    CHECK(decide(b, 1, -2, kLimit, free, neutral_only) == GearChoice{kNeutral, 0});
    CHECK(decide(b, kNeutral, 1, kLimit, free, neutral_only) == GearChoice{1, 0});
    // Off: neutral held is no gear, start from the gear in.
    CHECK(decide(b, kNeutral, 0, kLimit, free, GearOptions{}) == GearChoice{2, 0});
}

TEST_CASE("neutral holds first, reverse closed; the gauge shows N") {
    auto b = gearbox();
    CHECK(limits_for(b, kNeutral, true) == GearLimits{1, 1});
    CHECK(limits_for(b, kNeutral, false) == GearLimits{1, 1});
    b.engaged = 1;
    CHECK(shown_gear(b, in_neutral(b, kNeutral, false)) == 0);
    CHECK(shown_gear(b, in_neutral(b, 1, false)) == 1);
    b.engaged = 0;
    CHECK(shown_gear(b, in_neutral(b, 0, false)) == -1);
}

TEST_CASE("N to R stays neutral until reverse is in: no flash of 1") {
    auto b = gearbox();
    b.engaged = 1;  // neutral holds first
    bool n = in_neutral(b, kNeutral, false);
    REQUIRE(n);
    n = in_neutral(b, 0, n);  // R asked for, the gearbox still in first
    CHECK(n);
    CHECK(shown_gear(b, n) == 0);
    n = in_neutral(b, 0, n);
    CHECK(n);
    b.engaged = 0;  // reverse in
    n = in_neutral(b, 0, n);
    CHECK_FALSE(n);
    CHECK(shown_gear(b, n) == -1);
}

TEST_CASE("N to 1 is first at once; a gear in first without neutral before is first") {
    auto b = gearbox();
    b.engaged = 1;
    CHECK_FALSE(in_neutral(b, 1, true));
    CHECK_FALSE(in_neutral(b, 0, false));  // 1 to R straight (neutral_gear off): no N shown
}

TEST_CASE("the game changing direction by itself is undone, the driver's own shift is not") {
    auto b = gearbox();
    auto at = [&](std::int32_t engaged, std::int32_t wanted) {
        b.engaged = engaged;
        b.wanted = wanted;
        return b;
    };
    SideKeeper k;
    // Into reverse: first still in while the shift runs, left alone.
    CHECK(k.check(at(1, 1), 7, true) == -1);
    CHECK(k.check(at(1, 0), 7, true) == -1);
    CHECK(k.check(at(0, 0), 7, true) == -1);
    // Both triggers: the game wants first, or puts it in: back to reverse.
    CHECK(k.check(at(0, 1), 7, true) == 0);
    CHECK(k.check(at(1, 1), 7, true) == 0);
    // Shifted up to N or 1: the way out is free again.
    CHECK(k.check(at(0, 0), 7, false) == -1);
    CHECK(k.check(at(0, 1), 7, false) == -1);
    CHECK(k.check(at(1, 1), 7, false) == -1);
    // The brake in first: no reverse. Forward shifts are none of its business.
    CHECK(k.check(at(1, 0), 7, false) == 1);
    CHECK(k.check(at(0, 0), 7, false) == 1);
    CHECK(k.check(at(1, 2), 7, false) == -1);
    CHECK(k.check(at(2, 2), 7, false) == -1);
    CHECK(k.check(at(0, 0), 7, false) == 2);
    // Another car: starts anew.
    CHECK(k.check(at(0, 0), 8, false) == -1);
    b.reverse = -1;
    CHECK(k.check(at(0, 0), 8, false) == -1);
}

TEST_CASE("the game dropping to first at a standstill is undone: no flicker between 1 and 2") {
    auto b = gearbox();
    auto at = [&](std::int32_t engaged, std::int32_t wanted) {
        b.engaged = engaged;
        b.wanted = wanted;
        return b;
    };
    SideKeeper k;
    CHECK(k.check(at(1, 2), 7, false, 2) == -1);  // on its way into 2nd
    CHECK(k.check(at(2, 2), 7, false, 2) == -1);
    CHECK(k.check(at(2, 1), 7, false, 2) == 2);
    CHECK(k.check(at(1, 1), 7, false, 2) == 2);
    CHECK(k.check(at(0, 0), 7, false, 2) == 2);
    CHECK(k.check(at(2, 2), 7, false, 3) == -1);  // the driver's own shift runs
    CHECK(k.check(at(2, 3), 7, false, 3) == -1);
    CHECK(k.check(at(3, 3), 7, false, 3) == -1);
    CHECK(k.check(at(1, 1), 8, false, 3) == -1);  // another car
}

TEST_CASE("without the clutch no gear goes in; only out to neutral") {
    const auto b = gearbox();
    auto free = [](std::int32_t) -> std::optional<float> { return 0.5f; };
    const GearOptions no{true, true, true, false};
    CHECK(decide(b, 2, 1, kLimit, free, no) == GearChoice{2, 0, 1});
    CHECK(decide(b, 2, -1, kLimit, free, no) == GearChoice{2, 0, 1});
    CHECK(decide(b, kNeutral, 1, kLimit, free, no) == GearChoice{kNeutral, 0, 1});
    CHECK(decide(b, kNeutral, -1, kLimit, free, no) == GearChoice{kNeutral, 0, 1});
    CHECK(decide(b, 1, -1, kLimit, free, no) == GearChoice{kNeutral, 0, 0});
    CHECK(decide(b, 0, 1, kLimit, free, no) == GearChoice{kNeutral, 0, 0});
    CHECK(decide(b, b.top(), 1, kLimit, free, no) == GearChoice{b.top(), 0, 0});
    CHECK(decide(b, 0, -1, kLimit, free, no) == GearChoice{0, 0, 0});
}

TEST_CASE("with the clutch in, the road speed says where a downshift lands, not the revs") {
    FreeRevs r;
    // 3rd (ratio 2) at 30 m/s turns the engine at 400 rad/s; its limiter is 700.
    r.update(1, 400, 2, 30, false, 1000);
    CHECK_FALSE(r.free(1000));
    // Clutch in: the revs fall to idle, or are blipped up. Neither counts.
    r.update(1, 80, 2, 30, true, 1100);
    r.update(1, 690, 2, 30, true, 1200);
    CHECK(r.free(1200));
    CHECK(*r.share(3, 30, 700) == doctest::Approx(600.0f / 700.0f));   // 2nd: fine
    CHECK(*r.share(5, 30, 700) == doctest::Approx(1000.0f / 700.0f));  // 1st: far over
    CHECK(*r.share(5, 15, 700) == doctest::Approx(500.0f / 700.0f));   // slowed down first: fine
    // Just let out, the engine isn't with the wheels yet.
    r.update(1, 690, 2, 30, false, 1300);
    CHECK(r.free(1300));
    CHECK(*r.share(3, 30, 700) == doctest::Approx(600.0f / 700.0f));
    r.update(1, 420, 2, 30, false, 1700);
    CHECK_FALSE(r.free(1700));
    // Another car: nothing known yet, so nothing refused.
    r.update(2, 80, 0, 10, true, 1800);
    CHECK_FALSE(r.share(3, 10, 700).has_value());
}
