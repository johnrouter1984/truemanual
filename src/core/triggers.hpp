// reverse_gear: the pad's triggers → what the game gets, in manual, in a car.
//
// The game has no pure brake: its LT brakes while the car rolls forwards and
// backs it up once stopped, its RT drives forwards and brakes while the car
// rolls backwards. So, with reverse a gear of its own:
// - In a forward gear: RT as it is; LT as it is while moving (the game's brake),
//   but stopped, on its own, it would ask the game to back up (against the held
//   gear: the engine revs, the car stays), so then the game gets no LT.
// - In reverse: the triggers swap (the game's LT backs up, its RT brakes while
//   rolling backwards); stopped, on its own, the game gets no RT for LT (which
//   would ask it to drive forwards).
// With the throttle pressed too, the brake always passes, stopped or not: both
// triggers together are the game's burnout (the brake holds the car while the
// wheels spin, for donuts and launches), never a change of direction.
// Never the handbrake: it changes how the car drives.
#pragma once

namespace mt {

// Road speed (m/s) below which the car counts as stopped for the brake.
inline constexpr float kStoppedSpeed = 1.0f;
// The throttle (the pad's RT) pressed further than this counts as pressed.
inline constexpr float kThrottlePressed = 0.05f;
// The brake (the pad's LT) pressed further than this counts as pressed.
inline constexpr float kBrakePressed = 0.05f;
struct TriggersIn {
    float lt = 0.0f;       // the pad's, 0..1
    float rt = 0.0f;       // the pad's, 0..1
    bool reverse = false;  // manual holds reverse
    bool stopped = false;  // the car is (nearly) stopped; false when its speed is unknown
};

struct TriggersOut {
    float lt = 0.0f;         // the game's LT
    float rt = 0.0f;         // the game's RT
    bool operator==(const TriggersOut&) const = default;
};

TriggersOut map_triggers(const TriggersIn& in);

}  // namespace mt
