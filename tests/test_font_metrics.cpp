#include <doctest/doctest.h>

#include <string>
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
    has(*speed, "0123456789");
    has(*unit, "01mphkm/h");  // 0 and 1: what the text is measured by
    // The digits of the speed are all as wide, so it doesn't twitch as they change.
    for (char c = '1'; c <= '9'; ++c)
        CHECK(speed->glyphs[static_cast<unsigned char>(c)].advance == speed->glyphs['0'].advance);
}
