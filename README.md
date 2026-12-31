# Dishonored Modern

A small mod that makes Dishonored (2012) behave better on a modern PC. No game files are changed.

- **Lean fix:** stops the camera getting stuck at full lean after you release Q/E.
- **Borderless fullscreen:** alt-tab without the screen switching modes.
- **Telemetry off:** the game no longer sends play data to Bethesda.
- **Frame rate limit (optional):** for anyone who has removed the game's own 130 fps cap.
- **Sharper textures (optional):** a slightly crisper version of the game's own textures. No AI, and no extra memory use.
- **Free look while climbing:** look around while Corvo climbs a ledge. The original game turns your view to face it.
- **Menu timer fix:** menus keep time at very high frame rates, where the original timers slow down or stop.

> **Status:** tested in game on the Steam version (Windows, 2560x1440): the lean fix, borderless, alt-tab, the free mouse in menus, telemetry blocking, sharper textures, free look while climbing and the menu timer fix. GOG should work, but Epic/Xbox versions likely will not. Ultrawide, 4K and Windows display scaling are not tested.

## Lean Return Lag

At high frame rates, the camera gets stuck at full lean after you let go of the lean key. The higher the frame rate, the longer it lasts.

| Frame rate | Delay before camera returns (original) | With the mod |
| --- | --- | --- |
| 60 | 117 ms | 83 ms |
| 90 | 156 ms | 89 ms |
| 130 | 385 ms | 85 ms |
| 144 | About 400 ms with uneven frame times, stuck if perfectly steady | 83-89 ms |
| 240+ | Stuck for the whole 1.2 s test | 87-89 ms |

These are emulator results. In the real game, an occasional long frame usually frees the camera eventually.

## Installation

I use the native mod loader used by the [Mission Stats](https://github.com/adm244/Dishonored-MissionStats) mod, which loads DLLs from the `NativeMods` folder.

Copy `dinput8.dll` and `NativeMods` folder into `Dishonored\Binaries\Win32`.

**Updating from the lean fix (1.x):** delete `NativeMods\leanfix.dll`, which `dm.dll` replaces. The `NativeMods\dlaa` folder is no longer used and can be deleted; DLAA was removed because it ghosted when the camera moved quickly.

## Settings

In `NativeMods\dm.ini`. Restart the game after changing them.

| Setting | Default | What it does |
| --- | --- | --- |
| `Borderless` | 1 | 0 keeps the game's original exclusive fullscreen |
| `FreeMouse` | 1 | Lets the mouse leave the game while a menu is open (borderless only) |
| `FpsLimit` | 0 (off) | Highest frame rate, 30 to 1000 |
| `Fix` (under `[Lean]`) | 1 | 0 turns the lean fix off |
| `FreeLook` (under `[Mantle]`) | 1 | 0 lets the game turn your view to the ledge while you climb |
| `FixTimers` (under `[Menus]`) | 1 | 0 leaves menu timers as they are; they stop above 1000 fps |
| `Sharpen` (under `[Textures]`) | 1 | 0 uses the original textures even if `textures.dat` is present |
| `BlockTelemetry` | 1 | 0 lets the game send play data to Bethesda |

`NativeMods\dm.log` says what was installed, and why if something was not. `dm-previous.log` is the same for the session before.

## Borderless fullscreen

Set the game to fullscreen at your desktop resolution. The mod then keeps it as a borderless window on the main monitor. The original fullscreen is used instead when:

- the game is set to a different resolution than the desktop, or
- Windows display scaling is above 100%. The game does not support scaling, so Windows would blur it. To use borderless anyway, right-click `Dishonored.exe` > Properties > Compatibility > Change high DPI settings, tick "Override high DPI scaling behavior" and choose "Application".

With G-Sync or FreeSync, turn on support for windowed games in the driver. If borderless feels less responsive to you, set `Borderless=0`.

## Sharper textures

The mod can swap in sharpened copies of the game's colour textures as they load. It uses plain image filtering, so nothing is invented, and the size and format stay the same. The HUD, sky, effects and surface data (bumps, shine) are left alone. The effect is subtle and shows most up close.

The sharpened textures are made from game content, so they are not included here. To make them from your own copy of the game, on Linux or WSL with `python3-numpy` and `liblzo2-2` installed:

`python3 tools/sharpen_textures.py <Dishonored folder> textures.dat`

Then put `textures.dat` in `NativeMods`. Without that file the original textures are used.

## Frame rate cap

The game limits itself to 130 FPS by default, and the mod does not change this. **Players report that elevators stop working properly somewhere above that**, and some recommend staying below 148.

To go higher, set `bSmoothFrameRate=FALSE` under `[Engine.Engine]` in `Documents\My Games\Dishonored\DishonoredGame\Config\DishonoredEngine.ini`, and use no limit or set `FpsLimit` in `dm.ini`. Choose your monitor's refresh rate or an even fraction of it; other values look uneven (144 on a 165 Hz monitor feels like dragging). If an elevator misbehaves, use a lower limit until you are past it.

Two other useful changes in the same file:

- `bForceNoStartupMovies=true` under `[FullScreenMovie]` skips the startup logos.
- `MaxAnisotropy=16` under `[SystemSettings]` sharpens textures seen at an angle.

## Telemetry

The game posts play data to `api.bethesda.net`. It sets no time limit on this and waits for an unfinished post when it exits. The mod makes the first post fail at once, and the game then skips the rest, as it does when offline. Steam is not affected.

## Uninstalling

Delete `dm.dll`, `dm.ini`, `dm.log`, `dm-previous.log` and `textures.dat` from `NativeMods`. If you used a version with DLAA, also delete `NativeMods\dlaa`, and the folders `DishonoredModern` and `DishonoredLeanFix` from `%LOCALAPPDATA%`. To uninstall all mods, also delete `NativeMods` and `dinput8.dll`.

## Why am I stuck?

The game limits how far you can lean, but it measures the angle about 1° too high at full lean. After you release the key, any frame that moves the camera back by less than that error still counts as past the limit, so the camera snaps back to full lean. Higher frame rates mean smaller movements per frame, so the camera stays stuck longer.

The lean fix corrects that one angle calculation in memory:

- No game files are changed.
- Lean angle and return speed stay the same.
- If a game update changes that code, the lean fix does nothing. The other features check the game separately.

## Known limitations

- **About 85 ms of delay remains at any frame rate.** The camera is still pushing outward when you let go. This is how the game was designed, so the mod leaves it alone.
- **Leaning still runs in slow motion below 60 FPS.** This is a separate quirk of the game that the mod does not address.

## Building

`sh src/build.sh` on Linux; the package it needs is listed at its top. `sh tests/run_tests.sh <Dishonored folder>` also needs Docker and runs the mod under Wine against a stand-in game and the real game's code. It cannot test the game itself. The unfinished DLAA work is on the `dlaa` branch.

## Credits

- `dinput8.dll` mod loader from [Dishonored Mission Stats](https://github.com/adm244/Dishonored-MissionStats) by adm244 (Unlicense).
