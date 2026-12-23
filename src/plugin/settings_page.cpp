#include "plugin/settings_page.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "plugin/button_icons.hpp"
#include "plugin/game_atlas.hpp"
#include "plugin/vise_ui_bridge.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

using namespace look;
using icons::IconId;

const ViseUiBridge* bridge() {
    static ViseUiBridge b{};
    static const bool ok = [] {
        const HMODULE core = GetModuleHandleW(L"vise_core.dll");
        const auto get = core ? reinterpret_cast<GetUiBridgeFn>(
                                    reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_ui_bridge")))
                              : nullptr;
        return get != nullptr && get(&b, sizeof(b)) != 0 && b.size >= kUiBridgeAtlas && b.draw_game_atlas != nullptr;
    }();
    return ok ? &b : nullptr;
}

enum class Face { Plain, Condensed, Heavy };
enum class Align { Left, Right, Centre };

// A picture of a button: the game's own (Xbox), or one of ours.
struct Button {
    const char* game = nullptr;
    IconId ours;
};

class Painter {
public:
    Painter(const vise_draw_api_v1* d, float alpha)
        : d_(d), u_(scale(d->viewport_width, d->viewport_height)), alpha_(alpha), atlas_(game_atlas()), bridge_(bridge()) {}

    float width() const { return d_->viewport_width / u_; }
    float height() const { return d_->viewport_height / u_; }

    void backdrop() {
        const AtlasRect* r = atlas_ != nullptr ? atlas_->find("backdrop") : nullptr;
        // Its colours are the texels' middles. Also shows whether the game's picture can be drawn now.
        game_ = bridge_ != nullptr && r != nullptr &&
                bridge_->draw_game_atlas(bridge_->ctx, 0, 0, d_->viewport_width, d_->viewport_height,
                                         (static_cast<float>(r->x) + 0.5f) / atlas_->w, (static_cast<float>(r->y) + 0.5f) / atlas_->h,
                                         (static_cast<float>(r->x + r->w) - 0.5f) / atlas_->w,
                                         (static_cast<float>(r->y + r->h) - 0.5f) / atlas_->h, 1, 1, 1, alpha_) != 0;
        if (!game_) gradient(0, 0, width(), height(), rgb(124, 72, 122), rgb(68, 44, 78), VISE_GRADIENT_VERTICAL);
    }

    void rect(float x, float y, float w, float h, Color c, float round = 0) {
        const float x0 = std::round(x * u_), y0 = std::round(y * u_);
        const float x1 = std::max(x0 + 1.0f, std::round((x + w) * u_)), y1 = std::max(y0 + 1.0f, std::round((y + h) * u_));
        d_->draw_rect(d_->ctx, x0, y0, x1 - x0, y1 - y0, c.r, c.g, c.b, c.a * alpha_, round * u_);
    }

    void gradient(float x, float y, float w, float h, Color a, Color b, std::int32_t direction) {
        const float x0 = std::round(x * u_), y0 = std::round(y * u_);
        const float x1 = std::round((x + w) * u_), y1 = std::max(y0 + 1.0f, std::round((y + h) * u_));
        d_->draw_rect_gradient(d_->ctx, x0, y0, x1 - x0, y1 - y0, a.r, a.g, a.b, a.a * alpha_, b.r, b.g, b.b, b.a * alpha_,
                               direction);
    }

    // `cap_top`, `cap`: the top and height of its capitals. Returns its width.
    float text(std::string_view t, float x, float cap_top, float cap, Face face, float tracking, Color c,
               Align align = Align::Left) {
        const float w = measure(t, cap, face, tracking);
        if (align == Align::Right) x -= w;
        if (align == Align::Centre) x -= w * 0.5f;
        if (const AtlasFont* f = font(face, cap)) {
            sprites_.clear();
            Sprite ink;
            ink.r = c.r, ink.g = c.g, ink.b = c.b, ink.a = c.a * alpha_;
            layout_text(*f, t, x * u_, std::round(cap_top * u_), cap_scale(*f, cap * u_), tracking * u_, atlas_->w, atlas_->h,
                        ink, sprites_);
            for (const Sprite& s : sprites_)
                bridge_->draw_game_atlas(bridge_->ctx, s.x, s.y, s.w, s.h, s.u1, s.v1, s.u2, s.v2, s.r, s.g, s.b, s.a);
            return w;
        }
        const float px = cap * u_ / kCapShare;
        d_->draw_text_px(d_->ctx, x * u_, cap_top * u_ - px * kCapTopShare, sv(t), px, weight(face), c.r, c.g, c.b,
                         c.a * alpha_, VISE_TEXT_ALIGN_LEFT);
        return w;
    }

    float measure(std::string_view t, float cap, Face face, float tracking) {
        if (const AtlasFont* f = font(face, cap)) return text_width(*f, t, cap_scale(*f, cap * u_), tracking * u_) / u_;
        float w = 0, h = 0;
        d_->measure_text_px(d_->ctx, sv(t), cap * u_ / kCapShare, weight(face), &w, &h);
        return w / u_;
    }

    float button_width(const Button& b, float size) const {
        const AtlasRect* r = picture(b);
        return r != nullptr ? size * static_cast<float>(r->w) / static_cast<float>(atlas_->find("btn_a")->h) : size;
    }

    // `size`: how tall a round one is.
    void button(const Button& b, float x, float mid, float size) {
        if (const AtlasRect* r = picture(b)) {
            const float k = size / static_cast<float>(atlas_->find("btn_a")->h);
            sprite(*r, x, mid - static_cast<float>(r->h) * k * 0.5f, static_cast<float>(r->w) * k, static_cast<float>(r->h) * k,
                   {1, 1, 1});
        } else {
            icons::draw_icon(d_, b.ours, x * u_, (mid - size * 0.5f) * u_, size * u_, kText.r, kText.g, kText.b, alpha_);
        }
    }

    // The "<" or ">" of a choice, in a box `kArrow` wide.
    void arrow(bool right, float x, float mid, Color c) {
        if (const AtlasRect* r = game_ ? atlas_->find(right ? "arrow_right" : "arrow_left") : nullptr)
            sprite(*r, x, mid - kArrow * 0.5f, kArrow, kArrow, c);
        else
            text(right ? ">" : "<", x + kArrow * 0.5f, mid - kTextCap * 0.5f, kTextCap, Face::Plain, 0, c, Align::Centre);
    }

private:
    // Of VISE's own font (Segoe UI): the share of its size its capitals take, and their top.
    static constexpr float kCapShare = 0.526f, kCapTopShare = 0.285f;
    static std::int32_t weight(Face f) { return f == Face::Plain ? VISE_TEXT_WEIGHT_REGULAR : VISE_TEXT_WEIGHT_BOLD; }

    const AtlasFont* font(Face face, float cap) const {
        if (!game_) return nullptr;
        const std::string_view name = face == Face::Plain ? "plain" : face == Face::Condensed ? "condensed" : "heavy";
        const int i = pick_font(atlas_->fonts, name, cap * u_ / 0.7f);
        return i < 0 ? nullptr : &atlas_->fonts[static_cast<std::size_t>(i)];
    }
    const AtlasRect* picture(const Button& b) const {
        if (!game_ || b.game == nullptr || atlas_->find("btn_a") == nullptr || atlas_->find("btn_a")->h == 0) return nullptr;
        return atlas_->find(b.game);
    }
    void sprite(const AtlasRect& r, float x, float y, float w, float h, Color c) {
        const float aw = atlas_->w, ah = atlas_->h;
        bridge_->draw_game_atlas(bridge_->ctx, x * u_, y * u_, w * u_, h * u_, static_cast<float>(r.x) / aw,
                                 static_cast<float>(r.y) / ah, static_cast<float>(r.x + r.w) / aw,
                                 static_cast<float>(r.y + r.h) / ah, c.r, c.g, c.b, c.a * alpha_);
    }

    const vise_draw_api_v1* d_;
    float u_, alpha_;
    const GameAtlas* atlas_;
    const ViseUiBridge* bridge_;
    bool game_ = false;  // the game's picture can be drawn
    std::vector<Sprite> sprites_;
};

// ---- Buttons ----

struct Buttons {
    Button accept, back, adjust, fast_left, fast_right, throttle;
    bool two_fast;
};

Buttons buttons_of(PageInput in) {
    if (!in.gamepad)
        return {{nullptr, IconId::KeyEnter}, {nullptr, IconId::KeyEsc}, {nullptr, IconId::KeyArrowsLr},
                {nullptr, IconId::KeyShift}, {nullptr, IconId::KeyShift}, {nullptr, IconId::KeyW}, false};
    if (in.kind == 1)
        return {{nullptr, IconId::PsCross}, {nullptr, IconId::PsCircle}, {nullptr, IconId::PsDpadLr},
                {nullptr, IconId::PsL1}, {nullptr, IconId::PsR1}, {nullptr, IconId::PsR2}, true};
    if (in.kind == 2)
        return {{nullptr, IconId::SwitchB}, {nullptr, IconId::SwitchA}, {nullptr, IconId::SwitchDpadLr},
                {nullptr, IconId::SwitchL}, {nullptr, IconId::SwitchR}, {nullptr, IconId::SwitchZr}, true};
    return {{"btn_a", IconId::XboxA}, {"btn_b", IconId::XboxB}, {"btn_dpad_lr", IconId::XboxDpadLr},
            {"btn_lb", IconId::XboxLb}, {"btn_rb", IconId::XboxRb}, {"btn_rt", IconId::XboxRt}, true};
}

// ---- Parts ----

void slanted_tab(Painter& p, float x, float w) {
    constexpr int kBands = 6;
    for (int i = 0; i < kBands; ++i) {
        const auto n = static_cast<float>(i);
        p.rect(x - kTabSkew * (n + 0.5f) / kBands, kTabY + kTabH * n / kBands, w, kTabH / kBands, kText);
    }
}

void plain(Painter& p, std::string_view t, float x, float mid, Color c, Align a = Align::Left) {
    p.text(t, x, mid - kTextCap * 0.5f, kTextCap, Face::Plain, kTextTracking, c, a);
}

void toggle(Painter& p, float mid, bool on, Color c) {
    constexpr float kInset = 1.5f;
    const float x = kValueRight - kSwitchW, y = mid - kSwitchH * 0.5f;
    const auto pill = [&](float in, Color col) {
        p.rect(x + in, y + in, kSwitchW - in * 2, kSwitchH - in * 2, col, kSwitchH * 0.5f - in);
    };
    pill(0, kPartEdge);
    if (on) {
        pill(kInset, kPink);
    } else {
        pill(kInset, kSwitchOff);
        pill(kInset * 2, kPartEdge);
    }
    const float kx = on ? kValueRight - kKnobOn : x + kKnobOff, ring = kKnob + 2;
    p.rect(kx - ring * 0.5f, mid - ring * 0.5f, ring, ring, kPartEdge, ring * 0.5f);
    p.rect(kx - kKnob * 0.5f, mid - kKnob * 0.5f, kKnob, kKnob, kText, kKnob * 0.5f);
    plain(p, on ? "On" : "Off", x - kSwitchGap, mid, c, Align::Right);
}

void slider(Painter& p, float mid, float f, std::string_view value, Color c) {
    p.rect(kSliderX, mid - kSliderH * 0.5f, kSliderW, kSliderH, kPartEdge);
    const float fill = (kSliderW - 2) * std::clamp(f, 0.0f, 1.0f);
    if (fill > 0.5f) p.rect(kSliderX + 1, mid - kSliderH * 0.5f + 1, fill, kSliderH - 2, kPink);
    const float nx = std::clamp(kSliderX + 2 + fill - kNubW, kSliderX, kSliderX + kSliderW - kNubW);
    p.rect(nx, mid - kNubH * 0.5f - 1, kNubW, kNubH + 2, kPartEdge);
    p.rect(nx + 1, mid - kNubH * 0.5f, kNubW - 2, kNubH, kPink);
    plain(p, value, kValueRight, mid, c, Align::Right);
}

void choice(Painter& p, float mid, std::string_view word, std::size_t index, std::size_t count, Color c) {
    p.arrow(true, kValueRight - kArrowRight, mid, c);
    p.arrow(false, kValueRight - kArrowLeft, mid, c);
    plain(p, std::to_string(count), kValueRight - kTotalRight, mid, c, Align::Right);
    plain(p, "/", kValueRight - kSlashRight, mid, c, Align::Centre);
    const std::string i = std::to_string(index);
    plain(p, i, kValueRight - kIndexRight, mid, c, Align::Right);
    plain(p, word, kValueRight - kIndexRight - p.measure(i, kTextCap, Face::Plain, kTextTracking) - kChoiceGap, mid, c,
          Align::Right);
}

void row(Painter& p, const PauseMenuState& st, std::size_t i, float y, bool selected) {
    const float mid = y + kPitch * 0.5f;
    if (selected) {
        const float solid = kListW * 0.42f;
        p.rect(kListX, y, solid + 1, kBarH, kText);
        p.gradient(kListX + solid, y, kListW - solid, kBarH, kText, kBarEnd, VISE_GRADIENT_HORIZONTAL);
    }
    const Color c = selected ? kInk : kText;
    const PauseRowMeta meta = pause_row_meta(static_cast<PauseRow>(i));
    plain(p, meta.label, kTextX, mid, c);
    if (meta.is_toggle) toggle(p, mid, st.toggle_value(i), c);
    else if (meta.is_slider) slider(p, mid, st.slider_fraction(i), st.value_label(i, false), c);
    else if (meta.is_selector) {
        const auto [index, count] = st.selector_position(i);
        choice(p, mid, st.value_label(i, false), index, count, c);
    }
}

// The description: wrapped, {name} is a button's picture. Returns where its last line starts.
float body(Painter& p, std::string_view t, float cap_top, const Buttons& b) {
    const float space = p.measure(" ", kTextCap, Face::Plain, 0) + kTextTracking * 2;
    const float right = p.width() - kBodyRight;
    float x = kDetailX;
    while (!t.empty()) {
        const auto n = std::min(t.find(' '), t.size());
        std::string_view word = t.substr(0, n);
        t.remove_prefix(std::min(n + 1, t.size()));
        if (word.empty()) continue;
        std::array<const Button*, 2> pics{};
        std::string_view after;
        if (const auto close = word.find('}'); word.front() == '{' && close != std::string_view::npos) {
            const std::string_view name = word.substr(1, close - 1);
            after = word.substr(close + 1);
            word = {};
            if (name == "dpad_lr") pics = {&b.adjust, nullptr};
            else if (name == "throttle") pics = {&b.throttle, nullptr};
            else if (name == "fast_step") pics = {&b.fast_left, b.two_fast ? &b.fast_right : nullptr};
        }
        const std::string_view say = pics[0] != nullptr ? after : word;
        float w = p.measure(say, kTextCap, Face::Plain, kTextTracking);
        for (const Button* q : pics)
            if (q != nullptr) w += p.button_width(*q, kBodyButton) + 3;
        if (x > kDetailX && x + w > right) {
            x = kDetailX;
            cap_top += kBodyPitch;
        }
        float at = x;
        for (const Button* q : pics) {
            if (q == nullptr) continue;
            p.button(*q, at, cap_top + kTextCap * 0.5f, kBodyButton);
            at += p.button_width(*q, kBodyButton) + 3;
        }
        p.text(say, at, cap_top, kTextCap, Face::Plain, kTextTracking, kText);
        x += w + space;
    }
    return cap_top;
}

// One hint, its button's right edge at `right`. Returns the next one's.
float hint(Painter& p, float right, std::string_view word, std::initializer_list<const Button*> pics) {
    const float mid = kHintButtonTop + kHintButton * 0.5f;
    for (auto it = pics.end(); it != pics.begin();) {
        const Button& b = **--it;
        const float w = p.button_width(b, kHintButton);
        p.button(b, right - w, mid, kHintButton);
        right -= w + (it != pics.begin() ? 3.0f : kHintWordGap);
    }
    for (const auto& [dx, dy] : {std::pair{-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}})
        p.text(word, right + dx * kHintOutline, kHintCapTop + dy * kHintOutline, kHintCap, Face::Heavy, kHintTracking, kOutline,
               Align::Right);
    return right - p.text(word, right, kHintCapTop, kHintCap, Face::Heavy, kHintTracking, kText, Align::Right) - kHintPairGap;
}

}  // namespace

