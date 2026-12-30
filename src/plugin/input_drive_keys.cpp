#include "plugin/input_drive_keys.hpp"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "plugin/host_log.hpp"
#include "plugin/memory.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

using KeyFn = SHORT(WINAPI*)(int);
using StateFn = BOOL(WINAPI*)(PBYTE);

struct Import {
    const char* name;
    void* detour;
    std::atomic<void*> original{nullptr};
    void** slot = nullptr;
};

SHORT WINAPI async_detour(int vk);
SHORT WINAPI key_detour(int vk);
BOOL WINAPI state_detour(PBYTE keys);

Import g_async{"GetAsyncKeyState", reinterpret_cast<void*>(&async_detour)};
Import g_key{"GetKeyState", reinterpret_cast<void*>(&key_detour)};
Import g_state{"GetKeyboardState", reinterpret_cast<void*>(&state_detour)};
Import* const g_imports[] = {&g_async, &g_key, &g_state};

// Notes what is held and returns what the game is to get. On the runner's thread: no locks, no logging.
DriveKeys answer(DriveKeys held) {
    SharedState& s = shared();
    const std::uint64_t now = now_ms();
    s.throttle_key.store(held.throttle, std::memory_order_relaxed);
    s.brake_key.store(held.brake, std::memory_order_relaxed);
    s.drive_keys_ms.store(now, std::memory_order_relaxed);
    return s.input_ready.load(std::memory_order_relaxed) && (config().reverse_gear || s.selecting()) ? s.map_drive_keys(held, now) : held;
}

SHORT one_key(const Import& from, int vk) {
    const auto original = reinterpret_cast<KeyFn>(from.original.load(std::memory_order_acquire));
    const SHORT v = original(vk);
    const KeyBindings& k = config().keys;
    if (k.throttle == 0 || k.brake == 0 || (vk != k.throttle && vk != k.brake)) return v;
    const bool throttle = vk == k.throttle;
    const auto down = [](SHORT x) { return (x & 0x8000) != 0; };
    const bool other = down(original(throttle ? k.brake : k.throttle));
    const DriveKeys game = answer(throttle ? DriveKeys{down(v), other} : DriveKeys{other, down(v)});
    const bool out = throttle ? game.throttle : game.brake;
    return out == down(v) ? v : static_cast<SHORT>(out ? 0x8000 : 0);
}

SHORT WINAPI async_detour(int vk) { return one_key(g_async, vk); }
SHORT WINAPI key_detour(int vk) { return one_key(g_key, vk); }

BOOL WINAPI state_detour(PBYTE keys) {
    const BOOL ok = reinterpret_cast<StateFn>(g_state.original.load(std::memory_order_acquire))(keys);
    const KeyBindings& k = config().keys;
    if (!ok || keys == nullptr || k.throttle == 0 || k.brake == 0) return ok;
    const DriveKeys game = answer({(keys[k.throttle] & 0x80) != 0, (keys[k.brake] & 0x80) != 0});
    const auto set = [&](std::uint8_t vk, bool down) { keys[vk] = static_cast<BYTE>((keys[vk] & 0x7F) | (down ? 0x80 : 0)); };
    set(k.throttle, game.throttle);
    set(k.brake, game.brake);
    return ok;
}

bool write(void** slot, void* value) {
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

// The runner's import table, as far as it is there.
void hook_imports() {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (base == 0 || !readable(dos, sizeof(*dos)) || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
    if (!readable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return;
    const std::size_t size = nt->OptionalHeader.SizeOfImage;
    const auto at = [&](std::uint64_t rva, std::size_t len) -> void* {
        if (rva == 0 || rva + len > size) return nullptr;
        auto* p = reinterpret_cast<void*>(base + rva);
        return readable(p, len) ? p : nullptr;
    };
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0) return;
    for (std::size_t d = 0; d < 512; ++d) {
        const auto* dll = static_cast<const IMAGE_IMPORT_DESCRIPTOR*>(
            at(dir.VirtualAddress + d * sizeof(IMAGE_IMPORT_DESCRIPTOR), sizeof(IMAGE_IMPORT_DESCRIPTOR)));
        if (dll == nullptr || dll->Name == 0) return;
        if (dll->OriginalFirstThunk == 0) continue;
        for (std::size_t i = 0; i < 4096; ++i) {
            const auto* name = static_cast<const std::uint64_t*>(at(dll->OriginalFirstThunk + i * 8, 8));
            auto* slot = static_cast<void**>(at(dll->FirstThunk + i * 8, 8));
            if (name == nullptr || slot == nullptr || *name == 0) break;
            if (IMAGE_SNAP_BY_ORDINAL64(*name)) continue;
            for (Import* im : g_imports) {
                const std::size_t len = std::strlen(im->name) + 1;
                const void* text = at(*name + 2, len);
                if (im->slot != nullptr || text == nullptr || std::memcmp(text, im->name, len) != 0) continue;
                void* const now = *slot;
                if (now == im->detour || !executable(now)) continue;
                im->original.store(now, std::memory_order_release);
                if (write(slot, im->detour)) im->slot = slot;
            }
        }
    }
}

}  // namespace

void drive_keys_install() {
    if (g_async.slot == nullptr && g_key.slot == nullptr && g_state.slot == nullptr) hook_imports();
    const KeyBindings& k = config().keys;
    if (g_async.slot != nullptr || g_key.slot != nullptr || g_state.slot != nullptr)
        MT_INFO("keyboard: driving keys %s and %s follow the gearbox", k.throttle ? key_name(k.throttle).c_str() : "off",
                k.brake ? key_name(k.brake).c_str() : "off");
    else
        MT_INFO("keyboard: this runner's keys can't be reached; in reverse the game's own driving keys stay as they are");
}

void drive_keys_shutdown() {
    // Not when something else has hooked it since: that still calls ours, which stays loaded.
    for (Import* im : g_imports) {
        if (im->slot != nullptr && *im->slot == im->detour) {
            write(im->slot, im->original.load(std::memory_order_acquire));
            im->slot = nullptr;
        }
    }
    shared().drive_keys_ms.store(0, std::memory_order_relaxed);
}

}  // namespace mt::plugin
