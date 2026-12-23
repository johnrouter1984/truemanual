// The game's own Settings page: its sizes, places and colours, and what of a list shows.
//
// Measured on the game's screens by VISE's UI kit (scripts/lib/ui_kit_look.luau and
// ui_kit_page.luau; MIT, letilav0), in pixels of a 1041 high window as there.
#pragma once

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>

namespace mt::look {

struct Color {
    float r, g, b, a = 1.0f;
};
constexpr Color rgb(int r, int g, int b, float a = 1.0f) {
    return {static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a};
}
inline constexpr Color kText = rgb(249, 249, 249), kInk = rgb(32, 32, 44), kPink = rgb(253, 138, 180);
inline constexpr Color kPartEdge = rgb(37, 34, 47), kSwitchOff = rgb(255, 255, 255, 0.3f), kBarEnd = rgb(110, 107, 114);
inline constexpr Color kLine = rgb(255, 255, 255, 0.2f), kLine2 = rgb(255, 255, 255, 0.07f);
inline constexpr Color kFaint = rgb(255, 255, 255, 0.45f), kThumb = rgb(255, 255, 255, 0.22f), kOutline = rgb(2, 2, 4);

inline constexpr float kRefHeight = 1041.0f;
inline constexpr float kTitleX = 33, kTitleCapTop = 32, kTitleCap = 25, kTitleTracking = 0.35f;
inline constexpr float kTabY = 74, kTabH = 34, kTabCapTop = 82, kTabCap = 18, kTabTextX = 11.4f, kTabPad = 30, kTabSkew = 3,
                       kTabTracking = 0.5f;
// More than one tab: LB and RB either side of them.
inline constexpr float kTabsX = 80, kTabGap = 5, kTabLeftX = 33, kTabEndGap = 12, kTabButton = 30, kTabMid = 90.5f;
inline constexpr Color kTabFill = rgb(255, 255, 255, 0.09f);
inline constexpr float kListX = 32, kListW = 929, kListTop = 138, kListBottom = 800, kPitch = 66, kBarH = 65, kTextX = 49;
inline constexpr float kTextCap = 17, kTextTracking = 0.9f;
inline constexpr float kHeadH = 91, kHeadCapTop = 49, kHeadCap = 24, kHeadTracking = 1.1f;
inline constexpr float kValueRight = kListX + kListW - 33;
inline constexpr float kSwitchW = 62, kSwitchH = 28, kKnob = 19, kSwitchGap = 26, kKnobOn = 16, kKnobOff = 17;
inline constexpr float kArrow = 27.2f, kArrowRight = 19.5f, kArrowLeft = 56.1f, kTotalRight = 88, kSlashRight = 122,
                       kIndexRight = 148, kChoiceGap = 22;
inline constexpr float kSliderX = kValueRight - 263, kSliderW = 181, kSliderH = 13, kNubW = 5, kNubH = 17;
inline constexpr float kThumbX = kListX + kListW + 8, kThumbW = 8, kThumbTop = 168, kThumbBottom = 790;
inline constexpr float kCounterX = 35, kCounterCapTop = 839, kCounterGap = 18.5f;
inline constexpr float kDetailX = kListX + kListW + 209, kDetailCapTop = 187, kDetailCap = 24, kRuleY = 228, kRuleH = 2,
                       kRuleSolid = 227, kRuleW = 710, kBodyCapTop = 262, kBodyPitch = 37, kBodyRight = 54, kBodyButton = 29;
inline constexpr float kHintRight = 39, kHintCapTop = 991, kHintCap = 17, kHintButton = 30, kHintButtonTop = 985,
                       kHintWordGap = 10.5f, kHintPairGap = 17, kHintOutline = 1.5f, kHintTracking = 1.3f;
inline constexpr float kBackHitW = 120;

// Screen pixels per reference pixel. As the game: by the height. On a screen so narrow that the
// detail beside the list would have no room (4:3), by the width.
inline float scale(float vw, float vh) { return std::min(vh / kRefHeight, vw / (kDetailX + 380.0f)); }

// One entry of the list: a heading, or a row (its number).
struct Item {
    std::string_view heading;  // empty for a row
    std::size_t row = 0;
    float height() const { return heading.empty() ? kPitch : kHeadH; }
};

inline float height_of(std::span<const Item> items, std::size_t from, std::size_t to) {
    float h = 0.0f;
    for (std::size_t i = from; i < to && i < items.size(); ++i) h += items[i].height();
    return h;
}

// The first entry to show so that `row` is in view, moving as little as can be from `first`,
// and with the heading just over it when it is at the top.
inline std::size_t first_shown(std::span<const Item> items, std::size_t first, std::size_t row) {
    std::size_t at = 0;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].heading.empty() && items[i].row == row) at = i;
    if (at < first) first = at;
    if (first == at && at > 0 && !items[at - 1].heading.empty()) first = at - 1;
    while (first < at && height_of(items, first, at + 1) > kListBottom - kListTop) ++first;
    return first;
}

// One past the last entry shown: entries show whole or not at all.
inline std::size_t end_shown(std::span<const Item> items, std::size_t first) {
    float h = 0.0f;
    while (first < items.size() && h + items[first].height() <= kListBottom - kListTop + 0.5f) h += items[first++].height();
    return first;
}

}  // namespace mt::look
