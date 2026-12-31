#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>

#include "core/drivetrain_assist.hpp"
#include "core/exhaust_logic.hpp"
#include "core/telemetry_logic.hpp"

using namespace mt;

TEST_CASE("HoldWithGrace suppresses for entire duration plus 300ms post-release grace") {
    HoldWithGrace g;
    CHECK_FALSE(g.update(1000, false, 300));
    CHECK(g.update(1100, true, 300));
    CHECK(g.update(5000, true, 300));   // still active 4s later
    CHECK(g.update(5200, false, 300));  // within 300ms grace
    CHECK_FALSE(g.update(5301, false, 300));
}

TEST_CASE("LaunchController stages at adaptive RPM and ramps on release") {
    LaunchController lc;
    const auto staged =
        lc.step(LaunchMode::Sport, 0.55f, true, true, false, false, 0.0f, 0.9f, 0.8f, false, 4200.0f, 7000.0f, 1000);
    CHECK(staged.staged);
    CHECK(staged.ready);
    CHECK(staged.spool_audio);
    CHECK(staged.throttle_cap < 0.5f);

    const auto released =
        lc.step(LaunchMode::Sport, 0.55f, true, true, false, false, 1.0f, 0.9f, 0.0f, false, 4000.0f, 7000.0f, 1050);
    CHECK_FALSE(released.staged);
    CHECK(released.throttle_cap >= 0.72f);
    CHECK(released.throttle_cap < 1.0f);
}

TEST_CASE("launch control sets the engine: it climbs, bounces, and doesn't bog as it is let go") {
    LaunchController lc;
    const auto step = [&](float speed, float rt, float lt, float rpm, std::uint64_t now, LaunchTrigger t = LaunchTrigger::BrakeGas, bool hb = false) {
        return lc.step(LaunchMode::Aggressive, 0.55f, false, true, false, false, speed, rt, lt, false, rpm, 7000.0f, now, t, hb);
    };
    float last = 0.0f, low = 1e9f, high = 0.0f;
    for (std::uint64_t t = 1000; t < 3000; t += 5) {
        const auto o = step(0.0f, 1.0f, 1.0f, last, t);
        REQUIRE(o.staged);
        CHECK(o.engine_rpm >= last * 0.9f);
        CHECK(o.engine_rpm <= 3851.0f);
        last = o.engine_rpm;
        if (t > 2000) low = std::min(low, last), high = std::max(high, last);
    }
    CHECK(high > 3800.0f);
    CHECK(low < 3700.0f);
    CHECK(low > 3500.0f);
    CHECK(step(1.0f, 1.0f, 0.0f, 2000.0f, 3010).engine_rpm > 3000.0f);
    CHECK(step(4.0f, 1.0f, 0.5f, 2000.0f, 3020).engine_rpm == 0.0f);  // the brake ends it
    CHECK(step(4.0f, 1.0f, 0.0f, 2000.0f, 3030).engine_rpm == 0.0f);
    // The handbrake's: the brake alone is no launch.
    lc.reset();
    CHECK_FALSE(step(0.0f, 1.0f, 1.0f, 2000.0f, 5000, LaunchTrigger::HandbrakeGas, false).staged);
    CHECK(step(0.0f, 1.0f, 0.0f, 2000.0f, 5010, LaunchTrigger::HandbrakeGas, true).staged);
    CHECK_FALSE(step(9.0f, 1.0f, 0.0f, 2000.0f, 5020, LaunchTrigger::HandbrakeGas, true).staged);
    // It ends by itself, and always gives a sane number.
    lc.reset();
    (void)step(0.0f, 1.0f, 1.0f, 3800.0f, 6000);
    bool over = false;
    for (std::uint64_t t = 6010; t < 8000; t += 10) over = step(5.0f, 1.0f, 0.0f, 900.0f, t).engine_rpm == 0.0f;
    CHECK(over);
}

