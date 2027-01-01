/* MARIO mod: libsm64 runs SM64's own Mario code (actions, physics, animations, voice) from the
   player's ROM. Each tick the level's collision round him becomes SM64 surfaces; his position
   and attacks are handed back to Crash's creature, so retail still does pickups, enemies and death. */
#include "gameplay/mario.h"

#include <SDL3/SDL.h>
#include <libsm64.h>
#include <math.h>
#include <string.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/mods.h"
#include "gameplay/kratos.h"
#include "gamelib/terrain.h"
#include "gfx/rndr.h"
#include "nu3d/nugobj.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"
#include "platform/log.h"

/* Declared by no header. */
extern s32 Level, VEHICLECONTROL;
extern struct creature_s *player;
extern TerrainSetType *CurTerr;
extern struct cammtx_s GameCam[];
extern struct cursor_s Cursor;
extern s32 warp_level, last_hub;
extern f32 tumble_time, tumble_duration, vtog_time, vtog_duration;
extern struct obj_s bonus_obj[2], death_obj, gempath_obj; /* the round lifts, not terrain */
extern struct nuvec_s WallSplList[];
extern s32 WallSplCount;
extern struct cratecube_s Crate[];
extern struct crategroup_s CrateGroup[];
extern s32 CRATEGROUPCOUNT, temp_crate_type;
extern struct numtx_s numtx_identity;
extern s32 GetCrateType(struct cratecube_s *crt, s32 flags);
extern s32 HitCrates(struct obj_s *obj, s32 destroy);
extern s32 KillPlayer(struct obj_s *obj, s32 anim);

#define NW_M_LEVELS 0x23    /* levels below this are played; above are title and cut scenes */
#define NW_M_WARP_ROOM 0x25
#define NW_M_SCALE 150.0f   /* SM64 units per Crash unit: raise for a smaller Mario */
#define NW_M_MIRROR (-1.0f) /* Crash's Z against SM64's: flip if Mario's model looks mirrored */
#define NW_M_REACH 4.0f     /* terrain loaded this far round him, Crash units */
#define NW_M_SURFACES 3000
#define NW_M_RELOAD_TICKS 6 /* surfaces are rebuilt this often, or sooner after a move or a broken crate */
#define NW_M_MAX_TICKS 2    /* a slow frame must not ask for ever more work in the next one */
#define NW_M_TICK (1.0f / 30.0f)
#define NW_M_VERTS (SM64_GEO_MAX_TRIANGLES * 3)
#define NW_M_ATLAS_W 1024 /* libsm64's 704 wide atlas, padded to a power of two */
#define NW_M_ROM_SIZE (8u * 1024u * 1024u)
#define NW_M_ROM_NAME "baserom.us.z64"

#define NW_M_ACT_ATTACKING 0x00800000u
#define NW_M_ACT_AIR 0x00000800u
#define NW_M_ACT_JUMP 0x03000880u
#define NW_M_ACT_GROUND_POUND 0x008008A9u
#define NW_M_ACT_GROUND_POUND_LAND 0x0080023Cu
#define NW_M_ACT_IDLE 0x0C400201u
#define NW_M_ACT_FREEFALL 0x0100088Cu
#define NW_M_ACT_TRIPLE_JUMP 0x01000882u
#define NW_M_ANIM_IDLE 0xC5 /* MARIO_ANIM_IDLE_HEAD_CENTER */
#define NW_M_HEALTH 0x0880 /* full: Crash's rules decide death, never SM64's */
#define NW_M_NO_FLOOR (-10000.0f)
#define NW_M_PLATFORM_TRIS 256

static struct {
    char *root;
    uint8_t *rom;
    bool failed, ready;
    int32_t id; /* -1: no Mario in the world */
    s32 level;  /* the one he was made in */
    struct nuvec_s origin, last_pos;
    float ground_y, acc, hit_cool;
    Uint64 last_ns, log_ns, spent_surf, spent_tick, spent_audio;
    int frames, ticks, reload;
    struct nuvec_s loaded_at;
    bool puppet; /* retail is moving the player and Mario only follows */
    bool on_platforms;
    int ride;    /* the moving platform he stands on, or -1 */
    struct nuvec_s ride_at;
    uint8_t a, b, z; /* held since the last tick */
    struct SM64MarioState state;
    float pos[NW_M_VERTS * 3], nrm[NW_M_VERTS * 3], col[NW_M_VERTS * 3], uv[NW_M_VERTS * 2];
    float cur[NW_M_VERTS * 3], prev[NW_M_VERTS * 3];
    int tris;
    uint8_t atlas[NW_M_ATLAS_W * SM64_TEXTURE_HEIGHT * 4];
    struct numtl_s *mtl_colour, *mtl_decal;
    SDL_AudioStream *audio;
} m = { .id = -1, .ride = -1 };

static struct SM64Surface nw_m_surf[NW_M_SURFACES];
static int nw_m_nsurf;

/* The tops of the platforms among them, to know which one he stands on. */
static struct {
    int id;
    struct nuvec_s v[3];
} nw_m_plat[NW_M_PLATFORM_TRIS];
static int nw_m_nplat;

/* --- the ROM ---------------------------------------------------------------------------------- */

void nw_mario_set_root(const char *root)
{
    SDL_free(m.root);
    m.root = root ? SDL_strdup(root) : NULL;
}

