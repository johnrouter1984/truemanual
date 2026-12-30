#include <doctest/doctest.h>

#include <array>

#include "core/vehicle_tunes.hpp"

using namespace mt;

TEST_CASE("find_vehicle_tune resolves calibrated models via binary search") {
    CHECK(find_vehicle_tune(0u) == nullptr);
    CHECK(find_vehicle_tune(0xDEADBEEFu) == nullptr);

    // Dominator JOAAT (80636076 / 0x04CE68AC): has 6-speed real ratios and curve.
    const auto* dom = find_vehicle_tune(80636076u);
    REQUIRE(dom != nullptr);
    CHECK(dom->gear_scale == doctest::Approx(1.189f));
    CHECK(dom->tq_scale == doctest::Approx(1.9728f));
    CHECK(dom->curve_len > 0u);
    CHECK(dom->ratio_len == 6u);
}

TEST_CASE("compute_tuned_ratios preserves reverse stock and resamples forward spacing") {
    const auto* dom = find_vehicle_tune(80636076u);
    REQUIRE(dom != nullptr);
    const std::array<float, 6> stock = {-3.0f, 3.33f, 2.20f, 1.55f, 1.15f, 0.90f};
    std::array<float, 6> out{};
    const std::size_t n = compute_tuned_ratios(stock.data(), stock.size(), *dom, out.data());
    REQUIRE(n == 6u);
    // Reverse stays untouched at stock.
    CHECK(out[0] == doctest::Approx(-3.0f));
    // Forward gears are strictly descending and preserve exact first/top game spread scaled by gear_scale.
    CHECK(out[1] == doctest::Approx(stock[1] / dom->gear_scale));
    CHECK(out[5] == doctest::Approx(stock[5] / dom->gear_scale));
    for (std::size_t i = 1; i + 1 < n; ++i) {
        CHECK(out[i] > out[i + 1]);
    }
}

TEST_CASE("eval_tune_torque_mult interpolates curve and clamps reverse push") {
    const auto* dom = find_vehicle_tune(80636076u);
    REQUIRE(dom != nullptr);
    const std::array<float, 6> stock = {-4.0f, 1.0f, 0.8f, 0.6f, 0.5f, 0.4f};
    const float low = eval_tune_torque_mult(*dom, 0.0f, stock.data(), stock.size(), false);
    const float mid = eval_tune_torque_mult(*dom, 100.0f, stock.data(), stock.size(), false);
    CHECK(low == doctest::Approx(1.6304f));
    CHECK(mid == doctest::Approx(1.8355f));
    // Reverse gear (gear 0 with negative stock[0] = -4.0 vs forward[0] = 1.0) clamps to <= 0.25.
    const float rev = eval_tune_torque_mult(*dom, 0.0f, stock.data(), stock.size(), true);
    CHECK(rev == doctest::Approx(0.25f));
    // Motorcycle (no negative ratio): gear 0 is 1st gear and keeps full tune.
    const std::array<float, 5> bike = {2.5f, 1.9f, 1.5f, 1.2f, 1.0f};
    CHECK(eval_tune_torque_mult(*dom, 0.0f, bike.data(), bike.size(), true) == doctest::Approx(low));
}

TEST_CASE("TuneMemory has room for every model with a tune") {
    TuneMemory m;
    const std::array<float, 5> stock = {-3.0f, 3.2f, 2.1f, 1.4f, 0.9f};
    for (const auto& t : tunes_data::kTunes) CHECK(m.meet(t.joaat, stock.data(), 5, 400.0f) != nullptr);
}

TEST_CASE("TuneMemory never takes a tuned car for the game's own") {
    TuneMemory m;
    const std::array<float, 5> bad = {-3.0f, 0.0f, 1.5f, 1.0f, 0.8f}, stock = {-3.0f, 3.2f, 2.1f, 1.4f, 0.9f},
                               tuned = {-3.0f, 2.7f, 1.8f, 1.2f, 0.75f};
    CHECK(m.meet(7u, bad.data(), 5, 400.0f) == nullptr);
    CHECK(m.find(7u) == nullptr);
    REQUIRE(m.meet(7u, stock.data(), 5, 420.0f) != nullptr);
    m.gave(7u, tuned.data(), 5, 780.0f);
    // Another car of the model, the first gone before it was put back.
    CHECK(m.meet(7u, tuned.data(), 5, 780.0f)->torque == 420.0f);
    CHECK(m.find(7u)->ratios[1] == 3.2f);
    // The shop gave it a better engine meanwhile.
    CHECK(m.meet(7u, tuned.data(), 5, 500.0f)->torque == 500.0f);
    CHECK(m.find(7u)->ratios[1] == 3.2f);
    // Put back, whatever it has is its own.
    m.put_back(7u);
    CHECK(m.meet(7u, tuned.data(), 5, 780.0f)->torque == 780.0f);
    CHECK(m.find(7u)->ratios[1] == 2.7f);
}
