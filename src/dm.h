/* Shared by the parts of dm.dll. Each part is independent: if one cannot run,
 * it logs why, changes nothing, and the others carry on. */
#pragma once
#include <windows.h>
#define DM_VERSION "2.0.2"

#ifdef __cplusplus
extern "C" {
#endif
void logf_(const char *fmt, ...);
BOOL lean_install(BYTE *base, DWORD imageSize);                 /* lean.c */
#ifdef __cplusplus
}
#define logf logf_
struct IDirect3D9; struct IDirect3DDevice9; struct _D3DPRESENT_PARAMETERS_;

/* core.cpp */
void dm_init(HMODULE module, BYTE *base);
extern wchar_t dmDir[MAX_PATH];                                 /* the NativeMods folder; empty if unusable */
int ini_int(const wchar_t *section, const wchar_t *key, int def, int lo, int hi);
DWORD image_size(const BYTE *base);
/* Address of the import table slot for dll!name in the module at base, or NULL. */
void **iat_slot(BYTE *base, const char *dll, const char *name);
void *iat_hook(BYTE *base, const char *dll, const char *name, void *fn);

/* device.cpp: Direct3D device, borderless window, frame limiter */
void device_install(BYTE *base);
bool rhi_known(const BYTE *base);
bool mouse_known(const BYTE *base);
void mouse_free(BYTE *base, bool on);
LONGLONG limiter_next(LONGLONG target, LONGLONG now, LONGLONG period);

/* dlss.cpp */
void dlss_install(HMODULE module);
bool dlss_create(IDirect3D9 *d3d, UINT ad, int type, HWND wnd, DWORD flags, _D3DPRESENT_PARAMETERS_ *pp, IDirect3DDevice9 **out);
bool dlss_owns(IDirect3DDevice9 *d);
HRESULT dlss_reset(_D3DPRESENT_PARAMETERS_ *pp);
void dlss_before_present();
void dlss_after_present();

/* Replace one entry of a COM object's vtable. */
template <class F> static inline void hook(void *obj, int slot, F fn, F *orig)
{
    void **v = *(void ***)obj + slot; DWORD old;
    if (*v == (void *)fn) return;
    if (VirtualProtect(v, sizeof *v, PAGE_EXECUTE_READWRITE, &old)) {
        *orig = (F)*v; *v = (void *)fn; VirtualProtect(v, sizeof *v, old, &old);
    }
}
#endif
