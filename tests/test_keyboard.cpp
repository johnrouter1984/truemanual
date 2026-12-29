#include <doctest/doctest.h>

#include "core/config.hpp"
#include "core/keyboard.hpp"

using namespace mt;

namespace {

constexpr ShiftContext kManual{true, true, true};
constexpr ShiftContext kAuto{true, true, false};
constexpr ShiftContext kParked{false, true, true};  // in a car, gearbox not found (yet)
constexpr ShiftContext kOnFoot{false, false, true};

KeysDown up() { return {true, false, false, false}; }
KeysDown down() { return {false, true, false, false}; }
KeysDown clutch() { return {false, false, true, false}; }
KeysDown toggle() { return {false, false, false, true}; }
KeysDown gauge() { return {false, false, false, false, true}; }

constexpr ShiftContext kInCarGauge{false, true, false, true};  // in a car, automatic, gearbox not found
constexpr ShiftContext kOnFootGauge{false, false, false, true};
constexpr ShiftContext kNoGauge{true, true, true, false};

}  // namespace

TEST_CASE("key names: letters, digits, F keys and punctuation, both ways") {
    CHECK(parse_key("[") == key::kLBracket);
    CHECK(parse_key("]") == key::kRBracket);
    CHECK(parse_key("-") == key::kMinus);
    CHECK(parse_key("=") == key::kEquals);
    CHECK(parse_key("q") == 'Q');
    CHECK(parse_key("7") == '7');
    CHECK(parse_key("F1") == 0x70);
    CHECK(parse_key("f24") == 0x87);
    CHECK_FALSE(parse_key("F25"));
    CHECK_FALSE(parse_key("F0"));
    CHECK_FALSE(parse_key("F01"));
    CHECK_FALSE(parse_key(""));
    CHECK_FALSE(parse_key("LB"));
    CHECK_FALSE(parse_key("!"));
    for (const char* n : {"[", "]", "-", "=", "\\", "'", ",", ".", "/", "`", "A", "Z", "0", "9", "F1", "F12", "F24"})
        CHECK(key_name(*parse_key(n)) == n);
    CHECK(key_name(0) == "?");
}

TEST_CASE("a key press shifts once in manual while driving") {
    KeyboardInput k;
    CHECK(k.update(up(), kManual).shift == 1);
    CHECK(k.update(up(), kManual).shift == 0);  // still held: no repeat
    CHECK(k.update({}, kManual).shift == 0);
    CHECK(k.update(down(), kManual).shift == -1);
    CHECK(k.update({}, kManual).shift == 0);
    CHECK(k.update(up(), kManual).shift == 1);
}

TEST_CASE("shift keys do nothing in automatic or out of the car") {
    KeyboardInput k;
    CHECK(k.update(up(), kAuto).shift == 0);
    CHECK(k.update({}, kAuto).shift == 0);
    CHECK(k.update(down(), kOnFoot).shift == 0);
    // Held through switching to manual: nothing until pressed again.
    CHECK(k.update(down(), kManual).shift == 0);
    CHECK(k.update({}, kManual).shift == 0);
    CHECK(k.update(down(), kManual).shift == -1);
}

TEST_CASE("the toggle key switches manual/auto once per press, while driving") {
    KeyboardInput k;
    CHECK(k.update(toggle(), kAuto).toggled);
    CHECK_FALSE(k.update(toggle(), kManual).toggled);  // held
    CHECK_FALSE(k.update({}, kManual).toggled);
    CHECK_FALSE(k.update(toggle(), kOnFoot).toggled);
    CHECK_FALSE(k.update({}, kParked).toggled);
    CHECK_FALSE(k.update(toggle(), kParked).toggled);
}

TEST_CASE("the clutch is in while its key is held, in manual, in a car") {
    KeyboardInput k;
    CHECK(k.update(clutch(), kManual).clutch);
    CHECK(k.update(clutch(), kManual).clutch);
    CHECK(k.update(clutch(), kParked).clutch);  // in a car, gearbox not found yet
    CHECK_FALSE(k.update(clutch(), kAuto).clutch);
    CHECK_FALSE(k.update(clutch(), kOnFoot).clutch);
    CHECK_FALSE(k.update({}, kManual).clutch);
}