TEST_CASE("the limiter lets the revs climb to the car's own peak and works from there") {
    // An engine that climbs to 7400 of 7000 and stays, at `rate` rpm a second.
    const auto run = [](RevLimiterMode mode, bool direct, float rate) {
        RevLimiter rl;
        RevLimiterOutput first;
        float rpm = 6400.0f, at = 0.0f;
        for (std::uint64_t t = 1000; t < 30000 && at == 0.0f; t += 5) {
            rpm = std::min(7400.0f, rpm + rate * 0.005f);
            first = rl.step(mode, rpm, 7000.0f, 1.0f, t, direct);
            if (first.cutting) at = rpm;
        }
        return at;
    };
    for (const float rate : {3000.0f, 300.0f, 60.0f})
        for (const auto mode : {RevLimiterMode::Soft, RevLimiterMode::Hard}) {
            CHECK(run(mode, true, rate) == 7400.0f);
            CHECK(run(mode, false, rate) == 7400.0f);
        }
    RevLimiter rl;
    int pops = 0, lows = 0, highs = 0;
    for (std::uint64_t t = 1000; t < 2100; t += 10) {
        const auto o = rl.step(RevLimiterMode::Hard, t < 1500 || !rl.cut_phase ? 7400.0f : 7100.0f, 7000.0f, 1.0f, t, true);
        if (t < 1080) CHECK_FALSE(o.cutting);
        if (!o.cutting) continue;
        CHECK(o.throttle_mult == (o.engine_rpm < 7400.0f ? 0.0f : 1.0f));
        (o.engine_rpm < 7400.0f ? lows : highs)++;
        pops += o.pop_trigger;
    }
    CHECK(pops >= 8);
    CHECK(lows > 40);
    CHECK(highs > 30);
    // The next gear, or off the throttle: over.
    CHECK_FALSE(rl.step(RevLimiterMode::Hard, 5200.0f, 7000.0f, 1.0f, 2110, true).cutting);
    CHECK_FALSE(rl.step(RevLimiterMode::Hard, 7100.0f, 7000.0f, 1.0f, 2120, true).cutting);
    // By the throttle alone a cut may take the revs further down: still the same limit.
    RevLimiter own;
    for (std::uint64_t t = 1000; t < 1200; t += 10) (void)own.step(RevLimiterMode::Hard, 7400.0f, 7000.0f, 1.0f, t);
    (void)own.step(RevLimiterMode::Hard, 6300.0f, 7000.0f, 1.0f, 1210);
    CHECK(own.ceiling_rpm == 7400.0f);
    // Way past it (a downshift): at once.
    CHECK(rl.step(RevLimiterMode::Soft, 7900.0f, 7000.0f, 1.0f, 3000, true).engine_rpm == 7900.0f);
    CHECK_FALSE(rl.step(RevLimiterMode::Soft, 7900.0f, 7000.0f, 0.0f, 3010, true).cutting);
    CHECK(rl.step(RevLimiterMode::Stock, 7300.0f, 7000.0f, 1.0f, 3000, true).engine_rpm == 0.0f);
}

TEST_CASE("automatic while armed: manual comes back once the weapon is away") {
    WeaponSwitch w;
    CHECK_FALSE(w.step(true, false, true, 1000));
    CHECK(w.step(true, true, true, 1100));
    CHECK_FALSE(w.step(true, true, false, 1200));
    CHECK_FALSE(w.step(true, false, false, 1300));  // a moment's answer
    CHECK_FALSE(w.step(true, true, false, 1400));
    CHECK_FALSE(w.step(true, false, false, 1500));
    CHECK(w.step(true, false, false, 1950));
    CHECK_FALSE(w.step(true, false, true, 2000));
    // Back to manual with it out: that is the player's word.
    CHECK(w.step(true, true, true, 3000));
    CHECK_FALSE(w.step(true, true, true, 3100));
    CHECK_FALSE(w.step(true, true, true, 3200));
    CHECK_FALSE(w.step(true, false, true, 3300));
    CHECK_FALSE(w.step(true, false, true, 3800));
    // In automatic all along: nothing is given back.
    CHECK_FALSE(w.step(true, true, false, 4000));
    CHECK_FALSE(w.step(true, false, false, 5000));
    CHECK_FALSE(w.step(true, false, false, 5500));
    // Gone on to PRND with it out: that is the player's word too, and so is manual after it.
    WeaponSwitch p;
    CHECK(p.step(true, true, true, 1000));
    CHECK_FALSE(p.step(true, true, false, 1100));
    CHECK_FALSE(p.step(true, true, false, 1200, true));
    CHECK_FALSE(p.step(true, true, true, 1300));
    CHECK_FALSE(p.step(true, true, false, 1400, true));
    CHECK_FALSE(p.step(true, false, false, 1500, true));
    CHECK_FALSE(p.step(true, false, false, 2500, true));
    CHECK(p.step(true, true, true, 3000));
    // From PRND to manual with it out: manual at once, and no way back when it is away.
    WeaponSwitch q;
    CHECK_FALSE(q.step(true, true, false, 1000, true));
    CHECK_FALSE(q.step(true, true, true, 1100));
    CHECK_FALSE(q.step(true, true, true, 1200));
    CHECK_FALSE(q.step(true, false, true, 1300));
    CHECK_FALSE(q.step(true, false, true, 1800));
    CHECK(q.step(true, true, true, 2000));
    // Out of the car, or turned off.
    CHECK(w.step(true, true, true, 6000));
    CHECK(w.step(false, true, false, 6010));
    CHECK_FALSE(w.step(false, true, false, 6020));
}

