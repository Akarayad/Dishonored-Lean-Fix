/* Owns the game's Direct3D device: borderless window and frame limiter. */
#include "dm.h"
#include <d3d9.h>

#define RVA_RHI     0x103EC78               /* pointer to the renderer; +4 is its IDirect3D9 */
#define RVA_RHI_USE 0x5C5BBC                /* code that reads it, to prove the address */

static struct { int borderless, fps; } cfg;
static BYTE *mouseBase;                     /* set when the mouse code was recognised */

/* ---- frame limiter ------------------------------------------------------ */
/* When the next frame is due. Keeps an even rhythm, but does not rush to catch up after a stall. */
LONGLONG limiter_next(LONGLONG target, LONGLONG now, LONGLONG period)
{
    LONGLONG t = target + period;
    if (now - t > period || t - now > period) t = now;
    return t;
}
static void limitFrames()
{
    static LARGE_INTEGER freq; static LONGLONG target; static HANDLE timer;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq); target = now.QuadPart;
        timer = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution, Windows 10 1803+ */, TIMER_ALL_ACCESS);
        logf("frame limit: %d fps, %s", cfg.fps, timer ? "precise timer" : "basic timer");
        return;
    }
    target = limiter_next(target, now.QuadPart, freq.QuadPart / cfg.fps);
    LONGLONG ms = freq.QuadPart / 1000;
    for (LONGLONG left; (left = target - now.QuadPart) > 0; QueryPerformanceCounter(&now)) {
        LARGE_INTEGER due; due.QuadPart = -(left - ms) * 10000 / ms;            /* sleep to 1 ms before, then spin */
        if (timer && left > ms + ms / 2 && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, 100);
        else if (!timer && left > 3 * ms) Sleep(1);
        else YieldProcessor();
    }
}

/* ---- mouse in menus ------------------------------------------------------ */
/* In a window the game holds the mouse while playing and frees it while a cursor is showing. In
 * fullscreen it always holds it. These two branches make a borderless window follow the window rule. */
#define RVA_CLIP   0x5C3594                 /* deciding whether to hold the mouse: fullscreen? then yes */
#define RVA_CURSOR 0x5C3769                 /* which cursor is showing: fullscreen? then none */
bool mouse_known(const BYTE *base)
{
    static const BYTE clip[] = { 0x8B,0x50,0x58, 0x8B,0xCB, 0xFF,0xD2, 0x33,0xDB, 0x85,0xC0, 0x75,0x11, 0x39,0x5D,0xFC, 0x74,0x0C },
                      cursor[] = { 0x8B,0x06, 0x8B,0x50,0x58, 0x89,0x7D,0xF8, 0xFF,0xD2, 0x85,0xC0, 0x74,0x0B, 0x89,0xBE,0x88,0x04,0x00,0x00 };
    return image_size(base) > RVA_CLIP && !memcmp(base + RVA_CLIP, clip, sizeof clip) && !memcmp(base + RVA_CURSOR, cursor, sizeof cursor);
}
static void poke(BYTE *p, BYTE v)           /* one byte, so another thread never sees half a change */
{
    DWORD old; if (*p == v || !VirtualProtect(p, 1, PAGE_EXECUTE_READWRITE, &old)) return;
    *p = v; VirtualProtect(p, 1, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 1);
}
void mouse_free(BYTE *base, bool on)
{
    poke(base + RVA_CLIP + 12, on ? 0x00 : 0x11);       /* jne: jump nowhere / jump */
    poke(base + RVA_CURSOR + 12, on ? 0xEB : 0x74);     /* jmp / je */
}

/* ---- borderless --------------------------------------------------------- */
/* The game's own fullscreen window is already a bare popup at 0,0 of the chosen size.
 * At desktop resolution, not letting Direct3D take exclusive control of the screen is
 * all that is needed, and the game's mouse and menu coordinates stay right. At another
 * resolution they would not, so that keeps the original fullscreen. */
static HWND window; static RECT screen;
static bool active, exclusive;

static bool scaled(HWND w)                  /* does Windows stretch this window (display scaling, no DPI support)? */
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    typedef HANDLE (WINAPI *Get)(HWND); typedef HANDLE (WINAPI *Set)(HANDLE);
    Get get = (Get)(void *)GetProcAddress(u, "GetWindowDpiAwarenessContext"); Set set = (Set)(void *)GetProcAddress(u, "SetThreadDpiAwarenessContext");
    HANDLE was = get && set ? set(get(w)) : NULL;
    MONITORINFOEXW mi; mi.cbSize = sizeof mi; DEVMODEW dm = {}; dm.dmSize = sizeof dm;      /* the mode is always in real pixels */
    bool ok = GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTOPRIMARY), (MONITORINFO *)&mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm);
    if (was) set(was);
    return ok && (LONG)dm.dmPelsWidth != mi.rcMonitor.right - mi.rcMonitor.left;
}

