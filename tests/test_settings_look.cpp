#include <doctest/doctest.h>

#include <vector>

#include "core/config.hpp"
#include "core/settings_look.hpp"

using namespace mt;
using namespace mt::look;

namespace {
// Four headings and 16 rows, as the page has.
std::vector<Item> list() {
    std::vector<Item> v;
    for (std::size_t i = 0; i < 16; ++i) {
        if (i == 0 || i == 3 || i == 9 || i == 12) v.push_back({"HEAD"});
        v.push_back({{}, i});
    }
    return v;
}
}  // namespace

TEST_CASE("settings page: the chosen row always shows whole, up and down") {
    const auto items = list();
    std::size_t first = 0;
    const auto shows = [&](std::size_t row) {
        first = first_shown(items, first, row);
        for (std::size_t i = first; i < end_shown(items, first); ++i)
            if (items[i].heading.empty() && items[i].row == row) return true;
        return false;
    };
    for (std::size_t r = 0; r < 16; ++r) CHECK(shows(r));
    CHECK(end_shown(items, first) == items.size());
    for (std::size_t r = 16; r-- > 0;) CHECK(shows(r));
    CHECK(first == 0);  // with the first heading back
    CHECK(shows(15));   // and round the end
}

TEST_CASE("settings page: it scales with the screen's height, and by the width on 4:3") {
    CHECK(scale(1920, 1080) == doctest::Approx(1080.0f / 1041.0f));
    CHECK(scale(3440, 1440) == doctest::Approx(1440.0f / 1041.0f));
    CHECK(scale(1280, 800) * kDetailX < 1280.0f - 200.0f);
    CHECK(scale(1024, 768) * (kDetailX + 379.0f) < 1024.0f);
}

TEST_CASE("defaults: engine wear and idle creep on, stalling off") {
    const Config c;
    CHECK(c.engine_damage);
    CHECK(c.idle_creep);
    CHECK_FALSE(c.stall_engine);
    CHECK(c.shift_throttle_cut);
    CHECK(c.warn_outdated_vise);
}
