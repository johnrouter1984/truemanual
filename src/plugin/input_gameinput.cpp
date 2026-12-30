#include "plugin/input_gameinput.hpp"

#include <windows.h>

#include <MinHook.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "core/pad.hpp"
#include "plugin/host_log.hpp"
#include "plugin/memory.hpp"
#include "plugin/pad_reader.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

// GameInput.h's GameInputGamepadState.
struct GamepadState {
    std::uint32_t buttons;
    float left_trigger, right_trigger;
    float sticks[4];
};
static_assert(sizeof(GamepadState) == 28);
// And its GameInputRumbleParams, 0..1 each.
struct Rumble {
    float low, high, left_trigger, right_trigger;
};
static_assert(sizeof(Rumble) == 16);

constexpr std::uint32_t kKindGamepad = 0x00040000u;
constexpr HRESULT kReadingNotFound = static_cast<HRESULT>(0x838A0003u);
constexpr std::size_t kRelease = 2;             // IUnknown::Release
constexpr std::size_t kGetCurrentReading = 4;   // IGameInput::GetCurrentReading
constexpr std::size_t kGetGamepadState = 22;    // IGameInputReading::GetGamepadState
constexpr std::size_t kGetDevice = 6;           // IGameInputReading::GetDevice
constexpr std::size_t kSetRumbleState = 10;     // IGameInputDevice::SetRumbleState

using CreateFn = HRESULT(WINAPI*)(void** out);
using ReleaseFn = ULONG(WINAPI*)(void* self);
using GetReadingFn = HRESULT(WINAPI*)(void* self, std::uint32_t kind, void* device, void** out);
using GetStateFn = bool(WINAPI*)(void* reading, GamepadState* out);
using GetDeviceFn = void(WINAPI*)(void* reading, void** out);
using RumbleFn = void(WINAPI*)(void* device, const Rumble* rumble);

vise_handle_t g_tick{};
std::uintptr_t g_base = 0;
std::size_t g_size = 0;
void (*g_on_ready)() = nullptr;
GetStateFn g_original = nullptr;
void* g_target = nullptr;
std::uint64_t g_moving_since = 0;
int g_tries = 0;
double g_wait = 0.0;
bool g_done = false, g_said = false;

template <typename Fn>
Fn as_function(FARPROC p) {
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(p));
}

// A method of a COM object, or null when it doesn't look like one.
void* method(void* object, std::size_t index) {
    if (!readable(object, sizeof(void*))) return nullptr;
    void** const table = *static_cast<void***>(object);
    if (!readable(table, (index + 1) * sizeof(void*)) || !executable(table[index])) return nullptr;
    return table[index];
}

void release(void* object) {
    if (void* const fn = method(object, kRelease)) reinterpret_cast<ReleaseFn>(fn)(object);
}

// The game's import of GameInputCreate (gameinput.dll, ordinal 1), as the runner filled it in.
CreateFn create_from_imports() {
    const auto at = [](std::uint64_t rva, std::size_t len) -> const void* {
        if (rva == 0 || rva + len > g_size) return nullptr;
        const auto* p = reinterpret_cast<const void*>(g_base + rva);
        return readable(p, len) ? p : nullptr;
    };
    const auto text_is = [&](std::uint64_t rva, const char* text) {
        const std::size_t len = std::strlen(text) + 1;
        const auto* s = static_cast<const char*>(at(rva, len));
        if (s == nullptr) return false;
        for (std::size_t i = 0; i < len; ++i)
            if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(text[i]))) return false;
        return true;
    };
    if (g_base == 0 || !readable(reinterpret_cast<const void*>(g_base), sizeof(IMAGE_DOS_HEADER))) return nullptr;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return nullptr;
    const auto* nt = static_cast<const IMAGE_NT_HEADERS64*>(at(static_cast<std::uint64_t>(dos->e_lfanew), sizeof(IMAGE_NT_HEADERS64)));
    if (nt == nullptr || nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return nullptr;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    constexpr std::uint64_t kOne = sizeof(IMAGE_IMPORT_DESCRIPTOR);
    const auto entry = [&](std::uint64_t rva) { return static_cast<const IMAGE_IMPORT_DESCRIPTOR*>(at(rva, kOne)); };
    const auto* first = entry(dir.VirtualAddress);
    if (first == nullptr) return nullptr;
    // A runner may point the table at its own empty end, so Windows loads nothing: then it is read backwards
    // from there (found by 0xAuro, NativeTransmission).
    const bool back = first->Name == 0;
    for (std::uint64_t d = back ? 1 : 0; d < 1024; ++d) {
        if (back && d * kOne >= dir.VirtualAddress) return nullptr;
        const auto* dll = entry(back ? dir.VirtualAddress - d * kOne : dir.VirtualAddress + d * kOne);
        if (dll == nullptr || dll->Name == 0) return nullptr;
        if (back && (dll->Name >= g_size || dll->FirstThunk == 0 || dll->FirstThunk >= g_size || dll->OriginalFirstThunk >= g_size)) return nullptr;
        if (!text_is(dll->Name, "gameinput.dll")) continue;
        const std::uint32_t names = dll->OriginalFirstThunk != 0 ? dll->OriginalFirstThunk : dll->FirstThunk;
        for (std::size_t i = 0; i < 64; ++i) {
            const auto* name = static_cast<const std::uint64_t*>(at(names + i * 8, 8));
            const auto* fn = static_cast<const std::uint64_t*>(at(dll->FirstThunk + i * 8, 8));
            if (name == nullptr || fn == nullptr || *name == 0) return nullptr;
            const bool match = IMAGE_SNAP_BY_ORDINAL64(*name) ? IMAGE_ORDINAL64(*name) == 1 : text_is(*name + 2, "GameInputCreate");
            if (match) return executable(reinterpret_cast<const void*>(*fn)) ? reinterpret_cast<CreateFn>(*fn) : nullptr;
        }
        return nullptr;
    }
    return nullptr;
}