/* Turn a request for exclusive fullscreen into a borderless one, if that is safe here. */
static bool makeBorderless(HWND w, D3DPRESENT_PARAMETERS *pp)
{
    if (!cfg.borderless || pp->Windowed || !w) return false;
    DEVMODEW dm = {}; dm.dmSize = sizeof dm;            /* the desktop's own mode, even while a game has changed it */
    if (!EnumDisplaySettingsW(NULL, ENUM_REGISTRY_SETTINGS, &dm)) return false;
    if (pp->BackBufferWidth != dm.dmPelsWidth || pp->BackBufferHeight != dm.dmPelsHeight) {
        logf("borderless: not used, the game is set to %ux%u and the desktop is %lux%lu", pp->BackBufferWidth, pp->BackBufferHeight, dm.dmPelsWidth, dm.dmPelsHeight);
        return false;
    }
    static int stretch = -1; if (stretch < 0 || !exclusive) stretch = scaled(w);            /* unreliable in exclusive mode */
    if (stretch) { logf("borderless: not used, Windows display scaling applies to the game (see README)"); return false; }
    SetRect(&screen, 0, 0, dm.dmPelsWidth, dm.dmPelsHeight);
    pp->Windowed = TRUE; pp->FullScreen_RefreshRateInHz = 0;
    if (pp->SwapEffect == D3DSWAPEFFECT_FLIP) pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
    return true;
}
/* Leaving exclusive mode can move the window or leave it always on top; put it back. Asynchronous,
 * because this may be the render thread while the window's own thread waits for it. */