/* US release: the header's two CRCs. */
static bool nw_m_rom_ok(const uint8_t *p, size_t size)
{
    static const uint8_t crc[8] = { 0x63, 0x5A, 0x2B, 0xFF, 0x8B, 0x02, 0x23, 0x26 };
    return p && size == NW_M_ROM_SIZE && memcmp(p + 0x10, crc, sizeof(crc)) == 0;
}

static uint8_t *nw_m_rom_load(const char *dir, const char *name)
{
    char path[1024];
    size_t size = 0;
    SDL_snprintf(path, sizeof(path), "%s%s%s", dir ? dir : "", dir && dir[0] && dir[SDL_strlen(dir) - 1] != '/' ? "/" : "",
                 name);
    uint8_t *p = SDL_LoadFile(path, &size);
    if (p && !nw_m_rom_ok(p, size)) {
        nw_log_warn(NW_LOG_APP, "mario: %s is not the US .z64 ROM", path);
        SDL_free(p);
        p = NULL;
    }
    return p;
}

static void SDLCALL nw_m_picked(void *user, const char *const *files, int filter)
{
    (void)user, (void)filter;
    size_t size = 0;
    if (!files || !files[0] || !m.root) {
        return;
    }
    uint8_t *p = SDL_LoadFile(files[0], &size);
    if (nw_m_rom_ok(p, size)) {
        char path[1024];
        SDL_snprintf(path, sizeof(path), "%s%s", m.root, NW_M_ROM_NAME);
        if (SDL_SaveFile(path, p, size)) {
            m.failed = false;
        }
    } else {
        nw_log_warn(NW_LOG_APP, "mario: the chosen file is not the US .z64 ROM");
    }
    SDL_free(p);
}

static void SDLCALL nw_m_show_picker(void *user)
{
    (void)user;
    SDL_ShowOpenFileDialog(nw_m_picked, NULL, NULL, NULL, 0, NULL, false);
}

const uint8_t *nw_mario_rom(void)
{
    if (!m.rom && m.root) {
        m.rom = nw_m_rom_load(m.root, NW_M_ROM_NAME);
    }
    return m.rom;
}

void nw_mario_pick_rom(void)
{
    if (m.rom) {
        return;
    }
    m.failed = false;
    uint8_t *p = m.root ? nw_m_rom_load(m.root, NW_M_ROM_NAME) : NULL;
    if (p) {
        SDL_free(p);
    } else {
        SDL_RunOnMainThread(nw_m_show_picker, NULL, false);
    }
}

static bool nw_m_init(void)
{
    static uint8_t rgba[SM64_TEXTURE_WIDTH * SM64_TEXTURE_HEIGHT * 4];
    if (m.ready || m.failed) {
        return m.ready;
    }
    if (!nw_mario_rom()) {
        m.failed = true; /* until MARIO is toggled again */
        nw_log_warn(NW_LOG_APP, "mario: no ROM: turn MODS > MARIO off and on to choose it");
        return false;
    }
    sm64_global_init(m.rom, rgba);
    for (int y = 0; y < SM64_TEXTURE_HEIGHT; y++) {
        for (int x = 0; x < SM64_TEXTURE_WIDTH; x++) {
            const uint8_t *s = &rgba[(y * SM64_TEXTURE_WIDTH + x) * 4];
            uint8_t *d = &m.atlas[(y * NW_M_ATLAS_W + x) * 4]; /* type 3: a, b, g, r */
            d[0] = s[3], d[1] = s[2], d[2] = s[1], d[3] = s[0];
        }
    }
    sm64_audio_init(m.rom);
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 32000 };
    m.audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (m.audio) {
        SDL_ResumeAudioStreamDevice(m.audio);
    }
    m.ready = true;
    return true;
}

/* --- Crash's collision as SM64 surfaces ------------------------------------------------------- */

static struct nuvec_s nw_m_to_sm(struct nuvec_s w)
{
    return (struct nuvec_s){ (w.x - m.origin.x) * NW_M_SCALE, (w.y - m.origin.y) * NW_M_SCALE,
                             (w.z - m.origin.z) * NW_M_SCALE * NW_M_MIRROR };
}

static struct nuvec_s nw_m_to_world(float x, float y, float z)
{
    return (struct nuvec_s){ x / NW_M_SCALE + m.origin.x, y / NW_M_SCALE + m.origin.y,
                             z / (NW_M_SCALE * NW_M_MIRROR) + m.origin.z };
}

/* SM64 takes a surface's facing from its winding, so wind each one to agree with `out` (world). */
static void nw_m_tri(struct nuvec_s a, struct nuvec_s b, struct nuvec_s c, struct nuvec_s out)
{
    if (nw_m_nsurf >= NW_M_SURFACES) {
        return;
    }
    struct nuvec_s v[3] = { nw_m_to_sm(a), nw_m_to_sm(b), nw_m_to_sm(c) };
    float ux = v[1].x - v[0].x, uy = v[1].y - v[0].y, uz = v[1].z - v[0].z;
    float wx = v[2].x - v[1].x, wy = v[2].y - v[1].y, wz = v[2].z - v[1].z;
    float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
    if (nx * nx + ny * ny + nz * nz < 1.0f) {
        return; /* a sliver: SM64 cannot take a normal from it */
    }
    if (nx * out.x + ny * out.y + nz * out.z * NW_M_MIRROR < 0.0f) {
        struct nuvec_s t = v[1];
        v[1] = v[2];
        v[2] = t;
    }
    struct SM64Surface *s = &nw_m_surf[nw_m_nsurf++];
    memset(s, 0, sizeof(*s)); /* SURFACE_DEFAULT */
    for (int i = 0; i < 3; i++) {
        s->vertices[i][0] = (int32_t)lroundf(v[i].x);
        s->vertices[i][1] = (int32_t)lroundf(v[i].y);
        s->vertices[i][2] = (int32_t)lroundf(v[i].z);
    }
}

