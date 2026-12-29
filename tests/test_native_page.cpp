#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "core/native_page.hpp"

using namespace mt;

namespace {
using Kind = NativeRow::Kind;

// The page as VISE keeps it.
struct Page final : NativeBackend {
    std::vector<NativeRow> rows = native_rows();
    std::vector<NativeValue> now{rows.size()};
    std::vector<bool> changed = std::vector<bool>(rows.size());
    std::vector<std::string> text{rows.size()};
    std::optional<std::size_t> on;
    bool tells = true;
    int sets = 0;

    bool poll(std::size_t at, NativeValue& v) override {
        v = now[at];
        const bool was = changed[at];
        changed[at] = false;
        return was;
    }
    void set(std::size_t at, NativeValue to) override {
        now[at] = to;
        ++sets;
    }
    void help(std::size_t at, const std::string& t) override { text[at] = t; }
    std::optional<std::size_t> focus() override { return tells ? on : std::nullopt; }
    bool can_tell_focus() const override { return tells; }

    void player(std::size_t at, NativeValue to) {
        on = at;
        now[at] = to;
        changed[at] = true;
    }
    void restore_all() {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].kind == Kind::Action) continue;
            const bool same = rows[i].kind == Kind::Decimal ? std::fabs(now[i].f - rows[i].fresh.f) < 0.0001f : now[i].i == rows[i].fresh.i;
            if (same) continue;
            now[i] = rows[i].fresh;
            changed[i] = true;
        }
    }
    std::size_t at(std::size_t row) const {
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].row == row) return i;
        FAIL("no such row");
        return 0;
    }
    std::size_t at(PauseRow row) const { return at(static_cast<std::size_t>(row)); }
    std::size_t at(std::string_view label) const {
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].label == label) return i;
        FAIL("no row " << std::string(label));
        return 0;
    }
};

struct Game {
    PauseMenuState st;
    Page page;
    NativeSession session;
    std::uint64_t now = 1000;
    explicit Game(const Config& c = {}) {
        st.open_with(c);
        session.open(st, page, {});
    }
    void frame(bool closing = false) { session.step(st, page, {}, now += 16, closing); }
    void to(std::size_t at, std::int32_t i) {
        page.player(at, {i, static_cast<float>(i)});
        frame();
    }
};

// What VISE and the settings hold must be the same.
void check_level(const Game& g) {
    for (std::size_t i = 0; i < g.page.rows.size(); ++i) {
        CAPTURE(g.page.rows[i].label);
        CHECK(native_same(g.page.rows[i], g.page.now[i], native_value(g.st, g.page.rows[i], {})));
    }
}
}  // namespace

TEST_CASE("native page: every row has what VISE asks for") {
    const auto rows = native_rows();
    CHECK(rows.size() == kPauseRowCount + 1);
    CHECK(kPauseTabCount <= 8);
    std::size_t tab = 0, in_tab = 0;
    for (const NativeRow& r : rows) {
        CAPTURE(r.label);
        CHECK(r.tab >= tab);  // tab by tab
        in_tab = r.tab == tab ? in_tab + 1 : 1;
        tab = r.tab;
        CHECK(in_tab <= 128);
        CHECK_FALSE(r.label.empty());
        CHECK(r.options.size() <= 128);
        CHECK((r.kind == Kind::List) == !r.options.empty());
        for (const std::string& o : r.options) CHECK_FALSE(o.empty());
        if (r.kind == Kind::List) CHECK(r.fresh.i < static_cast<int>(r.options.size()));
        if (r.kind == Kind::Whole) {
            CHECK(r.low.i < r.high.i);
            CHECK(r.fresh.i >= r.low.i);
            CHECK(r.fresh.i <= r.high.i);
            CHECK((r.fresh.i - r.low.i) % r.step.i == 0);
            CHECK((r.high.i - r.low.i) % r.step.i == 0);
        }
        if (r.kind == Kind::Decimal) CHECK(r.low.f < r.high.f);
        PauseMenuState st;
        st.open_with(Config{});
        const std::string help = native_help(st, r, {});
        CHECK(help.find('{') == std::string::npos);
        CHECK(help.size() < 255);
        CHECK((help.empty() || help.front() != ' '));
    }
}

