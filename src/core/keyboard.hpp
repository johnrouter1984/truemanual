// The PC-key input mode (input = keyboard): shift up, shift down, the clutch,
// the manual/auto switch and the gauge's show/hide each on a key of their own, so a controller's extra
// buttons (Steam Input) can be mapped to them while the pad stays the game's.
// Keys are Windows virtual-key codes (US layout names); the plugin reads them,
// this decides what they do. One instance, one thread (the script tick).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/shift_input.hpp"

namespace mt {

namespace key {
inline constexpr std::uint8_t kMinus = 0xBD;     // VK_OEM_MINUS  -
inline constexpr std::uint8_t kEquals = 0xBB;    // VK_OEM_PLUS   =
inline constexpr std::uint8_t kLBracket = 0xDB;  // VK_OEM_4      [
inline constexpr std::uint8_t kRBracket = 0xDD;  // VK_OEM_6      ]
inline constexpr std::uint8_t k0 = '0';          // the 0 key above the letters (not the numpad)
}  // namespace key

// Which device the shift controls are read from; Auto: both at once.
enum class InputMode : std::uint8_t { Keyboard, Gamepad, Auto };
inline bool uses_keys(InputMode m) { return m != InputMode::Gamepad; }
inline bool uses_pad(InputMode m) { return m != InputMode::Keyboard; }

// A key's ini name → its virtual-key code: A-Z, 0-9, F1-F24, the punctuation
// keys - = [ ] \ ' , . / ` (not ; or #, which start an ini comment), named ones (SPACE, NUM1, ...) and
// the mouse's (MOUSE3 the wheel, MOUSE4 and MOUSE5 the side buttons); a few other spellings are taken too.
// Case-insensitive. nullopt for anything else.
std::optional<std::uint8_t> parse_key(std::string_view name);

// The name parse_key takes for a code, or "?".
std::string key_name(std::uint8_t vk);

struct KeyBindings {
    std::uint8_t up = key::kLBracket;
    std::uint8_t down = key::kRBracket;
    std::uint8_t clutch = key::kMinus;   // 0 = no clutch key
    std::uint8_t toggle = key::kEquals;  // manual/auto switch; 0 = none
    std::uint8_t gauge = key::k0;        // show/hide the gauge; 0 = none
    // The keys the game drives with. Not the mod's own: it tells by them what the driver wants
    // and swaps them where the triggers are swapped (input_drive_keys). 0 = left alone.
    std::uint8_t throttle = 'W';
    std::uint8_t brake = 'S';
    // Heavy trucks (truck_range_splitter): low / high range and the splitter; 0 = none.
    std::uint8_t range = 'L';
    std::uint8_t split = 'K';
    std::uint8_t park = 'P';  // P in the selector (real_auto_mode); 0 = none
};

// Which of the bound keys are down right now.
struct KeysDown {
    bool up = false, down = false, clutch = false, toggle = false, gauge = false;
};

// The next two are NativeTransmission's by 0xAuro (GPL-3.0-or-later).
// kb_soft_throttle: the throttle key gives only part of the throttle; pressed twice quickly, or again
// right after letting it go, all of it.
class SoftThrottle {
public:
    // The most throttle to give now, 1 = no limit.
    float step(bool enabled, bool down, float cap, std::uint64_t now);

private:
    bool was_ = false, full_ = false;
    std::uint64_t pressed_ = 0, released_ = 0;
};

// plane_throttle_hold: holds a plane's throttle. The switch turns it on at the preset and off again, the
// shift buttons move it by 10%; the brake, or the throttle pressed twice, ends it.
class PlaneHold {
public:
    struct In {
        bool toggle = false;     // the switch, just pressed
        std::int32_t steps = 0;  // shifts asked for
        float preset = 0.5f;
        bool gas = false, brake = false;
    };
    // The throttle held, 0 = none.
    float step(const In& in, std::uint64_t now);
    void reset() { *this = {}; }

private:
    bool on_ = false, gas_was_ = false;
    float at_ = 0.5f;
    std::uint64_t pressed_ = 0;
};

class KeyboardInput {
public:
    // One reading of the keys. A press shifts (manual, driving), switches
    // manual/auto (driving) or shows/hides the gauge (in a car, a gauge there);
    // the clutch is in while its key is held (manual, in a car). A key held
    // when it couldn't act does nothing until pressed again.
    ShiftOutput update(const KeysDown& keys, const ShiftContext& ctx);

private:
    KeysDown last_{};
};

}  // namespace mt