/* v turned by a platform's matrix, without its translation. */
static struct nuvec_s nw_m_rotate(struct nuvec_s v, const struct numtx_s *r)
{
    return (struct nuvec_s){ v.x * r->_00 + v.y * r->_10 + v.z * r->_20, v.x * r->_01 + v.y * r->_11 + v.z * r->_21,
                             v.x * r->_02 + v.y * r->_12 + v.z * r->_22 };
}

/* plat: the platform's number, or -1 for the fixed level. A platform's bounds are relative to its
   Location, which moves with it; the level's are in the world. */
static void nw_m_situ(const TerrainSituType *situ, struct nuvec_s at, int plat)
{
    if (situ->type == -1 || !situ->model) {
        return;
    }
    float x = at.x - situ->Location.x, z = at.z - situ->Location.z;
    const struct numtx_s *turn = NULL;
    if (plat >= 0 && CurTerr->platdata[plat].status.bit.rotate) {
        turn = CurTerr->platdata[plat].curmtx;
    }
    if (!turn) {
        float cx = plat < 0 ? at.x : x, cz = plat < 0 ? at.z : z;
        if (cx + NW_M_REACH < situ->min.x || cx - NW_M_REACH > situ->max.x || cz + NW_M_REACH < situ->min.z ||
            cz - NW_M_REACH > situ->max.z) {
            return;
        }
    } else if (fabsf(x) > NW_M_REACH + 8.0f || fabsf(z) > NW_M_REACH + 8.0f) {
        return;
    }
    const TerrainGroupType *g = (const TerrainGroupType *)situ->model;
    while (g->start >= 0) {
        const tertype *ter = (const tertype *)(g + 1);
        for (int i = 0; i < g->count; i++, ter++) {
            if (ter->info[1] != 0 || (!turn && (x + NW_M_REACH < ter->minx || x - NW_M_REACH > ter->maxx ||
                                                z + NW_M_REACH < ter->minz || z - NW_M_REACH > ter->maxz))) {
                continue;
            }
            struct nuvec_s p[4], n0 = ter->norm[0], n1 = ter->norm[1];
            bool quad = n1.y < 65535.0f;
            for (int k = 0; k < 4; k++) {
                p[k] = turn ? nw_m_rotate(ter->pnts[k], turn) : ter->pnts[k];
                p[k].x += situ->Location.x;
                p[k].y += situ->Location.y;
                p[k].z += situ->Location.z;
            }
            if (turn) {
                n0 = nw_m_rotate(n0, turn);
                if (quad) n1 = nw_m_rotate(n1, turn);
            }
            nw_m_tri(p[0], p[1], p[2], n0);
            if (quad) {
                nw_m_tri(p[3], p[2], p[1], n1);
            }
            if (plat >= 0) {
                m.on_platforms = true;
                if (n0.y > 0.7f && nw_m_nplat < NW_M_PLATFORM_TRIS) {
                    nw_m_plat[nw_m_nplat].id = plat;
                    memcpy(nw_m_plat[nw_m_nplat++].v, p, sizeof(nw_m_plat[0].v));
                }
                if (quad && n1.y > 0.7f && nw_m_nplat < NW_M_PLATFORM_TRIS) {
                    nw_m_plat[nw_m_nplat].id = plat;
                    nw_m_plat[nw_m_nplat].v[0] = p[3];
                    nw_m_plat[nw_m_nplat].v[1] = p[2];
                    nw_m_plat[nw_m_nplat++].v[2] = p[1];
                }
            }
        }
        g = (const TerrainGroupType *)ter;
    }
}

/* A vertical rectangle from a to b, facing out. */
static void nw_m_wall(struct nuvec_s a, struct nuvec_s b, float y0, float y1, struct nuvec_s out)
{
    struct nuvec_s a0 = { a.x, y0, a.z }, b0 = { b.x, y0, b.z }, a1 = { a.x, y1, a.z }, b1 = { b.x, y1, b.z };
    nw_m_tri(a0, b0, b1, out);
    nw_m_tri(a0, b1, a1, out);
}

/* A round lift (bonus, death route, gem path): an eight-sided drum, so retail's own cylinder test
   sees him land on it and carries him off. */
static void nw_m_lift(const struct obj_s *o, struct nuvec_s at)
{
    float r = o->RADIUS;
    if (r <= 0.0f || fabsf(o->pos.x - at.x) > NW_M_REACH + r || fabsf(o->pos.z - at.z) > NW_M_REACH + r) {
        return;
    }
    float y0 = o->pos.y + o->bot * o->SCALE, y1 = o->pos.y + o->top * o->SCALE;
    struct nuvec_s top = { o->pos.x, y1, o->pos.z }, up = { 0.0f, 1.0f, 0.0f };
    for (int i = 0; i < 8; i++) {
        float a = (float)i * 0.785398f, b = (float)(i + 1) * 0.785398f;
        struct nuvec_s p = { o->pos.x + cosf(a) * r, y1, o->pos.z + sinf(a) * r };
        struct nuvec_s q = { o->pos.x + cosf(b) * r, y1, o->pos.z + sinf(b) * r };
        struct nuvec_s out = { (p.x + q.x) * 0.5f - o->pos.x, 0.0f, (p.z + q.z) * 0.5f - o->pos.z };
        nw_m_tri(top, p, q, up);
        nw_m_wall(p, q, y0, y1, out);
    }
}

