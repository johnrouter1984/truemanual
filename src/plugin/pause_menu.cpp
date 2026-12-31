#include "plugin/pause_menu.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/keyboard.hpp"
#include "core/pad.hpp"
#include "core/pause_menu_logic.hpp"
#include "plugin/host_log.hpp"
#include "plugin/hud.hpp"
#include "plugin/native_settings.hpp"
#include "plugin/pad_reader.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/settings_page.hpp"
#include "plugin/sony_hid.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

constexpr float kFadeInSec = 0.1f;  // as the game's screens
constexpr float kFadeOutSec = 0.1f;
constexpr float kBackReleaseSettleSec = 0.08f;
constexpr float kBackReleaseMaxWaitSec = 0.65f;
constexpr std::uint64_t kPauseTickStaleMs = 120;

const vise_host_api_v1* g_host = nullptr;
std::wstring g_ini_path;
bool g_overlay_draw = false;
bool g_has_pause_cap = false;

vise_handle_t g_pause_entry{};
vise_handle_t g_hud{};
vise_handle_t g_key{};
vise_handle_t g_tick{};

std::mutex g_mu;
PauseMenuState g_state;
std::atomic<bool> g_open{false};
std::atomic<bool> g_visible{false};
std::atomic<bool> g_input_is_gamepad{false};
std::atomic<std::uint8_t> g_gamepad_kind{0};  // 0 = Xbox, 1 = PlayStation, 2 = Nintendo
std::atomic<bool> g_input_device_init{false};
std::atomic<std::uint64_t> g_last_tick_ms{0};

std::uint64_t monotonic_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

bool is_gameplay_paused() {
    const std::uint64_t last = g_last_tick_ms.load(std::memory_order_relaxed);
    if (last == 0) return true;
    const std::uint64_t now = monotonic_ms();
    return now >= last && (now - last) >= kPauseTickStaleMs;
}

enum class AnimKind : std::uint8_t { Hidden, FadingIn, FadingOut };
struct AnimState {
    AnimKind kind = AnimKind::Hidden;
    TimePoint started{};
    bool back_released = false;
    TimePoint back_released_at{};
    PauseMenuState snapshot{};
} g_anim;

// ---- Gamepad / Keyboard / Mouse pollers (render thread, while paused) --------

constexpr std::uint16_t kPadUp = 0x0001;
constexpr std::uint16_t kPadDown = 0x0002;
constexpr std::uint16_t kPadLeft = 0x0004;
constexpr std::uint16_t kPadRight = 0x0008;
constexpr std::uint16_t kPadLB = 0x0100;
constexpr std::uint16_t kPadRB = 0x0200;
constexpr std::uint16_t kPadA = 0x1000;
constexpr std::uint16_t kPadB = 0x2000;
constexpr std::uint16_t kPadX = 0x4000;
constexpr std::int16_t kStickDeadzone = 16000;

struct XInputGamepad {
    std::uint16_t buttons;
    std::uint8_t left_trigger;
    std::uint8_t right_trigger;
    std::int16_t thumb_lx;
    std::int16_t thumb_ly;
    std::int16_t thumb_rx;
    std::int16_t thumb_ry;
};
struct XInputState {
    std::uint32_t packet_number;
    XInputGamepad gamepad;
};
template <typename Fn>
Fn fn_cast(FARPROC p) {
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(p));
}
using XInputGetStateFn = std::uint32_t(WINAPI*)(std::uint32_t, XInputState*);

struct Sdl3PadApi {
    std::uint32_t* (*get_gamepads)(int*);
    void* (*get_gamepad_from_id)(std::uint32_t);
    void* (*open_gamepad)(std::uint32_t);
    void (*close_gamepad)(void*);
    bool (*get_button)(void*, int);
    std::int16_t (*get_axis)(void*, int);
    int (*get_type)(void*);
    void (*sdl_free)(void*);
    bool ready = false;
};

Sdl3PadApi resolve_sdl3_pad() {
    static Sdl3PadApi api = [] {
        Sdl3PadApi a{};
        HMODULE h = GetModuleHandleW(L"SDL3.dll");
        if (!h) return a;
        a.get_gamepads = fn_cast<decltype(a.get_gamepads)>(GetProcAddress(h, "SDL_GetGamepads"));
        a.get_gamepad_from_id =
            fn_cast<decltype(a.get_gamepad_from_id)>(GetProcAddress(h, "SDL_GetGamepadFromID"));
        a.open_gamepad = fn_cast<decltype(a.open_gamepad)>(GetProcAddress(h, "SDL_OpenGamepad"));
        a.close_gamepad = fn_cast<decltype(a.close_gamepad)>(GetProcAddress(h, "SDL_CloseGamepad"));
        a.get_button = fn_cast<decltype(a.get_button)>(GetProcAddress(h, "SDL_GetGamepadButton"));
        a.get_axis = fn_cast<decltype(a.get_axis)>(GetProcAddress(h, "SDL_GetGamepadAxis"));
        a.get_type = fn_cast<decltype(a.get_type)>(GetProcAddress(h, "SDL_GetGamepadType"));
        a.sdl_free = fn_cast<decltype(a.sdl_free)>(GetProcAddress(h, "SDL_free"));
        a.ready = a.get_gamepads && a.get_gamepad_from_id && a.open_gamepad && a.close_gamepad && a.get_button &&
                  a.get_axis && a.sdl_free;
        return a;
    }();
    return api;
}

