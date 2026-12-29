/* DLAA for Dishonored, toggled with F7.
 *
 * Dishonored is a 32-bit D3D9 game and DLSS exists only as 64-bit D3D11+ code.
 * This file, part of leanfix.dll:
 *   - replaces the game's D3D9 device with a D3D9Ex one (needed to share textures)
 *   - records the camera matrix and adds a sub-pixel jitter to it
 *   - right after the game's final colour pass, hands the image and depth to the
 *     64-bit helper and copies the DLAA result back, before the HUD is drawn
 *   - turns the game's own FXAA/MLAA pass, if enabled, into a plain copy
 * If anything is missing or fails, the game's original call goes through. */
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include "shared.h"
#include "aa_shaders.h"

#define RVA_RHI 0x103EC78                   /* pointer to the renderer; +4 is its IDirect3D9 */
#define HELPER_RESOURCE 101

static HMODULE self;
static wchar_t dir[MAX_PATH], ini[MAX_PATH], logPath[MAX_PATH], ngxDir[MAX_PATH], ngxDll[MAX_PATH];
static struct { int enabled, key, startOn, flipX, flipY, trace, mock, overlay, sync, preset, prewarm; float weaponDepth; } cfg;

static void logf(const char *fmt, ...)
{
    char s[512]; va_list v; va_start(v, fmt); int n = vsnprintf(s, sizeof s - 2, fmt, v); va_end(v);
    if (n < 0) return;
    if (n > (int)sizeof s - 3) n = sizeof s - 3;
    s[n++] = '\r'; s[n++] = '\n';
    HANDLE f = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, s, n, &w, NULL); CloseHandle(f); }
}
template <class T> static void drop(T *&p) { if (p) { p->Release(); p = NULL; } }

/* ---- state ------------------------------------------------------------- */
static IDirect3DDevice9Ex *dev;
static LUID adapter;
static bool on, failed, preparing, wanted;
static UINT bbW, bbH;

/* The game creates a PUREDEVICE, which cannot be queried, so track what we need.
 * tex0/rt0/lastResolve are compared or used only while the game has them bound. */
static IDirect3DBaseTexture9 *tex0;         /* every scene shader we care about reads it from s0 */
static IDirect3DSurface9 *rt0;
static bool rt0Scene;                       /* full-size target */
enum { PS_OTHER, PS_AA, PS_FINAL, PS_DEPTH, PS_FOG };
static int psKind;
static IDirect3DTexture9 *sceneCopy;        /* our copy: colour + depth in alpha */
static bool haveDepth, fogDepth;
static struct { IDirect3DPixelShader9 *p; int kind; } known[512]; static int knownCount;

static float vpCur[16], vpPrev[16];
static float trCur[3], trPrev[3];           /* the game renders relative to the camera: shifted = world + tr */
static bool wantTr;
static bool doneThisFrame;
static bool haveCur, havePrev, evaluated;
static UINT frameNo; static int resetFrames; static float jx, jy;
static LARGE_INTEGER lastTick, freq;

/* ---- helper process ----------------------------------------------------- */
static HANDLE hMap, hReq, hDone, hProc, hJob; static LfShared *sh;
static IDirect3DTexture9 *shColor, *shOut; static IDirect3DQuery9 *fence;

static void releaseSurfaces()
{
    /* the helper may be opening these right now */
    if (preparing && hProc) { HANDLE w[] = { hDone, hProc }; WaitForMultipleObjects(2, w, FALSE, 10000); }
    preparing = false;
    drop(shColor); drop(shOut); drop(sceneCopy); drop(fence); haveDepth = false;
}

static void stopHelper()
{
    if (hProc) { TerminateProcess(hProc, 0); CloseHandle(hProc); hProc = NULL; }
    if (sh) { UnmapViewOfFile(sh); sh = NULL; }
    HANDLE *h[] = { &hMap, &hReq, &hDone, &hJob };
    for (int i = 0; i < 4; i++) if (*h[i]) { CloseHandle(*h[i]); *h[i] = NULL; }
}

static void giveUp(const char *why)
{
    logf("DLAA off: %s", why);
    failed = true; on = preparing = false; stopHelper(); releaseSurfaces();
}

