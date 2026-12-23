#include <doctest/doctest.h>

#include "core/grind_sound.hpp"
#include "core/pad.hpp"
#include "core/pad_source.hpp"
#include "core/config.hpp"
#include "core/gear_logic.hpp"
#include "core/realism.hpp"
#include "core/sound_place.hpp"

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

namespace {
// Seconds until it stalls, -1 = not within `most`.
float stalls_after(StallWatch& s, const StallIn& in, float most = 5.0f) {
    for (float t = 0.01f; t < most; t += 0.01f)
        if (s.update(in, 0.01f) == EngineCmd::KeepOff) return t;
    return -1.0f;
}
StallIn driving(int gear, float speed, float rt, bool own_clutch = false) {
    StallIn in;
    in.driving = true;
    in.gear = gear;
    in.speed = speed;
    in.rt = rt;
    in.idle_speed = 3.5f;
    in.revs = 1.0f;
    in.needs_clutch = own_clutch;
    return in;
}
}  // namespace

TEST_CASE("stalling: braking in 2nd stalls while still rolling, at once") {
    StallWatch s;
    CHECK(stalls_after(s, driving(2, 6.0f, 0.0f)) < 0.0f);
    CHECK(stalls_after(s, driving(2, 2.0f, 0.0f)) < 0.0f);
    const float t = stalls_after(s, driving(2, 1.6f, 0.0f));
    CHECK(t > 0.1f);
    CHECK(t < 0.2f);
}

TEST_CASE("stalling: standing, the car's own clutch saves 1st, N and R; 2nd needs throttle, 3rd never pulls away") {
    for (const int gear : {1, 0, -1}) {
        StallWatch s;
        CHECK(stalls_after(s, driving(gear, 0.0f, 0.0f)) < 0.0f);
    }
    StallWatch a, b, c, d;
    CHECK(stalls_after(a, driving(2, 0.0f, 0.0f)) < 0.5f);
    CHECK(stalls_after(b, driving(2, 0.0f, 0.5f)) < 0.0f);
    StallIn third = driving(3, 0.0f, 1.0f);
    third.revs = 5.0f;
    CHECK(stalls_after(c, third) > 0.0f);
    // Donuts in 3rd: the wheels were spinning already.
    third.speed = 6.0f;
    d.update(third, 0.01f);
    third.speed = 0.5f;
    CHECK(stalls_after(d, third) < 0.0f);
}

TEST_CASE("stalling with the clutch: 1st stalls too, and letting it out needs throttle") {
    StallWatch s;
    StallIn in = driving(1, 0.0f, 0.0f, true);
    in.clutch = true;
    CHECK(stalls_after(s, in) < 0.0f);
    in.clutch = false;  // let out
    const float t = stalls_after(s, in);
    CHECK(t > 0.3f);
    CHECK(t < 0.5f);
    s.reset();
    in.rt = 0.3f;
    CHECK(stalls_after(s, in) < 0.0f);
    s.reset();
    CHECK(stalls_after(s, driving(-1, 0.0f, 0.0f, true)) > 0.0f);
    s.reset();
    CHECK(stalls_after(s, driving(0, 0.0f, 0.0f, true)) < 0.0f);
    s.reset();
    in.rt = 0.0f;
    in.can_stall = false;
    CHECK(stalls_after(s, in) < 0.0f);
}

TEST_CASE("starting: 1st, N or R and the throttle; with the clutch only with it in") {
    StallWatch s;
    s.stop();
    CHECK(s.update(driving(3, 0, 1.0f), 0.01f) == EngineCmd::KeepOff);
    CHECK(s.update(driving(1, 0, 0.0f), 0.01f) == EngineCmd::KeepOff);
    CHECK(s.update(driving(1, 0, 1.0f), 0.01f) == EngineCmd::Restart);
    CHECK_FALSE(s.stalled());
    s.stop();
    for (const int gear : {-1, 0, 1, 4}) CHECK(s.update(driving(gear, 0, 1.0f, true), 0.01f) == EngineCmd::KeepOff);
    StallIn in = driving(4, 0, 0.0f, true);
    in.clutch = true;
    in.driving = false;  // a car just got into: its gearbox isn't found yet
    CHECK(s.update(in, 0.01f) == EngineCmd::KeepOff);
    in.rt = 1.0f;
    CHECK(s.update(in, 0.01f) == EngineCmd::Restart);
}

TEST_CASE("starting: never stuck when the gearbox stands still with the engine") {
    StallWatch s;
    s.stop();
    StallIn in = driving(3, 0.0f, 1.0f);
    in.driving = false;
    CHECK(s.update(in, 0.1f) == EngineCmd::KeepOff);  // the same press: no
    in.rt = 0.0f;
    s.update(in, 0.1f);
    in.rt = 1.0f;
    CHECK(s.update(in, 0.1f) == EngineCmd::Restart);
}

