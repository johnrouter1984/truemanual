#include "core/triggers.hpp"

namespace mt {

TriggersOut map_triggers(const TriggersIn& in) {
    TriggersOut out;
    if (in.reverse) {
        out.lt = in.rt;
        out.rt = in.stopped ? 0.0f : in.lt;
    } else {
        out.lt = in.stopped ? 0.0f : in.lt;
        out.rt = in.rt;
    }
    return out;
}

}  // namespace mt