TEST_CASE("native page: every value of every row goes to the settings and comes back the same") {
    const auto rows = native_rows();
    for (const NativeRow& r : rows) {
        CAPTURE(r.label);
        if (r.kind == Kind::Action || (r.row < kPauseRowCount && pause_row_meta(static_cast<PauseRow>(r.row)).is_bind())) continue;
        std::vector<NativeValue> all;
        if (r.kind == Kind::Decimal)
            for (float f = r.low.f; f < r.high.f + r.step.f * 0.5f; f += r.step.f) all.push_back({0, f});
        else {
            const int low = r.kind == Kind::Whole ? r.low.i : 0;
            const int high = r.kind == Kind::Whole ? r.high.i : r.kind == Kind::Switch ? 1 : static_cast<int>(r.options.size()) - 1;
            for (int i = low; i <= high; i += r.kind == Kind::Whole ? r.step.i : 1) all.push_back({i, 0.0f});
        }
        for (const NativeValue v : all) {
            PauseMenuState st;
            st.open_with(Config{});
            native_change(st, r, v, {});
            CAPTURE(v.i);
            CAPTURE(v.f);
            CHECK(native_same(r, native_value(st, r, {}), v));
            // And through the ini.
            PauseMenuState back;
            back.open_with(parse_config(update_ini_from_pause_state("", st)).config);
            back.values.widget_moved = st.values.widget_moved;
            CHECK(native_same(r, native_value(back, r, {}), v));
        }
    }
}

TEST_CASE("native page: opened, it shows the settings and changes none") {
    Config c;
    c.idle_creep = false;
    c.hud_size = 200.0f;
    c.shift_up = button::kB;
    c.shift_down = button::kX;
    Game g(c);
    g.st.dirty = false;
    check_level(g);
    const int sets = g.page.sets;
    for (int i = 0; i < 100; ++i) g.frame();
    CHECK_FALSE(g.st.dirty);
    CHECK(g.page.sets == sets);
    CHECK(g.page.rows[g.page.at(PauseRow::PadUp)].options[static_cast<std::size_t>(g.page.now[g.page.at(PauseRow::PadUp)].i)] == "~INPUT_FRONTEND_CANCEL~");
    g.to(g.page.at(PauseRow::HudSize), 150);
    CHECK(g.st.dirty);
    CHECK(g.st.values.hud_size == doctest::Approx(150.0f));
    CHECK_FALSE(g.st.values.idle_creep);
}

TEST_CASE("native page: a button passed on the way to another isn't taken from what has it") {
    Game g;
    const std::size_t up = g.page.at(PauseRow::PadUp), down = g.page.at(PauseRow::PadDown);
    const auto was_down = g.st.values.shift_down;
    const auto first = g.page.now[up].i;
    // Past every one of them, slowly.
    for (int i = 0; i < 13; ++i) {
        g.to(up, i);
        for (int k = 0; k < 300; ++k) g.frame();
        CHECK(g.st.values.shift_down == was_down);
    }
    g.to(up, g.page.now[down].i);
    CHECK(g.page.now[up].i != first);
    g.page.on = down;  // done with it
    g.frame();
    CHECK(g.st.values.shift_up == was_down);
    CHECK(g.st.values.shift_down == Config{}.shift_up);
    CHECK(g.page.text[up].find("swapped") != std::string::npos);
    check_level(g);
    g.to(g.page.at(PauseRow::IdleCreep), 0);
    CHECK(g.page.text[up].find("swapped") == std::string::npos);
}

