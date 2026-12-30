// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission,
// whose hooks and lookups come from Kerosene by ACDevkit (MIT), https://github.com/ACDevkit/Kerosene.
// What the game knows of a vehicle, by its ECS component accessors, direct engine/climate/voltage/boost probes,
// and short-lived pedal override helper. Everything is off unless the
// code there is, byte for byte, what is known of the supported game build.
#pragma once

#include <cstdint>
#include <limits>

namespace mt::plugin {

struct EcsVehicleInfo {
    std::uint32_t ecs_id = 0;
    std::uintptr_t gearbox = 0;
    std::uintptr_t engine = 0;
    std::uintptr_t control = 0;
    std::uintptr_t audio_owner = 0;  // whose its sounds are
    std::uintptr_t vehicle = 0;      // the vehicle itself
    std::uintptr_t engine_comp = 0;
    std::uint32_t model_joaat = 0;   // its model's name, hashed as of old
    bool is_electric = false;
    bool valid = false;
};

struct DirectEngineProbe {
    float coolant_c = std::numeric_limits<float>::quiet_NaN();
    float outside_c = std::numeric_limits<float>::quiet_NaN();
    float voltage = std::numeric_limits<float>::quiet_NaN();
    float load_pct = 0.0f;
    bool valid = false;
};

struct TurboProbe {
    bool fitted = false;
    float signal = 0.0f;  // 0..1 normalized turbo voice output
};

// Initializes ECS resolvers with the game image base (from VISE target_image()).
void ecs_init(std::uintptr_t image_base);
bool ecs_layout_ok();

// Resolves the vehicle's ECS ID and drivetrain components from its 2-cell script handle.
EcsVehicleInfo ecs_inspect_vehicle(std::uint64_t veh_lo, std::uint64_t veh_hi);

// Writes a short-lived pedal input override (gas or brake, 0..1) directly to the vehicle controller.
void ecs_write_pedal(std::uintptr_t control, std::uint64_t action, float value, int duration_ms = 55);

// Sets the speed a combustion engine turns at, in rpm. False when it can't.
bool ecs_set_engine_rpm(const EcsVehicleInfo& info, float rpm);

// Its gears and torque (real_world_tunes; DriveLab's, MIT). The two caps are the most the engine may give.
struct EcsTune {
    float ratios[10]{};
    std::size_t count = 0;
    float torque = 0.0f, engine_cap = 0.0f, drive_cap = 0.0f;
    bool in_first = false;  // in gear 0: reverse, in what has one
    bool valid = false;
};
EcsTune ecs_read_tune(const EcsVehicleInfo& info);
bool ecs_write_tune(const EcsVehicleInfo& info, const EcsTune& tune);

// Reads coolant/motor temp, ambient outside temp, battery/alternator voltage, and engine load.
DirectEngineProbe ecs_probe_engine(const EcsVehicleInfo& info);

// Reads turbo voice presence and normalized spool signal (0..1).
TurboProbe ecs_probe_turbo(const EcsVehicleInfo& info);

// Triggers the game's clean exhaust-only pop (native_lift=false) or native
// throttle-release overrun rumble (native_lift=true) via the 0x500604c voice router.
bool ecs_trigger_exhaust_pop(std::uint32_t ecs_id, bool native_lift = false, float intensity = 0.85f);

}  // namespace mt::plugin
