/* BLOCK BUILD mod. The mod moves the player itself (20 ticks a second), with the level's floor and
   walls, crates, lifts and the placed blocks as solid. Retail still does pickups, enemies and death. */
#include "gameplay/blocks.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <miniz.h>
#include <string.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/mods.h"
#include "gamelib/terrain.h"
#include "gfx/rndr.h"
#include "nu3d/nucamera.h"
#include "nu3d/nugobj.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"
#include "platform/item_art.h"
#include "platform/log.h"
#include "platform/touch_hud.h"

/* Declared by no header. */
extern s32 Level, VEHICLECONTROL;
extern struct creature_s *player;
extern struct cammtx_s GameCam[];
extern struct nucamera_s *pNuCam;
extern struct cursor_s Cursor;
extern s32 warp_level, last_hub;
extern f32 tumble_time, tumble_duration, vtog_time, vtog_duration;
extern struct obj_s bonus_obj[2], death_obj, gempath_obj;
extern struct nuvec_s WallSplList[];
extern s32 WallSplCount;
extern struct cratecube_s Crate[];
extern struct crategroup_s CrateGroup[];
extern s32 CRATEGROUPCOUNT;
extern struct numtx_s numtx_identity;
extern s32 GetCrateType(struct cratecube_s *crt, s32 flags);
extern s32 HitCrates(struct obj_s *obj, s32 destroy);
extern s32 KillPlayer(struct obj_s *obj, s32 anim);
extern s32 HitCreatures(struct obj_s *obj, s32 how, s32 hit_type);
extern void AddKaboom(s32 type, struct nuvec_s *pos, f32 radius);
extern void GameSfx(s32 sfx, struct nuvec_s *pos);
extern void JudderGameCamera(struct cammtx_s *cam, f32 time, struct nuvec_s *pos);
void NuCameraSet(struct nucamera_s *cam);
void Text3D(char *txt, f32 x, f32 y, f32 z, f32 scalex, f32 scaley, f32 scalez, s32 align, s32 colour);

#ifndef __ANDROID__
NwHotbar nw_hotbar; /* touch.c, which owns it, is Android only */
#endif

#define LEVELS 0x23 /* levels below this are played; above are title and cut scenes */
#define WARP_ROOM 0x25
#define BLOCK 0.5f  /* Crash units: the size of a crate */
#define HALF 0.15f  /* half the player's width */
#define TALL 0.9f
#define EYE 0.81f
#define STEP 0.26f
#define TICK 0.05f
#define WALK 0.108f   /* units a tick: 4.3 blocks a second */
#define SPRINT 0.140f /* 5.6 blocks a second */
#define JUMP 0.21f
#define GRAVITY 0.04f
#define DRAG 0.98f
#define REACH 2.25f
#define NO_FLOOR -100000.0f
#define SLOTS 4096
#define MAX_BLOCKS 1500
#define MAX_VERTS 24000
#define MAX_BOXES 192
#define TILE 64
#define ATLAS_W 512
#define ATLAS_H 128

enum { B_NONE, B_GRASS, B_DIRT, B_STONE, B_COBBLE, B_LOG, B_PLANKS, B_LEAVES, B_GLASS, B_SAND, B_BOOM, B_COUNT };
enum { T_GRASS_TOP, T_GRASS_SIDE, T_DIRT, T_STONE, T_COBBLE, T_LOG_SIDE, T_LOG_TOP, T_PLANKS, T_LEAVES, T_GLASS, T_SAND, T_BOOM, T_BOOM_TOP, T_COUNT };

static const char *const block_names[B_COUNT] = { "", "GRASS", "DIRT", "STONE", "COBBLE", "LOG", "PLANKS", "LEAVES", "GLASS", "SAND", "BOOM CRATE" };
/* top, side, bottom */
static const uint8_t block_tiles[B_COUNT][3] = {
    { 0, 0, 0 },
    { T_GRASS_TOP, T_GRASS_SIDE, T_DIRT },
    { T_DIRT, T_DIRT, T_DIRT },
    { T_STONE, T_STONE, T_STONE },
    { T_COBBLE, T_COBBLE, T_COBBLE },
    { T_LOG_TOP, T_LOG_SIDE, T_LOG_TOP },
    { T_PLANKS, T_PLANKS, T_PLANKS },
    { T_LEAVES, T_LEAVES, T_LEAVES },
    { T_GLASS, T_GLASS, T_GLASS },
    { T_SAND, T_SAND, T_SAND },
    { T_BOOM_TOP, T_BOOM, T_BOOM_TOP },
};
/* File names looked for in the player's pack, and the built-in colour (r, g, b). */
static const struct {
    const char *file;
    uint8_t rgb[3];
    uint8_t grain;
} tiles[T_COUNT] = {
    { "grass_top", { 96, 170, 62 }, 34 },  { "grass_side", { 128, 96, 62 }, 30 }, { "dirt", { 128, 92, 60 }, 34 },
    { "stone", { 122, 124, 130 }, 22 },    { "cobblestone", { 112, 112, 112 }, 60 }, { "log_oak", { 104, 78, 46 }, 26 },
    { "log_oak_top", { 170, 136, 82 }, 26 }, { "planks_oak", { 172, 134, 80 }, 20 }, { "leaves_oak", { 52, 118, 46 }, 60 },
    { "glass", { 176, 218, 232 }, 8 },     { "sand", { 220, 204, 150 }, 20 },
    { "nw_boom_side", { 126, 72, 178 }, 16 }, { "nw_boom_top", { 90, 60, 120 }, 16 },
};

typedef struct Cell {
    int16_t x, y, z;
    uint8_t used, type; /* used with type B_NONE: a broken block's slot */
} Cell;

#define MAX_ARROWS 16
#define MAX_PRIMED 32
#define BOLTS 64

enum { S_BLADE, S_BOW, S_BOLTS, S_BOOM, S_SPARKER, S_BLOCKS };

typedef struct Arrow {
    struct nuvec_s pos, vel;
    int life; /* ticks left, 0 free */
    bool stuck;
} Arrow;

typedef struct Primed {
    struct nuvec_s pos; /* the middle of its foot */
    float vy;
    int fuse; /* ticks left, 0 free */
} Primed;

typedef struct Box {
    float x0, y0, z0, x1, y1, z1;
    bool crate;
} Box;

static struct {
    char *root;
    Cell cells[SLOTS];
    int count, used, level;
    bool dirty, on, first_person, ground;
    struct nuvec_s pos, prev, last_obj; /* pos: the feet */
    float vy, yaw, pitch, acc, ground_y, hit_cool;
    int slot, bolts;
    uint8_t slot_block[NW_HOTBAR_SLOTS - S_BLOCKS];
    Arrow arrows[MAX_ARROWS];
    Primed primed[MAX_PRIMED];
    float draw, swing, kx, kz; /* the bow's pull in seconds, the swing's time left, a blast's push */
    u32 held, pressed;
    Uint64 last_ns;
    Box boxes[MAX_BOXES];
    int nboxes;
    bool has_target, has_place;
    int target[3], place[3];
    uint8_t atlas[ATLAS_W * ATLAS_H * 4];
    bool atlas_ready;
    struct numtl_s *mtl_blocks, *mtl_plain;
} b = { .level = -1, .bolts = BOLTS, .slot_block = { B_GRASS, B_DIRT, B_STONE, B_PLANKS } };

/* --- the blocks ------------------------------------------------------------------------------- */

