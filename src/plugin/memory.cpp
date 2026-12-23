#include "plugin/memory.hpp"

#include <windows.h>

namespace mt::plugin {
namespace {
constexpr DWORD kExecutable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

bool page(std::uintptr_t at, DWORD wanted, std::uintptr_t& end) {
    MEMORY_BASIC_INFORMATION m{};
    if (at < 0x10000 || VirtualQuery(reinterpret_cast<const void*>(at), &m, sizeof(m)) == 0) return false;
    end = reinterpret_cast<std::uintptr_t>(m.BaseAddress) + m.RegionSize;
    return m.State == MEM_COMMIT && (m.Protect & wanted) != 0 && (m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0;
}
}  // namespace

bool readable(const void* at, std::size_t len) {
    auto p = reinterpret_cast<std::uintptr_t>(at);
    const std::uintptr_t end = p + len;
    while (p < end)
        if (!page(p, kReadable, p)) return false;
    return true;
}

bool executable(const void* at) {
    std::uintptr_t end = 0;
    return page(reinterpret_cast<std::uintptr_t>(at), kExecutable, end);
}

}  // namespace mt::plugin
