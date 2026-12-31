/* Checks every hook target against the real Dishonored.exe, mapped but never run.
 * Also covers the frame limiter's schedule. Linked at another address so the exe gets its own. */
#include <math.h>
#include "dm.h"
#include <stdio.h>
static int bad; static void ck(bool ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); bad |= !ok; }
/* stand-ins for what the start of a climb calls, to see what it chooses */
static DWORD blocked; static int stays[3], bodyYaw; static void *camera;
static void __thiscall rBits(void *, DWORD bits, int on, int) { if (!on) blocked |= bits; }
static void __thiscall rCamera(void *, void *cls, float, int) { camera = cls; }
static void __thiscall rArms(void *, int arm, int stay, float, int) { stays[arm] = stay; }
static void __thiscall rAnim(void *, int, float) {}
static void __thiscall rIds(void *, int *out) { out[0] = out[1] = 0; }
static void __thiscall rFace(void *, int, int yaw, int, float) { bodyYaw = yaw; }
static float want; static void __thiscall rCam(void *, BYTE *out, float) { ((float *)(out + 8))[2] = want; ((int *)(out + 0x14))[1] = 70000; }
static void __thiscall rDirty(void *, int) {}
static float floorZ, groundZ, wallX;       /* a ledge from wallX on, ground before it */
static void *__cdecl rTrace(void *from, const float *a, const float *b, DWORD, float *hit)
{
    float z = a[0] >= wallX ? floorZ : groundZ; if (z > a[2] || z < b[2]) return NULL;
    ((void **)hit)[1] = from; hit[2] = a[0]; hit[3] = a[1]; hit[4] = z; hit[7] = 1; hit[8] = (a[2] - z) / (a[2] - b[2]); return from;
}
static int movieMs; static float __thiscall rAdvance(void *, float dt, DWORD) { movieMs += (int)(dt * 1000.0); return 1.5f; }
static const int rates[] = { 30, 60, 165, 400, 999, 1500, 4000 };
static void divert(BYTE *at, void *to) { *at = 0xE9; *(LONG *)(at + 1) = (LONG)((BYTE *)to - (at + 5)); }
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
    DWORD *begin = (DWORD *)(b + 0xD016CC);
    const DWORD entries[] = { 0xD016CC, 0xD22B54, 0xDFBB44 }; for (DWORD at : entries) { DWORD *e = (DWORD *)(b + at), v = *e; if (v == 0xA62AE0 || v == 0xAD80A0 || v == 0xE08280) { VirtualProtect(e, 4, PAGE_EXECUTE_READWRITE, &old); *e = v - 0x400000 + (DWORD)b; } }
    dm_init(GetModuleHandleW(NULL), b);
    int (__cdecl *perform)(void *) = (int (__cdecl *)(void *))*(void **)(b + 0xB94778);
    ck(perform(NULL) == 7, "telemetry call fails at once");
    ck(b[0x6C568D] == 0xE8 && *(LONG *)(b + 0x6C568E) != (LONG)0xFF95808E, "lean call redirected");
    ck(!lean_install(b, image_size(b)), "a second copy leaves the lean fix alone");
    ck(mouse_known(b), "mouse code recognised");
    static BYTE was[0x300]; memcpy(was, b + 0x5C3500, sizeof was); mouse_free(b, true); int diff = 0; for (unsigned i = 0; i < sizeof was; i++) diff += was[i] != b[0x5C3500 + i];
    ck(diff == 2 && b[0x5C359F] == 0x75 && b[0x5C35A0] == 0 && b[0x5C3775] == 0xEB && b[0x5C3776] == 0x0B, "freeing the mouse changes exactly two bytes");
    mouse_free(b, false); ck(!memcmp(was, b + 0x5C3500, sizeof was), "and puts them back");
    /* run the game's own mantle turn on stand-in objects: the body must reach the ledge, the view must not move */
    { IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); LONG moved = (LONG)(b - 0x400000);
      BYTE *k = b + 0x6636C0; DWORD o2; IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt); VirtualProtect(b + s->VirtualAddress, s->Misc.VirtualSize, PAGE_EXECUTE_READWRITE, &o2);
      /* Wine leaves addresses unadjusted; do it for the turn and its angle helpers */
      IMAGE_DATA_DIRECTORY rd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC]; bool raw = *(DWORD *)(k + 0x4E) == 0x11F1340;
      for (BYTE *r = b + rd.VirtualAddress, *end = r + rd.Size; raw && r < end && ((IMAGE_BASE_RELOCATION *)r)->SizeOfBlock; r += ((IMAGE_BASE_RELOCATION *)r)->SizeOfBlock) {
          IMAGE_BASE_RELOCATION *h = (IMAGE_BASE_RELOCATION *)r; WORD *w = (WORD *)(h + 1);
          for (DWORD n = (h->SizeOfBlock - 8) / 2; n--; w++) { DWORD at = h->VirtualAddress + (*w & 0xFFF); if (*w >> 12 == 3 && ((at >= 0x6636C0 && at < 0x663900) || (at >= 0x7BB000 && at < 0x7BC000) || (at >= 0x662AE0 && at < 0x662D62)  || (at >= 0x67FE80 && at < 0x67FEC4) || (at >= 0x5FAD20 && at < 0x5FAD60))) *(DWORD *)(b + at) += moved; } }
      static BYTE state[0x200], pawn[0xB00], view[0x300]; *(void **)(state + 0x68) = pawn; *(void **)(pawn + 0x26C) = view;
      *(DWORD *)(state + 0x74) = 0x404; *(int *)(state + 0x90) = 1000; *(int *)(state + 0xA0) = 9000; *(float *)(state + 0xA4) = 0.2f; *(int *)(pawn + 0xD4) = 1000; *(int *)(view + 0xD4) = 1000;
      typedef void (__thiscall *Turn)(void *, float); for (int i = 0; i < 30; i++) ((Turn)k)(state, 0.01f);
      int body = *(int *)(pawn + 0xD4), eye = *(int *)(view + 0xD4); printf("mantle turn: body 1000 -> %d (ledge 9000), view %d\n", body, eye);
      ck(body > 8960 && body < 9040 && eye == 1000, "mantle turns the body, not the view");

      static BYTE action[0x40], fsm[0x100]; static void *table[0x400]; table[0x19C / 4] = (void *)rIds; table[0x3F0 / 4] = (void *)rFace; 
      *(void **)state = table; *(void **)pawn = table; *(void **)(state + 0x50) = action; *(float *)(state + 0x48) = 0.2f;
      *(void **)(b + 0x105FB00) = (void *)1; *(void **)(b + 0x105FB04) = (void *)2;     /* animation camera, player camera */
      divert(b + 0x6B1160, (void *)rBits); divert(b + 0x6ABA00, (void *)rCamera); divert(b + 0x6A1CF0, (void *)rArms); divert(b + 0x6BFD00, (void *)rAnim);
      typedef int (__thiscall *Begin)(void *);
      ((Begin)(b + 0x662AE0))(state); printf("original climb: camera %d, look blocked %d, arms stay %d %d\n", (int)camera, (blocked & 2) != 0, stays[1], stays[2]);
      ck(camera == (void *)1 && (blocked & 2) && stays[1] == 1 && stays[2] == 1, "the original climb blocks looking and uses the animation's camera");
      DWORD other = blocked & ~2; blocked = 0; camera = 0; stays[1] = stays[2] = 1; ((Begin)*begin)(state); printf("patched climb: camera %d, look blocked %d, arms stay %d %d\n", (int)camera, (blocked & 2) != 0, stays[1], stays[2]);
      ck(camera == (void *)2 && blocked == other && !stays[1] && !stays[2] && !*(int *)(action + 0x14), "the patched climb keeps the player's camera and look, and the arms follow the view");

      /* one frame of looking around in mid-climb, then one after it */
      static BYTE isPlayer[4], isMantle[4]; *(void **)(b + 0x105F620) = isPlayer; *(void **)(b + 0x105F084) = isMantle; *(void **)(pawn + 0x30) = isPlayer; *(void **)(state + 0x30) = isMantle;
      *(void **)(pawn + 0xA2C) = fsm; *(void **)(fsm + 0x80) = state; *(int *)(pawn + 0xD4) = 9000; *(int *)(view + 0xD4) = 2000;
      typedef void (__thiscall *Frame)(void *, int, int, int, float); Frame frame = (Frame)(b + 0x1293FC + 5 + *(LONG *)(b + 0x1293FD));
      frame(pawn, 0, 2000, 0, 0.01f); ck(bodyYaw == 9000 && *(int *)(view + 0xD4) == 2000, "in a climb the body stays at the ledge while the view moves");

      *(int *)(view + 0xD4) = -20000; frame(pawn, 0, 0, 0, 0.01f); int held = *(int *)(view + 0xD4); ck((short)(9000 - held) == 21845, "the view cannot be turned right round");
      *(int *)(pawn + 0xD4) = 12000; frame(pawn, 0, 0, 0, 0.01f); ck(*(int *)(view + 0xD4) == held, "the body turning away does not push the view"); *(int *)(pawn + 0xD4) = 9000;

      /* the camera's position: a 30 unit step up as the climb ends must not show */
      static BYTE cam[0x300], pov[0x80]; *(void **)(cam + 0x248) = view; *(void **)(view + 0x248) = pawn; divert(b + 0x6D80A0, (void *)rCam);
      typedef void (__thiscall *Upd)(void *, BYTE *, float); Upd upd = *(Upd *)(b + 0xD22B54); float *at = (float *)(pov + 8), last, most = 0; int *rot = (int *)(pov + 0x14);
      static BYTE model[0x300], sword[0x200], lamp[0x200], gone[0x200], list[3 * 48]; static void *plain[0x100], *light[0x100]; plain[0x270 / 4] = b + 0x12A6C0; divert(b + 0x169890, (void *)rDirty);
      *(void **)model = plain; *(void **)sword = plain; *(void **)gone = plain; *(void **)lamp = light; *(void **)(pawn + 0x3DC) = model; *(void **)(model + 0x27C) = list; *(int *)(model + 0x280) = 3;
      *(void **)list = sword; *(void **)(list + 48) = lamp; *(void **)(list + 96) = gone; gone[0x114] = 4;     /* a sword, something that cannot be hidden, something already hidden */
      static BYTE tube[0x200]; *(void **)(pawn + 0x3E0) = tube; *(float *)(tube + 0x1C4) = 88; divert(b + 0x7CFFF0, (void *)rTrace); floorZ = groundZ = -1e6f; float *feet = (float *)(pawn + 0xCC);
      want = 100; for (int i = 0; i < 50; i++) upd(cam, pov, 0.005f); last = at[2]; ck(last == 100, "climb camera rests where the game puts it");
      ck(model[0x114] == 4 && sword[0x114] == 4 && !lamp[0x114], "arms and what they hold are hidden in a climb");
      *(void **)(fsm + 0x8C) = NULL; want = 130; bool rises = true;
      for (int i = 0; i < 400; i++) { if (i == 3) *(void **)(fsm + 0x80) = NULL; upd(cam, pov, 0.005f); if (at[2] - last > most) most = at[2] - last; rises &= at[2] >= last; last = at[2]; }
      printf("30 unit step: largest move in a frame %.2f, ends at %.2f\n", most, last); ck(rises && most < 4 && last == 130 && rot[1] == 70000, "a step at the end is smoothed away, the direction untouched");
      ck(!model[0x114] && !sword[0x114] && gone[0x114] == 4, "and shown again after it, but nothing the game had hidden");
      want = 500; upd(cam, pov, 0.005f); ck(at[2] == 500, "later the camera is the game's again");
      want = *feet = 0; for (int i = 0; i < 800; i++) upd(cam, pov, 0.005f);       /* learn the eye height again */
      *(void **)(fsm + 0x80) = state; upd(cam, pov, 0.005f); want = *feet = 900; upd(cam, pov, 0.005f); printf("teleport to 900: %.2f\n", at[2]); ck(fabsf(at[2] - 900) < 0.5f, "a teleport is not smoothed"); *feet = 0;
      /* whole climbs as measured in the game: Corvo ends too high and drops; the animation dips the camera, then lifts it past its resting height */
      { static const struct { const char *what; float rise, over, dip, half; int flags; bool finds; float linger, rests, hop, look, turn; } climbs[] = {
            { "standing", 120, 3, 6, 88, 0x400, true }, { "standing, a long drop", 120, 17, 16, 88, 0x400, true }, { "high ledge", 200, 7, 10, 88, 0x400, true },
            { "low ledge", 50, 5, 6, 88, 0x400, true }, { "crouched", 80, 5, 6, 44, 0x420, true }, { "crouched, into a low space", 80, 5, 6, 44, 0x430, true }, { "into a low space", 80, 5, 6, 88, 0x410, true }, { "floor not found", 120, 3, 6, 88, 0x400, false },
            { "slow to settle", 120, 3, 6, 88, 0x400, true, 5, 0, 0 }, { "from a jump", 120, 3, 6, 88, 0x400, true, 5, 0, -6 }, { "rests higher than before", 120, 3, 6, 88, 0x400, true, 0, 5, 0 },
            { "looking up", 120, 3, 6, 88, 0x400, true, 0, 0, 0, 45, 0 }, { "looking down", 120, 3, 6, 88, 0x400, true, 0, 0, 0, -45, 0 }, { "looking up during it", 120, 3, 6, 88, 0x400, true, 0, 0, 0, -20, 60 }, { "crouched, looking up", 80, 5, 6, 44, 0x420, true, 0, 0, 0, 40, 0 } };
        auto tilt = [&](float deg) { rot[0] = (int)(deg * 65536 / 360) & 0xFFFF; return 10 * sinf(deg * 0.0174533f); };      /* the camera rises as he looks up */
        for (auto &c : climbs) {
            float eyes = c.half == 44 ? 30.0f : 64.0f, ground = 5000, start = ground + c.half + 2, stand = start + c.rise, end = 0, peak = -1e9f, sink = 0, late = 0, atEnd = 0;
            groundZ = ground; floorZ = c.finds ? ground + c.rise : -1e6f; wallX = 30; *(float *)(tube + 0x1C4) = c.half; *(int *)(state + 0x74) = c.flags; *(float *)(pawn + 0xC4) = 0; *(float *)(pawn + 0xC8) = 0; *(int *)(pawn + 0xD4) = 0;
            *(void **)(fsm + 0x80) = NULL; *feet = start; want = start + eyes; for (int i = 0; i < 2400; i++) upd(cam, pov, 0.0025f);
            for (int i = 0; i < 2400; i++) { want = start + eyes + tilt(60 * sinf(i * 0.0052f)); upd(cam, pov, 0.0025f); }      /* look around, then at the ledge just before climbing */
            want = start + eyes + tilt(c.look); upd(cam, pov, 0.0025f);
            for (int i = 0; c.hop != 0 && i < 120; i++) { *feet = start + i * 0.1f; want = *feet + eyes + c.hop; upd(cam, pov, 0.0025f); }
            float before = 0, quick = 0;
            *(void **)(fsm + 0x80) = state;
            for (int i = 0; i < 3200; i++) { float t = (i - 320) * 0.0025f, x = t < 0 ? 1 + t / 0.8f : 1, fall = t > 0 ? 490 * t * t : 0; if (fall > c.over) fall = c.over;
                if (i == 320) *(void **)(fsm + 0x80) = NULL;
                *feet = start + (c.rise + c.over) * x - fall; *(float *)(pawn + 0xC4) = x > 0.7f ? (x - 0.7f) * 150 : 0;
                float top = c.linger != 0 ? c.linger : 4, bend = t < 0 ? -4 * x : t < 0.2f ? -4 - c.dip * t / 0.2f : t < 0.7f ? -4 - c.dip + (c.dip + 4 + top) * (t - 0.2f) / 0.5f : t < 1 ? 4 * (1 - (t - 0.7f) / 0.3f) : 0;
                if (c.linger != 0 && t >= 0.7f) bend = t < 2 ? c.linger * (1 - (t - 0.7f) / 1.3f) : 0;
                if (c.rests != 0 && t > 0) bend += t < 0.7f ? c.rests * t / 0.7f : c.rests;
                float deg = c.look + c.turn * (x > 0 ? x : 0), lift = tilt(deg); want = *feet + eyes + bend + lift; upd(cam, pov, 0.0025f); float z = at[2]; if (z > peak) peak = z; if (peak - z > sink) sink = peak - z; if (i == 380) atEnd = z; if (i > 380 && fabsf(z - before) / 0.0025f > quick) quick = fabsf(z - before) / 0.0025f; before = z; end = z; }
            late = end - atEnd; printf("%s: 0.15 s after it %.1f to go at up to %.1f a second, sank %.1f\n", c.what, late, quick, sink); if (c.finds && (c.flags & 0x30) != 0x10) ck((c.rests != 0 ? quick < 8 : late < 2 && late > -2) && sink < 3 && fabsf(end - want) < 0.01f, c.what); else ck(fabsf(end - want) < 0.01f && sink < 25, c.what); }
        *(int *)(state + 0x74) = 0x404; *(float *)(tube + 0x1C4) = 88; floorZ = groundZ = -1e6f; *(int *)(pawn + 0xD4) = 9000; *feet = 0; *(void **)(fsm + 0x80) = NULL; want = 0; for (int i = 0; i < 800; i++) upd(cam, pov, 0.0025f); }
      *(void **)(fsm + 0x80) = state;
      static BYTE next[0x50]; *(void **)(fsm + 0x8C) = next; frame(pawn, 0, 2000, 0, 0.01f); ck(bodyYaw == 9000, "still a climb while the next state is only named"); *(void **)(fsm + 0x8C) = NULL;

      *(void **)(fsm + 0x80) = NULL; *(int *)(view + 0xD4) = 2000; int prev = 9000; bool smooth = true;
      for (int i = 0; i < 30; i++) { frame(pawn, 0, 2000, 0, 0.01f); smooth &= bodyYaw <= prev && prev - bodyYaw < 600; prev = bodyYaw; *(int *)(pawn + 0xD4) = bodyYaw; }
      ck(smooth && bodyYaw == 2000, "after it the body turns back to the view smoothly");
      frame(pawn, 0, 5000, 0, 0.01f); ck(bodyYaw == 5000, "and then follows it at once, as always");
 }
    ck(mantle_ease(100, 65536 + 50, 0.1f, 0.2f) == 75 && mantle_ease(0, 900, 0.3f, 0.2f) == 900, "body turn takes the short way round");
    ck(b[0x1293FC] == 0xE8 && b[0x66ED99] == 0xEB, "body and view are separated");
