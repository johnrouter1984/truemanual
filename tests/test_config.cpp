#include <doctest/doctest.h>

#include "core/config.hpp"

using namespace mt;

TEST_CASE("empty text gives the Manual-6 defaults") {
    const auto r = parse_config("");
    CHECK(r.warnings.empty());
    CHECK(r.config.enabled);
    CHECK(r.config.start_mode == StartMode::Automatic);
    CHECK(r.config.shift_up == button::kX);
    CHECK(r.config.shift_down == button::kB);
    CHECK(r.config.use_clutch);
    CHECK_FALSE(r.config.clutch_needed);
    CHECK(r.config.grind_volume == 70.0f);
    CHECK(r.config.clutch == button::kLB);  // kept for when it is turned on
    CHECK(r.config.hands_off == button::kDown);
    CHECK(r.config.over_rev_limit == doctest::Approx(1.15f));
}

TEST_CASE("speed_unit: km/h by default, mph on request") {
    CHECK(parse_config("").config.speed_unit == SpeedUnit::Kmh);
    CHECK(parse_config("speed_unit = MPH\n").config.speed_unit == SpeedUnit::Mph);
    CHECK(parse_config("speed_unit = km/h\n").config.speed_unit == SpeedUnit::Kmh);
    const auto r = parse_config("speed_unit = knots\n");
    CHECK(r.warnings.size() == 1);
    CHECK(r.config.speed_unit == SpeedUnit::Kmh);
}

TEST_CASE("hud_size: 150 by default, 75 to 400 allowed") {
    CHECK(parse_config("").config.hud_size == doctest::Approx(150.0f));
    CHECK(parse_config("hud_size = 220\n").config.hud_size == doctest::Approx(220.0f));
    const auto r = parse_config("hud_size = 20\n");
    CHECK(r.warnings.size() == 1);
    CHECK(r.config.hud_size == doctest::Approx(150.0f));
}

TEST_CASE("hud_x / hud_y: beside the minimap by default, 0 to 100 %") {
    const auto d = parse_config("").config;
    CHECK(d.hud_x == doctest::Approx(18.5f));
    CHECK(d.hud_y == doctest::Approx(96.5f));
    const auto c = parse_config("hud_x = 84\nhud_y = 50\n").config;
    CHECK(c.hud_x == doctest::Approx(84.0f));
    CHECK(c.hud_y == doctest::Approx(50.0f));
    const auto r = parse_config("hud_x = 120\nhud_y = -1\n");
    CHECK(r.warnings.size() == 2);
    CHECK(r.config.hud_x == doctest::Approx(18.5f));
    CHECK(r.config.hud_y == doctest::Approx(96.5f));
}

TEST_CASE("speed converts from the game's m/s") {
    CHECK(speed_in(SpeedUnit::Kmh, 10.0f) == doctest::Approx(36.0f));
    CHECK(speed_in(SpeedUnit::Mph, 57.22f) == doctest::Approx(128.0f).epsilon(0.001));
    CHECK(speed_unit_name(SpeedUnit::Mph) == "mph");
}

TEST_CASE("hands_off takes a button or off") {
    CHECK(parse_config("hands_off = off\n").config.hands_off == 0u);
    CHECK(parse_config("hands_off = up\n").config.hands_off == button::kUp);
}

TEST_CASE("hands_off on a shift or clutch button turns it off") {
    for (const char* text : {"hands_off = X\n", "hands_off = b\n", "use_clutch = true\nhands_off = LB\n"}) {
        const auto r = parse_config(text);
        CHECK(r.warnings.size() == 1);
        CHECK(r.config.hands_off == 0u);
    }
}

TEST_CASE("the shipped ini format parses") {
    const auto r = parse_config(
        "\xEF\xBB\xBF; comment\r\n"
        "[ManualTransmission]\r\n"
        "start_manual = true   ; inline comment\r\n"
        "shift_up = rb\r\n"
        "shift_down = LB\r\n"
        "clutch = off\r\n"
        "over_rev_limit = 1.2\r\n"
        "hud = 0\n"
        "LOG = yes\n");
    CHECK(r.warnings.empty());
    CHECK(r.config.start_mode == StartMode::Manual);
    CHECK(r.config.shift_up == button::kRB);
    CHECK(r.config.shift_down == button::kLB);
    CHECK(r.config.clutch == 0u);
    CHECK(r.config.over_rev_limit == doctest::Approx(1.2f));
    CHECK_FALSE(r.config.hud);
    CHECK(r.config.log);
}

