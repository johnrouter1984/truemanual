#include "plugin/input_sdl3.hpp"

#include <windows.h>

#include <MinHook.h>

#include <atomic>
#include <cmath>
#include <cstdint>

#include "core/pad.hpp"
#include "core/triggers.hpp"
#include "plugin/host_log.hpp"
#include "plugin/pad_reader.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

// SDL3's own types: SDL_Gamepad* is opaque, buttons and axes are C enums (int),
// SDL_GetGamepadButton returns bool, SDL_GetGamepadAxis Sint16. Both cdecl.
using GetButtonFn = bool (*)(void* gamepad, int button);
using GetAxisFn = std::int16_t (*)(void* gamepad, int axis);
using RumbleTriggersFn = bool (*)(void* gamepad, std::uint16_t left, std::uint16_t right, std::uint32_t ms);

GetButtonFn g_button_original = nullptr;
GetAxisFn g_axis_original = nullptr;
RumbleTriggersFn g_rumble_triggers = nullptr;  // null in an old SDL3
void* g_button_target = nullptr;
void* g_axis_target = nullptr;
bool g_hooked = false;

// One pad is the player's: the first one used, until it is quiet for a second (unplugged) or
// left alone for that long while another is used. Other pads pass through untouched.
constexpr std::uint64_t kPadQuietMs = 1000;
std::atomic<void*> g_pad{nullptr};
std::atomic<std::uint64_t> g_pad_seen{0};
std::atomic<std::uint64_t> g_pad_used{0};  // when it last had a button or trigger down

std::atomic<std::uint32_t> g_raw{0};  // watched buttons as SDL reports them

bool is_player_pad(void* pad, bool active, std::uint64_t now) {
    void* owner = g_pad.load(std::memory_order_relaxed);
    if (owner != pad) {
        const bool here = owner != nullptr && recent(g_pad_seen.load(std::memory_order_relaxed), now, kPadQuietMs);
        const bool in_use = here && recent(g_pad_used.load(std::memory_order_relaxed), now, kPadQuietMs);
        if (here && (in_use || !active)) return false;
        g_pad.compare_exchange_strong(owner, pad, std::memory_order_relaxed);
        if (g_pad.load(std::memory_order_relaxed) != pad) return false;
        g_raw.store(0, std::memory_order_relaxed);
    }
    g_pad_seen.store(now, std::memory_order_relaxed);
    if (active) g_pad_used.store(now, std::memory_order_relaxed);
    return true;
}

// The runner's SDL thread, ~10,000 calls a second: no locks, no logging.
bool button_detour(void* gamepad, int sdl_button) {
    const bool down = g_button_original(gamepad, sdl_button);
    PadSource& source = pad_source();
    if (source.gameinput()) return down;  // input_gameinput has the pad, after this
    const std::uint32_t bit = sdl_button_bit(sdl_button);
    if (!down && (bit & (pad_watched() | pad_listened())) == 0) return down;
    const std::uint64_t now = now_ms();
    const bool ours = is_player_pad(gamepad, down, now);
    bool out = down;
    if (ours && (bit & (pad_watched() | pad_listened())) != 0) {
        const std::uint32_t raw = down ? (g_raw.fetch_or(bit, std::memory_order_relaxed) | bit)
                                       : (g_raw.fetch_and(~bit, std::memory_order_relaxed) & ~bit);
        const std::uint32_t game = pad_buttons(raw, now);
        if ((bit & pad_watched()) != 0) out = (game & bit) != 0;  // also a tap given back a moment after it (automatic)
    }
    if (out && bit != 0) source.sdl_active(now);
    return out;
}

float trigger_share(std::int16_t v) { return v > 0 ? static_cast<float>(v) / 32767.0f : 0.0f; }
std::int16_t trigger_value(float share) {
    return static_cast<std::int16_t>(share <= 0.0f ? 0 : share >= 1.0f ? 32767 : share * 32767.0f + 0.5f);
}

// trigger_grip_feedback: the motors in the triggers of this pad, set anew every 25 ms while there is something to
// feel and stopped once. They stop by themselves should no more come.
void feel(void* gamepad, std::uint64_t now) {
    static std::atomic<bool> on{false};
    static std::atomic<std::uint64_t> last{0};
    const SharedState& s = shared();
    if (g_rumble_triggers == nullptr) return;
    const float left = s.buzz(s.buzz_left, s.pad_lt.load(), now), right = s.buzz(s.buzz_right, s.rt.load(), now);
    const bool any = left > 0.001f || right > 0.001f, was = on.load(std::memory_order_relaxed);
    if (!any && !was) return;
    if (any && was && now - last.load(std::memory_order_relaxed) < 25) return;
    const auto motor = [](float share) { return static_cast<std::uint16_t>(std::lround(share * 65535.0f)); };
    g_rumble_triggers(gamepad, motor(left), motor(right), any ? 120 : 0);
    on.store(any, std::memory_order_relaxed);
    last.store(now, std::memory_order_relaxed);
}

