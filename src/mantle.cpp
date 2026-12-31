/* Free look while mantling.
 *
 * When Corvo grabs a ledge the game turns both his body and the player's view to face it. The
 * climb moves the way the body faces, so the body has to turn, but the view does not. Normally
 * the body also follows the view on every frame, so during a mantle it is held at the ledge.
 * The game also blocks looking during a climb and shows a camera fixed to the climbing animation;
 * both come from one "look allowed" flag, read when the climb starts. With looking allowed the player
 * keeps the normal camera. The climbing animation moves that up and down, and ends a little above the
 * ledge so that Corvo drops onto it. So for a climb the camera's height is worked out instead: Corvo's
 * own height plus his usual eye height, but never higher than he will stand on the ledge.
 * His arms are made for the fixed camera and look cut off from any other side, so they are hidden.
 * They also carry the point the camera hangs from, so they follow the view as they always do: locking
 * them to the ledge made the camera swing when they were let go.
 *   0xA62AE0  start of a player action, in the mantle's own function table -> start() below
 *   0xAD80A0  the camera's update, from its function table: position smoothed -> smoothed() below
 *   0xA638C3  view yaw += this frame's share of the turn    -> nothing
 *   0xA6ED99  no time to blend: view yaw = ledge at once    -> skipped
 *   0x5293FC  end of UpdateRotation: body follows the view  -> face() below */
#include <math.h>              /* before dm.h, which has its own logf */
#include "dm.h"
#include <string.h>
#include <stdio.h>

#define RVA_BLEND 0x6638BE
#define RVA_SNAP  0x66ED99
#define RVA_FACE  0x1293FC
#define RVA_STATE 0x65F970          /* current state of a state machine */
#define RVA_IS_MANTLE 0x67FE80      /* the state, if it is the mantle state */
#define RVA_IS_PLAYER 0x5FAD20      /* the pawn, if it is the player's (not something possessed) */
#define RVA_TABLE 0xD016CC          /* the mantle state's function table: start */
#define RVA_START 0x662AE0
#define RVA_HIDE  0x12A6C0          /* a component's SetHidden, for the arms and what they hold */
#define RVA_TRACE 0x7CFFF0          /* first thing hit between two points; the game uses it for the floor on landing */
#define ARMS 0x3DC                  /* pawn: its model; model: attachments, 48 bytes each */
#define HELD 0x27C
#define RVA_CAMERA_AT 0xD22B54      /* the camera's function table: update, and what it holds */
#define RVA_CAMERA 0x6D80A0
#define END 1.4f                    /* seconds after a climb until the smoothing is gone */
#define HAND 0.9f                   /* seconds after a climb until the camera's height is handed back to the game */
#define EASE 0.25f                  /* seconds for the body to turn back to the view afterwards */
#define LIMIT (120 * 65536 / 360)   /* how far the view may turn from the body */

typedef void *(__cdecl *Cast)(void *);
typedef void *(__thiscall *State)(void *);
typedef void (__thiscall *Face)(void *pawn, int pitch, int yaw, int roll, float dt);
typedef int (__thiscall *Start)(void *state);
typedef void (__thiscall *Hide)(void *component, int on);
typedef void (__thiscall *Camera)(void *cam, BYTE *out, float dt);
static Start start0; static Hide hide0;
struct Hit { void *next, *actor; float at[3], normal[3], time; DWORD rest[10]; };        /* 0x4C bytes */
typedef void *(__cdecl *Trace)(void *from, const float *start, const float *end, DWORD flags, Hit *hit);
static Trace trace; static Camera camera0;
static void *turning; static float turnLeft;
static Cast isPlayer, isMantle; static State current;
static int &field(void *o, int at) { return *(int *)((BYTE *)o + at); }

/* The view, kept within reach of the body. It is never pushed: when the body turns away the view
 * stays (before = the last view), it only cannot be turned further out. Angles wrap at 65536. */
int mantle_view(int body, int view, int before)
{
    int off = (short)(view - body), was = (short)(before - body), most = was < 0 ? -was : was; if (most < LIMIT) most = LIMIT;
    return off > most ? view - (off - most) : off < -most ? view - (off + most) : view;
}

