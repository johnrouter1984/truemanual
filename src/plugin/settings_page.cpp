#include "plugin/settings_page.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "core/keyboard.hpp"
#include "core/pad.hpp"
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

// A picture of a button: the game's own (Xbox), one of ours, or a key's cap with its name.
struct Button {
    const char* game = nullptr;
    IconId ours = IconId::Count;
    std::string cap{};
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

    float button_width(const Button& b, float size) {
        const AtlasRect* r = picture(b);
        if (r == nullptr && b.ours == IconId::Count)
            return std::max(size, measure(b.cap, size * kCapText, Face::Condensed, kTabTracking) + size * 0.6f);
        return r != nullptr ? size * static_cast<float>(r->w) / static_cast<float>(atlas_->find("btn_a")->h) : size;
    }

    // `size`: how tall a round one is.
    void button(const Button& b, float x, float mid, float size, float a = 1.0f) {
        if (const AtlasRect* r = picture(b)) {
            const float k = size / static_cast<float>(atlas_->find("btn_a")->h);
            sprite(*r, x, mid - static_cast<float>(r->h) * k * 0.5f, static_cast<float>(r->w) * k, static_cast<float>(r->h) * k,
                   {1, 1, 1, a});
        } else if (b.ours == IconId::Count) {
            const float w = button_width(b, size);
            rect(x, mid - size * 0.5f, w, size, {kText.r, kText.g, kText.b, a}, size * 0.2f);
            text(b.cap, x + w * 0.5f, mid - size * kCapText * 0.5f, size * kCapText, Face::Condensed, kTabTracking,
                 {kInk.r, kInk.g, kInk.b, a}, Align::Centre);
        } else {
            icons::draw_icon(d_, b.ours, x * u_, (mid - size * 0.5f) * u_, size * u_, kText.r, kText.g, kText.b, a * alpha_);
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
    static constexpr float kCapText = 0.5f;  // a cap's letters by its height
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

// The picture of one pad button.
Button pad_picture(std::uint32_t bit, std::uint8_t kind) {
    struct Row {
        std::uint32_t bit;
        IconId xbox, ps, sw;
        const char *ps_name, *sw_name;
    };
    using enum IconId;
    static constexpr Row kRows[] = {
        {button::kA, XboxA, PsCross, SwitchB, "", ""},
        {button::kB, XboxB, PsCircle, SwitchA, "", ""},
        {button::kX, XboxX, PsSquare, SwitchY, "", ""},
        {button::kY, SwitchY, PsTriangle, XboxX, "", ""},
        {button::kLB, XboxLb, PsL1, SwitchL, "", ""},
        {button::kRB, XboxRb, PsR1, SwitchR, "", ""},
        {button::kUp, XboxDpadDown, PsDpadDown, SwitchDpadDown, "", ""},
        {button::kDown, XboxDpadDown, PsDpadDown, SwitchDpadDown, "", ""},
        {button::kLeft, XboxDpadDown, PsDpadDown, SwitchDpadDown, "", ""},
        {button::kRight, XboxDpadDown, PsDpadDown, SwitchDpadDown, "", ""},
        {button::kLS, Count, Count, Count, "L3", "LS"},
        {button::kRS, Count, Count, Count, "R3", "RS"},
        {button::kView, Count, Count, Count, "SHARE", "MINUS"},
        {button::kMenu, Count, Count, Count, "OPTIONS", "PLUS"},
    };
    for (const Row& r : kRows) {
        if (r.bit != bit) continue;
        if (kind == 1) return {nullptr, r.ps, r.ps_name};
        if (kind == 2) return {nullptr, r.sw, r.sw_name};
        static constexpr std::pair<std::uint32_t, const char*> kGame[] = {
            {button::kA, "btn_a"}, {button::kB, "btn_b"}, {button::kX, "btn_x"}, {button::kY, "btn_y"},
            {button::kLB, "btn_lb"}, {button::kRB, "btn_rb"}, {button::kLS, "btn_l3"}, {button::kRS, "btn_r3"},
            {button::kUp, "btn_dpad_up"}, {button::kDown, "btn_dpad_down"}, {button::kLeft, "btn_dpad_left"},
            {button::kRight, "btn_dpad_right"}, {button::kView, "btn_view"}, {button::kMenu, "btn_menu"}};
        Button b{nullptr, r.xbox, std::string(button_name(bit))};
        for (const auto& [g, name] : kGame)
            if (g == bit) b.game = name;
        return b;
    }
    return {nullptr, Count, "?"};
}

Button key_picture(std::uint8_t vk) {
    static constexpr std::pair<std::uint8_t, const char*> kNames[] = {
        {0x26, "UP"}, {0x28, "DOWN"}, {0x25, "LEFT"}, {0x27, "RIGHT"}, {0x21, "PG UP"}, {0x22, "PG DN"},
        {0xA0, "L SHIFT"}, {0xA1, "R SHIFT"}, {0xA2, "L CTRL"}, {0xA3, "R CTRL"}, {0xA4, "L ALT"}, {0xA5, "R ALT"}};
    for (const auto& [k, name] : kNames)
        if (k == vk) return {nullptr, IconId::Count, name};
    std::string name = key_name(vk);
    if (name.starts_with("NUM")) name.insert(3, " ");
    if (name.starts_with("MOUSE")) name.insert(5, " ");
    return {nullptr, IconId::Count, name};
}

struct Buttons {
    Button accept, back, adjust, clear, tab_left, tab_right, throttle;
};

Buttons buttons_of(PageInput in) {
    if (!in.gamepad)
        return {{nullptr, IconId::KeyEnter}, {nullptr, IconId::KeyEsc}, {nullptr, IconId::KeyArrowsLr},
                {nullptr, IconId::Count, "DEL"}, key_picture('Q'), key_picture('E'), {nullptr, IconId::KeyW}};
    const auto pad = [&](std::uint32_t bit) { return pad_picture(bit, in.kind); };
    const Button lr = in.kind == 1   ? Button{nullptr, IconId::PsDpadLr}
                      : in.kind == 2 ? Button{nullptr, IconId::SwitchDpadLr}
                                     : Button{"btn_dpad_lr", IconId::XboxDpadLr};
    const Button rt = in.kind == 1   ? Button{nullptr, IconId::PsR2}
                      : in.kind == 2 ? Button{nullptr, IconId::SwitchZr}
                                     : Button{"btn_rt", IconId::XboxRt};
    return {pad(button::kA), pad(button::kB), lr, pad(button::kX), pad(button::kLB), pad(button::kRB), rt};
}

// ---- Parts ----

void slanted_tab(Painter& p, float x, float w, Color c) {
    constexpr int kBands = 6;
    for (int i = 0; i < kBands; ++i) {
        const auto n = static_cast<float>(i);
        p.rect(x - kTabSkew * (n + 0.5f) / kBands, kTabY + kTabH * n / kBands, w, kTabH / kBands, c);
    }
}

constexpr std::string_view kTabs[kPauseTabCount] = {"SETTINGS", "CONTROLS", "DRIVING", "EXHAUST", "WIDGETS"};
std::array<std::pair<float, float>, kPauseTabCount> g_tabs{};  // left and right, as last drawn

void tabs(Painter& p, std::size_t selected, const Buttons& b) {
    p.button(b.tab_left, kTabLeftX, kTabMid, kTabButton);
    float x = kTabsX;
    for (std::size_t i = 0; i < kPauseTabCount; ++i) {
        const float w = p.measure(kTabs[i], kTabCap, Face::Condensed, kTabTracking) + kTabPad;
        slanted_tab(p, x, w, i == selected ? kText : kTabFill);
        p.text(kTabs[i], x + kTabTextX, kTabCapTop, kTabCap, Face::Condensed, kTabTracking, i == selected ? kInk : kText);
        g_tabs[i] = {x, x + w};
        x += w + kTabGap;
    }
    x += kTabEndGap;
    p.button(b.tab_right, x, kTabMid, kTabButton);
    p.text("v" MT_VERSION, x + p.button_width(b.tab_right, kTabButton) + 18, kTabCapTop + 2, 14, Face::Plain, kTextTracking, kFaint);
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

// What a row's button or key is set to, or that it waits for a new one.
void bound(Painter& p, const PauseMenuState& st, std::size_t i, float mid, bool waiting, std::uint8_t kind, Color c) {
    if (waiting) {
        plain(p, "Press a " + std::string(st.pad_bind(i) != 0 || pause_row_meta(static_cast<PauseRow>(i)).is_pad_bind ? "button" : "key") +
                     "...  " + std::to_string(st.capture_left), kValueRight, mid, c, Align::Right);
        return;
    }
    const std::uint32_t pad = st.pad_bind(i);
    const std::uint8_t key = st.key_bind(i);
    if (pad == 0 && key == 0) {
        plain(p, "None", kValueRight, mid, c, Align::Right);
        return;
    }
    const Button b = pad != 0 ? pad_picture(pad, kind) : key_picture(key);
    const float x = kValueRight - p.button_width(b, kHintButton);
    p.button(b, x, mid, kHintButton, c.a);
    // The D-pad's picture hardly shows which way.
    const std::string_view way = pad == button::kUp ? "Up" : pad == button::kDown ? "Down" : pad == button::kLeft ? "Left" : pad == button::kRight ? "Right" : "";
    plain(p, way, x - 12, mid, c, Align::Right);
}

void row(Painter& p, const PauseMenuState& st, std::size_t i, float y, bool selected, std::uint8_t kind) {
    const float mid = y + kPitch * 0.5f;
    if (selected) {
        const float solid = kListW * 0.42f;
        p.rect(kListX, y, solid + 1, kBarH, kText);
        p.gradient(kListX + solid, y, kListW - solid, kBarH, kText, kBarEnd, VISE_GRADIENT_HORIZONTAL);
    }
    Color c = selected ? kInk : kText;
    if (!st.in_use(i)) c.a = kFaint.a;  // does nothing as things are set
    const PauseRowMeta meta = pause_row_meta(static_cast<PauseRow>(i));
    plain(p, meta.label, kTextX, mid, c);
    if (meta.is_toggle) toggle(p, mid, st.toggle_value(i), c);
    else if (meta.is_slider) slider(p, mid, st.slider_fraction(i), st.value_label(i, false), c);
    else if (meta.is_selector) {
        const auto [index, count] = st.selector_position(i);
        choice(p, mid, st.value_label(i, false), index, count, c);
    } else if (meta.is_bind()) {
        bound(p, st, i, mid, selected && st.capturing, kind, c);
    }
}

// The description: wrapped, {name} is a button's picture. Returns where its last line starts.
float body(Painter& p, std::string_view t, float cap_top, const Buttons& b, Color c = kText) {
    const float space = p.measure(" ", kTextCap, Face::Plain, 0) + kTextTracking * 2;
    const float right = p.width() - kBodyRight;
    float x = kDetailX;
    while (!t.empty()) {
        const auto n = std::min(t.find(' '), t.size());
        std::string_view word = t.substr(0, n);
        t.remove_prefix(std::min(n + 1, t.size()));
        if (word.empty()) continue;
        const Button* pic = nullptr;
        std::string_view after;
        if (const auto close = word.find('}'); word.front() == '{' && close != std::string_view::npos) {
            const std::string_view name = word.substr(1, close - 1);
            after = word.substr(close + 1);
            word = {};
            pic = name == "dpad_lr" ? &b.adjust : &b.throttle;
        }
        const std::string_view say = pic != nullptr ? after : word;
        const float pic_w = pic != nullptr ? p.button_width(*pic, kBodyButton) + 3 : 0.0f;
        const float w = pic_w + p.measure(say, kTextCap, Face::Plain, kTextTracking);
        if (x > kDetailX && x + w > right) {
            x = kDetailX;
            cap_top += kBodyPitch;
        }
        const float at = x + pic_w;
        if (pic != nullptr) p.button(*pic, x, cap_top + kTextCap * 0.5f, kBodyButton);
        p.text(say, at, cap_top, kTextCap, Face::Plain, kTextTracking, c);
        x += w + space;
    }
    return cap_top;
}

// One hint, its button's right edge at `right`. Returns the next one's.
float hint(Painter& p, float right, std::string_view word, const Button& b) {
    const float w = p.button_width(b, kHintButton);
    p.button(b, right - w, kHintButtonTop + kHintButton * 0.5f, kHintButton);
    right -= w + kHintWordGap;
    for (const auto& [dx, dy] : {std::pair{-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}})
        p.text(word, right + dx * kHintOutline, kHintCapTop + dy * kHintOutline, kHintCap, Face::Heavy, kHintTracking, kOutline,
               Align::Right);
    return right - p.text(word, right, kHintCapTop, kHintCap, Face::Heavy, kHintTracking, kText, Align::Right) - kHintPairGap;
}

}  // namespace

std::span<const Item> settings_items(std::size_t tab) {
    static const auto items = [] {
        std::array<std::vector<Item>, kPauseTabCount> out;
        for (std::size_t i = 0; i < kPauseRowCount; ++i) {
            auto& list = out[pause_tab_of(i)];
            if (const Extra* e = extra_of(i); e != nullptr && !e->section.empty()) list.push_back({e->section});
            switch (static_cast<PauseRow>(i)) {
                case PauseRow::StartManual: list.push_back({"GEARBOX"}); break;
                case PauseRow::IdleCreep: list.push_back({"REALISM"}); break;
                case PauseRow::Gauge: list.push_back({"GAUGE"}); break;
                case PauseRow::CheckUpdates: list.push_back({"MOD"}); break;
                case PauseRow::Input: list.push_back({"GENERAL"}); break;
                case PauseRow::PadUp: list.push_back({"CONTROLLER"}); break;
                case PauseRow::KeyUp: list.push_back({"KEYBOARD"}); break;
                default: break;
            }
            list.push_back({{}, i});
        }
        return out;
    }();
    return items[tab];
}

int settings_tab_at(float x, float y) {
    if (y < kTabY || y > kTabY + kTabH) return -1;
    for (std::size_t i = 0; i < g_tabs.size(); ++i)
        if (x >= g_tabs[i].first && x < g_tabs[i].second) return static_cast<int>(i);
    return -1;
}

void draw_settings_page(const vise_draw_api_v1* d, const PauseMenuState& st, std::size_t first, PageInput input, float alpha) {
    Painter p(d, alpha);
    p.backdrop();
    p.text("MANUAL TRANSMISSION", kTitleX, kTitleCapTop, kTitleCap, Face::Condensed, kTitleTracking, kText);
    const Buttons b = buttons_of(input);
    const std::size_t tab = pause_tab_of(st.selected);
    tabs(p, tab, b);

    // The lines, then the rows: the highlight covers its own.
    const auto items = settings_items(tab);
    const auto [low, high] = pause_tab_rows(tab);
    const std::size_t end = end_shown(items, first);
    float y = kListTop;
    for (std::size_t i = first; i < end; y += items[i++].height()) {
        if (!items[i].heading.empty()) continue;
        p.rect(kListX, y + kBarH, kListW, 1, kLine);
        p.rect(kListX, y + kBarH + 1, kListW, 1, kLine2);
    }
    y = kListTop;
    for (std::size_t i = first; i < end; y += items[i++].height()) {
        if (items[i].heading.empty()) row(p, st, items[i].row, y, items[i].row == st.selected, input.kind);
        else p.text(items[i].heading, kTitleX, y + kHeadCapTop, kHeadCap, Face::Condensed, kHeadTracking, kText);
    }

    const float total = height_of(items, 0, items.size()), room = kListBottom - kListTop;
    if (total > room) {
        const float h = kThumbBottom - kThumbTop, len = h * room / total;
        // By what the last screenful starts at, so the thumb reaches the end.
        const std::size_t last = first_shown(items, 0, high - 1);
        const float most = std::max(1.0f, height_of(items, 0, last));
        const float at = kThumbTop + (h - len) * std::min(1.0f, height_of(items, 0, first) / most);
        p.rect(kThumbX, at, kThumbW, len, kThumb, kThumbW * 0.5f);
    }
    const auto count = [&](std::string_view t, float x, Color c) {
        return x + p.text(t, x, kCounterCapTop, kTextCap, Face::Plain, 0, c) + kCounterGap;
    };
    count(std::to_string(high - low), count("/", count(std::to_string(st.selected - low + 1), kCounterX, kText), kFaint), kFaint);

    const PauseRowMeta meta = pause_row_meta(static_cast<PauseRow>(st.selected));
    p.text(meta.title, kDetailX, kDetailCapTop, kDetailCap, Face::Condensed, kHeadTracking, kText);
    const float rule = std::min(kRuleW, p.width() - 24 - kDetailX);
    p.rect(kDetailX, kRuleY, kRuleSolid, kRuleH, kPink);
    p.gradient(kDetailX + kRuleSolid, kRuleY, rule - kRuleSolid, kRuleH, kPink, {kPink.r, kPink.g, kPink.b, 0},
               VISE_GRADIENT_HORIZONTAL);
    if (st.capturing) {
        const float after = body(p, meta.is_pad_bind ? "Press the new button on your controller." : "Press the new key on your keyboard.",
                                 kBodyCapTop, b);
        body(p, "To keep the old one, just wait.", after + kBodyPitch * 1.5f, b);
        return;
    }
    float y2 = body(p, meta.desc1, kBodyCapTop, b);
    if (!meta.desc2.empty()) y2 = body(p, meta.desc2, y2 + kBodyPitch * 1.5f, b);
    if (!st.notice.empty()) body(p, st.notice, y2 + kBodyPitch * 1.5f, b, kPink);

    float x = hint(p, p.width() - kHintRight, "BACK", b.back);
    if (meta.is_slider || meta.is_selector) x = hint(p, x, "ADJUST", b.adjust);
    else x = hint(p, x, meta.is_bind() ? "CHANGE" : "SELECT", b.accept);
    if (st.can_clear(st.selected)) hint(p, x, meta.is_bind() ? "CLEAR" : "DEFAULT", b.clear);
}

}  // namespace mt::plugin