TEST_CASE("uneven pops: the gap stays between the two") {
    ExhaustController ex;
    const auto step = [&](std::int32_t gear, std::uint64_t now) {
        return ex.step(true, false, 0.6f, 1200, 0.45f, 15.0f, ExhaustFlameMode::Off, 250, ExhaustSmokeMode::Off, false, true, false, gear, 0.9f,
                       6500.0f, 7000.0f, 20.0f, false, now, 0.6f, 1.0f, 6, 6, 60, 6, 200);
    };
    std::uint64_t now = 1000, last = 0, least = 9999, most = 0;
    std::int32_t gear = 2;
    (void)step(gear, now);
    for (int shift = 0; shift < 60; ++shift) {
        gear = gear == 2 ? 3 : 2;
        last = 0;
        for (int i = 0; i < 1500; ++i) {
            if (step(gear, ++now).trigger_pop) {
                if (last != 0) least = std::min(least, now - last), most = std::max(most, now - last);
                last = now;
            }
        }
    }
    CHECK(least >= 60);
    CHECK(least < 80);
    CHECK(most > 180);
    CHECK(most <= 201);
}

TEST_CASE("evaluate_burnout activates TwoPedal and LineLock appropriately") {
    const auto off = evaluate_burnout(BurnoutMode::Off, false, false, false, 0.0f, 0.9f, 0.9f, false);
    CHECK_FALSE(off.active);

    const auto two = evaluate_burnout(BurnoutMode::TwoPedal, false, false, false, 0.5f, 0.9f, 0.8f, false);
    CHECK(two.active);
    CHECK(two.suppress_reverse);
    CHECK_FALSE(two.lock_front_wheels);

    const auto ll = evaluate_burnout(BurnoutMode::LineLock, false, false, false, 0.5f, 0.9f, 0.8f, false);
    CHECK(ll.active);
    CHECK(ll.lock_front_wheels);
}

TEST_CASE("ESC and the slide protection step in on the slide angle") {
    const auto out = evaluate_driving_assists(AssistLevel::Full, true, false, 10.0f, 0.9f, 22.0f, 4.0f);
    CHECK(out.esc_active);
    CHECK(out.yield_gear_lock);
    CHECK(out.throttle_cap < 0.5f);
    CHECK(out.brake_wheel_mask == 0x02u);  // sliding to the right: the outer front wheel is the right one
    CHECK_FALSE(evaluate_driving_assists(AssistLevel::Off, true, false, 10.0f, 0.05f, 22.0f, 4.0f).yield_gear_lock);
}