std::uint8_t classify_sdl3_gamepad_type(int sdl_type) {
    // SDL_GamepadType: 4=PS3, 5=PS4, 6=PS5; 7=Switch Pro, 8/9/10=Joy-Con.
    if (sdl_type == 4 || sdl_type == 5 || sdl_type == 6) return 1;
    if (sdl_type == 7 || sdl_type == 8 || sdl_type == 9 || sdl_type == 10) return 2;
    return 0;
}

XInputGetStateFn resolve_xinput() {
    static XInputGetStateFn fn = []() -> XInputGetStateFn {
        for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
            HMODULE h = GetModuleHandleW(dll);
            if (!h) h = LoadLibraryW(dll);
            if (!h) continue;
            if (auto* p = fn_cast<XInputGetStateFn>(GetProcAddress(h, "XInputGetState"))) return p;
        }
        return nullptr;
    }();
    return fn;
}

// Every button down in the last look, without the stick (for setting one). As XInput has them.
std::atomic<std::uint16_t> g_pad_raw{0};

std::uint16_t poll_sdl3_mask(bool& any_connected) {
    const Sdl3PadApi api = resolve_sdl3_pad();
    if (!api.ready) return 0;
    int count = 0;
    std::uint32_t* ids = api.get_gamepads(&count);
    if (!ids || count <= 0) {
        if (ids) api.sdl_free(ids);
        return 0;
    }
    any_connected = true;
    std::uint16_t mask = 0;
    for (int i = 0; i < count; ++i) {
        void* existing = api.get_gamepad_from_id(ids[i]);
        void* pad = existing ? existing : api.open_gamepad(ids[i]);
        if (!pad) continue;
        std::uint16_t pad_mask = 0;
        std::uint32_t raw = 0;
        for (int b = 0; b <= 20; ++b)
            if (const std::uint32_t bit = sdl_button_bit(b); bit != 0 && api.get_button(pad, b)) raw |= bit;
        g_pad_raw.fetch_or(static_cast<std::uint16_t>(raw), std::memory_order_relaxed);
        if (raw & kPadX) pad_mask |= kPadX;
        if (api.get_button(pad, 0)) pad_mask |= kPadA;
        if (api.get_button(pad, 1)) pad_mask |= kPadB;
        if (api.get_button(pad, 9)) pad_mask |= kPadLB;
        if (api.get_button(pad, 10)) pad_mask |= kPadRB;
        if (api.get_button(pad, 11)) pad_mask |= kPadUp;
        if (api.get_button(pad, 12)) pad_mask |= kPadDown;
        if (api.get_button(pad, 13)) pad_mask |= kPadLeft;
        if (api.get_button(pad, 14)) pad_mask |= kPadRight;
        const std::int16_t lx = api.get_axis(pad, 0);
        const std::int16_t ly = api.get_axis(pad, 1);
        if (ly < -kStickDeadzone) pad_mask |= kPadUp;
        else if (ly > kStickDeadzone) pad_mask |= kPadDown;
        if (lx < -kStickDeadzone) pad_mask |= kPadLeft;
        else if (lx > kStickDeadzone) pad_mask |= kPadRight;
        if (api.get_type && (pad_mask != 0 || i == 0)) {
            g_gamepad_kind.store(classify_sdl3_gamepad_type(api.get_type(pad)), std::memory_order_relaxed);
        }
        mask |= pad_mask;
        if (!existing) api.close_gamepad(pad);
    }
    api.sdl_free(ids);
    return mask;
}

std::uint16_t poll_xinput_mask(bool& any_connected) {
    auto fn = resolve_xinput();
    if (!fn) return 0;
    std::uint16_t mask = 0;
    for (std::uint32_t u = 0; u < 4; ++u) {
        XInputState st{};
        if (fn(u, &st) != 0) continue;
        any_connected = true;
        g_pad_raw.fetch_or(st.gamepad.buttons & 0xF3FFu, std::memory_order_relaxed);
        mask |= st.gamepad.buttons & (kPadX | kPadUp | kPadDown | kPadLeft | kPadRight | kPadLB | kPadRB | kPadA | kPadB);
        if (st.gamepad.thumb_ly > kStickDeadzone) mask |= kPadUp;
        else if (st.gamepad.thumb_ly < -kStickDeadzone) mask |= kPadDown;
        if (st.gamepad.thumb_lx < -kStickDeadzone) mask |= kPadLeft;
        else if (st.gamepad.thumb_lx > kStickDeadzone) mask |= kPadRight;
    }
    return mask;
}

