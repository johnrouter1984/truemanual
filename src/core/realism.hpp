// Engine wear, stalling and idle creep, as pure functions so they are tested.
// The ideas, the rules and most numbers come from NativeTransmission by 0xAuro
// (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/triggers.hpp"

namespace mt {

// ---- Engine wear (engine_damage). The game's engine health is 0..1, 1 = as new. ----

inline constexpr float kWearFloor = 0.10f;         // never below: the engine smokes and struggles, never blows up
inline constexpr float kRedlineShare = 0.94f;      // from this share of the limiter up it counts as redlining
inline constexpr float kRedlineGraceSec = 2.5f;    // for free, before it wears
inline constexpr float kRedlineWearPerSec = 0.004f;
inline constexpr float kRefusedShiftWear = 0.002f;  // the grind of a downshift that was refused
inline constexpr float kMoneyShiftWear = 0.010f;    // a downshift past the limiter

// Time spent on the limiter → health lost. The limiter makes the revs bounce, so a dip
// only winds the time back, twice as fast. One thread.
class RedlineWear {
public:
    float update(float rpm, float top_rpm, float scale, float dt) {
        if (!(top_rpm > 0.0f) || !(dt > 0.0f && dt < 0.5f)) return 0.0f;
        const float share = rpm / top_rpm;
        if (!(share >= kRedlineShare)) {
            seconds_ = std::max(0.0f, seconds_ - 2.0f * dt);
            return 0.0f;
        }
        seconds_ = std::min(seconds_ + dt, 2.0f * kRedlineGraceSec);
        if (seconds_ <= kRedlineGraceSec) return 0.0f;
        return kRedlineWearPerSec * scale * (share > 1.0f ? 1.5f : 1.0f) * dt;
    }
    void reset() { seconds_ = 0.0f; }

private:
    float seconds_ = 0.0f;
};

// The health a downshift costs: `refused` ones grind, one that lands at more than the
// limiter's revs (`revs_share`, 0 = unknown) hurts by how far over it goes.
inline float downshift_wear(std::int32_t refused, float revs_share, float scale) {
    float wear = refused > 0 ? kRefusedShiftWear * static_cast<float>(refused) : 0.0f;
    if (revs_share > 1.0f) wear += kMoneyShiftWear * std::clamp((revs_share - 1.0f) / 0.15f, 0.25f, 1.5f);
    return wear * scale;
}

// What trying reverse while rolling forwards costs on top of that: nothing at a walking pace,
// more the faster (`speed` in m/s), up to 1.8%.
inline float reverse_slam_wear(float speed, float scale) {
    constexpr float kFree = 2.2f, kWear = 0.006f;
    if (!(speed > kFree)) return 0.0f;
    return kWear * std::clamp((speed - kFree) / 8.0f + 0.5f, 0.5f, 3.0f) * scale;
}

inline float worn_health(float health, float wear) {
    if (!(wear > 0.0f) || !(health > kWearFloor)) return health;
    return std::max(kWearFloor, health - wear);
}

inline constexpr float kGrindWear = 0.008f;  // a gear forced in without the clutch (use_clutch)

// ---- Stalling (stall_engine) and starting ----

// The road speed at which each gear turns the engine at its idle speed. How the wheels turn
// the engine is learnt while driving; until then first gear idles at a walking pace. One thread.
class IdleSpeed {
public:
    static constexpr float kFirstGear = 2.2f;  // m/s

