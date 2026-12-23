// Draws the settings page as the game draws its own: its measured layout (core
// settings_look.hpp), its font and its button pictures. Until those are there, the same layout
// in VISE's font. The overlay thread.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include <vise.h>

#include "core/pause_menu_logic.hpp"
#include "core/settings_look.hpp"

namespace mt::plugin {

std::span<const look::Item> settings_items(std::size_t tab);

// The tab at a place (reference pixels), as last drawn; -1 = none. The overlay thread.
int settings_tab_at(float x, float y);

struct PageInput {
    bool gamepad = false;
    std::uint8_t kind = 0;  // 0 Xbox, 1 PlayStation, 2 Switch
};

void draw_settings_page(const vise_draw_api_v1* d, const PauseMenuState& st, std::size_t first, PageInput input, float alpha);

}  // namespace mt::plugin
