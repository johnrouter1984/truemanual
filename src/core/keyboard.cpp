#include "core/keyboard.hpp"

#include <array>

namespace mt {
namespace {

struct Punct {
    char c;
    std::uint8_t vk;
};

constexpr std::array<Punct, 10> kPunct{{
    {'-', key::kMinus}, {'=', key::kEquals}, {'[', key::kLBracket}, {']', key::kRBracket},
    {'\\', 0xDC}, {'\'', 0xDE}, {',', 0xBC}, {'.', 0xBE}, {'/', 0xBF}, {'`', 0xC0},
}};

struct Named {
    std::string_view name;
    std::uint8_t vk;
};

constexpr std::array<Named, 34> kNamed{{
    {"SPACE", 0x20},   {"TAB", 0x09},      {"CAPS", 0x14},      {"LSHIFT", 0xA0},    {"RSHIFT", 0xA1},
    {"LCTRL", 0xA2},   {"RCTRL", 0xA3},    {"LALT", 0xA4},      {"RALT", 0xA5},      {"INSERT", 0x2D},
    {"DELETE", 0x2E},  {"HOME", 0x24},     {"END", 0x23},       {"PAGEUP", 0x21},    {"PAGEDOWN", 0x22},
    {"ARROWUP", 0x26}, {"ARROWDOWN", 0x28}, {"ARROWLEFT", 0x25}, {"ARROWRIGHT", 0x27}, {"NUM0", 0x60},
    {"NUM1", 0x61},    {"NUM2", 0x62},     {"NUM3", 0x63},      {"NUM4", 0x64},      {"NUM5", 0x65},
    {"NUM6", 0x66},    {"NUM7", 0x67},     {"NUM8", 0x68},      {"NUM9", 0x69},      {"NUM*", 0x6A},
    {"NUM+", 0x6B},    {"NUM-", 0x6D},     {"NUM.", 0x6E},      {"NUM/", 0x6F},
}};

char upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

}  // namespace

std::optional<std::uint8_t> parse_key(std::string_view name) {
    for (const auto& n : kNamed) {
        if (n.name.size() != name.size()) continue;
        bool same = true;
        for (std::size_t i = 0; i < name.size(); ++i) same = same && upper(name[i]) == n.name[i];
        if (same) return n.vk;
    }
    if (name.size() == 1) {
        const char c = upper(name[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return static_cast<std::uint8_t>(c);
        for (const auto& p : kPunct) {
            if (p.c == c) return p.vk;
        }
        return std::nullopt;
    }
    if ((name.size() == 2 || name.size() == 3) && upper(name[0]) == 'F') {
        int n = 0;
        for (const char c : name.substr(1)) {
            if (c < '0' || c > '9') return std::nullopt;
            n = n * 10 + (c - '0');
        }
        if (n >= 1 && n <= 24 && name[1] != '0') return static_cast<std::uint8_t>(0x70 + n - 1);  // VK_F1..
    }
    return std::nullopt;
}

std::string key_name(std::uint8_t vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x70 + 1);
    for (const auto& p : kPunct) {
        if (p.vk == vk) return std::string(1, p.c);
    }
    for (const auto& n : kNamed) {
        if (n.vk == vk) return std::string(n.name);
    }
    return "?";
}

ShiftOutput KeyboardInput::update(const KeysDown& keys, const ShiftContext& ctx) {
    ShiftOutput out;
    const bool up = keys.up && !last_.up;
    const bool down = keys.down && !last_.down;
    const bool toggle = keys.toggle && !last_.toggle;
    const bool gauge = keys.gauge && !last_.gauge;
    last_ = keys;
    out.gauge_toggled = gauge && ctx.in_car && ctx.gauge && !ctx.menu;

    if (ctx.driving && ctx.manual && !ctx.menu) {
        if (up) out.shift += 1;
        if (down) out.shift -= 1;
    }
    out.toggled = ctx.driving && toggle && !ctx.menu;
    out.clutch = keys.clutch && ctx.manual && ctx.clutch && ctx.in_car;
    return out;
}

}  // namespace mt