static void *climbing(void *pawn)
{
    void *player = isPlayer(pawn); BYTE *fsm = player ? *(BYTE **)((BYTE *)player + 0xA2C) : NULL; if (!fsm) return NULL;
    void *now = current(fsm), *still = *(void **)(fsm + 0x80), *m = now ? isMantle(now) : NULL;     /* the next state may be named while this one ends */
    return m ? m : still ? isMantle(still) : NULL;
}

/* Part of the way from body to view: all of it once no time is left. */
int mantle_ease(int body, int view, float dt, float left) { return dt >= left ? view : body + (int)((short)(view - body) * (dt / left)); }

static void __thiscall face(void *pawn, int pitch, int yaw, int roll, float dt)
{
    void *mantle = climbing(pawn), *view = *(void **)((BYTE *)pawn + 0x26C);
    if (mantle && view && (field(mantle, 0x74) & 0x400)) {      /* 0x400: this mantle faces the ledge */
        static int before; int body = field(pawn, 0xD4), now = field(view, 0xD4);
        before = field(view, 0xD4) = mantle_view(body, now, turning == pawn && turnLeft == EASE ? before : now); yaw = body;
        turning = pawn; turnLeft = EASE;
    } else if (turnLeft > 0) {
        if (turning == pawn) yaw = mantle_ease(field(pawn, 0xD4), yaw, dt, turnLeft);
        turnLeft -= dt;
    }
    (*(Face **)pawn)[0x3F0 / 4](pawn, pitch, yaw, roll, dt);
}

static int __thiscall start(void *state)
{
    BYTE *action = *(BYTE **)((BYTE *)state + 0x50); if (!action) return start0(state);
    int &flags = field(action, 0x14), was = flags;
    flags |= 2; int r = start0(state); flags = (flags & ~2) | (was & 2);       /* 2: looking is allowed */
    static int n; if (++n <= 100) logf("mantle: climb %d, looking was %s", n, was & 2 ? "already allowed" : "blocked, now allowed");
    return r;
}

/* Hide the arms model and everything attached to it, and later show exactly what was hidden here.
 * The list is read again each time: a component may be gone by then, and must not be touched. */
static void showArms(void *pawn, bool show)
{
    static void *mine[24]; static int count; static void *owner;
    if (owner != pawn) { owner = pawn; count = 0; }
    BYTE *model = *(BYTE **)((BYTE *)pawn + ARMS); if (!model || (show && !count)) return;
    BYTE *held = *(BYTE **)(model + HELD); int n = held ? field(model, HELD + 4) : 0;
    for (int i = -1; i < n && i < 64; i++) {
        void *c = i < 0 ? model : *(void **)(held + 48 * i); if (!c || (*(void ***)c)[0x270 / 4] != (void *)hide0) continue;
        bool hidden = field(c, 0x114) & 4; int k = 0; while (k < count && mine[k] != c) k++;
        if (show) { if (hidden && k < count) hide0(c, 0); }
        else if (!hidden && (k < count || count < 24)) { if (k == count) mine[count++] = c; hide0(c, 1); }
    }
    if (show) count = 0;
}

/* For problem reports: how far the game's camera, Corvo and the shown camera sink again after a climb,
 * and the two cameras' heights every 0.2 s, all from the moment it ends. */
static void noteDip(float eye, float body, float shown, float stand, float usual, int pitch, const char *kind, float since)
{
    static float top[3], dip[3], start; static bool open; static int said, steps, used; static char path[200]; float now[3] = { eye, body, shown };
    if (since == 0) { open = true; for (int i = 0; i < 3; i++) { top[i] = now[i]; dip[i] = 0; } start = eye; steps = used = 0; path[0] = 0; return; }
    if (!open) return;
    for (int i = 0; i < 3; i++) { if (now[i] > top[i]) top[i] = now[i]; if (top[i] - now[i] > dip[i]) dip[i] = top[i] - now[i]; }
    if (since >= 0.2f * steps && steps < 16 && used < 180) { steps++; used += snprintf(path + used, sizeof path - used, " %.0f/%.0f", eye - start, shown - start); }
    if (since > 3.1f) { open = false; if (++said <= 100) logf("mantle: %s, sank %.1f, Corvo %.1f, shown %.1f, ledge %+.1f, eyes %.1f usually %.1f, looking %+d degrees; height%s", kind, dip[0], dip[1], dip[2], stand > -1e6f ? body - stand : -999, eye - body, usual, (short)pitch * 360 / 65536, path); }
}