static uint32_t cell_hash(int x, int y, int z)
{
    return ((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u) & (SLOTS - 1);
}

static Cell *cell_find(int x, int y, int z, bool make)
{
    uint32_t i = cell_hash(x, y, z);
    for (int n = 0; n < SLOTS; n++, i = (i + 1) & (SLOTS - 1)) {
        Cell *c = &b.cells[i];
        if (!c->used) {
            if (!make || b.used >= SLOTS - 1) {
                return NULL;
            }
            *c = (Cell){ (int16_t)x, (int16_t)y, (int16_t)z, 1, B_NONE };
            b.used++;
            return c;
        }
        if (c->x == x && c->y == y && c->z == z) {
            return c;
        }
    }
    return NULL;
}

static int block_at(int x, int y, int z)
{
    Cell *c = cell_find(x, y, z, false);
    return c ? c->type : B_NONE;
}

/* Throws the broken blocks' slots away. */
static void cells_compact(void)
{
    static Cell old[SLOTS];
    memcpy(old, b.cells, sizeof(old));
    memset(b.cells, 0, sizeof(b.cells));
    b.used = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (old[i].used && old[i].type != B_NONE) {
            Cell *c = cell_find(old[i].x, old[i].y, old[i].z, true);
            c->type = old[i].type;
        }
    }
}

static bool block_set(int x, int y, int z, int type)
{
    if (b.used > SLOTS * 3 / 4) {
        cells_compact();
    }
    Cell *c = cell_find(x, y, z, type != B_NONE);
    if (!c || c->type == type || (c->type == B_NONE && b.count >= MAX_BLOCKS)) {
        return false;
    }
    b.count += (type != B_NONE) - (c->type != B_NONE);
    c->type = (uint8_t)type;
    b.dirty = true;
    return true;
}

static void world_path(char *path, size_t size, int level)
{
    SDL_snprintf(path, size, "%sblocks_%02d.bin", b.root ? b.root : "", level);
}

static void world_save(void)
{
    if (!b.dirty || !b.root || b.level < 0) {
        return;
    }
    static Cell out[MAX_BLOCKS];
    int n = 0;
    for (int i = 0; i < SLOTS && n < MAX_BLOCKS; i++) {
        if (b.cells[i].used && b.cells[i].type != B_NONE) {
            out[n++] = b.cells[i];
        }
    }
    char path[1024];
    world_path(path, sizeof(path), b.level);
    if (SDL_SaveFile(path, out, (size_t)n * sizeof(Cell))) {
        b.dirty = false;
    }
}

static void world_load(int level)
{
    world_save();
    memset(b.cells, 0, sizeof(b.cells));
    b.count = b.used = 0;
    b.dirty = false;
    b.level = level;
    b.bolts = BOLTS;
    memset(b.arrows, 0, sizeof(b.arrows));
    memset(b.primed, 0, sizeof(b.primed));
    char path[1024];
    size_t size = 0;
    world_path(path, sizeof(path), level);
    Cell *in = b.root ? SDL_LoadFile(path, &size) : NULL;
    for (size_t i = 0; in && i < size / sizeof(Cell); i++) {
        if (in[i].type > B_NONE && in[i].type < B_COUNT) {
            block_set(in[i].x, in[i].y, in[i].z, in[i].type);
        }
    }
    SDL_free(in);
    b.dirty = false;
}

/* --- textures --------------------------------------------------------------------------------- */

#define PACK_NAME "blockpack.jar"

void nw_blocks_set_root(const char *root)
{
    SDL_free(b.root);
    b.root = root ? SDL_strdup(root) : NULL;
}

/* The atlas is type 3: a, b, g, r. */
static void atlas_put(int tile, int x, int y, int r, int g, int bl)
{
    uint8_t *d = &b.atlas[(((tile / 8) * TILE + y) * ATLAS_W + (tile % 8) * TILE + x) * 4];
    d[0] = 255, d[1] = (uint8_t)bl, d[2] = (uint8_t)g, d[3] = (uint8_t)r;
}

/* The mod's own 16x16 art: a colour with grain. */
static void tile_builtin(int t)
{
    for (int y = 0; y < TILE; y++) {
        for (int x = 0; x < TILE; x++) {
            int px = x * 16 / TILE, py = y * 16 / TILE;
            uint32_t h = (uint32_t)(px * 374761393 + py * 668265263 + t * 1442695041);
            h = (h ^ (h >> 13)) * 1274126177u;
            int d = (int)((h >> 16) % (tiles[t].grain + 1u)) - tiles[t].grain / 2;
            const uint8_t *c = tiles[t].rgb;
            if (t == T_GRASS_SIDE && py < 4) {
                c = tiles[T_GRASS_TOP].rgb;
            }
            if ((t == T_PLANKS && py % 4 == 0) || (t == T_LOG_SIDE && px % 4 == 0) || (t == T_GLASS && (px % 15 == 0 || py % 15 == 0))) {
                d -= 40;
            }
            static const uint8_t amber[3] = { 255, 190, 44 };
            if (t == T_BOOM && py >= 5 && py < 11) {
                c = amber;
                if (py >= 7 && py < 9 && px % 3 == 0) d -= 180;
            }
            if (t == T_BOOM_TOP && (px - 8) * (px - 8) + (py - 8) * (py - 8) < 14) {
                c = amber;
            }
            atlas_put(t, x, y, SDL_clamp(c[0] + d, 0, 255), SDL_clamp(c[1] + d, 0, 255), SDL_clamp(c[2] + d, 0, 255));
        }
    }
}

/* One PNG out of the player's own pack over the built-in tile. */
static void tile_from_pack(mz_zip_archive *zip, int t)
{
    static const char *const dirs[] = { "assets/minecraft/textures/blocks/", "textures/blocks/", "" };
    void *png = NULL;
    size_t size = 0;
    for (int i = 0; i < 3 && !png; i++) {
        char name[160];
        SDL_snprintf(name, sizeof(name), "%s%s.png", dirs[i], tiles[t].file);
        png = mz_zip_reader_extract_file_to_heap(zip, name, &size, 0);
    }
    if (!png) {
        return;
    }
    SDL_Surface *raw = SDL_LoadPNG_IO(SDL_IOFromConstMem(png, size), true);
    SDL_Surface *s = raw ? SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (s && s->w > 0 && s->h >= s->w) {
        for (int y = 0; y < TILE; y++) {
            for (int x = 0; x < TILE; x++) {
                const uint8_t *p = (const uint8_t *)s->pixels + (y * s->w / TILE) * s->pitch + (x * s->w / TILE) * 4;
                int r = p[0], g = p[1], bl = p[2], a = p[3];
                if (t == T_GRASS_TOP || t == T_LEAVES) { /* stored grey in packs: tint */
                    r = r * 120 / 255, g = g * 200 / 255, bl = bl * 80 / 255;
                }
                if (a < 128) { /* this version has no see-through blocks: fill with the built-in colour */
                    r = tiles[t].rgb[0], g = tiles[t].rgb[1], bl = tiles[t].rgb[2];
                    if (t == T_LEAVES) r /= 2, g /= 2, bl /= 2;
                }
                atlas_put(t, x, y, r, g, bl);
            }
        }
    }
    SDL_DestroySurface(s);
    SDL_DestroySurface(raw);
    mz_free(png);
}

