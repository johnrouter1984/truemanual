// What the optional features do once a game frame: the assists, engine braking, the exhaust,
// and what the widgets show. Put together after NativeTransmission by 0xAuro
// (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission.
#pragma once

#include <cstdint>

#include <vise.h>

namespace mt::plugin {

struct ExtrasCar {
    std::uint64_t lo = 0, hi = 0;  // its script handle
    std::uint64_t ped_lo = 0, ped_hi = 0;
};

void extras_init(const vise_host_api_v1* host, std::uintptr_t image_base);
// The player at the wheel of a car. Script tick only, as all of these. First whether it is an electric one, which
// what comes between the two goes by.
void extras_know(const ExtrasCar& car);
void extras_drive(const ExtrasCar& car, float dt);
// Not at the wheel.
void extras_idle();

// The player is out of the car, already said to everyone (in_vehicle).
void extras_left();
void extras_shutdown();

}  // namespace mt::plugin