/* Where Corvo will stand on what he is climbing: the floor ahead of him or under him, whichever is
 * higher, if it is above where he started. at is his middle, half his half-height. */
static bool ledge(void *pawn, float half, float from, float *stand)
{
    const float *at = (const float *)((BYTE *)pawn + 0xC4); float yaw = field(pawn, 0xD4) * 6.2831853f / 65536; bool found = false;
    for (int ahead = 0; ahead <= 45; ahead += 45) {
        float a[3] = { at[0] + cosf(yaw) * ahead, at[1] + sinf(yaw) * ahead, at[2] + half }, b[3] = { a[0], a[1], at[2] - half - 60 };
        Hit h; memset(&h, 0, sizeof h); trace(pawn, a, b, 0x28DF, &h);
        float s = h.at[2] + half + 2;                               /* the game keeps him 2 above the floor */
        if (!h.actor || h.time <= 0.001f || h.time >= 1 || h.normal[2] < 0.7f || s < from + 10 || (found && s < *stand)) continue;
        *stand = s; found = true;
    }
    return found;
}

/* One frame of following a position: at is the camera, to is where it should be, the taus are the lag in
 * seconds sideways, going up and going down. */
void mantle_follow(float *at, const float *to, float dt, float side, float up, float down)
{
    float d2 = 0; for (int i = 0; i < 3; i++) d2 += (to[i] - at[i]) * (to[i] - at[i]);
    for (int i = 0; i < 3; i++) {
        float tau = i < 2 ? side : to[2] > at[2] ? up : down, k = tau > 0 && d2 < 150 * 150 ? dt / (dt + tau) : 1;    /* further than that is a teleport */
        at[i] += (to[i] - at[i]) * k;
    }
    if (at[2] < to[2] - 30) at[2] = to[2] - 30; else if (at[2] > to[2] + 30) at[2] = to[2] + 30;       /* a jump or fall right after it */
}

/* How high the camera usually is above Corvo's middle. It hangs from the model of his upper body, which
 * tilts with the view, so that depends on how far up or down he looks: one height every 5 degrees,
 * learned as he walks around, for each stance. */
struct Eyes { float half, at[37]; bool set[37], any; };
static float place(int pitch) { float x = ((short)pitch * 360.0f / 65536 + 90) / 5; return x < 0 ? 0 : x > 35.999f ? 35.999f : x; }
static float eyesAt(const Eyes &e, int pitch)
{
    float x = place(pitch); int i = (int)x; float f = x - i;
    if (e.set[i] && e.set[i + 1]) return e.at[i] * (1 - f) + e.at[i + 1] * f;
    int best = -1; for (int k = 0; k < 37; k++) if (e.set[k] && (best < 0 || fabsf(k - x) < fabsf(best - x))) best = k;     /* not seen yet: the nearest */
    return best < 0 ? 0 : e.at[best];
}
static void eyesLearn(Eyes &e, int pitch, float height, float k)
{
    float x = place(pitch); int i = (int)x; float f = x - i, wrong = height - eyesAt(e, pitch);
    for (int n = 0; n < 2; n++) {
        float w = n ? f : 1 - f;
        if (e.set[i + n]) e.at[i + n] += wrong * w * k; else if (w >= 0.5f) { e.at[i + n] = height; e.set[i + n] = e.any = true; }
    }
}
static Eyes eyes[2];
static Eyes &eyesFor(float half)                                    /* standing and crouched differ in height */
{
    static int last; for (int i = 0; i < 2; i++) if (eyes[i].any && fabsf(eyes[i].half - half) < 1) return eyes[last = i];
    int i = eyes[0].any ? eyes[1].any ? 1 - last : 1 : 0; memset(&eyes[i], 0, sizeof eyes[i]); eyes[i].half = half; return eyes[last = i];
}

/* Hold the smoothing for a while after a climb, then let go of it gently. */
static float fade(float since, float hold, float end) { return since < hold ? 1 : since < end ? (end - since) / (end - hold) : 0; }