static bool extractHelper(wchar_t *path, wchar_t *dataDir)
{
    HRSRC r = FindResourceW(self, MAKEINTRESOURCEW(HELPER_RESOURCE), (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(self, r) : NULL;
    const void *p = g ? LockResource(g) : NULL; DWORD size = r ? SizeofResource(self, r) : 0, w = 0;
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dataDir, MAX_PATH - 64);
    if (!p || !n || n >= MAX_PATH - 64) return false;
    wcscat(dataDir, L"\\DishonoredLeanFix"); CreateDirectoryW(dataDir, NULL);
    wsprintfW(path, L"%s\\leanfix_dlss_%u.exe", dataDir, GetCurrentProcessId());
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    BOOL ok = WriteFile(f, p, size, &w, NULL) && w == size;
    CloseHandle(f);
    return ok;
}

/* Remove helpers left by earlier runs; one that is still running stays locked. */
static void cleanOldHelpers(const wchar_t *dataDir)
{
    wchar_t pat[MAX_PATH]; WIN32_FIND_DATAW fd; wsprintfW(pat, L"%s\\leanfix_dlss_*.exe", dataDir);
    HANDLE h = FindFirstFileW(pat, &fd); if (h == INVALID_HANDLE_VALUE) return;
    do { wsprintfW(pat, L"%s\\%s", dataDir, fd.cFileName); DeleteFileW(pat); } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static bool startHelper()
{
    static wchar_t exe[MAX_PATH], data[MAX_PATH], cmd[MAX_PATH * 4];
    if (hProc) return true;
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", data, MAX_PATH - 64);
    if (n && n < MAX_PATH - 64) { wcscat(data, L"\\DishonoredLeanFix"); cleanOldHelpers(data); }
    if (!extractHelper(exe, data)) { giveUp("could not write the helper to %LOCALAPPDATA%"); return false; }

    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE me = NULL;
    hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(LfShared), NULL);
    hReq = CreateEventW(&sa, FALSE, FALSE, NULL); hDone = CreateEventW(&sa, FALSE, FALSE, NULL);
    sh = hMap ? (LfShared *)MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(LfShared)) : NULL;
    DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &me, SYNCHRONIZE, TRUE, 0);
    if (!sh || !hReq || !hDone || !me) { if (me) CloseHandle(me); giveUp("could not create shared memory"); return false; }
    memset(sh, 0, sizeof *sh);
    sh->magic = LF_MAGIC; sh->luidLow = adapter.LowPart; sh->luidHigh = adapter.HighPart;

    /* pass exactly these four handles, not everything the game has open */
    HANDLE pass[] = { hMap, hReq, hDone, me };
    SIZE_T sz = 0; InitializeProcThreadAttributeList(NULL, 1, 0, &sz);
    LPPROC_THREAD_ATTRIBUTE_LIST al = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, sz);
    STARTUPINFOEXW si = {}; PROCESS_INFORMATION pi = {}; si.StartupInfo.cb = sizeof si;
    BOOL ok = al && InitializeProcThreadAttributeList(al, 1, 0, &sz);
    if (ok) {
        UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, pass, sizeof pass, NULL, NULL);
        si.lpAttributeList = al;
        wsprintfW(cmd, L"\"%s\" %u %u %u %u \"%s\" \"%s\"%s", exe, (UINT)(UINT_PTR)hMap, (UINT)(UINT_PTR)hReq,
                  (UINT)(UINT_PTR)hDone, (UINT)(UINT_PTR)me, ngxDir, data, cfg.mock ? L" mock" : L"");
        ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
                            NULL, NULL, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(al);
    }
    if (al) HeapFree(GetProcessHeap(), 0, al);
    CloseHandle(me);
    if (!ok) { logf("CreateProcess error %lu", GetLastError()); giveUp("could not start the 64-bit helper"); return false; }
    hProc = pi.hProcess;
    hJob = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl = {}; jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (hJob) { SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jl, sizeof jl); AssignProcessToJobObject(hJob, hProc); }
    ResumeThread(pi.hThread); CloseHandle(pi.hThread);
    logf("helper started");
    return true;
}

/* Starting NGX takes a moment, so poll instead of freezing the game. */
static bool helperReady()
{
    if (!hProc) return false;
    if (sh->status == LF_FAILED) { char m[256]; memcpy(m, sh->message, 256); m[255] = 0; giveUp(m); return false; }
    if (WaitForSingleObject(hProc, 0) == WAIT_OBJECT_0) { giveUp("the helper exited"); return false; }
    if (sh->status != LF_READY) return false;
    static HANDLE seen; if (seen != hProc) { seen = hProc; ResetEvent(hDone); logf("helper ready"); }
    return true;
}

/* ---- matrices ----------------------------------------------------------- */
static bool perspective(const float *m)     /* row vectors: clip = pos * m */
{
    float l = m[3]*m[3] + m[7]*m[7] + m[11]*m[11];
    if (!(l > 0.98f && l < 1.02f && (fabsf(m[0]) + fabsf(m[4]) + fabsf(m[8])) > 0.1f)) return false;
    /* water reflections use a tilted near plane, so their depth axis is not the view direction */
    float zz = m[2]*m[2] + m[6]*m[6] + m[10]*m[10], zw = m[2]*m[3] + m[6]*m[7] + m[10]*m[11];
    return zz > 1e-6f && zw > 0 && zw * zw > 0.9999f * zz * l;
}

static bool invert(const double *m, double *o)
{
    double a[4][8];
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { a[r][c] = m[r*4+c]; a[r][c+4] = r == c; }
    for (int c = 0; c < 4; c++) {
        int p = c; for (int r = c + 1; r < 4; r++) if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
        if (fabs(a[p][c]) < 1e-12) return false;
        if (p != c) for (int k = 0; k < 8; k++) { double t = a[p][k]; a[p][k] = a[c][k]; a[c][k] = t; }
        double d = a[c][c]; for (int k = 0; k < 8; k++) a[c][k] /= d;
        for (int r = 0; r < 4; r++) if (r != c) { double f = a[r][c]; for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k]; }
    }
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) o[r*4+c] = a[r][c+4];
    return true;
}

