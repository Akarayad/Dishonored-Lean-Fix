[README.md](https://github.com/user-attachments/files/36882688/README.md)
# Dishonored Lean Fix

A small mod for Dishonored that fixes the camera getting stuck at full lean after you release Q/E at high frame rates.

> **Status:** tested on Steam installation. GOG should work, but Epic/Xbox versions likely will not.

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

## DLAA (F7)

Optional, experimental, and needs an NVIDIA RTX card and 64-bit Windows. It replaces the game's FXAA/MLAA pass with DLAA, NVIDIA's DLSS model running at native resolution. The HUD is not touched. DLSS upscaling is not included.

1. Copy the `NativeMods\LeanFix` folder along with `leanfix.dll`.
2. Put the 64-bit `nvngx_dlss.dll` in `NativeMods\LeanFix`. Get it from [NVIDIA's DLSS repository](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel). **Do not put it directly in `NativeMods`**: the mod loader would try to load it into the 32-bit game.
3. Turn on anti-aliasing in the game's video options, since DLAA takes the place of that pass.
4. Press F7 in game.

If DLAA cannot run, the game's own anti-aliasing is used and the reason is in `NativeMods\LeanFix\leanfix.log`. Settings are in `leanfix.ini`. Without the `LeanFix` folder, only the lean fix is active.

DLSS is 64-bit only and Dishonored is 32-bit, so the mod writes a small helper program to `%LOCALAPPDATA%\DishonoredLeanFix` and runs it while the game is open. Motion is calculated from the camera only, so moving characters may ghost.

## Uninstalling

Delete `leanfix.dll` from the `NativeMods` folder and the `LeanFix` folder to uninstall leanfix only. To uninstall all mods, also delete `NativeMods` and `dinput8.dll`.

## Why am I stuck?

The game limits how far you can lean, but it measures the angle about 1° too high at full lean. After you release the key, any frame that moves the camera back by less than that error still counts as past the limit, so the camera snaps back to full lean. Higher frame rates mean smaller movements per frame, so the camera stays stuck longer.

The mod corrects that one angle calculation in memory:

- No game files are changed.
- Lean angle and return speed stay the same.
- If a game update changes that code, the mod does nothing.

## Known limitations

- **About 85 ms of delay remains at any frame rate.** The camera is still pushing outward when you let go. This is how the game was designed, so the mod leaves it alone.
- **Leaning still runs in slow motion below 60 FPS.** This is a separate quirk of the game that the mod does not address.