CreateFn find_create() {
    if (HMODULE m = GetModuleHandleW(L"gameinput.dll")) {
        if (FARPROC p = GetProcAddress(m, "GameInputCreate")) return as_function<CreateFn>(p);
        if (FARPROC p = GetProcAddress(m, MAKEINTRESOURCEA(1))) return as_function<CreateFn>(p);
    }
    return create_from_imports();
}

// ---- trigger_grip_feedback: the motors in the triggers, beside the game's own rumble ----
RumbleFn g_rumble_original = nullptr;
void* g_rumble_target = nullptr;
std::atomic<bool> g_rumble_tried{false}, g_buzzing{false};
std::atomic<std::uint64_t> g_buzz_ms{0};
AtomicFloat g_low, g_high, g_left, g_right;  // what the game last asked for
AtomicFloat g_buzz_left, g_buzz_right;

void WINAPI rumble_detour(void* device, const Rumble* rumble) {
    if (rumble == nullptr) return g_rumble_original(device, rumble);
    Rumble r = *rumble;
    g_low.store(r.low);
    g_high.store(r.high);
    g_left.store(r.left_trigger);
    g_right.store(r.right_trigger);
    if (g_buzzing.load(std::memory_order_relaxed)) {
        r.left_trigger = std::max(r.left_trigger, g_buzz_left.load());
        r.right_trigger = std::max(r.right_trigger, g_buzz_right.load());
    }
    g_rumble_original(device, &r);
}

// The device's own rumble call, watched so that neither rumble puts the other out.
void watch_rumble(void* device, void* fn) {
    if (g_rumble_tried.exchange(true, std::memory_order_acq_rel)) return;
    // A runner may answer several calls with one that does nothing: that one isn't only for the rumble.
    for (std::size_t i = 3; i <= 12; ++i)
        if (i != kSetRumbleState && method(device, i) == fn) return;
    if (MH_CreateHook(fn, reinterpret_cast<void*>(&rumble_detour), reinterpret_cast<void**>(&g_rumble_original)) != MH_OK) return;
    if (MH_EnableHook(fn) == MH_OK) g_rumble_target = fn;
    else MH_RemoveHook(fn), g_rumble_original = nullptr;
}

void feel(void* reading, std::uint64_t now) {
    const SharedState& s = shared();
    const float left = s.buzz(s.buzz_left, s.pad_lt.load(), now), right = s.buzz(s.buzz_right, s.rt.load(), now);
    const bool any = left > 0.001f || right > 0.001f, was = g_buzzing.load(std::memory_order_relaxed);
    if (!any && !was) return;
    if (any && was && now - g_buzz_ms.load(std::memory_order_relaxed) < 20) return;
    void* const get = method(reading, kGetDevice);
    void* device = nullptr;
    if (get != nullptr) reinterpret_cast<GetDeviceFn>(get)(reading, &device);
    if (device == nullptr) return;
    if (void* const fn = method(device, kSetRumbleState)) {
        watch_rumble(device, fn);
        g_buzz_left.store(left);
        g_buzz_right.store(right);
        g_buzzing.store(any, std::memory_order_relaxed);
        g_buzz_ms.store(now, std::memory_order_relaxed);
        const Rumble r{g_low.load(), g_high.load(), std::max(g_left.load(), left), std::max(g_right.load(), right)};
        (g_rumble_target != nullptr ? g_rumble_original : reinterpret_cast<RumbleFn>(fn))(device, &r);
    }
    release(device);
}

