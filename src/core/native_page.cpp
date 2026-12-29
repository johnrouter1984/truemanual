#include "core/native_page.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

#include "core/hud.hpp"
#include "core/keyboard.hpp"
#include "core/pad.hpp"

namespace mt {
namespace {

using Kind = NativeRow::Kind;

constexpr std::size_t kHelpBytes = 255;  // as much as VISE keeps
constexpr std::uint64_t kPickMs = 1500, kPreviewMs = 2200;
// Where no step of the slider is: "restore default" there means beside the gauge.
constexpr float kBesideGauge = 0.25f;

// The game's own names for its buttons: it draws them as the controller's. Not Menu: that is the game's pause.
struct PadOption {
    std::uint32_t bit;
    const char* name;
};
constexpr PadOption kPads[] = {
    {0, "None"},
    {button::kA, "~INPUT_FRONTEND_ACCEPT~"},
    {button::kB, "~INPUT_FRONTEND_CANCEL~"},
    {button::kX, "~INPUT_FRONTEND_X~"},
    {button::kY, "~INPUT_FRONTEND_Y~"},
    {button::kLB, "~INPUT_FRONTEND_LB~"},
    {button::kRB, "~INPUT_FRONTEND_RB~"},
    {button::kUp, "~INPUT_FRONTEND_UP~"},
    {button::kDown, "~INPUT_FRONTEND_DOWN~"},
    {button::kLeft, "~INPUT_FRONTEND_LEFT~"},
    {button::kRight, "~INPUT_FRONTEND_RIGHT~"},
    {button::kLS, "~INPUT_FRONTEND_LS~"},
    {button::kRS, "~INPUT_FRONTEND_RS~"},
    {button::kView, "~INPUT_FRONTEND_SELECT~"},
};

// Every key there is a name for: letters, numbers, the F keys, then the rest.
const std::vector<std::uint8_t>& keys() {
    static const auto all = [] {
        std::vector<std::uint8_t> out{0};
        const auto add = [&](int from, int to) {
            for (int vk = from; vk <= to; ++vk)
                if (const auto k = static_cast<std::uint8_t>(vk); std::ranges::find(out, k) == out.end() && key_name(k) != "?") out.push_back(k);
        };
        add('A', 'Z');
        add('0', '9');
        add(0x70, 0x7B);
        add(1, 0x6F);
        add(0x88, 255);
        add(0x7C, 0x87);
        return out;
    }();
    return all;
}

bool must_have_one(std::size_t row) {
    const auto r = static_cast<PauseRow>(row);
    return r == PauseRow::PadUp || r == PauseRow::PadDown || r == PauseRow::KeyUp || r == PauseRow::KeyDown;
}

bool whole(float v) { return std::fabs(v - std::round(v)) < 0.01f; }

// How a slider is on the page: whole numbers where they do, times this.
float times(const SliderScale& s) { return s.unit == " s" ? 1.0f : s.shown; }
bool in_whole(const SliderScale& s) { return whole(s.low * times(s)) && whole(s.step * times(s)); }
// "Off" is no number of its own here: a list has room for the word.
bool as_list(const SliderScale& s) { return s.off_first; }

bool is_place(std::size_t row) {
    const Extra* e = extra_of(row);
    return e != nullptr && e->kind == Extra::Kind::Number && e->key.empty() && e->off_first;
}
// The widget's rows in their order: pick, size, across, down.
std::size_t place_row(bool down) {
    static const std::size_t first = [] {
        std::size_t i = 0;
        while (i < kPauseRowCount && !is_place(i)) ++i;
        return i;
    }();
    return first + (down ? 1 : 0);
}

bool by_hand(const Config& c) {
    const auto i = static_cast<std::size_t>(c.widget_moved);
    return c.widget_x[i] >= 0.0f && c.widget_y[i] >= 0.0f;
}

// Where the widget picked is, in % of the screen on the sliders' steps.
struct Place {
    float x, y;
};
Place place_of(const Config& c, NativeScreen screen) {
    const auto i = static_cast<std::size_t>(c.widget_moved);
    if (by_hand(c)) return {c.widget_x[i], c.widget_y[i]};
    const Config seen = preview_config(c, NativePreview::Picked);
    const WidgetLayout at = lay_widgets(screen.w, screen.h, gauge_box(screen.w, screen.h, c.hud_size, c.hud_x, c.hud_y), seen, widgets_on(seen));
    const auto pct = [](float v, float of) { return std::clamp(std::round(v / of * 200.0f) * 0.5f, 0.0f, 100.0f); };
    return {pct(at[i].x, screen.w), pct(at[i].y, screen.h)};
}
void put(Config& c, Place p) {
    const auto i = static_cast<std::size_t>(c.widget_moved);
    c.widget_x[i] = p.x;
    c.widget_y[i] = p.y;
}

NativeRow describe(std::size_t i) {
    NativeRow r;
    r.row = i;
    r.tab = pause_tab_of(i);
    r.heading = std::string(pause_heading(i));
    const PauseRowMeta m = pause_row_meta(static_cast<PauseRow>(i));
    r.label = std::string(m.label);
    PauseMenuState fresh;
    fresh.open_with(Config{});
    if (m.is_toggle) {
        r.kind = Kind::Switch;
        r.high.i = 1;
    } else if (m.is_pad_bind) {
        r.kind = Kind::List;
        for (const PadOption& p : kPads)
            if (p.bit != 0 || !must_have_one(i)) r.options.emplace_back(p.name);
    } else if (m.is_key_bind) {
        r.kind = Kind::List;
        for (const std::uint8_t k : keys())
            if (k != 0 || !must_have_one(i)) r.options.push_back(k == 0 ? "None" : key_name(k));
    } else if (is_place(i)) {
        r.kind = Kind::Decimal;
        r.label += " (%)";
        r.high.f = 100.0f;
        r.step.f = 0.5f;
        r.fresh.f = kBesideGauge;
        return r;
    } else if (const auto s = pause_slider(i)) {
        if (as_list(*s)) {
            r.kind = Kind::List;
            for (int slot = 0; slot <= s->slots; ++slot) {
                fresh.set_slider_slot(i, slot);
                r.options.push_back(fresh.value_label(i, true));
            }
            fresh.open_with(Config{});
        } else {
            const float t = times(*s), low = s->low * t, high = (s->low + s->step * static_cast<float>(s->slots)) * t;
            r.kind = in_whole(*s) ? Kind::Whole : Kind::Decimal;
            r.low = {static_cast<std::int32_t>(std::lround(low)), low};
            r.high = {static_cast<std::int32_t>(std::lround(high)), high};
            r.step = {std::max(1, static_cast<int>(std::lround(s->step * t))), s->step * t};
            if (s->unit == "%" || s->unit == " mph") r.label += s->unit == "%" ? " (%)" : " (mph)";
            if (s->unit == " s") r.label += " (ms)";
        }
    } else if (m.is_selector) {
        r.kind = Kind::List;
        const std::size_t n = fresh.selector_position(i).second;
        fresh.select(i);
        while (fresh.selector_position(i).first != 1) fresh.apply({PauseActionKind::Right, false});
        for (std::size_t k = 0; k < n; ++k) {
            r.options.push_back(fresh.value_label(i, true));
            fresh.apply({PauseActionKind::Right, false});
        }
        fresh.open_with(Config{});
    } else {
        r.kind = Kind::Action;
    }
    r.fresh = native_value(fresh, r, {});
    return r;
}

// A sentence with a button to press for it says how to use the other page; the throttle is what it is.
std::string plain(std::string_view text) {
    std::string out;
    for (std::size_t at = 0; at < text.size();) {
        auto end = text.find(". ", at);
        end = end == std::string_view::npos ? text.size() : end + 2;
        std::string_view one = text.substr(at, end - at);
        at = end;
        if (one.find("{dpad_lr}") != std::string_view::npos) continue;
        if (const auto t = one.find("{throttle}"); t != std::string_view::npos) {
            out.append(one.substr(0, t)).append("the throttle");
            one.remove_prefix(t + std::string_view("{throttle}").size());
        }
        out.append(one);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace

std::vector<NativeRow> native_rows() {
    std::vector<NativeRow> out;
    for (std::size_t i = 0; i < kPauseRowCount; ++i) {
        if (i == place_row(false)) {
            NativeRow r;
            r.row = kNativeByHand;
            r.tab = pause_tab_of(i);
            r.label = "Place It Yourself";
            r.high.i = 1;
            out.push_back(std::move(r));
        }
        out.push_back(describe(i));
    }
    return out;
}

NativeValue native_value(const PauseMenuState& st, const NativeRow& r, NativeScreen screen) {
    if (r.row == kNativeByHand) return {by_hand(st.values) ? 1 : 0, 0.0f};
    if (is_place(r.row)) {
        const Place p = place_of(st.values, screen);
        return {0, r.row == place_row(true) ? p.y : p.x};
    }
    const PauseRowMeta m = pause_row_meta(static_cast<PauseRow>(r.row));
    if (m.is_toggle) return {st.toggle_value(r.row) ? 1 : 0, 0.0f};
    if (m.is_bind()) {
        const int skip = must_have_one(r.row) ? 1 : 0;
        int at = 0;
        if (m.is_pad_bind) {
            const auto p = std::ranges::find(kPads, st.pad_bind(r.row), &PadOption::bit);
            at = p == std::end(kPads) ? 0 : static_cast<int>(p - std::begin(kPads));
        } else {
            const auto k = std::ranges::find(keys(), st.key_bind(r.row));
            at = k == keys().end() ? 0 : static_cast<int>(k - keys().begin());
        }
        return {std::max(0, at - skip), 0.0f};
    }
    if (const auto s = pause_slider(r.row)) {
        const int slot = st.slider_slot(r.row);
        if (as_list(*s)) return {slot, 0.0f};
        const float v = (s->low + s->step * static_cast<float>(slot)) * times(*s);
        return {static_cast<std::int32_t>(std::lround(v)), v};
    }
    if (m.is_selector) return {static_cast<std::int32_t>(st.selector_position(r.row).first) - 1, 0.0f};
    return {};
}

void native_change(PauseMenuState& st, const NativeRow& r, NativeValue to, NativeScreen screen) {
    if (r.row == kNativeByHand) {
        if ((to.i != 0) == by_hand(st.values)) return;
        put(st.values, to.i != 0 ? place_of(st.values, screen) : Place{-1.0f, -1.0f});
        st.dirty = true;
        return;
    }
    if (is_place(r.row)) {
        if (!std::isfinite(to.f)) return;
        Place p = place_of(st.values, screen);
        if (std::fabs(to.f - kBesideGauge) < 0.01f) p = {-1.0f, -1.0f};
        else (r.row == place_row(true) ? p.y : p.x) = std::clamp(std::round(to.f * 2.0f) * 0.5f, 0.0f, 100.0f);
        put(st.values, p);
        st.dirty = true;
        return;
    }
    const PauseRowMeta m = pause_row_meta(static_cast<PauseRow>(r.row));
    if (m.is_bind()) return;
    st.select(r.row);
    if (m.is_toggle) {
        if (st.toggle_value(r.row) != (to.i != 0)) st.apply({PauseActionKind::Right, false});
    } else if (const auto s = pause_slider(r.row)) {
        const float v = r.kind == Kind::Whole ? static_cast<float>(to.i) : to.f;
        if (as_list(*s)) st.set_slider_slot(r.row, to.i);
        else if (std::isfinite(v)) st.set_slider_slot(r.row, static_cast<int>(std::lround(std::clamp((v / times(*s) - s->low) / s->step, 0.0f, 1e6f))));
    } else if (m.is_selector) {
        const std::size_t n = st.selector_position(r.row).second;
        const auto want = static_cast<std::size_t>(std::clamp(to.i, 0, static_cast<int>(n) - 1)) + 1;
        for (std::size_t k = 0; k < n && st.selector_position(r.row).first != want; ++k) st.apply({PauseActionKind::Right, false});
    } else {
        st.apply({PauseActionKind::Accept, false});
    }
}

bool native_same(const NativeRow& r, NativeValue a, NativeValue b) {
    if (r.kind == Kind::Action) return true;
    return r.kind == Kind::Decimal ? std::fabs(a.f - b.f) < std::max(0.001f, r.step.f * 0.2f) : a.i == b.i;
}

std::string native_help(const PauseMenuState& st, const NativeRow& r, std::string_view notice) {
    std::string out;
    if (!notice.empty()) out.append(notice).append(" ");
    if (r.row == kNativeByHand) {
        out += "On: the widget picked stays where the two rows below put it. Off: it goes beside the gauge by itself.";
    } else {
        const PauseRowMeta m = pause_row_meta(static_cast<PauseRow>(r.row));
        const std::string first = plain(m.desc1), second = is_place(r.row) ? std::string{} : plain(m.desc2);
        out += first;
        if (!second.empty()) out.append(first.empty() ? "" : " ").append(second);
        constexpr std::string_view kIdle = " Does nothing with the other settings as they are.";
        if (!st.in_use(r.row) && out.size() + kIdle.size() <= kHelpBytes) out += kIdle;
    }
    if (out.size() > kHelpBytes) out.resize(kHelpBytes);
    return out;
}

NativePreview native_preview(std::size_t row) {
    if (row == kNativeByHand || is_place(row)) return NativePreview::Picked;
    switch (static_cast<PauseRow>(row)) {
        case PauseRow::Gauge:
        case PauseRow::HudSize:
        case PauseRow::HudX:
        case PauseRow::HudY:
        case PauseRow::SpeedUnit: return NativePreview::Gauge;
        default: break;
    }
    const Extra* e = extra_of(row);
    if (e == nullptr || e->tab != Extra::Tab::Widgets) return NativePreview::None;
    if (e->key.empty() && e->kind != Extra::Kind::Reset) return NativePreview::Picked;
    return e->section == "GAUGE" ? NativePreview::Gauge : NativePreview::Widgets;
}

Config preview_config(const Config& c, NativePreview what) {
    Config out = c;
    if (what != NativePreview::Picked) return out;
    bool* const on[kWidgetCount] = {&out.hud_shift_light, &out.hud_pedal_bars, &out.hud_boost_gauge, &out.hud_fuel_gauge, &out.hud_shift_preview,
                                    &out.hud_engine_sensors, &out.hud_drift_telemetry, &out.hud_gforce_globe, &out.hud_drag_timers};
    *on[static_cast<std::size_t>(c.widget_moved)] = true;
    return out;
}

NativeSession::NativeSession() : rows_(native_rows()), shown_(rows_.size()), help_(rows_.size()) {}

void NativeSession::open(PauseMenuState& st, NativeBackend& vise, NativeScreen screen) {
    picks_.clear();
    notice_.clear();
    changed_ms_ = 0;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].kind != Kind::Action) vise.set(i, shown_[i] = native_value(st, rows_[i], screen));
        if (std::string text = native_help(st, rows_[i], {}); text != help_[i]) vise.help(i, help_[i] = std::move(text));
        NativeValue gone;
        vise.poll(i, gone);  // what was changed before counts no more
    }
}

void NativeSession::take(PauseMenuState& st, const Pick& pick) {
    const NativeRow& r = rows_[pick.at];
    const bool pad = pause_row_meta(static_cast<PauseRow>(r.row)).is_pad_bind;
    const auto at = static_cast<std::size_t>(std::max(0, pick.to + (must_have_one(r.row) ? 1 : 0)));
    const std::uint32_t to = pad ? kPads[std::min(at, std::size(kPads) - 1)].bit : keys()[std::min(at, keys().size() - 1)];
    st.select(r.row);
    st.notice = {};
    if (to == (pad ? st.pad_bind(r.row) : st.key_bind(r.row))) return;
    if (to == 0) {
        st.apply({PauseActionKind::Clear, false});
    } else {
        st.capturing = true;
        if (pad) st.bind_pad(to);
        else st.bind_key(static_cast<std::uint8_t>(to));
    }
    noticed_ = pick.at;
    notice_ = std::string(st.notice);
}

// What VISE shows as the settings are now.
void NativeSession::level(PauseMenuState& st, NativeBackend& vise, NativeScreen screen) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].kind != Kind::Action && std::ranges::find(picks_, i, &Pick::at) == picks_.end()) {
            if (const NativeValue now = native_value(st, rows_[i], screen); !native_same(rows_[i], now, shown_[i]))
                vise.set(i, shown_[i] = now);
        }
        if (std::string text = native_help(st, rows_[i], noticed_ == i ? std::string_view(notice_) : std::string_view{}); text != help_[i])
            vise.help(i, help_[i] = std::move(text));
    }
}

