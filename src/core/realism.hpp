// Engine wear, stalling and idle creep, as pure functions so they are tested.
// The ideas, the rules and most numbers come from NativeTransmission by 0xAuro
// (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
#pragma once

#include <algorithm>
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

inline float worn_health(float health, float wear) {
    if (!(wear > 0.0f) || !(health > kWearFloor)) return health;
    return std::max(kWearFloor, health - wear);
}

// ---- Stalling (stall_engine) ----

inline constexpr float kStallAfterSec = 0.6f;

struct StallIn {
    bool engine_on = true;
    bool driving = false;     // manual, at the wheel, the gearbox updating
    bool clutch = false;
    std::int32_t gear = 1;    // the driver's gear: -1 R, 0 N, 1..
    float speed = 0.0f;       // m/s
    float rt = 0.0f;
};

enum class EngineCmd : std::uint8_t { None, KeepOff, Restart };

// Stalls the engine when the car stands still in 2nd or higher without the throttle (3rd
// or higher: also with it) and without the clutch. The throttle starts it again in R, N or
// 1st, or with the clutch in. One thread.
class StallWatch {
public:
    EngineCmd update(const StallIn& in, float dt) {
        if (stalled_) {
            // An engine that is off may stop the gearbox updating, and the gear with it: then
            // the throttle, let go first, starts it in any gear, so that the car is never stuck.
            if (in.rt < 0.05f) let_go_ = true;
            if (in.rt > 0.15f && (in.clutch || in.gear <= 1 || (!in.driving && let_go_))) {
                reset();
                return EngineCmd::Restart;
            }
            return EngineCmd::KeepOff;
        }
        const bool lugging = in.engine_on && in.driving && !in.clutch && in.speed < 0.5f &&
                             ((in.gear >= 2 && in.rt < 0.15f) || (in.gear >= 3 && in.rt > 0.25f));
        seconds_ = lugging ? seconds_ + (dt > 0.0f && dt < 0.5f ? dt : 0.0f) : 0.0f;
        if (seconds_ < kStallAfterSec) return EngineCmd::None;
        stalled_ = true;
        let_go_ = false;
        return EngineCmd::KeepOff;
    }
    bool stalled() const { return stalled_; }
    void reset() {
        stalled_ = false;
        seconds_ = 0.0f;
    }

private:
    bool stalled_ = false;
    bool let_go_ = false;
    float seconds_ = 0.0f;
};

// ---- Idle creep (idle_creep) ----

inline constexpr float kCreepTrigger = 0.16f;     // the most throttle it gives, at strength 1
inline constexpr float kCreepMaxTrigger = 0.25f;  // and at any strength

// The throttle that lets the car roll off by itself in 1st, 2nd (weaker) and reverse with
// both pedals let go: less the nearer the car is to its creeping speed, none above it. None
// with the brake touched at all, so LT always just brakes.
inline float creep_throttle(std::int32_t gear, bool clutch, float lt, float speed, float strength) {
    float target = 0.0f, pull = 0.0f;
    if (gear == 1) target = 2.2f, pull = 1.0f;
    else if (gear == 2) target = 1.8f, pull = 0.6f;
    else if (gear == -1) target = 1.8f, pull = 0.75f;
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

}  // namespace mt
