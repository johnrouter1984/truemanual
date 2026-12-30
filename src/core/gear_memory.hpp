// The gear each car was left in, so getting back in carries on from it whatever the
// game has done to the gearbox meanwhile. Forgotten for a car driven in the game's own automatic.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "core/gear_logic.hpp"

namespace mt {

// Not thread-safe. No allocation.
class GearMemory {
public:
    // `handling`: the car's model data; `car`: which car it is, 0 = unknown. The game uses a
    // gearbox's address again for another car once this one is gone, maybe of the same model.
    void remember(std::uintptr_t gearbox, std::uintptr_t handling, std::int32_t gear, std::uint64_t car = 0) {
        Slot* at = nullptr;
        for (auto& s : slots_) {
            if (car != 0 && s.car == car && s.gearbox != gearbox) s = {};  // it has moved
            else if (s.gearbox == gearbox) at = &s;
        }
        if (at == nullptr) {
            at = &slots_[next_];
            next_ = (next_ + 1) % slots_.size();
        }
        if (car == 0 && at->gearbox == gearbox && at->handling == handling) car = at->car;
        *at = {gearbox, handling, car, gear};
    }

    std::optional<std::int32_t> recall(std::uintptr_t gearbox, std::uintptr_t handling, std::uint64_t car = 0) const {
        if (gearbox == 0) return std::nullopt;
        for (const auto& s : slots_)
            if (car != 0 && s.car == car && s.handling == handling) return s.gear;
        for (const auto& s : slots_)
            if (s.gearbox == gearbox && s.handling == handling && (car == 0 || s.car == 0)) return s.gear;
        return std::nullopt;
    }

    // Driven in the game's own automatic since: there is no gear the driver left it in.
    void forget(std::uintptr_t gearbox, std::uint64_t car = 0) {
        for (auto& s : slots_)
            if (s.gearbox == gearbox || (car != 0 && s.car == car)) s = {};
    }

private:
    struct Slot {
        std::uintptr_t gearbox = 0, handling = 0;
        std::uint64_t car = 0;
        std::int32_t gear = 0;
    };
    std::array<Slot, 16> slots_{};
    std::size_t next_ = 0;
};

// The gear to hold on taking over a car (reverse_gear): the one it was left in. In a car
// not driven before, first if the game has reverse in: only the driver picks reverse.
// -1: the gear it is in.
inline std::int32_t starting_gear(const GearboxView& b, std::optional<std::int32_t> left_in) {
    if (left_in) return *left_in < kNeutral ? b.first : *left_in;  // P and S are the selector's
    return has_reverse_gear(b) && b.engaged == b.reverse ? b.first : -1;
}

}  // namespace mt
