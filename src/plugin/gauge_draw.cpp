#include "plugin/gauge_draw.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr float kPi = 3.14159265f;

struct Rgba {
    float r, g, b, a;
    Rgba with(float alpha) const { return {r, g, b, alpha}; }
};
constexpr Rgba kWhite{0.97f, 0.97f, 0.97f, 1.0f};
constexpr Rgba kRed{0.98f, 0.27f, 0.20f, 1.0f};
constexpr Rgba kGreen{0.16f, 0.86f, 0.50f, 1.0f};
constexpr Rgba kYellow{1.0f, 0.86f, 0.10f, 1.0f};
constexpr Rgba kBlack{0.0f, 0.0f, 0.0f, 1.0f};

// Drawing in dial units: (0, 0) is the dial box's top-left, 1 is the dial's
// size, the dial's centre is (0.5, 0.5).
struct Painter {
    const vise_draw_api_v1* d;
    float left, top, unit;

    float x(float u) const { return left + u * unit; }
    float y(float v) const { return top + v * unit; }
    // A point at `radius` from the centre, `deg` clockwise from straight up.
    float px(float deg, float radius) const { return x(0.5f + std::sin(deg * kPi / 180.0f) * radius); }
    float py(float deg, float radius) const { return y(0.5f - std::cos(deg * kPi / 180.0f) * radius); }

    void spoke(float deg, float from, float to, Rgba c, float thickness) const {
        d->draw_line(d->ctx, px(deg, from), py(deg, from), px(deg, to), py(deg, to), c.r, c.g, c.b, c.a,
                     thickness * unit);
    }
    void rect(float u, float v, float w, float h, Rgba c, float rounding) const {
        d->draw_rect(d->ctx, x(u), y(v), w * unit, h * unit, c.r, c.g, c.b, c.a, rounding * unit);
    }
    // A band between two angles, as short lines across its middle radius.
    void band(float radius, float a0, float a1, Rgba c, float thickness) const {
        if (!(a1 > a0)) return;
        const int n = std::max(1, static_cast<int>(std::ceil((a1 - a0) / 7.0f)));
        for (int i = 0; i < n; ++i) {
            const float s0 = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(n);
            const float s1 = a0 + (a1 - a0) * static_cast<float>(i + 1) / static_cast<float>(n);
            d->draw_line(d->ctx, px(s0, radius), py(s0, radius), px(s1, radius), py(s1, radius), c.r, c.g, c.b, c.a,
                         thickness * unit);
        }
    }
    // The width in dial units of text `height` dial units tall (the font's line height).
    float width(std::string_view s, float height) const {
        float w = 0.0f, h = 0.0f;
        d->measure_text(d->ctx, sv(s), 1.0f, &w, &h);
        return h > 0.0f && std::isfinite(h) && std::isfinite(w) ? w / h * height : 0.0f;
    }
    // Text centred on a point. Digits and capitals sit low in a font's line, so
    // the line goes up a little to centre them.
    void text(std::string_view s, float u, float v, float height, Rgba c) const {
        float w = 0.0f, h = 0.0f;
        d->measure_text(d->ctx, sv(s), 1.0f, &w, &h);
        if (!(h > 0.0f) || !std::isfinite(h)) return;
        const float scale = height * unit / h;
        d->draw_text(d->ctx, x(u) - w * scale * 0.5f, y(v - height * 0.54f), sv(s), scale, c.r, c.g, c.b, c.a,
                     VISE_TEXT_ALIGN_LEFT);
    }
    // The same, heavier: drawn twice, a hair apart, over a soft shadow.
    void bold(std::string_view s, float u, float v, float height, Rgba c, bool shadow = true) const {
        const float o = height * 0.012f;
        if (shadow) text(s, u + 0.008f, v + 0.010f, height, kBlack.with(0.45f * c.a));
        text(s, u - o, v, height, c);
        text(s, u + o, v, height, c);
    }
};

}  // namespace

