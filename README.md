[README.md](https://github.com/user-attachments/files/36882688/README.md)
# Dishonored Lean Fix

A small mod for Dishonored that fixes the camera getting stuck at full lean after you release Q/E at high frame rates.

> **Status:** tested on Steam installation. GOG should work, but Epic/Xbox versions likely will not.

## Lean Return Lag

At high frame rates, the camera gets stuck at full lean after you let go of the lean key. The higher the frame rate, the longer it lasts.

This happens because of the specific way the game limits your lean angle and an error in how it measures that angle, which at high frame rates does not move enough per frame for the game to recognize that you are not longer at the max angle.
| Frame rate | Delay before camera returns (original) | With the mod |
| --- | --- | --- |
| 60 | 117 ms | 83 ms |
| 90 | 156 ms | 89 ms |
| 130 | 385 ms | 85 ms |
| 144 | About 400 ms with uneven frame times, stuck if perfectly steady | 83-89 ms |
| 240+ | Stuck for the whole 1.2 s test | 87-89 ms |

These are emulator results. In the real game, an occasional long frame probably frees the camera eventually.

## Installation

I use the native mod loader used by the Mission Stats mod, which loads DLLs from the `NativeMods` folder. If you already use Mission Stats, you have it.

1. Download `leanfix.dll`.
2. Put it in the `NativeMods` folder inside the game's `Binaries\Win32` folder. The default Steam location is:

   ```
   C:\Program Files (x86)\Steam\steamapps\common\Dishonored\Binaries\Win32\NativeMods
   ```

3. Turn off any frame limiter you were using to work around the lag.
4. Start the game, then hold and release Q or E to check that the camera returns promptly.

## Uninstalling

Delete `leanfix.dll` from the `NativeMods` folder.

## How it works

The game limits how far you can lean, but it measures the angle about 1° too high at full lean. After you release the key, any frame that moves the camera back by less than that error still counts as past the limit, so the camera snaps back to full lean. Higher frame rates mean smaller movements per frame, so the camera stays stuck longer.

The mod corrects that one angle calculation in memory:

- No game files are changed.
- Lean angle and return speed stay the same.
- If a game update changes that code, the mod does nothing.

## Known limitations

- **About 85 ms of delay remains at any frame rate.** The camera is still pushing outward when you let go. This is how the game was designed, so the mod leaves it alone.
- **Leaning still runs in slow motion below 60 FPS.** This is a separate quirk of the game that the mod does not address.
