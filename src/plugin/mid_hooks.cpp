// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission,
// whose hooks and lookups come from Kerosene by ACDevkit (MIT), https://github.com/ACDevkit/Kerosene.
#include "plugin/mid_hooks.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <safetyhook.hpp>

#include "core/game_facts.hpp"
#include "plugin/host_log.hpp"
#include "plugin/memory.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

std::uintptr_t g_base = 0;
std::atomic<bool> g_stopping{false};
std::uint32_t g_tried = 0;  // hooks asked for so far, placed or not

SafetyHookMid g_wheel_hook;
SafetyHookMid g_brake_hook;
SafetyHookMid g_rpm_hook;
SafetyHookMid g_turbo_hook;
SafetyHookMid g_dash_hook;
SafetyHookMid g_mix_hook;
SafetyHookMid g_echo_hook;

// Clean exhaust-only voice router state (0x500604c)
std::atomic<DWORD> g_mix_thread{0};
std::atomic<std::uint32_t> g_mix_mask{0};
std::atomic<bool> g_mix_lift{false};
std::atomic<bool> g_mix_ready{false};
std::uint32_t g_lift_cursor[19]{};

struct ExhaustRoute {
    std::uint32_t source, pair;
};
constexpr ExhaustRoute kExhaustRoutes[19] = {
    {0x121919u, 0x121a8cu}, {0x121ad4u, 0x121b36u}, {0x121c8au, 0x121de8u}, {0x121e3du, 0x121ed2u},
    {0x121ff6u, 0x12204au}, {0x1221a9u, 0x122305u}, {0x12235fu, 0x1223aeu}, {0x122511u, 0x122669u},
    {0x1226c2u, 0x12281cu}, {0x122875u, 0x1229cdu}, {0x122a26u, 0x122b92u}, {0x122bd9u, 0x122d86u},
    {0x122d8au, 0x122ef8u}, {0x122f40u, 0x1230f5u}, {0x1230f9u, 0x12326au}, {0x1232b2u, 0x12340du},
    {0x123468u, 0x12350eu}, {0x123622u, 0x12376fu}, {0x1237d7u, 0x123943u},
};
constexpr std::uint32_t kLiftClips[32] = {
    0x121884u, 0x121885u, 0x121886u, 0x121887u, 0x121888u, 0x121889u, 0x12188au, 0x12187fu,
    0x121880u, 0x121881u, 0x121882u, 0x121883u, 0x121866u, 0x121867u, 0x121868u, 0x121869u,
    0x1218f6u, 0x1218f7u, 0x1218a8u, 0x1218a9u, 0x1218aau, 0x1218abu, 0x1218acu, 0x12190eu,
    0x12190fu, 0x121878u, 0x121879u, 0x12187au, 0x12187bu, 0x12187cu, 0x12187du, 0x12187eu,
};
struct LiftSpan {
    std::uint8_t first, count;
};
constexpr LiftSpan kLiftSpans[19] = {
    {0, 7}, {0, 7}, {7, 5},  {0, 7},  {12, 4}, {0, 7},  {7, 5},  {0, 7},  {16, 2}, {7, 5},
    {0, 7}, {7, 5}, {18, 5}, {18, 5}, {7, 5},  {23, 2}, {25, 7}, {18, 5}, {7, 5},
};
constexpr std::uint64_t voice_id(std::uint32_t id) {
    return 0x001fffff00000000ull | id;
}

// Active vehicle targeting
std::atomic<std::uint32_t> g_target_ecs{0};
std::atomic<std::uintptr_t> g_target_box{0};
std::atomic<std::uintptr_t> g_target_engine{0};
std::atomic<std::uintptr_t> g_target_audio{0};
std::atomic<std::uint64_t> g_heartbeat_ms{0};

// Free-rev audio pitch packed as (ecs_id << 32) | pitch_u16
std::atomic<std::uint64_t> g_free_rev_packed{0};
std::atomic<bool> g_launch_spool{false};

// Per-wheel linear speeds published from physics thread
std::atomic_flag g_wheel_lock = ATOMIC_FLAG_INIT;
WheelSpeeds g_wheels{};
std::uint64_t g_wheels_ms = 0;