bool any_gamepad_connected() {
    bool connected = false;
    (void)poll_sdl3_mask(connected);
    if (connected) return true;
    const auto [sony_mask, sony_connected] = sony_hid::buttons();
    (void)sony_mask;
    if (sony_connected) {
        g_gamepad_kind.store(1, std::memory_order_relaxed);
        return true;
    }
    (void)poll_xinput_mask(connected);
    if (connected) {
        g_gamepad_kind.store(0, std::memory_order_relaxed);
    }
    return connected;
}

bool is_back_input_held() {
    bool connected = false;
    const auto [sony_mask, sony_connected] = sony_hid::buttons();
    (void)sony_connected;
    const std::uint16_t pad_mask = poll_sdl3_mask(connected) | poll_xinput_mask(connected) | sony_mask;
    if ((pad_mask & kPadB) != 0) return true;
    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) return true;
    if ((GetAsyncKeyState(VK_BACK) & 0x8000) != 0) return true;
    return false;
}

std::optional<PauseAction> action_from_dir(std::uint16_t dir) {
    if (dir & kPadUp) return PauseAction{PauseActionKind::Up, false};
    if (dir & kPadDown) return PauseAction{PauseActionKind::Down, false};
    if (dir & kPadLeft) return PauseAction{PauseActionKind::Left, false};
    if (dir & kPadRight) return PauseAction{PauseActionKind::Right, false};
    return std::nullopt;
}

struct PadPoller {
    std::uint16_t prev_mask = 0;
    std::uint16_t repeat_dir = 0;
    bool has_repeat = false;
    TimePoint next_repeat{};

    void reset_on_open() {
        prev_mask = kPadA | kPadB | kPadX | kPadLB | kPadRB;
        repeat_dir = 0;
        has_repeat = false;
    }

    std::optional<PauseAction> poll() {
        g_pad_raw.store(0, std::memory_order_relaxed);
        bool sdl_connected = false;
        bool xi_connected = false;
        const std::uint16_t sdl_mask = poll_sdl3_mask(sdl_connected);
        const std::uint16_t xi_mask = poll_xinput_mask(xi_connected);
        const auto [sony_mask, sony_connected] = sony_hid::buttons();
        if (sony_mask != 0 || (sony_connected && !sdl_connected && !xi_connected)) {
            g_gamepad_kind.store(1, std::memory_order_relaxed);
        } else if (xi_mask != 0 && sdl_mask == 0) {
            g_gamepad_kind.store(0, std::memory_order_relaxed);
        }
        const std::uint16_t sony_raw = sony_hid::raw_buttons();
        g_pad_raw.fetch_or(sony_raw, std::memory_order_relaxed);
        const std::uint16_t mask = static_cast<std::uint16_t>(sdl_mask | xi_mask | sony_mask | (sony_raw & kPadX));
        const std::uint16_t pressed = static_cast<std::uint16_t>(mask & ~prev_mask);
        prev_mask = mask;

        if (pressed & kPadB) {
            repeat_dir = 0;
            has_repeat = false;
            return PauseAction{PauseActionKind::Back, false};
        }
        if (pressed & kPadA) return PauseAction{PauseActionKind::Accept, false};
        if (pressed & kPadX) return PauseAction{PauseActionKind::Clear, false};
        if (pressed & (kPadLB | kPadRB)) {
            repeat_dir = 0;
            has_repeat = false;
            return PauseAction{(pressed & kPadLB) ? PauseActionKind::TabLeft : PauseActionKind::TabRight, false};
        }

        const auto now = Clock::now();
        const std::uint16_t dir_bits = mask & (kPadUp | kPadDown | kPadLeft | kPadRight);
        const std::uint16_t dir_pressed = pressed & (kPadUp | kPadDown | kPadLeft | kPadRight);
        if (dir_pressed != 0) {
            repeat_dir = dir_pressed;
            has_repeat = true;
            next_repeat = now + std::chrono::milliseconds(320);
            return action_from_dir(dir_pressed);
        }
        if (has_repeat && repeat_dir != 0 && (dir_bits & repeat_dir) != 0) {
            if (now >= next_repeat) {
                next_repeat = now + std::chrono::milliseconds(65);
                return action_from_dir(repeat_dir);
            }
        } else {
            repeat_dir = 0;
            has_repeat = false;
        }
        return std::nullopt;
    }
} g_pad_poller;