static void nw_m_crates(struct nuvec_s at)
{
    const struct crategroup_s *group = CrateGroup;
    for (int i = 0; i < CRATEGROUPCOUNT; i++, group++) {
        struct cratecube_s *crate = &Crate[group->iCrate];
        for (int j = 0; j < group->nCrates; j++, crate++) {
            s32 type = crate->on ? GetCrateType(crate, 0) : -1;
            if (type == -1 || type == 0 || fabsf(crate->pos.x - at.x) > 3.0f || fabsf(crate->pos.z - at.z) > 3.0f) {
                continue;
            }
            static const float side[4][2] = { { -0.25f, -0.25f }, { 0.25f, -0.25f }, { 0.25f, 0.25f }, { -0.25f, 0.25f } };
            struct nuvec_s p[4];
            for (int k = 0; k < 4; k++) {
                struct nuvec_s o = { side[k][0], 0.0f, side[k][1] };
                NuVecRotateY(&o, &o, group->angle);
                p[k] = (struct nuvec_s){ crate->pos.x + o.x, crate->pos.y, crate->pos.z + o.z };
            }
            float y0 = crate->pos.y, y1 = y0 + 0.5f;
            for (int k = 0; k < 4; k++) {
                struct nuvec_s a = p[k], b = p[(k + 1) & 3];
                struct nuvec_s out = { (a.x + b.x) * 0.5f - crate->pos.x, 0.0f, (a.z + b.z) * 0.5f - crate->pos.z };
                nw_m_wall(a, b, y0, y1, out);
            }
            struct nuvec_s q[4] = { p[0], p[1], p[2], p[3] };
            for (int k = 0; k < 4; k++) q[k].y = y1;
            struct nuvec_s up = { 0.0f, 1.0f, 0.0f }, down = { 0.0f, -1.0f, 0.0f };
            nw_m_tri(q[0], q[1], q[2], up);
            nw_m_tri(q[0], q[2], q[3], up);
            nw_m_tri(p[0], p[1], p[2], down);
            nw_m_tri(p[0], p[2], p[3], down);
        }
    }
}

static void nw_m_surfaces(struct nuvec_s at)
{
    nw_m_nsurf = 0;
    nw_m_nplat = 0;
    m.on_platforms = false;
    /* A floor far below, first so a full list cannot drop it: libsm64 crashes with none under him.
       Falling that far is a death. */
    float y = at.y - 30.0f;
    struct nuvec_s up = { 0.0f, 1.0f, 0.0f };
    struct nuvec_s f0 = { at.x - 80, y, at.z - 80 }, f1 = { at.x + 80, y, at.z - 80 }, f2 = { at.x + 80, y, at.z + 80 },
                   f3 = { at.x - 80, y, at.z + 80 };
    nw_m_tri(f0, f1, f2, up);
    nw_m_tri(f0, f2, f3, up);
    if (CurTerr) {
        /* The moving platforms, then the level's groups. */
        const TerrainGroupType *grp = &CurTerr->terrgroup[256];
        for (int i = 0; i < grp->count; i++) {
            const TerrainSituType *situ = &CurTerr->terr[CurTerr->terrlist[grp->start + i]];
            int id = situ->info;
            if (id >= 0 && id < 128 && CurTerr->platdata[id].curmtx) {
                nw_m_situ(situ, at, id);
            }
        }
        for (int g = 0; g < CurTerr->terrgroupcnt && g < 256; g++) {
            grp = &CurTerr->terrgroup[g];
            for (int i = 0; i < grp->count; i++) {
                nw_m_situ(&CurTerr->terr[CurTerr->terrlist[grp->start + i]], at, -1);
            }
        }
    }
    nw_m_lift(&bonus_obj[0], at);
    nw_m_lift(&bonus_obj[1], at);
    nw_m_lift(&death_obj, at);
    nw_m_lift(&gempath_obj, at);
    nw_m_crates(at);
    /* The level's invisible wall splines, which retail gathered round the player. */
    for (int i = 0; i + 1 < WallSplCount; i += 2) {
        struct nuvec_s a = WallSplList[i], b = WallSplList[i + 1];
        struct nuvec_s out = { b.z - a.z, 0.0f, a.x - b.x };
        nw_m_wall(a, b, at.y - 8.0f, at.y + 20.0f, out);
    }
    sm64_static_surfaces_load(nw_m_surf, (uint32_t)nw_m_nsurf);
    m.loaded_at = at;
    m.reload = m.on_platforms ? 1 : NW_M_RELOAD_TICKS;
}

/* The platform whose top is under these feet, or -1. */
static int nw_m_platform_under(struct nuvec_s f)
{
    for (int i = 0; i < nw_m_nplat; i++) {
        const struct nuvec_s *v = nw_m_plat[i].v;
        float d = (v[1].z - v[2].z) * (v[0].x - v[2].x) + (v[2].x - v[1].x) * (v[0].z - v[2].z);
        if (fabsf(d) < 0.000001f) {
            continue;
        }
        float a = ((v[1].z - v[2].z) * (f.x - v[2].x) + (v[2].x - v[1].x) * (f.z - v[2].z)) / d;
        float b = ((v[2].z - v[0].z) * (f.x - v[2].x) + (v[0].x - v[2].x) * (f.z - v[2].z)) / d;
        float c = 1.0f - a - b;
        if (a >= -0.05f && b >= -0.05f && c >= -0.05f &&
            fabsf(a * v[0].y + b * v[1].y + c * v[2].y - f.y) < 0.2f) {
            return nw_m_plat[i].id;
        }
    }
    return -1;
}