// Per-wheel brake / line-lock mailbox
std::atomic_flag g_brake_lock = ATOMIC_FLAG_INIT;
std::atomic<bool> g_brake_active{false};
WheelBrakeCmd g_brake_cmd{};

// Dashboard 51-float telemetry
std::atomic_flag g_dash_lock = ATOMIC_FLAG_INIT;
DashboardTelemetry g_dash{};
std::uint64_t g_dash_ms = 0;

bool ptr_ok(std::uintptr_t p) {
    return p >= 0x10000ull && (p >> 47) == 0 && (p & 7) == 0;
}

bool matches(std::uintptr_t at, const void* bytes, std::size_t len) {
    const auto* p = reinterpret_cast<const void*>(at);
    return readable(p, len) && std::memcmp(p, bytes, len) == 0;
}

// Whether there is memory there, asked of Windows once a second for each address: this runs in
// every physics step. One thread at a time; busy: false.
bool there(std::uintptr_t p, std::size_t len) {
    if (!ptr_ok(p)) return false;
    struct Seen {
        std::uintptr_t at = 0;
        std::size_t len = 0;
        std::uint64_t ms = 0;
    };
    static std::array<Seen, 32> seen;
    static std::size_t next = 0;
    static std::atomic_flag busy = ATOMIC_FLAG_INIT;
    if (busy.test_and_set(std::memory_order_acquire)) return false;
    const std::uint64_t now = now_ms();
    Seen* at = nullptr;
    for (Seen& s : seen)
        if (s.at == p) at = &s;
    bool ok = at != nullptr && at->len >= len && now - at->ms < 1000;
    if (!ok && readable(reinterpret_cast<const void*>(p), len)) {
        if (at == nullptr) at = &seen[next++ % seen.size()];
        *at = {p, len, now};
        ok = true;
    }
    busy.clear(std::memory_order_release);
    return ok;
}

template <typename T>
T rd(std::uintptr_t base, std::size_t off) {
    return *reinterpret_cast<const T*>(base + off);
}

bool heartbeat_fresh() {
    const std::uint64_t hb = g_heartbeat_ms.load(std::memory_order_relaxed);
    if (hb == 0) return false;
    const std::uint64_t now = now_ms();
    return now >= hb && (now - hb) <= 300u;
}

// ---- 1. Wheel Speed Telemetry (0x5198abf) -----------------------------------
bool wheel_layout_ok() {
    return matches(g_base + game::ecs::kWheelReadMidRva, "\x48\x8b\x46\x08\xc5\xf8\x28\xf8\x80\x78\x71\x00", 12) &&
           matches(g_base + 0x519895d, "\x4e\x8b\xac\xf8\xe8\x02\x00\x00\x41\xf6\x85\x98\x11\x00\x00\x10", 16);
}

void on_wheel_read(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed)) return;
    const std::uintptr_t wanted = g_target_box.load(std::memory_order_relaxed);
    if (wanted == 0 || ctx.rdi != wanted) return;
    if (!there(ctx.rsi, 24) || !there(ctx.r14, 0x1270 + 32)) return;
    const std::uintptr_t fixed = rd<std::uintptr_t>(ctx.rsi, 8);
    const std::uintptr_t body = rd<std::uintptr_t>(ctx.rsi, 16);
    if (!there(fixed, 0x2e8 + 32) || body != ctx.r14) return;
    const int count = rd<int>(fixed, 0x64);
    if (count < 4 || count > 16) return;
    float lin[4]{};
    for (int i = 0; i < 4; ++i) {
        const std::uintptr_t info = rd<std::uintptr_t>(fixed, 0x2e8 + 8 * static_cast<std::size_t>(i));
        const std::uintptr_t wheel = rd<std::uintptr_t>(body, 0x1270 + 8 * static_cast<std::size_t>(i));
        if (!there(info, 0x1294) || !there(wheel, 0x18)) return;
        const float radius = rd<float>(info, 0x1290);
        const float omega = rd<float>(wheel, 0x14);
        if (!std::isfinite(radius) || !std::isfinite(omega) || radius <= 0.05f || radius > 4.0f) return;
        lin[i] = omega * radius;
    }
    if (!g_wheel_lock.test_and_set(std::memory_order_acquire)) {
        g_wheels = {lin[0], lin[1], lin[2], lin[3], true};
        g_wheels_ms = now_ms();
        g_wheel_lock.clear(std::memory_order_release);
    }
}