ck(mantle_view(0, 10000, 0) == 10000 && mantle_view(0, 30000, 0) == 21845 && mantle_view(0, -30000, 0) == -21845 && mantle_view(65000, 70000, 65000) == 70000 && mantle_view(0, 30000, 25000) == 25000 && mantle_view(0, 24000, 25000) == 24000, "view limit, also across the wrap");
    /* menus: one second at several frame rates, through the game's table, against its own rounding */
    { divert(b + 0xA08280, (void *)rAdvance); typedef float (__thiscall *Adv)(void *, float, DWORD); Adv adv = *(Adv *)(b + 0xDFBB44); bool all = true;
      for (int fps : rates) { int plain = 0; movieMs = 0; static int movie[8]; int *m = &movie[fps % 8]; float back = 0; for (int i = 0; i < fps; i++) { plain += (int)((1.0f / fps) * 1000.0); back = adv(m, 1.0f / fps, 0); }
          printf("menu second at %d fps: %d ms originally, %d ms now\n", fps, plain, movieMs); all &= movieMs >= 998 && movieMs <= 1001 && back == 1.5f; }
      movieMs = 0; adv(&all, 0, 0); all &= movieMs == 0; ck(all, "menu timers keep time at any frame rate"); }
    ck(!mantle_install(b) && !menu_install(b), "a second copy leaves the mantle and menus alone");
    VirtualProtect(b + 0x5C5BBC, 8, PAGE_EXECUTE_READWRITE, &old); b[0x5C5BBD] ^= 1; ck(!rhi_known(b), "changed game code is refused");

    LONGLONG t = 1000, now = 1000; bool even = true;
    for (int i = 1; i <= 100; i++) { t = limiter_next(t, now, 100); even &= t == 1000 + 100 * i; now = t + i % 7; }
    ck(even, "limiter keeps rhythm when wake-ups are late");
    ck(limiter_next(t, t + 5000, 100) == t + 5000, "limiter does not rush after a stall");
    return bad;
}
