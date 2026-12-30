// Game facts for GTA VI Xbox Series build 1.0.2.1 (game_scarlett_master.exe).
//
// All values come from Manual-6's SPEC.md by jackonick (GPL-3.0-or-later),
// https://github.com/jackonick/Manual-6, commit b81bb19. What each value means,
// where it came from and how sure we are: docs/facts/.
// RVAs are relative to the image base; VISE's target_image() gives the base.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace mt::game {

inline constexpr std::string_view kSupportedBuild = "1.0.2.1";

// ---- Gearbox update ----------------------------------------------------------
// rcx = gearbox, xmm1 = throttle 0..1, xmm2 = idle rad/s, xmm3 = top rad/s,
// 5th arg ([rsp+0x28] at entry) = engine speed rad/s, then 9 more stack args
// (14 in all); returns nothing its caller reads. Signature: plugin/gearbox_hook.cpp.
inline constexpr std::uint64_t kGearboxUpdateRva = 0x5199c60;
// push r15; push r14; push r13; push r12
inline constexpr std::array<std::uint8_t, 8> kGearboxUpdatePrologue = {
    0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54};

// ---- Gearbox fields (offsets from the gearbox pointer) -----------------------
namespace gearbox {
inline constexpr std::uint32_t kHandling = 0x08;      // ptr
inline constexpr std::uint32_t kRatios = 0x28;        // ptr to f32 per gear index
inline constexpr std::uint32_t kDriveState = 0x50;    // i32: 0 full, 1/2 full unless kNoTorque, 3 none, 4 x clutch
inline constexpr std::uint32_t kClutchNow = 0x58;     // f32
inline constexpr std::uint32_t kClutchTarget = 0x60;  // f32
inline constexpr std::uint32_t kNoTorque = 0x6c;      // u8
inline constexpr std::uint32_t kShiftTimer = 0x70;    // f32
inline constexpr std::uint32_t kEngaged = 0xc4;       // i32
inline constexpr std::uint32_t kWanted = 0xcc;        // i32
inline constexpr std::uint32_t kCount = 0xd4;         // i32
inline constexpr std::uint32_t kHighest = 0xd8;       // i32
inline constexpr std::uint32_t kLowest = 0xdc;        // i32
inline constexpr std::uint32_t kLimiterTop = 0xe0;    // i32
inline constexpr std::uint32_t kReverse = 0xe4;       // i32, -1 = none
inline constexpr std::uint32_t kFirst = 0xe8;         // i32

// From NativeTransmission by 0xAuro (GPL-3.0-or-later).
inline constexpr std::uint32_t kFinalDrive = 0x78;  // f32

inline constexpr std::int32_t kDriveStateNone = 3;    // no torque to the wheels (the clutch)
}  // namespace gearbox

// ---- From a vehicle to its gearbox (core/player_gearbox.hpp) ------------------
namespace vehicle {
// (const 16-byte handle*) -> CVehicle*, 0 = none. VISE's own menu calls it too, with this check of its first bytes.
inline constexpr std::uint64_t kResolveRva = 0x00D35050;
inline constexpr std::array<std::uint8_t, 12> kResolvePrologue = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8,
                                                                  0x76, 0x22, 0x70, 0xFF, 0x48, 0x85};
inline constexpr std::uint32_t kNumber = 0x9C;  // u32 in CVehicle: slot (17 bits), kind (5 bits), flags
inline constexpr std::uint32_t kSlotMask = 0x1FFFF, kKindMask = 0x3E0000, kKindVehicle = 0x40000;
inline constexpr std::uint64_t kPartsPerVehicleRva = 0x0ABBDFE4;  // u32
inline constexpr std::uint64_t kPartIndexRva = 0x0ABBDFF0;        // u16* [slot * parts per vehicle + part], 0xFFFF = none
inline constexpr std::uint64_t kPartPoolsRva = 0x0ABBE000;        // {base, size}* [part]
inline constexpr std::uint32_t kDrivetrainPart = 0x10;            // CVehicleECS_C10
inline constexpr std::uint32_t kPartGearbox = 0x10;               // ptr in it
}  // namespace vehicle