static void atlas_build(void)
{
    for (int t = 0; t < T_COUNT; t++) {
        tile_builtin(t);
    }
    char path[1024];
    size_t size = 0;
    SDL_snprintf(path, sizeof(path), "%s%s", b.root ? b.root : "", PACK_NAME);
    void *data = b.root ? SDL_LoadFile(path, &size) : NULL;
    mz_zip_archive zip;
    memset(&zip, 0, sizeof(zip));
    if (data && mz_zip_reader_init_mem(&zip, data, size, 0)) {
        for (int t = 0; t < T_COUNT; t++) {
            tile_from_pack(&zip, t);
        }
        mz_zip_reader_end(&zip);
    }
    SDL_free(data);
    b.atlas_ready = true;
}

static void SDLCALL pack_picked(void *user, const char *const *files, int filter)
{
    (void)user, (void)filter;
    if (!files || !files[0] || !b.root) {
        return;
    }
    size_t size = 0;
    void *data = SDL_LoadFile(files[0], &size);
    mz_zip_archive zip;
    memset(&zip, 0, sizeof(zip));
    if (data && mz_zip_reader_init_mem(&zip, data, size, 0)) {
        mz_zip_reader_end(&zip);
        char path[1024];
        SDL_snprintf(path, sizeof(path), "%s%s", b.root, PACK_NAME);
        if (SDL_SaveFile(path, data, size)) {
            b.atlas_ready = false;
            b.mtl_blocks = NULL; /* made again with the new textures */
        }
    } else {
        nw_log_warn(NW_LOG_APP, "blocks: the chosen file is not a .jar or .zip");
    }
    SDL_free(data);
}

static void SDLCALL pack_show_picker(void *user)
{
    (void)user;
    SDL_ShowOpenFileDialog(pack_picked, NULL, NULL, NULL, 0, NULL, false);
}

void nw_blocks_pick_pack(void)
{
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%s%s", b.root ? b.root : "", PACK_NAME);
    b.atlas_ready = false;
    b.mtl_blocks = NULL;
    if (b.root && !SDL_GetPathInfo(path, NULL)) {
        SDL_RunOnMainThread(pack_show_picker, NULL, false);
    }
}

/* --- what is solid ---------------------------------------------------------------------------- */

static void box_add(float x, float y0, float y1, float z, float r, bool crate)
{
    if (b.nboxes < MAX_BOXES && fabsf(x - b.pos.x) < 3.0f + r && fabsf(z - b.pos.z) < 3.0f + r) {
        b.boxes[b.nboxes++] = (Box){ x - r, y0, z - r, x + r, y1, z + r, crate };
    }
}

/* Crates and the round lifts, which the level's terrain does not hold. */
static void boxes_gather(void)
{
    b.nboxes = 0;
    const struct crategroup_s *group = CrateGroup;
    for (int i = 0; i < CRATEGROUPCOUNT; i++, group++) {
        struct cratecube_s *crate = &Crate[group->iCrate];
        for (int j = 0; j < group->nCrates; j++, crate++) {
            s32 type = crate->on ? GetCrateType(crate, 0) : -1;
            if (type != -1 && type != 0) {
                box_add(crate->pos.x, crate->pos.y, crate->pos.y + 0.5f, crate->pos.z, 0.25f, true);
            }
        }
    }
    const struct obj_s *lifts[] = { &bonus_obj[0], &bonus_obj[1], &death_obj, &gempath_obj };
    for (int i = 0; i < 4; i++) {
        const struct obj_s *o = lifts[i];
        if (o->RADIUS > 0.0f) {
            box_add(o->pos.x, o->pos.y + o->bot * o->SCALE, o->pos.y + o->top * o->SCALE, o->pos.z, o->RADIUS * 0.8f, false);
        }
    }
}

static int cell_of(float v)
{
    return (int)floorf(v / BLOCK);
}

/* The first solid box that the player's box at p overlaps. */
static bool overlaps(struct nuvec_s p, Box *hit)
{
    const float e = 0.001f;
    Box me = { p.x - HALF, p.y, p.z - HALF, p.x + HALF, p.y + TALL, p.z + HALF, false };
    for (int x = cell_of(me.x0 + e); x <= cell_of(me.x1 - e); x++) {
        for (int y = cell_of(me.y0 + e); y <= cell_of(me.y1 - e); y++) {
            for (int z = cell_of(me.z0 + e); z <= cell_of(me.z1 - e); z++) {
                if (block_at(x, y, z)) {
                    *hit = (Box){ x * BLOCK, y * BLOCK, z * BLOCK, (x + 1) * BLOCK, (y + 1) * BLOCK, (z + 1) * BLOCK, false };
                    return true;
                }
            }
        }
    }
    for (int i = 0; i < b.nboxes; i++) {
        const Box *k = &b.boxes[i];
        if (me.x0 < k->x1 - e && me.x1 > k->x0 + e && me.y0 < k->y1 - e && me.y1 > k->y0 + e && me.z0 < k->z1 - e &&
            me.z1 > k->z0 + e) {
            *hit = *k;
            return true;
        }
    }
    return false;
}

static float level_floor(struct nuvec_s p)
{
    struct nuvec_s from = { p.x, p.y + STEP, p.z };
    float y = NewShadow(&from, 0.0f);
    return y >= 1999999.0f ? NO_FLOOR : y;
}

/* The level's walls, and its invisible wall splines. */
static bool level_wall(struct nuvec_s from, float dx, float dz)
{
    float len = sqrtf(dx * dx + dz * dz);
    if (len < 0.0001f) {
        return false;
    }
    float far_x = from.x + dx / len * (len + HALF), far_z = from.z + dz / len * (len + HALF);
    for (int i = 0; i + 1 < WallSplCount; i += 2) {
        struct nuvec_s a = WallSplList[i], c = WallSplList[i + 1];
        float rx = far_x - from.x, rz = far_z - from.z, sx = c.x - a.x, sz = c.z - a.z;
        float d = rx * sz - rz * sx;
        if (fabsf(d) < 0.000001f) {
            continue;
        }
        float t = ((a.x - from.x) * sz - (a.z - from.z) * sx) / d;
        float u = ((a.x - from.x) * rz - (a.z - from.z) * rx) / d;
        if (t >= 0.0f && t <= 1.0f && u >= 0.0f && u <= 1.0f) {
            return true;
        }
    }
    struct nuvec_s at = { from.x, from.y + STEP + 0.1f, from.z };
    struct nuvec_s vel = { far_x - from.x, 0.0f, far_z - from.z };
    return NewRayCast(&at, &vel, 0.05f) != 0;
}

/* --- moving ----------------------------------------------------------------------------------- */

static bool crate_hit(const struct creature_s *c, struct nuvec_s at, float bot, float top, u16 attack)
{
    struct obj_s hit = c->obj;
    hit.pos = at;
    hit.bot = bot;
    hit.top = top;
    hit.SCALE = 1.0f;
    hit.RADIUS = 0.2f;
    hit.attack = attack;
    return HitCrates(&hit, 1) != 0;
}

static void walk_axis(float dx, float dz)
{
    struct nuvec_s next = { b.pos.x + dx, b.pos.y, b.pos.z + dz };
    Box hit;
    if ((dx == 0.0f && dz == 0.0f) || level_wall(b.pos, dx, dz)) {
        return;
    }
    if (overlaps(next, &hit)) {
        /* A low edge is stepped on; a block is not. */
        struct nuvec_s up = { next.x, hit.y1, next.z };
        Box other;
        if (!b.ground || hit.y1 - b.pos.y > STEP || overlaps(up, &other)) {
            return;
        }
        next = up;
    }
    b.pos = next;
}

