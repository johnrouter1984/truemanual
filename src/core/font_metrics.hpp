// Where a TrueType font's glyphs really have ink, read from the file itself:
// VISE's text drawing only tells a line's height and advance widths, which is
// not enough to space and centre big digits by what the eye sees.
#pragma once

#include <array>
#include <optional>
#include <string_view>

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

}  // namespace mt
