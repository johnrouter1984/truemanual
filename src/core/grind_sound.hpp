// The noise of a gear forced in without the clutch, made here so no sound file is needed:
// a rough buzz of teeth that slip past each other, in a pattern that comes round with every
// turn of the gear, faster the faster the engine turns. A whole .wav file in memory.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace mt {

inline constexpr std::uint32_t kGrindRate = 44100;
inline constexpr std::size_t kWavHeader = 44;

// How a gear fails to go in. Light: a short crunch, at low revs or against the clutch.
// Reverse: forced in while the car still rolls.
enum class GrindKind : std::uint8_t { Light, Normal, Hard, Reverse };
inline constexpr std::size_t kGrindKinds = 4;

// `revs`: the engine speed as a share of its limiter; `clutch`: pressed, so only the box refuses;
// `again`: another try right after one that failed, harder.
inline GrindKind grind_kind(bool into_reverse, bool clutch, float revs, bool again) {
    if (into_reverse) return GrindKind::Reverse;
    if (clutch) return GrindKind::Light;
    const int hard = (revs > 0.65f ? 2 : revs > 0.25f ? 1 : 0) + (again ? 1 : 0);
    return static_cast<GrindKind>(std::min(hard, 2));
}

// How long the made-up one grinds before it stops (s), never quite the same.
inline float grind_seconds(GrindKind k, std::uint32_t random) {
    constexpr float kFor[kGrindKinds] = {0.18f, 0.45f, 0.75f, 1.10f};
    return kFor[static_cast<std::size_t>(k)] * (0.85f + 0.30f * static_cast<float>(random % 1000u) / 1000.0f);
}

// One of `count` recordings, not the one just played.
inline std::size_t pick_other(std::size_t last, std::size_t count, std::uint32_t random) {
    if (count < 2) return 0;
    if (last >= count) return random % count;
    return (last + 1 + random % (count - 1)) % count;
}

struct Samples {
    std::size_t at = 0, bytes = 0;
};
// Where a .wav file has its samples; nothing if it isn't whole 16-bit PCM.
inline std::optional<Samples> find_samples(const std::vector<std::uint8_t>& w) {
    const auto word = [&w](std::size_t at, std::size_t bytes) {
        std::uint32_t v = 0;
        for (std::size_t b = 0; b < bytes; ++b) v |= static_cast<std::uint32_t>(w[at + b]) << (8 * b);
        return v;
    };
    if (w.size() < kWavHeader || std::memcmp(&w[0], "RIFF", 4) != 0 || std::memcmp(&w[8], "WAVE", 4) != 0) return std::nullopt;
    bool pcm16 = false;
    for (std::size_t at = 12; at + 8 <= w.size();) {
        const std::size_t size = word(at + 4, 4);
        if (size > w.size() - at - 8) return std::nullopt;
        if (std::memcmp(&w[at], "fmt ", 4) == 0 && size >= 16) pcm16 = word(at + 8, 2) == 1 && word(at + 22, 2) == 16;
        if (std::memcmp(&w[at], "data", 4) == 0) {
            if (!pcm16 || size < 2) return std::nullopt;
            return Samples{at + 8, size & ~std::size_t{1}};
        }
        at += 8 + size + (size & 1);
    }
    return std::nullopt;
}

// Turns such a file down, 0..1.
inline void set_volume(std::vector<std::uint8_t>& w, float volume) {
    const auto s = find_samples(w);
    if (!s) return;
    volume = volume > 0.0f ? std::min(volume, 1.0f) : 0.0f;
    for (std::size_t at = s->at; at < s->at + s->bytes; at += 2) {
        const auto v = static_cast<std::int16_t>(static_cast<std::uint16_t>(w[at] | w[at + 1] << 8));
        const auto q = static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(static_cast<float>(v) * volume)));
        w[at] = static_cast<std::uint8_t>(q);
        w[at + 1] = static_cast<std::uint8_t>(q >> 8);
    }
}