// ---- ECS component accessors & mid-function hook RVAs ----
// From NativeTransmission by 0xAuro (GPL-3.0-or-later), which has them from Kerosene by ACDevkit (MIT).
namespace ecs {
inline constexpr std::uint64_t kElectricCheckRva = 0x00575280;   // electric powertrain check
inline constexpr std::uint64_t kTransCompRva = 0x05056860;       // trans component (+0x10 = gearbox)
inline constexpr std::uint64_t kEngineCompRva = 0x050572A0;      // engine component (+0xf0 = engine array)
inline constexpr std::uint64_t kControlCompRva = 0x04EC2D10;     // vehicle control component
inline constexpr std::uint64_t kPedalWriteRva = 0x05299A50;      // (ctrl, action, float[2], count, duration_ms)
inline constexpr std::uint64_t kAudioCompRva = 0x0506C3D0;       // audio owner component
inline constexpr std::uint64_t kAudioVoiceFindRva = 0x04DD9C70;  // find audio voice by joaat
inline constexpr std::uint64_t kExhaustEventRva = 0x008407B0;    // trigger native exhaust audio event
inline constexpr std::uint64_t kOutsideTempRva = 0x0AB46358;     // f32 ambient temperature (C)
inline constexpr std::uint64_t kVoltageRunRva = 0x06178C1C;      // f32 alternator voltage
inline constexpr std::uint64_t kVoltageOffRva = 0x06178C0C;      // f32 battery voltage

// Mid-function hook sites (verified against byte signatures before patching).
inline constexpr std::uint64_t kAudioRpmMidRva = 0x0083EA47;        // free-rev neutral audio RPM pitch
inline constexpr std::uint64_t kAudioMixMidRva = 0x0500604C;        // vehicle audio mix / turbo / lift
inline constexpr std::uint64_t kWheelReadMidRva = 0x05198ABF;       // per-wheel speed telemetry
inline constexpr std::uint64_t kWheelBrakeMidRva = 0x051911F8;      // per-wheel brake / line-lock / ESC
inline constexpr std::uint64_t kDashboardMidRva = 0x03D3D80E;       // 51-float dashboard publish
inline constexpr std::uint64_t kExhaustReverbMidRva = 0x008409E6;   // where an exhaust event's sound is made
inline constexpr std::uint64_t kAudioVolumesRva = 0x0083CAD0;        // (sound, f32* engine dB, f32* exhaust dB)
inline constexpr std::uint64_t kTyrePrepareRva = 0x05191270;         // a vehicle's tires, each physics step
inline constexpr std::uint64_t kSteerWheelsRva = 0x05135CA0;         // turns a vehicle's wheels, each physics step
inline constexpr std::uint64_t kAudioInitAddEnvIdRva = 0x052B3020;  // (sound init, u32 id)

inline constexpr std::uint64_t kPedalGasAction = 0xEA0151DC00000000ull;
inline constexpr std::uint64_t kPedalBrakeAction = 0x0E83633C00000000ull;
inline constexpr std::uint32_t kExhaustPopHash = 0x5F6B9093u;
inline constexpr std::uint32_t kExhaustLiftHash = 0xD09AE492u;
inline constexpr std::uint32_t kTurboVoiceHash = 0x63CB9F3Eu;  // joaat("turbo")
}  // namespace ecs

