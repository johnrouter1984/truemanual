#include "plugin/gauge_draw.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>
#include <vector>

#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr float kPi = 3.14159265f;

struct Rgba {
    float r, g, b, a;
    Rgba with(float alpha) const { return {r, g, b, alpha}; }
};
constexpr Rgba kWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr Rgba kRed{0.93f, 0.16f, 0.16f, 1.0f};
constexpr Rgba kAmber{1.0f, 0.70f, 0.20f, 1.0f};
constexpr Rgba kBlue{0.36f, 0.82f, 1.0f, 1.0f};
constexpr Rgba kGreen{0.16f, 0.86f, 0.50f, 1.0f};
constexpr Rgba kShade{0.0f, 0.0f, 0.0f, 0.35f};  // behind it all, so white reads on a bright road

// The layout, in dial units: (0, 0) is the box's top-left, 1 the dial's width,
// the dial's centre (0.5, 0.5).
constexpr float kBand = 0.0346f;                // the line's thickness
constexpr float kRadius = 0.5f - kBand * 0.5f;  // its middle
constexpr float kGearAt = 0.3355f, kGearBase = 0.6545f, kGearLine = 0.6670f;
constexpr float kGearWide = 0.37f;  // at most: "10" is drawn smaller
constexpr float kSpeedBase = 0.6015f, kSpeedLine = 0.2475f;
constexpr float kUnitAt = 0.6853f, kUnitBase = 0.4292f, kUnitLine = 0.1080f;
// The speed's middle: right under the unit, moved over for a third digit.
constexpr float kSpeedAt = kUnitAt, kSpeedAtWide = 0.7256f;

struct Painter {
    const vise_draw_api_v1* d;
    const ViseUiBridge* bridge;
    float left, top, unit;

    float x(float u) const { return left + u * unit; }
    float y(float v) const { return top + v * unit; }
    // A point at `radius` from the centre, `deg` clockwise from straight up.
    float px(float deg, float radius) const { return x(0.5f + std::sin(deg * kPi / 180.0f) * radius); }
    float py(float deg, float radius) const { return y(0.5f - std::cos(deg * kPi / 180.0f) * radius); }

    // The line between two angles, as short straight ones, each running `over`
    // degrees into the next so no seam shows (0 for see-through colours).
    void arc(float a0, float a1, Rgba c, float thickness, float over) const {
        if (!(a1 > a0)) return;
        const int n = std::max(1, static_cast<int>(std::ceil((a1 - a0) / 2.0f)));
        for (int i = 0; i < n; ++i) {
            const float s0 = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(n);
            const float s1 = std::min(a1, a0 + (a1 - a0) * static_cast<float>(i + 1) / static_cast<float>(n) + over);
            d->draw_line(d->ctx, px(s0, kRadius), py(s0, kRadius), px(s1, kRadius), py(s1, kRadius), c.r, c.g, c.b, c.a,
                         thickness);
        }
    }
    // A thin mark across the line.
    void tick(float deg, Rgba c, float thickness) const {
        const float from = kRadius - kBand * 0.5f, to = kRadius + kBand * 0.5f;
        const float across = std::sin(deg * kPi / 180.0f), up = std::cos(deg * kPi / 180.0f);
        d->draw_line(d->ctx, x(0.5f + across * from), y(0.5f - up * from), x(0.5f + across * to), y(0.5f - up * to), c.r, c.g, c.b, c.a,
                     thickness);
    }
};

// The pictures of glyphs the gauge draws itself (overlay thread only).
const std::vector<GlyphPart>& glyph_parts(std::string_view file, char c, float line_px) {
    static std::map<std::tuple<const char*, char, int>, std::vector<GlyphPart>> made;
    const int px = static_cast<int>(std::lround(std::clamp(line_px, 1.0f, 1024.0f)));
    const auto key = std::make_tuple(file.data(), c, px);
    if (const auto it = made.find(key); it != made.end()) return it->second;
    if (made.size() >= 128) made.clear();  // the gauge's size was changed many times
    return made[key] = draw_glyph(file, c, static_cast<float>(px));
}

