// The gearbox of the car the player sits in, looked up rather than guessed: the game keeps a
// vehicle's parts in tables by the vehicle's number, and one of the parts points at the gearbox.
// (VISE docs/architecture/gta6-scarlett-ecs-reference.md and docs/re-deep/ecs-components-1.0.2.1.json:
// _SET_VEHICLE_MAXIMUM_AND_MINIMUM_GEAR reaches the very gear fields the gearbox update uses that way.)
#pragma once

#include <cstdint>
#include <optional>

#include "core/game_facts.hpp"

namespace mt {

// `read.template operator()<T>(address)` gives std::optional<T>: nothing where there is no memory.
// 0: not found.
template <typename Read>
std::uintptr_t gearbox_of_vehicle(std::uintptr_t base, std::uintptr_t vehicle, Read read) {
    namespace v = game::vehicle;
    if (vehicle == 0) return 0;
    const auto number = read.template operator()<std::uint32_t>(vehicle + v::kNumber);
    if (!number || (*number & v::kKindMask) != v::kKindVehicle) return 0;
    const auto per_vehicle = read.template operator()<std::uint32_t>(base + v::kPartsPerVehicleRva);
    const auto index = read.template operator()<std::uint64_t>(base + v::kPartIndexRva);
    const auto pools = read.template operator()<std::uint64_t>(base + v::kPartPoolsRva);
    if (!per_vehicle || !index || !pools || *index == 0 || *pools == 0) return 0;
    if (*per_vehicle <= v::kDrivetrainPart || *per_vehicle > 256) return 0;
    const std::uint64_t row = static_cast<std::uint64_t>(*number & v::kSlotMask) * *per_vehicle;
    const auto at = read.template operator()<std::uint16_t>(*index + (row + v::kDrivetrainPart) * 2);
    if (!at || *at == 0xFFFF) return 0;
    const auto first = read.template operator()<std::uint64_t>(*pools + v::kDrivetrainPart * 16);
    const auto size = read.template operator()<std::uint64_t>(*pools + v::kDrivetrainPart * 16 + 8);
    if (!first || !size || *first == 0 || *size == 0 || *size > 0x10000) return 0;
    return static_cast<std::uintptr_t>(read.template operator()<std::uint64_t>(*first + *at * *size + v::kPartGearbox).value_or(0));
}

// Whether a gearbox being updated is the player's by that lookup. The lookup counts once a gearbox
// it named was really seen updating: until then (or without it) the engine speed has to tell.
enum class LookedUp : std::uint8_t { Unknown, Yes, No };
inline LookedUp looked_up(std::uint64_t gearbox, std::uint64_t players, bool proven) {
    if (players == 0) return LookedUp::Unknown;
    if (gearbox == players) return LookedUp::Yes;
    return proven ? LookedUp::No : LookedUp::Unknown;
}

}  // namespace mt