// ---- Natives (called by hash through VISE) -----------------------------------
namespace native {
// From NativeTransmission by 0xAuro.
inline constexpr std::uint64_t kIsPedArmed = 0xF5C1568E3496F097ull;                   // (ped, i32 kinds) -> bool
inline constexpr std::uint64_t kGetVehicleClass = 0xB9A1D69F41F0839Eull;              // (vehicle) -> i32
inline constexpr std::uint64_t kGetVehiclePetrolCapAndLevel = 0x9D3825FF88C2ACF0ull;  // (vehicle, f32*, f32*)
inline constexpr std::uint64_t kGetOffsetFromEntityGivenWorld = 0xD3651963B68394E5ull;
inline constexpr std::uint64_t kGetOffsetFromEntityInWorld = 0x4F1ED7B7E7660CD7ull;       // (entity, vector) -> vector
inline constexpr std::uint64_t kStartSyncLosProbe = 0x5CE1AA79C886F927ull;                // (from, to, flags, not, options) -> i32
inline constexpr std::uint64_t kGetShapeTestResult = 0xAEF704E212175383ull;               // (i32, hit*, end*, normal*, entity*, 0) -> 2 = done
inline constexpr std::uint64_t kSetVehicleControlInputFloat = 0x67ECBD982B3D09A5ull;      // (vehicle, u64 action, f32, 0)
inline constexpr std::uint64_t kGetCurrentModItemInSlotOnVehicle = 0x5F92584040AFFA8Bull;  // (vehicle, u32 slot) -> u32, 0 = stock
inline constexpr std::uint32_t kEngineSlot = 0x1324C9DAu, kInductionSlot = 0xDA2AA669u;
inline constexpr std::uint64_t kHasNamedPtfxAssetLoaded = 0x6EC70A299A448D0Dull;
inline constexpr std::uint64_t kRequestNamedPtfxAsset = 0x43F2B1700D4DCAC4ull;
inline constexpr std::uint64_t kUseParticleFxAsset = 0x3DCB22ED5EF24F80ull;
inline constexpr std::uint64_t kStartPtfxNonLoopedOnEntity = 0xECCBF9DEA3198DF7ull;
inline constexpr std::uint64_t kPlayerPedId = 0x6471F11FF69D8A77ull;  // () -> ped (2 cells)
inline constexpr std::uint64_t kIsPedSittingInAnyVehicle = 0x124601077D955A79ull;
inline constexpr std::uint64_t kIsPedRunningMobilePhoneTask = 0x7D0DA88AD501AD08ull;  // (ped, bool) -> bool
inline constexpr std::uint64_t kIsPedOnFoot = 0x4C80A64DFE011982ull;
inline constexpr std::uint64_t kGetEntitySpeed = 0x5ACC207E04945AEFull;
// VISE docs/natives-verified-1.0.2.1.md; a vector returns as two cells: x and y, then z.
inline constexpr std::uint64_t kGetVehiclePedIsUsing = 0xE5D157829F6B52FEull;    // (ped, bool) -> vehicle (2 cells)
inline constexpr std::uint64_t kGetEntityForwardVector = 0xA44F6468DBED263Full;  // (entity) -> vector
inline constexpr std::uint64_t kGetEntitySpeedVector = 0x95BE623A0D24F67Eull;    // (entity, bool relative) -> vector
inline constexpr std::uint64_t kGetControlNormal = 0xACD84A9C13C36472ull;  // (i32 pad, u32 control) -> f32
inline constexpr std::uint32_t kControlAccelerate = 0x5B9FD4E2u;  // joaat("INPUT_VEH_ACCELERATE")
inline constexpr std::uint32_t kControlBrake = 0x6E1F639Bu;       // joaat("INPUT_VEH_BRAKE")
inline constexpr std::uint64_t kIsEntityInAir = 0xB68DFF497791C813ull;  // (entity) -> bool
inline constexpr std::uint64_t kGetPedInVehicleSeat = 0x8F49AC9944BF22DDull;  // (vehicle, i32 seat, -1 = driver) -> ped
inline constexpr std::uint64_t kGetEntityModel = 0x6DEF2C9A2589560Cull;       // (entity) -> u64
// (u64 model) -> bool. The names as VISE's scripts/sync-vi-natives.py corrects them.
inline constexpr std::uint64_t kIsThisModelACar = 0x53852E42645E00E9ull;
inline constexpr std::uint64_t kIsThisModelABike = 0xDEDA33888CCE42E0ull;
inline constexpr std::uint64_t kIsThisModelABicycle = 0xD7CA5AE9D45F5198ull;
inline constexpr std::uint64_t kIsThisModelABoat = 0xA48BC4EA86630383ull;
inline constexpr std::uint64_t kIsThisModelAHeli = 0x6241EB3F464A92E9ull;
inline constexpr std::uint64_t kIsThisModelAJetski = 0xB9874E62FB539C94ull;
inline constexpr std::uint64_t kIsThisModelAPlane = 0x535078529427C5E3ull;
inline constexpr std::uint64_t kIsThisModelATrain = 0x3E120E8B03F73707ull;
inline constexpr std::uint64_t kIsThisModelAQuadbike = 0xEAFCEB0E8164EABFull;
inline constexpr std::uint64_t kSetVehicleForwardSpeed = 0x60ED09180606D50Bull;  // (vehicle, f32 m/s, bool) -> nothing
// (vehicle, bool): true lights them, false gives them back to the game (VISE docs/re-deep/vehicle-paints-cosmetics).
inline constexpr std::uint64_t kSetVehicleBrakeLights = 0x50DA6AD7E0691AF6ull;
// (vehicle, bool): true holds the handbrake until it is called with false. Not the player's own handbrake.
inline constexpr std::uint64_t kSetVehicleHandbrake = 0x3B1668EF6E41AE51ull;
inline constexpr std::uint64_t kIsCutscenePlaying = 0x5729033625EDA6F2ull;  // ANIMSCENE::_IS_CUTSCENE_PLAYING () -> bool
inline constexpr std::uint64_t kIsScreenFadedOut = 0x20D007B80AB8D37Full;         // () -> bool
inline constexpr std::uint64_t kGetIsLoadingScreenActive = 0x6F9A64F38E2B40A7ull;  // () -> bool
// (ped) -> bool, i32. What they answer in a car isn't known (PhoneSignal).
inline constexpr std::uint64_t kIsPedMobilePhoneActive = 0x7030AF245D52AA90ull;
inline constexpr std::uint64_t kGetMobilePhoneStateForPed = 0xA0567FFC02A30D36ull;
// Named VEHICLE::GET_VEHICLE_ENVEFF_SCALE, but it returns the engine's rpm, -1 for none
// (VISE docs/re-deep/vehicle-paints-cosmetics; its menu shows it). (vehicle) -> f32
inline constexpr std::uint64_t kGetVehicleEngineRpm = 0xC69FD0AC27EBDCDCull;
inline constexpr std::uint64_t kIsPedGettingIntoAVehicle = 0xA8DDB87144F9D4D4ull;  // (ped) -> bool
// From NativeTransmission by 0xAuro. Health is 0..1; what is set counts five times as far below 1 as what is
// read back (vehicle_probe). SET_VEHICLE_ENGINE_ON: (vehicle, bool on, bool instantly, bool no auto start).
inline constexpr std::uint64_t kGetVehicleEngineHealth = 0xBC4DDF7E6F240053ull;     // (vehicle) -> f32
inline constexpr std::uint64_t kSetVehicleEngineHealth = 0x74B9AB107423A466ull;     // (vehicle, f32) -> nothing
inline constexpr std::uint64_t kGetIsVehicleEngineRunning = 0xD33613CFE552CF8Aull;  // (vehicle) -> bool
inline constexpr std::uint64_t kSetVehicleEngineOn = 0x3465D18749B305EBull;
// INTERIOR::GET_INTERIOR_FROM_ENTITY (entity) -> i32, 0 = outdoors
inline constexpr std::uint64_t kGetInteriorFromEntity = 0xA89B909E4BE89767ull;
// GRAPHICS::_DRAW_SCRIPT_SPRITE_WITH_UV: dict key u64, texture hash u32, centre x, centre y, w, h (screen
// shares), heading (rad), r, g, b, a (0..255 ints), u1, v1, u2, v2 -> nothing (VISE's UI kit).
inline constexpr std::uint64_t kDrawScriptSpriteWithUv = 0x9F47B86CD5A28148ull;
// PAD::SET_CONTROL_SHAKE (i32 0 = the player's pad, i32 ms, i32 strength 0..255) -> nothing (VISE's phone uses it)
inline constexpr std::uint64_t kSetControlShake = 0xECA72F2AB74C7793ull;
// VISE docs/re-deep/cam-hud-streaming and re-shards: the camera drawn from now, in world metres; its rotation
// in radians ((i32 order, 2) -> vector). Bones: (entity, i32 name hash) -> i32, -1 = none; (entity, i32) -> vector.
inline constexpr std::uint64_t kGetFinalRenderedCamCoord = 0x13D4BE90ACAD1FDAull;
inline constexpr std::uint64_t kGetFinalRenderedCamRot = 0x7A22D9359FD97A42ull;
inline constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9ull;  // (entity, bool) -> vector
inline constexpr std::uint64_t kGetEntityBoneIndexByName = 0x3893EDB145357016ull;
inline constexpr std::uint64_t kGetWorldPositionOfEntityBone = 0xCB97E35A7D305AF1ull;
inline constexpr std::uint32_t kEngineBone = 0x1324C9DAu;  // joaat("engine")
inline constexpr std::uint64_t kGetFrameCount = 0x030EFF3E882056A7ull;  // MISC::GET_FRAME_COUNT () -> int
}  // namespace native

// ---- Tuning from Manual-6 ----------------------------------------------------
inline constexpr float kOverRevLimit = 1.15f;  // refuse a downshift above 115% of top speed (xmm3, the redline)

// ---- Not in Manual-6 ---------------------------------------------------------
// reverse_gear: a shift down from first into reverse is refused above this road
// speed (m/s, GET_ENTITY_SPEED; about 4.5 mph / 7 km/h).
inline constexpr float kReverseMaxSpeed = 2.0f;

}  // namespace mt::game