static void __thiscall smoothed(void *cam, BYTE *out, float dt)
{
    camera0(cam, out, dt);
    static float at[3], since = 9, usualHalf, from, stand, off, bleed, steady, lastBody; static bool known, down, crouch, handed; static void *whose; static const char *kind = "";
    float *to = (float *)(out + 8), eye = to[2];
    BYTE *view = *(BYTE **)((BYTE *)cam + 0x248), *pawn = view ? *(BYTE **)(view + 0x248) : NULL, *tube = pawn && isPlayer(pawn) ? *(BYTE **)(pawn + 0x3E0) : NULL;
    if (!tube) { since = 9; off = 0; whose = NULL; return; }
    float body = *(float *)(pawn + 0xCC), half = *(float *)(tube + 0x1C4), speed = *(float *)(pawn + 0x1BC);
    void *state = climbing(pawn); bool on = state != NULL;
    if (whose != pawn) { whose = pawn; memset(eyes, 0, sizeof eyes); usualHalf = half; off = 0; since = on ? 0 : 9; memcpy(at, to, sizeof at); }
    int pitch = field(out, 0x14); Eyes &e = eyesFor(half); if (!e.any) eyesLearn(e, pitch, eye - body, 1);
    float usual = eyesAt(e, pitch);
    steady = fabsf(body - lastBody) < 0.01f ? steady + dt : 0; lastBody = body;

    if (on) {
        if (since > END && off == 0) memcpy(at, to, sizeof at);
        if (since > 0) { from = body; known = false; }              /* a new climb */
        since = off = 0; down = handed = false;
        bool sneaking = field(state, 0x74) & 0x20; crouch = !sneaking && (field(state, 0x74) & 0x10);     /* already crouched; only room to crouch up there */
        kind = crouch ? "crouched by a low space" : sneaking ? "crouched" : "standing";
        float s; if (ledge(pawn, half, from, &s)) { stand = s; known = true; }
        showArms(pawn, false);
    } else {
        if (since < 9) since += dt;
        if (since > 0.15f) showArms(pawn, true);
        if (body <= stand + 1 || speed > 100 || since > 0.5f) down = true;  /* he stands on it, or has moved on */
    }
    bool sameStance = fabsf(half - usualHalf) < 1;
    if (since > HAND && !handed && since < 9) {                     /* what the game's camera is still off by */
        handed = true; off = !crouch && sameStance ? eye - body - usual : 0; bleed = fabsf(off) > 12 ? fabsf(off) / 0.6f : fabsf(off) / 3 > 1.5f ? fabsf(off) / 3 : 1.5f;        /* above 12 his usual height must be wrong */
    }
    if (off != 0) {                                                 /* it only ever shrinks: by itself as the animation settles, then too slowly to see */
        float now = eye - body - usual;
        if (sameStance) { if (now * off <= 0) off = 0; else if (fabsf(now) < fabsf(off)) off = now; }
        float step = !sameStance ? 20 * dt : since > 1.5f || bleed > 15 ? bleed * dt : 0;
        off = fabsf(off) <= step ? 0 : off > 0 ? off - step : off + step;
    }
    if (since > END && off == 0) {                                  /* the game's camera again */
        noteDip(eye, body, eye, known ? stand : -1e9f, usual, pitch, kind, since);
        /* learn his usual eye height, standing or crouched, but not in a jump or just after a landing */
        usualHalf = half; if (steady > 0.4f && since > 2.5f) eyesLearn(e, pitch, eye - body, dt / (dt + 0.1f));
        return;
    }
    float want[3] = { to[0], to[1], eye - off }, up = (on ? 0.12f : 0.25f), sink = (on ? 0.12f : 0.5f), high = fade(since, 0.4f, END);
    if (!crouch && sameStance) {
        if (!handed) want[2] = (known && !down && body > stand ? body - stand < 20 ? stand : body - 20 : body) + usual;     /* further is a drop behind it, not the usual small one */
        up = 0.05f; sink = 0.15f;
    }
    mantle_follow(at, want, dt, 0.05f * fade(since, 0.2f, 0.6f), up * high, sink * high); memcpy(to, at, sizeof at);
    noteDip(eye, body, at[2], known ? stand : -1e9f, usual, pitch, kind, since);
}

static bool same(const BYTE *p, const BYTE *want, size_t n) { return !memcmp(p, want, n); }
static void put(BYTE *p, const BYTE *v, size_t n)
{
    DWORD old; if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(p, v, n); VirtualProtect(p, n, old, &old); FlushInstructionCache(GetCurrentProcess(), p, n);
}

