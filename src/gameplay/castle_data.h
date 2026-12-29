/* Peach's castle, decoded from the US ROM at run time: the main hall (castle_inside, area 1,
   room 1) and the castle grounds. Only addresses are built in: no Nintendo data ships with the game. */
#ifndef NUWORLD_GAMEPLAY_CASTLE_DATA_H
#define NUWORLD_GAMEPLAY_CASTLE_DATA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NW_CD_TEXTURES 48
#define NW_CD_TRIS 1400
#define NW_CD_FLOORS 1200
#define NW_CD_TREES 40
#define NW_CD_WATERS 4

typedef enum { NW_CD_HALL, NW_CD_GROUNDS, NW_CD_AREAS } NwCdArea;

typedef struct {
    float pos[3], uv[2]; /* SM64 units; uv in whole textures */
    float col[3];        /* 0..255, lit */
} NwCdVert;

typedef struct {
    uint32_t address;
    int w, h;
    bool clamp_u, clamp_v, cutout, decal, water;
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
    int ntrees, nwaters, tree_texture[2];
    NwCdTri tree[2];                 /* one tree, round its foot, to be turned to the camera */
    float trees[NW_CD_TREES][3];
    float waters[NW_CD_WATERS][5];   /* x1, z1, x2, z2, height */
} NwCdHall;

bool nw_castle_decode(const uint8_t *rom, size_t size, NwCdArea area, NwCdHall *out);

#endif