/* move = previous translation - current translation */
bool lf_reproject(const float *cur, const float *prev, const float *move, float *out, float *zA, float *zB)
{
    double c[16], i[16], p[16];
    for (int k = 0; k < 16; k++) { c[k] = cur[k]; p[k] = prev[k]; }
    for (int k = 0; k < 4; k++) p[12+k] += move[0] * p[k] + move[1] * p[4+k] + move[2] * p[8+k];
    if (!invert(c, i)) return false;
    for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) {
        double s = 0; for (int j = 0; j < 4; j++) s += i[r*4+j] * p[j*4+k];
        out[r*4+k] = (float)s;
    }
    double ww = c[3]*c[3] + c[7]*c[7] + c[11]*c[11], zw = c[2]*c[3] + c[6]*c[7] + c[10]*c[11];
    *zA = (float)(zw / ww); *zB = (float)(c[14] - zw / ww * c[15]);
    return true;
}

static float halton(UINT i, UINT b) { float f = 1, r = 0; while (i) { f /= b; r += f * (i % b); i /= b; } return r; }

/* ---- vtable hooks ------------------------------------------------------- */
#define HR HRESULT STDMETHODCALLTYPE
template <class F> static void hook(void *obj, int slot, F fn, F *orig)
{
    void **v = *(void ***)obj + slot; DWORD old;
    if (*v == (void *)fn) return;
    if (VirtualProtect(v, sizeof *v, PAGE_EXECUTE_READWRITE, &old)) {
        *orig = (F)*v; *v = (void *)fn; VirtualProtect(v, sizeof *v, old, &old);
    }
}
typedef IDirect3DDevice9 D;
static HR (*oReset)(D *, D3DPRESENT_PARAMETERS *);
static HR (*oPresent)(D *, const RECT *, const RECT *, HWND, const RGNDATA *);
static HR (*oCreateTexture)(D *, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9 **, HANDLE *);
static HR (*oCreateVolume)(D *, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DVolumeTexture9 **, HANDLE *);
static HR (*oCreateCube)(D *, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DCubeTexture9 **, HANDLE *);
static HR (*oCreateVB)(D *, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9 **, HANDLE *);
static HR (*oCreateIB)(D *, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9 **, HANDLE *);
static HR (*oSetRenderTarget)(D *, DWORD, IDirect3DSurface9 *);
static HR (*oSetTexture)(D *, DWORD, IDirect3DBaseTexture9 *);
static HR (*oDraw)(D *, D3DPRIMITIVETYPE, UINT, UINT);
static HR (*oDrawIdx)(D *, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
static HR (*oDrawUP)(D *, D3DPRIMITIVETYPE, UINT, const void *, UINT);
static HR (*oDrawIdxUP)(D *, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void *, D3DFORMAT, const void *, UINT);
static HR (*oSetVSConst)(D *, UINT, const float *, UINT);
static HR (*oCreatePS)(D *, const DWORD *, IDirect3DPixelShader9 **);
static HR (*oSetPS)(D *, IDirect3DPixelShader9 *);
static HR (*oCreateDevice)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);
static IDirect3D9 *(WINAPI *oCreate9)(UINT);

static bool tracing;
#define TRACE(...) do { if (tracing) logf(__VA_ARGS__); } while (0)

/* D3D9Ex has no managed pool; a dynamic default-pool resource can be locked the same way. */
static void unmanage(DWORD &usage, D3DPOOL &pool) { if (pool == D3DPOOL_MANAGED) { pool = D3DPOOL_DEFAULT; usage |= D3DUSAGE_DYNAMIC; } }
static HR hCreateTexture(D *d, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9 **t, HANDLE *s)
{ unmanage(u, p); return oCreateTexture(d, w, h, l, u, f, p, t, s); }
static HR hCreateVolume(D *d, UINT w, UINT h, UINT z, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DVolumeTexture9 **t, HANDLE *s)
{ unmanage(u, p); return oCreateVolume(d, w, h, z, l, u, f, p, t, s); }
static HR hCreateCube(D *d, UINT e, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DCubeTexture9 **t, HANDLE *s)
{ unmanage(u, p); return oCreateCube(d, e, l, u, f, p, t, s); }
static HR hCreateVB(D *d, UINT n, DWORD u, DWORD fvf, D3DPOOL p, IDirect3DVertexBuffer9 **b, HANDLE *s)
{ unmanage(u, p); return oCreateVB(d, n, u, fvf, p, b, s); }
static HR hCreateIB(D *d, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DIndexBuffer9 **b, HANDLE *s)
{ unmanage(u, p); return oCreateIB(d, n, u, f, p, b, s); }

