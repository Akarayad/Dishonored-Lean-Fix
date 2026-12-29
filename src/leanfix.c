/* Dishonored lean-return fix.
 *
 * DishonoredCamera_Lean's angle clamp (0xAC5540) builds a rotation matrix from
 * the lean vector with cross products but never normalizes rows X and Y, so the
 * measured roll reads ~1 degree too large at full lean. After the key is
 * released, any step that moves less than that error is treated as "still past
 * the limit" and snapped back to full lean. Step size shrinks with frame time,
 * so the camera sticks longer the higher the frame rate.
 *
 * Fix: normalize the rows before the game extracts the angles.
 * Only the one call at 0xAC568D is redirected, in memory. */
#include <windows.h>

#define RVA_CALL   0x6C568D   /* call FMatrix::Rotator in the lean clamp */
#define RVA_TARGET 0x01D720

typedef void *(__thiscall *RotatorFn)(float *m, void *out);
static RotatorFn g_rotator;

void dlss_install(HMODULE module, BYTE *base, BOOL knownGame);   /* dlss.cpp */

static float root(float v) { __asm__("sqrtss %0, %0" : "+x"(v)); return v; }

static void normalize(float *r)
{
    float sq = r[0]*r[0] + r[1]*r[1] + r[2]*r[2];
    if (sq > 1e-8f) {
        float k = 1.0f / root(sq);
        r[0] *= k; r[1] *= k; r[2] *= k;
    }
}

static void *__thiscall fixed_rotator(float *m, void *out)
{
    normalize(m);       /* X row */
    normalize(m + 4);   /* Y row */
    return g_rotator(m, out);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    /* mov [ebp-48h],xmm0 ; call Rotator ; mov esi,[ebp-4] ; mov ecx,[ebp-0Ch] */
    static const BYTE expect[] = { 0xF3,0x0F,0x11,0x45,0xB8, 0xE8,0x8E,0x80,0x95,0xFF,
                                   0x8B,0x75,0xFC, 0x8B,0x4D,0xF4 };
    BYTE *base, *site; IMAGE_NT_HEADERS *nt; DWORD old; unsigned i;
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;

    base = (BYTE *)GetModuleHandleW(NULL);
    nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    if (nt->OptionalHeader.SizeOfImage < RVA_CALL + 16) return TRUE;
    site = base + RVA_CALL;
    for (i = 0; i < sizeof expect; i++)      /* unknown game version: do nothing */
        if (site[(int)i - 5] != expect[i]) return TRUE;

    g_rotator = (RotatorFn)(base + RVA_TARGET);
    if (VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old)) {
        *(LONG *)(site + 1) = (LONG)((BYTE *)fixed_rotator - (site + 5));
        VirtualProtect(site, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, 5);
    }
    dlss_install(self, base, TRUE);
    return TRUE;
}