// The left stick, sideways: where the player steers, and drift_assist takes some of it away.
std::int16_t steering(void* gamepad, std::int16_t v) {
    const std::uint64_t now = now_ms();
    if (pad_source().gameinput() || !is_player_pad(gamepad, false, now)) return v;
    SharedState& s = shared();
    const float share = static_cast<float>(v) / 32767.0f, left = s.steer_share(now);
    s.steer_x.store(share < -1.0f ? -1.0f : share);
    return left < 0.995f ? static_cast<std::int16_t>(std::lround(static_cast<float>(v) * left)) : v;
}

std::int16_t axis_detour(void* gamepad, int axis) {
    const std::int16_t v = g_axis_original(gamepad, axis);
    if (axis == 0) return steering(gamepad, v);  // SDL_GAMEPAD_AXIS_LEFTX
    if (axis != kSdlAxisRightTrigger && axis != kSdlAxisLeftTrigger) return v;
    PadSource& source = pad_source();
    if (source.gameinput()) return v;
    // Claims the pad too: with input = keyboard and no pad button watched, this is
    // the only way the player's pad is found (and the trigger finds their car).
    const std::uint64_t now = now_ms();
    const bool right = axis == kSdlAxisRightTrigger;
    const bool pulled = trigger_share(v) > kThrottlePressed;
    if (!is_player_pad(gamepad, pulled, now)) {
        if (pulled) source.sdl_active(now);
        return v;
    }
    SharedState& s = shared();
    s.axis_reads.fetch_add(1, std::memory_order_relaxed);
    (right ? s.rt : s.pad_lt).store(trigger_share(v));
    if (!right) s.pad_lt_ms.store(now, std::memory_order_relaxed);
    if (right) feel(gamepad, now);
    if (!s.lever()) {
        s.creep.store(0.0f);
        s.nudge.store(0.0f);
        if (pulled) source.sdl_active(now);
        return v;
    }
    // Both triggers, read now: the game may read them in either order.
    const std::int16_t other = g_axis_original(gamepad, right ? kSdlAxisLeftTrigger : kSdlAxisRightTrigger);
    const float lt = trigger_share(right ? other : v), rt = trigger_share(right ? v : other);
    const TriggersOut o = pad_triggers(lt, rt, now);
    if (o.lt > kBrakePressed || o.rt > kThrottlePressed) source.sdl_active(now);
    return trigger_value(right ? o.rt : o.lt);
}

}  // namespace

InstallResult Sdl3InputSource::install() {
    if (g_hooked) return InstallResult::Installed;
    HMODULE sdl = GetModuleHandleW(L"SDL3.dll");
    if (sdl == nullptr) return InstallResult::NotYet;  // the runner has not loaded it yet
    g_button_target = reinterpret_cast<void*>(GetProcAddress(sdl, "SDL_GetGamepadButton"));
    g_axis_target = reinterpret_cast<void*>(GetProcAddress(sdl, "SDL_GetGamepadAxis"));
    g_rumble_triggers = reinterpret_cast<RumbleTriggersFn>(reinterpret_cast<void*>(GetProcAddress(sdl, "SDL_RumbleGamepadTriggers")));
    if (g_button_target == nullptr || g_axis_target == nullptr) {
        MT_WARN("input: SDL3.dll has no SDL_GetGamepadButton/Axis");
        return InstallResult::Failed;
    }

    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        MT_WARN("input: MinHook init failed (%s)", MH_StatusToString(st));
        return InstallResult::Failed;
    }
    if ((st = MH_CreateHook(g_button_target, reinterpret_cast<void*>(&button_detour),
                            reinterpret_cast<void**>(&g_button_original))) != MH_OK ||
        (st = MH_CreateHook(g_axis_target, reinterpret_cast<void*>(&axis_detour),
                            reinterpret_cast<void**>(&g_axis_original))) != MH_OK) {
        MT_WARN("input: SDL3 hook not created (%s)", MH_StatusToString(st));
        MH_RemoveHook(g_button_target);
        MH_RemoveHook(g_axis_target);
        return InstallResult::Failed;
    }
    // Both at once: each time MinHook stops every thread, and looking for them all takes longer than the rest of the start.
    if ((st = MH_QueueEnableHook(g_button_target)) != MH_OK || (st = MH_QueueEnableHook(g_axis_target)) != MH_OK ||
        (st = MH_ApplyQueued()) != MH_OK) {
        MT_WARN("input: SDL3 hook not enabled (%s)", MH_StatusToString(st));
        MH_RemoveHook(g_button_target);
        MH_RemoveHook(g_axis_target);
        return InstallResult::Failed;
    }
    g_hooked = true;
    return InstallResult::Installed;
}

void Sdl3InputSource::uninstall() {
    if (!g_hooked) return;
    // Restore SDL's bytes. No MH_Uninitialize: a runner thread may still be in a
    // trampoline, and VISE keeps this module (and so our detours) loaded.
    MH_DisableHook(g_button_target);
    MH_DisableHook(g_axis_target);
    g_hooked = false;
}

}  // namespace mt::plugin
