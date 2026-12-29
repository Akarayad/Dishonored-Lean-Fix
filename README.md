[README.md](https://github.com/user-attachments/files/36882688/README.md)
# Dishonored Lean Fix

A small mod for Dishonored at high frame rates. It does two things:

- **Lean fix:** stops the camera getting stuck at full lean after you release Q/E.
- **DLAA (optional):** press F7 for NVIDIA DLAA, a cleaner replacement for the game's own anti-aliasing. Needs an RTX card.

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

Copy `dinput8.dll` and `NativeMods` folder into `Dishonored\Binaries\Win32`. The lean fix then works on its own; DLAA needs one more file, described below.

## DLAA (F7)

Optional, experimental, and needs an NVIDIA RTX card and 64-bit Windows. It adds DLAA, NVIDIA's DLSS model running at native resolution. It works whether the game's own anti-aliasing is on or off; if it is on, DLAA takes its place. The HUD is not touched. DLSS upscaling is not included.

1. Copy the `NativeMods\dlaa` folder along with `leanfix.dll`.
2. Put the 64-bit `nvngx_dlss.dll` in `NativeMods\dlaa`. Get it from [NVIDIA's DLSS repository](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel). **Do not put it directly in `NativeMods`**: the mod loader would try to load it into the 32-bit game.
3. Press F7 in game to turn DLAA on or off.

DLSS loads in the background when the game starts. On an RTX 4070 Ti SUPER at 2560x1440, DLAA takes about 1.0-1.4 ms of GPU time per frame.

If DLAA cannot run, the game's own anti-aliasing is used and the reason is in `NativeMods\dlaa\leanfix.log`. Without the `dlaa` folder, only the lean fix is active.

Settings are in `NativeMods\dlaa\dlaa.ini`:

| Setting | Default | What it does |
| --- | --- | --- |
| `StartOn` | 0 | 1 starts the game with DLAA already on |
| `Key` | 118 (F7) | Key that turns DLAA on and off, as a virtual key code |
| `Preload` | 1 | 0 waits until you first turn DLAA on to load DLSS, which saves video memory but can stutter |
| `Preset` | 0 | DLSS model. 0 is NVIDIA's default; 5 or 6 are older and faster |
| `Sync` | 0 | 1 waits for the GPU every frame. Much slower, so only use it if you see flicker or stale frames |

DLSS is 64-bit only and Dishonored is 32-bit, so the mod writes a small helper program to `%LOCALAPPDATA%\DishonoredLeanFix` and runs it while the game is open. Motion is calculated from the camera only, so moving characters may ghost.

## Frame rate cap

The game limits itself to 130 FPS by default. The mod does not change this. To remove the limit, set `bSmoothFrameRate=FALSE` under `[Engine.Engine]` in `Documents\My Games\Dishonored\DishonoredGame\Config\DishonoredEngine.ini`.

## Uninstalling

Delete `leanfix.dll` from the `NativeMods` folder and the `dlaa` folder to uninstall leanfix only. To uninstall all mods, also delete `NativeMods` and `dinput8.dll`.

## Why am I stuck?

The game limits how far you can lean, but it measures the angle about 1° too high at full lean. After you release the key, any frame that moves the camera back by less than that error still counts as past the limit, so the camera snaps back to full lean. Higher frame rates mean smaller movements per frame, so the camera stays stuck longer.

The lean fix corrects that one angle calculation in memory:

- No game files are changed.
- Lean angle and return speed stay the same.
- If a game update changes that code, the whole mod does nothing, including DLAA.

## Known limitations

- **About 85 ms of delay remains at any frame rate.** The camera is still pushing outward when you let go. This is how the game was designed, so the mod leaves it alone.
- **Leaning still runs in slow motion below 60 FPS.** This is a separate quirk of the game that the mod does not address.