std::optional<PauseAction> action_from_vk(std::uint32_t vk, std::uint32_t mods) {
    const bool fast = (mods & VISE_KEY_MOD_SHIFT) != 0;
    switch (vk) {
        case VK_UP:
        case 'W': return PauseAction{PauseActionKind::Up, false};
        case VK_DOWN:
        case 'S': return PauseAction{PauseActionKind::Down, false};
        case VK_LEFT:
        case 'A': return PauseAction{PauseActionKind::Left, fast};
        case VK_RIGHT:
        case 'D': return PauseAction{PauseActionKind::Right, fast};
        case 'Q': return PauseAction{PauseActionKind::TabLeft, false};
        case 'E': return PauseAction{PauseActionKind::TabRight, false};
        case VK_DELETE: return PauseAction{PauseActionKind::Clear, false};
        case VK_RETURN:
        case VK_SPACE: return PauseAction{PauseActionKind::Accept, false};
        case VK_ESCAPE:
        case VK_BACK: return PauseAction{PauseActionKind::Back, false};
        default: return std::nullopt;
    }
}

constexpr std::array<std::uint32_t, 15> kPolledVks = {
    VK_UP, 'W', VK_DOWN, 'S', VK_LEFT, 'A', VK_RIGHT, 'D', VK_RETURN, VK_SPACE, VK_ESCAPE, VK_BACK, 'Q', 'E', VK_DELETE};

struct KeyPoller {
    std::uint16_t prev_mask = 0;
    bool ignoring = false;
    TimePoint ignore_until{};
    std::array<TimePoint, kPolledVks.size()> last_polled{};
    std::array<bool, kPolledVks.size()> has_polled{};

    static std::pair<std::uint16_t, std::uint32_t> sample() {
        HWND fg = GetForegroundWindow();
        if (fg != nullptr) {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != GetCurrentProcessId()) return {0, 0};
        }
        std::uint16_t mask = 0;
        for (std::size_t i = 0; i < kPolledVks.size(); ++i) {
            if ((GetAsyncKeyState(static_cast<int>(kPolledVks[i])) & 0x8000) != 0)
                mask |= static_cast<std::uint16_t>(1u << i);
        }
        const std::uint32_t mods = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? static_cast<std::uint32_t>(VISE_KEY_MOD_SHIFT) : 0u;
        return {mask, mods};
    }

    void reset_on_open() {
        prev_mask = sample().first;
        ignoring = true;
        ignore_until = Clock::now() + std::chrono::milliseconds(160);
        has_polled.fill(false);
    }

    bool accept_from_vise(std::uint32_t vk) {
        if (ignoring && Clock::now() < ignore_until) return false;
        for (std::size_t i = 0; i < kPolledVks.size(); ++i) {
            if (kPolledVks[i] == vk) {
                prev_mask |= static_cast<std::uint16_t>(1u << i);
                if (has_polled[i] && Clock::now() - last_polled[i] < std::chrono::milliseconds(80)) return false;
                return true;
            }
        }
        return true;
    }

    void poll(std::vector<PauseAction>& out) {
        const auto [mask, mods] = sample();
        const auto now = Clock::now();
        if (ignoring && now < ignore_until) {
            prev_mask = mask;
            return;
        }
        ignoring = false;
        const std::uint16_t pressed = static_cast<std::uint16_t>(mask & ~prev_mask);
        prev_mask = mask;
        for (std::size_t i = 0; i < kPolledVks.size(); ++i) {
            if (pressed & (1u << i)) {
                if (auto act = action_from_vk(kPolledVks[i], mods)) {
                    last_polled[i] = now;
                    has_polled[i] = true;
                    out.push_back(*act);
                }
            }
        }
    }
} g_key_poller;

struct MouseTracker {
    float last_x = -1.0f;
    float last_y = -1.0f;
    bool prev_down = false;
    int dragging_row = -1;

    void reset_on_open() {
        prev_down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        dragging_row = -1;
        last_x = -1.0f;
        last_y = -1.0f;
    }

    struct Sample {
        float x = 0, y = 0;
        bool just_pressed = false;
        bool down = false;
        bool moved = false;
    };

    std::optional<Sample> query(float vw, float vh) {
        HWND fg = GetForegroundWindow();
        if (!fg) return std::nullopt;
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid != GetCurrentProcessId()) return std::nullopt;
        POINT pt{};
        if (!GetCursorPos(&pt) || !ScreenToClient(fg, &pt)) return std::nullopt;
        RECT rc{};
        if (!GetClientRect(fg, &rc)) return std::nullopt;
        const float cw = static_cast<float>(rc.right - rc.left);
        const float ch = static_cast<float>(rc.bottom - rc.top);
        if (!(cw > 0.0f && ch > 0.0f)) return std::nullopt;
        const float mx = static_cast<float>(pt.x) * (vw / cw);
        const float my = static_cast<float>(pt.y) * (vh / ch);
        const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool just_pressed = down && !prev_down;
        const bool moved = (last_x >= 0.0f) && (std::fabs(mx - last_x) > 1.5f || std::fabs(my - last_y) > 1.5f);
        last_x = mx;
        last_y = my;
        prev_down = down;
        if (!down) dragging_row = -1;
        return Sample{mx, my, just_pressed, down, moved};
    }
} g_mouse;

