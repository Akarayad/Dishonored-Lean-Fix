/* dm.dll entry point: settings, log, and the parts that need no graphics. */
#include "dm.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static wchar_t dmDir[MAX_PATH], ini[MAX_PATH], logPath[MAX_PATH];

extern "C" void logf_(const char *fmt, ...)
{
    if (!logPath[0]) return;
    static DWORD t0; DWORD now = GetTickCount(); if (!t0) t0 = now;
    char s[512]; int p = snprintf(s, 32, "%7.1f  ", (now - t0) / 1000.0);     /* seconds since the game started */
    va_list v; va_start(v, fmt); int n = vsnprintf(s + p, sizeof s - 2 - p, fmt, v); va_end(v);
    if (n < 0) return;
    n += p;
    if (n > (int)sizeof s - 3) n = sizeof s - 3;
    s[n++] = '\r'; s[n++] = '\n';
    HANDLE f = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, s, n, &w, NULL); CloseHandle(f); }
}

int ini_int(const wchar_t *section, const wchar_t *key, int def, int lo, int hi)
{
    int v = (int)GetPrivateProfileIntW(section, key, def, ini);
    return v < lo ? lo : v > hi ? hi : v;
}

static const IMAGE_NT_HEADERS32 *headers(const BYTE *base)
{
    const IMAGE_DOS_HEADER *d = (const IMAGE_DOS_HEADER *)base;
    if (d->e_magic != IMAGE_DOS_SIGNATURE || d->e_lfanew <= 0 || d->e_lfanew > 0x800) return NULL;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + d->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE ? nt : NULL;
}
DWORD image_size(const BYTE *base) { const IMAGE_NT_HEADERS32 *nt = headers(base); return nt ? nt->OptionalHeader.SizeOfImage : 0; }

void **iat_slot(BYTE *base, const char *dll, const char *name)
{
    const IMAGE_NT_HEADERS32 *nt = headers(base); if (!nt) return NULL;
    DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress; if (!rva) return NULL;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + rva); d->Name; d++) {
        if (lstrcmpiA((const char *)base + d->Name, dll) || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA32 *n = (IMAGE_THUNK_DATA32 *)(base + d->OriginalFirstThunk), *f = (IMAGE_THUNK_DATA32 *)(base + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, f++)
            if (!IMAGE_SNAP_BY_ORDINAL32(n->u1.Ordinal) && !strcmp((const char *)((IMAGE_IMPORT_BY_NAME *)(base + n->u1.AddressOfData))->Name, name))
                return (void **)f;
    }
    return NULL;
}
void *iat_hook(BYTE *base, const char *dll, const char *name, void *fn)
{
    void **s = iat_slot(base, dll, name); DWORD old; if (!s || !VirtualProtect(s, sizeof *s, PAGE_READWRITE, &old)) return NULL;
    void *was = *s; *s = fn; VirtualProtect(s, sizeof *s, old, &old); return was;
}

/* The game posts play data to api.bethesda.net, its only use of libcurl. It sets no
 * timeout, and waits for an unfinished post when it exits. Failing the first post makes
 * it skip telemetry for the session: it already handles being offline this way. */
static int __cdecl noTelemetry(void *)
{
    static LONG n; if (InterlockedIncrement(&n) == 1) logf("telemetry: blocked");
    return 7;                                           /* CURLE_COULDNT_CONNECT */
}

void dm_init(HMODULE module, BYTE *base)
{
    DWORD n = GetModuleFileNameW(module, dmDir, MAX_PATH); wchar_t *s = n && n < MAX_PATH ? wcsrchr(dmDir, L'\\') : NULL;
    if (s && s - dmDir < MAX_PATH - 48) {
        *s = 0; wsprintfW(ini, L"%s\\dm.ini", dmDir); wsprintfW(logPath, L"%s\\dm.log", dmDir); 
        wchar_t old[MAX_PATH]; wsprintfW(old, L"%s\\dm-previous.log", dmDir);
        if (!MoveFileExW(logPath, old, MOVEFILE_REPLACE_EXISTING)) DeleteFileW(logPath);        /* keep the last session's */
    } else dmDir[0] = 0;

    const IMAGE_NT_HEADERS32 *nt = headers(base); DWORD size = image_size(base), stamp = nt ? nt->FileHeader.TimeDateStamp : 0;
    logf("dm.dll " DM_VERSION ", game build %08lX size %lX%s", stamp, size,
         stamp == 0x620EAE07 && size == 0x1207000 ? " (Steam, tested)" : " (not tested; each feature checks for itself)");

    if (!ini_int(L"Lean", L"Fix", 1, 0, 1)) logf("lean fix: off in dm.ini");
    else logf(lean_install(base, size) ? "lean fix: installed" : "lean fix: not installed, the game's code is different or another copy already patched it");

    if (!ini_int(L"Mantle", L"FreeLook", 1, 0, 1)) logf("mantle: view turns to the ledge, set in dm.ini");
    else logf(mantle_install(base) ? "mantle: free look" : "mantle: free look not installed, the game's code is different");

    if (!ini_int(L"Menus", L"FixTimers", 1, 0, 1)) logf("menus: timers left as they are, set in dm.ini");
    else logf(menu_install(base) ? "menus: timers keep time at any frame rate" : "menus: timers not fixed, the game's code is different");

    if (!ini_int(L"Privacy", L"BlockTelemetry", 1, 0, 1)) logf("telemetry: left on in dm.ini");
    else logf(iat_hook(base, "libcurl.dll", "curl_easy_perform", (void *)noTelemetry) ? "telemetry: will be blocked" : "telemetry: this build does not have it");

    textures_install(dmDir);
    device_install(base);
}

#ifndef DM_NO_MAIN
BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(self); dm_init(self, (BYTE *)GetModuleHandleW(NULL)); }
    return TRUE;
}
#endif