TEST_CASE("start_mode: three to pick from, and an older ini's start_manual") {
    const auto mode = [](const char* text) { return parse_config(text).config.start_mode; };
    CHECK(mode("start_mode = automatic\n") == StartMode::Automatic);
    CHECK(mode("start_mode = PRND\n") == StartMode::Selector);
    CHECK(mode("start_mode = manual\n") == StartMode::Manual);
    CHECK(mode("start_manual = true\n") == StartMode::Manual);
    CHECK(mode("start_manual = false\n") == StartMode::Automatic);
    CHECK(mode("start_manual = true\nstart_mode = prnd\n") == StartMode::Selector);
    CHECK(mode("start_mode = automatic\nstart_manual = true\n") == StartMode::Automatic);
    CHECK(mode("start_manual = true\nstart_mode = sideways\n") == StartMode::Manual);
    CHECK(parse_config("start_mode = sideways\n").warnings.size() == 1);
    CHECK(parse_config("start_manual = maybe\n").warnings.size() == 1);
}

TEST_CASE("bad values keep defaults and warn") {
    const auto r = parse_config("shift_up = L3\nover_rev_limit = 9\nhud = maybe\nnope = 1\njunk line\n");
    CHECK(r.warnings.size() == 5);
    CHECK(r.config.shift_up == button::kX);
    CHECK(r.config.over_rev_limit == doctest::Approx(1.15f));
    CHECK(r.config.hud);
}

TEST_CASE("the same button for up and down falls back to B / X") {
    const auto r = parse_config("shift_up = A\nshift_down = a\n");
    CHECK(r.warnings.size() == 1);
    CHECK(r.config.shift_up == button::kX);
    CHECK(r.config.shift_down == button::kB);
}

TEST_CASE("clutch off is only allowed for the clutch") {
    const auto r = parse_config("shift_up = off\n");
    CHECK(r.warnings.size() == 1);
    CHECK(r.config.shift_up == button::kX);
}

// ---- Where the ini is ---------------------------------------------------------

TEST_CASE("the ini sits beside the plugin under its fixed name") {
    CHECK(ini_path_for_module(L"C:\\runner\\plugins\\ManualTransmission.asi") ==
          L"C:\\runner\\plugins\\ManualTransmission.ini");
}

TEST_CASE("a hot-reload shadow copy looks in the real plugins folder") {
    CHECK(ini_path_for_module(L"C:\\runner\\plugins\\.vise-hot\\ManualTransmission.1.22620.asi") ==
          L"C:\\runner\\plugins\\ManualTransmission.ini");
    CHECK(ini_path_for_module(L"C:/runner/plugins/.VISE-HOT/ManualTransmission.7.asi") ==
          L"C:/runner/plugins\\ManualTransmission.ini");
}

TEST_CASE("only a folder named exactly .vise-hot is skipped") {
    CHECK(ini_path_for_module(L"C:\\mods\\my.vise-hot.backup\\ManualTransmission.asi") ==
          L"C:\\mods\\my.vise-hot.backup\\ManualTransmission.ini");
}

TEST_CASE("a bare file name gives a bare ini name") {
    CHECK(ini_path_for_module(L"ManualTransmission.asi") == L"ManualTransmission.ini");
}

TEST_CASE("gauge_toggle and the prompt's place") {
    const auto d = parse_config("");
    CHECK(d.config.gauge_toggle == button::kB);
    CHECK(d.config.prompt_x == doctest::Approx(98.0f));
    CHECK(d.config.prompt_y == doctest::Approx(86.4f));
    const auto r = parse_config("gauge_toggle = Y\nprompt_x = 90\nprompt_y = 61.5\n");
    CHECK(r.warnings.empty());
    CHECK(r.config.gauge_toggle == button::kY);
    CHECK(r.config.prompt_x == doctest::Approx(90.0f));
    CHECK(r.config.prompt_y == doctest::Approx(61.5f));
    CHECK(parse_config("gauge_toggle = off\n").config.gauge_toggle == 0u);
    const auto bad = parse_config("prompt_x = 101\nprompt_y = -1\n");
    CHECK(bad.warnings.size() == 2);
    CHECK(bad.config.prompt_x == doctest::Approx(98.0f));
}

