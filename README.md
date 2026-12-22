

# Manual Transmission (VISE plugin): true brake fork

> **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control)
> with a more realistic brake, reverse and neutral: in manual, **reverse and neutral are gears you shift into**,
> reverse is driven with the right trigger, and the **left trigger only ever brakes**. See [Reverse, neutral and the brake](#reverse-neutral-and-the-brake-this-fork).

The original mod, without this
fork's reverse and brake, is on [MonolithBI's releases page](https://github.com/MonolithBI/Eq-Transmission-control/releases/latest).

A drop-in manual gearbox for GTA VI (Xbox Series build **1.0.2.1**) on PC runners, played with a controller, with a
rev counter on screen.

The original mod, by **[MonolithBI](https://github.com/MonolithBI)**, is a port of
**[Manual-6](https://github.com/jackonick/Manual-6) by jackonick**: the same idea, behaviour and game research,
rebuilt as a standalone plugin. Manual-6 is a *source mod* compiled into a VIctory-family runner; the port rewrote it
to work with VODKA and as a drag & drop install: one `.asi` file you drop into **VISE**'s `plugins` folder, with no
runner rebuild.

> **Status: early.** Tested on VODKA only, so far. LarpCity and CNF-Larp use the same input path and should work,
> but haven't been tried yet.

## What it does

Like Manual-6, it takes over the game's own gearbox and gives you control of it.

By default the controls are **PC keys** (`input = keyboard`), meant to be put on spare buttons of your
controller (Steam Input, back paddles), so every controller button keeps its normal job:

| Key (in a car) | Does |
|---|---|
| **=** | Switch manual ⇄ automatic |
| **[** / **]** | Shift up / down (manual) |
| **- (hold)** | Clutch (manual, with `use_clutch = true`) |
| **0** | Hide or show the gauge |

With `input = gamepad` they are on the controller instead:

| Button (controller, in a car) | Does |
|---|---|
| **X + B together** | Switch manual ⇄ automatic |
| **X (tap)** / **B (tap)** | Shift up / down (manual) |
| **LB (hold)** | Clutch (manual, with `use_clutch = true`) |
| X / B (hold) | The game's own action, as normal |
| **Hold DPAD DOWN** | Every button is the game's again (the game's map and camera view) |
| **Hold DPAD DOWN, press B** | Hide or show the gauge; a "CAR GAUGE" row shows in that view |

### Reverse, neutral and the brake (this fork)

In manual mode (`reverse_gear = true` and `neutral_gear = true`, the defaults) the gears go **R, N, 1, 2, ...**:

| Control (in a car, manual) | Does |
|---|---|
| **Shift down from 1st** | Into neutral (N): the engine revs free and the car coasts |
| **Shift down from N** | Into reverse (R), only below about 4.5 mph |
| **Shift up from R / N** | To N / to 1st |
| **RT in R** | Drives backwards in reverse gear |
| **LT, any gear** | Brakes only: never backs the car up and never revs the engine |

- The gauge shows **R** while reverse is in, and stays on the gear the car is really in.
- At a standstill (below about 2 mph) LT on its own does nothing, because there the game would turn it into "drive
  the other way". So the brake lights don't show while stopped, and on a slope the car can roll once below that speed.
- LT and RT together always brake, stopped or not: the brake holds the car while the wheels spin, for burnouts and
  donuts.
- The handbrake is never pressed for you: it stays on A, as the game has it.
- Automatic mode is the game's own. `reverse_gear = false` gives the original behaviour (stop in 1st and hold LT
  to back up); `neutral_gear = false` takes N out (down from 1st goes straight to R).

The clutch is off by default in this fork (`use_clutch = false`): LB and the - key keep their normal jobs. Set
`use_clutch = true` in the ini to have one.

Every key and button can be changed in the ini. Most changes to the ini apply while the game is running: VISE picks
them up almost at once.

**The gauge:** a rev counter beside the minimap: a segmented band that fills with the revs and ends in a red zone, with
the gear in a box and the road speed (km/h, or mph in the ini) in the middle. The gear's box is yellow in manual, green
with the clutch pressed in, and white in automatic. It shows only while you drive, and you can hide it. To use another
font, put it at `scripts\ManualTransmission\gauge-upright.ttf`.

## Requirements

- A runner VISE supports, such as **VODKA**, **LarpCity** or **CNF-Larp**
  ([VISE's list](https://github.com/letilav0/VISE#install-30-seconds)).
- **[VISE](https://github.com/letilav0/VISE/releases/latest)**, the latest release, installed beside the runner exe.
  This plugin follows VISE's newest version; older ones haven't been tested. Runners and VISE update often, so keep
  both up to date.
- Game build 1.0.2.1. On any other build the plugin logs a warning and does nothing.
- For the gauge: `enable_overlay = true` in `vise.ini`. Without it the gearbox works and there is no gauge.

> **Known issue: VISE's overlay with the Steam overlay.** With both on, the game can hang on the loading screen
> (VISE's and Steam's `Present` hooks call each other). Until VISE has a fix, turn the Steam overlay off for the game,
> or leave `enable_overlay = false` and play without the gauge.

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

GPL-3.0-or-later, the same as Manual-6, whose design, game research and SPEC this project is based on. The VISE
plugin port is by [MonolithBI](https://github.com/MonolithBI/Eq-Transmission-control); this fork adds the reverse
gear and brake. See [CREDITS.md](CREDITS.md). No game files or game code are included.