TEST_CASE("clutch held while shifting: both") {
    KeyboardInput k;
    const auto o = k.update({true, false, true, false}, kManual);
    CHECK(o.shift == 1);
    CHECK(o.clutch);
}

TEST_CASE("ini: pad and keyboard by default, the keys [ ] - = 0") {
    const auto r = parse_config("");
    CHECK(r.config.input == InputMode::Auto);
    CHECK(r.config.keys.up == key::kLBracket);
    CHECK(r.config.keys.down == key::kRBracket);
    CHECK(parse_config("use_clutch = true\n").config.keys.clutch == key::kMinus);
    CHECK(r.config.keys.toggle == key::kEquals);
    CHECK(r.config.keys.gauge == key::k0);
}

TEST_CASE("ini: input mode and keys") {
    const auto r = parse_config("input = Gamepad\nkey_up = e\nkey_down = q\nkey_clutch = off\nkey_toggle = =\n");
    CHECK(r.warnings.empty());
    CHECK(r.config.input == InputMode::Gamepad);
    CHECK(r.config.keys.up == 'E');
    CHECK(r.config.keys.down == 'Q');
    CHECK(r.config.keys.clutch == 0);
    CHECK(r.config.keys.toggle == key::kEquals);
    CHECK(r.config.keys.gauge == key::k0);

    const auto bad = parse_config("input = mouse\nkey_up = off\nkey_down = LB\n");
    CHECK(bad.warnings.size() == 3);
    CHECK(bad.config.input == InputMode::Auto);
    CHECK(parse_config("input = keyboard\n").config.input == InputMode::Keyboard);
    CHECK(parse_config("input = auto\n").config.input == InputMode::Auto);
    CHECK(bad.config.keys.up == key::kLBracket);
    CHECK(bad.config.keys.down == key::kRBracket);
}

TEST_CASE("ini: keys that share a key fall back to [ ] - = 0") {
    for (const char* text : {"key_up = ]\n", "key_clutch = [\n", "key_toggle = -\n", "key_gauge = =\n"}) {
        const auto r = parse_config(std::string("use_clutch = true\n") + text);
        CHECK(r.warnings.size() == 1);
        CHECK(r.config.keys.up == key::kLBracket);
        CHECK(r.config.keys.down == key::kRBracket);
        CHECK(r.config.keys.clutch == key::kMinus);
        CHECK(r.config.keys.toggle == key::kEquals);
    }
    CHECK(parse_config("key_clutch = off\nkey_toggle = off\nkey_gauge = off\n").warnings.empty());
    CHECK(parse_config("key_gauge = F5\n").config.keys.gauge == 0x74);
}

TEST_CASE("the gauge key shows/hides the gauge once per press, whenever the player sits in a car") {
    KeyboardInput k;
    CHECK(k.update(gauge(), kInCarGauge).gauge_toggled);  // no hold-DOWN needed, any mode
    CHECK_FALSE(k.update(gauge(), kInCarGauge).gauge_toggled);  // held
    CHECK_FALSE(k.update({}, kInCarGauge).gauge_toggled);
    CHECK(k.update(gauge(), kManual).gauge_toggled == false);  // kManual: no gauge registered
    CHECK_FALSE(k.update({}, kOnFootGauge).gauge_toggled);
    CHECK_FALSE(k.update(gauge(), kOnFootGauge).gauge_toggled);
    CHECK_FALSE(k.update({}, kNoGauge).gauge_toggled);
    CHECK_FALSE(k.update(gauge(), kNoGauge).gauge_toggled);
}

TEST_CASE("no key shifts or switches with the phone or a menu open") {
    KeyboardInput k;
    ShiftContext menu{true, true, true, true, true};
    CHECK(k.update(up(), menu).shift == 0);
    CHECK(k.update(up(), kManual).shift == 0);  // still held as it closes
    CHECK_FALSE(k.update(toggle(), menu).toggled);
    CHECK_FALSE(k.update(gauge(), menu).gauge_toggled);
    k.update({}, kManual);
    CHECK(k.update(up(), kManual).shift == 1);
}