// One of the fonts, in use for as long as this lives.
class Pen {
public:
    Pen(const Painter& p, const GaugeFont& f) : p_(p) {
        pushed_ = p.bridge != nullptr && f.id != 0 && p.bridge->push_font(p.bridge->ctx, f.id) != 0;
        if (!pushed_ && f.metrics != nullptr) file_ = f.file;
        metrics_ = pushed_ || !file_.empty() ? f.metrics : nullptr;
        if (!file_.empty()) {
            font_line_ = 1.0f;  // not VISE's font: nothing to ask
            return;
        }
        float w = 0.0f;
        p.d->measure_text(p.d->ctx, sv("0"), 1.0f, &w, &font_line_);
        if (!(font_line_ > 0.0f) || !std::isfinite(font_line_)) font_line_ = 0.0f;
    }
    ~Pen() {
        if (pushed_) p_.bridge->pop_font(p_.bridge->ctx);
    }
    Pen(const Pen&) = delete;
    Pen& operator=(const Pen&) = delete;

    // The advance width of `s` with lines `line` tall (dial units both).
    float width(std::string_view s, float line) const {
        float w = 0.0f;
        for (const char c : s) w += ink(c).advance * line;
        return w;
    }
    // From where `s` starts to the middle of what is seen of it.
    float ink_middle(std::string_view s, float line) const {
        if (s.empty()) return 0.0f;
        const float to = width(s.substr(0, s.size() - 1), line) + ink(s.back()).right * line;
        return (ink(s.front()).left * line + to) * 0.5f;
    }
    // `s` from `u`, standing on `v`. The overlay puts text on whole pixels,
    // rounding down: rounded to the nearest here.
    void text(std::string_view s, float u, float v, float line, Rgba c) const {
        if (font_line_ == 0.0f || s.empty()) return;
        const float px = line * p_.unit, scale = px / font_line_;
        const float tx = std::round(p_.x(u)) + 0.01f;
        const float ty = std::round(p_.y(v) - ink('1').bottom * px) + 0.01f;
        const float o = std::max(1.0f, std::round(0.006f * p_.unit));
        if (!file_.empty()) {
            own_text(s, tx + o, ty + o, px, {kShade.r, kShade.g, kShade.b, kShade.a * c.a});
            own_text(s, tx, ty, px, c);
            return;
        }
        p_.d->draw_text(p_.d->ctx, tx + o, ty + o, sv(s), scale, kShade.r, kShade.g, kShade.b, kShade.a * c.a,
                        VISE_TEXT_ALIGN_LEFT);
        p_.d->draw_text(p_.d->ctx, tx, ty, sv(s), scale, c.r, c.g, c.b, c.a, VISE_TEXT_ALIGN_LEFT);
    }

private:
    void own_text(std::string_view s, float x, float y, float px, Rgba c) const {
        x = std::floor(x), y = std::floor(y);
        for (const char ch : s) {
            const float at = std::round(x);
            for (const GlyphPart& g : glyph_parts(file_, ch, px))
                p_.d->draw_rect(p_.d->ctx, at + static_cast<float>(g.x), y + static_cast<float>(g.y), static_cast<float>(g.w),
                                static_cast<float>(g.h), c.r, c.g, c.b, c.a * g.alpha, 0.0f);
            x += ink(ch).advance * px;
        }
    }
    // A glyph's ink; without the font's own numbers, a guess from its advance.
    GlyphInk ink(char c) const {
        const auto i = static_cast<unsigned char>(c);
        if (metrics_ != nullptr && i < metrics_->glyphs.size() && metrics_->glyphs[i].known) return metrics_->glyphs[i];
        float w = 0.0f, h = 0.0f;
        p_.d->measure_text(p_.d->ctx, sv(std::string_view(&c, 1)), 1.0f, &w, &h);
        const float advance = h > 0.0f && std::isfinite(h) && std::isfinite(w) ? w / h : 0.5f;
        return {advance, advance * 0.08f, advance * 0.92f, 0.18f, 0.82f, true};
    }

    const Painter& p_;
    const FontMetrics* metrics_ = nullptr;
    std::string_view file_{};  // not empty: drawn by own_text
    float font_line_ = 0.0f;
    bool pushed_ = false;
};

}  // namespace

