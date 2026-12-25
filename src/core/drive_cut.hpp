// Taking the drive off the wheels (neutral, the clutch, the car held on the brake) and
// giving it back. The gearbox's drive state 3, no drive, is otherwise only a moment in a
// shift: a car left in it revs and doesn't move, in any gear, for good. So 3 is never
// taken for a car's own state, and one stuck in it is freed.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mt {

inline constexpr std::int32_t kNoDrive = 3;     // no torque to the wheels
inline constexpr std::int32_t kDriveFading = 4;  // torque times the clutch, as a shift ends
inline constexpr std::int32_t kFullDrive = 0;

// The state to put back at a gearbox's next update: the saved one, unless something
// else was written meanwhile (the game, as the engine starts): then that stands.
inline std::int32_t drive_to_restore(std::int32_t now, std::int32_t saved) { return now == kNoDrive ? saved : now; }

// A clutch that slips (clutch_bite): the same, but with part of the drive, by the gearbox's own
// clutch; what that read before goes back too. Not thread-safe.
struct Slip {
    std::uintptr_t gearbox = 0;  // 0 = none
    std::int32_t drive = kFullDrive;
    float now = 1.0f, target = 1.0f;
    float written = 1.0f;

    // Whether to put it all back in a gearbox that reads so now; the game's own later word stands.
    bool restores(std::uintptr_t key, std::int32_t drive_now) const { return gearbox == key && drive_now == kDriveFading; }
};

// The drive states taken away, by gearbox. More than one, since the player can change
// cars before the last one is updated again. Any thread; a gearbox is on one at a time.
class DriveSaves {
public:
    void save(std::uintptr_t gearbox, std::int32_t drive) {
        for (auto& s : slots_) {
            std::uintptr_t free = 0;
            if (s.gearbox.load(std::memory_order_relaxed) == gearbox ||
                s.gearbox.compare_exchange_strong(free, gearbox, std::memory_order_relaxed)) {
                s.drive.store(drive, std::memory_order_relaxed);
                return;
            }
        }
        // Full of cars that are gone: the oldest place goes.
        auto& s = slots_[next_.fetch_add(1, std::memory_order_relaxed) % slots_.size()];
        s.drive.store(drive, std::memory_order_relaxed);
        s.gearbox.store(gearbox, std::memory_order_relaxed);
    }

    // Whether a state is saved for the gearbox; it is then forgotten here.
    bool take(std::uintptr_t gearbox, std::int32_t& drive) {
        for (auto& s : slots_) {
            if (s.gearbox.load(std::memory_order_relaxed) != gearbox) continue;
            drive = s.drive.load(std::memory_order_relaxed);
            s.gearbox.store(0, std::memory_order_relaxed);
            return true;
        }
        return false;
    }

private:
    struct Slot {
        std::atomic<std::uintptr_t> gearbox{0};
        std::atomic<std::int32_t> drive{0};
    };
    std::array<Slot, 4> slots_{};
    std::atomic<std::size_t> next_{0};
};

// A car stuck without drive: no shift under way, the throttle pressed, (nearly) standing,
// and no drive for longer than any shift takes. Not thread-safe.
class StuckDrive {
public:
    static constexpr std::uint64_t kMs = 1000;

    // `wants_drive`: all of that but the time. Whether to give the drive back now.
    bool check(std::uintptr_t gearbox, bool wants_drive, std::int32_t drive, std::uint64_t now) {
        const bool gap = now < last_ || now - last_ > 100;  // not updated for a while: paused, parked
        last_ = now;
        if (gap || !wants_drive || (drive != kNoDrive && drive != kDriveFading) || gearbox != gearbox_) {
            gearbox_ = gearbox;
            since_ = now;
            return false;
        }
        if (now - since_ < kMs) return false;
        since_ = now;
        return true;
    }

private:
    std::uintptr_t gearbox_ = 0;
    std::uint64_t since_ = 0;
    std::uint64_t last_ = 0;
};

}  // namespace mt