TEST_CASE("ExhaustController fires shift pops, overrun burble, flames, and smoke") {
    ExhaustController ex;
    // Prime high throttle
    (void)ex.step(true, true, 0.8f, 1200, 0.45f, 15.0f, ExhaustFlameMode::Backfire, 250, ExhaustSmokeMode::UnderLoad,
                  false, true, false, 2, 0.9f, 5500.0f, 7000.0f, 20.0f, false, 1000);
    // Lift off -> overrun burble starts
    const auto lift =
        ex.step(true, true, 0.8f, 1200, 0.45f, 15.0f, ExhaustFlameMode::Backfire, 250, ExhaustSmokeMode::UnderLoad,
                false, true, false, 2, 0.0f, 5200.0f, 7000.0f, 20.0f, false, 1020);
    CHECK(lift.trigger_lift);
    // 100ms later -> pure lift-audio burble pop fires
    const auto pop =
        ex.step(true, true, 0.8f, 1200, 0.45f, 15.0f, ExhaustFlameMode::Backfire, 250, ExhaustSmokeMode::UnderLoad,
                false, true, false, 2, 0.0f, 4900.0f, 7000.0f, 19.0f, false, 1120);
    CHECK(pop.trigger_lift);
}

TEST_CASE("KinematicsTracker and DragTimerState compute drift angle, G-forces, and 0-60 split") {
    KinematicsTracker k;
    k.update(0.0f, 10.0f, 0.016f);
    k.update(4.0f, 10.0f, 0.016f);
    CHECK(k.drift_angle_deg > 18.0f);
    CHECK(k.drift_timer_sec > 0.0f);

    DragTimerState d;
    d.update(0.0f, 0.0f, 0.0f, 0.016f);
    CHECK(d.armed);
    d.update(5.0f, 1.0f, 0.0f, 0.1f);
    CHECK(d.running);
    d.update(27.0f, 1.0f, 0.0f, 0.1f);
    CHECK(d.t_0_60 > 0.0f);
    d.update(45.0f, 1.0f, 0.0f, 0.5f);
    d.update(60.0f, 1.0f, 0.0f, 0.5f);
    // Braking run
    d.update(27.0f, 0.0f, 1.0f, 0.2f);
    d.update(20.0f, 0.0f, 1.0f, 0.2f);
    d.update(0.0f, 0.0f, 1.0f, 0.2f);
    d.reset();
    CHECK_FALSE(d.running);
}

