#include "core/font_metrics.hpp"

#include <cstddef>
#include <cstdint>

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

}  // namespace

std::optional<FontMetrics> read_font_metrics(std::string_view file) {
    const Reader r{file};
    const std::size_t head = r.table("head"), hhea = r.table("hhea"), hmtx = r.table("hmtx"), cmap = r.table("cmap"),
                      loca = r.table("loca"), glyf = r.table("glyf");
    if (r.bad || !head || !hhea || !hmtx || !cmap || !loca || !glyf) return std::nullopt;

    const float ascent = static_cast<float>(r.i16(hhea + 4)), descent = static_cast<float>(r.i16(hhea + 6));
    const float line = ascent - descent;
    const std::uint32_t metrics = r.u16(hhea + 34);
    const bool long_loca = r.u16(head + 50) != 0;

    std::size_t map = 0;
    const std::uint32_t maps = r.u16(cmap + 2);
    for (std::uint32_t i = 0; i < maps && !r.bad; ++i) {
        const std::size_t rec = cmap + 4 + std::size_t{i} * 8;
        const std::uint32_t platform = r.u16(rec), encoding = r.u16(rec + 2);
        const std::size_t at = cmap + r.u32(rec + 4);
        if ((platform == 0 || (platform == 3 && encoding == 1)) && r.u16(at) == 4) map = at;
    }
    if (r.bad || map == 0 || metrics == 0 || !(line > 0.0f)) return std::nullopt;

    FontMetrics out;
    for (std::uint32_t c = 33; c < 127; ++c) {
        const std::uint32_t g = glyph_index(r, map, c);
        if (r.bad) return std::nullopt;
        if (g == 0) continue;
        const std::size_t from = long_loca ? r.u32(loca + std::size_t{g} * 4) : std::size_t{r.u16(loca + std::size_t{g} * 2)} * 2;
        const std::size_t to =
            long_loca ? r.u32(loca + std::size_t{g} * 4 + 4) : std::size_t{r.u16(loca + std::size_t{g} * 2 + 2)} * 2;
        if (to <= from) continue;  // no outline
        const std::size_t at = glyf + from;
        GlyphInk& ink = out.glyphs[c];
        ink.advance = static_cast<float>(r.u16(hmtx + std::size_t{g < metrics ? g : metrics - 1} * 4)) / line;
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

}  // namespace mt