/* Is this name in the shader's constant table? */
static bool uses(const BYTE *b, UINT n, const char *name)
{
    UINT l = (UINT)strlen(name) + 1;
    for (UINT i = 0; i + l <= n; i++) if (b[i] == (BYTE)name[0] && !memcmp(b + i, name, l)) return true;
    return false;
}
static HR hCreatePS(D *d, const DWORD *code, IDirect3DPixelShader9 **out)
{
    HRESULT hr = oCreatePS(d, code, out);
    if (SUCCEEDED(hr) && out && *out) {
        UINT n = 0; (*out)->GetFunction(NULL, &n);
        UINT h = 2166136261u; const BYTE *b = (const BYTE *)code;
        for (UINT i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
        int kind = PS_OTHER;
        for (unsigned i = 0; i < sizeof kAaShaders / sizeof *kAaShaders; i++)
            if (kAaShaders[i].hash == h && kAaShaders[i].size == n) kind = PS_AA;
        if (!kind && uses(b, n, "gLinearToGammaRamp") && uses(b, n, "gSceneColor")) kind = PS_FINAL;
        if (!kind && uses(b, n, "SceneColorTexture")) {
            if (uses(b, n, "gLayerColors")) kind = PS_FOG;
            else if (uses(b, n, "ScreenToShadowMatrix")) kind = PS_DEPTH;
        }
        for (int i = 0; i < knownCount; i++)    /* address reused by a different shader */
            if (known[i].p == *out) known[i] = known[--knownCount];
        if (kind && knownCount < 512) { known[knownCount].p = *out; known[knownCount++].kind = kind; }
    }
    return hr;
}
static HR hSetPS(D *d, IDirect3DPixelShader9 *p)
{
    psKind = PS_OTHER;
    for (int i = 0; p && i < knownCount; i++) if (known[i].p == p) { psKind = known[i].kind; break; }
    return oSetPS(d, p);
}
static HR hSetTexture(D *d, DWORD s, IDirect3DBaseTexture9 *t) { if (s == 0) tex0 = t; return oSetTexture(d, s, t); }
static HR hSetRenderTarget(D *d, DWORD i, IDirect3DSurface9 *s)
{
    HRESULT hr = oSetRenderTarget(d, i, s);
    if (i == 0 && SUCCEEDED(hr)) {
        rt0 = s; rt0Scene = false;
        if (s) {
            D3DSURFACE_DESC q; if (SUCCEEDED(s->GetDesc(&q))) { rt0Scene = q.Width == bbW && q.Height == bbH; TRACE("RT %p %ux%u fmt %d", s, q.Width, q.Height, q.Format); }
        }
    }
    return hr;
}

static HR hSetVSConst(D *d, UINT start, const float *v, UINT count)
{
    if (start == 0 && count >= 4 && v && rt0Scene && perspective(v)) {
        if (!haveCur) { memcpy(vpCur, v, sizeof vpCur); haveCur = wantTr = true; memset(trCur, 0, sizeof trCur); TRACE("camera %g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g",
            v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14],v[15]); }
        if (count >= 6 && wantTr) { memcpy(trCur, v + 20, sizeof trCur); wantTr = false; }
        if (on && evaluated && !doneThisFrame && count <= 256) {
            static float t[1024]; memcpy(t, v, count * 16);
            float ox = 2 * jx / bbW, oy = -2 * jy / bbH;
            for (int r = 0; r < 4; r++) { t[r*4] += ox * v[r*4+3]; t[r*4+1] += oy * v[r*4+3]; }
            return oSetVSConst(d, start, t, count);
        }
    } else if (start == 5 && v && wantTr) {     /* sent right after the camera matrix */
        memcpy(trCur, v, sizeof trCur); wantTr = false; TRACE("camera translation %g %g %g", v[0], v[1], v[2]);
    }
    return oSetVSConst(d, start, v, count);
}

static DWORD prepareStart;
/* True once the helper has opened the shared textures and warmed up. Never waits. */
static bool ensureSurfaces()
{
    if (shColor && shOut && sceneCopy && fence) {
        if (!preparing) return true;
        if (WaitForSingleObject(hDone, 0) != WAIT_OBJECT_0) {
            if (GetTickCount() - prepareStart > 60000) giveUp("DLSS took too long to start");
            return false;
        }
        preparing = false;
        if (sh->result != 1) { char m[256]; memcpy(m, sh->message, 256); m[255] = 0; giveUp(m[0] ? m : "DLSS did not start"); return false; }
        logf("DLAA ready after %lu ms in the background", GetTickCount() - prepareStart);
        return true;
    }
    HANDLE a = NULL, b = NULL, c = NULL; HRESULT hr;
    releaseSurfaces();
    if (FAILED(hr = oCreateTexture(dev, bbW, bbH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &shColor, &a)) ||
        FAILED(hr = oCreateTexture(dev, bbW, bbH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &sceneCopy, &b)) ||
        FAILED(hr = oCreateTexture(dev, bbW, bbH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &shOut, &c)) ||
        FAILED(hr = dev->CreateQuery(D3DQUERYTYPE_EVENT, &fence))) {
        logf("shared texture error 0x%08lX", hr); giveUp("could not create shared textures"); return false;
    }
    sh->width = bbW; sh->height = bbH;
    sh->hColor = (uint32_t)(UINT_PTR)a; sh->hDepth = (uint32_t)(UINT_PTR)b; sh->hOut = (uint32_t)(UINT_PTR)c;
    sh->sync = cfg.sync; sh->preset = cfg.preset;
    sh->generation++; resetFrames = 2;
    logf("surfaces %ux%u", bbW, bbH);
    sh->prepare = 1; sh->result = 0; prepareStart = GetTickCount(); preparing = true; SetEvent(hReq);
    return false;
}

/* Scene colour carries view depth in alpha. The game's shadow and fog passes read
 * it, so whatever texture they are given is the right one, and is complete. */
