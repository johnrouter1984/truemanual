// Adapted from NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission,
// whose hooks and lookups come from Kerosene by ACDevkit (MIT), https://github.com/ACDevkit/Kerosene.
#include "plugin/vehicle_ecs.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/game_facts.hpp"
#include "plugin/host_log.hpp"
#include "plugin/memory.hpp"
#include "plugin/mid_hooks.hpp"

namespace mt::plugin {
namespace {

std::uintptr_t g_base = 0;
bool g_layout_ok = false;
bool g_boost_ok = false;
bool g_probe_ok = false;
bool g_audio_ok = false;

// Also that there is something there: these are asked for a few times a second, not every step.
bool ptr_ok(std::uintptr_t p) {
    return p >= 0x10000ull && (p >> 47) == 0 && (p & 7) == 0 && readable(reinterpret_cast<const void*>(p), 0xf8);
}

bool matches(std::uintptr_t at, const void* bytes, std::size_t len) {
    const auto* p = reinterpret_cast<const void*>(at);
    return readable(p, len) && std::memcmp(p, bytes, len) == 0;
}

template <typename T>
T read_mem(std::uintptr_t addr, std::size_t off = 0) {
    return *reinterpret_cast<const T*>(addr + off);
}

std::uintptr_t call_comp(std::uint64_t rva, std::uint32_t ecs) {
    using CompFn = std::uintptr_t(*)(std::uint32_t);
    return reinterpret_cast<CompFn>(g_base + rva)(ecs);
}

bool check_core_layout() {
    const unsigned char accessor[] = {0x89, 0xc8, 0x25, 0, 0, 0x3e, 0, 0x3d, 0, 0, 4, 0, 0x75, 0x3a, 0x81, 0xe1};
    const unsigned char channel[] = {0x48, 0x83, 0xec, 0x38, 0x8b, 0x44, 0x24, 0x60,
                                     0x4d, 0x8b, 0x10, 0x4c, 0x8d, 0x44, 0x24, 0x30};
    if (!matches(g_base + game::ecs::kElectricCheckRva, accessor, 13))
        return false;
    if (!matches(g_base + game::ecs::kTransCompRva, accessor, sizeof(accessor)))
        return false;
    if (!matches(g_base + game::ecs::kEngineCompRva, accessor, sizeof(accessor)))
        return false;
    if (!matches(g_base + game::ecs::kControlCompRva, accessor, sizeof(accessor)))
        return false;
    if (!matches(g_base + game::ecs::kPedalWriteRva, channel, sizeof(channel)))
        return false;
    return true;
}

bool check_boost_layout() {
    return matches(g_base + game::ecs::kAudioCompRva, "\xe9\x4b\x6d\xd6\xff", 5) &&
           matches(g_base + game::ecs::kAudioVoiceFindRva, "\x48\x83\xec\x28\xe8\x17\x00\x00\x00", 9) &&
           matches(g_base + 0x4538dc0, "\xb8\x3e\x9f\xcb\x63\xc3", 6);
}

bool check_probe_layout() {
    return matches(g_base + 0x23713a7, "\xc5\xfa\x11\x05\xa9\x4f\x7d\x08", 8) &&
           matches(g_base + 0x4fe416d, "\xc5\xf9\x6e\x15\xe3\x21\xb6\x05", 8);
}

bool check_audio_layout() {
    return matches(g_base + game::ecs::kAudioCompRva, "\xe9\x4b\x6d\xd6\xff", 5) &&
           matches(g_base + 0x7a0c50, "\x48\x83\xec\x28\x48\x85\xc9\x75", 8) &&
           matches(g_base + game::ecs::kExhaustEventRva, "\x41\x57\x41\x56\x41\x54\x56\x57", 8) &&
           matches(g_base + 0x52b3070, "\x56\x57\x48\x83\xec\x28\xc5\xfa", 8) &&
           matches(g_base + 0x4de1380, "\xe9\x0b\x00\x00\x00", 5) &&
           matches(g_base + 0x3e1f30, "\x8b\x41\x44\x48\x85\xc0\x74\x17", 8);
}

void set_audio_param(unsigned char* init, std::uint32_t name, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    using ParamFn = void(*)(void*, std::uint32_t, std::uint32_t);
    reinterpret_cast<ParamFn>(g_base + 0x3e1f30)(init, name, bits);
}

std::uint32_t resolve_ecs_id(std::uint64_t veh_lo, std::uint64_t veh_hi, EcsVehicleInfo& out) {
    if (!g_base || (veh_lo == 0 && veh_hi == 0)) return 0;
    alignas(16) std::uint64_t guid[2] = {veh_lo, veh_hi};
    using ResolveFn = std::uintptr_t(*)(const void*);
    const std::uintptr_t veh = reinterpret_cast<ResolveFn>(g_base + game::vehicle::kResolveRva)(guid);
    if (!ptr_ok(veh)) return 0;
    out.vehicle = veh;
    if (const auto model = read_mem<std::uintptr_t>(veh, 0x20); ptr_ok(model)) out.model_joaat = read_mem<std::uint32_t>(model, 0x68);
    return read_mem<std::uint32_t>(veh, 0x9c);
}

float clean_range(float v, float lo, float hi) {
    return (std::isfinite(v) && v >= lo && v <= hi) ? v : std::numeric_limits<float>::quiet_NaN();
}

}  // namespace

void ecs_init(std::uintptr_t image_base) {
    g_base = image_base;
    g_layout_ok = g_base != 0 && check_core_layout();
    g_boost_ok = g_layout_ok && check_boost_layout();
    g_probe_ok = g_layout_ok && check_probe_layout();
    g_audio_ok = g_layout_ok && check_audio_layout();
    MT_INFO("ecs: core=%d boost=%d probe=%d audio=%d", g_layout_ok ? 1 : 0, g_boost_ok ? 1 : 0,
            g_probe_ok ? 1 : 0, g_audio_ok ? 1 : 0);
}

bool ecs_layout_ok() {
    return g_layout_ok;
}

EcsVehicleInfo ecs_inspect_vehicle(std::uint64_t veh_lo, std::uint64_t veh_hi) {
    EcsVehicleInfo out{};
    if (!g_layout_ok) return out;
    const std::uint32_t ecs = resolve_ecs_id(veh_lo, veh_hi, out);
    if (ecs == 0) return out;
    out.ecs_id = ecs;
    out.is_electric = call_comp(game::ecs::kElectricCheckRva, ecs) != 0;
    const std::uintptr_t trans = call_comp(game::ecs::kTransCompRva, ecs);
    const std::uintptr_t eng = call_comp(game::ecs::kEngineCompRva, ecs);
    const std::uintptr_t ctrl = call_comp(game::ecs::kControlCompRva, ecs);
    if (ptr_ok(trans)) out.gearbox = trans + 0x10;
    if (ptr_ok(eng)) {
        out.engine_comp = eng;
        out.engine = read_mem<std::uintptr_t>(eng, 0xf0);
    }
    if (ptr_ok(ctrl)) out.control = ctrl;
    if (matches(g_base + game::ecs::kAudioCompRva, "\xe9\x4b\x6d\xd6\xff", 5)) {
        const std::uintptr_t owner = call_comp(game::ecs::kAudioCompRva, ecs);
        if (ptr_ok(owner)) out.audio_owner = owner;
    }
    out.valid = ptr_ok(out.gearbox) && ptr_ok(out.engine) && ptr_ok(out.control);
    return out;
}

void ecs_write_pedal(std::uintptr_t control, std::uint64_t action, float value, int duration_ms) {
    if (!g_layout_ok || !ptr_ok(control)) return;
    float pair[2] = {std::clamp(value, 0.0f, 1.0f), 0.0f};
    using WriteFn = std::int64_t(*)(std::uintptr_t, std::uint64_t, const float*, int, int);
    reinterpret_cast<WriteFn>(g_base + game::ecs::kPedalWriteRva)(control, action, pair, 1, duration_ms);
}

bool ecs_set_engine_rpm(const EcsVehicleInfo& info, float rpm) {
    if (!g_layout_ok || !info.valid || info.is_electric || !ptr_ok(info.engine)) return false;
    if (!std::isfinite(rpm) || rpm < 0.0f || rpm > 25000.0f) return false;
    *reinterpret_cast<float*>(info.engine + 0x34) = rpm / 9.5492966f;
    return true;
}

namespace {
// The engine's own data, whose torque the tune changes.
std::uintptr_t engine_data(const EcsVehicleInfo& info) {
    if (!g_layout_ok || !info.valid || !ptr_ok(info.engine) || !ptr_ok(info.gearbox) || !ptr_ok(info.engine_comp) ||
        !readable(reinterpret_cast<const void*>(info.engine_comp), 0x174) || read_mem<std::uintptr_t>(info.engine_comp, 0xf0) != info.engine)
        return 0;
    const auto data = read_mem<std::uintptr_t>(info.engine, 0x10);
    return ptr_ok(data) ? data : 0;
}
}  // namespace

EcsTune ecs_read_tune(const EcsVehicleInfo& info) {
    EcsTune out{};
    const std::uintptr_t data = engine_data(info);
    if (data == 0) return out;
    const auto count = read_mem<std::int32_t>(info.gearbox, game::gearbox::kCount);
    const auto ratios = read_mem<std::uintptr_t>(info.gearbox, game::gearbox::kRatios);
    if (count < 2 || count > 10 || (ratios & 3) != 0 || !readable(reinterpret_cast<const void*>(ratios), 4 * static_cast<std::size_t>(count)))
        return out;
    out.count = static_cast<std::size_t>(count);
    for (std::size_t i = 0; i < out.count; ++i) out.ratios[i] = read_mem<float>(ratios, 4 * i);
    out.torque = read_mem<float>(data, 0x20);
    out.engine_cap = read_mem<float>(info.engine, 0x78);
    out.drive_cap = read_mem<float>(info.engine_comp, 0x170);
    out.in_first = read_mem<std::int32_t>(info.gearbox, game::gearbox::kEngaged) == 0;
    out.valid = true;
    return out;
}

bool ecs_write_tune(const EcsVehicleInfo& info, const EcsTune& tune) {
    const std::uintptr_t data = engine_data(info);
    if (data == 0 || !tune.valid) return false;
    const auto ratios = read_mem<std::uintptr_t>(info.gearbox, game::gearbox::kRatios);
    if (read_mem<std::int32_t>(info.gearbox, game::gearbox::kCount) != static_cast<std::int32_t>(tune.count) || (ratios & 3) != 0 ||
        !readable(reinterpret_cast<const void*>(ratios), 4 * tune.count))
        return false;
    const auto put = [](std::uintptr_t at, float v) {
        if (*reinterpret_cast<float*>(at) != v) *reinterpret_cast<float*>(at) = v;
    };
    for (std::size_t i = 0; i < tune.count; ++i)
        if (std::isfinite(tune.ratios[i])) put(ratios + 4 * i, tune.ratios[i]);
    const auto torque = [&](std::uintptr_t at, float v) {
        if (std::isfinite(v) && v > 1.0f && v < 50000.0f) put(at, v);
    };
    torque(data + 0x20, tune.torque);
    torque(info.engine + 0x78, tune.engine_cap);
    torque(info.engine_comp + 0x170, tune.drive_cap);
    return true;
}

DirectEngineProbe ecs_probe_engine(const EcsVehicleInfo& info) {
    DirectEngineProbe out{};
    if (!g_probe_ok || !info.valid) return out;
    out.outside_c = clean_range(read_mem<float>(g_base, game::ecs::kOutsideTempRva), -90.0f, 80.0f);
    const std::uintptr_t drive = call_comp(game::ecs::kEngineCompRva, info.ecs_id);
    if (!ptr_ok(drive) || read_mem<std::uintptr_t>(drive, 0xf0) != info.engine) return out;
    const int n = read_mem<int>(drive, 0xec);
    if (n <= 0 || n > 16) return out;
    float load = 0.0f;
    float motor = 0.0f;
    bool combustion = false;
    for (int i = 0; i < n; ++i) {
        const std::uintptr_t eng = info.engine + 0x120 * static_cast<std::size_t>(i);
        motor += read_mem<float>(eng, 0x68);
        load += read_mem<float>(eng, 0x44);
        combustion |= read_mem<std::uint8_t>(eng, 0xed) == 0;
    }
    out.coolant_c = clean_range(motor / static_cast<float>(n), -90.0f, 350.0f);
    out.load_pct = std::clamp(load * 100.0f, 0.0f, 100.0f);
    if (combustion) {
        const bool running = (read_mem<std::uint32_t>(drive, 0x10) & 4u) != 0;
        out.voltage = clean_range(
            read_mem<float>(g_base, running ? game::ecs::kVoltageRunRva : game::ecs::kVoltageOffRva), 1.0f, 60.0f);
    }
    out.valid = true;
    return out;
}

TurboProbe ecs_probe_turbo(const EcsVehicleInfo& info) {
    TurboProbe out{};
    if (!g_boost_ok || !info.valid || info.is_electric) return out;
    const std::uintptr_t owner = call_comp(game::ecs::kAudioCompRva, info.ecs_id);
    if (!ptr_ok(owner)) return out;
    const std::uintptr_t vtbl = read_mem<std::uintptr_t>(owner, 0);
    if (!ptr_ok(vtbl)) return out;
    const std::uintptr_t getter = read_mem<std::uintptr_t>(vtbl, 0x160);
    if (getter < g_base + 0x1000 || getter >= g_base + 0x5f41000) return out;
    using GetSetFn = std::uintptr_t(*)(std::uintptr_t);
    const std::uintptr_t set = reinterpret_cast<GetSetFn>(getter)(owner);
    if (!ptr_ok(set)) return out;
    using FindFn = std::uintptr_t(*)(std::uintptr_t, std::uint32_t);
    const std::uintptr_t mod =
        reinterpret_cast<FindFn>(g_base + game::ecs::kAudioVoiceFindRva)(set, game::ecs::kTurboVoiceHash);
    if (!ptr_ok(mod)) return out;
    if (read_mem<std::uintptr_t>(mod, 0x40) != owner) return out;
    // Verify genuine turbo voice vtable (1.0.2.1); rejects placeholder induction slots on NA cars.
    if (read_mem<std::uintptr_t>(mod, 0x00) != g_base + 0x662ef90) return out;
    const float sig = read_mem<float>(mod, 0x68);
    if (std::isfinite(sig) && sig >= -1.0f && sig <= 4.0f) {
        out.fitted = true;
        out.signal = std::clamp(sig, 0.0f, 1.2f);
    }
    return out;
}

bool ecs_trigger_exhaust_pop(std::uint32_t ecs_id, bool native_lift, float intensity) {
    if (!g_audio_ok || !mid_hooks_exhaust_router_ready() || ecs_id == 0) return false;
    const float clamped_i = std::clamp(intensity, 0.1f, 1.0f);
    const std::uintptr_t entity = call_comp(game::ecs::kAudioCompRva, ecs_id);
    if (!ptr_ok(entity)) return false;
    using AudioFn = std::uintptr_t(*)(std::uintptr_t);
    const std::uintptr_t audio = reinterpret_cast<AudioFn>(g_base + 0x7a0c50)(entity);
    if (!ptr_ok(audio)) return false;
    const std::uintptr_t engine = read_mem<std::uintptr_t>(audio, 0x68);
    if (!ptr_ok(engine) || !readable(reinterpret_cast<const void*>(engine + 0x210), 4) ||
        !readable(reinterpret_cast<const void*>(g_base + 0xabbef40), 4) ||
        (native_lift && !executable(reinterpret_cast<const void*>(g_base + 0x544b920))))
        return false;
    alignas(16) unsigned char init[0x3b0] = {};
    using InitFn = void(*)(void*);
    reinterpret_cast<InitFn>(g_base + 0x52b3070)(init);
    // Route strictly to the clean exhaust-only pop pair or native lift rumble clip
    // via the 0x500604c mid-hook so the mechanical drivetrain clunk never plays.
    mid_hooks_arm_exhaust_router(0x7ffffu, native_lift);
    using PlayFn = void(*)(std::uintptr_t, std::uint32_t, void*);
    if (native_lift) {
        using AppendFloatFn = bool(*)(void*, std::uint32_t, float, bool);
        reinterpret_cast<AppendFloatFn>(g_base + 0x544b920)(init, 0xefcd993du, clamped_i, true);
        reinterpret_cast<PlayFn>(g_base + game::ecs::kExhaustEventRva)(engine, game::ecs::kExhaustLiftHash,
                                                                       init);
    } else {
        set_audio_param(init, 0xb8f9d92fu, 0.25f);
        set_audio_param(init, 0xefcd993du, clamped_i);
        set_audio_param(init, 0xe326fbeau, 0.01f);
        set_audio_param(init, 0x37b8b90du, 1.0f);
        set_audio_param(init, 0xdb13ffbfu, 0.0f);
        set_audio_param(init, 0xda8f8d9bu, 1.0f);
        set_audio_param(init, 0x7c46ececu, 0.0f);
        set_audio_param(init, 0x742323d9u, 1.0f);
        set_audio_param(init, 0xbb304615u, 0.1f);
        *reinterpret_cast<unsigned*>(engine + 0x210) = *reinterpret_cast<unsigned*>(g_base + 0xabbef40) - 1000u;
        reinterpret_cast<PlayFn>(g_base + game::ecs::kExhaustEventRva)(engine, game::ecs::kExhaustPopHash,
                                                                       init);
    }
    mid_hooks_disarm_exhaust_router();
    reinterpret_cast<InitFn>(g_base + 0x4de1380)(init + 0x37a);
    return true;
}

}  // namespace mt::plugin
