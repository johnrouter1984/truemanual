#include "core/triggers.hpp"

namespace mt {

TriggersOut map_triggers(const TriggersIn& in) {
    // Stopped, the brake alone would change direction; with the throttle it holds.
    const bool cut_brake = in.stopped && !(in.rt > kThrottlePressed);
    TriggersOut out;
    if (in.reverse) {
        out.lt = in.rt;
        out.rt = cut_brake ? 0.0f : in.lt;
    } else {
        out.lt = cut_brake ? 0.0f : in.lt;
        out.rt = in.rt;
    }
    return out;
}

}  // namespace mt