// ---- 2. Per-Wheel Brake / Line-Lock / ESC (0x51911f8) -----------------------
bool brake_layout_ok() {
    return matches(g_base + game::ecs::kWheelBrakeMidRva, "\xc5\xf8\x28\x74\x24\x20\xc5\xf8\x28\x7c\x24\x30", 12) &&
           matches(g_base + 0x519118c, "\x4b\x8b\xbc\xfc\x70\x12\x00\x00", 8);
}

void on_wheel_brake(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed) || !g_brake_active.load(std::memory_order_relaxed)) return;
    WheelBrakeCmd cmd{};
    if (g_brake_lock.test_and_set(std::memory_order_acquire)) return;
    cmd = g_brake_cmd;
    g_brake_lock.clear(std::memory_order_release);

    const std::uint64_t now = now_ms();
    if (cmd.wheel_mask == 0 || cmd.gearbox == 0 || cmd.engine == 0 || now < cmd.stamp_ms ||
        (now - cmd.stamp_ms) > 120u) {
        return;
    }
    if (!there(ctx.rsi, 24)) return;
    const std::uintptr_t body = rd<std::uintptr_t>(ctx.rsi, 16);
    const std::uintptr_t fixed = rd<std::uintptr_t>(ctx.rsi, 8);
    if (!there(body, 0x1270 + 32) || !there(fixed, 0x2e8 + 32)) return;
    if (rd<std::uintptr_t>(body, 0x2a8) != cmd.gearbox || rd<std::uintptr_t>(body, 0x2a0) != cmd.engine) return;
    if (rd<int>(fixed, 0x64) < 4) return;
    for (unsigned i = 0; i < 4; ++i) {
        if ((cmd.wheel_mask & (1u << i)) == 0) continue;
        const std::uintptr_t info = rd<std::uintptr_t>(fixed, 0x2e8 + 8 * i);
        const std::uintptr_t wheel = rd<std::uintptr_t>(body, 0x1270 + 8 * i);
        if (!there(info, 0x1294) || !there(wheel, 0x18)) continue;
        const float radius = rd<float>(info, 0x1290);
        if (!(radius > 0.05f && radius < 4.0f)) continue;
        if (cmd.line_lock) {
            // Line-lock: hold front wheels dead still (0 rad/s) while rear wheels spin freely.
            *reinterpret_cast<float*>(wheel + 0x0c) = 0.0f;
            *reinterpret_cast<float*>(wheel + 0x14) = 0.0f;
        } else {
            // ESC outer-wheel angular speed clamp
            const float slip_factor = 1.0f - std::clamp(cmd.esc_strength, 0.05f, 0.35f);
            const float cap = std::max(0.0f, cmd.vehicle_speed_ms * slip_factor / radius);
            const float cur_omega = rd<float>(wheel, 0x14);
            const float cur_drive = rd<float>(wheel, 0x0c);
            const float next_omega = std::clamp(cur_omega, -cap, cap);
            const float next_drive = std::clamp(cur_drive, -cap - next_omega, cap - next_omega);
            if (next_drive != cur_drive) *reinterpret_cast<float*>(wheel + 0x0c) = next_drive;
            if (next_omega != cur_omega) *reinterpret_cast<float*>(wheel + 0x14) = next_omega;
        }
    }
}

// ---- 3. Free-Rev Neutral Audio RPM Pitch (0x83ea47) -------------------------
bool rpm_layout_ok() {
    return matches(g_base + 0x83e8ff, "\x8b\xa8\x9c\x00\x00\x00", 6) &&
           matches(g_base + game::ecs::kAudioRpmMidRva - 4, "\xc5\xf0\x55\xca\xc5\xfa\x11\x0e\xc5\xfa\x10\x4c\x11\x78\xc5\xfa\x11\x4e\x04", 19);
}

void on_audio_rpm(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed) || !heartbeat_fresh()) return;
    const std::uint64_t packed = g_free_rev_packed.load(std::memory_order_relaxed);
    if (packed == 0) return;
    if (static_cast<std::uint32_t>(packed >> 32) != static_cast<std::uint32_t>(ctx.rbp)) return;
    ctx.xmm1.f32[0] = static_cast<float>(packed & 0xffffu) / 65535.0f;
}