static struct nuvec_s nw_m_platform_at(int id)
{
    const struct numtx_s *mtx = CurTerr->platdata[id].curmtx;
    return (struct nuvec_s){ mtx->_30, mtx->_31, mtx->_32 };
}

/* Move him by what the platform under him has moved since the last frame. */
static void nw_m_ride(void)
{
    if (m.ride < 0 || !CurTerr || !CurTerr->platdata[m.ride].curmtx) {
        m.ride = -1;
        return;
    }
    struct nuvec_s now = nw_m_platform_at(m.ride);
    struct nuvec_s d = { now.x - m.ride_at.x, now.y - m.ride_at.y, now.z - m.ride_at.z };
    m.ride_at = now;
    float sq = d.x * d.x + d.y * d.y + d.z * d.z;
    if (sq == 0.0f || sq > 4.0f) {
        return;
    }
    m.state.position[0] += d.x * NW_M_SCALE;
    m.state.position[1] += d.y * NW_M_SCALE;
    m.state.position[2] += d.z * NW_M_SCALE * NW_M_MIRROR;
    sm64_set_mario_position(m.id, m.state.position[0], m.state.position[1], m.state.position[2]);
    for (int i = 0; i < m.tris * 3; i++) {
        m.cur[i * 3] += d.x, m.cur[i * 3 + 1] += d.y, m.cur[i * 3 + 2] += d.z;
        m.prev[i * 3] += d.x, m.prev[i * 3 + 1] += d.y, m.prev[i * 3 + 2] += d.z;
    }
    m.ground_y += d.y;
    m.reload = 0;
}

/* --- the player ------------------------------------------------------------------------------- */

static bool nw_m_wanted(const struct creature_s *c)
{
    return c && c == player && ((Level >= 0 && Level < NW_M_LEVELS) || Level == NW_M_WARP_ROOM) &&
           nw_mods_enabled(NW_MOD_MARIO) &&
           (c->obj.vehicle == -1 || VEHICLECONTROL == 0);
}

static void nw_m_delete(void)
{
    if (m.id >= 0) {
        sm64_mario_delete(m.id);
        m.id = -1;
    }
    m.tris = 0;
    m.ride = -1;
    m.puppet = false;
}

/* Retail is moving the player: the end of a level, the Warp Room's tumble and warp, a lift, leaving
   a vehicle. Mario follows. */
static bool nw_m_scripted(const struct creature_s *c)
{
    return c->obj.finished != 0 || c->obj.transporting != 0 || vtog_time < vtog_duration ||
           (Level == NW_M_WARP_ROOM && ((tumble_time < tumble_duration && last_hub != -1) || warp_level != -1));
}

/* A menu holds the game still: Mario stays as he is. */
static bool nw_m_held(void)
{
    return Cursor.wait != 0 ||
           (Cursor.menu != -1 && Cursor.menu != 0x1F && Cursor.menu != 0x21 && Cursor.menu != 0x10);
}

static bool nw_m_active(const struct creature_s *c)
{
    return m.id >= 0 && m.level == Level && nw_m_wanted(c) && !c->obj.dead;
}

bool nw_mario_active(const struct creature_s *c)
{
    return nw_m_active(c) || nw_kratos_active(c);
}

struct nupad_s *nw_mario_pad(struct creature_s *c, struct nupad_s *pad)
{
    static struct nupad_s quiet; /* the sticks stay, so retail still works out pad_dx and pad_dz */
    if (!pad || !nw_m_active(c) || nw_m_scripted(c)) {
        return pad;
    }
    quiet = *pad;
    quiet.paddata = quiet.oldpaddata = quiet.paddata_db = 0;
    return &quiet;
}

static bool nw_m_create(struct creature_s *c, struct nuvec_s feet)
{
    m.origin = feet;
    m.level = Level;
    m.state = (struct SM64MarioState){ 0 };
    nw_m_surfaces(feet);
    m.id = sm64_mario_create(0.0f, 0.2f * NW_M_SCALE, 0.0f);
    m.ground_y = feet.y;
    m.acc = NW_M_TICK;
    if (m.id >= 0) {
        /* A new Mario has no animation until an action picks one, and a tick can end without any
           action running: libsm64 then reads the missing animation and crashes. */
        sm64_set_mario_animation(m.id, NW_M_ANIM_IDLE);
        m.state.position[1] = 0.2f * NW_M_SCALE;
    }
    m.tris = 0;
    m.last_pos = c->obj.pos;
    m.last_ns = SDL_GetTicksNS();
    return m.id >= 0;
}