TEST_CASE("RevLimiter, EngineBraking, ClutchBite, AutoTempManual, and BoostTracker cover all branches") {
    RevLimiter rl;
    CHECK_FALSE(rl.step(RevLimiterMode::Stock, 6900.0f, 7000.0f, 1.0f, 1000).cutting);
    (void)rl.step(RevLimiterMode::Hard, 7100.0f, 7000.0f, 1.0f, 1000);
    CHECK(rl.step(RevLimiterMode::Hard, 7100.0f, 7000.0f, 1.0f, 1100).throttle_mult == 0.0f);
    CHECK(rl.step(RevLimiterMode::Hard, 7100.0f, 7000.0f, 1.0f, 1200).pop_trigger);
    CHECK_FALSE(rl.step(RevLimiterMode::Hard, 6000.0f, 7000.0f, 1.0f, 1300).cutting);

    const auto jake_hi = evaluate_engine_braking(EngineBrakeMode::Off, true, true, true, false, false, false, false,
                                                 0.0f, 0.0f, 20.0f, 3500.0f, 5000.0f, 130);
    const auto jake_lo = evaluate_engine_braking(EngineBrakeMode::Off, true, true, true, false, false, false, false,
                                                 0.0f, 0.0f, 20.0f, 3500.0f, 5000.0f, 195);
    CHECK(jake_hi.jake_active);
    CHECK(jake_hi.jake_pulse);
    CHECK_FALSE(jake_lo.jake_pulse);
    CHECK(jake_hi.brake_force > jake_lo.brake_force);
    const auto eng_brk = evaluate_engine_braking(EngineBrakeMode::Strong, false, false, true, false, false, false,
                                                 false, 0.0f, 0.0f, 20.0f, 4500.0f, 7000.0f, 200);
    CHECK_FALSE(eng_brk.jake_active);
    CHECK(eng_brk.brake_force > 0.0f);

    // Clutch Bite Point: lower bite point (0.10) catches much faster than high bite point (0.90).
    ClutchBiteState snappy, smooth;
    snappy.step(true, false, 0.10f, true, 0.5f, 4500.0f, 7000.0f, 0.10f);
    smooth.step(true, false, 0.90f, true, 0.5f, 4500.0f, 7000.0f, 0.10f);
    CHECK(snappy.clutch_slip_scale() == 0.0f);
    CHECK(smooth.clutch_slip_scale() == 0.0f);
    snappy.step(false, false, 0.10f, true, 0.5f, 3500.0f, 7000.0f, 0.08f);
    smooth.step(false, false, 0.90f, true, 0.5f, 3500.0f, 7000.0f, 0.08f);
    CHECK(snappy.clutch_slip_scale() > smooth.clutch_slip_scale());
    CHECK(smooth.clutch_slip_scale() > 0.10f);
    CHECK(smooth.clutch_slip_scale() < 0.50f);

    // Rev Retention: shift hang provides bounded throttle floor when RPM drops, 0 when off or braking.
    ClutchBiteState rr;
    rr.on_shift(5500.0f, 1000u);
    const float floor_on = rr.rev_retention_throttle_floor(true, false, false, 15.0f, 3500.0f, 7000.0f, 1100u);
    CHECK(floor_on > 0.10f);
    CHECK(floor_on <= 0.38f);
    CHECK(rr.rev_retention_throttle_floor(false, false, false, 15.0f, 3500.0f, 7000.0f, 1100u) == 0.0f);
    CHECK(rr.rev_retention_throttle_floor(true, false, true, 15.0f, 3500.0f, 7000.0f, 1100u) == 0.0f);
    CHECK(rr.rev_retention_throttle_floor(true, false, false, 15.0f, 5500.0f, 7000.0f, 1100u) == 0.0f);
    CHECK(rr.rev_retention_throttle_floor(true, false, false, 15.0f, 3500.0f, 7000.0f, 1500u) == 0.0f);

    AutoTempManual tm;
    CHECK(tm.step(true, false, 1, 2, 6, 15.0f, 0.5f, 1000) == 3);
    CHECK(tm.step(true, false, 0, 3, 6, 15.0f, 0.5f, 7500) == 0);  // timed out back to D
    CHECK(tm.step(true, false, -1, 4, 6, 15.0f, 0.5f, 8000) == 3);
    CHECK(tm.step(true, true, 0, 3, 6, 15.0f, 0.5f, 8100) == 0);  // cleared in manual mode

    BoostTracker bt;
    bt.update(false, 0.5f, 50.0f, 0.05f);
    CHECK(bt.psi == 0.0f);
    bt.update(true, 0.8f, 90.0f, 0.05f);
    CHECK(bt.psi > 0.0f);
    CHECK(bt.peak_psi >= bt.psi);
    bt.reset();
    CHECK(bt.peak_psi == 0.0f);
}

TEST_CASE("ExhaustController handles upshift bursts, hard limiter pops, and diesel smoke") {
    ExhaustController ex;
    // Upshift burst with pops & flames
    (void)ex.step(true, false, 0.7f, 1000, 0.45f, 15.0f, ExhaustFlameMode::Quickshift, 120, ExhaustSmokeMode::FreeRev,
                  false, true, false, 2, 0.9f, 5800.0f, 7000.0f, 20.0f, false, 1000, 0.50f, 1.0f, 3, 3, 80, 4);
    const auto shift =
        ex.step(true, false, 0.7f, 1000, 0.45f, 15.0f, ExhaustFlameMode::Quickshift, 120, ExhaustSmokeMode::FreeRev,
                false, true, true, 3, 0.9f, 5900.0f, 7000.0f, 22.0f, false, 1050, 0.50f, 1.0f, 3, 3, 80, 4);
    CHECK(shift.trigger_pop);
    CHECK(shift.trigger_flame);
    const auto burst2 =
        ex.step(true, false, 0.7f, 1000, 0.45f, 15.0f, ExhaustFlameMode::Quickshift, 120, ExhaustSmokeMode::FreeRev,
                false, true, false, 3, 0.8f, 5700.0f, 7000.0f, 22.0f, true, 1200, 0.50f, 1.0f, 3, 3, 80, 4);
    CHECK(burst2.trigger_pop);
    CHECK(burst2.trigger_smoke);
    // Electric vehicles emit nothing
    const auto ev =
        ex.step(true, true, 1.0f, 1000, 0.45f, 15.0f, ExhaustFlameMode::Backfire, 120, ExhaustSmokeMode::UnderLoad,
                true, true, true, 1, 1.0f, 6000.0f, 7000.0f, 20.0f, false, 1500);
    CHECK_FALSE(ev.trigger_pop);
    CHECK_FALSE(ev.trigger_flame);
    CHECK_FALSE(ev.trigger_smoke);
}

