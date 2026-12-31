/* Swaps in sharpened textures while the game loads them. tools/sharpen_textures.py makes
 * NativeMods\textures.dat from the player's own game files. Nothing is identified by name: the
 * finished data of a texture level is hashed, and replaced if the file has a version of it.
 * Replacements have the same size and format, so memory use does not change. */
#include "dm.h"
#include <d3d9.h>
#include <string.h>

struct Entry { ULONGLONG hash; DWORD width, height, format, size; ULONGLONG at; };
struct Header { char magic[8]; DWORD count, entrySize; };
static Entry *entries; static DWORD count; static HANDLE file = INVALID_HANDLE_VALUE; static wchar_t path[MAX_PATH];

/* 2048 evenly spread 8-byte words; the tool checks that no two textures collide */
ULONGLONG texture_hash(const BYTE *p, DWORD size)
{
    ULONGLONG h = 14695981039346656037ull; DWORD words = size / 8;
    for (DWORD i = 0; i < 2048; i++) { ULONGLONG w; memcpy(&w, p + (DWORD)((ULONGLONG)i * words / 2048) * 8, 8); h = (h ^ w) * 1099511628211ull; h ^= h >> 29; }
    return h;
}

/* ---- hooks -------------------------------------------------------------- */
#define HR HRESULT STDMETHODCALLTYPE
typedef IDirect3DTexture9 T;
static HR (*oCreate)(IDirect3DDevice9 *, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, T **, HANDLE *);
static HR (*oLock)(T *, UINT, D3DLOCKED_RECT *, const RECT *, DWORD);
static HR (*oUnlock)(T *, UINT);
static CRITICAL_SECTION cs;
static struct Lock { T *t; UINT level; D3DLOCKED_RECT r; D3DSURFACE_DESC d; } locks[256]; static int nextLock;

static HR hLock(T *t, UINT level, D3DLOCKED_RECT *r, const RECT *part, DWORD flags)
{
    HRESULT hr = oLock(t, level, r, part, flags); D3DSURFACE_DESC d;
    if (FAILED(hr) || !r || !r->pBits || part || (flags & D3DLOCK_READONLY) || FAILED(t->GetLevelDesc(level, &d)) ||
        (d.Format != D3DFMT_DXT1 && d.Format != D3DFMT_DXT5) || d.Width * d.Height < 128 * 128) return hr;
    EnterCriticalSection(&cs);
    int k = -1; for (int i = 0; i < 256; i++) { if (locks[i].t == t && locks[i].level == level) { k = i; break; } if (!locks[i].t && k < 0) k = i; }
    if (k < 0) { k = nextLock; nextLock = (nextLock + 1) % 256; }
    locks[k].t = t; locks[k].level = level; locks[k].r = *r; locks[k].d = d;
    LeaveCriticalSection(&cs);
    return hr;
}
static void replace(const Lock &l)
{
    static LARGE_INTEGER hz; static int done; static double total, worst; LARGE_INTEGER a, b;
    DWORD row = (l.d.Width + 3) / 4 * (l.d.Format == D3DFMT_DXT1 ? 8 : 16), size = row * ((l.d.Height + 3) / 4);
    if ((DWORD)l.r.Pitch != row) return;                /* never seen for these formats */
    if (!hz.QuadPart) QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&a);
    ULONGLONG h = texture_hash((const BYTE *)l.r.pBits, size); DWORD lo = 0, hi = count;
    while (lo < hi) { DWORD m = (lo + hi) / 2; if (entries[m].hash < h) lo = m + 1; else hi = m; }
    const Entry *e = lo < count ? &entries[lo] : NULL;
    if (!e || e->hash != h || e->width != l.d.Width || e->height != l.d.Height || e->format != (DWORD)l.d.Format || e->size != size) return;
    /* read to a buffer first, so a failed read cannot leave half a texture */
    static BYTE *buf; static DWORD room; if (room < size) { if (buf) VirtualFree(buf, 0, MEM_RELEASE); buf = (BYTE *)VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); room = buf ? size : 0; }
    OVERLAPPED o = {}; o.Offset = (DWORD)e->at; o.OffsetHigh = (DWORD)(e->at >> 32); DWORD got = 0;
    if (!buf || !ReadFile(file, buf, size, &got, &o) || got != size) { static bool said; if (!said) { said = true; logf("textures: read error %lu", GetLastError()); } return; }
    memcpy(l.r.pBits, buf, size);
    QueryPerformanceCounter(&b); double ms = (b.QuadPart - a.QuadPart) * 1000.0 / hz.QuadPart; total += ms; if (ms > worst) worst = ms;
    if (++done == 1 || done == 50 || done % 250 == 0) logf("textures: %d replaced, %.2f ms each on average, slowest %.2f ms", done, total / done, worst);
}
static HR hUnlock(T *t, UINT level)
{
    EnterCriticalSection(&cs);
    for (int i = 0; i < 256; i++) if (locks[i].t == t && locks[i].level == level) { Lock l = locks[i]; locks[i].t = NULL; replace(l); break; }
    LeaveCriticalSection(&cs);
    return oUnlock(t, level);
}
static HR hCreate(IDirect3DDevice9 *d, UINT w, UINT h, UINT n, DWORD use, D3DFORMAT f, D3DPOOL p, T **out, HANDLE *s)
{
    HRESULT hr = oCreate(d, w, h, n, use, f, p, out, s);
    if (SUCCEEDED(hr) && out && *out && !oLock) { hook(*out, 20, hUnlock, &oUnlock); hook(*out, 19, hLock, &oLock); }   /* all textures share one vtable */
    return hr;
}