/* A box round `at` for retail's crate and creature tests. */
static struct obj_s hit_volume(const struct creature_s *c, struct nuvec_s at, float radius, float bot, float top, u16 attack)
{
    struct obj_s hit = c->obj;
    hit.pos = at;
    hit.bot = bot;
    hit.top = top;
    hit.SCALE = 1.0f;
    hit.RADIUS = radius;
    hit.attack = attack;
    return hit;
}

static bool creature_hit(const struct creature_s *c, struct nuvec_s at, float radius, int how)
{
    struct obj_s hit = hit_volume(c, at, radius, -radius, radius, 2);
    return HitCreatures(&hit, how, 2) != 0;
}

static void prime(int x, int y, int z, int fuse)
{
    for (int i = 0; i < MAX_PRIMED; i++) {
        if (!b.primed[i].fuse) {
            block_set(x, y, z, B_NONE);
            b.primed[i] = (Primed){ { (x + 0.5f) * BLOCK, y * BLOCK, (z + 0.5f) * BLOCK }, 0.05f, fuse };
            return;
        }
    }
}

/* The blocks in reach go, other boom crates light, and retail's crates, enemies and effects follow. */
static void explode(struct creature_s *c, struct nuvec_s at)
{
    at.y += BLOCK * 0.5f;
    int cx = cell_of(at.x), cy = cell_of(at.y), cz = cell_of(at.z);
    for (int x = -3; x <= 3; x++) {
        for (int y = -3; y <= 3; y++) {
            for (int z = -3; z <= 3; z++) {
                if (x * x + y * y + z * z > 12) continue;
                int type = block_at(cx + x, cy + y, cz + z);
                if (type == B_BOOM) {
                    prime(cx + x, cy + y, cz + z, 10 + ((x * 7 + y * 5 + z * 3) & 15));
                } else if (type != B_NONE) {
                    block_set(cx + x, cy + y, cz + z, B_NONE);
                }
            }
        }
    }
    const struct crategroup_s *group = CrateGroup;
    for (int i = 0; i < CRATEGROUPCOUNT; i++, group++) {
        struct cratecube_s *crate = &Crate[group->iCrate];
        for (int j = 0; j < group->nCrates; j++, crate++) {
            float dx = crate->pos.x - at.x, dy = crate->pos.y - at.y, dz = crate->pos.z - at.z;
            if (crate->on && dx * dx + dy * dy + dz * dz < 4.0f) {
                crate_hit(c, crate->pos, 0.05f, 0.45f, 2);
            }
        }
    }
    for (int i = 0; i < 8; i++) { /* one test takes one creature */
        if (!creature_hit(c, at, 1.8f, 2)) break;
    }
    AddKaboom(8, &at, 4.0f);
    GameSfx(0x33, &at);
    JudderGameCamera(&GameCam[0], 0.5f, 0);
    float dx = b.pos.x - at.x, dy = b.pos.y + TALL * 0.5f - at.y, dz = b.pos.z - at.z;
    float d = sqrtf(dx * dx + dy * dy + dz * dz);
    if (d < 2.5f) { /* thrown, not hurt */
        float push = 0.3f * (1.0f - d / 2.5f);
        float flat = sqrtf(dx * dx + dz * dz) + 0.001f;
        b.kx += dx / flat * push;
        b.kz += dz / flat * push;
        b.vy = SDL_max(b.vy, push);
        b.ground = false;
    }
}

static void shoot(float power)
{
    for (int i = 0; i < MAX_ARROWS && b.bolts > 0; i++) {
        if (b.arrows[i].life) continue;
        float pitch = b.first_person ? b.pitch : -0.05f, speed = 1.5f * power; /* 60 blocks a second, full */
        b.arrows[i] = (Arrow){ { b.pos.x, b.pos.y + EYE - 0.08f, b.pos.z },
                               { sinf(b.yaw) * cosf(pitch) * speed, -sinf(pitch) * speed, cosf(b.yaw) * cosf(pitch) * speed },
                               200, false };
        b.bolts--;
        GameSfx(0x37, &b.pos);
        return;
    }
}

static void arrow_tick(struct creature_s *c, Arrow *a)
{
    a->life--;
    if (a->stuck) {
        float dx = a->pos.x - b.pos.x, dy = a->pos.y - b.pos.y - 0.4f, dz = a->pos.z - b.pos.z;
        if (dx * dx + dz * dz < 0.16f && fabsf(dy) < 0.6f && b.bolts < BOLTS) {
            b.bolts++;
            a->life = 0;
        }
        return;
    }
    const int steps = 8;
    for (int s = 0; s < steps; s++) {
        struct nuvec_s step = { a->vel.x / steps, a->vel.y / steps, a->vel.z / steps };
        struct nuvec_s next = { a->pos.x + step.x, a->pos.y + step.y, a->pos.z + step.z };
        if (creature_hit(c, next, 0.12f, 1) || crate_hit(c, next, -0.08f, 0.08f, 2)) {
            a->life = 0;
            return;
        }
        struct nuvec_s from = { next.x, next.y + 0.3f, next.z }, vel = step;
        float floor = level_floor(from);
        if (block_at(cell_of(next.x), cell_of(next.y), cell_of(next.z)) || (floor > NO_FLOOR && next.y <= floor) ||
            NewRayCast(&a->pos, &vel, 0.02f) != 0) {
            a->stuck = true;
            a->life = 600;
            return;
        }
        a->pos = next;
    }
    a->vel.x *= 0.99f, a->vel.z *= 0.99f;
    a->vel.y = a->vel.y * 0.99f - 0.025f;
}

static void primed_tick(struct creature_s *c, Primed *p)
{
    float next = p->pos.y + p->vy;
    float floor = level_floor(p->pos);
    if (block_at(cell_of(p->pos.x), cell_of(next), cell_of(p->pos.z))) {
        next = (cell_of(next) + 1) * BLOCK;
        p->vy = 0.0f;
    } else if (floor > NO_FLOOR && next < floor) {
        next = floor;
        p->vy = 0.0f;
    }
    p->pos.y = next;
    p->vy = SDL_max((p->vy - GRAVITY) * DRAG, -0.6f);
    if (--p->fuse == 0) {
        explode(c, p->pos);
    }
}

static void things_tick(struct creature_s *c)
{
    for (int i = 0; i < MAX_ARROWS; i++) {
        if (b.arrows[i].life) arrow_tick(c, &b.arrows[i]);
    }
    for (int i = 0; i < MAX_PRIMED; i++) {
        if (b.primed[i].fuse) primed_tick(c, &b.primed[i]);
    }
}