GaugeFontSizes gauge_font_sizes(float unit) {
    const auto px = [&](float line) { return std::clamp(std::round(line * unit), 6.0f, 128.0f); };  // VISE's limits
    return {px(kGearLine), px(kSpeedLine), px(kUnitLine)};
}

void draw_gauge(const vise_draw_api_v1* d, const GaugeBox& box, const GaugeReading& r, const GaugeFonts& fonts,
                GaugeMotion& motion, float dt) {
    const Painter p{d, fonts.bridge, box.left, box.top, box.unit};

    // The line: solid up to the revs, red where they are in the red zone; past
    // them thin marks, red in the red zone.
    const float share =
        std::isfinite(r.rpm) ? std::clamp(r.rpm / (static_cast<float>(r.dial.top_k) * 1000.0f), 0.0f, 1.0f) : 0.0f;
    const float start = dial_angle_deg(0.0f), end = dial_angle_deg(1.0f);
    const float rev = dial_angle_deg(share), red = dial_angle_deg(r.dial.red_from);
    const float thick = kBand * p.unit;
    if (r.show_dial) {
        p.arc(start, rev, kShade, thick + 2.0f, 0.0f);
        p.arc(start, std::min(rev, red), kWhite, thick, 0.5f);
        p.arc(red, rev, kRed, thick, 0.5f);

        // Marks a degree apart, or 2.5 px on a small gauge, where they would run together.
        const float wanted = std::max(1.0f, 2.5f / (kRadius * p.unit) * 180.0f / kPi);
        const int marks = std::max(1, static_cast<int>((end - start) / wanted));
        const float step = (end - start) / static_cast<float>(marks);
        const float mark = std::max(1.0f, step * 0.5f * kPi / 180.0f * kRadius * p.unit);
        for (int i = 0; i <= marks; ++i) {
            const float deg = start + step * static_cast<float>(i);
            if (deg < rev + step * 0.5f) continue;
            p.tick(deg, deg >= red ? Rgba{0.78f, 0.34f, 0.35f, 0.55f} : kWhite.with(0.32f), mark);
        }
    }

    // The gear, big. Dimmed in the game's automatic, blue with PRND (amber in S), green while the clutch is in, red as a shift fails.
    {
        const Pen pen(p, fonts.gear);
        float line = kGearLine;
        if (const float w = pen.width(r.gear, line); w > kGearWide) line *= kGearWide / w;
        const Rgba c = r.color == GearColor::Clutch      ? kGreen
                       : r.color == GearColor::Failed    ? kRed
                       : r.color == GearColor::Sport     ? kAmber
                       : r.color == GearColor::Selector  ? kBlue
                       : r.color == GearColor::Automatic ? kWhite.with(0.55f)
                                                         : kWhite;
        // A smaller "10" keeps its middle where the others have theirs.
        const float base = kGearBase - (kGearLine - line) * 0.303f;
        pen.text(r.gear, kGearAt - pen.ink_middle(r.gear, line), base, line, c);
    }

    if (!r.show_speed) return;

    // The unit, over the speed.
    {
        const Pen pen(p, fonts.unit);
        pen.text(r.units, kUnitAt - pen.ink_middle(r.units, kUnitLine), kUnitBase, kUnitLine, kWhite.with(0.92f));
    }

    // The speed: all digits are as wide, so it only moves when one comes or goes,
    // and then it glides over.
    const int speed = std::isfinite(r.speed) ? std::clamp(static_cast<int>(std::lround(r.speed)), 0, 999) : 0;
    char digits[8];
    const int n = std::snprintf(digits, sizeof(digits), "%d", speed);
    if (n <= 0) return;
    const std::string_view number(digits, static_cast<std::size_t>(n));
    const Pen pen(p, fonts.speed);
    const float w = pen.width(std::string_view("000").substr(0, number.size()), kSpeedLine);
    motion.speed_end =
        ease_toward(motion.speed_end, (number.size() > 2 ? kSpeedAtWide : kSpeedAt) + w * 0.5f, dt, 10.0f);
    pen.text(number, motion.speed_end - w, kSpeedBase, kSpeedLine, kWhite);
}

}  // namespace mt::plugin
