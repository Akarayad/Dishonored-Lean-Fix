/* Checks every hook target against the real Dishonored.exe, mapped but never run.
 * Also covers the frame limiter's schedule. Linked at another address so the exe gets its own. */
#include "dm.h"
#include <stdio.h>
static int bad; static void ck(bool ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); bad |= !ok; }
int main()
{
    setvbuf(stdout, 0, _IONBF, 0);
    BYTE *b = (BYTE *)LoadLibraryExW(L"Z:\\game\\Dishonored.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!b) { printf("FAIL load %lu\n", GetLastError()); return 1; }
    printf("mapped at %p, size %lX\n", b, image_size(b));
    /* Wine may map it elsewhere without fixing addresses; the game itself has a fixed address */
    DWORD *a = (DWORD *)(b + 0x5C5BBE), old; ck(*a == 0x143EC78, "renderer pointer is where the game's code says");
    VirtualProtect(a, 4, PAGE_EXECUTE_READWRITE, &old); *a = (DWORD)(b + 0x103EC78);
    ck(rhi_known(b), "renderer code recognised");
    ck((BYTE *)iat_slot(b, "d3d9.dll", "Direct3DCreate9") == b + 0xB9472C, "Direct3DCreate9 import");
    ck((BYTE *)iat_slot(b, "libcurl.dll", "curl_easy_perform") == b + 0xB94778, "curl_easy_perform import");
    ck(!iat_slot(b, "libcurl.dll", "nope") && !iat_slot(b, "nope.dll", "nope"), "missing imports are refused");
    dm_init(GetModuleHandleW(NULL), b);
    int (__cdecl *perform)(void *) = (int (__cdecl *)(void *))*(void **)(b + 0xB94778);
    ck(perform(NULL) == 7, "telemetry call fails at once");
    ck(b[0x6C568D] == 0xE8 && *(LONG *)(b + 0x6C568E) != (LONG)0xFF95808E, "lean call redirected");
    ck(!lean_install(b, image_size(b)), "a second copy leaves the lean fix alone");
    ck(mouse_known(b), "mouse code recognised");
    static BYTE was[0x300]; memcpy(was, b + 0x5C3500, sizeof was); mouse_free(b, true); int diff = 0; for (unsigned i = 0; i < sizeof was; i++) diff += was[i] != b[0x5C3500 + i];
    ck(diff == 2 && b[0x5C359F] == 0x75 && b[0x5C35A0] == 0 && b[0x5C3775] == 0xEB && b[0x5C3776] == 0x0B, "freeing the mouse changes exactly two bytes");
    mouse_free(b, false); ck(!memcmp(was, b + 0x5C3500, sizeof was), "and puts them back");
    VirtualProtect(b + 0x5C5BBC, 8, PAGE_EXECUTE_READWRITE, &old); b[0x5C5BBD] ^= 1; ck(!rhi_known(b), "changed game code is refused");

    LONGLONG t = 1000, now = 1000; bool even = true;
    for (int i = 1; i <= 100; i++) { t = limiter_next(t, now, 100); even &= t == 1000 + 100 * i; now = t + i % 7; }
    ck(even, "limiter keeps rhythm when wake-ups are late");
    ck(limiter_next(t, t + 5000, 100) == t + 5000, "limiter does not rush after a stall");
    return bad;
}