static void nw_m_tick(struct creature_s *c)
{
    struct SM64MarioInputs in = { 0 };
    struct SM64MarioGeometryBuffers out = { m.pos, m.nrm, m.col, m.uv, 0 };
    struct nuvec_s at = nw_m_to_world(m.state.position[0], m.state.position[1], m.state.position[2]);

    /* Stay near SM64's origin: its coordinates run out in a level this long. */
    if (fabsf(m.state.position[0]) > 6000.0f || fabsf(m.state.position[1]) > 6000.0f ||
        fabsf(m.state.position[2]) > 6000.0f) {
        m.origin = at;
        sm64_set_mario_position(m.id, 0.0f, 0.0f, 0.0f);
        m.state.position[0] = m.state.position[1] = m.state.position[2] = 0.0f;
        m.reload = 0;
    }
    float mx = at.x - m.loaded_at.x, my = at.y - m.loaded_at.y, mz = at.z - m.loaded_at.z;
    Uint64 t0 = SDL_GetTicksNS();
    if (--m.reload <= 0 || mx * mx + my * my + mz * mz > 1.0f) {
        nw_m_surfaces(at);
    }
    Uint64 t1 = SDL_GetTicksNS();
    m.spent_surf += t1 - t0;

    /* pad_dx and pad_dz are the raw stick: turn them by the camera as retail's own walk does, then
       hand SM64 a fixed camera and a world direction. */
    struct nuvec_s stick = { c->obj.pad_dx, 0.0f, c->obj.pad_dz };
    NuVecRotateY(&stick, &stick, GameCam[0].yrot);
    float dx = stick.x, dz = stick.z * NW_M_MIRROR;
    float len = sqrtf(dx * dx + dz * dz);
    in.camLookX = 0.0f;
    in.camLookZ = 1.0f;
    if (c->obj.pad_speed > 0.0f && len > 0.001f) {
        in.stickX = -dx / len;
        in.stickY = -dz / len;
    }
    in.buttonA = m.a, in.buttonB = m.b, in.buttonZ = m.z;
    m.a = m.b = m.z = 0;

    struct nuvec_s follow = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };
    if (m.puppet) { /* stand where retail has the player, facing its way */
        struct nuvec_s p = nw_m_to_sm(follow);
        float hdg = (float)c->obj.hdg * 0.00009587380f;
        sm64_set_mario_position(m.id, p.x, p.y, p.z);
        sm64_set_mario_velocity(m.id, 0.0f, 0.0f, 0.0f);
        sm64_set_mario_faceangle(m.id, atan2f(sinf(hdg), cosf(hdg) * NW_M_MIRROR));
        in = (struct SM64MarioInputs){ .camLookZ = 1.0f };
        m.state.position[0] = p.x, m.state.position[1] = p.y, m.state.position[2] = p.z;
    }
    /* libsm64 has no answer to empty space under him: look first. */
    float px = m.state.position[0], py = m.state.position[1] + 10.0f, pz = m.state.position[2];
    if (sm64_surface_find_floor_height(px, py, pz) < NW_M_NO_FLOOR) {
        nw_m_surfaces(nw_m_to_world(px, py, pz));
        if (sm64_surface_find_floor_height(px, py, pz) < NW_M_NO_FLOOR) {
            nw_m_delete(); /* made again next frame */
            return;
        }
    }
    sm64_set_mario_health(m.id, NW_M_HEALTH);

    memcpy(m.prev, m.cur, sizeof(m.cur));
    int old_tris = m.tris;
    sm64_mario_tick(m.id, &in, &m.state, &out);
    m.spent_tick += SDL_GetTicksNS() - t1;
    m.ticks++;
    m.tris = out.numTrianglesUsed;
    struct nuvec_s off = { 0.0f, 0.0f, 0.0f };
    if (m.puppet) { /* whatever the tick did, draw him where the player is */
        struct nuvec_s w = nw_m_to_world(m.state.position[0], m.state.position[1], m.state.position[2]);
        off = (struct nuvec_s){ follow.x - w.x, follow.y - w.y, follow.z - w.z };
    }
    for (int i = 0; i < m.tris * 3; i++) {
        struct nuvec_s w = nw_m_to_world(m.pos[i * 3], m.pos[i * 3 + 1], m.pos[i * 3 + 2]);
        w.x += off.x, w.y += off.y, w.z += off.z;
        m.cur[i * 3] = w.x, m.cur[i * 3 + 1] = w.y, m.cur[i * 3 + 2] = w.z;
    }
    if (m.tris != old_tris) {
        memcpy(m.prev, m.cur, sizeof(m.cur));
    }
}

/* One crate hit, through retail's own crate code. */
static bool nw_m_hit(const struct creature_s *c, struct nuvec_s at, float bot, float top, u16 attack)
{
    struct obj_s hit = c->obj;
    hit.pos = at;
    hit.bot = bot;
    hit.top = top;
    hit.SCALE = 1.0f;
    hit.RADIUS = 0.2f;
    hit.attack = attack;
    if (HitCrates(&hit, 1) == 0) {
        return false;
    }
    m.reload = 0;
    return true;
}

static void nw_m_attacks(struct creature_s *c, struct nuvec_s feet)
{
    uint32_t act = m.state.action;
    bool air = (act & NW_M_ACT_AIR) != 0;
    bool pound = act == NW_M_ACT_GROUND_POUND || act == NW_M_ACT_GROUND_POUND_LAND;
    bool swing = (act & NW_M_ACT_ATTACKING) && !pound;
    bool stomp = air && !swing && !pound && m.state.velocity[1] < 0.0f;
    bool bonk = air && m.state.velocity[1] > 0.0f;

    /* Retail's attack bits, which its enemy collisions read. */
    c->obj.attack = pound ? 8 : swing ? 2 : stomp ? 4 : 0;
    if (m.hit_cool > 0.0f) {
        return;
    }
    if (swing) {
        struct nuvec_s front = feet;
        front.x += sinf(m.state.faceAngle) * 0.4f;
        front.z += cosf(m.state.faceAngle) * 0.4f * NW_M_MIRROR;
        if (nw_m_hit(c, front, 0.05f, 0.8f, 2)) m.hit_cool = 0.15f;
    } else if ((pound || stomp) && nw_m_hit(c, feet, -0.12f, 0.1f, pound ? 8 : 4)) {
        m.hit_cool = 0.15f;
        if (stomp) { /* bounce off it */
            sm64_set_mario_action(m.id, NW_M_ACT_JUMP);
            sm64_set_mario_velocity(m.id, m.state.velocity[0], 45.0f, m.state.velocity[2]);
        }
    } else if (bonk && nw_m_hit(c, feet, 0.85f, 1.15f, 4)) {
        m.hit_cool = 0.2f;
    }
}

