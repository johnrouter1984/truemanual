// The mod's drawing callbacks, registered with VISE's register_hud when it is right to.
//
// VISE looks once, as soon as every plugin is loaded, whether one of them draws. If so it puts its
// hooks into the game's DirectX 12 calls, even next to a frame generation runner (Tequila, VODKA),
// where that can leave the picture standing still. With nobody drawing yet it keeps its hands off,
// and VISE Menu draws what is registered later in a window of its own over the game. So with VISE
// Menu there and a VISE that can do that, the callbacks wait until the game has loaded.
#pragma once

#include <string>

#include <vise.h>

namespace mt::plugin {

// Before the first overlay_add. `overlay_draw`: VISE has that capability. `plugins`: the plugins folder.
void overlay_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& plugins);
// Has `draw` called on every frame of the overlay, from now or from when the game has loaded. False:
// there is no overlay, or VISE refused.
bool overlay_add(vise_hud_fn draw);
// Takes it back. Once this returns, it is not called any more.
void overlay_remove(vise_hud_fn draw);
void overlay_shutdown();

}  // namespace mt::plugin
