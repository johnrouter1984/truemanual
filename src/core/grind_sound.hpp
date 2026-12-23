// The noise of a gear forced in without the clutch, made here so no sound file is needed:
// gear teeth hitting each other, faster the faster the engine turns, ringing like metal,
// and a clunk as the gear is thrown out again. A whole .wav file in memory.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mt {

inline constexpr std::uint32_t kGrindRate = 44100;
inline constexpr float kGrindSec = 0.55f;
inline constexpr std::size_t kWavHeader = 44;

// `volume` 0..1; `revs`: the engine speed as a share of its limiter.
inline std::vector<std::uint8_t> grind_wav(float volume, float revs) {
    constexpr float kPi = 3.14159265f, kRate = static_cast<float>(kGrindRate);
    const auto count = static_cast<std::size_t>(kGrindSec * kRate);
    volume = volume > 0.0f ? std::min(volume, 1.0f) : 0.0f;
    revs = revs > 0.0f ? std::min(revs, 1.0f) : 0.0f;

    std::uint32_t seed = 0x2545F491u;
    const auto noise = [&seed] {  // -1..1
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        return static_cast<float>(seed) / 2147483648.0f - 1.0f;
    };
    // What rings: the gears and the case around them (Hz, how fast it dies away, how loud).
    struct Ring {
        float hz, fade, gain, y1 = 0.0f, y2 = 0.0f;
        float step(float in) {
            const float r = std::exp(-fade / static_cast<float>(kGrindRate));
            const float w = 2.0f * 3.14159265f * hz / static_cast<float>(kGrindRate);
            const float y = in * std::sin(w) + 2.0f * r * std::cos(w) * y1 - r * r * y2;
            y2 = y1, y1 = y;
            return y * gain;
        }
    };
    std::array<Ring, 5> rings{{{420, 150, 0.30f}, {980, 170, 0.60f}, {1850, 210, 0.85f}, {2900, 260, 0.80f}, {4700, 380, 0.45f}}};
    Ring clunk{110, 38, 1.0f}, clank{640, 60, 0.35f};

    std::vector<float> out(count);
    const float teeth = 75.0f + 130.0f * revs;  // hits a second
    float next = 0.0f, burst = 0.0f, hit = 0.0f, loudest = 0.0f;
    const float grind_end = kGrindSec - 0.17f;
    for (std::size_t i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / kRate;
        // In hard, then slowing down as the teeth lose; every hit a little early or late.
        const float level = t < grind_end ? std::min(t / 0.012f, 1.0f) * (0.75f + 0.25f * std::sin(2.0f * kPi * 17.0f * t)) : 0.0f;
        if (t >= next && t < grind_end) {
            hit = 0.75f + 0.25f * noise();
            burst = 1.0f;
            next = t + (1.0f + 0.22f * noise()) / (teeth * (1.0f - 0.25f * t / grind_end));
        }
        burst *= std::exp(-420.0f / kRate);
        const float strike = level * hit * burst * noise();
        float v = 0.5f * strike;
        for (Ring& r : rings) v += r.step(strike);
        const bool thrown_out = i == static_cast<std::size_t>(grind_end * kRate);
        v *= 0.22f;
        v += clunk.step(thrown_out ? 0.8f : 0.0f) + clank.step(thrown_out ? 0.8f : 0.0f);
        v = std::tanh(1.6f * v) * std::min(1.0f, (kGrindSec - t) / 0.05f);
        out[i] = v;
        loudest = std::max(loudest, std::fabs(v));
    }

    std::vector<std::uint8_t> wav(kWavHeader + 2 * count);
    const auto put = [&wav](std::size_t at, std::uint32_t v, std::size_t bytes) {
        for (std::size_t b = 0; b < bytes; ++b) wav[at + b] = static_cast<std::uint8_t>(v >> (8 * b));
    };
    std::memcpy(&wav[0], "RIFF", 4);
    put(4, static_cast<std::uint32_t>(wav.size() - 8), 4);
    std::memcpy(&wav[8], "WAVEfmt ", 8);
    put(16, 16, 4), put(20, 1, 2), put(22, 1, 2);  // PCM, one channel
    put(24, kGrindRate, 4), put(28, 2 * kGrindRate, 4), put(32, 2, 2), put(34, 16, 2);
    std::memcpy(&wav[36], "data", 4);
    put(40, static_cast<std::uint32_t>(2 * count), 4);
    const float scale = loudest > 0.0f ? 0.95f * 32767.0f * volume / loudest : 0.0f;
    for (std::size_t i = 0; i < count; ++i)
        put(kWavHeader + 2 * i, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(out[i] * scale))), 2);
    return wav;
}

}  // namespace mt
