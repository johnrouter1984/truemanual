// Which gearbox belongs to the player's car, for certain: the game tells the engine speed
// of the car the player sits in, and every gearbox update is given its own car's. The one
// that follows it through several different speeds is theirs. The throttle (PlayerDetect)
// is only a guess in between: other cars can follow it, and the player's need not.
// Fixed storage, not thread-safe.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace mt {

class RpmMatch {
public:
    static constexpr std::uint32_t kNeeded = 6;  // different speeds followed, less two for each miss
    static constexpr std::uint32_t kAlike = 15;  // samples matched at any speed: likely, if it alone does
    static constexpr std::uint64_t kQuietMs = 500;

    // The player sits in another car (or in one again): start over.
    void seat(std::uint32_t seat) {
        if (seat == seat_) return;
        seat_ = seat;
        known_ = 0;
        cars_ = {};
    }

    // One gearbox update: its engine speed in rpm, and the last sample of the player's
    // car's (`sample_no` counts them). Once per car and sample.
    void update(std::uintptr_t gearbox, float rpm, float sample, std::uint32_t sample_no, std::uint64_t now) {
        Car* c = find(gearbox, now);
        if (c->seen == 0) c->rpm.fill(rpm);
        c->rpm[c->at++ % c->rpm.size()] = rpm;
        c->seen = now;
        if (c->sample_no == sample_no) return;
        c->sample_no = sample_no;
        // The sample is a few updates old, however the game's threads fell; revs can rise by
        // a hundred an update. Now and then one is off: that costs, but doesn't start over.
        const auto [low, high] = std::minmax_element(c->rpm.begin(), c->rpm.end());
        const float slack = std::max(40.0f, 0.03f * sample);
        if (sample < *low - slack || sample > *high + slack) {
            c->score -= std::min(c->score, 2u);
            if (++c->missed > 2) c->alike = 0;
            return;
        }
        c->missed = 0;
        c->alike = std::min(c->alike + 1, kAlike);
        if (std::fabs(sample - c->counted) > std::max(60.0f, 0.03f * sample)) {
            c->counted = sample;
            c->score = std::min(c->score + 1, kNeeded);
        }
        if (c->score < kNeeded || known_ == gearbox) return;
        // The one known stays unless it is gone or no longer follows.
        const Car* k = known(now);
        if (k == nullptr || k->missed > 2) {
            known_ = gearbox;
            ever_ = true;
        }
    }

    // The player's gearbox, 0 = not known (yet). It stays through misses until another
    // is found, and goes when it is no longer updated.
    std::uintptr_t player(std::uint64_t now) {
        if (known_ != 0 && known(now) == nullptr) known_ = 0;
        return known_;
    }

    // Not known yet: the one that alone matches so far (an engine idling), 0 = none or several.
    std::uintptr_t likely(std::uint64_t now) const {
        std::uintptr_t one = 0;
        for (const auto& c : cars_) {
            if (c.gearbox == 0 || c.alike < kAlike || !fresh(c, now)) continue;
            if (one != 0) return 0;
            one = c.gearbox;
        }
        return one;
    }

    // Surely not the player's: it doesn't follow, and following is known to work here.
    bool ruled_out(std::uintptr_t gearbox) const {
        if (!ever_) return false;
        for (const auto& c : cars_)
            if (c.gearbox == gearbox) return c.missed > 2;
        return false;
    }

private:
    struct Car {
        std::uintptr_t gearbox = 0;
        std::array<float, 6> rpm{};  // its last updates
        std::uint32_t at = 0;
        float counted = -1000.0f;  // the last speed that counted
        std::uint32_t sample_no = 0, score = 0, alike = 0, missed = 0;
        std::uint64_t seen = 0;
    };

    static bool fresh(const Car& c, std::uint64_t now) { return now < c.seen || now - c.seen < kQuietMs; }

    const Car* known(std::uint64_t now) const {
        for (const auto& c : cars_)
            if (known_ != 0 && c.gearbox == known_ && fresh(c, now)) return &c;
        return nullptr;
    }

    Car* find(std::uintptr_t gearbox, std::uint64_t now) {
        Car* oldest = nullptr;
        for (auto& c : cars_) {
            if (c.gearbox == gearbox) {
                if (!fresh(c, now)) {
                    c = {};
                    c.gearbox = gearbox;
                }
                return &c;
            }
            if (c.gearbox != known_ || known_ == 0)
                if (oldest == nullptr || c.seen < oldest->seen) oldest = &c;
        }
        *oldest = {};
        oldest->gearbox = gearbox;
        return oldest;
    }

    std::array<Car, 128> cars_{};
    std::uintptr_t known_ = 0;
    std::uint32_t seat_ = 0;
    bool ever_ = false;
};

}  // namespace mt