TEST_CASE("the speed a gear idles at: a guess, then learnt, wheelspin aside") {
    IdleSpeed i;
    CHECK(i.in_gear(3.3f) == 0.0f);
    i.update(7, 80, 80, 3.3f, 3.3f, 0, false);
    CHECK(i.in_gear(3.3f) == doctest::Approx(2.2f));
    CHECK(i.in_gear(-3.3f) == doctest::Approx(2.2f));
    CHECK(i.in_gear(1.65f) == doctest::Approx(4.4f));
    // 300 rad/s in 2nd at 12 m/s: idles there at 3.2 m/s.
    for (int n = 0; n < 200; ++n) i.update(7, 300, 80, 1.65f, 3.3f, 12, true);
    CHECK(i.in_gear(1.65f) == doctest::Approx(3.2f).epsilon(0.01));
    for (int n = 0; n < 20; ++n) i.update(7, 600, 80, 1.65f, 3.3f, 12, true);
    CHECK(i.in_gear(1.65f) > 2.8f);
    i.update(8, 80, 80, 3.3f, 3.3f, 0, false);  // another car
    CHECK(i.in_gear(3.3f) == doctest::Approx(2.2f));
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
    CHECK(creep_throttle(2, false, 0, 2.5f, 1, 3.5f) > 0.0f);  // quick enough not to stall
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

TEST_CASE("the grinding noise: a whole .wav, as loud as asked, silent at the end") {
    for (const float revs : {0.0f, 0.5f, 1.0f, -1.0f}) {
        const auto w = grind_wav(0.5f, revs);
        REQUIRE(w.size() > kWavHeader);
        const auto word = [&](std::size_t at) { return static_cast<std::uint32_t>(w[at] | w[at + 1] << 8 | w[at + 2] << 16 | w[at + 3] << 24); };
        CHECK(word(4) == w.size() - 8);
        CHECK(find_samples(w)->at == kWavHeader);
        CHECK(word(40) == w.size() - kWavHeader);
        const auto sample = [&](std::size_t at) { return static_cast<std::int16_t>(w[at] | w[at + 1] << 8); };
        int loudest = 0;
        for (std::size_t at = kWavHeader; at < w.size(); at += 2) loudest = std::max(loudest, std::abs(static_cast<int>(sample(at))));
        CHECK(loudest > 15000);
        CHECK(loudest < 16384);
        CHECK(std::abs(static_cast<int>(sample(w.size() - 2))) < 30);
    }
}

TEST_CASE("which grind: by the revs, trying again, and reverse") {
    CHECK(grind_kind(false, false, 0.12f, false) == GrindKind::Light);
    CHECK(grind_kind(false, false, 0.12f, true) == GrindKind::Normal);
    CHECK(grind_kind(false, false, 0.5f, false) == GrindKind::Normal);
    CHECK(grind_kind(false, false, 0.9f, false) == GrindKind::Hard);
    CHECK(grind_kind(false, false, 0.9f, true) == GrindKind::Hard);
    CHECK(grind_kind(false, true, 0.9f, true) == GrindKind::Light);
    CHECK(grind_kind(true, true, 0.1f, false) == GrindKind::Reverse);
}

TEST_CASE("grinds vary: never the same recording twice running, never the same made-up noise") {
    for (std::uint32_t r = 0; r < 50; ++r) {
        for (std::size_t last = 0; last < 5; ++last) {
            CHECK(pick_other(last, 5, r) < 5);
            CHECK(pick_other(last, 5, r) != last);
        }
        CHECK(pick_other(0, 1, r) == 0);
        CHECK(pick_other(9, 3, r) < 3);
    }
    CHECK(grind_wav(0.5f, 0.5f, 0.2f, 1) != grind_wav(0.5f, 0.5f, 0.2f, 2));
    CHECK(grind_wav(0.5f, 0.5f, 0.2f, 1).size() < grind_wav(0.5f, 0.5f, 0.9f, 1).size());
}

namespace {
// How loud each ear is.
std::array<double, 2> ears(const std::vector<std::uint8_t>& w) {
    std::array<double, 2> sum{};
    for (std::size_t at = kWavHeader; at + 4 <= w.size(); at += 4)
        for (std::size_t c = 0; c < 2; ++c) {
            const double v = static_cast<std::int16_t>(w[at + 2 * c] | w[at + 2 * c + 1] << 8);
            sum[c] += v * v;
        }
    return {std::sqrt(sum[0]), std::sqrt(sum[1])};
}
}  // namespace

TEST_CASE("the grind comes from where the engine is") {
    const auto dry = grind_wav(0.7f, 0.5f, 0.3f);
    const auto front = ears(place_sound(dry, kUsualPlace, 0.7f));
    CHECK(front[0] == doctest::Approx(front[1]).epsilon(0.15));
    const auto left = ears(place_sound(dry, {-5, 3, -1}, 0.7f));
    CHECK(left[0] > 2.0 * left[1]);
    const auto right = ears(place_sound(dry, {5, 3, -1}, 0.7f));
    CHECK(right[1] > 2.0 * right[0]);
    CHECK(ears(place_sound(dry, {0, 20, -1}, 0.7f))[0] < 0.7 * front[0]);
    CHECK(ears(place_sound(dry, kUsualPlace, 0.35f))[0] == doctest::Approx(front[0] / 2).epsilon(0.02));
    CHECK(ears(place_sound(dry, kUsualPlace, 0.0f))[0] == 0.0);
    CHECK(find_samples(place_sound(dry, kUsualPlace, 0.7f)));
    CHECK(place_sound({}, kUsualPlace, 0.7f).empty());
}

TEST_CASE("the camera's view of a place in the world") {
    const float quarter = 1.5707963f;
    auto p = place_from({10, 10, 5}, {0, 0, 0}, {13, 14, 5});  // facing +y
    REQUIRE(p);
    CHECK(p->right == doctest::Approx(3));
    CHECK(p->front == doctest::Approx(4));
    p = place_from({0, 0, 0}, {0, 0, quarter}, {-6, 2, 0});  // turned left, facing -x
    REQUIRE(p);
    CHECK(p->front == doctest::Approx(6));
    CHECK(p->right == doctest::Approx(2));
    p = place_from({0, 0, 3}, {-quarter / 2, 0, 0}, {0, 3, 0});  // looking down at it
    REQUIRE(p);
    CHECK(p->front == doctest::Approx(std::sqrt(18.0f)));
    CHECK(std::abs(p->up) < 0.001f);
    CHECK_FALSE(place_from({0, 0, 0}, {0, 0, 0}, {500, 0, 0}));
    CHECK_FALSE(place_from({0, 0, 0}, {NAN, 0, 0}, {1, 0, 0}));
}

TEST_CASE("recordings: a broken file is left out") {
    const auto full = grind_wav(1.0f, 0.5f, 0.1f);
    CHECK_FALSE(find_samples({}));
    auto cut = full;
    cut.resize(cut.size() / 2);
    CHECK_FALSE(find_samples(cut));
    auto wide = full;
    wide[34] = 24;
    CHECK_FALSE(find_samples(wide));
}

TEST_CASE("reverse tried while rolling wears more the faster it goes") {
    CHECK(reverse_slam_wear(2.0f, 1.0f) == 0.0f);
    CHECK(reverse_slam_wear(3.0f, 1.0f) > 0.0f);
    CHECK(reverse_slam_wear(15.0f, 1.0f) > 2.0f * reverse_slam_wear(3.0f, 1.0f));
    CHECK(reverse_slam_wear(90.0f, 1.0f) == doctest::Approx(0.018f));
    CHECK(reverse_slam_wear(15.0f, 2.0f) == doctest::Approx(2.0f * reverse_slam_wear(15.0f, 1.0f)));
    CHECK(reverse_slam_wear(NAN, 1.0f) == 0.0f);
}

TEST_CASE("reverse lights and clutch roll: a touch of trigger that never works against the car") {
    CHECK(idle_nudge(true, false, 0, 0, true, 0) == kReverseLightTrigger);
    CHECK(idle_nudge(true, false, 0, 0, false, -1) == kReverseLightTrigger);
    CHECK(idle_nudge(true, false, 1, 0, true, 0) == kReverseLightBraked);
    CHECK(idle_nudge(true, false, 1, 0, false, -1) == 0.0f);  // braking
    CHECK(idle_nudge(true, true, 0, 0, false, 1) == 0.0f);    // it would brake
    CHECK(idle_nudge(true, false, 0, 0.5f, false, -1) == 0.0f);
    CHECK(idle_nudge(false, true, 0, 0, true, 0) == kClutchRollTrigger);
    CHECK(idle_nudge(false, true, 0, 0, false, -1) == 0.0f);
    CHECK(idle_nudge(false, true, 0.02f, 0, true, 0) == 0.0f);  // LT only brakes
    CHECK(idle_nudge(false, false, 0, 0, true, 0) == 0.0f);
    // The engine stays at idle, creep and the keyboard aside.
    CHECK(idle_throttle(0.06f, kReverseLightTrigger, 0.0f) == 0.0f);
    CHECK(idle_throttle(0.06f, kReverseLightTrigger, 0.04f) == 0.04f);
    CHECK(idle_throttle(1.0f, kReverseLightTrigger, 0.0f) == 1.0f);
    CHECK(idle_throttle(0.12f, 0.0f, 0.12f) == 0.12f);
}

TEST_CASE("shift throttle cut: only from one forward gear up to another") {
    GearboxView b;
    b.count = 7, b.reverse = 0, b.first = 1;
    CHECK(is_upshift(b, 1, 2));
    CHECK_FALSE(is_upshift(b, 2, 2));
    CHECK_FALSE(is_upshift(b, 3, 2));
    CHECK_FALSE(is_upshift(b, kNeutral, 1));
    CHECK_FALSE(is_upshift(b, 0, 1));
    CHECK_FALSE(is_upshift(b, -1, 3));
    CHECK(parse_config("shift_throttle_cut_ms = 200").config.shift_throttle_cut_ms == 200.0f);
    CHECK(parse_config("shift_throttle_cut_ms = 5").warnings.size() == 1);
    CHECK_FALSE(parse_config("shift_throttle_cut = false").config.shift_throttle_cut);
}
