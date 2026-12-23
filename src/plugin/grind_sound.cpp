#include "plugin/grind_sound.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/grind_sound.hpp"
#include "plugin/host_log.hpp"

namespace mt::plugin {
namespace {
// Two in turn: the last one may still be playing from its memory.
std::array<std::vector<std::uint8_t>, 2> g_wavs;
std::size_t g_next = 0;
bool g_played = false;
}  // namespace

void play_grind(float volume, float revs) {
    if (!(volume > 0.0f)) return;
    auto& wav = g_wavs[g_next];
    g_next = 1 - g_next;
    wav = grind_wav(volume, revs);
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
