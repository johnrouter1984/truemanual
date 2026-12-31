#include "core/font_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace mt {
namespace {

// Big-endian reads; anything outside the file reads 0 and marks the reader bad.
struct Reader {
    std::string_view f;
    mutable bool bad = false;

    std::uint32_t u8(std::size_t at) const {
        if (at >= f.size()) {
            bad = true;
            return 0;
        }
        return static_cast<unsigned char>(f[at]);
    }
    std::uint32_t u16(std::size_t at) const { return (u8(at) << 8) | u8(at + 1); }
    std::int32_t i16(std::size_t at) const { return static_cast<std::int16_t>(u16(at)); }
    std::uint32_t u32(std::size_t at) const { return (u16(at) << 16) | u16(at + 2); }

    // A table's offset, 0 when the font has none.
    std::size_t table(std::string_view tag) const {
        const std::uint32_t n = u16(4);
        for (std::uint32_t i = 0; i < n && !bad; ++i) {
            const std::size_t rec = 12 + std::size_t{i} * 16;
            if (rec + 16 <= f.size() && f.substr(rec, 4) == tag) return u32(rec + 8);
        }
        return 0;
    }
};

// A character's glyph from a format 4 map at `at`; 0 for none.
std::uint32_t glyph_index(const Reader& r, std::size_t at, std::uint32_t c) {
    const std::uint32_t segments2 = r.u16(at + 6);  // twice the segment count
    const std::size_t ends = at + 14, starts = ends + segments2 + 2;
    const std::size_t deltas = starts + segments2, offsets = deltas + segments2;
    for (std::uint32_t s = 0; s < segments2 && !r.bad; s += 2) {
        if (c > r.u16(ends + s)) continue;
        const std::uint32_t start = r.u16(starts + s);
        if (c < start) return 0;
        const std::uint32_t delta = r.u16(deltas + s), offset = r.u16(offsets + s);
        if (offset == 0) return (c + delta) & 0xffff;
        const std::uint32_t g = r.u16(offsets + s + offset + std::size_t{2} * (c - start));
        return g == 0 ? 0 : (g + delta) & 0xffff;
    }
    return 0;
}

// What both of the below need of a font.
struct Font {
    Reader r;
    std::size_t hmtx = 0, loca = 0, glyf = 0, map = 0;
    float ascent = 0.0f, line = 0.0f;
    std::uint32_t metrics = 0;
    bool long_loca = false;

    // Where a glyph's outline is; {0, 0} without one.
    std::pair<std::size_t, std::size_t> outline(std::uint32_t g) const {
        const std::size_t from = long_loca ? r.u32(loca + std::size_t{g} * 4) : std::size_t{r.u16(loca + std::size_t{g} * 2)} * 2;
        const std::size_t to =
            long_loca ? r.u32(loca + std::size_t{g} * 4 + 4) : std::size_t{r.u16(loca + std::size_t{g} * 2 + 2)} * 2;
        if (to <= from) return {0, 0};
        return {glyf + from, glyf + to};
    }
};

std::optional<Font> open_font(std::string_view file) {
    Font f{Reader{file}};
    const Reader& r = f.r;
    const std::size_t head = r.table("head"), hhea = r.table("hhea"), cmap = r.table("cmap");
    f.hmtx = r.table("hmtx"), f.loca = r.table("loca"), f.glyf = r.table("glyf");
    if (r.bad || !head || !hhea || !f.hmtx || !cmap || !f.loca || !f.glyf) return std::nullopt;

    f.ascent = static_cast<float>(r.i16(hhea + 4));
    f.line = f.ascent - static_cast<float>(r.i16(hhea + 6));
    f.metrics = r.u16(hhea + 34);
    f.long_loca = r.u16(head + 50) != 0;

    const std::uint32_t maps = r.u16(cmap + 2);
    for (std::uint32_t i = 0; i < maps && !r.bad; ++i) {
        const std::size_t rec = cmap + 4 + std::size_t{i} * 8;
        const std::uint32_t platform = r.u16(rec), encoding = r.u16(rec + 2);
        const std::size_t at = cmap + r.u32(rec + 4);
        if ((platform == 0 || (platform == 3 && encoding == 1)) && r.u16(at) == 4) f.map = at;
    }
    if (r.bad || f.map == 0 || f.metrics == 0 || !(f.line > 0.0f)) return std::nullopt;
    return f;
}

struct Point {
    float x, y;
};

// How much of each pixel an outline covers: every edge adds its share to the pixels it
// crosses, and a sum along each row then fills what is inside.
class Coverage {
public:
    Coverage(int w, int h) : w_(w), h_(h), sums_(static_cast<std::size_t>(w + 2) * static_cast<std::size_t>(h), 0.0f) {}

