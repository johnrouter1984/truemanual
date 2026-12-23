#include "plugin/input_sdl3.hpp"

#include <windows.h>

#include <MinHook.h>

#include <atomic>
#include <cstdint>

#include "core/pad.hpp"
#include "core/phone_use.hpp"
#include "core/shift_input.hpp"
#include "core/triggers.hpp"
#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

// SDL3's own types: SDL_Gamepad* is opaque, buttons and axes are C enums (int),
// SDL_GetGamepadButton returns bool, SDL_GetGamepadAxis Sint16. Both cdecl.
using GetButtonFn = bool (*)(void* gamepad, int button);
using GetAxisFn = std::int16_t (*)(void* gamepad, int axis);

GetButtonFn g_button_original = nullptr;
GetAxisFn g_axis_original = nullptr;
void* g_button_target = nullptr;
void* g_axis_target = nullptr;
bool g_hooked = false;

// Set before the hooks are enabled, constant after.
std::uint32_t g_watched = 0;  // shift up | shift down | clutch | hands-off | gauge toggle
ShiftInput g_shift{ShiftKeys{}};
std::uint32_t g_listened = 0;  // only listened to, for the phone: always the game's
PhoneKeys g_phone_keys;
bool g_pad_shifts = false;  // input = gamepad: the pad shifts and has the clutch

// One pad is the player's: the first one read, until it goes quiet for a second
// (unplugged). Other pads pass through untouched.
constexpr std::uint64_t kPadQuietMs = 1000;
std::atomic<void*> g_pad{nullptr};
std::atomic<std::uint64_t> g_pad_seen{0};

std::atomic<std::uint32_t> g_raw{0};  // watched buttons as SDL reports them
std::atomic<std::uint32_t> g_out{0};  // watched buttons as the game last got them
// Whoever holds this runs ShiftInput; a second reader (VISE's Luau pad reader)
// arriving at the same moment never waits: it gets the last answer.
std::atomic_flag g_busy = ATOMIC_FLAG_INIT;

bool is_player_pad(void* pad, std::uint64_t now) {
    void* owner = g_pad.load(std::memory_order_relaxed);
    if (owner != pad) {
        const std::uint64_t seen = g_pad_seen.load(std::memory_order_relaxed);
        if (owner != nullptr && now - seen < kPadQuietMs) return false;
        g_pad.compare_exchange_strong(owner, pad, std::memory_order_relaxed);
        if (g_pad.load(std::memory_order_relaxed) != pad) return false;
    }
    g_pad_seen.store(now, std::memory_order_relaxed);
    return true;
}

// The runner's SDL thread, ~10,000 calls a second: no locks, no logging.
bool button_detour(void* gamepad, int sdl_button) {
    const bool down = g_button_original(gamepad, sdl_button);
    const std::uint32_t bit = sdl_button_bit(sdl_button);
    if ((bit & (g_watched | g_listened)) == 0) return down;
    const std::uint64_t now = now_ms();
    if (!is_player_pad(gamepad, now)) return down;

    const std::uint32_t raw = down ? (g_raw.fetch_or(bit, std::memory_order_relaxed) | bit)
                                   : (g_raw.fetch_and(~bit, std::memory_order_relaxed) & ~bit);
    std::uint32_t out;
    if (!g_busy.test_and_set(std::memory_order_acquire)) {
        SharedState& s = shared();
        const bool driving = s.driving(now);
        s.phone_keys.store(g_phone_keys.update(raw, driving, now), std::memory_order_relaxed);
        s.phone_opened_ms.store(g_phone_keys.opened(), std::memory_order_relaxed);
        const ShiftContext ctx{driving, is_in_car(s.vehicle(), driving), s.manual.load(std::memory_order_relaxed),
                               s.gauge_ready.load(std::memory_order_relaxed), s.buttons_taken(now)};
        const ShiftOutput o = g_shift.update(raw, now, ctx);
        if (o.toggled) s.toggle();
        if (o.gauge_toggled) s.gauge_on.store(!s.gauge_on.load(std::memory_order_relaxed), std::memory_order_relaxed);
        s.gauge_prompt.store(o.gauge_prompt, std::memory_order_relaxed);
        if (o.shift != 0) s.pending.fetch_add(o.shift, std::memory_order_relaxed);
        if (g_pad_shifts) s.clutch.store(o.clutch, std::memory_order_relaxed);
        out = o.buttons;
        g_out.store(out, std::memory_order_relaxed);
        g_busy.clear(std::memory_order_release);
    } else {
        out = g_out.load(std::memory_order_relaxed);
    }
    if ((bit & g_watched) == 0) return down;
    return down && (out & bit) != 0;
}