// ---- Setting a button or key: the next one pressed ----

constexpr int kCaptureSec = 5;

struct Capture {
    bool active = false;
    std::uint16_t pad_down = 0;          // down when it began, or since: not new
    std::array<bool, 256> keys_down{};
    TimePoint until{};

    static bool down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
    static bool focused() {
        DWORD pid = 0;
        if (HWND fg = GetForegroundWindow()) GetWindowThreadProcessId(fg, &pid);
        return pid == GetCurrentProcessId();
    }

    // Once a frame, after the pad was looked at.
    void update(PauseMenuState& st) {
        if (!st.capturing) {
            active = false;
            return;
        }
        const std::uint16_t pad = g_pad_raw.load(std::memory_order_relaxed);
        const auto now = Clock::now();
        if (!active) {
            active = true;
            until = now + std::chrono::seconds(kCaptureSec);
            pad_down = pad;
            for (int vk = 0; vk < 256; ++vk) keys_down[static_cast<std::size_t>(vk)] = down(vk);
        }
        const PauseRowMeta meta = pause_row_meta(static_cast<PauseRow>(st.selected));
        const std::uint32_t pressed = pad & ~pad_down & ~button::kMenu;  // Menu is the game's pause
        pad_down = pad;
        std::uint8_t key = 0;
        bool escape = false;
        if (focused()) {
            for (int vk = 0; vk < 256; ++vk) {
                bool& was = keys_down[static_cast<std::size_t>(vk)];
                const bool is = down(vk);
                if (is && !was) {
                    if (vk == VK_ESCAPE || vk == VK_LBUTTON) escape = true;
                    else if (key_name(static_cast<std::uint8_t>(vk)) != "?") key = static_cast<std::uint8_t>(vk);
                }
                was = is;
            }
        }
        if (escape || now >= until || (meta.is_key_bind && (pressed & button::kB) != 0)) {
            st.cancel_capture();
        } else if (meta.is_pad_bind && pressed != 0) {
            st.bind_pad(pressed & (~pressed + 1u));  // one of them
        } else if (meta.is_key_bind && key != 0) {
            st.bind_key(key);
        }
        st.capture_left = static_cast<int>(std::ceil(std::chrono::duration<float>(until - now).count()));
        if (st.capturing) return;
        // That press was no command to the menu.
        active = false;
        g_key_poller.reset_on_open();
        g_pad_poller.repeat_dir = 0;
        g_pad_poller.has_repeat = false;
    }
} g_capture;

bool g_unsaved = false;  // under g_mu

// ---- Config persistence & live application -----------------------------------

// Written beside the ini and then put in its place, so it is never left half written.
void write_ini(const std::string& text) {
    namespace fs = std::filesystem;
    const fs::path part = g_ini_path + L".part";
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (out && MoveFileExW(part.c_str(), g_ini_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
    std::error_code ec;
    fs::remove(part, ec);
    MT_WARN("pause menu: couldn't save the settings to the ini; they last until the game is closed");
}

// `later`: what changed is used at once, but saved another time.
void flush_state_to_live_and_ini(PauseMenuState& st, bool later = false) {
    // A slider being dragged is applied as it moves and saved when let go.
    if (st.dirty) {
        st.dirty = false;
        g_unsaved = true;
        Config updated = config();
        st.apply_to(updated);
        set_config(updated);
        pad_reader_setup();
        hud_apply(updated);
    }
    if (!g_unsaved || later || g_mouse.dragging_row >= 0) return;
    g_unsaved = false;
    if (g_ini_path.empty()) return;
    const auto existing = read_text_file(g_ini_path);
    std::error_code ec;
    if (!existing && (std::filesystem::exists(g_ini_path, ec) || ec)) {
        // There, but not to be read now: writing would lose what else is in it.
        MT_WARN("pause menu: couldn't read the ini, so the settings aren't saved; they last until the game is closed");
        return;
    }
    write_ini(update_ini_from_pause_state(existing ? std::string_view(*existing) : std::string_view{}, st));
}

void sync_pause_entry();

void release_pause_page_to_host() {
    if (!g_host || !vise_handle_valid(g_pause_entry)) return;
    if (g_host->set_pause_page_active) g_host->set_pause_page_active(g_host->ctx, g_pause_entry, 0);
    if (g_host->return_to_pause_entry) g_host->return_to_pause_entry(g_host->ctx, g_pause_entry);
}

void close_pause_page_now() {
    g_open.store(false, std::memory_order_release);
    g_visible.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_mouse.dragging_row = -1;
        flush_state_to_live_and_ini(g_state);
        g_state.close();
        g_anim.kind = AnimKind::Hidden;
        g_anim.back_released = false;
    }
    release_pause_page_to_host();
}

std::size_t g_first = 0;  // the first entry of the list shown, under g_mu

float ease_out_cubic(float t) {
    const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

// ---- The page of the game's own settings (VISE 1.2.0 and newer) ---------------

NativeScreen g_screen;           // as last drawn on, under g_mu
std::uint64_t g_native_dirty = 0;  // when something was last changed there, under g_mu

// Under g_mu.
NativeFrame take_native(bool leave) {
    const NativeFrame f = native_settings_step(g_state, g_screen, leave);
    const std::uint64_t now = monotonic_ms();
    if (g_state.dirty) g_native_dirty = now;
    // A slider goes through many values: the ini gets the one it stops at.
    flush_state_to_live_and_ini(g_state, !f.closed && now - g_native_dirty < 700);
    if (f.closed) g_state.close();
    return f;
}

void step_native(const vise_draw_api_v1* d) {
    NativePreview preview = NativePreview::None;
    Config shown;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!native_settings_active()) return;
        const NativeFrame f = take_native(false);
        preview = f.preview;
        shown = g_state.values;
    }
    if (d != nullptr && preview != NativePreview::None) hud_draw_preview(d, shown, preview);
}