    void edge(Point a, Point b) {
        if (a.y == b.y) return;
        const float dir = a.y < b.y ? 1.0f : -1.0f;
        if (dir < 0.0f) std::swap(a, b);
        const float slope = (b.x - a.x) / (b.y - a.y);
        for (int y = std::max(0, static_cast<int>(a.y)); y < h_ && static_cast<float>(y) < b.y; ++y) {
            const float y0 = std::max(a.y, static_cast<float>(y)), y1 = std::min(b.y, static_cast<float>(y + 1));
            if (!(y1 > y0)) continue;
            const float top = a.x + (y0 - a.y) * slope, bottom = a.x + (y1 - a.y) * slope;
            const float x0 = std::clamp(std::min(top, bottom), 0.0f, static_cast<float>(w_));
            const float x1 = std::clamp(std::max(top, bottom), 0.0f, static_cast<float>(w_));
            const float all = (y1 - y0) * dir;
            // What lies right of the edge, pixel by pixel; each is told the difference to the one before.
            float before = 0.0f;
            const int first = static_cast<int>(x0);
            for (int x = first; x <= static_cast<int>(x1); ++x) {
                const float right = static_cast<float>(x + 1);
                float covered;
                if (x1 - x0 < 1e-4f) {
                    covered = right - x0;
                } else {
                    const float l = std::max(x0, static_cast<float>(x)), m = std::min(x1, right);
                    covered = (m - l) / (x1 - x0) * (right - (l + m) * 0.5f) + (l - x0) / (x1 - x0);
                }
                covered = std::clamp(covered, 0.0f, 1.0f);
                at(x, y) += all * (covered - before);
                before = covered;
            }
            at(static_cast<int>(x1) + 1, y) += all * (1.0f - before);
        }
    }
    // A quadratic curve, in straight pieces.
    void curve(Point a, Point c, Point b) {
        const float bend = std::abs(a.x - 2.0f * c.x + b.x) + std::abs(a.y - 2.0f * c.y + b.y);
        const int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(bend * 2.0f))), 1, 24);
        Point from = a;
        for (int i = 1; i <= n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n), u = 1.0f - t;
            const Point to = i == n ? b : Point{u * u * a.x + 2.0f * u * t * c.x + t * t * b.x, u * u * a.y + 2.0f * u * t * c.y + t * t * b.y};
            edge(from, to);
            from = to;
        }
    }
    // As few rectangles as rows allow, `left` and `top` the picture's own place.
    std::vector<GlyphPart> parts(int left, int top) const {
        std::vector<GlyphPart> out;
        std::vector<std::size_t> above, here;
        for (int y = 0; y < h_; ++y) {
            here.clear();
            float sum = 0.0f;
            int run = 0, level = 0;
            for (int x = 0; x <= w_; ++x) {
                if (x < w_) sum += sums_[index(x, y)];
                const int now = x < w_ ? static_cast<int>(std::lround(std::min(std::abs(sum), 1.0f) * kLevels)) : 0;
                if (now == level) continue;
                if (level > 0) {
                    const GlyphPart part{left + run, top + y, x - run, 1, static_cast<float>(level) / kLevels};
                    const auto same = std::find_if(above.begin(), above.end(), [&](std::size_t i) {
                        return out[i].x == part.x && out[i].w == part.w && out[i].alpha == part.alpha;
                    });
                    if (same != above.end()) {
                        ++out[*same].h;
                        here.push_back(*same);
                    } else {
                        here.push_back(out.size());
                        out.push_back(part);
                    }
                }
                run = x;
                level = now;
            }
            above.swap(here);
        }
        return out;
    }

private:
    static constexpr float kLevels = 24.0f;
    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w_ + 2) + static_cast<std::size_t>(x); }
    float& at(int x, int y) { return sums_[index(std::min(x, w_ + 1), y)]; }

    int w_, h_;
    std::vector<float> sums_;
};

}  // namespace

std::optional<FontMetrics> read_font_metrics(std::string_view file) {
    const auto font = open_font(file);
    if (!font) return std::nullopt;
    const Reader& r = font->r;
    const float line = font->line, ascent = font->ascent;

    FontMetrics out;
    for (std::uint32_t c = 33; c < 127; ++c) {
        const std::uint32_t g = glyph_index(r, font->map, c);
        if (r.bad) return std::nullopt;
        if (g == 0) continue;
        const std::size_t at = font->outline(g).first;
        if (r.bad) return std::nullopt;
        if (at == 0) continue;
        GlyphInk& ink = out.glyphs[c];
        ink.advance = static_cast<float>(r.u16(font->hmtx + std::size_t{g < font->metrics ? g : font->metrics - 1} * 4)) / line;
        ink.left = static_cast<float>(r.i16(at + 2)) / line;
        ink.right = static_cast<float>(r.i16(at + 6)) / line;
        ink.bottom = (ascent - static_cast<float>(r.i16(at + 4))) / line;
        ink.top = (ascent - static_cast<float>(r.i16(at + 8))) / line;
        if (r.bad) return std::nullopt;
        ink.known = ink.right > ink.left && ink.bottom > ink.top;
    }
    if (!out.glyphs['0'].known) return std::nullopt;
    return out;
}

