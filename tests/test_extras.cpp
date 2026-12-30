#include <doctest/doctest.h>

#include <fstream>
#include <iterator>
#include <set>
#include <string>

#include "core/extras.hpp"
#include "core/pause_menu_logic.hpp"
#include "core/widget_layout.hpp"

using namespace mt;

TEST_CASE("extras: the table is whole") {
    std::set<std::string_view> keys;
    for (std::size_t i = 0; i < extras().size(); ++i) {
        const Extra& e = extras()[i];
        CAPTURE(e.label);
        CHECK_FALSE(e.label.empty());
        CHECK_FALSE(e.desc1.empty());
        if (!e.key.empty()) CHECK(keys.insert(e.key).second);
        CHECK(e.words.size() == e.names.size());
        CHECK((e.flag != nullptr) == (e.kind == Extra::Kind::Flag));
        CHECK((e.number != nullptr) == (e.kind == Extra::Kind::Number));
        CHECK((e.get != nullptr) == (e.kind == Extra::Kind::Choice));
        // Its tab is the one its row is on.
        CHECK(pause_tab_of(kFirstExtraRow + i) == 2 + static_cast<std::size_t>(e.tab));
        if (e.kind != Extra::Kind::Number) continue;
        // How it comes is a stop on its slider.
        const Config fresh;
        Config c;
        CHECK(e.value(e.slot(fresh)) == doctest::Approx(e.number(c)));
    }
}

TEST_CASE("extras: how they come, in an old ini too") {
    const Config c = parse_config("hud = true\n").config;
    CHECK(c.real_auto_mode);
    CHECK_FALSE(c.auto_downshift_first);
    CHECK(c.clutch_bite == doctest::Approx(0.35f));
    CHECK(c.rev_retention);
    CHECK(c.auto_brake_lights);
    CHECK(c.auto_clutch_when_armed);
    CHECK(c.exhaust_dynamics == ExhaustDynamics::Realistic);
    CHECK_FALSE(c.exhaust_on_stock);
    CHECK_FALSE(c.auto_sport_mode);
    CHECK_FALSE(c.auto_fast_shifts);
    CHECK(c.rev_limiter == RevLimiterMode::Stock);
    CHECK(c.launch_control == LaunchMode::Off);
    CHECK_FALSE(c.exhaust_pops);
    CHECK_FALSE(c.hud_shift_light);
    CHECK(c.hud_speedometer);
    CHECK(c.widget_x[0] == -1.0f);
}

TEST_CASE("extras: read from the ini, and what makes no sense is told") {
    const auto r = parse_config(
        "rev_limiter = HARD\nclutch_bite = 0.35\nexhaust_pop_max = 4\nhud_boost_x = 40.5\nhud_boost_y = auto\ntcs_mode = sport\n"
        "launch_control = maybe\nburble_intensity = 7\nhud_fuel_x = 300\nexhaust_pops = perhaps\n");
    CHECK(r.warnings.size() == 4);
    CHECK(r.config.rev_limiter == RevLimiterMode::Hard);
    CHECK(r.config.clutch_bite == doctest::Approx(0.35f));
    CHECK(r.config.exhaust_pop_max == 4.0f);
    CHECK(r.config.widget_x[static_cast<std::size_t>(Widget::Boost)] == doctest::Approx(40.5f));
    CHECK(r.config.tcs_mode == AssistLevel::Sport);
    CHECK(parse_config("clutch_bite = off\n").config.clutch_bite == 0.0f);
}

TEST_CASE("extras: whatever the page sets, the ini reads back") {
    PauseMenuState st;
    st.open_with(Config{});
    std::string ini = "; mine\r\nrev_limiter = soft ; nice\r\n";
    st.open_with(parse_config(ini).config);
    std::uint32_t seed = 3;
    for (int i = 0; i < 6000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const std::uint32_t r = seed >> 8;
        st.select(kFirstExtraRow + r % kExtraCount);
        const PauseActionKind kinds[] = {PauseActionKind::Left, PauseActionKind::Right, PauseActionKind::Right, PauseActionKind::Clear};
        st.apply({kinds[(r >> 7) % 4], (r >> 9) % 3 == 0});
        ini = update_ini_from_pause_state(ini, st);
        const auto back = parse_config(ini);
        REQUIRE(back.warnings.empty());
        for (const Extra& e : extras()) {
            CAPTURE(e.label);
            if (!e.key.empty()) CHECK(e.equal(back.config, st.values));
        }
        for (std::size_t w = 0; w < kWidgetCount; ++w) CHECK(back.config.widget_x[w] == doctest::Approx(st.values.widget_x[w]));
    }
    CHECK(ini.starts_with("; mine\r\n"));
    CHECK(ini.find("; nice") != std::string::npos);
}

