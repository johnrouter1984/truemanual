#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/font_metrics.hpp"
#include "core/hud.hpp"
#include "plugin/gauge_fonts.hpp"

using namespace mt;

namespace {

void p16(std::string& s, int v) {
    s += static_cast<char>((v >> 8) & 0xff);
    s += static_cast<char>(v & 0xff);
}
void p32(std::string& s, std::size_t v) {
    p16(s, static_cast<int>(v >> 16));
    p16(s, static_cast<int>(v & 0xffff));
}

// A font with one glyph, '0': ascent 800, descent -200, advance 600, ink (50, 0) to (550, 700).
std::string tiny_font() {
    std::string head(54, '\0'), hhea(36, '\0'), hmtx, cmap, loca, glyf;
    hhea[4] = 800 >> 8, hhea[5] = static_cast<char>(800 & 0xff);
    hhea[6] = static_cast<char>(0xff), hhea[7] = static_cast<char>(-200 & 0xff);
    hhea[35] = 2;
    for (int v : {500, 0, 600, 50}) p16(hmtx, v);
    for (int v : {0, 1, 3, 1}) p16(cmap, v);
    p32(cmap, 12);
    // Format 4, two segments: '0' alone, then the closing 0xffff.
    for (int v : {4, 32, 0, 4, 0, 0, 0, int{'0'}, 0xffff, 0, int{'0'}, 0xffff, 1 - '0', 1, 0, 0}) p16(cmap, v);
    for (int v : {0, 0, 5}) p16(loca, v);
    for (int v : {1, 50, 0, 550, 700}) p16(glyf, v);
    const std::vector<std::pair<std::string, std::string>> tables = {{"cmap", cmap}, {"glyf", glyf}, {"head", head},
                                                                     {"hhea", hhea}, {"hmtx", hmtx}, {"loca", loca}};
    std::string f, body;
    p32(f, 0x00010000);
    for (int v : {static_cast<int>(tables.size()), 0, 0, 0}) p16(f, v);
    const std::size_t start = 12 + tables.size() * 16;
    for (const auto& [tag, data] : tables) {
        f += tag;
        p32(f, 0);
        p32(f, start + body.size());
        p32(f, data.size());
        body += data;
    }
    return f + body;
}

}  // namespace

TEST_CASE("a font's ink, as shares of the line height") {
    const auto m = read_font_metrics(tiny_font());
    REQUIRE(m.has_value());
    const GlyphInk& z = m->glyphs['0'];
    CHECK(z.known);
    CHECK(z.advance == doctest::Approx(0.6f));
    CHECK(z.left == doctest::Approx(0.05f));
    CHECK(z.right == doctest::Approx(0.55f));
    CHECK(z.top == doctest::Approx(0.1f));
    CHECK(z.bottom == doctest::Approx(0.8f));
    CHECK_FALSE(m->glyphs['1'].known);
}

TEST_CASE("a cut-off or foreign file is refused, never read past its end") {
    const std::string f = tiny_font();
    for (std::size_t n = 0; n < f.size(); ++n) CHECK_FALSE(read_font_metrics(std::string_view(f).substr(0, n)));
    CHECK_FALSE(read_font_metrics("OTTO not a TrueType font at all, but long enough to look at"));
}

TEST_CASE("the gauge's own fonts have every character it shows") {
    const auto read = [](const unsigned char* data, std::size_t size) {
        return read_font_metrics(std::string_view(reinterpret_cast<const char*>(data), size));
    };
    const auto has = [](const FontMetrics& m, std::string_view s) {
        for (const char c : s) {
            CAPTURE(c);
            CHECK(m.glyphs[static_cast<unsigned char>(c)].known);
        }
    };
    const auto gear = read(plugin::kGearFont, sizeof(plugin::kGearFont));
    const auto speed = read(plugin::kSpeedFont, sizeof(plugin::kSpeedFont));
    const auto unit = read(plugin::kUnitFont, sizeof(plugin::kUnitFont));
    REQUIRE(gear.has_value());
    REQUIRE(speed.has_value());
    REQUIRE(unit.has_value());
    for (int g = -2; g <= 21; ++g) has(*gear, gear_label(g));
    has(*gear, "D");  // an electric car's
    has(*speed, "0123456789");
    has(*unit, "01mphkm/h");  // 0 and 1: what the text is measured by
    // The digits of the speed are all as wide, so it doesn't twitch as they change.
    for (char c = '1'; c <= '9'; ++c)
        CHECK(speed->glyphs[static_cast<unsigned char>(c)].advance == speed->glyphs['0'].advance);
}

TEST_CASE("a glyph's picture covers what its outline does") {
    const auto text = [](const auto& a) { return std::string_view(reinterpret_cast<const char*>(a), sizeof(a)); };
    const auto area = [](const std::vector<GlyphPart>& parts) {
        double sum = 0;
        for (const GlyphPart& p : parts) sum += static_cast<double>(p.w * p.h) * static_cast<double>(p.alpha);
        return sum;
    };
    for (const std::string_view file : {text(plugin::kGearFont), text(plugin::kSpeedFont), text(plugin::kUnitFont)}) {
        const auto m = read_font_metrics(file);
        REQUIRE(m.has_value());
        for (int c = 33; c < 127; ++c) {
            const GlyphInk& ink = m->glyphs[static_cast<std::size_t>(c)];
            const auto parts = draw_glyph(file, static_cast<char>(c), 170.0f);
            CAPTURE(c);
            CHECK(parts.empty() == !ink.known);
            if (parts.empty()) continue;
            CHECK(parts.size() < 700);
            int left = 9999, right = -9999, top = 9999, bottom = -9999;
            std::vector<int> seen(static_cast<std::size_t>(300 * 300), 0);
            for (const GlyphPart& p : parts) {
                left = std::min(left, p.x), right = std::max(right, p.x + p.w);
                top = std::min(top, p.y), bottom = std::max(bottom, p.y + p.h);
                CHECK((p.alpha > 0.0f && p.alpha <= 1.0f));
                for (int y = p.y; y < p.y + p.h; ++y)
                    for (int x = p.x; x < p.x + p.w; ++x) ++seen[static_cast<std::size_t>((y + 50) * 300 + x + 50)];
            }
            CHECK(*std::max_element(seen.begin(), seen.end()) == 1);  // no pixel twice
            CHECK(std::abs(static_cast<float>(left) - ink.left * 170.0f) <= 1.1f);
            CHECK(std::abs(static_cast<float>(right) - ink.right * 170.0f) <= 1.1f);
            CHECK(std::abs(static_cast<float>(top) - ink.top * 170.0f) <= 1.1f);
            CHECK(std::abs(static_cast<float>(bottom) - ink.bottom * 170.0f) <= 1.1f);
            // Twice as big: four times the area.
            CHECK(area(draw_glyph(file, static_cast<char>(c), 340.0f)) == doctest::Approx(4.0 * area(parts)).epsilon(0.02));
        }
        for (std::size_t n = 0; n < file.size(); ++n) (void)draw_glyph(file.substr(0, n), '8', 40.0f);
        CHECK(draw_glyph(file, '8', 0.0f).empty());
        CHECK(draw_glyph(file, '8', std::numeric_limits<float>::quiet_NaN()).empty());
    }
    // One with an outline that names points it doesn't have.
    CHECK(draw_glyph(tiny_font(), '0', 40.0f).empty());
}