void draw_gauge(const vise_draw_api_v1* d, const GaugeBox& box, const GaugeReading& r) {
    const Painter p{d, box.left, box.top, box.unit};

    // The band: segments of 200 rpm, white up to the revs, faint past them; the
    // red zone red, bright once the revs are in it.
    constexpr float R = 0.455f;      // the band's middle
    constexpr float kBand = 0.056f;  // its thickness
    constexpr float kInner = R - kBand * 0.5f, kOuter = R + kBand * 0.5f;
    constexpr float kGapDeg = 0.75f;  // between segments
    const float share = std::isfinite(r.rpm) ? std::clamp(r.rpm / (static_cast<float>(r.dial.top_k) * 1000.0f), 0.0f, 1.0f)
                                             : 0.0f;
    const float rev_deg = dial_angle_deg(share);

    // A shade behind it all, so white reads on a bright road or sky.
    p.rect(0.0f, 0.0f, 1.0f, 1.0f, kBlack.with(0.22f), 0.5f);

    const int segments = r.dial.top_k * 5;
    const float red_deg = dial_angle_deg(r.dial.red_from);
    for (int i = 0; i < segments; ++i) {
        const float a0 = dial_angle_deg(static_cast<float>(i) / static_cast<float>(segments)) + kGapDeg * 0.5f;
        const float a1 = dial_angle_deg(static_cast<float>(i + 1) / static_cast<float>(segments)) - kGapDeg * 0.5f;
        // Split where the red zone starts and where the revs end.
        const float red_at = std::clamp(red_deg, a0, a1), rev_at = std::clamp(rev_deg, a0, a1);
        p.band(R, a0, std::min(red_at, rev_at), kWhite.with(0.97f), kBand);
        p.band(R, std::min(red_at, rev_at), red_at, kWhite.with(0.24f), kBand);
        p.band(R, red_at, std::max(red_at, rev_at), kRed, kBand);
        p.band(R, std::max(red_at, rev_at), a1, kRed.with(0.42f), kBand);
    }

    // A dark mark and a numeral at each thousand.
    for (int k = 0; k <= r.dial.top_k; ++k) {
        const float deg = dial_angle_deg(static_cast<float>(k) / static_cast<float>(r.dial.top_k));
        p.spoke(deg, kInner - 0.012f, kOuter, kBlack.with(0.85f), 0.012f);
        char digits[4];
        const int n = std::snprintf(digits, sizeof(digits), "%d", k);
        if (n > 0) {
            constexpr float kAt = 0.365f;
            p.text(std::string_view(digits, static_cast<std::size_t>(n)), 0.5f + std::sin(deg * kPi / 180.0f) * kAt,
                   0.5f - std::cos(deg * kPi / 180.0f) * kAt, 0.074f, kWhite.with(0.88f));
        }
    }

    // The needle: a short pointer at the revs, from inside the band to its edge.
    p.spoke(rev_deg, 0.335f, kOuter + 0.008f, kBlack.with(0.35f), 0.030f);
    p.spoke(rev_deg, 0.335f, kInner, kWhite.with(0.9f), 0.010f);
    p.spoke(rev_deg, kInner, kOuter + 0.008f, kWhite, 0.018f);

    // The middle row: the gear in a filled box, then the speed. The speed keeps
    // three places (leading zeros faint), so nothing moves as digits come and go.
    constexpr float kRow = 0.5f;
    constexpr float kGap = 0.030f;
    const int speed = std::isfinite(r.speed) ? std::clamp(static_cast<int>(std::lround(r.speed)), 0, 999) : 0;
    char digits[8];
    std::snprintf(digits, sizeof(digits), "%03d", speed);
    float height = 0.30f;
    float digit = p.width("0", height);
    constexpr float kMostWide = 0.41f;  // three digits, clear of the numerals
    if (digit * 3.0f > kMostWide) {
        height *= kMostWide / (digit * 3.0f);
        digit = kMostWide / 3.0f;
    }
    const float box_h = height * 0.70f;
    const float gear_h = height * 0.66f;
    const float box_w = std::max(box_h * 0.60f, p.width(r.gear, gear_h) + 0.030f);
    float u = 0.5f - (box_w + kGap + digit * 3.0f) * 0.5f;

    const Rgba fill = r.color == GearBoxColor::Manual ? kYellow : r.color == GearBoxColor::Clutch ? kGreen : kWhite;
    p.rect(u + 0.006f, kRow - box_h * 0.5f + 0.008f, box_w, box_h, kBlack.with(0.40f), 0.014f);
    p.rect(u, kRow - box_h * 0.5f, box_w, box_h, fill, 0.014f);
    p.bold(r.gear, u + box_w * 0.5f, kRow, gear_h, kBlack.with(0.92f), false);
    u += box_w + kGap;

    const int first = speed >= 100 ? 0 : speed >= 10 ? 1 : 2;
    for (int i = 0; i < 3; ++i) {
        const std::string_view one(digits + i, 1);
        const float at = u + digit * (static_cast<float>(i) + 0.5f);
        if (i < first) p.text(one, at, kRow, height, kWhite.with(0.20f));
        else p.bold(one, at, kRow, height, kWhite);
    }

    // The unit, above the row.
    p.text(r.units, 0.5f, 0.325f, 0.072f, kWhite.with(0.88f));
}

}  // namespace mt::plugin