TEST_CASE("gauge_toggle on the hands_off button turns it off") {
    const auto r = parse_config("gauge_toggle = DOWN\n");
    CHECK(r.warnings.size() == 1);
    CHECK(r.config.gauge_toggle == 0u);
}

TEST_CASE("reverse_gear: on by default, off on request") {
    CHECK(parse_config("").config.reverse_gear);
    const auto r = parse_config("reverse_gear = false\n");
    CHECK(r.warnings.empty());
    CHECK_FALSE(r.config.reverse_gear);
}

TEST_CASE("neutral_gear: on by default, off on request") {
    CHECK(parse_config("").config.neutral_gear);
    CHECK_FALSE(parse_config("neutral_gear = off\n").config.neutral_gear);
}

TEST_CASE("use_clutch: optional by default, true needs it, false has none") {
    for (const char* text : {"", "use_clutch = optional\n", "use_clutch = true\nuse_clutch = Optional\n"}) {
        const auto r = parse_config(text);
        CHECK(r.warnings.empty());
        CHECK(clutch_in_use(r.config));
        CHECK_FALSE(clutch_required(r.config));
    }
    CHECK(clutch_required(parse_config("use_clutch = true\n").config));
    CHECK_FALSE(clutch_required(parse_config("use_clutch = true\nclutch = off\nkey_clutch = off\n").config));
    CHECK_FALSE(clutch_required(parse_config("use_clutch = true\nuse_clutch = false\n").config));
    CHECK_FALSE(clutch_in_use(parse_config("use_clutch = false\n").config));
    CHECK(parse_config("use_clutch = maybe\n").warnings.size() == 1);
}

TEST_CASE("use_clutch: the clutch button and key are LB and -") {
    const auto on = parse_config("use_clutch = true\n");
    CHECK(on.warnings.empty());
    CHECK(on.config.clutch == button::kLB);
    CHECK(on.config.keys.clutch != 0);
    CHECK(parse_config("use_clutch = true\nclutch = RB\n").config.clutch == button::kRB);
    // Off wins over a clutch button set: no clutch, and LB is free for hands_off.
    const auto off = parse_config("use_clutch = false\nclutch = RB\nhands_off = LB\n");
    CHECK(off.warnings.empty());
    CHECK(off.config.clutch == button::kRB);
    CHECK(parse_config("use_clutch = false\nclutch = LB\nhands_off = LB\n").config.clutch == 0u);
    CHECK(off.config.hands_off == button::kLB);
}

TEST_CASE("the clutch has to be worked only if there is a button or key for it") {
    CHECK(clutch_in_use(Config{}));
    CHECK_FALSE(clutch_in_use(parse_config("use_clutch = false\n").config));
    CHECK(clutch_in_use(parse_config("use_clutch = true\ninput = gamepad\n").config));
    CHECK(clutch_in_use(parse_config("use_clutch = true\ninput = auto\nclutch = off\n").config));
    CHECK_FALSE(clutch_in_use(parse_config("use_clutch = true\ninput = gamepad\nclutch = off\n").config));
    CHECK_FALSE(clutch_in_use(parse_config("use_clutch = true\ninput = keyboard\nkey_clutch = off\n").config));
}

TEST_CASE("the driving keys: W and S, others, off, and never one of the mod's own") {
    CHECK(parse_config("").config.keys.throttle == 'W');
    CHECK(parse_config("").config.keys.brake == 'S');
    const auto r = parse_config("key_throttle = ARROWUP\nkey_brake = off\n");
    CHECK(r.warnings.empty());
    CHECK(r.config.keys.throttle == 0x26);
    CHECK(r.config.keys.brake == 0);
    const auto clash = parse_config("key_up = W\n");  // someone who shifts with W keeps that
    CHECK(clash.config.keys.up == 'W');
    CHECK(clash.config.keys.throttle == 0);
    CHECK(clash.warnings.size() == 1);
    const auto same = parse_config("key_brake = W\n");
    CHECK(same.config.keys.throttle == 0);
    CHECK(same.config.keys.brake == 0);
}