// ---- 4. Launch Control Turbo Spool Audio (0xa9f4a5) -------------------------
constexpr std::uint64_t kTurboSiteRva = 0xa9f4a5;

bool turbo_layout_ok() {
    return matches(g_base + kTurboSiteRva - 8, "\xc5\xfa\x10\x88\x40\x02\x00\x00\x48\x8d\x8e\xa0\x00\x00\x00"
                       "\xe8\xbf\x0a\x30\x04\xc5\xaa\x59\xc8", 24);
}

void on_turbo_spool(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed) || !g_launch_spool.load(std::memory_order_relaxed) ||
        !heartbeat_fresh()) {
        return;
    }
    if (!there(ctx.rsi, 0x48)) return;
    // The player's car alone, where that is known.
    if (const auto own = g_target_audio.load(std::memory_order_relaxed); own != 0 && rd<std::uintptr_t>(ctx.rsi, 0x40) != own) return;
    ctx.xmm1.f32[0] = 1.0f;
    ctx.xmm10.f32[0] = 1.0f;
}

// ---- 5. Dashboard 51-Float Packet (0x3d3d80e) -------------------------------
bool dash_layout_ok() {
    return matches(g_base + game::ecs::kDashboardMidRva, "\x8b\x55\x10\x48\x89\xc1\x49\x89\xf8\xe8\xb4\x9a\x6f\xfd", 14);
}

void on_dashboard(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed)) return;
    const std::uint32_t id = g_target_ecs.load(std::memory_order_relaxed);
    if (id == 0 || id != static_cast<std::uint32_t>(ctx.rbx) || !there(ctx.rdi, 18 * 4) || !there(ctx.rbp, 16)) return;
    const std::uintptr_t car = rd<std::uintptr_t>(ctx.rbp, 8) & ~std::uintptr_t{15};
    if (!there(car, 0xa0) || rd<std::uint32_t>(car, 0x9c) != id) return;
    const auto* fields = reinterpret_cast<const float*>(ctx.rdi);
    // Channel 14 = oil temperature (C), channel 17 = battery/alternator voltage (V)
    const float oil = fields[14];
    const float volts = fields[17];
    if (!g_dash_lock.test_and_set(std::memory_order_acquire)) {
        if (std::isfinite(oil) && oil > -50.0f && oil < 260.0f) g_dash.oil_temp_c = oil;
        if (std::isfinite(volts) && volts > 1.0f && volts < 60.0f) g_dash.voltage = volts;
        g_dash.valid = true;
        g_dash_ms = now_ms();
        g_dash_lock.clear(std::memory_order_release);
    }
}

// ---- 6. Clean Exhaust-Only Voice Router (0x500604c) -------------------------
bool mix_layout_ok() {
    return matches(g_base + game::ecs::kAudioMixMidRva, "\xe8\x9f\x01\x00\x00\x48\x85\xc0", 8) &&
           matches(g_base + 0x50061f0, "\x41\x56\x56\x57\x53\x48\x83\xec\x28", 9);
}

void on_audio_mix(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed)) return;
    DWORD owner = g_mix_thread.load(std::memory_order_acquire);
    if (owner == 0 || owner != GetCurrentThreadId()) return;
    const std::uint32_t mask = g_mix_mask.load(std::memory_order_relaxed);
    for (unsigned i = 0; i < 19u; ++i) {
        if ((mask & (1u << i)) != 0 && ctx.rcx == voice_id(kExhaustRoutes[i].source)) {
            if (g_mix_thread.compare_exchange_strong(owner, 0)) {
                if (g_mix_lift.load(std::memory_order_relaxed)) {
                    const auto& sp = kLiftSpans[i];
                    const std::uint32_t clip = kLiftClips[sp.first + (g_lift_cursor[i]++ % sp.count)];
                    ctx.rcx = voice_id(clip);
                } else {
                    ctx.rcx = voice_id(kExhaustRoutes[i].pair);
                }
            }
            return;
        }
    }
}