TEST_CASE("every key with a name reads back as itself") {
    int named = 0;
    for (int vk = 1; vk < 256; ++vk) {
        const auto name = key_name(static_cast<std::uint8_t>(vk));
        if (name == "?") continue;
        ++named;
        CHECK(parse_key(name) == static_cast<std::uint8_t>(vk));
    }
    CHECK(named == 26 + 10 + 24 + 10 + 37);
    CHECK(parse_key("space") == 0x20);
}

TEST_CASE("keyboard: the mouse's buttons and other spellings") {
    CHECK(parse_key("mouse4") == 0x05);
    CHECK(key_name(0x05) == "MOUSE4");
    CHECK(parse_key("XButton2") == 0x06);
    CHECK(parse_key("mb3") == 0x04);
    CHECK(parse_key("PgUp") == 0x21);
    CHECK(parse_key("Left") == 0x25);
    CHECK_FALSE(parse_key("mouse1"));
    CHECK_FALSE(parse_key("mouse9"));
}

TEST_CASE("keyboard: the key for P gives way to all others") {
    CHECK(parse_config("").config.keys.park == 'P');
    CHECK(parse_config("key_up = P\n").config.keys.park == 0);
    CHECK(parse_config("key_up = P\n").warnings.empty());
    CHECK(parse_config("key_park = L\n").config.keys.park == 0);
    CHECK(parse_config("key_park = off\n").config.keys.park == 0);
    CHECK(parse_config("key_park = MB5\n").config.keys.park == 0x06);
}

TEST_CASE("keyboard: the soft throttle") {
    SoftThrottle t;
    CHECK(t.step(false, true, 0.45f, 1000) == 1.0f);
    CHECK(t.step(true, false, 0.45f, 1100) == 1.0f);
    CHECK(t.step(true, true, 0.45f, 2000) == doctest::Approx(0.45f));
    CHECK(t.step(true, true, 0.45f, 9000) == doctest::Approx(0.45f));
    CHECK(t.step(true, false, 0.45f, 9010) == 1.0f);
    CHECK(t.step(true, true, 0.45f, 9100) == 1.0f);  // right again: all of it
    CHECK(t.step(true, true, 0.45f, 19000) == 1.0f);
    (void)t.step(true, false, 0.45f, 19010);
    CHECK(t.step(true, true, 0.45f, 19100) == doctest::Approx(0.45f));
    (void)t.step(true, false, 0.45f, 19200);
    CHECK(t.step(true, true, 0.01f, 25000) == doctest::Approx(0.20f));
}

TEST_CASE("a plane's throttle hold") {
    PlaneHold p;
    const auto step = [&](PlaneHold::In in, std::uint64_t now) { return p.step(in, now); };
    CHECK(step({}, 1000) == 0.0f);
    CHECK(step({.toggle = true}, 1010) == doctest::Approx(0.5f));
    CHECK(step({}, 1020) == doctest::Approx(0.5f));
    CHECK(step({.steps = 1}, 1030) == doctest::Approx(0.6f));
    for (int i = 0; i < 9; ++i) (void)step({.steps = 1}, 1040);
    CHECK(step({}, 1050) == 1.0f);
    CHECK(step({.brake = true}, 1060) == 0.0f);
    CHECK(step({.steps = -1}, 1070) == 0.0f);
    CHECK(step({.steps = 1}, 1080) == doctest::Approx(0.5f));
    for (int i = 0; i < 3; ++i) CHECK(step({.steps = -1}, 1090) > 0.0f);
    CHECK(step({.steps = -1}, 1090) == 0.0f);
    CHECK(step({.toggle = true}, 2000) > 0.0f);
    CHECK(step({.gas = true}, 3000) > 0.0f);  // once: more throttle for now
    (void)step({}, 3100);
    CHECK(step({.gas = true}, 3200) == 0.0f);
}