static void keepWindow()
{
    static DWORD next; DWORD now = GetTickCount(); RECT r;
    if (!active || (int)(now - next) < 0) return;
    next = now + 500;
    if (IsIconic(window) || !IsWindowVisible(window) || !GetWindowRect(window, &r)) return;
    if (EqualRect(&r, &screen) && !(GetWindowLongW(window, GWL_EXSTYLE) & WS_EX_TOPMOST)) return;
    static int said; if (said < 5) { said++; logf("borderless: window was at %ld,%ld %ldx%ld, putting it back", r.left, r.top, r.right - r.left, r.bottom - r.top); }
    SetWindowPos(window, HWND_NOTOPMOST, 0, 0, screen.right, screen.bottom, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}
/* The game never minimises itself, but something else does on alt-tab, as if it were exclusive.
 * Refuse that, unless the user asked: a taskbar or title command, the Windows key, or Show desktop. */
/* DLLs behind this call, nearest first. A normal stack walk stops where Windows calls back into us, so
 * look for return addresses (values that follow a call instruction) on the stack itself. A hint, not proof. */
static const char *caller()
{
    static char s[300]; HMODULE seen[16]; int count = 0, used = 0; s[0] = 0;
    DWORD_PTR *p = (DWORD_PTR *)__builtin_frame_address(0), *end = (DWORD_PTR *)((NT_TIB *)NtCurrentTeb())->StackBase;
    for (int n = 0; p < end && n < 4096 && count < 16; p++, n++) {
        HMODULE m = NULL; char path[MAX_PATH]; const BYTE *a = (const BYTE *)*p; MEMORY_BASIC_INFORMATION mi;
        if (*p < 0x10000 || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)a, &m)) continue;
        int k = 0; while (k < count && seen[k] != m) k++; if (k < count) continue;
        if (!VirtualQuery(a - 6, &mi, sizeof mi) || mi.State != MEM_COMMIT || !(mi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) continue;
        if (a[-5] != 0xE8 && !(a[-2] == 0xFF && (a[-1] & 0x38) == 0x10) && !(a[-3] == 0xFF && (a[-2] & 0x38) == 0x10) && !(a[-6] == 0xFF && (a[-5] & 0x38) == 0x10)) continue;
        seen[count++] = m; DWORD l = GetModuleFileNameA(m, path, MAX_PATH); if (!l || l >= MAX_PATH) continue;
        const char *f = strrchr(path, '\\'); f = f ? f + 1 : path; int z = lstrlenA(f); if (used + z + 2 > (int)sizeof s) break;
        memcpy(s + used, f, z); used += z; s[used++] = ' '; s[used] = 0;
    }
    return s;
}
static LRESULT CALLBACK watchWindow(int code, WPARAM wp, LPARAM lp)
{
    static DWORD asked; static bool wasAsked;
    if (code == HCBT_SYSCOMMAND && (wp & 0xFFF0) == SC_MINIMIZE) { asked = GetTickCount(); wasAsked = true; }
    int how = LOWORD(lp);
    if (code == HCBT_MINMAX && active && (HWND)wp == window && (how == SW_MINIMIZE || how == SW_SHOWMINIMIZED || how == SW_SHOWMINNOACTIVE || how == SW_FORCEMINIMIZE)) {
        char front[64] = ""; HWND fg = GetForegroundWindow(); if (fg) GetClassNameA(fg, front, sizeof front);
        bool user = (wasAsked && GetTickCount() - asked < 500) || ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) ||
                    !lstrcmpA(front, "Shell_TrayWnd") || !lstrcmpA(front, "WorkerW") || !lstrcmpA(front, "Progman");
        wasAsked = false;
        static int said; if (said < 10) { said++; logf("minimise: %s, type %d, in front: %s, from: %s", user ? "allowed" : "refused", how, front, caller()); }
        if (!user) return 1;
    }
    return CallNextHookEx(NULL, code, wp, lp);
}
static void watch(HWND w)
{
    static DWORD watched; DWORD t = GetWindowThreadProcessId(w, NULL); if (!cfg.borderless || !t || t == watched) return;
    if (SetWindowsHookExW(WH_CBT, watchWindow, NULL, t)) watched = t; else logf("borderless: cannot watch for minimising (%lu)", GetLastError());
}
/* Note what alt-tab really did, a second later. */
static void noteFocus()
{
    static bool had = true; static DWORD at; static int said; if (!active || said >= 10) return;
    bool has = GetForegroundWindow() == window; if (has != had) { had = has; at = GetTickCount(); }
    if (at && GetTickCount() - at > 1000) { at = 0; said++; logf("focus: %s, window %s", has ? "back" : "lost", IsIconic(window) ? "minimised" : IsWindowVisible(window) ? "still visible" : "hidden"); }
}
/* The caller sees the values Direct3D filled in, but still believes in its own fullscreen. */
static void giveBack(D3DPRESENT_PARAMETERS *pp, const D3DPRESENT_PARAMETERS &used, bool changed)
{
    D3DPRESENT_PARAMETERS asked = *pp; *pp = used;
    if (changed) { pp->Windowed = asked.Windowed; pp->FullScreen_RefreshRateInHz = asked.FullScreen_RefreshRateInHz; pp->SwapEffect = asked.SwapEffect; }
}
static void settled(bool borderless, const D3DPRESENT_PARAMETERS &used)
{
    active = borderless; exclusive = !used.Windowed; if (mouseBase) mouse_free(mouseBase, active);
    DEVMODEW dm = {}; dm.dmSize = sizeof dm; EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm);
    logf("display: %ux%u %s, monitor %lu Hz, vsync %s", used.BackBufferWidth, used.BackBufferHeight, active ? "borderless" : exclusive ? "exclusive fullscreen" : "window",
         dm.dmDisplayFrequency, used.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE ? "off" : "on");
}

/* ---- hooks -------------------------------------------------------------- */
#define HR HRESULT STDMETHODCALLTYPE
typedef IDirect3DDevice9 D;
static HR (*oReset)(D *, D3DPRESENT_PARAMETERS *);
static HR (*oPresent)(D *, const RECT *, const RECT *, HWND, const RGNDATA *);
static HR (*oCreateDevice)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);
static IDirect3D9 *(WINAPI *oCreate9)(UINT);