static void takeDepth()
{
    TRACE("depth read by %s, texture %p, camera %d", psKind == PS_FOG ? "fog" : "shadow", tex0, haveCur);
    if (!on || !sceneCopy || !haveCur || !tex0 || (haveDepth && (psKind != PS_FOG || fogDepth)) || tex0->GetType() != D3DRTYPE_TEXTURE) return;
    D3DSURFACE_DESC q; IDirect3DTexture9 *t = (IDirect3DTexture9 *)tex0; IDirect3DSurface9 *a = NULL, *b = NULL;
    if (FAILED(t->GetLevelDesc(0, &q)) || q.Format != D3DFMT_A16B16G16R16F || q.Width != bbW || q.Height != bbH || !(q.Usage & D3DUSAGE_RENDERTARGET)) return;
    if (SUCCEEDED(t->GetSurfaceLevel(0, &a)) && SUCCEEDED(sceneCopy->GetSurfaceLevel(0, &b)) && SUCCEEDED(dev->StretchRect(a, NULL, b, NULL, D3DTEXF_POINT))) {
        haveDepth = true; if (psKind == PS_FOG) fogDepth = true;
    }
    drop(a); drop(b);
}

static double handoffMs, gpuMs;             /* sums for the timing report */

/* Runs DLAA on an image and writes the result to the current target. */
static bool runDLAA(IDirect3DSurface9 *src)
{
    if (!on || !dev || !rt0 || !rt0Scene || !haveCur || !helperReady() || !ensureSurfaces() || !haveDepth) return false;

    if (!havePrev || !evaluated) resetFrames = resetFrames > 1 ? resetFrames : 1;
    float move[3] = {};
    if (havePrev) for (int i = 0; i < 3; i++) move[i] = trPrev[i] - trCur[i];
    if (move[0]*move[0] + move[1]*move[1] + move[2]*move[2] > 1000.0f * 1000.0f) resetFrames = resetFrames > 1 ? resetFrames : 1;   /* cut or teleport */
    if (!lf_reproject(vpCur, havePrev ? vpPrev : vpCur, move, sh->reproject, &sh->zA, &sh->zB)) return false;

    LARGE_INTEGER t0, t1; QueryPerformanceCounter(&t0);
    IDirect3DSurface9 *dst = NULL, *out = NULL;
    bool ok = SUCCEEDED(shColor->GetSurfaceLevel(0, &dst)) && SUCCEEDED(shOut->GetSurfaceLevel(0, &out)) &&
              SUCCEEDED(dev->StretchRect(src, NULL, dst, NULL, D3DTEXF_POINT)) && SUCCEEDED(fence->Issue(D3DISSUE_END));
    if (ok) {
        /* Submit the frame. Waiting for it to finish would stop the CPU and GPU from
         * overlapping and cost far more than DLAA itself, so only do that if asked. */
        DWORD until = GetTickCount() + 500; HRESULT hr = fence->GetData(NULL, 0, D3DGETDATA_FLUSH);
        while (cfg.sync && hr == S_FALSE && (int)(until - GetTickCount()) > 0) { YieldProcessor(); hr = fence->GetData(NULL, 0, D3DGETDATA_FLUSH); }
        ok = hr == S_OK || (hr == S_FALSE && !cfg.sync);
    }
    if (ok) {
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        float ms = lastTick.QuadPart ? (float)((now.QuadPart - lastTick.QuadPart) * 1000.0 / freq.QuadPart) : 16.0f; lastTick = now;
        sh->frameMs = ms;
        /* the image only contains jitter if last frame's DLAA succeeded */
        sh->jitterX = evaluated ? (cfg.flipX ? -jx : jx) : 0; sh->jitterY = evaluated ? (cfg.flipY ? -jy : jy) : 0;
        sh->weaponDepth = cfg.weaponDepth; sh->reset = resetFrames > 0 || ms > 250; sh->result = 0; sh->prepare = 0;
        HANDLE w[] = { hDone, hProc };
        SetEvent(hReq);
        /* first evaluation loads the DLSS model */
        ok = WaitForMultipleObjects(2, w, FALSE, resetFrames ? 10000 : 1000) == WAIT_OBJECT_0 && sh->result == 1;
        if (!ok) { char m[256]; memcpy(m, sh->message, 256); m[255] = 0; giveUp(m[0] ? m : "the helper stopped responding"); }
    }
    if (ok) ok = SUCCEEDED(dev->StretchRect(out, NULL, rt0, NULL, D3DTEXF_POINT));
    drop(dst); drop(out);
    QueryPerformanceCounter(&t1); handoffMs += (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;
    if (ok && resetFrames) resetFrames--;
    static bool said; if (ok && !said) { said = true; logf("first DLAA frame done"); }
    return ok;
}

/* Before a draw. True = skip it. */
static bool beforeDraw()
{
    if (psKind == PS_DEPTH || psKind == PS_FOG) takeDepth();
    if (psKind != PS_AA) return false;
    TRACE("AA pass, source %p target %p, DLAA done %d", tex0, rt0, doneThisFrame);
    if (!on || !tex0 || !rt0 || !rt0Scene || tex0->GetType() != D3DRTYPE_TEXTURE) return false;
    IDirect3DSurface9 *s = NULL; D3DSURFACE_DESC q; bool skip = false;
    if (SUCCEEDED(((IDirect3DTexture9 *)tex0)->GetSurfaceLevel(0, &s)) && SUCCEEDED(s->GetDesc(&q)) &&
        q.Width == bbW && q.Height == bbH && (q.Usage & D3DUSAGE_RENDERTARGET)) {
        /* already done after the final pass: pass the image through unblurred */
        if (doneThisFrame) skip = SUCCEEDED(dev->StretchRect(s, NULL, rt0, NULL, D3DTEXF_POINT));
        else skip = doneThisFrame = runDLAA(s);
    }
    drop(s);
    return skip;
}
static HRESULT afterDraw(HRESULT hr)
{
    if (psKind == PS_FINAL) {
        TRACE("final colour pass, target %p full size %d, camera %d depth %d", rt0, rt0Scene, haveCur, haveDepth);
        if (!doneThisFrame && SUCCEEDED(hr)) doneThisFrame = runDLAA(rt0);
    }
    return hr;
}
static HR hDraw(D *d, D3DPRIMITIVETYPE t, UINT s, UINT n) { return beforeDraw() ? S_OK : afterDraw(oDraw(d, t, s, n)); }
static HR hDrawIdx(D *d, D3DPRIMITIVETYPE t, INT b, UINT m, UINT v, UINT s, UINT n) { return beforeDraw() ? S_OK : afterDraw(oDrawIdx(d, t, b, m, v, s, n)); }
static HR hDrawUP(D *d, D3DPRIMITIVETYPE t, UINT n, const void *v, UINT s) { return beforeDraw() ? S_OK : afterDraw(oDrawUP(d, t, n, v, s)); }
static HR hDrawIdxUP(D *d, D3DPRIMITIVETYPE t, UINT m, UINT v, UINT n, const void *i, D3DFORMAT f, const void *p, UINT s)
{ return beforeDraw() ? S_OK : afterDraw(oDrawIdxUP(d, t, m, v, n, i, f, p, s)); }

/* ---- on-screen message -------------------------------------------------- */
static const char *msg; static DWORD msgUntil;
static void say(const char *m) { msg = m; msgUntil = GetTickCount() + 2500; }
static void drawMessage()
{
    static const struct { char c; BYTE r[7]; } font[] = {
        {'A',{14,17,17,31,17,17,17}},{'D',{30,17,17,17,17,17,30}},{'E',{31,16,16,30,16,16,31}},{'F',{31,16,16,30,16,16,16}},{'G',{14,17,16,23,17,17,14}},
        {'I',{14,4,4,4,4,4,14}},{'L',{16,16,16,16,16,16,31}},{'N',{17,25,21,19,17,17,17}},{'O',{14,17,17,17,17,17,14}},{'R',{30,17,17,30,20,18,17}},
        {'S',{15,16,16,14,1,1,30}},{'T',{31,4,4,4,4,4,4}} };
    if (!msg || !cfg.overlay || (int)(msgUntil - GetTickCount()) <= 0) return;
    IDirect3DSurface9 *bb = NULL; if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    int px = bbH / 360 + 1, x = 8 * px, y = 8 * px, len = (int)strlen(msg);
    RECT back = { x - 3*px, y - 3*px, x + (len * 6 + 2) * px, y + 10*px };
    if (back.right <= (LONG)bbW && back.bottom <= (LONG)bbH) {
        dev->ColorFill(bb, &back, 0xFF101010);
        for (const char *c = msg; *c; c++, x += 6 * px)
            for (unsigned g = 0; g < sizeof font / sizeof *font; g++) if (font[g].c == *c)
                for (int r = 0; r < 7; r++) for (int b = 0; b < 5; b++) if (font[g].r[r] >> (4 - b) & 1) {
                    RECT q = { x + b*px, y + r*px, x + (b+1)*px, y + (r+1)*px }; dev->ColorFill(bb, &q, 0xFFFFFFFF);
                }
    }
    bb->Release();
}

/* ---- frame boundary ----------------------------------------------------- */
static bool pressed(int vk, bool &was) { bool d = (GetAsyncKeyState(vk) & 0x8000) != 0, p = d && !was; was = d; return p; }
/* Average frame rate over a few seconds, each time DLAA is switched, to compare on and off. */
static void timing()
{
    static LARGE_INTEGER start; static int n; static bool state; static int left; static double worst; static LARGE_INTEGER last;
    LARGE_INTEGER here; QueryPerformanceCounter(&here);
    double thisMs = last.QuadPart ? (here.QuadPart - last.QuadPart) * 1000.0 / freq.QuadPart : 0; last = here; if (thisMs > worst) worst = thisMs;
    bool now = on && doneThisFrame;
    if (now != state) { state = now; n = -60; left = 4; worst = 0; }       /* skip the switch itself */
    if (!left || (on && !doneThisFrame)) return;
    if (++n == 0) { QueryPerformanceCounter(&start); handoffMs = gpuMs = 0; return; }
    if (n < 1) return;
    if (now && sh) gpuMs += sh->gpuMs;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    double ms = (t.QuadPart - start.QuadPart) * 1000.0 / freq.QuadPart;
    if (ms < 3000) return;
    if (now) logf("timing: DLAA on  %.0f fps, %.2f ms per frame; DLAA on the GPU %.2f ms, game held up %.2f ms; slowest frame %.1f ms", n * 1000 / ms, ms / n, gpuMs / n, handoffMs / n, worst);
    else logf("timing: DLAA off %.0f fps, %.2f ms per frame; slowest frame %.1f ms", n * 1000 / ms, ms / n, worst);
    n = -1; left--; worst = 0;
}
static void endFrame()
{
    timing();
    static bool k7;
    DWORD pid = 0; HWND fg = GetForegroundWindow(); if (fg) GetWindowThreadProcessId(fg, &pid);
    tracing = false;
    if (pressed(cfg.key, k7) && pid == GetCurrentProcessId()) {
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) { tracing = true; logf("---- trace of one frame (%ux%u, DLAA %d) ----", bbW, bbH, on); }
        else if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) && sh) sh->debugView = (sh->debugView + 1) % 3;
        else if (on) { on = false; say("DLAA OFF"); logf("DLAA off"); }
        else { failed = false; wanted = true; on = startHelper(); if (on) { resetFrames = 2; say("DLAA STARTING"); logf("DLAA on"); } }
    }
    static bool wasFailed; if (failed && !wasFailed && wanted) say("DLAA FAILED"); wasFailed = failed;
    static bool wasDone; if (doneThisFrame && !wasDone) say("DLAA ON"); wasDone = doneThisFrame;

    if (haveCur) { memcpy(vpPrev, vpCur, sizeof vpPrev); memcpy(trPrev, trCur, sizeof trPrev); havePrev = true; } else havePrev = false;
    static int idle; idle = on && helperReady() && !doneThisFrame ? idle + 1 : 0;
    if (preparing) idle = 0;
    if (idle == 300) logf("DLAA is on but has not drawn for 300 frames: camera %d depth %d known shaders %d", haveCur, haveDepth, knownCount);
    evaluated = doneThisFrame; doneThisFrame = haveCur = haveDepth = fogDepth = wantTr = false;
    frameNo = frameNo % 16 + 1; jx = halton(frameNo, 2) - 0.5f; jy = halton(frameNo, 3) - 0.5f;
    if (hProc && !failed && helperReady()) ensureSurfaces();
}
static HR hPresent(D *d, const RECT *a, const RECT *b, HWND w, const RGNDATA *r) { drawMessage(); HRESULT hr = oPresent(d, a, b, w, r); endFrame(); return hr; }

