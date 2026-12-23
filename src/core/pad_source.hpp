// Which of two places reads the player's pad: the runner's SDL3 (input_sdl3), or the
// game's own GameInput (input_gameinput), for pads the runner doesn't read through SDL
// (PlayStation pads over HID).
//
// SDL3 has it until the game is seen getting input that SDL gave nothing of. From then on
// GameInput keeps it: that is the last stop before the game, so it sees every pad.
#pragma once

#include <atomic>
#include <cstdint>

namespace mt {

class PadSource {
public:
    // SDL gave the game a button or a trigger just now. Any thread.
    void sdl_active(std::uint64_t now) { sdl_ms_.store(now, std::memory_order_relaxed); }
    std::uint64_t sdl_active_ms() const { return sdl_ms_.load(std::memory_order_relaxed); }
    bool gameinput() const { return gameinput_.load(std::memory_order_relaxed); }

    // One GameInput reading, `active` with any button or trigger. Whether it is ours to handle.
    bool gameinput_reads(bool active, std::uint64_t now) {
        if (gameinput()) return true;
        const std::uint64_t sdl = sdl_active_ms();
        const bool unexplained = active && !(sdl != 0 && (sdl > now || now - sdl < 250));
        if (!unexplained) {
            since_.store(0, std::memory_order_relaxed);
            reads_.store(0, std::memory_order_relaxed);
            return false;
        }
        std::uint64_t none = 0;
        since_.compare_exchange_strong(none, now, std::memory_order_relaxed);
        const std::uint64_t since = since_.load(std::memory_order_relaxed);
        const std::uint32_t reads = reads_.fetch_add(1, std::memory_order_relaxed) + 1;
        // Not for one stale reading after a stutter.
        if (since == 0 || now < since + 100 || reads < 5) return false;
        gameinput_.store(true, std::memory_order_relaxed);
        return true;
    }

private:
    std::atomic<std::uint64_t> sdl_ms_{0}, since_{0};
    std::atomic<std::uint32_t> reads_{0};
    std::atomic<bool> gameinput_{false};
};

// Whether it is time to hook GameInput at all: the player drives, the car moves, and SDL has
// had no input for a while. With a pad that SDL reads this never comes.
inline bool wants_gameinput(bool at_wheel, float speed, std::uint64_t sdl_active_ms, std::uint64_t moving_since,
                            std::uint64_t now) {
    if (!at_wheel || !(speed > 3.0f) || moving_since == 0 || now < moving_since) return false;
    if (sdl_active_ms == 0) return now - moving_since >= 2000;
    return now >= sdl_active_ms && now - sdl_active_ms >= 20000 && now - moving_since >= 20000;
}

}  // namespace mt