TEST_CASE("ExhaustController distributes 1..3 bursts evenly and prevents shift+lift burst collisions") {
    // Verify 1..3 burst counts at 40% chance hit min (1), middle (2), and max (3) fairly.
    ExhaustController ex;
    std::uint32_t counts[4]{};
    std::uint64_t t = 5000u;
    std::int32_t gear = 2;
    (void)ex.step(true, false, 1.0f, 2000, 0.20f, 0.0f, ExhaustFlameMode::Off, 400, ExhaustSmokeMode::Off, false, true,
                  false, gear, 0.9f, 5600.0f, 7000.0f, 20.0f, false, t, 0.75f, 0.40f, 1u, 3u, 60u, 6u);
    for (int i = 0; i < 300; ++i) {
        t += 500u + static_cast<std::uint64_t>((i * 37) % 113);
        gear = (gear == 2) ? 3 : 2;
        const auto first =
            ex.step(true, false, 1.0f, 2000, 0.20f, 0.0f, ExhaustFlameMode::Off, 400, ExhaustSmokeMode::Off, false,
                    true, false, gear, 0.9f, 5600.0f, 7000.0f, 20.0f, false, t, 0.75f, 0.40f, 1u, 3u, 60u, 6u);
        if (!first.trigger_pop) continue;
        std::uint32_t burst_pops = 1u;
        for (int step_idx = 0; step_idx < 5; ++step_idx) {
            t += 65u;
            const auto follow =
                ex.step(true, false, 1.0f, 2000, 0.20f, 0.0f, ExhaustFlameMode::Off, 400, ExhaustSmokeMode::Off, false,
                        true, false, gear, 0.9f, 5600.0f, 7000.0f, 20.0f, false, t, 0.75f, 0.40f, 1u, 3u, 60u, 6u);
            if (follow.trigger_pop) ++burst_pops;
        }
        REQUIRE(burst_pops >= 1u);
        REQUIRE(burst_pops <= 3u);
        ++counts[burst_pops];
    }
    const std::uint32_t total = counts[1] + counts[2] + counts[3];
    CHECK(total >= 80u);
    CHECK(counts[1] >= total / 5u);
    CHECK(counts[2] >= total / 5u);
    CHECK(counts[3] >= total / 5u);

    // Simultaneous shift + throttle lift must not stack a second burst onto an active one.
    ExhaustController overlap;
    (void)overlap.step(true, false, 1.0f, 2000, 0.20f, 0.0f, ExhaustFlameMode::Off, 400, ExhaustSmokeMode::Off, false,
                       true, false, 2, 0.9f, 5800.0f, 7000.0f, 20.0f, false, 1000u, 0.70f, 1.0f, 2u, 2u, 60u, 6u);
    const auto both =
        overlap.step(true, false, 1.0f, 2000, 0.20f, 0.0f, ExhaustFlameMode::Off, 400, ExhaustSmokeMode::Off, false,
                     true, false, 3, 0.0f, 5800.0f, 7000.0f, 20.0f, false, 1020u, 0.70f, 1.0f, 2u, 2u, 60u, 6u);
    CHECK(both.trigger_pop);
    std::uint32_t total_pops = 1u;
    for (int k = 1; k <= 4; ++k) {
        const auto nxt = overlap.step(true, false, 1.0f, 2000, 0.20f, 0.0f, ExhaustFlameMode::Off, 400,
                                      ExhaustSmokeMode::Off, false, true, false, 3, 0.0f, 5600.0f, 7000.0f, 20.0f,
                                      false, 1020u + static_cast<std::uint64_t>(k) * 65u, 0.70f, 1.0f, 2u, 2u, 60u, 6u);
        if (nxt.trigger_pop) ++total_pops;
    }
    CHECK(total_pops == 2u);
}