void nw_mario_move(struct creature_s *c, struct nupad_s *pad)
{
    if (!c || c != player) {
        return;
    }
    if (!nw_m_wanted(c) || c->obj.dead) {
        nw_m_delete(); /* a vehicle, or a death: retail's to show; Mario comes back after */
        return;
    }
    if (m.id >= 0 && m.level != Level) {
        nw_m_delete();
    }
    if (nw_m_held()) {
        m.last_ns = SDL_GetTicksNS();
        return;
    }
    if (!nw_m_init()) {
        return;
    }
    struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };
    if (m.id >= 0) {
        /* Retail moved the player somewhere else (restart, warp): follow. */
        float px = c->obj.pos.x - m.last_pos.x, py = c->obj.pos.y - m.last_pos.y, pz = c->obj.pos.z - m.last_pos.z;
        if (px * px + py * py + pz * pz > 4.0f) {
            nw_m_delete();
        }
    }
    if (m.id < 0 && !nw_m_create(c, feet)) {
        return;
    }

    bool scripted = nw_m_scripted(c);
    if (scripted != m.puppet) {
        m.puppet = scripted;
        m.ride = -1;
        bool flip = c->obj.finished != 0 || (Level == NW_M_WARP_ROOM && tumble_time < tumble_duration);
        sm64_set_mario_action(m.id, !scripted ? NW_M_ACT_FREEFALL : flip ? NW_M_ACT_TRIPLE_JUMP : NW_M_ACT_IDLE);
        if (!scripted) { /* carry on from exactly where retail left the player */
            struct nuvec_s p = nw_m_to_sm(feet);
            sm64_set_mario_position(m.id, p.x, p.y, p.z);
            sm64_set_mario_velocity(m.id, 0.0f, 0.0f, 0.0f);
            m.state.position[0] = p.x, m.state.position[1] = p.y, m.state.position[2] = p.z;
            m.reload = 0;
        }
    }
    nw_m_ride();

    u32 hold = pad && !c->freeze && !scripted ? pad->paddata : 0;
    m.a |= (hold & 0x40u) != 0;          /* cross: jump */
    m.b |= (hold & 0x80u) != 0;          /* square: punch, kick, dive */
    m.z |= (hold & (0x20u | 0x08u)) != 0; /* circle or R1: crouch, ground pound, long jump */

    Uint64 now = SDL_GetTicksNS();
    float dt = SDL_min((float)(now - m.last_ns) * 1e-9f, 0.1f); /* a pause is not a jump in time */
    m.last_ns = now;
    m.acc += dt;
    if (m.hit_cool > 0.0f) m.hit_cool -= dt;
    for (int n = 0; n < NW_M_MAX_TICKS && m.acc >= NW_M_TICK; n++) {
        m.acc -= NW_M_TICK;
        nw_m_tick(c);
        if (m.id < 0) {
            return;
        }
    }
    m.acc = SDL_min(m.acc, NW_M_TICK); /* time it could not keep up with is dropped */

    if (m.puppet) { /* retail keeps the player; only remember where it is */
        m.last_pos = c->obj.pos;
        m.ground_y = c->obj.pos.y + c->obj.bot * c->obj.SCALE;
    } else {
    feet = nw_m_to_world(m.state.position[0], m.state.position[1], m.state.position[2]);
    bool air = (m.state.action & NW_M_ACT_AIR) != 0;
    if (!air) {
        m.ground_y = feet.y;
    }
    c->obj.pos = (struct nuvec_s){ feet.x, feet.y - c->obj.bot * c->obj.SCALE, feet.z };
    c->obj.mom.x = m.state.velocity[0] / NW_M_SCALE * 0.5f; /* 30 Hz units to 60 Hz */
    c->obj.mom.y = m.state.velocity[1] / NW_M_SCALE * 0.5f;
    c->obj.mom.z = m.state.velocity[2] / (NW_M_SCALE * NW_M_MIRROR) * 0.5f;
    c->obj.ground = !air;
    c->obj.hdg = (u16)(s32)(atan2f(sinf(m.state.faceAngle), cosf(m.state.faceAngle) * NW_M_MIRROR) * 10430.378f);
    m.last_pos = c->obj.pos;

    nw_m_attacks(c, feet);
    if (m.ground_y - feet.y > 15.0f) {
        KillPlayer(&c->obj, 1);
        m.ground_y = feet.y;
    }

    /* Standing on a platform: tell it, as retail's collision would, and ride it. */
    int under = air ? -1 : nw_m_platform_under(feet);
    if (under >= 0) {
        CurTerr->platdata[under].status.bit.hit = 1;
        if (under != m.ride) {
            m.ride_at = nw_m_platform_at(under);
        }
    }
    m.ride = under;
    }

    if (m.audio) {
        static int16_t samples[544 * 2 * 4];
        int queued = SDL_max(SDL_GetAudioStreamQueued(m.audio), 0) / 4;
        if (queued < 2200) { /* only when the speaker is running low */
            Uint64 t0 = SDL_GetTicksNS();
            uint32_t n = sm64_audio_tick((uint32_t)queued, 1100, samples);
            SDL_PutAudioStreamData(m.audio, samples, (int)(n * 2 * 4));
            m.spent_audio += SDL_GetTicksNS() - t0;
        }
    }

    /* Every two seconds, where Mario's time goes. */
    m.frames++;
    if (now - m.log_ns > 2000000000u) {
        /* Whole microseconds: tools/softdouble.py has no 64-bit counter to double. */
        nw_log_warn(NW_LOG_APP, "mario: per frame: surfaces %u us, tick %u us, sound %u us (%d frames, %d ticks, %d surfaces)",
                    (unsigned)(m.spent_surf / 1000u / (Uint64)m.frames), (unsigned)(m.spent_tick / 1000u / (Uint64)m.frames),
                    (unsigned)(m.spent_audio / 1000u / (Uint64)m.frames), m.frames, m.ticks, nw_m_nsurf);
        m.log_ns = now;
        m.spent_surf = m.spent_tick = m.spent_audio = 0;
        m.frames = m.ticks = 0;
    }
}

