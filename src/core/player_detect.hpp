// Which gearbox is the player's: the one whose throttle follows the pad's RT.
// Ported from Manual-6's mod.rs (Finder) by jackonick, GPL-3.0-or-later.
//
// Each gearbox update is evidence: a partly pressed trigger the throttle
// follows is strong (+3), a full or released one it agrees with weak (+1:
// parked cars agree with a released trigger, cars on the gas with a full one),
// any disagreement costs kNeeded (the player only 4). The player keeps its
// place until its own evidence fails, so a moment where every car looks alike
// (a red light) changes nothing. Fixed storage: no allocation on the physics
// thread. Not thread-safe; the caller decides how updates reach it.
#pragma once

#include <array>
#include <cstdint>

#include "core/gear_logic.hpp"

namespace mt {

class PlayerDetect {
public:
    static constexpr std::uint32_t kNeeded = 20;         // score that makes a candidate the player
    static constexpr std::uint32_t kPlayerCost = 4;      // what a disagreement costs the player
    static constexpr std::uint64_t kForgetMs = 2000;     // a gearbox not updated this long is dropped
    static constexpr std::size_t kCapacity = 128;        // gearboxes tracked at once

    // `gearbox` identifies the gearbox (its address), `throttle` the update's,
    // `rt` the pad's right trigger, `cut` whether the game may be holding the
    // throttle shut itself (see throttle_may_be_cut), `braking` whether the pad's LT
    // is pressed: the game may then drive the throttle from it (backing up, also in
    // a slide), so a disagreement costs the player nothing. Whether it is the player's.
    bool observe(std::uint64_t gearbox, float throttle, float rt, bool cut, std::uint64_t now_ms,
                 bool braking = false);

    // The player sits at the wheel (`seated`), in the seat taken as the `seat`-th. Once
    // the trigger has been followed long enough there, the car is sure to be theirs and
    // stays so until the seat changes, however the game cuts the throttle (traction,
    // damage, a scene): only disagreeing for kUnsureMs without a break ends it.
    void seat(bool seated, std::uint32_t seat);
    // Long enough: this many updates with the trigger partly pressed, or as many each with it
    // pressed and let go (a parked car never does the first, a car on the gas the second).
    // Until then the car is given up only for another that follows the pressed trigger.
    static constexpr std::uint32_t kSure = 40;
    static constexpr std::uint64_t kUnsureMs = 5000;
    bool sure() const { return seated_ && (sure_ >= kSure || (pressed_ >= kSure && released_ >= kSure)); }

    // No evidence either way: `gearbox` was updated at `now` (so it isn't forgotten)
    // and keeps its score and place. Whether it is the player's.
    bool keep(std::uint64_t gearbox, std::uint64_t now_ms);

    std::uint64_t player() const { return player_; }

private:
    struct Candidate {
        std::uint64_t gearbox = 0;  // 0 = empty slot
        std::uint32_t score = 0;
        std::uint64_t seen = 0;
    };
    std::array<Candidate, kCapacity> candidates_{};
    std::uint64_t player_ = 0;
    bool seated_ = false;
    std::uint32_t seat_ = 0;
    std::uint32_t sure_ = 0;       // for player_, in this seat: followed partly pressed,
    std::uint32_t pressed_ = 0;    // pressed at all
    std::uint32_t released_ = 0;   // and let go
    void unsure() { sure_ = pressed_ = released_ = 0; }
    std::uint64_t agreed_ = 0;     // when player_ last did not disagree
};

// Whether the game may be holding the throttle shut itself: a shift under way
// or revs at the limiter (95% of top or more).
bool throttle_may_be_cut(const GearboxView& b, const EngineReading& e);

}  // namespace mt
