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
    const FontMetrics* font;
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
    // A glyph's ink; without the font's own numbers, a guess from its advance.
    GlyphInk ink(char c) const {
        const auto i = static_cast<unsigned char>(c);
        if (font != nullptr && i < font->glyphs.size() && font->glyphs[i].known) return font->glyphs[i];
        float w = 0.0f, h = 0.0f;
        d->measure_text(d->ctx, sv(std::string_view(&c, 1)), 1.0f, &w, &h);
        const float advance = h > 0.0f && std::isfinite(h) && std::isfinite(w) ? w / h : 0.5f;
        return {advance, advance * 0.08f, advance * 0.92f, 0.18f, 0.82f, true};
    }
    // The line height that makes a digit `tall` dial units tall.
    float line_for(float tall) const {
        const GlyphInk z = ink('0');
        return tall / (z.bottom - z.top);
    }
    // The width of the ink of `s`, its glyphs' ink `gap` apart (dial units).
    float width(std::string_view s, float tall, float gap) const {
        const float line = line_for(tall);
        float w = 0.0f;
        for (const char c : s) {
            const GlyphInk g = ink(c);
            w += (g.right - g.left) * line;
        }
        return w + gap * static_cast<float>(s.empty() ? 0 : s.size() - 1);
    }
    // Bold is the text drawn twice, this far apart: whole pixels, in dial units.
    float heavier(float tall) const { return std::max(1.0f, std::round(line_for(tall) * unit * 0.012f)) / unit; }
    // Text by its ink: digits `tall` units tall, glyphs' ink `gap` apart, the
    // first one's ink starting at `u`, a digit's ink centred on `v`. The overlay
    // puts text on whole pixels, rounding down: rounded to the nearest here, each
    // glyph from where the last one really ended, so gaps stay even.
    void text(std::string_view s, float u, float v, float tall, float gap, Rgba c) const {
        const float line = line_for(tall) * unit;
        float w = 0.0f, h = 0.0f;
        d->measure_text(d->ctx, sv("0"), 1.0f, &w, &h);
        if (!(h > 0.0f) || !std::isfinite(h)) return;
        const GlyphInk z = ink('0');
        const float ty = std::round(y(v) - (z.top + z.bottom) * 0.5f * line) + 0.01f;
        float at = x(u);
        for (const char& ch : s) {
            const GlyphInk g = ink(ch);
            const float tx = std::round(at - g.left * line) + 0.01f;
            const vise_str_view_t one = sv(std::string_view(&ch, 1));
            d->draw_text(d->ctx, tx, ty, one, line / h, c.r, c.g, c.b, c.a, VISE_TEXT_ALIGN_LEFT);
            at = tx + g.right * line + gap * unit;
        }
    }
    // Bold text whose ink ends at `right_px` (pixels), its baseline at `base_px`:
    // each place stays where it is as digits come in on the left.
    void bold_ending_at(std::string_view s, float right_px, float base_px, float tall, float gap, Rgba c) const {
        const float line = line_for(tall) * unit, twice = heavier(tall) * unit;
        const float scale = scale_for(line);
        const float ty = std::round(base_px - ink('1').bottom * line) + 0.01f;
        float end = right_px;
        for (std::size_t i = s.size(); i-- > 0;) {
            const GlyphInk g = ink(s[i]);
            const float tx = std::round(end - twice - g.right * line) + 0.01f;
            glyph_twice(s[i], tx, ty, scale, twice, c);
            end = tx + g.left * line - gap * unit;
        }
    }
    // Bold text with its own ink (not the font's line) in the middle of a box in pixels.
    void bold_in_box(std::string_view s, float bx, float by, float bw, float bh, float tall, float gap, Rgba c) const {
        const float line = line_for(tall) * unit, twice = heavier(tall) * unit;
        const float scale = scale_for(line);
        float top = 1.0f, bottom = 0.0f;
        for (const char ch : s) {
            top = std::min(top, ink(ch).top);
            bottom = std::max(bottom, ink(ch).bottom);
        }
        const float ty = std::round(by + bh * 0.5f - (top + bottom) * 0.5f * line) + 0.01f;
        const float wide = width(s, tall, gap) * unit + twice * static_cast<float>(s.size());
        float at = bx + (bw - wide) * 0.5f;
        for (const char ch : s) {
            const GlyphInk g = ink(ch);
            const float tx = std::round(at - g.left * line) + 0.01f;
            glyph_twice(ch, tx, ty, scale, twice, c);
            at = tx + g.right * line + twice + gap * unit;
        }
    }
    float scale_for(float line_px) const {
        float w = 0.0f, h = 0.0f;
        d->measure_text(d->ctx, sv("0"), 1.0f, &w, &h);
        return h > 0.0f && std::isfinite(h) ? line_px / h : 1.0f;
    }
    void glyph_twice(char ch, float tx, float ty, float scale, float apart, Rgba c) const {
        for (const float dx : {0.0f, apart})
            d->draw_text(d->ctx, tx + dx, ty, sv(std::string_view(&ch, 1)), scale, c.r, c.g, c.b, c.a,
                         VISE_TEXT_ALIGN_LEFT);
    }
    void centred(std::string_view s, float u, float v, float tall, float gap, Rgba c) const {
        text(s, u - width(s, tall, gap) * 0.5f, v, tall, gap, c);
    }
};

}  // namespace

