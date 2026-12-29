// The settings as a page of the game's own Settings screen (core/native_page.hpp), with VISE 1.2.0
// and later. Where VISE has no such pages, pause_menu.cpp draws its own.
#pragma once

#include "core/native_page.hpp"

namespace mt::plugin {

// Opens it with the settings in `st`. False: not to be had, draw the other page. The next five are for one
// thread at a time (pause_menu's lock).
bool native_settings_open(PauseMenuState& st, NativeScreen screen);
bool native_settings_active();

struct NativeFrame {
    bool closed = false;                         // just now
    NativePreview preview = NativePreview::None;  // what the row the player is on is about
};
// Takes what was changed into `st`, which it marks dirty. Once a frame; `leave`: for the
// last time, open or not.
NativeFrame native_settings_step(PauseMenuState& st, NativeScreen screen, bool leave = false);
void native_settings_shutdown();

}  // namespace mt::plugin
