

# True Manual Transmission (VISE plugin):
A drop-in manual gearbox for GTA VI

 **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control), with many features taken from [0xAuro/NativeTransmission](https://github.com/0xAuro/NativeTransmission). (I recommend trying that mod aswell, you will probably find that it is better) this mod changes the way you shift to be more like a sim, it has an optional much stricter clutch (shifts fail if you do not use it, and a gear grinding sound plays), LT is always brake, and you need to shift into reverse and then use it with RT. added a neutral gear and an ACC style gauge. has an in game settings menu and full keyboard support

## Features

on by default:
- clutch on LB, but you dont need it to shift. it slips a bit as you let it out
- your engine takes damage from bad shifts
- revs fall slower while you shift
- the car creeps when idling in gear
- the car stays in whatever gear it was left in
- 3 modes to switch between: automatic, PRND automatic, and manual
- brake lights stay on when you are stopped in automatic
- the clutch button is the games again while you have a gun out
- brake holds the car while you are on the gas, so you can do burnouts and donuts

off by default, turn them on in the settings menu or in the .ini:
- needing the clutch to shift, and stalling
- going back to 1st when you stop
- S for sport in PRND
- launch control, line lock, traction control and stability control
- soft or hard rev limiter, stronger engine braking
- low range and split gears for trucks, and jake brake
- exhaust pops, burble, flames and smoke, only on cars with an engine upgrade unless you turn on every car. they echo in tunnels
- louder exhaust
- drift assist, and the controller triggers buzz when your tires slip or the brakes lock
- real world tunes, 176 cars get the gearing and power of the real car they are based on
- tires that heat up and lose grip when you slide, and rear wheel steering on the cars that have it in real life
- goes into automatic while you have a gun out, then back to manual
- soft throttle for keyboard, and throttle hold for planes
- widgets next to the gauge: shift light, pedals, boost, fuel, next gear revs, engine temps, drift, g-force and drag timers. on the newest VISE you can see where they go while you move them in the settings menu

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