std::span<const Item> settings_items() {
    static const auto items = [] {
        std::vector<Item> out;
        for (std::size_t i = 0; i < kPauseRowCount; ++i) {
            switch (static_cast<PauseRow>(i)) {
                case PauseRow::StartManual: out.push_back({"GEARBOX"}); break;
                case PauseRow::IdleCreep: out.push_back({"REALISM"}); break;
                case PauseRow::Gauge: out.push_back({"GAUGE"}); break;
                case PauseRow::CheckUpdates: out.push_back({"MOD"}); break;
                default: break;
            }
            out.push_back({{}, i});
        }
        return out;
    }();
    return items;
}

void draw_settings_page(const vise_draw_api_v1* d, const PauseMenuState& st, std::size_t first, PageInput input, float alpha) {
    Painter p(d, alpha);
    p.backdrop();
    p.text("MANUAL TRANSMISSION", kTitleX, kTitleCapTop, kTitleCap, Face::Condensed, kTitleTracking, kText);
    const float tab_x = kListX + kTabSkew, tab_w = p.measure("SETTINGS", kTabCap, Face::Condensed, kTabTracking) + kTabPad;
    slanted_tab(p, tab_x, tab_w);
    p.text("SETTINGS", tab_x + kTabTextX, kTabCapTop, kTabCap, Face::Condensed, kTabTracking, kInk);
    p.text("v" MT_VERSION, tab_x + tab_w + 16, kTabCapTop + 2, 14, Face::Plain, kTextTracking, kFaint);

    // The lines, then the rows: the highlight covers its own.
    const auto items = settings_items();
    const std::size_t end = end_shown(items, first);
    float y = kListTop;
    for (std::size_t i = first; i < end; y += items[i++].height()) {
        if (!items[i].heading.empty()) continue;
        p.rect(kListX, y + kBarH, kListW, 1, kLine);
        p.rect(kListX, y + kBarH + 1, kListW, 1, kLine2);
    }
    y = kListTop;
    for (std::size_t i = first; i < end; y += items[i++].height()) {
        if (items[i].heading.empty()) row(p, st, items[i].row, y, items[i].row == st.selected);
        else p.text(items[i].heading, kTitleX, y + kHeadCapTop, kHeadCap, Face::Condensed, kHeadTracking, kText);
    }

    const float total = height_of(items, 0, items.size()), room = kListBottom - kListTop;
    if (total > room) {
        const float h = kThumbBottom - kThumbTop, len = h * room / total;
        // By what the last screenful starts at, so the thumb reaches the end.
        const std::size_t last = first_shown(items, 0, kPauseRowCount - 1);
        const float most = std::max(1.0f, height_of(items, 0, last));
        const float at = kThumbTop + (h - len) * std::min(1.0f, height_of(items, 0, first) / most);
        p.rect(kThumbX, at, kThumbW, len, kThumb, kThumbW * 0.5f);
    }
    const auto count = [&](std::string_view t, float x, Color c) {
        return x + p.text(t, x, kCounterCapTop, kTextCap, Face::Plain, 0, c) + kCounterGap;
    };
    count(std::to_string(kPauseRowCount), count("/", count(std::to_string(st.selected + 1), kCounterX, kText), kFaint), kFaint);

    const PauseRowMeta meta = pause_row_meta(static_cast<PauseRow>(st.selected));
    const Buttons b = buttons_of(input);
    p.text(meta.title, kDetailX, kDetailCapTop, kDetailCap, Face::Condensed, kHeadTracking, kText);
    const float rule = std::min(kRuleW, p.width() - 24 - kDetailX);
    p.rect(kDetailX, kRuleY, kRuleSolid, kRuleH, kPink);
    p.gradient(kDetailX + kRuleSolid, kRuleY, rule - kRuleSolid, kRuleH, kPink, {kPink.r, kPink.g, kPink.b, 0},
               VISE_GRADIENT_HORIZONTAL);
    const float after = body(p, meta.desc1, kBodyCapTop, b);
    body(p, meta.desc2, after + kBodyPitch * 1.5f, b);

    float x = hint(p, p.width() - kHintRight, "BACK", {&b.back});
    if (meta.is_slider || meta.is_selector) x = hint(p, x, "ADJUST", {&b.adjust});
    else x = hint(p, x, "SELECT", {&b.accept});
    if (meta.is_slider) {
        if (b.two_fast) hint(p, x, "FAST STEP", {&b.fast_left, &b.fast_right});
        else hint(p, x, "FAST STEP", {&b.fast_left});
    }
}

}  // namespace mt::plugin
