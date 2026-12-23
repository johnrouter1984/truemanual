// The game's own letters and button pictures, which VISE reads from the game's files while it
// runs and puts into one picture (its "game atlas"). Asked for from a script tick until there.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <vise.h>

#include "core/game_text.hpp"

namespace mt::plugin {

struct GameAtlas {
    std::uint64_t key = 0;  // for the game's sprite native
    std::uint32_t texture = 0;
    float w = 0, h = 0;
    std::vector<AtlasFont> fonts;
    std::vector<std::pair<std::string, AtlasRect>> pictures;  // buttons (btn_a) and shapes (backdrop)

    const AtlasRect* find(std::string_view name) const {
        for (const auto& [n, r] : pictures)
            if (n == name) return &r;
        return nullptr;
    }
};

void game_atlas_install(const vise_host_api_v1* host);
void game_atlas_shutdown(const vise_host_api_v1* host);
// Null until it is there; then the same one for good. Any thread.
const GameAtlas* game_atlas();

}  // namespace mt::plugin