// `volume` 0..1; `revs`: the engine speed as a share of its limiter; `grinds`: for how many
// seconds; `seed`: another one makes another noise.
inline std::vector<std::uint8_t> grind_wav(float volume, float revs, float grinds = 0.5f, std::uint32_t seed = 0x2545F491u) {
    constexpr float kPi = 3.14159265f, kRate = static_cast<float>(kGrindRate);
    grinds = std::clamp(grinds, 0.05f, 3.0f);
    const float seconds = grinds + 0.20f;
    const auto count = static_cast<std::size_t>(seconds * kRate);
    volume = volume > 0.0f ? std::min(volume, 1.0f) : 0.0f;
    revs = revs > 0.0f ? std::min(revs, 1.0f) : 0.0f;

    if (seed == 0) seed = 1;
    const auto noise = [&seed] {  // -1..1
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        return static_cast<float>(seed) / 2147483648.0f - 1.0f;
    };
    // How loud the gears and their case make each third of an octave, from 125 Hz up.
    constexpr std::array<float, 18> kLoud = {0.016f, 0.013f, 0.037f, 0.028f, 0.023f, 0.101f, 0.668f, 0.109f, 0.435f,
                                             0.980f, 0.662f, 1.000f, 0.108f, 0.202f, 0.010f, 0.010f, 0.001f, 0.002f};
    struct Band {
        float a = 0, b1 = 0, b2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        float step(float x) {
            const float y = a * (x - x2) - b1 * y1 - b2 * y2;
            x2 = x1, x1 = x, y2 = y1, y1 = y;
            return y;
        }
    };
    std::array<Band, kLoud.size()> bands;
    for (std::size_t i = 0; i < bands.size(); ++i) {
        const float w = 2.0f * kPi * 125.0f * std::exp2(static_cast<float>(i) / 3.0f) / kRate;
        const float alpha = std::sin(w) / (2.0f * 4.3f);
        bands[i].a = kLoud[i] * alpha / (1.0f + alpha);
        bands[i].b1 = -2.0f * std::cos(w) / (1.0f + alpha);
        bands[i].b2 = (1.0f - alpha) / (1.0f + alpha);
    }

    // Iron and oil: little above 4 kHz.
    struct Low {
        float b0 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        float step(float x) {
            const float y = b0 * (x + 2.0f * x1 + x2) - a1 * y1 - a2 * y2;
            x2 = x1, x1 = x, y2 = y1, y1 = y;
            return y;
        }
    };
    std::array<Low, 2> dull;
    for (std::size_t i = 0; i < dull.size(); ++i) {
        const float w = 2.0f * kPi * 3900.0f / kRate, alpha = std::sin(w) / (i == 0 ? 1.08f : 2.6f);
        dull[i].b0 = 0.5f * (1.0f - std::cos(w)) / (1.0f + alpha);
        dull[i].a1 = -2.0f * std::cos(w) / (1.0f + alpha);
        dull[i].a2 = (1.0f - alpha) / (1.0f + alpha);
    }

    // The teeth of one turn hit in the same uneven pattern every turn; the scraping between is new each time.
    std::array<float, 1024> turn{};
    for (float& v : turn) v = noise();
    const float turns = 40.0f + 32.0f * revs;  // a second
    std::vector<float> out(count);
    float at = 0.0f, pace = 1.0f, bite = 1.0f, loudest = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / kRate;
        at += turns * pace / kRate;
        if (at >= 1.0f) {
            at -= 1.0f;
            pace = 1.0f + 0.02f * noise();
            bite = 1.0f + 0.15f * noise();
        }
        const float place = at * static_cast<float>(turn.size() - 1);
        const auto k = static_cast<std::size_t>(place);
        const float part = place - static_cast<float>(k);
        const float teeth = turn[k] + (turn[std::min(k + 1, turn.size() - 1)] - turn[k]) * part;
        // In within two turns; out at once, but for what still rings in the case.
        const float after = std::max(0.0f, t - grinds);
        const float level = std::min(1.0f, t / 0.03f) * (0.82f * std::exp(-after / 0.014f) + 0.18f * std::exp(-after / 0.10f));
        const float in = level * bite * (1.0f + 0.30f * std::cos(2.0f * kPi * at)) * (1.0f * teeth + 0.55f * noise());
        float v = 0.0f;
        for (Band& b : bands) v += b.step(in);
        for (Low& l : dull) v = l.step(v);
        v *= std::min(1.0f, (seconds - t) / 0.04f);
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