/* ---- device ------------------------------------------------------------- */
static void fullscreenMode(const D3DPRESENT_PARAMETERS *pp, D3DDISPLAYMODEEX *m)
{
    memset(m, 0, sizeof *m); m->Size = sizeof *m; m->Width = pp->BackBufferWidth; m->Height = pp->BackBufferHeight;
    m->RefreshRate = pp->FullScreen_RefreshRateInHz; m->Format = pp->BackBufferFormat; m->ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;
}
static void deviceSize()
{
    IDirect3DSurface9 *bb = NULL; D3DSURFACE_DESC q; bbW = bbH = 0; rt0 = NULL;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) { if (SUCCEEDED(bb->GetDesc(&q))) { bbW = q.Width; bbH = q.Height; } rt0 = bb; bb->Release(); }   /* the implicit target; the swap chain keeps it alive */
    rt0Scene = rt0 != NULL; tex0 = NULL; haveCur = havePrev = evaluated = false; resetFrames = 2;
}
static HR hReset(D *d, D3DPRESENT_PARAMETERS *pp)
{
    releaseSurfaces();
    D3DDISPLAYMODEEX m; if (pp && !pp->Windowed) fullscreenMode(pp, &m);
    HRESULT hr = dev->ResetEx(pp, pp && !pp->Windowed ? &m : NULL);
    if (SUCCEEDED(hr)) deviceSize(); else logf("ResetEx 0x%08lX", hr);
    return hr;
}

