// Where a TrueType font's glyphs really have ink, read from the file itself:
// VISE's text drawing only tells a line's height and advance widths, which is
// not enough to space and centre big digits by what the eye sees.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace mt {

// One glyph as shares of the line height: x from its origin, y down from the line's top.
struct GlyphInk {
    float advance = 0.0f;
    float left = 0.0f, right = 0.0f;
    float top = 0.0f, bottom = 0.0f;
    bool known = false;
};

struct FontMetrics {
    std::array<GlyphInk, 128> glyphs{};  // ASCII
};

// Reads a .ttf's bytes. nullopt for anything not understood (a damaged file,
// no TrueType outlines or no Unicode character map); never reads outside `file`.
std::optional<FontMetrics> read_font_metrics(std::string_view file);

// A piece of a glyph's picture: a rectangle of pixels, from its origin and its line's top.
struct GlyphPart {
    int x = 0, y = 0, w = 0, h = 0;
    float alpha = 0.0f;
};

// `c` drawn with lines `line` pixels tall, for where VISE can't load a font but can fill rectangles.
// Empty for a glyph without an outline, one made of others, or a damaged file.
std::vector<GlyphPart> draw_glyph(std::string_view file, char c, float line);

}  // namespace mt