bool mantle_install(BYTE *base)
{
    static const BYTE blend[] = { 0x8B,0x4D,0xE4, 0x03,0xD8, 0x8B,0x46,0x68, 0x89,0x88,0xD0,0x00 },
        snap[] = { 0x8B,0x55,0xF4, 0x8B,0x4D,0xFC, 0x83,0xEC,0x0C, 0x8B,0xC4, 0x89,0x10, 0x8B,0x56,0x68, 0x89,0x78,0x04, 0x89,0x48,0x08, 0x8B,0x8A,0x6C,0x02,0x00,0x00, 0xE8 },
        call[] = { 0x8B,0x86,0xF0,0x03,0x00,0x00, 0xFF,0xD0, 0x5F,0x5E },
        state[] = { 0x33,0xC0, 0xF6,0x81,0xA4,0x00,0x00,0x00,0x02, 0x75,0x10, 0x8B,0x81,0x8C,0x00,0x00,0x00 },
        begin[] = { 0x55, 0x8B,0xEC, 0x83,0xEC,0x18, 0x56, 0x8B,0xF1, 0x83,0x66,0x54,0xF9, 0x8B,0x4E,0x50, 0x8B,0x49,0x14 },
        camera[] = { 0x8B,0x46,0x50, 0xF6,0x40,0x14,0x02 },
        hide[] = { 0x55, 0x8B,0xEC, 0x8B,0x81,0x14,0x01,0x00,0x00, 0x8B,0x55,0x08, 0x56, 0x8B,0xF0, 0xC1,0xEE,0x02 },
        model[] = { 0x8B,0x8F,0xDC,0x03,0x00,0x00 }, held[] = { 0x8D,0x99,0x7C,0x02,0x00,0x00 },
        find[] = { 0x55, 0x8B,0xEC, 0x83,0xEC,0x58, 0x8B,0x4D,0x14, 0x0F,0x57,0xC0, 0x8B,0x55,0x0C, 0x53 },
        update[] = { 0x53, 0x8B,0xDC, 0x83,0xEC,0x08, 0x83,0xE4,0xF0, 0x83,0xC4,0x04, 0x55, 0x8B,0x6B,0x04 },
        cast[] = { 0x55, 0x8B,0xEC, 0x56, 0x8B,0x75,0x08, 0x85,0xF6, 0x74,0x30, 0x8B,0x0D };
    if (image_size(base) <= RVA_CAMERA_AT + 4 || *(BYTE **)(base + RVA_CAMERA_AT) != base + RVA_CAMERA || !same(base + RVA_CAMERA, update, sizeof update)) return false;
    if (*(BYTE **)(base + RVA_TABLE) != base + RVA_START || !same(base + RVA_START, begin, sizeof begin) || !same(base + 0x662C82, camera, sizeof camera) || !same(base + RVA_HIDE, hide, sizeof hide) || !same(base + RVA_TRACE, find, sizeof find) || !same(base + 0x75775D, model, sizeof model) || !same(base + 0x321713, held, sizeof held) || !same(base + RVA_BLEND, blend, sizeof blend) || !same(base + RVA_SNAP, snap, sizeof snap) || !same(base + RVA_FACE, call, sizeof call) ||
        !same(base + RVA_STATE, state, sizeof state) || !same(base + RVA_IS_MANTLE, cast, sizeof cast) || !same(base + RVA_IS_PLAYER, cast, sizeof cast)) return false;
    isPlayer = (Cast)(base + RVA_IS_PLAYER); isMantle = (Cast)(base + RVA_IS_MANTLE); current = (State)(base + RVA_STATE);
    camera0 = (Camera)(base + RVA_CAMERA); void *smooth = (void *)smoothed; put(base + RVA_CAMERA_AT, (const BYTE *)&smooth, 4);
    start0 = (Start)(base + RVA_START); hide0 = (Hide)(base + RVA_HIDE); trace = (Trace)(base + RVA_TRACE); void *mine = (void *)start; put(base + RVA_TABLE, (const BYTE *)&mine, 4);
    BYTE to[8] = { 0xE8,0,0,0,0, 0x90,0x90,0x90 }; LONG rel = (LONG)((BYTE *)face - (base + RVA_FACE + 5)); memcpy(to + 1, &rel, 4);
    put(base + RVA_FACE, to, 8);                                /* first: holds the body before the view is let go */
    static const BYTE nothing[] = { 0x90,0x90 }, skip[] = { 0xEB,0x1F };
    put(base + RVA_BLEND + 3, nothing, 2); put(base + RVA_SNAP, skip, 2);
    return true;
}