float trigger_share(std::int16_t v) { return v > 0 ? static_cast<float>(v) / 32767.0f : 0.0f; }
std::int16_t trigger_value(float share) {
    return static_cast<std::int16_t>(share <= 0.0f ? 0 : share >= 1.0f ? 32767 : share * 32767.0f + 0.5f);
}

std::int16_t axis_detour(void* gamepad, int axis) {
    const std::int16_t v = g_axis_original(gamepad, axis);
    if (axis != kSdlAxisRightTrigger && axis != kSdlAxisLeftTrigger) return v;
    // Claims the pad too: with input = keyboard and no pad button watched, this is
    // the only way the player's pad is found (and the trigger finds their car).
    const std::uint64_t now = now_ms();
    if (!is_player_pad(gamepad, now)) return v;
    SharedState& s = shared();
    s.axis_reads.fetch_add(1, std::memory_order_relaxed);
    (axis == kSdlAxisRightTrigger ? s.rt : s.pad_lt).store(trigger_share(v));
    if (axis == kSdlAxisLeftTrigger) s.pad_lt_ms.store(now, std::memory_order_relaxed);

    if (!config().reverse_gear || !s.manual.load(std::memory_order_relaxed)) return v;
    if (!s.at_controls(now)) return axis == kSdlAxisLeftTrigger && s.getting_in(now) ? std::int16_t{0} : v;
    // Both triggers, read now: the game may read them in either order.
    const std::int16_t other =
        g_axis_original(gamepad, axis == kSdlAxisRightTrigger ? kSdlAxisLeftTrigger : kSdlAxisRightTrigger);
    const float lt = trigger_share(axis == kSdlAxisLeftTrigger ? v : other);
    const float rt = trigger_share(axis == kSdlAxisRightTrigger ? v : other);
    const TriggersOut o = map_triggers({lt, rt, s.reverse_held.load(std::memory_order_relaxed),
                                        s.stopped(now) || s.brake_hold.load(std::memory_order_relaxed),
                                        s.rolling_now(now)});
    s.game_lt.store(o.lt);
    s.game_rt.store(o.rt);
    return trigger_value(axis == kSdlAxisLeftTrigger ? o.lt : o.rt);
}

}  // namespace

InstallResult Sdl3InputSource::install() {
    if (g_hooked) return InstallResult::Installed;
    HMODULE sdl = GetModuleHandleW(L"SDL3.dll");
    if (sdl == nullptr) return InstallResult::NotYet;  // the runner has not loaded it yet
    g_button_target = reinterpret_cast<void*>(GetProcAddress(sdl, "SDL_GetGamepadButton"));
    g_axis_target = reinterpret_cast<void*>(GetProcAddress(sdl, "SDL_GetGamepadAxis"));
    if (g_button_target == nullptr || g_axis_target == nullptr) {
        MT_WARN("input: SDL3.dll has no SDL_GetGamepadButton/Axis");
        return InstallResult::Failed;
    }

    // input = keyboard: the keys shift and show/hide the gauge (input_keyboard);
    // every pad button is the game's. Hands-off is only watched so the game's
    // hold-DOWN view still shows the gauge prompt (its glyph is the pad's
    // gauge_toggle button, not the key: known, see docs/open-questions.md).
    const Config& c = config();
    g_pad_shifts = c.input == InputMode::Gamepad;
    const std::uint32_t up = g_pad_shifts ? c.shift_up : 0, down = g_pad_shifts ? c.shift_down : 0;
    const std::uint32_t clutch = g_pad_shifts ? c.clutch : 0;
    const std::uint32_t gauge = g_pad_shifts ? c.gauge_toggle : 0;
    const bool gauge_elsewhere = !g_pad_shifts && c.keys.gauge != 0;
    // The game's in-car wheels and menus: open while LB or DPAD LEFT is held.
    const std::uint32_t menus = g_pad_shifts ? (button::kLB | button::kLeft) & ~(up | down | clutch | c.hands_off | gauge) : 0;
    g_shift = ShiftInput(ShiftKeys{up, down, clutch, c.hands_off, gauge, gauge_elsewhere, menus});
    g_watched = up | down | clutch | c.hands_off | gauge | menus;
    g_listened = PhoneKeys::kButtons & ~g_watched;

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
    if ((st = MH_EnableHook(MH_ALL_HOOKS)) != MH_OK) {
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
    MH_DisableHook(MH_ALL_HOOKS);
    g_hooked = false;
}

}  // namespace mt::plugin
