![Eq's Transmission Control Mod: the rev counter gauge beside the minimap, in a Pfister Comet S2](media/banner.jpg)

# Manual Transmission (VISE plugin): true brake fork

> **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control)
> with a more realistic brake and reverse gear: in manual, **reverse is a gear you shift into** and drive with the
> right trigger, and the **left trigger only ever brakes**. See [Reverse and the brake](#reverse-and-the-brake-this-fork).

**[⬇ Download the latest release](https://github.com/johnrouter1984/Eq-Transmission-control-truebrake/releases/latest)**
(`ManualTransmission.asi` + `ManualTransmission.ini`; see [Install](#install)). The original mod, without this
fork's reverse and brake, is on [MonolithBI's releases page](https://github.com/MonolithBI/Eq-Transmission-control/releases/latest).

A drop-in manual gearbox for GTA VI (Xbox Series build **1.0.2.1**) on PC runners, played with a controller, with a
rev counter on screen.

This is a port of **[Manual-6](https://github.com/jackonick/Manual-6) by jackonick**: the same idea, behaviour and
game research, rebuilt as a standalone plugin. Manual-6 is a *source mod* compiled into a VIctory-family runner; 

this is my attempt of both rewriting it so it works with Vodka, and turn it into just a drag & drop install. 
so now it's one `.asi` file you drop into **VISE**'s `plugins` folder, with no runner rebuild.

> **Status: early.** Tested on VODKA only, so far. LarpCity and CNF-Larp use the same input path and should work,
> but haven't been tried yet.

## What it does

Same as the Manual-6 mod, this one 'hijacks' the native gearing system of the game and gives you control over it.

By default the controls are **PC keys** (`input = keyboard`), meant to be put on spare buttons of your
controller (Steam Input, back paddles), so every controller button keeps its normal job:

| Key (in a car) | Does |
|---|---|
| **=** | Switch manual ⇄ automatic |
| **[** / **]** | Shift up / down (manual) |
| **- (hold)** | Clutch (manual) |
| **0** | Hide or show the gauge |

With `input = gamepad` they are on the controller instead:

| Button (controller, in a car) | Does |
|---|---|
| **X + B together** | Switch manual ⇄ automatic |
| **X (tap)** / **B (tap)** | Shift up / down (manual) |
| **LB (hold)** | Clutch (manual) |
| X / B (hold) | The game's own action, as normal |
| **Hold DPAD DOWN** | Every button is the game's again (the game's map and camera view) |
| **Hold DPAD DOWN, press B** | Hide or show the gauge; a "CAR GAUGE" row shows in that view |

### Reverse and the brake (this fork)

In manual mode (`reverse_gear = true`, the default):

| Control (in a car, manual) | Does |
|---|---|
| **Shift down from 1st** | Into reverse (R), only below about 4.5 mph |
| **Shift up from R** | Back to 1st |
| **RT in R** | Drives backwards in reverse gear |
| **LT, any gear** | Brakes only: never backs the car up and never revs the engine |

- The gauge shows **R** while reverse is in, and stays on the gear the car is really in.
- At a standstill (below about 2 mph) LT does nothing, because there the game would turn it into "drive the other
  way". So the brake lights don't show while stopped, and on a slope the car can roll once below that speed.
- The handbrake is never pressed for you: it stays on A, as the game has it.
- Automatic mode is the game's own. `reverse_gear = false` gives the original behaviour (stop in 1st and hold LT
  to back up).

Every key and button can be changed in the ini. I did my best to get hot reloading to work, as a result you should be able
to make changes to the .ini file while the game is running, and VICE should pick them up basically instantly. 
Somewhere in the future i'd like to move this to a nicer options menu, similar to the new LarpCity settings menu. 

**The gauge itself:** a rev counter beside the minimap with gear and road speed in kmh (can switch to mph in config) 
green gear number in manual, yellow with the clutch pressed inin, white in automatic mode. 
It should show only while you drive, and you can toggle it. 

## Requirements

- A runner VISE supports, such as **VODKA**, **LarpCity** or **CNF-Larp**
  ([VISE's list](https://github.com/letilav0/VISE#install-30-seconds)).
- **[VISE](https://github.com/letilav0/VISE/releases/latest)**, the latest release, installed beside the runner exe.
  This plugin follows VISE's newest version; older ones aren't supported. (as far as i am aware off, i didn't bother testing
  and tbh, since currently most runners and VISE are getting almost daily updates, just update your stuff dude.) 
- Game build 1.0.2.1. On any other build the plugin logs a warning and does nothing.
- For the gauge: `enable_overlay = true` in `vise.ini`. Without it the gearbox works and there is no gauge.

> **Known issue: VISE's overlay with the Steam overlay.** With both on, the game can hang on the loading screen
> (VISE's and Steam's `Present` hooks call each other). Until VISE has a fix, turn the Steam overlay off for the game,
> or leave `enable_overlay = false` and play without the gauge.
> (i fixed this bug in VISE myself, and will offer a PR to VISE soon after i clean that up...)

## Install

1. Download `ManualTransmission.asi` and `ManualTransmission.ini` from the
   [latest release](https://github.com/johnrouter1984/Eq-Transmission-control-truebrake/releases/latest).
2. Drag both files into VISE's `plugins\` folder, next to your runner (for VODKA: the folder holding `vodka.exe`).
3. Open `ManualTransmission.ini` and set any options you want (keys, buttons, kmh/mph, ...). Each one is explained there.
4. Start the game, get in a car and press **=** (or **X + B** with `input = gamepad`) to switch to manual.

On VODKA you can turn the plugin on and off in **Mods → VISE**.

Settings are in `ManualTransmission.ini`; each one is explained there. With `log = true` the plugin writes the
player's gearbox to `vise.log` twice a second, which helps with bug reports.

## Building

Needs Windows, Visual Studio 2022 (C++ desktop workload) and CMake 3.24+. The VISE SDK and MinHook are downloaded
at configure time.

```powershell
.\tools\doctor.ps1      # check tools, find runners and VISE
.\tools\build.ps1       # configure, build, run the unit tests
.\tools\deploy.ps1      # copy the plugin into your runner's VISE plugins folder
.\tools\package.ps1     # build a release zip into dist\
```

`src/core/` is pure C++20 and unit tested (`tests/`, doctest); `src/plugin/` is the Windows and VISE glue.

## License and credits

GPL-3.0-or-later, the same as Manual-6, whose design, game research and SPEC this project is based on.
See [CREDITS.md](CREDITS.md). No game files or game code are included.
portwatch-verify-9s0wttzjfg9k