TEST_CASE("native page: a key picked counts when the page is left, or after a moment where VISE can't tell the row") {
    Game g;
    const std::size_t key = g.page.at(PauseRow::KeyPark);
    const auto place = [&](const char* name) {
        const auto& o = g.page.rows[key].options;
        return static_cast<int>(std::ranges::find(o, name) - o.begin());
    };
    g.to(key, place("O"));
    CHECK(g.st.values.keys.park == 'P');
    g.frame(true);
    CHECK(g.st.values.keys.park == 'O');
    g.to(key, place("None"));
    g.frame(true);
    CHECK(g.st.values.keys.park == 0);
    g.page.tells = false;
    g.to(key, place("P"));
    CHECK(g.st.values.keys.park == 0);
    for (int i = 0; i < 100; ++i) g.frame();
    CHECK(g.st.values.keys.park == 'P');
    check_level(g);
}

TEST_CASE("native page: one refused goes back to what it was") {
    Game g;
    // Both sticks together are the game's own.
    const std::size_t up = g.page.at(PauseRow::PadUp), down = g.page.at(PauseRow::PadDown);
    const auto place = [&](std::size_t at, const char* name) {
        const auto& o = g.page.rows[at].options;
        return static_cast<int>(std::ranges::find(o, name) - o.begin());
    };
    g.to(up, place(up, "~INPUT_FRONTEND_LS~"));
    g.page.on = down;
    g.frame();
    g.to(down, place(down, "~INPUT_FRONTEND_RS~"));
    g.page.on = up;
    g.frame();
    CHECK(g.st.values.shift_down != button::kRS);
    CHECK_FALSE(g.page.text[down].empty());
    check_level(g);
}

TEST_CASE("native page: a widget is placed by hand from where it is") {
    Game g;
    const std::size_t pick = g.page.at("Widget to Move"), x = g.page.at("Across (%)"), y = g.page.at("Down (%)"), hand = g.page.at(kNativeByHand);
    g.to(pick, static_cast<int>(Widget::Fuel));
    const float x0 = g.page.now[x].f, y0 = g.page.now[y].f;
    CHECK(x0 > 18.0f);  // beside the gauge
    CHECK(y0 > 70.0f);
    CHECK(g.page.now[hand].i == 0);
    g.page.player(x, {0, 50.0f});
    g.frame();
    const auto fuel = static_cast<std::size_t>(Widget::Fuel);
    CHECK(g.st.values.widget_x[fuel] == doctest::Approx(50.0f));
    CHECK(g.st.values.widget_y[fuel] == doctest::Approx(y0));
    CHECK(g.page.now[hand].i == 1);
    CHECK(g.session.preview(g.page, g.now) == NativePreview::Picked);
    g.to(hand, 0);
    CHECK(g.st.values.widget_x[fuel] == -1.0f);
    CHECK(g.page.now[x].f == doctest::Approx(x0));
    g.to(hand, 1);
    CHECK(g.st.values.widget_x[fuel] == doctest::Approx(x0));
    // "Restore default" on one of the two.
    g.page.player(y, g.page.rows[y].fresh);
    g.frame();
    CHECK(g.st.values.widget_y[fuel] == -1.0f);
    CHECK(g.page.now[hand].i == 0);
    // Only the widget picked was ever moved.
    for (std::size_t i = 0; i < kWidgetCount; ++i) CHECK(g.st.values.widget_x[i] == -1.0f);
    check_level(g);
}

