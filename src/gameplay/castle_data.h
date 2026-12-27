/* Peach's castle main hall (SM64 castle_inside, area 1, room 1), decoded from the US ROM at run
   time. Only addresses are built in: no Nintendo data ships with the game. */
#ifndef NUWORLD_GAMEPLAY_CASTLE_DATA_H
#define NUWORLD_GAMEPLAY_CASTLE_DATA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NW_CD_TEXTURES 16
#define NW_CD_TRIS 800
#define NW_CD_FLOORS 700

typedef struct {
    float pos[3], uv[2]; /* SM64 units; uv in whole textures */
    float col[3];        /* 0..255, lit */
} NwCdVert;

typedef struct {
    uint32_t address;
    int w, h;
    bool clamp_u, clamp_v, cutout, decal;
    uint8_t *abgr; /* w * h * 4; the caller frees */
} NwCdTexture;

typedef struct {
    int texture;
    NwCdVert v[3];
} NwCdTri;

typedef struct {
    int ntextures, ntris, nsolid;
    NwCdTexture textures[NW_CD_TEXTURES];
    NwCdTri tris[NW_CD_TRIS];
    float solid[NW_CD_FLOORS][3][3]; /* collision, wound as SM64 winds it */
} NwCdHall;

bool nw_castle_decode(const uint8_t *rom, size_t size, NwCdHall *out);

#endif