// ---- VISE callbacks ----------------------------------------------------------

int32_t VISE_CALL on_pause_select(void* /*user*/, vise_handle_t entry) {
    if (!is_gameplay_paused()) return 0;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (native_settings_active()) take_native(true);
        g_state.open_with(config());
        if (native_settings_open(g_state, g_screen)) return 1;
        g_pad_poller.reset_on_open();
        g_key_poller.reset_on_open();
        g_mouse.reset_on_open();
        g_first = 0;
        g_anim.kind = AnimKind::FadingIn;
        g_anim.started = Clock::now();
        g_anim.back_released = false;
    }
    if (!g_input_device_init.exchange(true, std::memory_order_acq_rel)) {
        g_input_is_gamepad.store(any_gamepad_connected(), std::memory_order_release);
    }
    g_visible.store(true, std::memory_order_release);
    g_open.store(true, std::memory_order_release);
    if (g_host && g_host->set_pause_page_active) {
        g_host->set_pause_page_active(g_host->ctx, entry, 1);
    }
    return 1;
}

int32_t VISE_CALL on_pause_command(void* /*user*/, vise_handle_t /*entry*/, const vise_pause_command_v1* /*cmd*/) {
    return g_visible.load(std::memory_order_acquire) ? 1 : 0;
}

void VISE_CALL on_key(void* /*user*/, uint32_t vk_code, int32_t down, uint32_t modifiers) {
    if (down == 0 || !g_open.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_state.capturing) return;  // g_capture reads it
    g_input_is_gamepad.store(false, std::memory_order_release);
    if (!g_key_poller.accept_from_vise(vk_code)) return;
    if (auto act = action_from_vk(vk_code, modifiers)) {
        // Held down, only moving and adjusting go on.
        const bool moves = act->kind == PauseActionKind::Up || act->kind == PauseActionKind::Down ||
                           act->kind == PauseActionKind::Left || act->kind == PauseActionKind::Right;
        if ((modifiers & VISE_KEY_MOD_REPEAT) != 0 && !moves) return;
        g_state.apply(*act);
        flush_state_to_live_and_ini(g_state);
    }
}

