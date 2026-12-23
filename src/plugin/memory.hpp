// Looking at memory that may not be there, without faulting.
#pragma once

#include <cstddef>
#include <cstdint>

namespace mt::plugin {

// Whether every page of the range is committed and readable. (No SEH: also builds outside MSVC.)
bool readable(const void* at, std::size_t len);
bool executable(const void* at);

}  // namespace mt::plugin