static bool usable(IDirect3D9 *d3d, UINT ad)
{
    D3DADAPTER_IDENTIFIER9 id; BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    if (!wow) { logf("DLAA needs 64-bit Windows"); return false; }
    if (cfg.mock) return true;
    if (FAILED(d3d->GetAdapterIdentifier(ad, 0, &id)) || id.VendorId != 0x10DE) { logf("DLAA needs an NVIDIA RTX card"); return false; }
    logf("GPU: %s", id.Description);
    if (GetFileAttributesW(ngxDll) == INVALID_FILE_ATTRIBUTES) { logf("NativeMods\\dlaa\\nvngx_dlss.dll is missing; DLAA is not available"); return false; }
    return true;
}

static HR hCreateDevice(IDirect3D9 *d3d, UINT ad, D3DDEVTYPE type, HWND wnd, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
    typedef HRESULT (WINAPI *CreateEx)(UINT, IDirect3D9Ex **);
    CreateEx fn = (CreateEx)(void *)GetProcAddress(GetModuleHandleW(L"d3d9.dll"), "Direct3DCreate9Ex");
    IDirect3D9Ex *ex = NULL; IDirect3DDevice9Ex *made = NULL;
    if (!dev && pp && out && fn && usable(d3d, ad) && SUCCEEDED(fn(D3D_SDK_VERSION, &ex))) {
        D3DPRESENT_PARAMETERS copy = *pp; D3DDISPLAYMODEEX m; fullscreenMode(pp, &m);
        HRESULT hr = ex->CreateDeviceEx(ad, type, wnd, flags, &copy, copy.Windowed ? NULL : &m, &made);
        ex->GetAdapterLUID(ad, &adapter);
        ex->Release();
        logf("CreateDeviceEx %ux%u windowed %d flags 0x%lX: 0x%08lX", copy.BackBufferWidth, copy.BackBufferHeight, copy.Windowed, flags, hr);
        if (SUCCEEDED(hr)) {
            *pp = copy; dev = made; *out = made; QueryPerformanceFrequency(&freq); deviceSize();
            hook(made, 16, hReset, &oReset); hook(made, 17, hPresent, &oPresent); hook(made, 23, hCreateTexture, &oCreateTexture);
            hook(made, 24, hCreateVolume, &oCreateVolume); hook(made, 25, hCreateCube, &oCreateCube); hook(made, 26, hCreateVB, &oCreateVB);
            hook(made, 27, hCreateIB, &oCreateIB); hook(made, 37, hSetRenderTarget, &oSetRenderTarget);
            hook(made, 65, hSetTexture, &oSetTexture); hook(made, 81, hDraw, &oDraw); hook(made, 82, hDrawIdx, &oDrawIdx);
            hook(made, 83, hDrawUP, &oDrawUP); hook(made, 84, hDrawIdxUP, &oDrawIdxUP); hook(made, 94, hSetVSConst, &oSetVSConst);
            hook(made, 106, hCreatePS, &oCreatePS); hook(made, 107, hSetPS, &oSetPS);
            if (cfg.startOn || cfg.prewarm) { bool ok = startHelper(); wanted = cfg.startOn; on = ok && cfg.startOn; }
            return hr;
        }
    }
    return oCreateDevice(d3d, ad, type, wnd, flags, pp, out);
}
static IDirect3D9 *WINAPI hCreate9(UINT v) { IDirect3D9 *d = oCreate9(v); if (d) hook(d, 16, hCreateDevice, &oCreateDevice); return d; }

