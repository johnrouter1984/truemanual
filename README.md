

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
- 3 modes to switch between: automatic, P R N D automatic, and manual
- brake lights stay on when you are stopped in automatic
- the clutch button is the games again while you have a gun out
- brake holds the car while you are on the gas, so you can do burnouts and donuts

off by default, turn them on in the settings menu or in the .ini:
- needing the clutch to shift, and stalling
- going back to 1st when you stop
- S for sport in P R N D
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
| automatic > P R N D > manual | press both shift buttons together | = |
| show / hide gauge | hold down on the d-pad and press B | 0 |
| truck low / high range | hold the clutch and press d-pad up | L |
| truck splitter | hold the clutch and press d-pad right | K |
| park (P R N D only) | shift down past R | P |

it starts in automatic, so switch twice to get to manual. you can also pick which mode the game starts in with "Starting Mode" in the settings. in reverse RT or W drives and LT or S brakes. to start a stalled car press the gas in 1st, N or R, or hold the clutch and the gas if you have the clutch set to needed. you can change all of these in the settings menu, its in the pause menu under VISE Plugins

### How to use the optional stuff

most of these are off by default, turn them on first in the DRIVING tab of the settings menu

**needing the clutch**
- set Clutch to Needed in the CONTROLS tab. then you have to hold LB (or -) to shift, or the gears grind and it wont go in
- turn on Stalling in the SETTINGS tab too for the full thing, then you also have to hold it when you stop
- Optional means it works but you can shift without it, Off gives LB back to the game

**truck range and splitter** (Range and Splitter)
- works in manual. pick "Heavy Trucks" for only big trucks or "Every Car" for everything
- press L (or hold the clutch and press d-pad up) to go between low and high range. low pulls harder but tops out slower, use it for hills or getting moving. if you are going too fast for low it waits until you slow down
- press K (or hold the clutch and press d-pad right) to turn the splitter on or off. its like half a gear up, so you can go 3rd, 3rd split, 4th, 4th split
- it shows LOW or HIGH next to the gauge, TOO FAST while low is waiting, and SPLIT when the splitter is on
- the controller buttons only work with the clutch turned on. you can change them in the CONTROLS tab

**jake brake**
- just let go of the gas while in gear and it slows the truck down. dont touch the brake or the clutch or it stops
- you need to be going over about 11 mph with the revs up, so shift down to make it stronger. JAKE shows next to the gauge when its working

**launch control**
- while stopped in 1st, hold the brake (or the clutch) and floor it. the revs will hold by themselves
- the handbrake holds the car while the revs are held
- let go of the brake or clutch while staying on the gas to launch
- if you want to do burnouts from a stop turn this off, it uses the same buttons. or set Launch With to Handbrake, then you hold your handbrake and the gas to launch and the brake still does burnouts

**line lock**
- hold the brake and the gas while stopped or going slow. the front wheels lock and the back ones spin

**P R N D**
- its the mode between automatic and manual. switch once from automatic to get to it, again for manual, and one more goes back to the games normal automatic. the gear on the gauge is blue while youre in it
- turn it off if you only want to switch between automatic and manual
- this is for automatic, not manual. shift down goes D, N, R, P and shift up goes back
- you have to be almost stopped to go into R or P
- P holds the car with the handbrake
- the P key goes straight into P, press it again for D

**sport**
- only with P R N D. shift up from D to go into S, shift down to go back
- it holds every gear to the redline, shifts fast and the exhaust gets louder. the gear on the gauge turns orange while its in S

**shift yourself for a moment**
- for the games normal automatic. tap a shift button and it holds that gear for 6 seconds, then goes back to automatic

**clutch bite**
- on by default at 35%
- let the clutch out and it grips slowly instead of all at once. higher % is a longer slip

**drift assist**
- pick light, balanced or strong. it eases off the gas and the steering when a drift is about to turn into a spin
- it never touches your steering when you are counter steering, and it does nothing under 25 mph
- on keyboard it only does the gas

**trigger feedback**
- RT buzzes when the tires spin and when traction control cuts in, LT buzzes when the brakes lock
- your controller needs motors in the triggers, like an xbox one. it might not work on every runner

**switch with hands-off**
- hold down on the d-pad and press A or click the right stick (you pick which) to go to the next mode

**soft throttle key**
- W only gives part of the gas so you dont spin as easy. double tap it for full gas. you can change how much it gives

**plane throttle hold**
- in a plane press both shift buttons together (or =) and the throttle stays where it is. shift up and down changes it by 10%
- brake or double tap the gas to turn it off

traction control, stability control, engine braking, the rev limiter, real world tunes, tire heat and rear wheel steering work by themselves once they are on. same for everything in the EXHAUST and WIDGETS tabs

## Requirements

- A runner VISE supports
  ([VISE's list](https://github.com/letilav0/VISE#install-30-seconds)).
- **[VISE](https://github.com/letilav0/VISE/releases/latest)**, installed beside the runner exe. use the newest one, with 1.2.0 or newer the settings are a real page in the games own menu. 0.9.8 or newer still works but uses the mods own menu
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
