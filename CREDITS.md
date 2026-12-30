# Credits

- **Manual-6** by **jackonick**: https://github.com/jackonick/Manual-6 (GPL-3.0-or-later).
  The original idea, behaviour, controls and all game research (function, offsets, drive states, natives,
  controller layout) come from Manual-6 and its SPEC.md. Reference commit: `b81bb192aa336523c74605e4d77ef92b6b6534c8`.
  Manual-6 in turn credits VIctory for its hook code. The gauge follows Manual-6's `extras/larp-gauge`.
- **VISE** (VI Script Extender) by **letilav0**: https://github.com/letilav0/VISE (MIT). Plugin host, hooks,
  native calls, overlay, the game UI atlas. SDK pinned to `v0.9.8` (`3e5177ef8791db513c12c6522a041d66af00e963`).
  The settings page follows the measurements of the game's Settings page in VISE's UI kit (`src/core/settings_look.hpp`).
  `src/plugin/vise_ui_bridge.hpp` mirrors a struct from VISE's `core/include/vise/dx12_imgui_overlay.hpp`.
- **NativeTransmission** by **0xAuro**: https://github.com/0xAuro/NativeTransmission (GPL-3.0-or-later). Engine wear,
  stalling, idle creep, the throttle cut on upshifts, the steady reverse lights, rolling with the clutch in, the
  pause menu settings page, reading pads through GameInput and the idea of the update and VISE version checks are
  adapted from it (reference commit `3c81721`, later v0.4.1), with the natives they use.
  From its v0.6.2 (`3fbe764`): the P R N D automatic, launch control, line lock, traction and stability control,
  clutch bite, rev limiters, engine and Jake braking, truck ranges, exhaust pops, burble, flames and smoke, free rev
  and turbo sound, and the widgets beside the gauge.
  From its v0.8.0 and after (`36e9640`): launch control and the limiter on the engine itself, the exhaust's echo,
  the soft throttle key, the plane's throttle hold, automatic while armed and finding GameInput in a cut import table,
  the settings as a page of the game's own menu with the gauge and widgets shown as they are placed, and the handbrake
  held in P and for launch control.
  From its v0.9.0 (`e042a73`): S after D, holding a gear to the redline and when to hurry a shift, the choice of button
  for the switch with hands-off, and all of DriveLab's below. From its pull request 122 (`a088d68`): the rev limiter
  from the car's own peak, no downshift sound while braking in gear, and slide protection on the throttle only.
  - Its PlayStation pad reader (`src/plugin/sony_hid.hpp`) is adapted from **@nickolasdeluca**'s.
  - Its button pictures (`src/plugin/button_icons.hpp`) are **Kenney** Input Prompts (CC0) and by **@thyaguster** (MIT).
- **Kerosene** by **ACDevkit**: https://github.com/ACDevkit/Kerosene (MIT). Through NativeTransmission: the
  drivetrain, the lookups in the game's data (`src/plugin/vehicle_ecs.cpp`), the hooks inside the game's functions
  (`src/plugin/mid_hooks.cpp`), launch control, burble, exhaust flames and smoke, boost and engine readings, and the
  truck ideas. It credits **VIper Manual Transmission** (GPL-3.0-or-later) for drivetrain research.
- **DriveLab** by the **DriveLab contributors**: https://codefloe.com/eswrg1243124srg/DriveLab (MIT). Through
  NativeTransmission: the exhaust's volume, the real-world gearing and power of 176 cars (`src/core/vehicle_tunes_data.hpp`),
  the traction control wheel by wheel, the drift assist, the triggers' feedback, the tires' heat and rear-wheel steering.
- **SafetyHook** by **cursey**: https://github.com/cursey/safetyhook (BSL-1.0), with **Zydis** and **Zycore** by
  the **Zyantific** authors: https://github.com/zyantific/zydis (MIT). The hooks inside the game's functions.
  Pinned to `v0.6.9`. The release zip includes their licenses.
- **MinHook** by **Tsuda Kageyu**: https://github.com/TsudaKageyu/minhook (BSD-2-Clause). Inline hooks on the
  runner's SDL3.dll ([D3](docs/decisions/0003-input-path.md) path B). Pinned to `v1.3.4`
  (`c3fcafdc10146beb5919319d0683e44e3c30d537`). BSD-2 asks for its copyright notice and license to ship with
  the binary: the release zip must include it.
- **Roboto Condensed** by the **Roboto Project Authors**: https://github.com/googlefonts/roboto-classic (SIL Open
  Font License 1.1, [licenses/RobotoCondensed-OFL.txt](licenses/RobotoCondensed-OFL.txt)). The gauge's lettering:
  three weights, cut down to the characters shown, inside the plugin (`tools/make_gauge_fonts.py`).
- **doctest** (MIT), unit tests only, not shipped.

This project is a port of Manual-6. If you share it, keep this file and the GPL license with it.
