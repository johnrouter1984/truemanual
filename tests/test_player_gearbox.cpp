#include <cstring>
#include <map>

#include <doctest/doctest.h>

#include "core/player_gearbox.hpp"
#include "core/realism.hpp"
#include "core/shared_state.hpp"

using namespace mt;
namespace v = game::vehicle;

namespace {
struct Memory {
    std::map<std::uint64_t, std::uint64_t> at;
    template <typename T>
    std::optional<T> operator()(std::uint64_t a) const {
        const auto it = at.find(a);
        if (it == at.end()) return std::nullopt;
        return static_cast<T>(it->second);
    }
};

constexpr std::uint64_t kBase = 0x140000000, kCar = 0x5000000, kIndex = 0x6000000, kPools = 0x7000000, kParts = 0x8000000;

Memory world() {
    Memory m;
    m.at[kCar + v::kNumber] = 0xFFC00000u | v::kKindVehicle | 7;  // the 7th vehicle
    m.at[kBase + v::kPartsPerVehicleRva] = 51;
    m.at[kBase + v::kPartIndexRva] = kIndex;
    m.at[kBase + v::kPartPoolsRva] = kPools;
    m.at[kIndex + (7 * 51 + 0x10) * 2] = 3;
    m.at[kPools + 0x100] = kParts;
    m.at[kPools + 0x108] = 0xA0;
    m.at[kParts + 3 * 0xA0 + 0x10] = 0x26cc68110;
    return m;
}
std::uintptr_t find(const Memory& m, std::uintptr_t car = kCar) { return gearbox_of_vehicle(kBase, car, m); }
}  // namespace

TEST_CASE("the player's gearbox is found from the car they sit in") {
    CHECK(find(world()) == 0x26cc68110);
    CHECK(find(world(), 0) == 0);
    Memory ped = world();
    ped.at[kCar + v::kNumber] = 0x60000 | 7;
    CHECK(find(ped) == 0);
    Memory none = world();
    none.at[kIndex + (7 * 51 + 0x10) * 2] = 0xFFFF;  // no drivetrain: a boat, a trailer
    CHECK(find(none) == 0);
    // Whatever can't be read: nothing found.
    for (const auto& [a, value] : world().at) {
        Memory hole = world();
        hole.at.erase(a);
        CHECK(find(hole) == 0);
    }
}

TEST_CASE("the lookup counts once it named a gearbox that is really updated") {
    CHECK(looked_up(1, 0, true) == LookedUp::Unknown);
    CHECK(looked_up(1, 1, false) == LookedUp::Yes);
    CHECK(looked_up(2, 1, false) == LookedUp::Unknown);
    CHECK(looked_up(2, 1, true) == LookedUp::No);  // a parked car beside it, its engine off too
}

TEST_CASE("the brake holds whatever RT does while no drive reaches the wheels") {
    SharedState s;
    s.manual = true;
    s.in_vehicle = static_cast<std::int8_t>(InVehicle::Yes);
    s.at_wheel_ms = s.pad_lt_ms = s.road_speed_ms = s.physics_ms = 1000;
    s.pad_lt.store(1.0f);
    CHECK(s.wants_hold(1000));
    s.rt.store(1.0f);
    CHECK_FALSE(s.wants_hold(1000));  // in gear: a burnout
    s.clutch = true;
    CHECK(s.wants_hold(1000));
    s.clutch = false;
    s.neutral_held = true;
    CHECK(s.wants_hold(1000));
    s.neutral_held = false;
    s.engine_off = true;  // starting it with a foot on the brake
    CHECK(s.wants_hold(1000));
    s.pad_lt.store(0.0f);
    CHECK_FALSE(s.wants_hold(1000));
}

TEST_CASE("with no drive to the wheels the brake is a brake at any throttle") {
    // Stopped: no burnout to ask for, so nothing that could back the car up; the engine may rev.
    CHECK(map_triggers({1, 1, false, true, 0, true}) == TriggersOut{0, 1});
    CHECK(map_triggers({1, 1, false, true, 0, false}) == TriggersOut{1, 1});
    // Rolling back down a hill, clutch in, revving: the game brakes on its RT then.
    CHECK(map_triggers({1, 1, false, false, -1, true}) == TriggersOut{0, 1});
    CHECK(map_triggers({0.5f, 1, false, false, -1, true}) == TriggersOut{0, 0.5f});
    CHECK(map_triggers({1, 1, true, false, 1, true}) == TriggersOut{1, 0});
    // Moving forwards: the brake as it is.
    CHECK(map_triggers({1, 1, false, false, 1, true}) == TriggersOut{1, 1});
}

TEST_CASE("a trigger resting a little in doesn't take the brake off") {
    CHECK(hold_brake(false, 1, 0.08f, 0));
    CHECK_FALSE(hold_brake(false, 1, 0.2f, 0));
    CHECK(hold_brake(false, 1, 0.2f, 0, true));
    CHECK_FALSE(hold_brake(false, 0, 0.2f, 0, true));
}

TEST_CASE("braked on a slope the reverse lights' touch of trigger is left out") {
    CHECK(idle_nudge(true, false, 1, 0, true, 0, true) == 0.0f);
    CHECK(idle_nudge(true, false, 1, 0, true, 0, false) == kReverseLightBraked);
    CHECK(idle_nudge(true, false, 0, 0, true, 0, true) == kReverseLightTrigger);
}
