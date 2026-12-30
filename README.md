

# True Manual Transmission (VISE plugin):
A drop-in manual gearbox for GTA VI

 **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control), with many features taken from [0xAuro/NativeTransmission](https://github.com/0xAuro/NativeTransmission). (I recommend trying that mod aswell, you will probably find that it is better) this mod changes the way you shift to be more like a sim, it has an optional much stricter clutch (shifts fail if you do not use it, and a gear grinding sound plays), LT is always brake, and you need to shift into reverse and then use it with RT. added a neutral gear and an ACC style gauge. has an in game settings menu and full keyboard support


## Controls

| | controller | keyboard |
|---|---|---|
| shift up | X | [ |
| shift down | B | ] |
| clutch | LB | - |
| automatic > PRND > manual | press both shift buttons together | = |
| show / hide gauge | hold down on the d-pad and press B | 0 |
| truck low / high range | hold the clutch and press d-pad up | L |
| truck splitter | hold the clutch and press d-pad right | K |
| park (PRND only) | shift down past R | P |



## Requirements

- A runner VISE supports
  ([VISE's list](https://github.com/letilav0/VISE#install-30-seconds)).
- Latest **[VISE](https://github.com/letilav0/VISE/releases/latest)**, installed beside the runner exe.
- Game build 1.0.2.1.
- For the gauge: `enable_overlay = true` in `vise.ini`. Without it the gearbox works, but there is no gauge or settings page.

## Install

1. Download `ManualTransmission.asi` and `ManualTransmission.ini` from the
   [latest release](https://github.com/johnrouter1984/truemanual/releases/latest).
2. Drag both files into VISE's `plugins\` folder, next to your runner


## License and credits

GPL-3.0-or-later, the same as Manual-6, whose design, game research and SPEC this project is based on. The VISE
plugin port is by [MonolithBI](https://github.com/MonolithBI/Eq-Transmission-control). Many realism features and in game menu are adapted from https://github.com/0xAuro/NativeTransmission, and a lot of the optional features come from [Kerosene](https://github.com/ACDevkit/Kerosene) by ACDevkit through it
See [CREDITS.md](CREDITS.md). 
No game files or game code are included.