bool WINAPI state_detour(void* reading, GamepadState* out) {
    const bool ok = g_original(reading, out);
    if (!ok || out == nullptr) return ok;
    const auto share = [](float v) { return v > 0.0f ? std::min(v, 1.0f) : 0.0f; };
    const float lt = share(out->left_trigger), rt = share(out->right_trigger);
    const std::uint32_t raw = gameinput_to_pad_buttons(out->buttons);
    const std::uint64_t now = now_ms();
    SharedState& s = shared();
    if (s.drive_keys_live(now)) {
        // A runner that makes triggers of the keys: those were swapped already.
        const DriveKeys held{s.throttle_key.load(std::memory_order_relaxed), s.brake_key.load(std::memory_order_relaxed)};
        const DriveKeys game = s.map_drive_keys(held, now);
        if (!(game == held) && game == DriveKeys{rt > 0.5f, lt > 0.5f}) {
            s.rt.store(0.0f);
            s.pad_lt.store(0.0f);
            return ok;
        }
    }
    if (!pad_source().gameinput_reads(raw != 0 || lt > kBrakePressed || rt > kThrottlePressed, now)) return ok;

    s.axis_reads.fetch_add(1, std::memory_order_relaxed);
    s.rt.store(rt);
    s.pad_lt.store(lt);
    s.pad_lt_ms.store(now, std::memory_order_relaxed);
    if (const float x = out->sticks[0]; std::isfinite(x)) {
        s.steer_x.store(std::clamp(x, -1.0f, 1.0f));
        if (const float left = s.steer_share(now); left < 0.995f) out->sticks[0] = x * left;
    }
    feel(reading, now);
    const std::uint32_t watched = pad_to_gameinput_buttons(pad_watched());
    const std::uint32_t game = pad_buttons(raw & (pad_watched() | pad_listened()), now);
    out->buttons = (out->buttons & ~watched) | (pad_to_gameinput_buttons(game) & watched);
    const TriggersOut t = pad_triggers(lt, rt, now);
    out->left_trigger = t.lt;
    out->right_trigger = t.rt;
    return ok;
}

enum class Found { Yes, NotYet, No };

Found find_state_fn(void*& fn) {
    const CreateFn create = find_create();
    if (create == nullptr) return Found::No;
    void* input = nullptr;
    if (FAILED(create(&input)) || input == nullptr) return Found::No;
    void* const get = method(input, kGetCurrentReading);
    void* reading = nullptr;
    const HRESULT hr = get ? reinterpret_cast<GetReadingFn>(get)(input, kKindGamepad, nullptr, &reading) : E_FAIL;
    if (SUCCEEDED(hr) && reading != nullptr) {
        fn = method(reading, kGetGamepadState);
        release(reading);
    }
    release(input);
    if (fn != nullptr) return Found::Yes;
    return get != nullptr && (hr == kReadingNotFound || SUCCEEDED(hr)) ? Found::NotYet : Found::No;
}

bool hook() {
    MH_STATUS st = MH_Initialize();
    if (st == MH_OK || st == MH_ERROR_ALREADY_INITIALIZED)
        st = MH_CreateHook(g_target, reinterpret_cast<void*>(&state_detour), reinterpret_cast<void**>(&g_original));
    if (st == MH_OK) st = MH_EnableHook(g_target);
    if (st == MH_OK) return true;
    MT_WARN("input: GameInput hook failed (%s)", MH_StatusToString(st));
    MH_RemoveHook(g_target);
    g_target = nullptr;
    return false;
}

void VISE_CALL tick(void* /*user*/, double dt) {
    if (g_done) {
        if (!g_said && pad_source().gameinput()) {
            g_said = true;
            MT_INFO("input: this controller doesn't come through SDL3; reading it from GameInput");
        }
        return;
    }
    const std::uint64_t now = now_ms();
    const SharedState& s = shared();
    const bool at_wheel = recent(s.at_wheel_ms.load(std::memory_order_relaxed), now, 500);
    const float speed = s.road_speed.load();
    if (!at_wheel || !(speed > 3.0f)) g_moving_since = 0;
    else if (g_moving_since == 0) g_moving_since = now;
    if (!wants_gameinput(at_wheel, speed, pad_source().sdl_active_ms(), g_moving_since, now)) return;
    g_wait -= dt;
    if (g_wait > 0.0) return;
    g_wait = 1.0;
    const Found found = find_state_fn(g_target);
    if (found == Found::NotYet && ++g_tries < 30) return;
    g_done = true;
    if (found != Found::Yes) {
        MT_INFO("input: no controller through SDL3 or GameInput");
        return;
    }
    if (!hook()) return;
    MT_INFO("input: nothing from SDL3 while driving; watching GameInput too");
    if (g_on_ready != nullptr) g_on_ready();
}

}  // namespace

void gameinput_install(const vise_host_api_v1* host, std::uintptr_t image_base, std::size_t image_size, void (*on_ready)()) {
    if (vise_handle_valid(g_tick)) return;
    g_base = image_base;
    g_size = image_size;
    g_on_ready = on_ready;
    if (host->register_tick(host->ctx, &tick, nullptr, &g_tick) != VISE_OK) g_tick = {};
}

void gameinput_shutdown(const vise_host_api_v1* host) {
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    g_tick = {};
    // As with SDL3: our code stays loaded, a thread may still be in it.
    if (g_target != nullptr) MH_DisableHook(g_target);
    g_target = nullptr;
    if (g_rumble_target != nullptr) MH_DisableHook(g_rumble_target);
    g_buzzing.store(false, std::memory_order_relaxed);
}

}  // namespace mt::plugin