/* --- drawing ---------------------------------------------------------------------------------- */

static struct numtl_s *nw_m_material(struct nutex_s *tex, bool decal)
{
    struct numtl_s *mtl = NuMtlCreate(1);
    mtl->diffuse.r = mtl->diffuse.g = mtl->diffuse.b = 1.0f;
    mtl->alpha = decal ? 0.999f : 1.0f;
    mtl->attrib.cull = 2;
    mtl->attrib.lighting = 2; /* unlit: any other program adds the port's light over the vertex colour */
    mtl->attrib.zmode = decal ? 1 : 0; /* the decals are tested, not written */
    mtl->attrib.alpha = decal ? 1 : 0;
    mtl->attrib.filter = 1;
    mtl->sort_pri = decal ? 102 : 0;
    mtl->tid = NuTexCreate(tex);
    NuMtlUpdate(mtl);
    return mtl;
}

/* Two passes, as libsm64's own shader mixes: vertex colour, then the atlas over it by its alpha. */
static void nw_m_pass(struct numtl_s *mtl, bool decal, float t)
{
    struct rndrstream_s *rs = &mtl->rs;
    NwVuSpriteVertex *v;
    NuRndrStreamAddMtl(rs, mtl);
    NuRndrSetLocalMtx(&numtx_identity, 2);
    nw_rndr_verts(rs, NW_VERTS_TRIS, (uint32_t)m.tris * 3, &v);
    for (int i = 0; i < m.tris * 3; i++, v++) {
        memset(v, 0, sizeof(*v));
        for (int k = 0; k < 3; k++) {
            v->pos[k] = m.prev[i * 3 + k] + (m.cur[i * 3 + k] - m.prev[i * 3 + k]) * t;
        }
        /* A fixed sun from above: libsm64 leaves lighting to its host. */
        float light = 0.7f + 0.3f * SDL_clamp(m.nrm[i * 3] * 0.4f + m.nrm[i * 3 + 1] * 0.9f, -1.0f, 1.0f);
        if (decal) {
            v->tex[0] = (float)(int)(m.uv[i * 2] * SM64_TEXTURE_WIDTH / NW_M_ATLAS_W * 4096.0f);
            v->tex[1] = (float)(int)(m.uv[i * 2 + 1] * 4096.0f);
        }
        for (int k = 0; k < 3; k++) {
            float base = decal ? 1.0f : m.col[i * 3 + k];
            v->col[k] = (uint8_t)SDL_clamp(base * light * 128.0f, 0.0f, 255.0f);
        }
        v->col[3] = 0x80;
    }
}

void nw_mario_draw(struct creature_s *c)
{
    static uint8_t white[8 * 8 * 4];
    if (nw_kratos_active(c)) {
        nw_kratos_draw(c);
        return;
    }
    if (!nw_m_active(c) || !m.tris || c->obj.invisible || c->obj.finished != 0 ||
        (Level == NW_M_WARP_ROOM && warp_level != -1)) {
        return;
    }
    if (!m.mtl_colour) {
        memset(white, 0xFF, sizeof(white));
        struct nutex_s plain = { 3, 8, 8, 1, white, NULL };
        struct nutex_s atlas = { 3, NW_M_ATLAS_W, SM64_TEXTURE_HEIGHT, 1, m.atlas, NULL };
        m.mtl_colour = nw_m_material(&plain, false);
        m.mtl_decal = nw_m_material(&atlas, true);
    }
    if ((c->obj.invincible != 0) && ((c->obj.invincible & 3) < 2)) {
        return; /* retail's blink after a hit */
    }
    float t = SDL_clamp(m.acc / NW_M_TICK, 0.0f, 1.0f);
    nw_m_pass(m.mtl_colour, false, t);
    nw_m_pass(m.mtl_decal, true, t);
}

void nw_mario_release(void)
{
    m.mtl_colour = m.mtl_decal = NULL;
}

/* --- for the CJ mod: paste this at the very end of mario.c ------------------------------------- */

/* The level's collision round `at` as triangles, 9 numbers each, in world units. */
int nw_terrain_tris(struct nuvec_s at, float *out, int max)
{
    m.origin = at;
    nw_m_surfaces(at);
    int count = nw_m_nsurf < max ? nw_m_nsurf : max;
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < 3; k++) {
            struct nuvec_s w = nw_m_to_world((float)nw_m_surf[i].vertices[k][0], (float)nw_m_surf[i].vertices[k][1],
                                             (float)nw_m_surf[i].vertices[k][2]);
            *out++ = w.x;
            *out++ = w.y;
            *out++ = w.z;
        }
    }
    return count;
}