void VISE_CALL draw_pause_page(void* /*user*/, const vise_draw_api_v1* d) {
    if (!shared().game_loaded_once.load(std::memory_order_relaxed)) return;
    if (d != nullptr && d->viewport_width >= 640.0f && d->viewport_height >= 360.0f && std::isfinite(d->viewport_width) &&
        std::isfinite(d->viewport_height)) {
        std::lock_guard<std::mutex> lock(g_mu);
        g_screen = {d->viewport_width, d->viewport_height};
    }
    if (native_settings_active()) step_native(d);
    if (!g_visible.load(std::memory_order_acquire)) return;
    constexpr std::size_t kNeeded = offsetof(vise_draw_api_v1, destroy_canvas) + sizeof(void*);
    if (!d || d->size < kNeeded || !d->draw_rect || !d->draw_rect_gradient || !d->draw_text_px || !d->measure_text_px) return;
    const float vw = d->viewport_width;
    const float vh = d->viewport_height;
    if (!(vw > 0.0f && vh > 0.0f && std::isfinite(vw) && std::isfinite(vh))) return;
    const float unit = look::scale(vw, vh);

    PauseMenuState st{};
    float alpha = 0.0f;
    std::size_t first = 0;
    bool finish_fade_out = false;

    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_open.load(std::memory_order_acquire)) {
            const std::size_t tab_before = pause_tab_of(g_state.selected);
            const bool was_capturing = g_state.capturing;
            if (auto pad_act = g_pad_poller.poll()) {
                if (!was_capturing) g_input_is_gamepad.store(true, std::memory_order_release);
                g_state.apply(*pad_act);
            }
            std::vector<PauseAction> key_acts;
            g_key_poller.poll(key_acts);
            if (!key_acts.empty() && !was_capturing) {
                g_input_is_gamepad.store(false, std::memory_order_release);
                for (const auto& act : key_acts) g_state.apply(act);
            }
            if (auto m = g_mouse.query(vw, vh); m && !was_capturing) {
                const auto items = settings_items(pause_tab_of(g_state.selected));
                if (m->moved || m->just_pressed) g_input_is_gamepad.store(false, std::memory_order_release);
                const float mx = m->x / unit, my = m->y / unit;
                const auto slide = [&](std::size_t row) {
                    g_state.set_slider_fraction(row, std::clamp((mx - look::kSliderX) / look::kSliderW, 0.0f, 1.0f));
                };
                const float back_right = vw / unit - look::kHintRight;
                const bool on_back = mx >= back_right - look::kBackHitW && mx <= back_right && my >= look::kHintButtonTop - 6 &&
                                     my <= look::kHintButtonTop + look::kHintButton + 6;
                if (g_mouse.dragging_row >= 0) {
                    g_state.selected = static_cast<std::size_t>(g_mouse.dragging_row);
                    if (m->down) slide(g_state.selected);
                } else if (m->just_pressed && on_back) {
                    g_state.apply(PauseAction{PauseActionKind::Back, false});
                } else if (const int tab = m->just_pressed ? settings_tab_at(mx, my) : -1; tab >= 0) {
                    g_state.select_tab(static_cast<std::size_t>(tab));
                } else if ((m->moved || m->just_pressed) && mx >= look::kListX && mx <= look::kListX + look::kListW) {
                    float y = look::kListTop;
                    const std::size_t end = look::end_shown(items, g_first);
                    for (std::size_t i = g_first; i < end; y += items[i++].height()) {
                        if (!items[i].heading.empty() || my < y || my >= y + items[i].height()) continue;
                        const std::size_t row = items[i].row;
                        g_state.select(row);
                        if (!m->just_pressed) break;
                        const PauseRowMeta meta = pause_row_meta(static_cast<PauseRow>(row));
                        if (meta.is_slider) {
                            if (mx >= look::kSliderX - 16 && mx <= look::kSliderX + look::kSliderW + 16) {
                                g_mouse.dragging_row = static_cast<int>(row);
                                slide(row);
                            }
                        } else if (meta.is_selector) {
                            const bool left = mx >= look::kValueRight - look::kArrowLeft - 12 &&
                                              mx < look::kValueRight - look::kArrowLeft + look::kArrow;
                            g_state.apply(PauseAction{left ? PauseActionKind::Left : PauseActionKind::Right, false});
                        } else {
                            g_state.apply(PauseAction{PauseActionKind::Accept, false});
                        }
                        break;
                    }
                }
            }
            g_capture.update(g_state);
            const std::size_t tab = pause_tab_of(g_state.selected);
            if (tab != tab_before) g_first = 0;
            g_first = look::first_shown(settings_items(tab), g_first, g_state.selected);
            first = g_first;
            if (g_state.close_requested) g_mouse.dragging_row = -1;  // left with a slider in hand: saved too
            flush_state_to_live_and_ini(g_state);
            st = g_state;
            if (g_state.close_requested) {
                g_state.close();
                g_open.store(false, std::memory_order_release);
                g_anim.kind = AnimKind::FadingOut;
                g_anim.started = Clock::now();
                g_anim.back_released = !is_back_input_held();
                g_anim.back_released_at = g_anim.started;
                g_anim.snapshot = st;
                alpha = 1.0f;
            } else {
                const float elapsed = std::chrono::duration<float>(Clock::now() - g_anim.started).count();
                const float t = g_anim.kind == AnimKind::FadingIn ? ease_out_cubic(elapsed / kFadeInSec) : 1.0f;
                alpha = t;
            }
        } else if (g_anim.kind == AnimKind::FadingOut) {
            first = g_first;
            const auto now = Clock::now();
            const float elapsed = std::chrono::duration<float>(now - g_anim.started).count();
            const bool back_held = is_back_input_held();
            if (back_held) {
                g_anim.back_released = false;
            } else if (!g_anim.back_released) {
                g_anim.back_released = true;
                g_anim.back_released_at = now;
            }
            const float since_release =
                g_anim.back_released ? std::chrono::duration<float>(now - g_anim.back_released_at).count() : 0.0f;
            const bool input_settled = (g_anim.back_released && since_release >= kBackReleaseSettleSec) ||
                                       elapsed >= kBackReleaseMaxWaitSec;
            const float p = elapsed / kFadeOutSec;
            if (p >= 1.0f && input_settled) {
                g_anim.kind = AnimKind::Hidden;
                g_visible.store(false, std::memory_order_release);
                finish_fade_out = true;
            } else if (p >= 1.0f) {
                // Fade-out visually complete; hold pause-page ownership until Back/Esc is released and settled
                // so the release/repeat edge cannot leak through and exit the entire Pause Menu.
                alpha = 0.0f;
            } else {
                st = g_anim.snapshot;
                const float t = 1.0f - ease_out_cubic(p);
                alpha = t;
            }
        } else {
            g_visible.store(false, std::memory_order_release);
            return;
        }
    }

    if (finish_fade_out) {
        release_pause_page_to_host();
        if (!config().pause_menu) {
            sync_pause_entry();
        }
        return;
    }
    if (alpha <= 0.001f) return;

    draw_settings_page(d, st, first,
                       {g_input_is_gamepad.load(std::memory_order_acquire), g_gamepad_kind.load(std::memory_order_relaxed)}, alpha);
}

