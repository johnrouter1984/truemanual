// The game's word on whether the player sits in a vehicle (spike S4): a VISE
// script tick asks IS_PED_SITTING_IN_ANY_VEHICLE and IS_PED_ON_FOOT about the
// player ped and writes SharedState::in_vehicle. Optional: without natives the
// plugin finds the player's car from the throttle alone, as Manual-6 does.
// It also looks up the gearbox of the car the player sits in (core/player_gearbox.hpp).
#pragma once

#include <cstdint>

#include <vise.h>

namespace mt::plugin {

void vehicle_probe_install(const vise_host_api_v1* host, std::uintptr_t image_base);
void vehicle_probe_shutdown(const vise_host_api_v1* host);

// The player's ped, as two cells. False when the game doesn't say. Script thread only.
bool player_ped(const vise_host_api_v1* host, std::uint64_t& lo, std::uint64_t& hi);

}  // namespace mt::plugin
