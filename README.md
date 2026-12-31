# Dishonored Modern

A small mod that makes Dishonored (2012) behave better on a modern PC. No game files are changed.

- **Lean fix:** stops the camera getting stuck at full lean after you release Q/E.
- **Borderless fullscreen:** alt-tab without the screen switching modes.
- **Telemetry off:** the game no longer sends play data to Bethesda.
- **Frame rate limit (optional):** for anyone who has removed the game's own 130 fps cap.
- **DLAA (optional):** press F7 for NVIDIA DLAA, a cleaner replacement for the game's own anti-aliasing. Needs an RTX card.

> **Status:** the lean fix and DLAA are tested in game on the Steam version (Windows, RTX 4070 Ti SUPER, 2560x1440). **Borderless, the frame limit and telemetry blocking are new in 2.0 and so far only tested outside the game.** GOG should work, but Epic/Xbox versions likely will not. Ultrawide, 4K and multiple monitors are not tested.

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

Copy `dinput8.dll` and `NativeMods` folder into `Dishonored\Binaries\Win32`. Everything except DLAA then works on its own; DLAA needs one more file, described below.

**Updating from the lean fix (1.x):** delete `NativeMods\leanfix.dll`, which `dm.dll` replaces. To keep your DLAA settings, do not overwrite `NativeMods\dlaa\dlaa.ini`.

## Settings

In `NativeMods\dm.ini`. Restart the game after changing them.

| Setting | Default | What it does |
| --- | --- | --- |
| `Borderless` | 1 | 0 keeps the game's original exclusive fullscreen |
| `FreeMouse` | 1 | Lets the mouse leave the game while a menu is open (borderless only) |
| `FpsLimit` | 0 (off) | Highest frame rate, 30 to 1000 |
| `Fix` (under `[Lean]`) | 1 | 0 turns the lean fix off |
| `BlockTelemetry` | 1 | 0 lets the game send play data to Bethesda |

`NativeMods\dm.log` says what was installed, and why if something was not.

## Borderless fullscreen

Set the game to fullscreen at your desktop resolution. The mod then keeps it as a borderless window on the main monitor. The original fullscreen is used instead when:

- the game is set to a different resolution than the desktop, or
- Windows display scaling is above 100%. The game does not support scaling, so Windows would blur it. To use borderless anyway, right-click `Dishonored.exe` > Properties > Compatibility > Change high DPI settings, tick "Override high DPI scaling behavior" and choose "Application".

With G-Sync or FreeSync, turn on support for windowed games in the driver. If borderless feels less responsive to you, set `Borderless=0`.

## DLAA (F7)

Optional, experimental, and needs an NVIDIA RTX card and 64-bit Windows. It adds DLAA, NVIDIA's DLSS model running at native resolution. It works whether the game's own anti-aliasing is on or off; if it is on, DLAA takes its place. The HUD is not touched. DLSS upscaling is not included.

1. Copy the `NativeMods\dlaa` folder along with `dm.dll`.
2. Put the 64-bit `nvngx_dlss.dll` in `NativeMods\dlaa`. Get it from [NVIDIA's DLSS repository](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel). **Do not put it directly in `NativeMods`**: the mod loader would try to load it into the 32-bit game.
3. Press F7 in game to turn DLAA on or off.

DLSS loads in the background when the game starts. On an RTX 4070 Ti SUPER at 2560x1440, DLAA takes about 1.0-1.4 ms of GPU time per frame.

If DLAA cannot run, the game's own anti-aliasing is used and the reason is in `NativeMods\dm.log`. Without the `dlaa` folder, DLAA is not installed.

Settings are in `NativeMods\dlaa\dlaa.ini`:

| Setting | Default | What it does |
| --- | --- | --- |
| `StartOn` | 0 | 1 starts the game with DLAA already on |
| `Key` | 118 (F7) | Key that turns DLAA on and off, as a virtual key code |
| `Preload` | 1 | 0 waits until you first turn DLAA on to load DLSS, which saves video memory but can stutter |
| `Preset` | 0 | DLSS model. 0 is NVIDIA's default; 5 or 6 are older and faster |
| `Sync` | 0 | 1 waits for the GPU every frame. Much slower, so only use it if you see flicker or stale frames |

DLSS is 64-bit only and Dishonored is 32-bit, so the mod writes a small helper program to `%LOCALAPPDATA%\DishonoredModern` and runs it while the game is open. Motion is calculated from the camera only, so moving characters may ghost.

## Frame rate cap

The game limits itself to 130 FPS by default, and the mod does not change this. **Players report that elevators stop working properly somewhere above that**, and some recommend staying below 148.

To go higher, set `bSmoothFrameRate=FALSE` under `[Engine.Engine]` in `Documents\My Games\Dishonored\DishonoredGame\Config\DishonoredEngine.ini`, and use no limit or set `FpsLimit` in `dm.ini`. Choose your monitor's refresh rate or an even fraction of it; other values look uneven (144 on a 165 Hz monitor feels like dragging). If an elevator misbehaves, use a lower limit until you are past it.

Two other useful changes in the same file:

- `bForceNoStartupMovies=true` under `[FullScreenMovie]` skips the startup logos.
- `MaxAnisotropy=16` under `[SystemSettings]` sharpens textures seen at an angle.

## Telemetry

The game posts play data to `api.bethesda.net`. It sets no time limit on this and waits for an unfinished post when it exits. The mod makes the first post fail at once, and the game then skips the rest, as it does when offline. Steam is not affected.

## Uninstalling

Delete `dm.dll`, `dm.ini`, `dm.log` and the `dlaa` folder from `NativeMods`, and the folders `DishonoredModern` and (from 1.x) `DishonoredLeanFix` from `%LOCALAPPDATA%`. To uninstall all mods, also delete `NativeMods` and `dinput8.dll`.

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

`sh src/build.sh` on Linux; the packages it needs are listed at its top. `sh tests/run_tests.sh <Dishonored folder>` also needs Docker and runs the mod under Wine against a stand-in game and the real game's code. It cannot test real DLSS or the game itself.

## Credits

- `dinput8.dll` mod loader from [Dishonored Mission Stats](https://github.com/adm244/Dishonored-MissionStats) by adm244 (Unlicense).
- DLAA uses the [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS), under NVIDIA's own licence. This software contains source code provided by NVIDIA Corporation.