void sync_pause_entry() {
    if (!g_host || !g_overlay_draw || !g_has_pause_cap) return;
    const bool want = config().pause_menu;
    if (!want) {
        if (vise_handle_valid(g_pause_entry)) {
            g_open.store(false, std::memory_order_release);
            g_visible.store(false, std::memory_order_release);
            if (g_host->unregister_pause_entry) g_host->unregister_pause_entry(g_host->ctx, g_pause_entry);
            g_pause_entry = {};
            MT_INFO("pause menu: unregistered the settings page");
        }
        return;
    }
    if (vise_handle_valid(g_pause_entry) || !g_host->register_pause_entry) return;

    vise_pause_entry_desc_v1 desc{};
    desc.size = sizeof(desc);
    desc.flags = 0;
    desc.label = sv("Manual Transmission");
    desc.on_select = &on_pause_select;
    desc.on_command = &on_pause_command;
    desc.user = nullptr;
    desc.icon_kind = VISE_PAUSE_ICON_DEFAULT;  // Stock Settings gear icon
    desc.icon_index = 0;
    desc.icon_key = 0;

    vise_handle_t h{};
    const vise_status_t st = g_host->register_pause_entry(g_host->ctx, &desc, &h);
    if (st == VISE_OK && vise_handle_valid(h)) {
        g_pause_entry = h;
        MT_INFO("pause menu: registered the settings page");
    }
}

void VISE_CALL sync_tick(void* /*user*/, double /*dt*/) {
    g_last_tick_ms.store(monotonic_ms(), std::memory_order_relaxed);
    if (g_visible.load(std::memory_order_acquire)) {
        close_pause_page_now();
    }
    if (native_settings_active()) {
        std::lock_guard<std::mutex> lock(g_mu);
        take_native(false);
    }
    sync_pause_entry();
}

}  // namespace

void pause_menu_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini_path) {
    if (!host || !overlay_draw || host->register_hud == nullptr || host->register_pause_entry == nullptr) return;
    int32_t has_pause = 0;
    if (host->query_capability(host->ctx, sv("pause_menu"), &has_pause) != VISE_OK || !has_pause) return;

    g_host = host;
    g_ini_path = ini_path;
    g_overlay_draw = overlay_draw;
    g_has_pause_cap = true;
    g_open.store(false, std::memory_order_release);
    g_visible.store(false, std::memory_order_release);

    if (host->register_hud(host->ctx, &draw_pause_page, nullptr, &g_hud) != VISE_OK) {
        g_hud = {};
        return;
    }
    if (host->register_key != nullptr) {
        if (host->register_key(host->ctx, &on_key, nullptr, &g_key) != VISE_OK) g_key = {};
    }
    if (host->register_tick(host->ctx, &sync_tick, nullptr, &g_tick) != VISE_OK) g_tick = {};
    sync_pause_entry();
}

void pause_menu_shutdown(const vise_host_api_v1* host) {
    g_open.store(false, std::memory_order_release);
    g_visible.store(false, std::memory_order_release);
    sony_hid::stop();
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (native_settings_active()) take_native(true);
        flush_state_to_live_and_ini(g_state);
        native_settings_shutdown();
    }
    if (host) {
        if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
        if (vise_handle_valid(g_key) && host->unregister_key) host->unregister_key(host->ctx, g_key);
        if (vise_handle_valid(g_pause_entry) && host->unregister_pause_entry)
            host->unregister_pause_entry(host->ctx, g_pause_entry);
        if (vise_handle_valid(g_hud) && host->unregister_hud) host->unregister_hud(host->ctx, g_hud);
    }
    g_tick = {};
    g_key = {};
    g_pause_entry = {};
    g_hud = {};
    g_host = nullptr;
    g_has_pause_cap = false;
}

}  // namespace mt::plugin