extern "C" void dlss_install(HMODULE module, BYTE *base, BOOL knownGame)
{
    self = module;
    GetModuleFileNameW(module, dir, MAX_PATH); wchar_t *s = wcsrchr(dir, L'\\'); if (!s || wcslen(dir) > MAX_PATH - 48) return; s[0] = 0;
    wsprintfW(ngxDir, L"%s\\dlaa", dir); wsprintfW(ini, L"%s\\dlaa.ini", ngxDir); wsprintfW(logPath, L"%s\\leanfix.log", ngxDir);
    wsprintfW(ngxDll, L"%s\\nvngx_dlss.dll", ngxDir);
    /* without its folder this feature is not installed: change nothing */
    DWORD at = GetFileAttributesW(ngxDir); if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) return;
    cfg.enabled = GetPrivateProfileIntW(L"DLAA", L"Enabled", 1, ini);
    cfg.key = GetPrivateProfileIntW(L"DLAA", L"Key", VK_F7, ini);
    cfg.startOn = GetPrivateProfileIntW(L"DLAA", L"StartOn", 0, ini);
    cfg.weaponDepth = (float)GetPrivateProfileIntW(L"DLAA", L"WeaponDepth", 40, ini);
    cfg.flipX = GetPrivateProfileIntW(L"DLAA", L"FlipJitterX", 0, ini); cfg.flipY = GetPrivateProfileIntW(L"DLAA", L"FlipJitterY", 0, ini);
    cfg.sync = GetPrivateProfileIntW(L"DLAA", L"Sync", 0, ini); cfg.preset = GetPrivateProfileIntW(L"DLAA", L"Preset", 0, ini);
    cfg.prewarm = GetPrivateProfileIntW(L"DLAA", L"Preload", 1, ini);
    cfg.overlay = GetPrivateProfileIntW(L"DLAA", L"ShowMessage", 1, ini); cfg.mock = GetPrivateProfileIntW(L"DLAA", L"Mock", 0, ini);
    DeleteFileW(logPath);
    if (!cfg.enabled) return;
    if (!knownGame) { logf("unknown game version: DLAA not installed"); return; }

    /* The mod loader runs us from the game's first DirectInput call: the renderer
     * exists by then, its device does not. */
    BYTE *rhi = *(BYTE **)(base + RVA_RHI);
    IDirect3D9 *d3d = rhi ? *(IDirect3D9 **)(rhi + 4) : NULL;
    if (d3d) { hook(d3d, 16, hCreateDevice, &oCreateDevice); logf("hooked the renderer"); return; }
    /* other loaders may run us before that: catch the import instead */
    void **iat = (void **)(base + 0xB9472C); DWORD old;
    if (VirtualProtect(iat, 4, PAGE_READWRITE, &old)) {
        oCreate9 = (IDirect3D9 *(WINAPI *)(UINT))*iat; *iat = (void *)hCreate9; VirtualProtect(iat, 4, old, &old); logf("hooked Direct3DCreate9");
    }
}