static void physics_tick(struct creature_s *c, float dirx, float dirz)
{
    b.prev = b.pos;
    boxes_gather();
    float speed = (b.held & 0x02u) ? SPRINT : WALK;
    walk_axis(dirx * speed, 0.0f);
    walk_axis(0.0f, dirz * speed);
    walk_axis(b.kx, 0.0f);
    walk_axis(0.0f, b.kz);
    b.kx *= 0.8f, b.kz *= 0.8f;

    if ((b.held & 0x40u) && b.ground) {
        b.vy = JUMP;
        b.ground = false;
    }
    struct nuvec_s next = { b.pos.x, b.pos.y + b.vy, b.pos.z };
    Box hit;
    bool landed = false;
    float floor = level_floor(b.pos);
    if (overlaps(next, &hit)) {
        if (b.vy <= 0.0f) {
            next.y = hit.y1;
            landed = true;
        } else {
            next.y = hit.y0 - TALL;
            if (hit.crate) crate_hit(c, b.pos, 0.85f, 1.15f, 4);
        }
        bool stomp = landed && hit.crate && b.vy < -0.08f && crate_hit(c, next, -0.12f, 0.1f, 4);
        b.vy = 0.0f;
        if (stomp) {
            b.vy = JUMP * 0.8f;
            landed = false;
        }
    }
    /* The level's floor, also just under him while walking down a slope. */
    if (floor > NO_FLOOR && b.vy <= 0.0f && (next.y <= floor || (b.ground && next.y - floor < 0.15f))) {
        next.y = floor;
        b.vy = 0.0f;
        landed = true;
    }
    b.pos = next;
    b.ground = landed;
    if (!landed) {
        b.vy = SDL_max((b.vy - GRAVITY) * DRAG, -0.6f);
    }
}

/* --- aiming, breaking, placing ----------------------------------------------------------------- */

static struct nuvec_s look_dir(void)
{
    return (struct nuvec_s){ sinf(b.yaw) * cosf(b.pitch), -sinf(b.pitch), cosf(b.yaw) * cosf(b.pitch) };
}

static void aim(void)
{
    b.has_target = b.has_place = false;
    if (b.first_person) { /* march the eye's ray */
        struct nuvec_s d = look_dir(), eye = { b.pos.x, b.pos.y + EYE, b.pos.z };
        int last[3] = { cell_of(eye.x), cell_of(eye.y), cell_of(eye.z) };
        for (float t = 0.05f; t < REACH; t += 0.05f) {
            struct nuvec_s p = { eye.x + d.x * t, eye.y + d.y * t, eye.z + d.z * t };
            int q[3] = { cell_of(p.x), cell_of(p.y), cell_of(p.z) };
            if (q[0] == last[0] && q[1] == last[1] && q[2] == last[2]) {
                continue;
            }
            bool block = block_at(q[0], q[1], q[2]) != B_NONE;
            struct nuvec_s from = { p.x, p.y + 0.3f, p.z };
            float floor = level_floor(from);
            if (block || (floor > NO_FLOOR && p.y <= floor)) {
                if (block) {
                    memcpy(b.target, q, sizeof(q));
                    b.has_target = true;
                }
                memcpy(b.place, block ? last : q, sizeof(q));
                b.has_place = true;
                return;
            }
            memcpy(last, q, sizeof(q));
        }
        memcpy(b.place, last, sizeof(last)); /* into the air at full reach: bridges */
        b.has_place = true;
        return;
    }
    /* Third person: the column in front of him. */
    int x = cell_of(b.pos.x + sinf(b.yaw) * 0.55f), z = cell_of(b.pos.z + cosf(b.yaw) * 0.55f);
    int y = cell_of(b.pos.y + 0.1f);
    static const int order_break[4] = { 1, 0, 2, -1 };
    for (int i = 0; i < 4 && !b.has_target; i++) {
        if (block_at(x, y + order_break[i], z)) {
            b.target[0] = x, b.target[1] = y + order_break[i], b.target[2] = z;
            b.has_target = true;
        }
    }
    static const int order_place[3] = { 0, 1, 2 };
    for (int i = 0; i < 3 && !b.has_place; i++) {
        if (!block_at(x, y + order_place[i], z)) {
            b.place[0] = x, b.place[1] = y + order_place[i], b.place[2] = z;
            b.has_place = true;
        }
    }
}

static int held_block(void)
{
    return b.slot >= S_BLOCKS ? b.slot_block[b.slot - S_BLOCKS] : b.slot == S_BOOM ? B_BOOM : B_NONE; /* sparker: none */
}

static void actions(struct creature_s *c, float dt)
{
    if (b.pressed & 0x04u) b.slot = (b.slot + NW_HOTBAR_SLOTS - 1) % NW_HOTBAR_SLOTS;
    if (b.pressed & 0x08u) b.slot = (b.slot + 1) % NW_HOTBAR_SLOTS;
    if (nw_hotbar.tap) {
        b.slot = SDL_clamp(nw_hotbar.tap - 1, 0, NW_HOTBAR_SLOTS - 1);
        nw_hotbar.tap = 0;
    }
    if ((b.pressed & 0x200u) && b.slot >= S_BLOCKS) { /* L3: another block in this slot */
        uint8_t *type = &b.slot_block[b.slot - S_BLOCKS];
        *type = *type >= B_SAND ? B_GRASS : *type + 1;
    }
    if (b.pressed & 0x10u) b.first_person = !b.first_person;
    aim();
    if (b.swing > 0.0f) b.swing -= dt;
    struct nuvec_s front = { b.pos.x + sinf(b.yaw) * 0.45f, b.pos.y, b.pos.z + cosf(b.yaw) * 0.45f };
    if (b.pressed & 0x80u) {
        b.swing = 0.25f;
        bool hit = false;
        if (b.slot == S_BLADE) { /* a wide cut: everything just ahead */
            struct nuvec_s chest = { front.x, front.y + 0.45f, front.z };
            hit = creature_hit(c, chest, 0.55f, 1);
            hit |= crate_hit(c, front, 0.05f, 0.8f, 2);
            b.hit_cool = 0.3f;
            GameSfx(0x39, &front);
        }
        if (!hit && b.has_target) {
            block_set(b.target[0], b.target[1], b.target[2], B_NONE);
        } else if (!hit && b.slot != S_BLADE) { /* a punch */
            crate_hit(c, front, 0.05f, 0.8f, 2);
            b.hit_cool = 0.25f;
        }
    }
    if ((b.pressed & 0x20u) && b.slot == S_SPARKER) {
        b.swing = 0.25f;
        if (b.has_target && block_at(b.target[0], b.target[1], b.target[2]) == B_BOOM) {
            prime(b.target[0], b.target[1], b.target[2], 80); /* four seconds */
            GameSfx(0x26, 0);
        }
    }
    if ((b.pressed & 0x20u) && held_block() != B_NONE && b.has_place &&
        block_set(b.place[0], b.place[1], b.place[2], held_block())) {
        b.swing = 0.2f;
        boxes_gather();
        Box hit;
        if (overlaps(b.pos, &hit)) { /* never inside himself */
            block_set(b.place[0], b.place[1], b.place[2], B_NONE);
        }
    }
    /* The bow: hold circle to pull, let go to shoot. */
    if (b.slot == S_BOW && (b.held & 0x20u) && b.bolts > 0) {
        b.draw += dt;
    } else if (b.draw > 0.0f) {
        float t = SDL_min(b.draw, 1.0f), power = (t * t + 2.0f * t) / 3.0f;
        if (b.slot == S_BOW && power >= 0.1f) shoot(power);
        b.draw = 0.0f;
    }
    b.pressed = 0;
}

/* --- the player ------------------------------------------------------------------------------- */

static bool wanted(const struct creature_s *c)
{
    return c && c == player && ((Level >= 0 && Level < LEVELS) || Level == WARP_ROOM) && nw_mods_enabled(NW_MOD_BLOCKS) &&
           (c->obj.vehicle == -1 || VEHICLECONTROL == 0);
}