void draw_gauge(const vise_draw_api_v1* d, const GaugeBox& box, const GaugeReading& r) {
    const Painter p{d, r.font, box.left, box.top, box.unit};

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
            p.centred(std::string_view(digits, static_cast<std::size_t>(n)), 0.5f + std::sin(deg * kPi / 180.0f) * kAt,
                      0.5f - std::cos(deg * kPi / 180.0f) * kAt, 0.046f, 0.008f, kWhite.with(0.88f));
        }
    }

    // The needle: a short pointer at the revs, from inside the band to its edge.
    p.spoke(rev_deg, 0.335f, kOuter + 0.008f, kBlack.with(0.35f), 0.030f);
    p.spoke(rev_deg, 0.335f, kInner, kWhite.with(0.9f), 0.010f);
    p.spoke(rev_deg, kInner, kOuter + 0.008f, kWhite, 0.018f);

    // The middle row: the gear in a filled box, then room for three digits of
    // speed, both fixed. The speed ends at the right, so a third digit comes in on
    // the left without moving anything. The box is a little smaller than the
    // digits and stands on their line, so it sits lower.
    constexpr float kGap = 0.055f;      // box to the first of three digits
    constexpr float kMostWide = 0.58f;  // the row, clear of the numerals
    constexpr float kDigitGap = 0.10f;  // between digits, share of their height
    constexpr float kBoxTall = 0.84f;   // the box, share of the digits' height
    constexpr float kGearTall = 0.70f;  // the gear, share of the box's height
    const auto slot_width = [&](float t) { return p.width("000", t, t * kDigitGap) + 3.0f * p.heavier(t); };
    const auto box_width = [&](float t) { return t * kBoxTall * 0.70f; };
    float tall = 0.235f;
    if (const float w = box_width(tall) + slot_width(tall); w > kMostWide - kGap) tall *= (kMostWide - kGap) / w;

    // On whole pixels, so the box's edges are sharp and its margins even.
    const float box_w = std::round(box_width(tall) * p.unit), box_h = std::round(tall * kBoxTall * p.unit);
    const float slot = slot_width(tall) * p.unit, gap = kGap * p.unit;
    const float left = std::round(p.x(0.5f) - (box_w + gap + slot) * 0.5f);
    const float right = std::round(left + box_w + gap + slot);
    const float base = std::round(p.y(0.5f + tall * 0.5f));

    const Rgba fill = r.color == GearBoxColor::Manual ? kYellow : r.color == GearBoxColor::Clutch ? kGreen : kWhite;
    d->draw_rect(d->ctx, left, base - box_h, box_w, box_h, fill.r, fill.g, fill.b, fill.a, 0.010f * p.unit);
    // Two-digit gears are drawn smaller, to keep the same margins at the sides.
    float gear_tall = tall * kBoxTall * kGearTall;
    const float room = box_w / p.unit * 0.80f;
    if (const float w = p.width(r.gear, gear_tall, gear_tall * 0.08f) +
                        p.heavier(gear_tall) * static_cast<float>(r.gear.size());
        w > room)
        gear_tall *= room / w;
    p.bold_in_box(r.gear, left, base - box_h, box_w, box_h, gear_tall, gear_tall * 0.08f, kBlack.with(0.95f));

    const int speed = std::isfinite(r.speed) ? std::clamp(static_cast<int>(std::lround(r.speed)), 0, 999) : 0;
    char digits[8];
    const int n = std::snprintf(digits, sizeof(digits), "%d", speed);
    if (n > 0) {
        const std::string_view number(digits, static_cast<std::size_t>(n));
        const float o = std::max(1.0f, std::round(0.007f * p.unit));
        p.bold_ending_at(number, right + o, base + o, tall, tall * kDigitGap, kBlack.with(0.30f));
        p.bold_ending_at(number, right, base, tall, tall * kDigitGap, kWhite);
    }

    // The unit, above the row.
    p.centred(r.units, 0.5f, 0.325f, 0.046f, 0.010f, kWhite.with(0.88f));
}

}  // namespace mt::plugin
