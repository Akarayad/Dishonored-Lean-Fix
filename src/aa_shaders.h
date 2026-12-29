/* FNV-1a hash and size of the game's final FXAA and MLAA pixel shaders,
 * from GlobalShaderCache-PC-D3D-SM3.bin (base game and DLC). */
#pragma once
static const struct { unsigned hash, size; } kAaShaders[] = {
    { 0x7A864C15u, 5748 },  /* MLAA blend */
    { 0xAFEC60B7u, 6468 },  /* MLAA blend */
    { 0xB636F77Bu, 1356 },  /* FXAA */
    { 0x5F0F50BCu, 1356 },  /* FXAA */
    { 0x140957F0u, 1492 },  /* FXAA */
};