/* Retail is moving the player: a level's end, a warp, a lift, leaving a vehicle. */
static bool scripted(const struct creature_s *c)
{
    return c->obj.finished != 0 || c->obj.transporting != 0 || vtog_time < vtog_duration ||
           (Level == WARP_ROOM && ((tumble_time < tumble_duration && last_hub != -1) || warp_level != -1));
}

static bool held_by_menu(void)
{
    return Cursor.wait != 0 ||
           (Cursor.menu != -1 && Cursor.menu != 0x1F && Cursor.menu != 0x21 && Cursor.menu != 0x10);
}

bool nw_blocks_active(const struct creature_s *c)
{
    return b.on && b.level == Level && wanted(c) && !c->obj.dead;
}

struct nupad_s *nw_blocks_pad(struct creature_s *c, struct nupad_s *pad)
{
    static struct nupad_s quiet;
    if (!pad || !nw_blocks_active(c) || scripted(c)) {
        return pad;
    }
    quiet = *pad;
    quiet.paddata = quiet.oldpaddata = quiet.paddata_db = 0;
    return &quiet;
}

static float stick_axis(int raw)
{
    float v = (float)(raw - 128) / 127.0f;
    return fabsf(v) < 0.25f ? 0.0f : SDL_clamp(v, -1.0f, 1.0f);
}

void nw_blocks_move(struct creature_s *c, struct nupad_s *pad)
{
    if (!c || c != player) {
        return;
    }
    if (!wanted(c) || c->obj.dead) {
        b.on = false;
        b.draw = 0.0f;
        nw_hotbar.visible = 0;
        nw_hotbar.tap = 0;
        world_save();
        return;
    }
    if (held_by_menu()) {
        world_save();
        b.last_ns = SDL_GetTicksNS();
        return;
    }
    if (b.level != Level) {
        world_load(Level);
        b.on = false;
    }
    struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };
    float mx = c->obj.pos.x - b.last_obj.x, my = c->obj.pos.y - b.last_obj.y, mz = c->obj.pos.z - b.last_obj.z;
    if (scripted(c) || !b.on || mx * mx + my * my + mz * mz > 4.0f) { /* start from where retail has him */
        b.pos = b.prev = feet;
        b.last_obj = c->obj.pos;
        b.vy = 0.0f;
        b.ground = false;
        b.ground_y = feet.y;
        b.yaw = (float)c->obj.hdg * 0.00009587380f;
        b.acc = 0.0f;
        b.last_ns = SDL_GetTicksNS();
        b.on = true;
        if (scripted(c)) {
            return;
        }
    }

    u32 hold = pad && !c->freeze ? pad->paddata : 0;
    b.pressed |= hold & ~b.held;
    nw_hotbar.visible = 8;
    b.held = hold;

    Uint64 now = SDL_GetTicksNS();
    float dt = SDL_min((float)(now - b.last_ns) * 1e-9f, 0.1f);
    b.last_ns = now;

    /* Looking: the right stick, or the left stick while L2 is held (touch screens). */
    bool looking = (hold & 0x01u) != 0;
    float lx = 0.0f, ly = 0.0f;
    if (pad && (pad->rdata.r_alg_x || pad->rdata.r_alg_y)) {
        lx = stick_axis(pad->rdata.r_alg_x);
        ly = stick_axis(pad->rdata.r_alg_y);
    }
    if (looking) {
        lx = stick_axis(pad->rdata.l_alg_x);
        ly = stick_axis(pad->rdata.l_alg_y);
    }
    if (b.first_person) {
        b.yaw += lx * 2.6f * dt;
        b.pitch = SDL_clamp(b.pitch + ly * 2.0f * dt, -1.4f, 1.4f);
    }

    float dirx = 0.0f, dirz = 0.0f;
    if (!looking && !c->freeze && c->obj.pad_speed > 0.0f) {
        struct nuvec_s stick = { c->obj.pad_dx, 0.0f, c->obj.pad_dz };
        int yrot = b.first_person ? (int)(b.yaw * 10430.378f) & 0xFFFF : GameCam[0].yrot;
        NuVecRotateY(&stick, &stick, yrot);
        float len = sqrtf(stick.x * stick.x + stick.z * stick.z);
        if (len > 0.001f) {
            dirx = stick.x / len, dirz = stick.z / len;
            if (!b.first_person) b.yaw = atan2f(dirx, dirz);
        }
    }

    b.acc = SDL_min(b.acc + dt, TICK * 3.0f);
    while (b.acc >= TICK) {
        b.acc -= TICK;
        physics_tick(c, dirx, dirz);
        things_tick(c);
    }
    boxes_gather();
    actions(c, dt);
    nw_hotbar.selected = b.slot;
    nw_hotbar.count[S_BOLTS] = b.bolts;
    for (int i = S_BLOCKS; i < NW_HOTBAR_SLOTS; i++) {
        memcpy(nw_hotbar.rgb[i], tiles[block_tiles[b.slot_block[i - S_BLOCKS]][0]].rgb, 3);
    }

    c->obj.pos = (struct nuvec_s){ b.pos.x, b.pos.y - c->obj.bot * c->obj.SCALE, b.pos.z };
    c->obj.mom.x = c->obj.mom.z = 0.0f;
    c->obj.mom.y = b.vy / 3.0f; /* 20 Hz units to 60 Hz */
    c->obj.ground = b.ground;
    c->obj.hdg = (u16)((int)(b.yaw * 10430.378f) & 0xFFFF);
    b.last_obj = c->obj.pos;

    if (b.hit_cool > 0.0f) b.hit_cool -= dt;
    c->obj.attack = b.hit_cool > 0.0f ? 2 : (!b.ground && b.vy < 0.0f) ? 4 : 0;
    if (b.ground) b.ground_y = b.pos.y;
    if (b.ground_y - b.pos.y > 15.0f) {
        KillPlayer(&c->obj, 1);
        b.ground_y = b.pos.y;
    }
}

bool nw_blocks_camera(struct cammtx_s *cam)
{
    if (cam != &GameCam[0] || !b.first_person || !player || !nw_blocks_active(player) || scripted(player) || held_by_menu()) {
        return false;
    }
    float t = SDL_clamp(b.acc / TICK, 0.0f, 1.0f);
    struct nuvec_s f = look_dir(), r = { cosf(b.yaw), 0.0f, -sinf(b.yaw) };
    struct nuvec_s u = { f.y * r.z - f.z * r.y, f.z * r.x - f.x * r.z, f.x * r.y - f.y * r.x };
    struct nuvec_s eye = { b.prev.x + (b.pos.x - b.prev.x) * t, b.prev.y + (b.pos.y - b.prev.y) * t + EYE,
                           b.prev.z + (b.pos.z - b.prev.z) * t };
    cam->m = numtx_identity;
    cam->m._00 = r.x, cam->m._01 = r.y, cam->m._02 = r.z;
    cam->m._10 = u.x, cam->m._11 = u.y, cam->m._12 = u.z;
    cam->m._20 = f.x, cam->m._21 = f.y, cam->m._22 = f.z;
    cam->m._30 = eye.x, cam->m._31 = eye.y, cam->m._32 = eye.z;
    cam->vX = r, cam->vY = u, cam->vZ = f, cam->pos = eye;
    pNuCam->mtx = cam->m;
    NuCameraSet(pNuCam);
    return true;
}

/* --- drawing ---------------------------------------------------------------------------------- */