std::vector<GlyphPart> draw_glyph(std::string_view file, char c, float line) {
    const auto font = open_font(file);
    if (!font || !(line >= 1.0f && line <= 1024.0f)) return {};
    const Reader& r = font->r;
    const std::uint32_t g = glyph_index(r, font->map, static_cast<unsigned char>(c));
    if (r.bad || g == 0) return {};
    const auto [from, to] = font->outline(g);
    if (r.bad || from == 0) return {};
    const std::int32_t contours = r.i16(from);
    if (contours <= 0 || contours > 64) return {};

    const std::size_t ends = from + 10;
    const std::size_t points = std::size_t{r.u16(ends + std::size_t{static_cast<std::uint32_t>(contours) - 1} * 2)} + 1;
    if (r.bad || points > to - from) return {};
    std::size_t at = ends + static_cast<std::size_t>(contours) * 2;
    at += 2 + std::size_t{r.u16(at)};
    std::vector<std::uint8_t> flags;
    while (flags.size() < points && !r.bad) {
        const auto flag = static_cast<std::uint8_t>(r.u8(at++));
        std::uint32_t times = 1;
        if (flag & 8) times += r.u8(at++);
        for (; times > 0 && flags.size() < points; --times) flags.push_back(flag);
    }
    if (r.bad) return {};
    // x and y are stored alike: a byte with its sign in the flag, two bytes, or "as before".
    const auto axis = [&](std::uint8_t byte, std::uint8_t same) {
        std::vector<float> v(points);
        std::int32_t now = 0;
        for (std::size_t i = 0; i < points && !r.bad; ++i) {
            if (flags[i] & byte) {
                const auto d = static_cast<std::int32_t>(r.u8(at++));
                now += flags[i] & same ? d : -d;
            } else if (!(flags[i] & same)) {
                now += r.i16(at);
                at += 2;
            }
            v[i] = static_cast<float>(now);
        }
        return v;
    };
    const std::vector<float> xs = axis(2, 16), ys = axis(4, 32);
    if (r.bad) return {};

    const float scale = line / font->line;
    const auto [x_min, x_max] = std::minmax_element(xs.begin(), xs.end());
    const auto [y_min, y_max] = std::minmax_element(ys.begin(), ys.end());
    const float left = std::floor(*x_min * scale), top = std::floor((font->ascent - *y_max) * scale);
    const float w = std::ceil(*x_max * scale) - left, h = std::ceil((font->ascent - *y_min) * scale) - top;
    if (!(w >= 1.0f && w <= 2048.0f && h >= 1.0f && h <= 2048.0f)) return {};
    Coverage cover(static_cast<int>(w), static_cast<int>(h));

    std::size_t first = 0;
    for (std::int32_t k = 0; k < contours; ++k) {
        const std::size_t end = std::size_t{r.u16(ends + static_cast<std::size_t>(k) * 2)} + 1;
        if (end <= first || end > points) return {};
        const std::size_t n = end - first;
        const auto point = [&](std::size_t i) {
            const std::size_t p = first + i % n;
            return Point{xs[p] * scale - left, (font->ascent - ys[p]) * scale - top};
        };
        const auto on = [&](std::size_t i) { return (flags[first + i % n] & 1) != 0; };
        const auto middle = [](Point a, Point b) { return Point{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}; };
        // From a point on the line; between two that only bend it, one is halfway.
        std::size_t start = 0;
        while (start < n && !on(start)) ++start;
        const bool none = start == n;
        if (none) start = 0;
        Point pen = none ? middle(point(n - 1), point(0)) : point(start);
        const Point begin = pen;
        for (std::size_t i = none ? 0 : 1; i < (none ? n : n + 1); ++i) {
            const Point p = point(start + i);
            if (on(start + i)) {
                cover.edge(pen, p);
                pen = p;
                continue;
            }
            const bool last = i + 1 >= (none ? n : n + 1);
            const Point next = last ? begin : point(start + i + 1);
            const Point to_ = !last && on(start + i + 1) ? next : last ? begin : middle(p, next);
            cover.curve(pen, p, to_);
            pen = to_;
            if (!last && on(start + i + 1)) ++i;
        }
        first = end;
    }
    return cover.parts(static_cast<int>(left), static_cast<int>(top));
}

}  // namespace mt
