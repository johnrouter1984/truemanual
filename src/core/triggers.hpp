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
// - Rolling against the gear in (backwards in a forward gear after a slide, or
//   forwards in reverse) the game reads the triggers by where the car rolls, so the
//   brake alone goes to the one that brakes that way: its RT while rolling
//   backwards, its LT while rolling forwards.
// With the throttle pressed too, the brake always passes, stopped or not: both
// triggers together are the game's burnout (the brake holds the car while the
// wheels spin, for donuts and launches), never a change of direction.
// Stopped with the brake alone, the game gets no brake, so the plugin holds the car
// itself (hold_brake): else it would creep, brake, creep, ... in gear or on a hill.
// With no drive to the wheels (the clutch in, neutral, the engine off) there is no burnout:
// then the brake alone counts, whatever the throttle does.
// Never the handbrake: it changes how the car drives.
#pragma once

#include <cstdint>
#include <optional>

namespace mt {

// Road speed (m/s) below which the car counts as stopped for the brake.
inline constexpr float kStoppedSpeed = 1.0f;
// The throttle (the pad's RT) pressed further than this counts as pressed.
// Not less: a trigger that rests a little in must not take the brake's hold off.
inline constexpr float kThrottlePressed = 0.1f;
// The brake (the pad's LT) pressed further than this counts as pressed.
inline constexpr float kBrakePressed = 0.05f;
struct TriggersIn {
    float lt = 0.0f;       // the pad's, 0..1
    float rt = 0.0f;       // the pad's, 0..1
    bool reverse = false;  // manual holds reverse
    bool stopped = false;  // the car is (nearly) stopped; false when its speed is unknown
    int rolling = 0;       // 1 forwards, -1 backwards, 0 neither or unknown (rolling_from)
    bool no_drive = false; // the clutch in, neutral or the engine off: the throttle can't move the car
};

struct TriggersOut {
    float lt = 0.0f;         // the game's LT
    float rt = 0.0f;         // the game's RT
    bool operator==(const TriggersOut&) const = default;
};

TriggersOut map_triggers(const TriggersIn& in);

// Whether the plugin holds the car still for the brake: LT alone, the car (nearly)
// stopped. Once held it stays so to twice that speed; faster (the hold isn't
// working, or a shove), the game's own brake has it again. `was`: the last answer.
// `no_drive`: the throttle doesn't matter then.
bool hold_brake(bool was, float lt, float rt, float speed, bool no_drive = false);

// One step of that hold: the speed along the car to set, from the one it has,
// slowing at 8 m/s2 to a full stop.
float hold_speed(float forward_speed, float dt_seconds);

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
// The speed along the way the car faces (m/s, negative: backwards) from its facing
// and velocity in the world; nullopt when they make no sense.
std::optional<float> forward_speed(const Vec3& facing, const Vec3& velocity);

// Whether the car drops (or is thrown up) rather than rolls: its speed up or down is not what its
// way forwards accounts for. Setting its speed along the way it faces would hang it in the air.
bool dropping(const Vec3& facing, const Vec3& velocity, float forward_speed);

// Which way the car rolls, from that speed and the last answer: beyond 1 m/s it
// counts, and it stays until under 0.5, so it doesn't flicker. Sliding sideways: 0.
int rolling_from(int was, float forward_speed);

// The two driving keys: held, or not.
struct DriveKeys {
    bool throttle = false, brake = false;
    bool operator==(const DriveKeys&) const = default;
};

// The pedals of someone driving with the keyboard, where the runner's reading of the keys
// can't be hooked (input_drive_keys). Where the runner gives the game the keys
// itself they never pass the pad's triggers; then the game's own word on its two pedals tells.
// Keys are all or nothing, so the touches the mod gives the triggers don't count, and only with
// the pad let go for a while. The game gets the keys as they are: in reverse its brake key
// drives and its throttle key brakes. One thread.
class KeyPedals {
public:
    struct Pedals {
        float throttle = 0.0f, brake = 0.0f;
        bool operator==(const Pedals&) const = default;
    };
    Pedals update(float accelerate, float brake, bool pad_used, bool reverse, std::uint64_t now) {
        if (pad_used) pad_ms_ = now;
        if (pad_ms_ != 0 && now < pad_ms_ + 300) return {};
        const float a = accelerate > 0.5f ? 1.0f : 0.0f, b = brake > 0.5f ? 1.0f : 0.0f;
        return reverse ? Pedals{b, a} : Pedals{a, b};
    }

private:
    std::uint64_t pad_ms_ = 0;
};

}  // namespace mt