// ---- 7. The Exhaust's Echo (0x8409e6) ---------------------------------------
std::atomic<float> g_enclosure{0.0f}, g_echo_scale{0.0f};

bool echo_layout_ok() {
    return matches(g_base + game::ecs::kExhaustReverbMidRva - 22, "\xc4\xc1\x7a\x11\x84\x24\x8c\x03\x00\x00", 10) &&
           matches(g_base + game::ecs::kExhaustReverbMidRva, "\xe8\xd5\x68\xc6\xff\x48\x89\xf9", 8) &&
           matches(g_base + game::ecs::kAudioInitAddEnvIdRva, "\x48\x63\x81\x6c\x03\x00\x00", 7);
}

bool readable_at(std::uintptr_t p, std::size_t len) { return ptr_ok(p) && readable(reinterpret_cast<const void*>(p), len); }

// How much of the echo a bang gets by how hard it is: the soft ones stay as they are.
float echo_weight(float intensity, bool lift) {
    if (!std::isfinite(intensity) || intensity < 0.0f) return 1.0f;
    const float lo = lift ? 0.44f : 0.24f, knee = lift ? 0.48f : 0.35f, hi = lift ? 0.72f : 0.52f;
    if (intensity <= lo) return 0.0f;
    if (intensity < knee) {
        const float u = (intensity - lo) / (knee - lo);
        return 0.15f * u * u * u;
    }
    const float left = 1.0f - std::clamp((intensity - knee) / (hi - knee), 0.0f, 1.0f);
    return 0.15f + 0.85f * (1.0f - left * left);
}

// An exhaust bang's sound is about to be made. The player's car only, and nothing in the open.
void on_exhaust_event(SafetyHookContext& ctx) {
    if (g_stopping.load(std::memory_order_relaxed) || !heartbeat_fresh()) return;
    const float scale = g_echo_scale.load(std::memory_order_relaxed), closed = g_enclosure.load(std::memory_order_relaxed);
    const std::uintptr_t own = g_target_audio.load(std::memory_order_relaxed);
    if (!(scale > 0.0f) || !(closed >= 0.05f) || own == 0) return;
    const std::uintptr_t engine = ctx.rsi, init = ctx.r9;
    if (!readable_at(engine, 0x120) || !readable_at(init, 0x3a0)) return;
    const auto audio = rd<std::uintptr_t>(engine, 0x10);
    if (!readable_at(audio, 0x48) || rd<std::uintptr_t>(audio, 0x40) != own) return;

    // Through the same effects as the exhaust itself.
    const auto combined = rd<std::uintptr_t>(engine, 0x118);
    const auto wrap = combined != 0 ? combined : rd<std::uintptr_t>(engine, 0xe8);
    if (readable_at(wrap, 8)) {
        const auto submix = rd<std::uintptr_t>(wrap, 0);
        if (readable_at(submix, 0x7d6)) {
            if (const auto index = rd<std::uint16_t>(submix, 0x7d4); index != 0xffffu) {
                *reinterpret_cast<std::uint16_t*>(init + 0x382) = index;
                *reinterpret_cast<std::uint64_t*>(init + 0x370) = combined != 0 ? 2 : 0;
                *reinterpret_cast<std::uint8_t*>(init + 0x392) = 0xff;
                *reinterpret_cast<std::uint8_t*>(init + 0x393) = 0xff;
                *reinterpret_cast<std::uint8_t*>(init + 0x397) &= static_cast<std::uint8_t>(~0x10u);
            }
        }
    }

    const bool lift = static_cast<std::uint32_t>(ctx.rbx) == game::ecs::kExhaustLiftHash;
    const bool burble = g_mix_lift.load(std::memory_order_relaxed) && g_mix_thread.load(std::memory_order_acquire) == GetCurrentThreadId();
    float weight = 0.0f;
    if (!burble) {
        float intensity = -1.0f;
        const std::uint32_t params = std::min(rd<std::uint32_t>(init, 0x44), 32u);
        for (std::uint32_t i = 0; i < params; ++i) {
            if (rd<std::uint32_t>(init, 0x48u + i * 8u) != 0xefcd993du) continue;
            intensity = rd<float>(init, 0x4cu + i * 8u);
            break;
        }
        weight = echo_weight(intensity, lift);
    }
    if (weight > 0.01f) {
        const float gain = lift ? 0.68f : 1.0f, punch = closed * scale * weight * gain;
        const auto louder = [init](std::size_t at, float by) {
            auto* const v = reinterpret_cast<float*>(init + at);
            *v = std::min((std::isfinite(*v) ? *v : 0.0f) + by, 24.0f);
        };
        louder(0x14c, punch * 4.0f);
        louder(0x150, (4.0f + closed * 14.0f) * scale * weight * gain);
        const float wet = std::min(1.0f + closed * scale * std::sqrt(weight) * 7.0f, 12.0f);
        for (std::size_t i = 0; i < 4; ++i) *reinterpret_cast<float*>(init + 0x260 + 4 * i) = wet;
        if (!lift) {
            auto* const pitch = reinterpret_cast<std::int16_t*>(init + 0x270);
            *pitch = static_cast<std::int16_t>(std::clamp(*pitch - std::min(static_cast<int>(punch * 300.0f), 380), -2400, 2400));
        }
    }

    // And in the space the car is in.
    const auto table = rd<std::uintptr_t>(own, 0);
    if (!readable_at(table, 0x1f0)) return;
    const auto getter = rd<std::uintptr_t>(table, 0x1e8);
    if (getter < g_base + 0x1000 || getter >= g_base + 0x5f41000 || !executable(reinterpret_cast<const void*>(getter))) return;
    const std::uintptr_t space = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getter)(own);
    if (readable_at(space, 16))
        reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t)>(g_base + game::ecs::kAudioInitAddEnvIdRva)(init, rd<std::uint32_t>(space, 8));
}

}  // namespace