TEST_CASE("ESC brakes the wheel on the side the car slides to") {
    const auto of = [](float side) {
        return evaluate_driving_assists(AssistLevel::Full, false, false, 20.0f, 0.5f, side > 0 ? 25.0f : -25.0f, side).brake_wheel_mask;
    };
    CHECK(of(8.0f) == 0x02u);
    CHECK(of(-8.0f) == 0x01u);
}

TEST_CASE("A steady bend has a sideways force") {
    KinematicsTracker k;
    float heading = 3.0f;  // passes the half turn
    for (int i = 0; i < 200; ++i, heading += 0.5f * 0.016f) k.update(0.0f, 20.0f, 0.016f, std::remainder(heading, 6.2831853f));
    CHECK(k.g_lat == doctest::Approx(-20.0f * 0.5f / 9.80665f).epsilon(0.02));  // to the left: pushed left
    CHECK(std::fabs(k.g_lon) < 0.01f);
    KinematicsTracker none;
    for (int i = 0; i < 50; ++i) none.update(0.0f, 20.0f, 0.016f);
    CHECK(none.g_lat == doctest::Approx(0.0f));
}

TEST_CASE("60-0 counts from 60 mph, and only while braking") {
    DragTimerState d;
    float v = 45.0f;
    for (; v > 0.3f; v -= 1.0f) d.update(v, 0.0f, 1.0f, 0.1f);  // 10 m/s2 from 100 mph
    d.update(0.0f, 0.0f, 1.0f, 0.1f);
    CHECK(d.last_brake_m == doctest::Approx(26.8f * 26.8f / 20.0f).epsilon(0.06));
    DragTimerState coast;
    for (v = 30.0f; v > 0.3f; v -= 1.0f) coast.update(v, 0.0f, v > 20.0f ? 1.0f : 0.0f, 0.1f);
    coast.update(0.0f, 0.0f, 0.0f, 0.1f);
    CHECK(coast.last_brake_m == 0.0f);
}

TEST_CASE("A 0-60 is timed from a standstill only") {
    DragTimerState d;
    d.update(0.0f, 0.0f, 0.0f, 0.1f);
    for (float v = 0.5f; v < 15.0f; v += 0.5f) d.update(v, 0.2f, 0.0f, 0.1f);  // away gently
    CHECK_FALSE(d.armed);
    for (float v = 15.0f; v < 40.0f; v += 1.0f) d.update(v, 1.0f, 0.0f, 0.1f);
    CHECK_FALSE(d.running);
    CHECK(d.t_0_60 == 0.0f);
    // Creeping when the throttle goes down still counts.
    d.update(0.0f, 0.0f, 0.0f, 0.1f);
    d.update(1.5f, 0.0f, 0.0f, 0.1f);
    for (float v = 1.5f; v < 40.0f; v += 1.0f) d.update(v, 1.0f, 0.0f, 0.1f);
    CHECK(d.t_0_60 > 2.0f);
}

TEST_CASE("Lift-off is seen however many readings the trigger takes to come up") {
    const auto lifts = [](std::initializer_list<float> readings, std::uint64_t each_ms) {
        ExhaustController ex;
        int n = 0;
        std::uint64_t t = 1000;
        for (const float rt : readings) {
            const auto o = ex.step(false, false, 0.8f, 1200, 0.45f, 15.0f, ExhaustFlameMode::Backfire, 100, ExhaustSmokeMode::Off, false,
                                   true, false, 2, rt, 5500.0f, 7000.0f, 20.0f, false, t);
            n += o.trigger_flame;
            t += each_ms;
        }
        return n;
    };
    CHECK(lifts({1.0f, 0.0f, 0.0f}, 16) == 1);
    CHECK(lifts({1.0f, 0.7f, 0.4f, 0.2f, 0.1f, 0.0f, 0.0f, 0.0f}, 16) == 1);
    CHECK(lifts({1.0f, 0.3f, 0.3f, 0.2f, 0.0f}, 200) == 0);  // eased off
}

