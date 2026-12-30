#include <doctest/doctest.h>

#include <iterator>
#include <string>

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
        const auto row = static_cast<PauseRow>(i);
        const Extra* extra = extra_of(i);
        const bool act = (extra != nullptr && extra->kind == Extra::Kind::Reset) || row == PauseRow::ResetDefaults || row == PauseRow::ResetControls || pause_row_meta(row).is_bind();
        st.apply({act ? PauseActionKind::Accept : PauseActionKind::Right});
        CHECK((st.dirty || st.capturing));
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

TEST_CASE("pause menu: reset keeps the starting mode, the unit and what has no row") {
    Config c;
    c.start_mode = StartMode::Manual;
    c.speed_unit = SpeedUnit::Mph;
    c.stall_engine = true;
    c.shift_up = button::kB;
    c.shift_down = button::kX;
    c.prompt_x = 40.0f;
    PauseMenuState st;
    st.open_with(c);
    at(st, PauseRow::ResetDefaults);
    st.apply({PauseActionKind::Accept});
    Config out = c;
    st.apply_to(out);
    CHECK(out.start_mode == StartMode::Manual);
    CHECK(out.speed_unit == SpeedUnit::Mph);
    CHECK_FALSE(out.stall_engine);
    CHECK(out.shift_up == button::kB);
    CHECK(out.prompt_x == doctest::Approx(40.0f));
}