void mid_hooks_init(std::uintptr_t image_base) {
    g_base = image_base;
    g_stopping.store(false, std::memory_order_release);
}

void mid_hooks_want(std::uint32_t hooks) {
    const std::uint32_t todo = hooks & ~g_tried;
    if (g_base == 0 || todo == 0) return;
    g_tried |= todo;
    const auto put = [&](std::uint32_t which, const char* name, bool known, std::uint64_t rva, SafetyHookMid& hook,
                         safetyhook::MidHookFn fn) {
        if ((todo & which) == 0) return false;
        if (known) hook = safetyhook::create_mid(reinterpret_cast<void*>(g_base + rva), fn);
        const bool in = static_cast<bool>(hook);
        if (in) MT_INFO("game hook in: %s", name);
        else MT_WARN("game hook not in: %s (%s); what needs it stays off", name, known ? "couldn't be placed" : "the game's code differs there");
        return in;
    };
    put(kHookWheels, "wheel speeds", wheel_layout_ok(), game::ecs::kWheelReadMidRva, g_wheel_hook, on_wheel_read);
    put(kHookBrake, "wheel brakes", brake_layout_ok(), game::ecs::kWheelBrakeMidRva, g_brake_hook, on_wheel_brake);
    put(kHookFreeRev, "free rev sound", rpm_layout_ok(), game::ecs::kAudioRpmMidRva, g_rpm_hook, on_audio_rpm);
    put(kHookTurbo, "turbo sound", turbo_layout_ok(), kTurboSiteRva, g_turbo_hook, on_turbo_spool);
    put(kHookDash, "dashboard", dash_layout_ok(), game::ecs::kDashboardMidRva, g_dash_hook, on_dashboard);
    put(kHookEcho, "exhaust echo", echo_layout_ok(), game::ecs::kExhaustReverbMidRva, g_echo_hook, on_exhaust_event);
    if (put(kHookExhaust, "exhaust sound", mix_layout_ok(), game::ecs::kAudioMixMidRva, g_mix_hook, on_audio_mix))
        g_mix_ready.store(true, std::memory_order_release);
}

void mid_hooks_remove() {
    g_stopping.store(true, std::memory_order_release);
    g_mix_ready.store(false, std::memory_order_release);
    g_mix_thread.store(0, std::memory_order_relaxed);
    g_brake_active.store(false, std::memory_order_relaxed);
    g_free_rev_packed.store(0, std::memory_order_relaxed);
    g_launch_spool.store(false, std::memory_order_relaxed);
    g_wheel_hook.reset();
    g_brake_hook.reset();
    g_rpm_hook.reset();
    g_turbo_hook.reset();
    g_dash_hook.reset();
    g_mix_hook.reset();
    g_echo_hook.reset();
    g_tried = 0;
}