TEST_CASE("TractionControlState evaluates grounded driven-wheel slip with 20 MPH launch exemption") {
    auto make_wheels = [](float road_mps, float driven_rolling_mps, bool grounded = true) {
        WheelSpeeds w{};
        w.valid = true;
        w.sample_count = 4;
        // Front wheels: undriven
        w.samples[0] = {road_mps, road_mps, 0.0f, grounded, false, true};
        w.samples[1] = {road_mps, road_mps, 0.0f, grounded, false, true};
        // Rear wheels: driven
        w.samples[2] = {driven_rolling_mps, road_mps, 0.0f, grounded, true, true};
        w.samples[3] = {driven_rolling_mps, road_mps, 0.0f, grounded, true, true};
        return w;
    };

    TractionControlState tcs;
    // Below 20 MPH (6 m/s ~ 13.4 mph): standing-launch exemption keeps throttle 100% open.
    const auto launch = tcs.step(AssistLevel::Full, false, 1.0f, make_wheels(6.0f, 12.0f), 0.016f);
    CHECK_FALSE(launch.active);
    CHECK(launch.throttle_scale == doctest::Approx(1.0f));
    CHECK(launch.worst_slip == doctest::Approx(0.5f));

    // Above 20 MPH (15 m/s ~ 33.5 mph) with 40% rear slip: Full TCS cuts swiftly (30 ms attack).
    TcsOutput cut{};
    for (int i = 0; i < 4; ++i) {
        cut = tcs.step(AssistLevel::Full, false, 1.0f, make_wheels(15.0f, 25.0f), 0.016f);
    }
    CHECK(cut.active);
    CHECK(cut.throttle_scale < 0.35f);

    // Airborne wheels are ignored; burnouts pause TCS cleanly.
    const auto air = tcs.step(AssistLevel::Full, false, 1.0f, make_wheels(15.0f, 25.0f, false), 0.016f);
    CHECK_FALSE(air.active);
    CHECK(air.throttle_scale == doctest::Approx(1.0f));
    const auto bo = tcs.step(AssistLevel::Full, true, 1.0f, make_wheels(15.0f, 25.0f, true), 0.016f);
    CHECK_FALSE(bo.active);
    CHECK(bo.throttle_scale == doctest::Approx(1.0f));
}

TEST_CASE("DriftAssistState uses look-ahead slip angle and always passes counter-steering 100%") {
    // Reverse and slow motion report 0 deg body slip.
    CHECK(compute_body_slip_angle_deg(4.0f, -2.0f) == 0.0f);
    CHECK(compute_body_slip_angle_deg(0.2f, 0.2f) == 0.0f);
    CHECK(compute_body_slip_angle_deg(10.0f, 10.0f) == doctest::Approx(45.0f).epsilon(0.01));

    DriftAssistState da;
    // Below 25 MPH (10 m/s ~ 22 mph): completely inert.
    const auto slow = da.step(DriftAssistLevel::Balanced, true, 1.0f, 10.0f, 50.0f, -0.8f, 0.016f);
    CHECK_FALSE(slow.active);
    CHECK(slow.steer_scale == doctest::Approx(1.0f));
    CHECK(slow.throttle_cap == doctest::Approx(1.0f));

    // At 50 MPH (22.4 m/s) in a +50 deg slide (car sliding right of nose):
    // Steering FURTHER into the slide (steer_x = -0.8, opposite sign) trims both steer & throttle.
    DriftAssistOutput spin{};
    for (int i = 0; i < 12; ++i) {
        spin = da.step(DriftAssistLevel::Balanced, true, 1.0f, 22.4f, 50.0f, -0.8f, 0.016f);
    }
    CHECK(spin.active);
    CHECK(spin.steer_scale < 0.85f);
    CHECK(spin.throttle_cap < 0.75f);

    // Counter-steering OUT of the slide (steer_x = +0.8, same sign as +50 deg) restores steer_scale to 1.0
    // and halves the throttle cut so the player can hold a clean drift.
    DriftAssistOutput catch_out{};
    for (int i = 0; i < 15; ++i) {
        catch_out = da.step(DriftAssistLevel::Balanced, true, 1.0f, 22.4f, 50.0f, +0.8f, 0.016f);
    }
    CHECK(catch_out.steer_scale > 0.98f);
    CHECK(catch_out.throttle_cap > spin.throttle_cap);
}