static struct numtl_s *material(struct nutex_s *tex)
{
    struct numtl_s *mtl = NuMtlCreate(1);
    mtl->diffuse.r = mtl->diffuse.g = mtl->diffuse.b = 1.0f;
    mtl->alpha = 1.0f;
    mtl->attrib.cull = 2;
    mtl->attrib.lighting = 2; /* unlit */
    mtl->attrib.zmode = 0;
    mtl->attrib.alpha = 0;
    mtl->attrib.filter = 1;
    mtl->tid = NuTexCreate(tex);
    NuMtlUpdate(mtl);
    return mtl;
}

/* The six faces: corners of a unit cube, and a fixed light for each. */
static const uint8_t faces[6][4][3] = {
    { { 0, 1, 0 }, { 0, 1, 1 }, { 1, 1, 1 }, { 1, 1, 0 } }, /* top */
    { { 0, 0, 1 }, { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 } }, /* bottom */
    { { 0, 1, 0 }, { 1, 1, 0 }, { 1, 0, 0 }, { 0, 0, 0 } }, /* -z */
    { { 1, 1, 1 }, { 0, 1, 1 }, { 0, 0, 1 }, { 1, 0, 1 } }, /* +z */
    { { 0, 1, 1 }, { 0, 1, 0 }, { 0, 0, 0 }, { 0, 0, 1 } }, /* -x */
    { { 1, 1, 0 }, { 1, 1, 1 }, { 1, 0, 1 }, { 1, 0, 0 } }, /* +x */
};
static const int8_t neighbour[6][3] = { { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 } };
static const float light[6] = { 1.0f, 0.5f, 0.8f, 0.8f, 0.65f, 0.65f };
static const int corner[6] = { 0, 1, 2, 0, 2, 3 };

static NwVuSpriteVertex *vertex(NwVuSpriteVertex *v, float x, float y, float z, float tu, float tv, float r, float g, float bl)
{
    memset(v, 0, sizeof(*v));
    v->pos[0] = x, v->pos[1] = y, v->pos[2] = z;
    v->tex[0] = tu * 4096.0f, v->tex[1] = tv * 4096.0f;
    v->col[0] = (uint8_t)(r * 128.0f), v->col[1] = (uint8_t)(g * 128.0f), v->col[2] = (uint8_t)(bl * 128.0f);
    v->col[3] = 0x80;
    return v + 1;
}

static bool cell_near(const Cell *c)
{
    return c->used && c->type != B_NONE && fabsf(c->x * BLOCK - b.pos.x) < 14.0f && fabsf(c->z * BLOCK - b.pos.z) < 14.0f;
}

static void draw_blocks(void)
{
    static uint16_t shown[MAX_VERTS / 6];
    int nfaces = 0;
    for (int i = 0; i < SLOTS && nfaces < MAX_VERTS / 6; i++) {
        const Cell *c = &b.cells[i];
        for (int f = 0; cell_near(c) && f < 6 && nfaces < MAX_VERTS / 6; f++) {
            if (!block_at(c->x + neighbour[f][0], c->y + neighbour[f][1], c->z + neighbour[f][2])) {
                shown[nfaces++] = (uint16_t)(i * 8 + f);
            }
        }
    }
    if (!nfaces) {
        return;
    }
    struct rndrstream_s *rs = &b.mtl_blocks->rs;
    NwVuSpriteVertex *v;
    NuRndrStreamAddMtl(rs, b.mtl_blocks);
    NuRndrSetLocalMtx(&numtx_identity, 2);
    nw_rndr_verts(rs, NW_VERTS_TRIS, (uint32_t)nfaces * 6, &v);
    for (int n = 0; n < nfaces; n++) {
        const Cell *c = &b.cells[shown[n] / 8];
        int f = shown[n] % 8;
        int tile = block_tiles[c->type][f == 0 ? 0 : f == 1 ? 2 : 1];
        for (int k = 0; k < 6; k++) {
            const uint8_t *p = faces[f][corner[k]];
            int q = corner[k];
            float tu = (tile % 8) * TILE + ((q == 1 || q == 2) ? TILE - 0.5f : 0.5f);
            float tv = (tile / 8) * TILE + ((q >= 2) ? TILE - 0.5f : 0.5f);
            v = vertex(v, (c->x + p[0]) * BLOCK, (c->y + p[1]) * BLOCK, (c->z + p[2]) * BLOCK, tu / ATLAS_W, tv / ATLAS_H,
                       light[f], light[f], light[f]);
        }
    }
}

/* A right, up and forward to build a coloured box in. */
typedef struct Frame {
    struct nuvec_s o, r, u, f;
} Frame;

static Frame frame_yaw(struct nuvec_s o, float yaw)
{
    float s = sinf(yaw), c = cosf(yaw);
    return (Frame){ o, { c, 0.0f, -s }, { 0.0f, 1.0f, 0.0f }, { s, 0.0f, c } };
}

#define PLAIN_VERTS 9000
static NwVuSpriteVertex plain[PLAIN_VERTS];
static int nplain;

static void part(const Frame *w, float cx, float cy, float cz, float sx, float sy, float sz, const uint8_t rgb[3])
{
    if (nplain + 36 > PLAIN_VERTS) {
        return;
    }
    NwVuSpriteVertex *v = &plain[nplain];
    for (int f = 0; f < 6; f++) {
        for (int k = 0; k < 6; k++) {
            const uint8_t *p = faces[f][corner[k]];
            float x = cx + (p[0] - 0.5f) * sx, y = cy + (p[1] - 0.5f) * sy, z = cz + (p[2] - 0.5f) * sz;
            v = vertex(v, w->o.x + w->r.x * x + w->u.x * y + w->f.x * z, w->o.y + w->r.y * x + w->u.y * y + w->f.y * z,
                       w->o.z + w->r.z * x + w->u.z * y + w->f.z * z, 0.5f, 0.5f, rgb[0] / 255.0f * light[f],
                       rgb[1] / 255.0f * light[f], rgb[2] / 255.0f * light[f]);
        }
    }
    nplain += 36;
}

/* The held item: its art, a dot deep, standing edge on as if in a hand; `dot` is a pixel's size. */
static void held_item(const Frame *w, float dot, float pull)
{
    if (b.slot == S_BOOM || b.slot >= S_BLOCKS) {
        const uint8_t *rgb = tiles[block_tiles[held_block()][1]].rgb;
        part(w, 0.0f, 0.0f, 0.0f, dot * 5, dot * 5, dot * 5, rgb);
        return;
    }
    for (int py = 0; py < 8; py++) {
        for (int px = 0; px < 8; px++) {
            char k = nw_item_art[b.slot][py][px];
            if (k != '.') {
                unsigned char rgb[3] = { 0, 0, 0 };
                nw_item_colour(k, rgb);
                part(w, 0.0f, (3.5f - py) * dot, (px - 3.5f) * dot - pull, dot, dot, dot, rgb);
            }
        }
    }
}

