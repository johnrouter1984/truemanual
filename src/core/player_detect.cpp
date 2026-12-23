#include "core/player_detect.hpp"

#include <algorithm>
#include <cmath>

namespace mt {

void PlayerDetect::seat(bool seated, std::uint32_t seat) {
    if (seated != seated_ || seat != seat_) unsure();
    seated_ = seated;
    seat_ = seat;
}

bool PlayerDetect::observe(std::uint64_t gearbox, float throttle, float rt, bool cut, std::uint64_t now,
                           bool braking) {
    // Forget gearboxes not seen for a while; the player goes with its slot.
    bool player_kept = false;
    for (auto& c : candidates_) {
        if (c.gearbox != 0 && now > c.seen && now - c.seen >= kForgetMs) c = {};
        if (c.gearbox != 0 && c.gearbox == player_) player_kept = true;
    }
    if (!player_kept) player_ = 0;
    if (player_ == 0) unsure();

    int gain;
    if (rt > 0.05f && rt < 0.95f) {
        gain = std::fabs(throttle - rt) < 0.1f ? 3 : -1;
    } else if (rt <= 0.05f) {
        gain = throttle < 0.05f ? 1 : (throttle > 0.3f ? -1 : 0);
    } else {
        gain = throttle > 0.9f ? 1 : -1;
    }
    // A shut throttle under a pressed trigger is the game's doing while it shifts or limits.
    if (gain < 0 && cut && throttle < 0.05f) gain = 0;
    // Under the brake the throttle may follow LT instead: no reason to lose the player's car.
    if (gain < 0 && braking && gearbox == player_) gain = 0;

    if (gearbox == player_ && seated_) {
        if (gain >= 0) agreed_ = now;
        if (gain == 3) sure_ = std::min(sure_ + 1, kSure);
        if (gain > 0) {
            std::uint32_t& n = rt > 0.05f ? pressed_ : released_;
            n = std::min(n + 1, kSure);
        } else if (gain < 0 && !sure()) {
            sure_ -= std::min(sure_, 2u);
            pressed_ -= std::min(pressed_, 1u);
            released_ -= std::min(released_, 1u);
        }
        if (sure()) {
            if (now > agreed_ && now - agreed_ >= kUnsureMs) unsure();
            else if (gain < 0) gain = 0;
        }
    }

    Candidate* c = nullptr;
    Candidate* empty = nullptr;
    Candidate* oldest = nullptr;
    for (auto& k : candidates_) {
        if (k.gearbox == gearbox) {
            c = &k;
            break;
        }
        if (k.gearbox == 0) {
            if (!empty) empty = &k;
        } else if (k.gearbox != player_ && (!oldest || k.seen < oldest->seen)) {
            oldest = &k;
        }
    }
    if (!c) {
        c = empty ? empty : oldest;
        if (!c) return false;  // full of the player alone: cannot happen with kCapacity > 1
        *c = {gearbox, 0, now};
    }

    // The player loses its place slowly (a stray update), a stranger at once.
    const std::uint32_t cost = player_ == gearbox ? kPlayerCost : kNeeded;
    c->seen = now;
    if (gain > 0) {
        c->score = std::min(c->score + static_cast<std::uint32_t>(gain), kNeeded * 4);
    } else if (gain < 0) {
        c->score = c->score > cost ? c->score - cost : 0;
    }
    const std::uint32_t score = c->score;
    if (player_ == gearbox && score < kNeeded / 2 && !seated_) player_ = 0;
    // At the wheel, a doubted car is kept until another one shows itself.
    bool doubted = false;
    if (seated_ && player_ != 0 && player_ != gearbox && !sure() && rt > 0.05f && gain > 0) {
        for (const auto& k : candidates_) doubted = doubted || (k.gearbox == player_ && k.score < kNeeded / 2);
    }
    if ((player_ == 0 || doubted) && score >= kNeeded) {
        std::uint32_t best = 0;
        for (const auto& k : candidates_) {
            if (k.gearbox != 0) best = std::max(best, k.score);
        }
        if (score >= best) {
            player_ = gearbox;
            unsure();
            agreed_ = now;
        }
    }
    return player_ == gearbox;
}

bool PlayerDetect::keep(std::uint64_t gearbox, std::uint64_t now) {
    for (auto& c : candidates_) {
        if (c.gearbox == gearbox) c.seen = now;
    }
    return player_ == gearbox;
}

bool throttle_may_be_cut(const GearboxView& b, const EngineReading& e) {
    return b.engaged != b.wanted || (e.top > 0.0f && e.speed >= 0.95f * e.top);
}

}  // namespace mt
