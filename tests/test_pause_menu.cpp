#include <doctest/doctest.h>

#include "core/pause_menu_logic.hpp"

using namespace mt;

namespace {
void at(PauseMenuState& st, PauseRow row) { st.selected = static_cast<std::size_t>(row); }
std::string label(const PauseMenuState& st, PauseRow row) { return st.value_label(static_cast<std::size_t>(row), true); }
}  // namespace

TEST_CASE("pause menu: every row has a name and does something") {
    for (std::size_t i = 0; i < kPauseRowCount; ++i) {
        CAPTURE(i);
        CHECK_FALSE(pause_row_meta(static_cast<PauseRow>(i)).label.empty());
        PauseMenuState st;
        st.open_with(Config{});
        st.selected = i;
        st.apply({static_cast<PauseRow>(i) == PauseRow::ResetDefaults ? PauseActionKind::Accept : PauseActionKind::Right});
        CHECK(st.dirty);
    }
}

TEST_CASE("pause menu: sliders step, stop at their ends and can be off") {
    PauseMenuState st;
    st.open_with(Config{});
    at(st, PauseRow::OverRevLimit);
    CHECK(label(st, PauseRow::OverRevLimit) == "1.15x");
    st.apply({PauseActionKind::Left});
    CHECK(label(st, PauseRow::OverRevLimit) == "1.10x");
    for (int i = 0; i < 9; ++i) st.apply({PauseActionKind::Left, true});
    CHECK(label(st, PauseRow::OverRevLimit) == "Off");
    CHECK(st.values.over_rev_limit == 0.0f);
    st.apply({PauseActionKind::Right});
    CHECK(label(st, PauseRow::OverRevLimit) == "1.00x");
    st.set_slider_fraction(static_cast<std::size_t>(PauseRow::HudSize), 1.0f);
    CHECK(st.values.hud_size == doctest::Approx(400.0f));
}

TEST_CASE("pause menu: reset keeps start in manual, the unit and what has no row") {
    Config c;
    c.start_manual = true;
    c.speed_unit = SpeedUnit::Mph;
    c.stall_engine = true;
    c.shift_up = button::kB;
    c.shift_down = button::kX;
    c.hud_x = 40.0f;
    PauseMenuState st;
    st.open_with(c);
    at(st, PauseRow::ResetDefaults);
    st.apply({PauseActionKind::Accept});
    Config out = c;
    st.apply_to(out);
    CHECK(out.start_manual);
    CHECK(out.speed_unit == SpeedUnit::Mph);
    CHECK_FALSE(out.stall_engine);
    CHECK(out.shift_up == button::kB);
    CHECK(out.hud_x == doctest::Approx(40.0f));
}

TEST_CASE("pause menu: the ini keeps its comments and only what changed is written") {
    const std::string ini =
        "; mine\r\n[ManualTransmission]\r\nkey_up = [\r\nspeed_unit = mph ; miles\r\nhud_size = 150\r\nover_rev_limit = 1.17\r\n";
    PauseMenuState st;
    st.open_with(parse_config(ini).config);
    CHECK(update_ini_from_pause_state(ini, st) == ini);
    st.values.speed_unit = SpeedUnit::Kmh;
    st.values.stall_engine = true;
    CHECK(update_ini_from_pause_state(ini, st) ==
          "; mine\r\n[ManualTransmission]\r\nkey_up = [\r\nspeed_unit = kmh ; miles\r\nhud_size = 150\r\n"
          "over_rev_limit = 1.17\r\nstall_engine = true\r\n");
    st.values.over_rev_limit = 0.0f;
    const auto back = parse_config(update_ini_from_pause_state(ini, st));
    CHECK(back.warnings.empty());
    CHECK(back.config.over_rev_limit == 0.0f);
    CHECK(back.config.speed_unit == SpeedUnit::Kmh);
}

TEST_CASE("pause menu: an ini without a last line break, or none at all") {
    PauseMenuState st;
    st.open_with(Config{});
    st.values.hud = false;
    CHECK(update_ini_from_pause_state("log = true", st) == "log = true\nhud = false\n");
    CHECK(update_ini_from_pause_state("hud = true", st) == "hud = false");
    CHECK(update_ini_from_pause_state("", st) == "hud = false\n");
}