    // `engine`, `idle` in rad/s; `ratio`: of the gear in, `first`: of first gear; `road` in m/s.
    // `locked`: the engine and the wheels turn as one now (no clutch, no shift, no wheelspin).
    void update(std::uint64_t car, float engine, float idle, float ratio, float first, float road, bool locked) {
        ratio = std::fabs(ratio);
        first = std::fabs(first);
        if (!(idle > 0.0f) || !(first > 0.0f)) return;
        const float guess = idle / (kFirstGear * first);
        if (car != car_) {
            car_ = car;
            k_ = 0.0f;
        }
        idle_ = idle;
        if (!(k_ > 0.0f)) k_ = guess, learnt_ = false;
        if (!locked || !(ratio > 0.0f) || !(road > 4.0f) || !(engine > 1.3f * idle)) return;
        const float now = std::clamp(engine / (ratio * road), 0.4f * guess, 2.5f * guess);
        // A slipping wheel or clutch only ever reads high: believe the low ones.
        if (!learnt_) k_ = now;
        else k_ += (now - k_) * (now < k_ ? 0.1f : 0.005f);
        learnt_ = true;
    }
    // m/s in a gear of that ratio; 0 = unknown.
    float in_gear(float ratio) const {
        ratio = std::fabs(ratio);
        return k_ > 0.0f && ratio > 0.0f ? idle_ / (k_ * ratio) : 0.0f;
    }

private:
    std::uint64_t car_ = 0;
    float k_ = 0.0f, idle_ = 0.0f;
    bool learnt_ = false;
};

inline constexpr float kStallShare = 0.5f;      // the wheels turn the engine below this share of its idle
inline constexpr float kStallAfterSec = 0.15f;  // for this long
inline constexpr float kBiteSec = 0.35f;        // a gear just in, or the clutch just let out: time for the throttle

struct StallIn {
    bool engine_on = true;
    bool driving = false;      // manual, at the wheel, the gearbox updating
    bool clutch = false;
    std::int32_t gear = 1;     // the driver's gear: -1 R, 0 N, 1..
    float speed = 0.0f;        // m/s
    float rt = 0.0f;
    float idle_speed = 0.0f;   // m/s at which this gear idles (IdleSpeed), 0 = unknown
    float revs = 0.0f;         // engine speed as a share of idle, 0 = unknown
    bool can_stall = true;     // stall_engine
    bool needs_clutch = false; // clutch_required: 1st and R stall too, and only the clutch and the throttle start it
};

enum class EngineCmd : std::uint8_t { None, KeepOff, Restart };

// Stalls the engine when the wheels turn it too slowly for the gear in, the clutch is out
// and the throttle doesn't save it: 1st and R need a little, 2nd some, and nothing pulls
// away in 3rd or higher. Without a clutch button (needs_clutch off) 1st and R never stall:
// the clutch works by itself there. The throttle starts it again in R, N or 1st, or with
// the clutch in; with needs_clutch only with the clutch in. One thread.
class StallWatch {
public:
    EngineCmd update(const StallIn& in, float dt) {
        if (stalled_) {
            // An engine that is off may stop the gearbox updating, and the gear with it: then
            // the throttle, let go first, starts it in any gear, so that the car is never stuck.
            if (in.rt < 0.05f) let_go_ = true;
            const bool ready = in.clutch || (!in.needs_clutch && (in.gear <= 1 || (!in.driving && let_go_)));
            if (in.rt > 0.15f && ready) {
                reset();
                return EngineCmd::Restart;
            }
            return EngineCmd::KeepOff;
        }
        const float step = dt > 0.0f && dt < 0.5f ? dt : 0.0f;
        const int low = in.gear < 0 ? 1 : in.gear;
        if (!in.can_stall || !in.engine_on || !in.driving || in.clutch || in.gear == 0 || (low == 1 && !in.needs_clutch)) {
            gear_ = 0;
            seconds_ = 0.0f;
            return EngineCmd::None;
        }
        if (in.gear != gear_) {
            gear_ = in.gear;
            in_gear_ = seconds_ = 0.0f;
            from_rest_ = low >= 3 && in.speed < 1.0f;
        }
        in_gear_ += step;
        const float idles_at = in.idle_speed > 0.0f ? in.idle_speed : IdleSpeed::kFirstGear * (0.3f + 0.7f * static_cast<float>(low));
        const float share = in.speed / idles_at;
        if (share > 0.7f) from_rest_ = false;
        // Wheels spinning on the spot (donuts, a burnout) turn the engine fast enough.
        const bool spinning = in.rt > 0.3f && in.revs > 1.35f && !from_rest_;
        const bool fed = spinning || (low == 1 && in.rt >= 0.12f) || (low == 2 && in.rt >= 0.25f);
        seconds_ = share < kStallShare && !fed ? seconds_ + step : 0.0f;
        if (seconds_ < kStallAfterSec || in_gear_ < kBiteSec) return EngineCmd::None;
        stop();
        return EngineCmd::KeepOff;
    }
    // Off without having stalled: a dead car that waits to be started.
    void stop() {
        reset();
        stalled_ = true;
    }
    bool stalled() const { return stalled_; }
    void reset() {
        stalled_ = let_go_ = from_rest_ = false;
        seconds_ = in_gear_ = 0.0f;
        gear_ = 0;
    }

private:
    bool stalled_ = false;
    bool let_go_ = false;
    bool from_rest_ = false;  // put in 3rd or higher standing still
    std::int32_t gear_ = 0;   // in with the clutch out, 0 = none
    float seconds_ = 0.0f;    // too slow for the gear
    float in_gear_ = 0.0f;
};

// ---- Idle creep (idle_creep) ----

inline constexpr float kCreepTrigger = 0.16f;     // the most throttle it gives, at strength 1
inline constexpr float kCreepMaxTrigger = 0.25f;  // and at any strength

// The throttle that lets the car roll off by itself in 1st, 2nd (weaker) and reverse with
// both pedals let go (`idle_speed`: IdleSpeed's for the gear, 0 = unknown): less the nearer the car is to its creeping speed, none above it. None
// with the brake touched at all, so LT always just brakes.
inline float creep_throttle(std::int32_t gear, bool clutch, float lt, float speed, float strength,
                            float idle_speed = 0.0f) {
    float target = 0.0f, pull = 0.0f;
    if (gear == 1) target = 2.2f, pull = 1.0f;
    else if (gear == 2) target = 1.8f, pull = 0.6f;
    else if (gear == -1) target = 1.8f, pull = 0.75f;
    // Fast enough to keep the engine from stalling in that gear.
    if (target > 0.0f) target = std::clamp(0.8f * idle_speed, target, 5.0f);
    if (!(target > 0.0f) || clutch || lt > 0.01f || !(speed < target)) return 0.0f;
    const float missing = (target - std::max(speed, 0.0f)) / target;
    return std::min(kCreepMaxTrigger, kCreepTrigger * pull * missing * std::clamp(strength, 0.2f, 2.0f));
}

// Adds that throttle to what the game gets: its RT, or in reverse its LT.
inline TriggersOut add_creep(TriggersOut t, bool reverse, float creep) {
    float& throttle = reverse ? t.lt : t.rt;
    throttle = std::max(throttle, creep);
    return t;
}

// ---- Reverse lights and rolling with the clutch in ----

// A touch of the trigger that drives the car's way, with the throttle let go: in reverse it keeps
// the game's reverse lights on; with the clutch held it takes the game's own standstill brake
// off, so the car rolls down a slope. It is no throttle: idle_throttle() keeps the engine at idle.
inline constexpr float kReverseLightTrigger = 0.0625f;
inline constexpr float kReverseLightBraked = 0.031f;  // held still by the brake
inline constexpr float kClutchRollTrigger = 0.046f;

// None while that trigger would brake (rolling the other way), or against the brake.
// `slope`: braked on one, the game's own standstill brake is worth more than the lights.
inline float idle_nudge(bool reverse, bool clutch, float lt, float rt, bool stopped, int rolling, bool slope = false) {
    if (rt > kThrottlePressed || (reverse ? rolling > 0 : rolling < 0)) return 0.0f;
    const bool brake = lt > 0.01f;
    if (reverse) return !brake ? kReverseLightTrigger : stopped && !slope ? kReverseLightBraked : 0.0f;
    return clutch && !brake ? kClutchRollTrigger : 0.0f;
}

// The engine's throttle meanwhile: idle creep's alone. Above what a nudge can give it is someone
// else's (the keyboard's).
inline float idle_throttle(float throttle, float nudge, float creep) {
    return nudge > 0.0f && throttle < 0.15f ? std::min(throttle, creep) : throttle;
}

}  // namespace mt
