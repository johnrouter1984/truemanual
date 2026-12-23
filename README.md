

# True Manual Transmission (VISE plugin):

> **This is a fork** of [MonolithBI/Eq-Transmission-control](https://github.com/MonolithBI/Eq-Transmission-control)
> with a more realistic brake and reverse gear, and adds a neutral gear. Added an ACC style guage. Should feel more like sim games gearbox style. clutch is off by default so you can still use LB while in the car.

The original mod is on [MonolithBI's releases page](https://github.com/MonolithBI/Eq-Transmission-control/releases/latest).

A drop-in manual gearbox for GTA VI



| Key (in a car) | Does |
|---|---|
| **=** | Switch manual ⇄ automatic |
| **[** / **]** | Shift up / down (manual) |
| **- (hold)** | Clutch (manual, with `use_clutch = true`) |
| **0** | Hide or show the gauge |

With `input = gamepad` they are on the controller instead:

| Button | Does |
|---|---|
| **X + B together** | Switch manual ⇄ automatic |
| **X (tap)** / **B (tap)** | Shift up / down (manual) |
| **LB (hold)** | Clutch (manual, with `use_clutch = true`) |
| X / B (hold) | The game's own action, as normal |
| **Hold DPAD DOWN** | Every button is the game's again (the game's map and camera view) |
| **Hold DPAD DOWN, press B** | Hide or show the gauge; a "CAR GAUGE" row shows in that view |
| **Phone or a menu open** | No shifting (except during a phone call): the buttons do only what the phone or menu uses them for. The same while LB or DPAD LEFT is held |

### Reverse, neutral and the brake

In manual mode (`reverse_gear = true` and `neutral_gear = true`, the defaults) the gears go **R, N, 1, 2, ...**:

| Control (in a car, manual) | Does |
|---|---|
| **Shift down from 1st** | Into neutral (N): the engine revs free and the car coasts |
| **Shift down from N** | Into reverse (R), only below about 4.5 mph |
| **Shift up from R / N** | To N / to 1st |
| **RT in R** | Drives backwards in reverse gear |
| **LT, any gear** | Brakes only: never backs the car up and never revs the engine |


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