TEST_CASE("pause menu: the starting mode picked is still there when the page is opened again") {
    Config live;
    PauseMenuState st;
    st.open_with(live);
    at(st, PauseRow::StartMode);
    st.apply({PauseActionKind::Left});
    CHECK(st.values.start_mode == StartMode::Manual);
    st.apply_to(live);
    st.close();
    st.open_with(live);
    CHECK(label(st, PauseRow::StartMode) == "Manual");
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

namespace {
PauseMenuState waiting(PauseRow row, const Config& c = {}) {
    PauseMenuState st;
    st.open_with(c);
    at(st, row);
    st.apply({PauseActionKind::Accept});
    REQUIRE(st.capturing);
    return st;
}
}  // namespace

TEST_CASE("pause menu: the tabs, each with its own rows") {
    PauseMenuState st;
    st.open_with(Config{});
    st.apply({PauseActionKind::Up});
    CHECK(st.selected == static_cast<std::size_t>(PauseRow::ResetDefaults));
    st.apply({PauseActionKind::TabRight});
    CHECK(st.selected == static_cast<std::size_t>(PauseRow::Input));
    st.apply({PauseActionKind::Up});
    CHECK(st.selected == static_cast<std::size_t>(PauseRow::KeyPark));
    st.apply({PauseActionKind::Down});
    CHECK(st.selected == static_cast<std::size_t>(PauseRow::Input));
    st.apply({PauseActionKind::TabLeft});
    CHECK(st.selected == 0);
    // All the way round, either way.
    st.apply({PauseActionKind::TabLeft});
    CHECK(pause_tab_of(st.selected) == kPauseTabCount - 1);
    for (std::size_t i = 0; i < kPauseTabCount; ++i) {
        st.apply({PauseActionKind::TabRight});
        CHECK(pause_tab_of(st.selected) == i);
        CHECK(st.selected == pause_tab_rows(i).first);
    }
    st.select_tab(1);
    CHECK(st.selected == static_cast<std::size_t>(PauseRow::Input));
}

TEST_CASE("pause menu: shift with both, the controller or the keyboard") {
    PauseMenuState st;
    st.open_with(Config{});
    at(st, PauseRow::Input);
    CHECK(label(st, PauseRow::Input) == "Both");
    st.apply({PauseActionKind::Right});
    CHECK(st.values.input == InputMode::Gamepad);
    CHECK_FALSE(st.in_use(static_cast<std::size_t>(PauseRow::KeyUp)));
    CHECK_FALSE(st.in_use(static_cast<std::size_t>(PauseRow::KeyPark)));
    st.apply({PauseActionKind::Right});
    CHECK(st.values.input == InputMode::Keyboard);
    CHECK_FALSE(st.in_use(static_cast<std::size_t>(PauseRow::PadUp)));
    st.apply({PauseActionKind::Right});
    CHECK(st.values.input == InputMode::Auto);
    st.apply({PauseActionKind::Left});
    CHECK(st.values.input == InputMode::Keyboard);
}

TEST_CASE("pause menu: a new button, and one in use swaps places") {
    auto st = waiting(PauseRow::PadUp);
    st.apply({PauseActionKind::Down});  // waiting: nothing else happens
    CHECK(st.capturing);
    st.bind_pad(button::kRB);
    CHECK_FALSE(st.capturing);
    CHECK(st.dirty);
    CHECK(st.notice.empty());
    CHECK(st.values.shift_up == button::kRB);
    st = waiting(PauseRow::PadUp);
    st.bind_pad(button::kB);
    CHECK(st.values.shift_up == button::kB);
    CHECK(st.values.shift_down == button::kX);
    CHECK(st.values.gauge_toggle == button::kB);  // pressed with hands-off held: may be the same
    CHECK_FALSE(st.notice.empty());
    // The clutch that isn't in use gives way without a word.
    st = waiting(PauseRow::PadUp);
    st.values.use_clutch = false;
    st.bind_pad(button::kLB);
    CHECK(st.values.clutch == button::kX);
    CHECK(st.notice.empty());
}

TEST_CASE("pause menu: what can't be is refused and changes nothing") {
    Config c;
    c.shift_up = button::kLS;
    auto st = waiting(PauseRow::PadDown, c);
    st.bind_pad(button::kRS);
    CHECK(st.values.shift_down == button::kB);
    CHECK_FALSE(st.dirty);
    CHECK_FALSE(st.notice.empty());
    // A shift button can't be left without one.
    c = {};
    c.hands_off = 0;
    st = waiting(PauseRow::PadHandsOff, c);
    st.bind_pad(button::kX);
    CHECK(st.values.hands_off == 0u);
    CHECK(st.values.shift_up == button::kX);
    CHECK_FALSE(st.dirty);
    st = waiting(PauseRow::KeyUp);
    st.cancel_capture();
    CHECK_FALSE(st.dirty);
}

TEST_CASE("pause menu: whatever is set, the ini reads back the same without a warning") {
    const std::uint32_t pads[] = {button::kA,  button::kB,  button::kX,    button::kY,     button::kLB,   button::kRB, button::kLS,
                                  button::kRS, button::kUp, button::kDown, button::kLeft, button::kRight, button::kView};
    const std::uint8_t keys[] = {'E', 'Q', key::kLBracket, key::kRBracket, key::kEquals, key::kMinus, '0', 0x20, 0x6B, 0xDC};
    PauseMenuState st;
    st.open_with(Config{});
    std::string ini = "key_up = [ ; up\nshift_up = X\n";
    std::uint32_t seed = 7;
    for (int i = 0; i < 4000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const std::uint32_t r = seed >> 8;
        st.select(static_cast<std::size_t>(PauseRow::UseClutch) + r % (kFirstExtraRow - static_cast<std::size_t>(PauseRow::UseClutch)));
        st.apply({r % 7 == 0 ? PauseActionKind::Clear : PauseActionKind::Accept});
        st.bind_pad(pads[(r >> 5) % std::size(pads)]);
        st.bind_key(keys[(r >> 5) % std::size(keys)]);
        CHECK_FALSE(st.capturing);
        ini = update_ini_from_pause_state(ini, st);
        const auto back = parse_config(ini);
        CHECK(back.warnings.empty());
        for (std::size_t row = 0; row < kPauseRowCount; ++row) {
            PauseMenuState b;
            b.open_with(back.config);
            CHECK(b.pad_bind(row) == st.pad_bind(row));
            CHECK(b.key_bind(row) == st.key_bind(row));
        }
    }
    CHECK(ini.find("; up") != std::string::npos);
}

TEST_CASE("pause menu: the two resets keep to their own tab") {
    Config c;
    c.shift_up = button::kB;
    c.shift_down = button::kX;
    c.use_clutch = false;
    c.keys.up = 'E';
    c.idle_creep = false;
    PauseMenuState st;
    st.open_with(c);
    at(st, PauseRow::ResetDefaults);
    st.apply({PauseActionKind::Accept});
    CHECK(st.values.idle_creep);
    CHECK_FALSE(st.values.use_clutch);
    CHECK(st.values.keys.up == 'E');
    st.open_with(c);
    at(st, PauseRow::ResetControls);
    st.apply({PauseActionKind::Accept});
    CHECK_FALSE(st.values.idle_creep);
    CHECK(st.values.use_clutch);
    CHECK(st.values.shift_up == button::kX);
    CHECK(st.values.keys.up == key::kLBracket);
}

TEST_CASE("without a clutch button on the pad the page says what works the clutch") {
    PauseMenuState st;
    st.open_with(Config{});
    st.select(static_cast<std::size_t>(PauseRow::PadClutch));
    st.apply({PauseActionKind::Clear});
    CHECK(st.pad_bind(static_cast<std::size_t>(PauseRow::PadClutch)) == 0);
    CHECK_FALSE(st.notice.empty());

    Config c;
    c.use_clutch = false;
    st.open_with(c);
    st.select(static_cast<std::size_t>(PauseRow::PadClutch));
    st.apply({PauseActionKind::Clear});
    CHECK(st.notice.empty());
}

TEST_CASE("the starting mode row goes around, and an older ini's start_manual doesn't win over it") {
    for (const std::string ini : {"", "start_manual = true\n", "start_manual = false\n", "start_mode = prnd\n"}) {
        PauseMenuState st;
        st.open_with(parse_config(ini).config);
        const auto row = static_cast<std::size_t>(PauseRow::StartMode);
        st.select(row);
        CHECK(pause_row_meta(PauseRow::StartMode).is_selector);
        const auto from = st.values.start_mode;
        for (int i = 0; i < 3; ++i) {
            CHECK(st.selector_position(row) == std::pair<std::size_t, std::size_t>{static_cast<std::size_t>(st.values.start_mode) + 1u, 3u});
            CHECK(parse_config(update_ini_from_pause_state(ini, st)).config.start_mode == st.values.start_mode);
            st.apply({PauseActionKind::Right});
        }
        CHECK(st.values.start_mode == from);
        st.apply({PauseActionKind::Left});
        CHECK(static_cast<int>(st.values.start_mode) == (static_cast<int>(from) + 2) % 3);
    }
}

TEST_CASE("the clutch row: off, optional, needed, and back again") {
    PauseMenuState st;
    st.open_with(Config{});
    const auto row = static_cast<std::size_t>(PauseRow::UseClutch);
    st.select(row);
    CHECK(st.value_label(row, true) == "Optional");
    CHECK_FALSE(st.can_clear(row));
    for (const char* next : {"Needed", "Off", "Optional", "Needed"}) {
        st.apply({PauseActionKind::Right});
        CHECK(st.value_label(row, true) == next);
        PauseMenuState back;
        back.open_with(parse_config(update_ini_from_pause_state("use_clutch = false\n", st)).config);
        CHECK(back.value_label(row, true) == next);
        Config c;
        st.apply_to(c);
        CHECK(c.clutch_needed == st.values.clutch_needed);
        CHECK(c.use_clutch == st.values.use_clutch);
    }
    CHECK(st.can_clear(row));
    st.apply({PauseActionKind::Clear});
    CHECK(st.value_label(row, true) == "Optional");
}

TEST_CASE("turning the clutch on or off keeps the keys as the page shows them") {
    for (const char* ini : {"use_clutch = false\nkey_up = -\n", "use_clutch = true\nkey_up = -\n",
                            "use_clutch = false\nshift_up = LB\nhands_off = VIEW\n", "key_down = NUM/\nkey_clutch = =\n"}) {
        PauseMenuState st;
        st.open_with(parse_config(ini).config);
        st.select(static_cast<std::size_t>(PauseRow::UseClutch));
        st.apply({PauseActionKind::Accept});
        const Config c = parse_config(update_ini_from_pause_state(ini, st)).config;
        CHECK(c.use_clutch == st.values.use_clutch);
        CHECK(c.clutch_needed == st.values.clutch_needed);
        CHECK(c.keys.up == st.values.keys.up);
        CHECK(c.keys.down == st.values.keys.down);
        CHECK(c.keys.toggle == st.values.keys.toggle);
        CHECK(c.shift_up == st.values.shift_up);
        CHECK(c.hands_off == st.values.hands_off);
    }
}