static HR hReset(D *d, D3DPRESENT_PARAMETERS *pp)
{
    if (!pp) return oReset(d, pp);
    D3DPRESENT_PARAMETERS use = *pp; bool b = makeBorderless(pp->hDeviceWindow ? pp->hDeviceWindow : window, &use);
    HRESULT hr = oReset(d, &use);
    if (FAILED(hr) && b) { logf("borderless: reset failed 0x%08lX, using the original fullscreen", hr); b = false; use = *pp; hr = oReset(d, &use); }
    if (SUCCEEDED(hr)) { giveBack(pp, use, b); settled(b, use); }
    return hr;
}
/* For problem reports: long freezes, with the address space left, and when Escape was pressed. */
static void noteStalls(DWORD begin, DWORD end)
{
    static DWORD last, pressed; static int frames; static bool esc; static int said;
    if (last && end - last > 700 && said < 200) {
        MEMORYSTATUSEX m; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m); said++;
        logf("freeze: %lu ms, %lu of it showing the frame, %lu MB of address space free", end - last, end - begin, (DWORD)(m.ullAvailVirtual >> 20));
    }
    last = end;
    bool down = GetForegroundWindow() == window && (GetAsyncKeyState(VK_ESCAPE) & 0x8000); if (down && !esc && said < 200) { said++; logf("key: Escape"); pressed = end; frames = 0; } esc = down;
    if (pressed && ++frames && end - pressed >= 1000) { logf("speed: %d fps in the second after Escape", (int)(frames * 1000ll / (end - pressed))); pressed = 0; }
}
static HR hPresent(D *d, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
    DWORD begin = GetTickCount(); HRESULT hr = oPresent(d, a, b, w, r);
    noteStalls(begin, GetTickCount()); keepWindow(); noteFocus();
    if (cfg.fps) limitFrames();
    return hr;
}
static HR hCreateDevice(IDirect3D9 *d3d, UINT ad, D3DDEVTYPE type, HWND wnd, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
    if (!pp || !out) return oCreateDevice(d3d, ad, type, wnd, flags, pp, out);
    HWND w = pp->hDeviceWindow ? pp->hDeviceWindow : wnd; HRESULT hr = E_FAIL;
    D3DPRESENT_PARAMETERS use = *pp; bool b = makeBorderless(w, &use);
    for (;;) {
        hr = oCreateDevice(d3d, ad, type, wnd, flags, &use, out);
        if (SUCCEEDED(hr) || !b) break;
        logf("borderless: device failed 0x%08lX, using the original fullscreen", hr); b = false; use = *pp;
    }
    if (FAILED(hr)) { logf("CreateDevice 0x%08lX", hr); return hr; }
    window = w; watch(w); giveBack(pp, use, b); settled(b, use);
    textures_device(*out);
    hook(*out, 16, hReset, &oReset); hook(*out, 17, hPresent, &oPresent);
    return hr;
}
static IDirect3D9 *WINAPI hCreate9(UINT v) { IDirect3D9 *d = oCreate9(v); if (d) hook(d, 16, hCreateDevice, &oCreateDevice); return d; }

/* mov ecx,[renderer] ; mov eax,[ecx] ; mov eax,[eax+1F0h] ; lea edx,[ebp+0Ch] */
bool rhi_known(const BYTE *base)
{
    static const BYTE after[] = { 0x8B,0x01, 0x8B,0x80,0xF0,0x01,0x00,0x00, 0x8D,0x55,0x0C };
    if (image_size(base) < RVA_RHI + 4) return false;
    const BYTE *p = base + RVA_RHI_USE;
    return p[0] == 0x8B && p[1] == 0x0D && *(const DWORD *)(p + 2) == (DWORD)(UINT_PTR)(base + RVA_RHI) && !memcmp(p + 6, after, sizeof after);
}

void device_install(BYTE *base)
{
    cfg.borderless = ini_int(L"Display", L"Borderless", 1, 0, 1);
    cfg.fps = ini_int(L"Display", L"FpsLimit", 0, 0, 1000); if (cfg.fps && cfg.fps < 30) cfg.fps = 30;
    if (!ini_int(L"Display", L"FreeMouse", 1, 0, 1)) logf("mouse: held in menus, off in dm.ini");
    else if (cfg.borderless) { if (mouse_known(base)) mouseBase = base; logf(mouseBase ? "mouse: free in menus when borderless" : "mouse: held in menus, the game's code is different"); }
    /* The mod loader runs us from the game's first DirectInput call: the renderer
     * exists by then, its device does not. */
    if (rhi_known(base)) {
        BYTE *rhi = *(BYTE **)(base + RVA_RHI); IDirect3D9 *d3d = rhi ? *(IDirect3D9 **)(rhi + 4) : NULL;
        if (d3d) { hook(d3d, 16, hCreateDevice, &oCreateDevice); logf("display: hooked the renderer"); return; }
    } else logf("display: renderer not recognised");
    /* other loaders may run us before that: catch the import instead */
    oCreate9 = (IDirect3D9 *(WINAPI *)(UINT))iat_hook(base, "d3d9.dll", "Direct3DCreate9", (void *)hCreate9);
    logf(oCreate9 ? "display: hooked Direct3DCreate9" : "display: not installed, so no borderless or frame limit");
}
