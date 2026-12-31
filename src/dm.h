/* Shared by the parts of dm.dll. Each part is independent: if one cannot run,
 * it logs why, changes nothing, and the others carry on. */
#pragma once
#include <windows.h>
#define DM_VERSION "2.2.0"

#ifdef __cplusplus
extern "C" {
#endif
void logf_(const char *fmt, ...);
BOOL lean_install(BYTE *base, DWORD imageSize);                 /* lean.c */
#ifdef __cplusplus
}
#define logf logf_

/* core.cpp */
void dm_init(HMODULE module, BYTE *base);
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

/* mantle.cpp: free look while climbing a ledge */
bool mantle_install(BYTE *base);
int mantle_view(int body, int view, int before);
void mantle_follow(float *at, const float *to, float dt, float side, float up, float down);
int mantle_ease(int body, int view, float dt, float left);

/* menu.cpp: menu timers at very high frame rates */
bool menu_install(BYTE *base);
float menu_time(float dt, double *left);

/* textures.cpp: sharpened textures */
struct IDirect3DDevice9;
void textures_install(const wchar_t *dir);
void textures_device(IDirect3DDevice9 *d);
ULONGLONG texture_hash(const BYTE *p, DWORD size);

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
