/* Menus that keep time at very high frame rates.
 *
 * The menu library (Scaleform) counts time in whole milliseconds and drops the rest of every frame.
 * At 400 fps its timers run 20% slow; above 1000 fps every frame counts as 0 ms and they stop, so a
 * menu waiting on one hangs. The pause menu is cheap enough to draw to get there.
 * Here each movie is given whole milliseconds, and the rest is kept for its next frame.
 *   0xE08280  GFxMovieRoot::Advance(seconds, catch-up), from its function table -> advance() below */
#include "dm.h"
#include <string.h>

#define RVA_TABLE 0xDFBB44
#define RVA_ADVANCE 0xA08280
#define RVA_MATH  0xA08616          /* ms = (int)(seconds * 1000) */

typedef float (__thiscall *Advance)(void *movie, float dt, DWORD catchUp);
static Advance advance0;

/* Seconds to pass on: a whole number of ms, a hair over so the game's rounding down keeps it. */
float menu_time(float dt, double *left)
{
    if (!(dt > 0)) return dt;
    double ms = *left + dt * 1000.0; int whole = (int)ms; *left = ms - whole;
    return whole ? (float)((whole + 0.0005) / 1000.0) : 0.0f;
}

static float __thiscall advance(void *movie, float dt, DWORD catchUp)
{
    static struct { void *movie; double left; } kept[32]; static int next;      /* a movie's memory may be reused: harmless, under 1 ms */
    int i = 0; while (i < 32 && kept[i].movie != movie) i++;
    if (i == 32) { i = next++ % 32; kept[i].movie = movie; kept[i].left = 0; }
    static int fast; if (dt > 0 && dt < 0.001f && fast < 500 && ++fast == 500) logf("menus: running above 1000 fps, their timers would have stopped");
    return advance0(movie, menu_time(dt, &kept[i].left), catchUp);
}

bool menu_install(BYTE *base)
{
    static const BYTE begin[] = { 0x83,0xEC,0x54, 0x56, 0x8B,0xF1, 0x8B,0x86,0x64,0x24,0x00,0x00, 0xC1,0xE8,0x14 },
        math[] = { 0xD9,0x44,0x24,0x68, 0xDD,0x05 }, math2[] = { 0xD8,0xC9, 0xE8,0x2F,0xB7,0x0B,0x00, 0xD8,0x86,0x18,0x01,0x00,0x00, 0x01,0x86,0x10,0x01,0x00,0x00 };
    BYTE **slot = (BYTE **)(base + RVA_TABLE); DWORD old;
    if (image_size(base) <= RVA_TABLE + 4 || *slot != base + RVA_ADVANCE || memcmp(base + RVA_ADVANCE, begin, sizeof begin) ||
        memcmp(base + RVA_MATH, math, sizeof math) || memcmp(base + RVA_MATH + 10, math2, sizeof math2) || !VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    advance0 = (Advance)*slot; *slot = (BYTE *)advance; VirtualProtect(slot, 4, old, &old);
    return true;
}
