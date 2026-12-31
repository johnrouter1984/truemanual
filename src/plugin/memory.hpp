// Looking at memory that may not be there, without faulting.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace mt::plugin {

// Whether every page of the range is committed and readable. (No SEH: also builds outside MSVC.)
bool readable(const void* at, std::size_t len);
bool executable(const void* at);

// The same for places asked about over and over: Windows is asked once a second for each, as asking it takes
// longer than the reading. One thread at a time.
class SeenMemory {
public:
    bool there(std::uintptr_t p, std::size_t len, std::uint64_t now) {
        Seen* at = nullptr;
        // They come in the same order every time, so the next one is most likely the one after the last.
        for (std::size_t i = 0; i < seen_.size() && at == nullptr; ++i)
            if (Seen& s = seen_[(from_ + i) % seen_.size()]; s.at == p) {
                at = &s;
                from_ = (from_ + i + 1) % seen_.size();
            }
        if (at != nullptr && at->len >= len && now - at->ms < 1000) return true;
        if (!readable(reinterpret_cast<const void*>(p), len)) return false;
        if (at == nullptr) at = &seen_[next_++ % seen_.size()];
        *at = {p, len, now};
        return true;
    }

private:
    struct Seen {
        std::uintptr_t at = 0;
        std::size_t len = 0;
        std::uint64_t ms = 0;
    };
    std::array<Seen, 96> seen_{};
    std::size_t next_ = 0, from_ = 0;
};

}  // namespace mt::plugin