void NativeSession::step(PauseMenuState& st, NativeBackend& vise, NativeScreen screen, std::uint64_t now, bool closing) {
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        NativeValue v;
        if (!vise.poll(i, v)) continue;
        if (rows_[i].kind != Kind::Action) shown_[i] = v;
        changed.push_back(i);
    }
    if (!changed.empty()) {
        notice_.clear();
        changed_ = changed.back();
        changed_ms_ = now;
        // Both of the widget's sliders beside the gauge at once: only the game's "Restore All" does that.
        const bool all = std::ranges::count_if(changed, [&](std::size_t i) {
                             return is_place(rows_[i].row) && native_same(rows_[i], shown_[i], rows_[i].fresh);
                         }) == 2;
        if (all) {
            picks_.clear();
            for (std::size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].kind != Kind::Action && rows_[i].row < kPauseRowCount) st.restore(rows_[i].row);
            const Config fresh;
            st.values.widget_x = fresh.widget_x;
            st.values.widget_y = fresh.widget_y;
            st.values.widget_scale = fresh.widget_scale;
        } else {
            for (const std::size_t i : changed) {
                if (rows_[i].row < kPauseRowCount && pause_row_meta(static_cast<PauseRow>(rows_[i].row)).is_bind()) {
                    std::erase_if(picks_, [&](const Pick& p) { return p.at == i; });
                    picks_.push_back({i, shown_[i].i, now});
                } else {
                    native_change(st, rows_[i], shown_[i], screen);
                }
            }
        }
    }
    if (!picks_.empty()) {
        const auto on = vise.focus();
        const auto done = [&](const Pick& p) {
            return closing || (vise.can_tell_focus() ? on && *on != p.at : now - p.since >= kPickMs);
        };
        std::vector<Pick> ready;
        std::ranges::copy_if(picks_, std::back_inserter(ready), done);
        std::erase_if(picks_, done);
        for (const Pick& p : ready) take(st, p);
        if (!ready.empty()) changed.push_back(ready.back().at);
    }
    if (!changed.empty()) level(st, vise, screen);
}

NativePreview NativeSession::preview(NativeBackend& vise, std::uint64_t now) const {
    if (const auto on = vise.focus(); on && *on < rows_.size()) return native_preview(rows_[*on].row);
    if (changed_ms_ == 0 || now - changed_ms_ >= kPreviewMs) return NativePreview::None;
    return native_preview(rows_[changed_].row);
}

}  // namespace mt
