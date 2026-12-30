#include "core/electric.hpp"

#include <doctest/doctest.h>

using namespace mt;

namespace {
const auto kNoRevs = [](std::int32_t) { return std::optional<float>{}; };
GearboxView box(int forward, int engaged) { return {engaged, engaged, forward + 1, forward, 0, 0, 1}; }
}  // namespace

TEST_CASE("electric: R, N and 1, however many gears the game gives it") {
    for (const int gears : {1, 2, 6}) {
        for (int engaged = 1; engaged <= gears; ++engaged) {
            const GearboxView b = one_speed_view(box(gears, engaged));
            const GearOptions opt{true, true, true, true};
            CHECK(decide(b, 1, 1, 1.15f, kNoRevs, opt).gear == 1);
            CHECK(decide(b, 1, 3, 1.15f, kNoRevs, opt).gear == 1);
            CHECK(decide(b, 1, -1, 1.15f, kNoRevs, opt).gear == kNeutral);
            CHECK(decide(b, 1, -2, 1.15f, kNoRevs, opt).gear == 0);
            CHECK(decide(b, 0, 2, 1.15f, kNoRevs, opt).gear == 1);
            // Held or left in a higher gear before it was known to be electric.
            CHECK(decide(b, 4, 0, 1.15f, kNoRevs, opt).gear == 1);
            CHECK(decide(b, -1, 0, 1.15f, kNoRevs, opt).gear == 1);
            CHECK(shown_gear(b, false) == 1);
        }
    }
    CHECK(shown_gear(one_speed_view(box(6, 0)), false) == -1);
}

TEST_CASE("electric: no clutch, no stalling, no wear, whatever is set; the rest stays") {
    Config c;
    c.use_clutch = c.clutch_needed = c.stall_engine = c.jake_brake = c.auto_downshift_first = true;
    c.truck_range_splitter = TruckMode::Always;
    c.rev_limiter = RevLimiterMode::Hard;
    c.launch_control = LaunchMode::Sport;
    c.regen_strength = 0.8f;
    const Config e = electric_version(c);
    CHECK_FALSE(clutch_in_use(e));
    CHECK_FALSE(clutch_required(e));
    CHECK_FALSE(e.stall_engine);
    CHECK_FALSE(e.engine_damage);
    CHECK_FALSE(e.jake_brake);
    CHECK_FALSE(e.auto_downshift_first);
    CHECK(e.truck_range_splitter == TruckMode::Off);
    CHECK(e.rev_limiter == RevLimiterMode::Stock);
    CHECK(e.launch_control == LaunchMode::Sport);
    CHECK(e.idle_creep == c.idle_creep);
    CHECK(e.realistic_electric);
    CHECK(e.regen_strength == 0.8f);
}

TEST_CASE("electric: the motor slows the car with the throttle let go") {
    RegenBrake r;
    const auto settle = [&](float strength, float rt, float road) {
        r.reset();
        float v = 0.0f;
        for (int i = 0; i < 100; ++i) v = r.step(strength, rt, road, 0.016f);
        return v;
    };
    CHECK(settle(0.5f, 0.0f, 20.0f) == doctest::Approx(0.25f));
    CHECK(settle(1.0f, 0.0f, 20.0f) == doctest::Approx(0.5f));
    CHECK(settle(0.0f, 0.0f, 20.0f) == 0.0f);
    CHECK(settle(0.5f, 0.10f, 20.0f) == 0.0f);
    CHECK(settle(0.5f, 0.05f, 20.0f) == doctest::Approx(0.125f));
    CHECK(settle(0.5f, 0.0f, 60.0f) == doctest::Approx(0.125f));
    // It never holds the car, so idle creep still rolls it and the game never takes it for reverse.
    CHECK(settle(0.5f, 0.0f, 1.5f) == 0.0f);
    CHECK(settle(0.5f, 0.0f, 0.0f) == 0.0f);
    CHECK(settle(0.5f, std::nanf(""), 20.0f) == 0.0f);
    CHECK(settle(0.5f, 0.0f, std::nanf("")) == 0.0f);
    // In smoothly, out at once.
    r.reset();
    CHECK(r.step(0.5f, 0.0f, 20.0f, 0.016f) < 0.05f);
    settle(0.5f, 0.0f, 20.0f);
    CHECK(r.step(0.5f, 1.0f, 20.0f, 0.016f) == 0.0f);
}