/* Reads the file once in the background so Windows keeps it in spare memory and swaps need no disk. */
static DWORD WINAPI warm(void *)
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    BYTE *b = (BYTE *)VirtualAlloc(NULL, 1 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); DWORD n;
    while (f != INVALID_HANDLE_VALUE && b && ReadFile(f, b, 1 << 20, &n, NULL) && n) {}
    if (b) VirtualFree(b, 0, MEM_RELEASE);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return 0;
}

void textures_device(IDirect3DDevice9 *d)
{
    if (!count) return;
    static bool once; if (!once) { once = true; HANDLE t = CreateThread(NULL, 0, warm, NULL, 0, NULL); if (t) CloseHandle(t); }
    hook(d, 23, hCreate, &oCreate);
}

void textures_install(const wchar_t *dir)
{
    if (!dir[0]) return;
    wsprintfW(path, L"%s\\textures.dat", dir);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) { logf("textures: no textures.dat, using the originals"); return; }
    if (!ini_int(L"Textures", L"Sharpen", 1, 0, 1)) { logf("textures: off in dm.ini"); return; }
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL);
    Header h = {}; DWORD n = 0; LARGE_INTEGER size = {}; bool ok = file != INVALID_HANDLE_VALUE && GetFileSizeEx(file, &size) && ReadFile(file, &h, sizeof h, &n, NULL) && n == sizeof h &&
        !memcmp(h.magic, "DMTEX01", 8) && h.entrySize == sizeof(Entry) && h.count && h.count < 100000;
    if (ok) { DWORD want = h.count * sizeof(Entry); entries = (Entry *)HeapAlloc(GetProcessHeap(), 0, want); ok = entries && ReadFile(file, entries, want, &n, NULL) && n == want; }
    for (DWORD i = 0; ok && i < h.count; i++) ok = entries[i].at + entries[i].size <= (ULONGLONG)size.QuadPart && (!i || entries[i - 1].hash < entries[i].hash);
    if (!ok) { logf("textures: textures.dat is damaged or from another version, using the originals"); if (file != INVALID_HANDLE_VALUE) CloseHandle(file); return; }
    InitializeCriticalSection(&cs); count = h.count; logf("textures: %lu sharpened textures available", count);
}