TEST_CASE("native page: Restore All puts back everything, what isn't on the page too") {
    Config c;
    c.shift_up = button::kB;
    c.shift_down = button::kX;
    c.idle_creep = false;
    c.keys.up = 'E';
    c.truck_range_splitter = TruckMode::Always;
    c.widget_x[4] = 10.0f;
    c.widget_y[4] = 12.0f;
    c.widget_scale[5] = 2.0f;
    c.speed_unit = SpeedUnit::Kmh;
    Game g(c);
    g.page.restore_all();
    g.frame();
    const Config fresh;
    CHECK(g.st.values.shift_up == fresh.shift_up);
    CHECK(g.st.values.shift_down == fresh.shift_down);
    CHECK(g.st.values.keys.up == fresh.keys.up);
    CHECK(g.st.values.idle_creep);
    CHECK(g.st.values.truck_range_splitter == TruckMode::Off);
    CHECK(g.st.values.widget_x == fresh.widget_x);
    CHECK(g.st.values.widget_scale == fresh.widget_scale);
    CHECK(g.st.values.speed_unit == fresh.speed_unit);
    CHECK(update_ini_from_pause_state("", g.st).empty());
    check_level(g);
    // Again, with nothing but the widgets' places to put back.
    g.st.values.widget_x[7] = g.st.values.widget_y[7] = 3.0f;
    g.page.restore_all();
    g.frame();
    CHECK(g.st.values.widget_x[7] == -1.0f);
}

TEST_CASE("native page: the resets of each tab, and the gauge shown for what changes it") {
    Config c;
    c.shift_up = button::kB;
    c.shift_down = button::kX;
    c.idle_creep = false;
    c.exhaust_pops = true;
    Game g(c);
    g.to(g.page.at(PauseRow::ResetDefaults), 1);
    CHECK(g.st.values.idle_creep);
    CHECK(g.st.values.shift_up == button::kB);
    CHECK(g.st.values.exhaust_pops);
    CHECK(g.page.now[g.page.at(PauseRow::IdleCreep)].i == 1);
    check_level(g);

    g.page.on = g.page.at(PauseRow::HudX);
    CHECK(g.session.preview(g.page, g.now) == NativePreview::Gauge);
    g.page.on = g.page.at(PauseRow::PadUp);
    CHECK(g.session.preview(g.page, g.now) == NativePreview::None);
    g.page.on = g.page.at("Fuel");
    CHECK(g.session.preview(g.page, g.now) == NativePreview::Widgets);
    g.page.tells = false;
    g.to(g.page.at(PauseRow::HudSize), 200);
    CHECK(g.session.preview(g.page, g.now) == NativePreview::Gauge);
    CHECK(g.session.preview(g.page, g.now + 5000) == NativePreview::None);
}

TEST_CASE("native page: whatever is picked, the ini can be read back") {
    Game g;
    std::string ini = "shift_up = X\nkey_up = [ ; up\n";
    std::uint32_t seed = 11;
    const auto roll = [&](std::uint32_t n) { return (seed = seed * 1664525u + 1013904223u) / 65536u % n; };
    for (int i = 0; i < 3000; ++i) {
        const std::size_t at = roll(static_cast<std::uint32_t>(g.page.rows.size()));
        const NativeRow& r = g.page.rows[at];
        NativeValue v;
        if (r.kind == Kind::List) v.i = static_cast<int>(roll(static_cast<std::uint32_t>(r.options.size())));
        if (r.kind == Kind::Switch) v.i = static_cast<int>(roll(2));
        if (r.kind == Kind::Whole) v.i = r.low.i + r.step.i * static_cast<int>(roll(static_cast<std::uint32_t>((r.high.i - r.low.i) / r.step.i + 1)));
        if (r.kind == Kind::Decimal) v.f = r.low.f + r.step.f * static_cast<float>(roll(static_cast<std::uint32_t>(std::lround((r.high.f - r.low.f) / r.step.f)) + 1));
        g.page.player(at, v);
        g.frame();
        g.page.on = roll(static_cast<std::uint32_t>(g.page.rows.size()));
        g.frame();
        if (i % 50 == 0) check_level(g);
        ini = update_ini_from_pause_state(ini, g.st);
        const auto back = parse_config(ini);
        CHECK(back.warnings.empty());
        CHECK(back.config.shift_up == g.st.values.shift_up);
        CHECK(back.config.keys.up == g.st.values.keys.up);
    }
}
