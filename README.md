

# True Manual Transmission (VISE plugin):
A drop-in manual gearbox for GTA VI

 **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control), with many features taken from [0xAuro/NativeTransmission](https://github.com/0xAuro/NativeTransmission). (I recommend trying that mod aswell, you will probably find that it is better) this mod changes the way you shift to be more like a sim, it has a much stricter clutch (shifts fail if you do not use it, and a gear grinding sound plays), LT is always brake, and you need to shift into reverse and then use it with RT. added a neutral gear and an ACC style gauge. has an in game settings menu and full keyboard support

## Features

on by default:
- clutch on LB, your engine can stall, and it takes damage from bad shifts
- the car creeps when idling in gear
- the car stays in whatever gear it was left in
- brake holds the car while you are on the gas, so you can do burnouts and donuts

off by default, turn them on in the settings menu or in the .ini:
- P R N D mode for automatic, LT is still always brake
- launch control, line lock, traction control and stability control
- clutch bite point, slower falling revs, soft or hard rev limiter, stronger engine braking
- low range and split gears for trucks, and jake brake
- exhaust pops, burble, flames and smoke
- widgets next to the gauge: shift light, pedals, boost, fuel, next gear revs, engine temps, drift, g-force and drag timers

## Controls

| | controller | keyboard |
|---|---|---|
| shift up | X | [ |
| shift down | B | ] |
| clutch | LB | - |
| manual / automatic | press both shift buttons together | = |
| show / hide gauge | hold down on the d-pad and press B | 0 |

it starts in automatic, so switch to manual first. in reverse RT or W drives and LT or S brakes. to start a stalled car hold the clutch and the gas. you can change all of these in the settings menu, its in the pause menu under VISE Plugins

## Requirements

- A runner VISE supports
  ([VISE's list](https://github.com/letilav0/VISE#install-30-seconds)).
- **[VISE](https://github.com/letilav0/VISE/releases/latest)**, 0.9.8 or newer, installed beside the runner exe.
- Game build 1.0.2.1.
- For the gauge: `enable_overlay = true` in `vise.ini`. Without it the gearbox works, but there is no gauge or settings page.

## Install

1. Download `ManualTransmission.asi` and `ManualTransmission.ini` from the
   [latest release](https://github.com/johnrouter1984/truemanual/releases/latest).
2. Drag both files into VISE's `plugins\` folder, next to your runner

## Updating

You only need to replace the .asi file, if i make big changes to the .ini i will specify in the release notes. your old .ini will still work, any new settings missing from it just stay on their defaults

## License and credits

GPL-3.0-or-later, the same as Manual-6, whose design, game research and SPEC this project is based on. The VISE
plugin port is by [MonolithBI](https://github.com/MonolithBI/Eq-Transmission-control). Many realism features and in game menu are adapted from https://github.com/0xAuro/NativeTransmission, and a lot of the optional features come from [Kerosene](https://github.com/ACDevkit/Kerosene) by ACDevkit through it
See [CREDITS.md](CREDITS.md). 
No game files or game code are included.
