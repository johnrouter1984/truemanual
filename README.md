

# True Manual Transmission (VISE plugin):
A drop-in manual gearbox for GTA VI

 **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control) this mod changes the way you shift to be more like a sim. LT is always brake, and you need to shift into reverse and then use it with RT. added a neutral gear and an ACC style gauge. Clutch is off by default so you can still use LB for the weapon wheel.





## Requirements

- A runner VISE supports
  ([VISE's list](https://github.com/letilav0/VISE#install-30-seconds)).
- **[VISE](https://github.com/letilav0/VISE/releases/latest)**, 0.9.8 or newer, installed beside the runner exe.
- Game build 1.0.2.1.
- For the gauge: `enable_overlay = true` in `vise.ini`. Without it the gearbox works, but there is no gauge or settings page.

## Install

1. Download `ManualTransmission.asi` and `ManualTransmission.ini` from the
   [latest release](https://github.com/johnrouter1984/Eq-Transmission-control-truebrake/releases/latest).
2. Drag both files into VISE's `plugins\` folder, next to your runner


Settings are in the game's pause menu, under **VISE Plugins > Manual Transmission**, and in `ManualTransmission.ini` (buttons and keys only there).

- **Realism:** engine wear from redlining and bad downshifts (on), stalling (off), idle creep (off)
- **Input:** controller and keyboard at the same time, Xbox and PlayStation pads
- **Updates:** checks GitHub for a newer release when the game starts and tells you on screen. It never downloads anything, and can be turned off


## License and credits

GPL-3.0-or-later, the same as Manual-6, whose design, game research and SPEC this project is based on. The VISE
plugin port is by [MonolithBI](https://github.com/MonolithBI/Eq-Transmission-control) See [CREDITS.md](CREDITS.md). No game files or game code are included.
