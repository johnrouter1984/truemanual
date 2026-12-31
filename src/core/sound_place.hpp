// Puts a dry, close-up recording where something is in the game's world, as the camera hears
// it: from its side, weaker and duller with distance, under a bonnet, off the ground and
// the walls around. For the grinding gears, from where the engine is.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

#include "core/grind_sound.hpp"
#include "core/triggers.hpp"

namespace mt {

// Where a sound is from the camera, in metres.
struct SoundPlace {
    float right = 0.0f, front = 5.0f, up = 0.0f;
    float distance() const { return std::sqrt(right * right + front * front + up * up); }
};

// Behind the car, as the usual camera is: for when the game doesn't tell.
inline constexpr SoundPlace kUsualPlace{0.0f, 6.0f, -1.5f};

// `rotation`: the camera's, in radians (x up/down, z heading, 0 = along +y). Nothing when it makes no sense.
inline std::optional<SoundPlace> place_from(const Vec3& camera, const Vec3& rotation, const Vec3& sound) {
    const float x = sound.x - camera.x, y = sound.y - camera.y, z = sound.z - camera.z;
    const float sz = std::sin(rotation.z), cz = std::cos(rotation.z), sx = std::sin(rotation.x), cx = std::cos(rotation.x);
    const float level = -sz * x + cz * y;  // ahead, seen from above
    const SoundPlace p{cz * x + sz * y, cx * level + sx * z, cx * z - sx * level};
    if (!(p.distance() < 60.0f)) return std::nullopt;
    return p;
}

// A 16-bit .wav `w` as heard from there, in stereo. `volume` 0..1. Made while the game waits for it, so it has to be quick.
inline std::vector<std::uint8_t> place_sound(std::span<const std::uint8_t> w, const SoundPlace& p, float volume) {
    const auto s = find_samples(w);
    if (!s) return {};
    // find_samples has seen a whole "fmt " chunk.
    std::uint32_t rate = kGrindRate;
    std::size_t channels = 1;
    for (std::size_t at = 12; at + 24 <= w.size();) {
        const auto word = [&](std::size_t i) { return static_cast<std::uint32_t>(w[i] | w[i + 1] << 8 | w[i + 2] << 16) | static_cast<std::uint32_t>(w[i + 3]) << 24; };
        if (std::memcmp(&w[at], "fmt ", 4) == 0) {
            channels = static_cast<std::size_t>(w[at + 10] | w[at + 11] << 8);
            rate = word(at + 12);
            break;
        }
        at += 8 + word(at + 4) + (word(at + 4) & 1);
    }
    if (channels < 1 || channels > 2 || rate < 8000 || rate > 96000) return {};
    const float hz = static_cast<float>(rate);
    const auto samples = [hz](float ms) { return static_cast<std::size_t>(ms * 0.001f * hz + 0.5f); };

    const std::size_t in = s->bytes / (2 * channels), count = in + samples(320.0f);
    const float away = p.distance();
    const bool inside = away < 2.2f;  // the camera in the car: the firewall is in between
    // Weaker with distance, but as in games less than in the open air.
    const float gain = 1.25f * std::clamp(volume, 0.0f, 1.0f) * std::pow(2.0f / std::max(away, 2.0f), 0.55f) * (inside ? 0.75f : 1.0f);
    const float behind = away > 0.1f ? std::clamp(-p.front / away, 0.0f, 1.0f) : 0.0f;
    const float dull = (inside ? 1700.0f : 3600.0f / (1.0f + away / 14.0f)) * (1.0f - 0.25f * behind);

    // One channel, through metal and air. Silence before it, so an echo may look back past its start.
    const std::size_t before = samples(100.0f);
    std::vector<float> heard(before + count, 0.0f);
    float* const dry = heard.data() + before;
    const float k = 1.0f - std::exp(-2.0f * 3.14159265f * dull / hz), low_cut = std::exp(-2.0f * 3.14159265f * 90.0f / hz);
    float a = 0.0f, b = 0.0f, last = 0.0f, high = 0.0f;
    for (std::size_t i = 0; i < in; ++i) {
        float v = 0.0f;
        for (std::size_t c = 0; c < channels; ++c) {
            const std::size_t at = s->at + 2 * (i * channels + c);
            v += static_cast<float>(static_cast<std::int16_t>(static_cast<std::uint16_t>(w[at] | w[at + 1] << 8)));
        }
        v /= 32768.0f * static_cast<float>(channels);
        a += k * (v - a);
        b += k * (a - b);
        high = low_cut * (high + b - last);
        last = b;
        dry[i] = high;
    }

    // Its side: louder in, and first at, the nearer ear. Close by it is all around.
    const float side = away > 0.1f ? std::clamp(p.right / away, -1.0f, 1.0f) * (inside ? 0.5f : 0.85f) : 0.0f;
    const float turn = (side + 1.0f) * 0.785398f;
    const std::array<float, 2> ear = {std::cos(turn), std::sin(turn)};
    const std::array<std::size_t, 2> late = {samples(0.6f * std::max(side, 0.0f)), samples(0.6f * std::max(-side, 0.0f))};

    // Off the ground at once, then off what is around: other times for each ear, so it has no side.
    struct Echo {
        float ms, gain;
    };
    constexpr std::array<std::array<Echo, 6>, 2> kEchoes = {{{{{3.1f, 0.38f}, {13.7f, 0.17f}, {23.9f, 0.14f}, {37.3f, 0.11f}, {58.1f, 0.08f}, {83.3f, 0.05f}}},
                                                              {{{3.4f, 0.38f}, {11.9f, 0.17f}, {27.1f, 0.14f}, {41.9f, 0.11f}, {53.3f, 0.08f}, {91.7f, 0.05f}}}}};
    const float around = inside ? 0.5f : 0.7f + 0.3f * std::min(away / 10.0f, 1.0f);

    std::vector<std::uint8_t> out(kWavHeader + 4 * count);
    const auto put = [&out](std::size_t at, std::uint32_t v, std::size_t bytes) {
        for (std::size_t n = 0; n < bytes; ++n) out[at + n] = static_cast<std::uint8_t>(v >> (8 * n));
    };
    std::memcpy(&out[0], "RIFF", 4);
    put(4, static_cast<std::uint32_t>(out.size() - 8), 4);
    std::memcpy(&out[8], "WAVEfmt ", 8);
    put(16, 16, 4), put(20, 1, 2), put(22, 2, 2);
    put(24, rate, 4), put(28, 4 * rate, 4), put(32, 4, 2), put(34, 16, 2);
    std::memcpy(&out[36], "data", 4);
    put(40, static_cast<std::uint32_t>(4 * count), 4);

    for (std::size_t c = 0; c < 2; ++c) {
        std::array<const float*, 6> then{};
        for (std::size_t e = 0; e < then.size(); ++e) then[e] = dry - samples(kEchoes[c][e].ms);
        const float* const direct = dry - late[c];
        // What is left of it dies away in a quarter of a second.
        std::vector<float> tail(samples(c == 0 ? 47.3f : 51.1f), 0.0f);
        float soft = 0.0f;
        const float fade = 0.05f * hz;
        for (std::size_t i = 0, turn_at = 0; i < count; ++i) {
            float echoes = kEchoes[c][0].gain * then[0][i] * ear[c] * 1.4f, far_off = 0.0f;
            for (std::size_t e = 1; e < then.size(); ++e) far_off += kEchoes[c][e].gain * then[e][i];
            float& t = tail[turn_at];
            if (++turn_at == tail.size()) turn_at = 0;
            soft += 0.25f * (t - soft);
            t = 0.5f * soft + 0.5f * far_off;
            echoes += far_off + 0.5f * soft;
            float v = gain * (ear[c] * direct[i] + around * echoes);
            if (const float left = static_cast<float>(count - i); left < fade) v *= left / fade;
            // To the nearest, as std::lround, which takes several times as long.
            const double whole = static_cast<double>(32767.0f * std::clamp(v, -1.0f, 1.0f));
            const auto bits = static_cast<std::uint16_t>(static_cast<std::int16_t>(whole + (whole < 0.0 ? -0.5 : 0.5)));
            std::uint8_t* const at = &out[kWavHeader + 4 * i + 2 * c];
            at[0] = static_cast<std::uint8_t>(bits);
            at[1] = static_cast<std::uint8_t>(bits >> 8);
        }
    }
    return out;
}

}  // namespace mt
