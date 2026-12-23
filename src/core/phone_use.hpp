// Whether the player is using the phone in the car, so the shift buttons are its own.
// Nothing found so far says so for certain there, so: the button that opens it (D-pad up)
// starts it, and what the game says of the phone, whatever its values mean, is watched
// for a change right after. Once that has shown the phone opening and closing, it alone
// decides; until then the buttons pressed do.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/pad.hpp"

namespace mt {

// From the buttons alone: open from D-pad up on, for as long as the phone goes on being
// used; not long after B, which may have closed it. The input thread.
class PhoneKeys {
public:
    static constexpr std::uint64_t kUsedMs = 8000, kBackMs = 2500;
    static constexpr std::uint32_t kButtons =
        button::kUp | button::kDown | button::kLeft | button::kRight | button::kA | button::kB | button::kX | button::kY;

    bool update(std::uint32_t buttons, bool driving, std::uint64_t now) {
        const std::uint32_t pressed = buttons & ~was_ & kButtons;
        was_ = buttons;
        if (!driving || now >= until_) until_ = 0;
        if (driving && (pressed & button::kUp) != 0 && until_ == 0) opened_ = now;
        if (driving && ((pressed & button::kUp) != 0 || (pressed != 0 && until_ != 0)))
            until_ = now + ((pressed & ~button::kB) != 0 ? kUsedMs : kBackMs);
        return until_ != 0;
    }
    std::uint64_t opened() const { return opened_; }  // when it was last opened, 0 = never

private:
    std::uint32_t was_ = 0;
    std::uint64_t until_ = 0, opened_ = 0;
};

// From the game: values that say something of the phone. One that changes just after the
// phone was opened by its button has it open until it is back as it was. The script tick.
class PhoneSignal {
public:
    static constexpr std::size_t kValues = 3;
    using Values = std::array<std::int32_t, kValues>;

    // `opened`: PhoneKeys::opened(). `busy`: really driving on (fast, on the throttle).
    bool update(const Values& v, std::uint64_t opened, bool busy, std::uint64_t now) {
        const std::uint64_t ms = now > last_ && now - last_ < 500 ? now - last_ : 0;
        last_ = now;
        if (opened != opened_) {
            opened_ = opened;
            if (open_ == kValues) at_rest_ = steady_;
        }
        for (std::size_t i = 0; i < kValues; ++i) {
            if (v[i] != value_[i]) {
                value_[i] = v[i];
                since_[i] = now;
            }
            if (open_ == kValues && opened_ != 0 && now < opened_ + 2500 && !odd_[i] && v[i] != at_rest_[i]) {
                open_ = i;
                open_since_ = now;
                busy_ms_ = 0;
            }
            if (now - since_[i] >= 500) steady_[i] = v[i];
        }
        if (open_ == kValues) return false;
        busy_ms_ += busy ? ms : 0;
        if (v[open_] == at_rest_[open_]) {
            // A blink proves nothing.
            if (now - open_since_ >= 1500) proven_ = true;
            open_ = kValues;
        } else if (busy_ms_ >= 10000) {
            // Nobody drives like that with the phone: it is about something else.
            odd_[open_] = true;
            proven_ = false;
            open_ = kValues;
        }
        return open_ != kValues;
    }
    bool proven() const { return proven_; }

private:
    Values value_{}, steady_{}, at_rest_{};
    std::array<std::uint64_t, kValues> since_{};
    std::array<bool, kValues> odd_{};
    std::size_t open_ = kValues;  // which value has it open, kValues = none
    std::uint64_t opened_ = 0, open_since_ = 0, busy_ms_ = 0, last_ = 0;
    bool proven_ = false;
};

}  // namespace mt
