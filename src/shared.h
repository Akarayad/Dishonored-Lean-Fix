/* Shared between leanfix.dll (32-bit, in the game) and the 64-bit DLSS helper.
 * Fixed-size types only: both sides must agree on the layout. */
#pragma once
#include <stdint.h>
#define LF_MAGIC 0x3253464Cu

enum { LF_STARTING = 0, LF_READY = 1, LF_FAILED = -1 };

typedef struct LfShared {
    uint32_t magic;
    volatile int32_t status;
    char     message[256];          /* why the helper failed, for the log */
    uint32_t luidLow; int32_t luidHigh;
    /* surfaces: bump generation after changing any of these */
    uint32_t generation;
    uint32_t width, height;
    uint32_t hColor, hDepth, hOut;  /* D3D9Ex shared handles */
    /* per frame */
    float    reproject[16];         /* current clip -> previous clip, row vectors */
    float    zA, zB;                /* clip.z = zA * w + zB */
    float    jitterX, jitterY;      /* pixels */
    float    frameMs;
    float    weaponDepth;           /* nearer than this moves with the camera */
    int32_t  reset;
    int32_t  debugView;             /* 0 off, 1 depth, 2 motion */
    int32_t  result;                /* 1 = output written */
    int32_t  sync;                  /* 1 = finish on the GPU before answering */
    int32_t  preset;                /* DLSS model, 0 = NVIDIA default */
    int32_t  prepare;               /* request: open the surfaces and warm up, not a real frame */
    float    gpuMs;                 /* measured GPU time of the helper's work */
} LfShared;

#ifdef __cplusplus
static_assert(sizeof(LfShared) == 4+4+256+8+4+8+12+64+8+8+4+4+4+4+4+16, "layout");
#endif
