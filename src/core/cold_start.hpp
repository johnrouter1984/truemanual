// Whether the car the player just sat down in was standing there with its engine off. By
// then the game may be starting it already, so the engine is looked at on the way in.
#pragma once

#include <optional>

namespace mt {

// `Car` identifies a vehicle. One thread.
template <typename Car>
class ColdStart {
public:
    // On the way into `car` (or out of it): the first look counts. `runs`: asks for its engine.
    template <typename Runs>
    void approach(const Car& car, Runs runs) {
        at_wheel_ = false;
        if (!runs_ || !(car_ == car)) {
            car_ = car;
            runs_ = runs();
        }
    }

    // Outside, not on the way into one.
    void away() {
        at_wheel_ = false;
        runs_.reset();
    }

    // At the wheel of `car`. An answer once per time sitting down there: true if it was dead.
    template <typename Runs>
    std::optional<bool> at_wheel(const Car& car, Runs runs) {
        if (at_wheel_ && car_ == car) return std::nullopt;
        approach(car, runs);
        at_wheel_ = true;
        const bool dead = !*runs_;
        runs_.reset();  // the next time in is looked at anew
        return dead;
    }

private:
    Car car_{};
    std::optional<bool> runs_;
    bool at_wheel_ = false;
};

}  // namespace mt
