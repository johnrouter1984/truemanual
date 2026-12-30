// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission,
// whose hooks and lookups come from Kerosene by ACDevkit (MIT), https://github.com/ACDevkit/Kerosene.
// SafetyHook mid-function hooks for build 1.0.2.1:
//   - Per-wheel speed telemetry (0x5198abf) for TCS and the triggers' feedback
//   - Per-wheel angular velocity / drive-impulse intervention (0x51911f8) for Line-Lock & ESC
//   - Free-rev neutral audio RPM pitch (0x83ea47)
//   - Turbo spool audio on Launch Control (0xa9f4a5)
//   - Exhaust pops through the car's own exhaust and surroundings (0x8409e6)
//   - Dashboard 51-float packet capture (0x3d3d80e) for oil temp & battery voltage
//   - Whole functions, from DriveLab (MIT), https://codefloe.com/eswrg1243124srg/DriveLab: the exhaust's volume
//     (0x83cad0), the tires (0x5191270) and the steering of the wheels (0x5135ca0)
// Every hook validates its exact byte signature before installing, and none goes in until a setting needs it.
#pragma once

#include <cstdint>
#include <limits>

#include "core/drivetrain_assist.hpp"

namespace mt::plugin {

struct WheelBrakeCmd {
    std::uintptr_t gearbox = 0;
    std::uintptr_t engine = 0;
    std::uint8_t wheel_mask = 0;  // bit0=FL, bit1=FR, bit2=RL, bit3=RR
    bool line_lock = false;       // true = cap wheels to 0 rad/s (full hold), false = slip-limited ESC
    float vehicle_speed_ms = 0.0f;
    float esc_strength = 0.0f;  // 0..1
    std::uint64_t stamp_ms = 0;
};

struct DashboardTelemetry {
    float oil_temp_c = std::numeric_limits<float>::quiet_NaN();
    float voltage = std::numeric_limits<float>::quiet_NaN();
    bool valid = false;
};

// Which hooks a feature needs.
enum MidHook : std::uint32_t {
    kHookWheels = 1,    // TCS
    kHookBrake = 2,     // line lock, ESC
    kHookFreeRev = 4,   // the sound of free revs
    kHookTurbo = 8,     // the turbo at a launch
    kHookDash = 16,     // oil temperature, battery
    kHookExhaust = 32,  // pops, burble, Jake brake
    kHookEcho = 64,     // their echo (exhaust_dynamics)
    kHookVolume = 128,  // the exhaust's volume
    kHookTyres = 256,   // tire heat
    kHookSteer = 512,   // rear-wheel steering
};

void mid_hooks_init(std::uintptr_t image_base);
// Puts in those of `hooks` not in yet, each tried once. Script tick only.
void mid_hooks_want(std::uint32_t hooks);
void mid_hooks_remove();

// Sets the active player vehicle target for telemetry & audio hooks.
void mid_hooks_set_target(std::uint32_t ecs_id, std::uintptr_t gearbox, std::uintptr_t engine, std::uintptr_t audio_owner,
                          bool free_rev_active,
                          float free_rev_pitch, bool launch_spool_active, std::uint64_t now_ms);

// How closed in the player's car stands, 0 (open air) to 1 (a tunnel), and how strong the echo is.
void mid_hooks_set_echo(ExhaustDynamics mode, float enclosure);

// The player's exhaust louder by so much, and its engine by a third of that.
void mid_hooks_set_louder(float db);

// Tire heat and rear-wheel steering, for the car the player drives. To be said again each tick.
struct ChassisCmd {
    std::uintptr_t vehicle = 0;  // 0 = none
    std::uint32_t model = 0;
    bool tyre_heat = false, rear_steering = false;
    float ahead_ms = 0.0f, slide_deg = 0.0f;
};
void mid_hooks_set_chassis(const ChassisCmd& cmd);

// Submits a per-wheel brake/line-lock command (pass wheel_mask=0 to cancel).
void mid_hooks_set_wheel_brake(const WheelBrakeCmd& cmd);

// Polls the latest per-wheel linear speeds (m/s) for the active vehicle.
WheelSpeeds mid_hooks_poll_wheels();

// Polls the latest dashboard packet values (oil temp, voltage).
DashboardTelemetry mid_hooks_poll_dashboard();

// Arms the 0x500604c audio mixer voice router on the calling thread so the next
// 0x8407b0 exhaust event routes strictly to the clean exhaust-only pop pair
// (lift_mode=false) or native throttle-release overrun rumble clip (lift_mode=true).
bool mid_hooks_exhaust_router_ready();
void mid_hooks_arm_exhaust_router(std::uint32_t route_mask, bool lift_mode);
void mid_hooks_disarm_exhaust_router();

}  // namespace mt::plugin