static void build_plain(bool body, bool view)
{
    static const uint8_t teal[3] = { 40, 170, 160 }, dark[3] = { 54, 58, 72 }, white[3] = { 245, 245, 245 },
                         amber[3] = { 255, 176, 32 }, purple[3] = { 126, 72, 178 }, wood[3] = { 160, 108, 58 };
    nplain = 0;
    float swing = b.swing > 0.0f ? sinf(b.swing * 12.566f) : 0.0f, pull = SDL_min(b.draw, 1.0f);
    if (body) { /* a round-shouldered robot: one wheel, a wide body, one eye, an antenna */
        Frame w = frame_yaw(b.pos, b.yaw);
        part(&w, 0.0f, 0.08f, 0.0f, 0.10f, 0.16f, 0.16f, dark);
        part(&w, 0.0f, 0.22f, 0.0f, 0.20f, 0.12f, 0.14f, dark);
        part(&w, 0.0f, 0.45f, 0.0f, 0.36f, 0.34f, 0.26f, teal);
        part(&w, -0.23f, 0.44f, 0.04f, 0.08f, 0.24f, 0.08f, amber);
        part(&w, 0.23f, 0.44f, 0.04f + swing * 0.1f, 0.08f, 0.24f, 0.08f, amber);
        part(&w, 0.0f, 0.73f, 0.0f, 0.28f, 0.18f, 0.22f, white);
        part(&w, 0.0f, 0.73f, 0.115f, 0.10f, 0.10f, 0.02f, dark);
        part(&w, 0.0f, 0.87f, 0.0f, 0.02f, 0.10f, 0.02f, dark);
        part(&w, 0.0f, 0.94f, 0.0f, 0.06f, 0.06f, 0.06f, amber);
        Frame hand = w;
        hand.o = (struct nuvec_s){ b.pos.x + w.r.x * 0.28f + w.f.x * (0.14f + swing * 0.1f), b.pos.y + 0.46f,
                                   b.pos.z + w.r.z * 0.28f + w.f.z * (0.14f + swing * 0.1f) };
        held_item(&hand, 0.032f, 0.0f);
    }
    if (view) { /* in the lower right of the eye's view */
        struct nuvec_s f = look_dir(), r = { cosf(b.yaw), 0.0f, -sinf(b.yaw) };
        struct nuvec_s u = { f.y * r.z - f.z * r.y, f.z * r.x - f.x * r.z, f.x * r.y - f.y * r.x };
        float ahead = 0.62f + swing * 0.12f - pull * 0.08f, side = 0.30f - pull * 0.12f, down = 0.22f + swing * 0.05f;
        float t = SDL_clamp(b.acc / TICK, 0.0f, 1.0f);
        struct nuvec_s eye = { b.prev.x + (b.pos.x - b.prev.x) * t, b.prev.y + (b.pos.y - b.prev.y) * t + EYE,
                               b.prev.z + (b.pos.z - b.prev.z) * t };
        Frame w = { { eye.x + f.x * ahead + r.x * side - u.x * down, eye.y + f.y * ahead + r.y * side - u.y * down,
                      eye.z + f.z * ahead + r.z * side - u.z * down },
                    r, u, f };
        held_item(&w, 0.026f, 0.0f);
    }
    for (int i = 0; i < MAX_ARROWS; i++) {
        const Arrow *a = &b.arrows[i];
        float len = sqrtf(a->vel.x * a->vel.x + a->vel.y * a->vel.y + a->vel.z * a->vel.z);
        if (!a->life || len < 0.001f) continue;
        Frame w = frame_yaw(a->pos, 0.0f);
        for (int k = 0; k < 6; k++) {
            float back = -0.05f * k / len;
            float size = k == 0 ? 0.045f : k == 5 ? 0.055f : 0.022f;
            part(&w, a->vel.x * back, a->vel.y * back, a->vel.z * back, size, size, size, k == 0 ? white : k == 5 ? amber : wood);
        }
    }
    for (int i = 0; i < MAX_PRIMED; i++) {
        const Primed *p = &b.primed[i];
        if (!p->fuse) continue;
        Frame w = frame_yaw(p->pos, 0.0f);
        bool flash = (p->fuse / 5) & 1;
        float grow = p->fuse < 10 ? 1.0f + (10 - p->fuse) * 0.03f : 1.0f;
        part(&w, 0.0f, 0.25f, 0.0f, 0.5f * grow, 0.5f * grow, 0.5f * grow, flash ? white : purple);
        part(&w, 0.0f, 0.25f, 0.0f, 0.52f * grow, 0.14f, 0.52f * grow, amber);
    }
    if (b.has_target) { /* the edges of the block he is pointing at */
        struct nuvec_s o = { (b.target[0] + 0.5f) * BLOCK, (b.target[1] + 0.5f) * BLOCK, (b.target[2] + 0.5f) * BLOCK };
        Frame w = frame_yaw(o, 0.0f);
        const float h = BLOCK * 0.505f, l = BLOCK * 1.02f, t = 0.012f;
        for (int k = 0; k < 4; k++) {
            float p = (k & 1) ? h : -h, q = (k & 2) ? h : -h;
            part(&w, 0.0f, p, q, l, t, t, amber);
            part(&w, p, 0.0f, q, t, l, t, amber);
            part(&w, p, q, 0.0f, t, t, l, amber);
        }
    } else if (b.has_place && view) {
        struct nuvec_s o = { (b.place[0] + 0.5f) * BLOCK, (b.place[1] + 0.5f) * BLOCK, (b.place[2] + 0.5f) * BLOCK };
        Frame w = frame_yaw(o, 0.0f);
        part(&w, 0.0f, 0.0f, 0.0f, 0.03f, 0.03f, 0.03f, amber);
    }
}

static void draw_plain(void)
{
    if (!nplain) {
        return;
    }
    struct rndrstream_s *rs = &b.mtl_plain->rs;
    NwVuSpriteVertex *v;
    NuRndrStreamAddMtl(rs, b.mtl_plain);
    NuRndrSetLocalMtx(&numtx_identity, 2);
    nw_rndr_verts(rs, NW_VERTS_TRIS, (uint32_t)nplain, &v);
    memcpy(v, plain, (size_t)nplain * sizeof(*v));
}

void nw_blocks_draw(struct creature_s *c)
{
    static uint8_t white[8 * 8 * 4];
    if (!nw_blocks_active(c)) {
        return;
    }
    if (!b.atlas_ready) {
        atlas_build();
        b.mtl_blocks = NULL;
    }
    if (!b.mtl_blocks) {
        struct nutex_s spec = { 3, ATLAS_W, ATLAS_H, 1, b.atlas, NULL };
        b.mtl_blocks = material(&spec);
    }
    if (!b.mtl_plain) {
        memset(white, 0xFF, sizeof(white));
        struct nutex_s spec = { 3, 8, 8, 1, white, NULL };
        b.mtl_plain = material(&spec);
    }
    draw_blocks();
    bool free_to_play = !scripted(c) && c->obj.finished == 0;
    build_plain(!b.first_person && free_to_play, b.first_person && free_to_play);
    draw_plain();
}

void nw_blocks_hud(void)
{
    if (!player || !nw_blocks_active(player) || held_by_menu()) {
        return;
    }
    char text[48];
    static const char *const items[S_BOOM] = { "EMBER BLADE", "SPRING BOW", "BOLTS" };
    SDL_snprintf(text, sizeof(text), "%s", b.slot < S_BOOM ? items[b.slot] : b.slot == S_SPARKER ? "SPARKER" : block_names[held_block()]);
    if (b.slot == S_BOOM) SDL_snprintf(text, sizeof(text), "BOOM CRATE");
    Text3D(text, 0.0f, -0.68f, 1.0f, 0.35f, 0.35f, 0.35f, 1, 0);
    if (b.first_person) {
        Text3D("+", 0.0f, 0.0f, 1.0f, 0.4f, 0.4f, 0.4f, 1, 0);
    }
}

void nw_blocks_release(void)
{
    b.mtl_blocks = b.mtl_plain = NULL;
}