TEST_CASE("extras: Clear puts one setting back, Reset its page") {
    Config c;
    c.over_rev_limit = 1.5f;
    c.exhaust_pops = true;
    c.line_lock = true;
    c.widget_x[2] = c.widget_y[2] = 50.0f;
    PauseMenuState st;
    st.open_with(c);
    st.select(static_cast<std::size_t>(PauseRow::OverRevLimit));
    CHECK(st.can_clear(st.selected));
    st.apply({PauseActionKind::Clear});
    CHECK(st.values.over_rev_limit == doctest::Approx(1.15f));
    CHECK_FALSE(st.can_clear(st.selected));

    const auto reset_of = [](Extra::Tab tab) {
        std::size_t at = 0;
        for (std::size_t i = 0; i < extras().size(); ++i)
            if (extras()[i].tab == tab && extras()[i].kind == Extra::Kind::Reset) at = kFirstExtraRow + i;
        return at;
    };
    st.select(reset_of(Extra::Tab::Exhaust));
    st.apply({PauseActionKind::Accept});
    CHECK_FALSE(st.values.exhaust_pops);
    CHECK(st.values.line_lock);
    CHECK(st.values.widget_x[2] == 50.0f);
    st.select(reset_of(Extra::Tab::Widgets));
    st.apply({PauseActionKind::Accept});
    CHECK(st.values.widget_x[2] == -1.0f);
    st.select(static_cast<std::size_t>(PauseRow::ResetDefaults));
    st.apply({PauseActionKind::Accept});
    CHECK(st.values.line_lock);  // that page has its own
}

TEST_CASE("extras: the trucks' keys give way to the mod's others") {
    const auto r = parse_config("key_up = L\nkey_throttle = K\n");
    CHECK(r.warnings.empty());
    CHECK(r.config.keys.up == 'L');
    CHECK(r.config.keys.range == 0);
    CHECK(r.config.keys.split == 0);
}

TEST_CASE("extras: the shipped ini has every one of them, as it comes") {
    std::ifstream file(MT_INI, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), {});
    REQUIRE_FALSE(text.empty());
    const auto r = parse_config(text);
    CHECK(r.warnings.empty());
    for (const Extra& e : extras()) {
        CAPTURE(e.key);
        if (!e.key.empty()) CHECK(text.find("\n" + std::string(e.key) + " = ") != std::string::npos);
        CHECK(e.equal(r.config, Config{}));
    }
}

TEST_CASE("extras: the trucks' buttons give way, and are set on the page") {
    CHECK(parse_config("").config.truck_range == button::kUp);
    CHECK(parse_config("").config.truck_split == button::kRight);
    const auto r = parse_config("shift_up = UP\nhands_off = RIGHT\n");
    CHECK(r.warnings.empty());
    CHECK(r.config.shift_up == button::kUp);
    CHECK(r.config.truck_range == 0u);
    CHECK(r.config.truck_split == 0u);

    Config c;
    PauseMenuState st;
    st.open_with(c);
    const auto range = static_cast<std::size_t>(PauseRow::PadRange);
    CHECK_FALSE(st.in_use(range));
    st.values.truck_range_splitter = TruckMode::Auto;
    CHECK(st.in_use(range));
    st.values.use_clutch = false;
    CHECK_FALSE(st.in_use(range));
    st.values.use_clutch = true;
    st.select(range);
    st.apply({PauseActionKind::Accept});
    st.bind_pad(button::kRight);  // swaps with the splitter's
    CHECK(st.values.truck_range == button::kRight);
    CHECK(st.values.truck_split == button::kUp);
    const auto back = parse_config(update_ini_from_pause_state("", st)).config;
    CHECK(back.truck_range == button::kRight);
    CHECK(back.truck_split == button::kUp);
}

TEST_CASE("extras: hold gear was on or off once") {
    CHECK(parse_config("").config.auto_hold_gear == HoldGear::Off);
    CHECK(parse_config("auto_hold_gear = true\n").config.auto_hold_gear == HoldGear::LockGear);
    CHECK(parse_config("auto_hold_gear = false\n").config.auto_hold_gear == HoldGear::Off);
    CHECK(parse_config("auto_hold_gear = no_upshift\n").config.auto_hold_gear == HoldGear::NoUpshift);
    CHECK(parse_config("auto_hold_gear = redline\n").config.auto_hold_gear == HoldGear::Redline);
    CHECK(parse_config("auto_hold_gear = false\n").warnings.empty());
    // And so was the switch with hands-off held, for the stick.
    CHECK(parse_config("").config.hands_off_mode_switch == HandsOffSwitch::Off);
    CHECK(parse_config("hands_off_mode_switch = true\n").config.hands_off_mode_switch == HandsOffSwitch::RS);
    CHECK(parse_config("hands_off_mode_switch = false\n").config.hands_off_mode_switch == HandsOffSwitch::Off);
    CHECK(parse_config("hands_off_mode_switch = A\n").config.hands_off_mode_switch == HandsOffSwitch::A);
    CHECK(parse_config("hands_off_mode_switch = true\n").warnings.empty());
}

TEST_CASE("extras: a widget's own size") {
    const auto r = parse_config("hud_drift_scale = 1.5\nhud_fuel_scale = 9\nhud_widget_scale = 1.2\n");
    CHECK(r.warnings.size() == 1);
    const auto drift = static_cast<std::size_t>(Widget::Drift);
    CHECK(r.config.widget_scale[drift] == doctest::Approx(1.5f));
    CHECK(widget_size(r.config, drift) == doctest::Approx(1.8f));
    CHECK(widget_size(r.config, static_cast<std::size_t>(Widget::Fuel)) == doctest::Approx(1.2f));

    PauseMenuState st;
    st.open_with(r.config);
    st.values.widget_scale[0] = 0.5f;
    const auto back = parse_config(update_ini_from_pause_state("hud = true\n", st)).config;
    CHECK(back.widget_scale[0] == doctest::Approx(0.5f));
}