void mid_hooks_set_target(std::uint32_t ecs_id, std::uintptr_t gearbox, std::uintptr_t engine, std::uintptr_t audio_owner,
                          bool free_rev_active,
                          float free_rev_pitch, bool launch_spool_active, std::uint64_t /*now_ms*/) {
    g_target_ecs.store(ecs_id, std::memory_order_relaxed);
    g_target_box.store(gearbox, std::memory_order_relaxed);
    g_target_engine.store(engine, std::memory_order_relaxed);
    g_target_audio.store(audio_owner, std::memory_order_relaxed);
    g_heartbeat_ms.store(now_ms(), std::memory_order_relaxed);
    g_launch_spool.store(launch_spool_active && ecs_id != 0, std::memory_order_relaxed);
    if (free_rev_active && ecs_id != 0 && std::isfinite(free_rev_pitch)) {
        const float clamped = std::clamp(free_rev_pitch, 0.0f, 1.0f);
        const std::uint64_t packed =
            (static_cast<std::uint64_t>(ecs_id) << 32) | static_cast<std::uint64_t>(clamped * 65535.0f + 0.5f);
        g_free_rev_packed.store(packed, std::memory_order_relaxed);
    } else {
        g_free_rev_packed.store(0, std::memory_order_relaxed);
    }
}

void mid_hooks_set_echo(ExhaustDynamics mode, float enclosure) {
    constexpr float kScale[] = {0.0f, 0.55f, 1.0f, 1.35f};
    g_echo_scale.store(kScale[static_cast<std::size_t>(mode) % 4], std::memory_order_relaxed);
    g_enclosure.store(std::isfinite(enclosure) ? std::clamp(enclosure, 0.0f, 1.0f) : 0.0f, std::memory_order_relaxed);
}

void mid_hooks_set_wheel_brake(const WheelBrakeCmd& cmd) {
    if (cmd.wheel_mask == 0 || cmd.gearbox == 0 || cmd.engine == 0) {
        g_brake_active.store(false, std::memory_order_relaxed);
        return;
    }
    if (!g_brake_lock.test_and_set(std::memory_order_acquire)) {
        g_brake_cmd = cmd;
        g_brake_cmd.stamp_ms = now_ms();
        g_brake_active.store(true, std::memory_order_release);
        g_brake_lock.clear(std::memory_order_release);
    }
}

WheelSpeeds mid_hooks_poll_wheels() {
    WheelSpeeds out{};
    if (!g_wheel_lock.test_and_set(std::memory_order_acquire)) {
        const std::uint64_t now = now_ms();
        if (g_wheels.valid && now >= g_wheels_ms && (now - g_wheels_ms) <= 150u) {
            out = g_wheels;
        }
        g_wheel_lock.clear(std::memory_order_release);
    }
    return out;
}

DashboardTelemetry mid_hooks_poll_dashboard() {
    DashboardTelemetry out{};
    if (!g_dash_lock.test_and_set(std::memory_order_acquire)) {
        const std::uint64_t now = now_ms();
        if (g_dash.valid && now >= g_dash_ms && (now - g_dash_ms) <= 1000u) {
            out = g_dash;
        }
        g_dash_lock.clear(std::memory_order_release);
    }
    return out;
}

bool mid_hooks_exhaust_router_ready() {
    return g_mix_ready.load(std::memory_order_acquire);
}

void mid_hooks_arm_exhaust_router(std::uint32_t route_mask, bool lift_mode) {
    g_mix_mask.store(route_mask, std::memory_order_relaxed);
    g_mix_lift.store(lift_mode, std::memory_order_relaxed);
    g_mix_thread.store(GetCurrentThreadId(), std::memory_order_release);
}

void mid_hooks_disarm_exhaust_router() {
    g_mix_thread.store(0, std::memory_order_release);
    g_mix_lift.store(false, std::memory_order_relaxed);
    g_mix_mask.store(0, std::memory_order_relaxed);
}

}  // namespace mt::plugin
