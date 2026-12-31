#include "plugin/grind_sound.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <span>
#include <vector>

#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {
using Wav = std::vector<std::uint8_t>;
constexpr std::array<const wchar_t*, kGrindKinds> kNames = {L"light", L"normal", L"hard", L"reverse"};
constexpr std::size_t kMostBytes = 4 * 1024 * 1024, kMostFiles = 64;

// The built-in ones stay where they are in this .asi: Windows reads them from it when they are first played.
std::array<std::vector<std::span<const std::uint8_t>>, kGrindKinds> g_recorded;
std::vector<Wav> g_from_files;  // those in the folder, which g_recorded points into
std::array<std::size_t, kGrindKinds> g_last{};
// Two in turn: the last one may still be playing from its memory.
std::array<Wav, 2> g_wavs;
std::size_t g_next = 0;
std::uint32_t g_seed = 0;
bool g_played = false;

// The recordings of one kind built into this .asi: LIGHT1, LIGHT2, ...
std::size_t load_built_in(std::size_t k) {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&load_built_in), &self))
        return 0;
    for (std::size_t n = 1; n <= kMostFiles; ++n) {
        const std::wstring name = kNames[k] + std::to_wstring(n);  // resource names have no case
        const HRSRC at = FindResourceW(self, name.c_str(), MAKEINTRESOURCEW(10));  // RT_RCDATA
        if (at == nullptr) break;
        const HGLOBAL loaded = LoadResource(self, at);
        const auto* bytes = loaded != nullptr ? static_cast<const std::uint8_t*>(LockResource(loaded)) : nullptr;
        if (bytes == nullptr) break;
        if (const std::span wav(bytes, SizeofResource(self, at)); find_samples(wav)) g_recorded[k].push_back(wav);
    }
    return g_recorded[k].size();
}
}  // namespace

void load_grinds(const std::wstring& folder) {
    namespace fs = std::filesystem;
    for (auto& r : g_recorded) r.clear();
    g_from_files.clear();
    std::error_code ec;
    std::size_t files = 0;
    for (fs::directory_iterator it(fs::path(folder), ec), end; !ec && it != end && files < kMostFiles; it.increment(ec)) {
        std::wstring name = it->path().filename().wstring();
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (!name.ends_with(L".wav")) continue;
        std::error_code size_error;
        if (const auto size = it->file_size(size_error); size_error || size > kMostBytes) continue;
        for (std::size_t k = 0; k < kNames.size(); ++k) {
            if (!name.starts_with(kNames[k])) continue;
            const auto text = read_text_file(it->path().wstring());
            Wav wav = text ? Wav(text->begin(), text->end()) : Wav{};
            if (find_samples(wav)) {
                g_recorded[k].push_back(g_from_files.emplace_back(std::move(wav)));  // its bytes don't move
                ++files;
            } else {
                MT_WARN("sounds: %ls isn't a 16-bit PCM .wav; left out", name.c_str());
            }
        }
    }
    std::size_t built_in = 0;
    for (std::size_t k = 0; k < kNames.size(); ++k)
        if (g_recorded[k].empty()) built_in += load_built_in(k);
    MT_INFO("sounds: %u recordings of grinding gears in the folder, %u built in%s", static_cast<unsigned>(files),
            static_cast<unsigned>(built_in), files + built_in == 0 ? ": the mod makes the noise" : "");
}

void play_grind(GrindKind kind, float volume, float revs, const SoundPlace& from) {
    if (!(volume > 0.0f)) return;
    const auto k = static_cast<std::size_t>(kind);
    g_seed = g_seed * 1664525u + static_cast<std::uint32_t>(now_ms()) + 1013904223u;
    auto& wav = g_wavs[g_next];
    g_next = 1 - g_next;
    if (const auto& all = g_recorded[k]; !all.empty()) {
        g_last[k] = pick_other(g_last[k], all.size(), g_seed >> 8);
        wav = place_sound(all[g_last[k]], from, volume);
    } else {
        wav = place_sound(grind_wav(0.7f, revs, grind_seconds(kind, g_seed), g_seed), from, volume);
    }
    if (wav.empty()) return;
    g_played = true;
    if (PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT)) return;
    static bool said = false;
    if (!said) MT_WARN("Windows wouldn't play the grinding noise");
    said = true;
}

void stop_grind() {
    if (g_played) PlaySoundW(nullptr, nullptr, 0);
    g_played = false;
}

}  // namespace mt::plugin
