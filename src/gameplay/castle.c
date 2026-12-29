/* PEACH CASTLE mod. The castle's collision (grounds or main hall) replaces the Warp Room's in CurTerr,
   so Crash walks, jumps and spins with retail's own physics; it all sits far from the Warp Room, out of
   reach of its portals. Walking into a front door swaps between the two. */
#include "gameplay/castle.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/castle_data.h"
#include "gameplay/mario.h"
#include "gameplay/mods.h"
#include "gamelib/terrain.h"
#include "gfx/rndr.h"
#include "nu3d/nucamera.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"
#include "numath/nutrig.h"
#include "nups2/ps2ctl.h"
#include "platform/log.h"

extern s32 Level, last_hub;
extern f32 tumble_time, tumble_duration;
extern struct creature_s *player;
extern TerrainSetType *CurTerr;
extern struct nucamera_s *pNuCam;
extern struct numtx_s numtx_identity;
extern struct cammtx_s GameCam[];
void NuCameraSet(struct nucamera_s *cam);

#define NW_C_WARP_ROOM 0x25
#define NW_C_SCALE 150.0f   /* SM64 units per Crash unit, across */
/* Up and down the castle is 0.7 as tall: SM64's big staircase is 45 to 47 degrees, and retail's
   physics takes anything from 45 as a wall. */
#define NW_C_SCALE_Y (150.0f / 0.7f)
#define NW_C_X 600.0f /* where the castle stands in the Warp Room's world */
#define NW_C_Y 150.0f
#define NW_C_Z 600.0f
#define NW_C_SITUS 0x800
#define NW_C_CAM_FAR 5.0f
#define NW_C_CAM_NEAR 2.5f
#define NW_C_DOOR 1.5f
#define NW_C_DECAL_LIFT 0.02f /* off the surface they lie on, or the two flicker */
#define NW_C_SKY 160.0f

typedef struct {
    NwCdHall *data; /* drawn triangles are moved into the world once loaded */
    TerrainSituType *situs;
    void *model;
    float floor_y;
    int nsolid;
    float solid[NW_CD_FLOORS][3][3]; /* in the world */
    struct numtl_s *mtl[NW_CD_TEXTURES];
} NwCArea;

static struct {
    bool failed, loaded, here, mtl_made;
    char *root;
    int wait, turn, area;
    uint32_t frames;
    NwCArea areas[NW_CD_AREAS];
    struct numtl_s *sky;
    struct nuvec_s cam, eye, safe;
} nw_c;

static struct nuvec_s nw_c_world(const float sm[3])
{
    return (struct nuvec_s){ sm[0] / NW_C_SCALE + NW_C_X, sm[1] / NW_C_SCALE_Y + NW_C_Y,
                             -sm[2] / NW_C_SCALE + NW_C_Z };
}

/* --- loading ---------------------------------------------------------------------------------- */

static void nw_c_tri_bounds(tertype *t)
{
    t->minx = t->maxx = t->pnts[0].x;
    t->miny = t->maxy = t->pnts[0].y;
    t->minz = t->maxz = t->pnts[0].z;
    for (int i = 1; i < 3; i++) {
        t->minx = fminf(t->minx, t->pnts[i].x), t->maxx = fmaxf(t->maxx, t->pnts[i].x);
        t->miny = fminf(t->miny, t->pnts[i].y), t->maxy = fmaxf(t->maxy, t->pnts[i].y);
        t->minz = fminf(t->minz, t->pnts[i].z), t->maxz = fmaxf(t->maxz, t->pnts[i].z);
    }
}

/* One model group of triangles, as NewScan walks it, and the single "situ" that places it. */
static bool nw_c_terrain(NwCArea *a)
{
    const NwCdHall *h = a->data;
    size_t size = sizeof(TerrainGroupType) * 2 + sizeof(tertype) * (size_t)h->nsolid;
    a->model = SDL_calloc(1, size);
    a->situs = SDL_calloc(NW_C_SITUS, sizeof(TerrainSituType));
    if (!a->model || !a->situs) {
        return false;
    }
    TerrainGroupType *group = a->model;
    tertype *ter = (tertype *)(group + 1);
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
    int count = 0;
    for (int i = 0; i < h->nsolid; i++) {
        const float(*s)[3] = h->solid[i];
        struct nuvec_s p[3];
        for (int k = 0; k < 3; k++) {
            p[k] = nw_c_world(s[k]);
        }
        /* SM64 takes the normal from the winding. Mirrored, and squashed, that is the reverse of the
           world points' own cross product. */
        float ux = p[1].x - p[0].x, uy = p[1].y - p[0].y, uz = p[1].z - p[0].z;
        float wx = p[2].x - p[0].x, wy = p[2].y - p[0].y, wz = p[2].z - p[0].z;
        struct nuvec_s n = { uz * wy - uy * wz, ux * wz - uz * wx, uy * wx - ux * wy };
        float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        if (len < 0.0001f) {
            continue;
        }
        n.x /= len, n.y /= len, n.z /= len;
        /* Retail winds a triangle so that (p1 - p0) x (p2 - p0) points away from its normal. */
        float ax = p[1].x - p[0].x, ay = p[1].y - p[0].y, az = p[1].z - p[0].z;
        float bx = p[2].x - p[0].x, by = p[2].y - p[0].y, bz = p[2].z - p[0].z;
        if ((ay * bz - az * by) * n.x + (az * bx - ax * bz) * n.y + (ax * by - ay * bx) * n.z > 0.0f) {
            struct nuvec_s t = p[1];
            p[1] = p[2];
            p[2] = t;
        }
        for (int k = 0; k < 3; k++) {
            a->solid[count][k][0] = p[k].x, a->solid[count][k][1] = p[k].y, a->solid[count][k][2] = p[k].z;
            lo[0] = fminf(lo[0], p[k].x), lo[1] = fminf(lo[1], p[k].y), lo[2] = fminf(lo[2], p[k].z);
            hi[0] = fmaxf(hi[0], p[k].x), hi[1] = fmaxf(hi[1], p[k].y), hi[2] = fmaxf(hi[2], p[k].z);
        }
        tertype *t = &ter[count++];
        for (int k = 0; k < 3; k++) {
            t->pnts[k] = (struct nuvec_s){ p[k].x - NW_C_X, p[k].y - NW_C_Y, p[k].z - NW_C_Z };
        }
        t->pnts[3] = t->pnts[2];
        t->norm[0] = n;
        t->norm[1] = (struct nuvec_s){ 0.0f, 65536.0f, 0.0f }; /* "a triangle, not a quad" */
        nw_c_tri_bounds(t);
    }
    group->start = 0;
    group->count = (s16)count;
    group->bounds[0] = lo[0] - NW_C_X, group->bounds[1] = hi[0] - NW_C_X;
    group->bounds[2] = lo[2] - NW_C_Z, group->bounds[3] = hi[2] - NW_C_Z;
    ((TerrainGroupType *)(ter + count))->start = -1;
    a->floor_y = lo[1];
    a->nsolid = count;
    for (int i = 0; i < NW_C_SITUS; i++) {
        a->situs[i].type = -1;
    }
    TerrainSituType *situ = &a->situs[0];
    situ->type = 0;
    situ->Location = (struct nuvec_s){ NW_C_X, NW_C_Y, NW_C_Z };
    situ->model = (s16 *)a->model;
    situ->min = (struct nuvec_s){ lo[0], lo[1], lo[2] };
    situ->max = (struct nuvec_s){ hi[0], hi[1], hi[2] };
    return count > 0;
}

/* Move an area's drawn triangles into the world. */
static void nw_c_place(NwCdHall *h)
{
    for (int i = 0; i < h->ntris; i++) {
        NwCdTri *t = &h->tris[i];
        for (int k = 0; k < 3; k++) {
            struct nuvec_s p = nw_c_world(t->v[k].pos);
            t->v[k].pos[0] = p.x, t->v[k].pos[1] = p.y, t->v[k].pos[2] = p.z;
        }
        if (!h->textures[t->texture].decal) {
            continue;
        }
        float ux = t->v[1].pos[0] - t->v[0].pos[0], uy = t->v[1].pos[1] - t->v[0].pos[1],
              uz = t->v[1].pos[2] - t->v[0].pos[2];
        float wx = t->v[2].pos[0] - t->v[0].pos[0], wy = t->v[2].pos[1] - t->v[0].pos[1],
              wz = t->v[2].pos[2] - t->v[0].pos[2];
        float n[3] = { uz * wy - uy * wz, ux * wz - uz * wx, uy * wx - ux * wy };
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; len > 0.0001f && k < 3; k++) {
            for (int c = 0; c < 3; c++) t->v[k].pos[c] += n[c] / len * NW_C_DECAL_LIFT;
        }
    }
}

static bool nw_c_load(void)
{
    if (nw_c.loaded || nw_c.failed) {
        return nw_c.loaded;
    }
    nw_c.failed = true;
    const uint8_t *rom = nw_mario_rom();
    if (!rom) {
        nw_log_warn(NW_LOG_APP, "castle: no ROM: turn MODS > PEACH CASTLE off and on to choose it");
        nw_c.failed = false;
        return false;
    }
    bool read = true;
    for (int i = 0; i < NW_CD_AREAS; i++) {
        NwCArea *a = &nw_c.areas[i];
        a->data = SDL_calloc(1, sizeof(*a->data));
        read = read && a->data && nw_castle_decode(rom, 8u * 1024u * 1024u, (NwCdArea)i, a->data);
    }
    for (int i = 0; read && i < NW_CD_AREAS; i++) {
        nw_c_place(nw_c.areas[i].data);
        read = nw_c_terrain(&nw_c.areas[i]);
    }
    if (!read) {
        nw_log_warn(NW_LOG_APP, "castle: the castle could not be read from the ROM");
        return false;
    }
    nw_c.failed = false;
    nw_c.loaded = true;
    return true;
}

/* --- the player ------------------------------------------------------------------------------- */

static bool nw_c_wanted(void)
{
    return Level == NW_C_WARP_ROOM && nw_mods_enabled(NW_MOD_CASTLE);
}

/* Stand the player at a spot (SM64's coordinates). facing: 1 looks along the world's +Z, -1 back. */
static void nw_c_stand(struct creature_s *c, const float sm[3], float facing)
{
    struct nuvec_s p = nw_c_world(sm);
    c->obj.pos = (struct nuvec_s){ p.x, p.y - c->obj.bot * c->obj.SCALE + 0.3f, p.z };
    c->obj.oldpos = c->obj.pos;
    c->obj.mom = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    c->obj.shadow = p.y;
    c->obj.hdg = facing > 0.0f ? 0 : 0x8000;
    nw_c.safe = c->obj.pos;
    nw_c.cam = (struct nuvec_s){ p.x, p.y + 2.5f, p.z - NW_C_CAM_FAR * facing };
}

static void nw_c_install(int area)
{
    NwCArea *a = &nw_c.areas[area];
    nw_c.area = area;
    CurTerr->terr = a->situs;
    CurTerr->terrlist[0] = 0;
    CurTerr->terrgroupcnt = 1;
    CurTerr->terrgroup[0].start = 0;
    CurTerr->terrgroup[0].count = 1;
    CurTerr->terrgroup[0].bounds[0] = a->situs[0].min.x;
    CurTerr->terrgroup[0].bounds[1] = a->situs[0].min.z;
    CurTerr->terrgroup[0].bounds[2] = a->situs[0].max.x;
    CurTerr->terrgroup[0].bounds[3] = a->situs[0].max.z;
    CurTerr->terrgroup[256].count = 0;                     /* no moving platforms */
    memset(CurTerr->pollist, 0, sizeof(CurTerr->pollist)); /* cached scans of the old terrain */
}

/* SM64's own spots: Mario's start, the two front doors, and just beyond each door. */
static const float nw_c_start[3] = { -1328.0f, 260.0f, 4664.0f };
static const float nw_c_outer_door[3] = { 0.0f, 803.0f, -3155.0f };
static const float nw_c_outer_step[3] = { 0.0f, 803.0f, -2700.0f };
static const float nw_c_inner_door[3] = { -1023.0f, 0.0f, 2202.0f };
static const float nw_c_inner_step[3] = { -1023.0f, 0.0f, 1700.0f };

static bool nw_c_at_door(const struct creature_s *c, const float sm[3])
{
    struct nuvec_s d = nw_c_world(sm);
    float dx = c->obj.pos.x - d.x, dz = c->obj.pos.z - d.z;
    return dx * dx + dz * dz < NW_C_DOOR * NW_C_DOOR && fabsf(c->obj.pos.y - d.y) < 2.0f;
}

/* In the moat or the lake, deeper than the knees: Crash cannot swim. */
static bool nw_c_drowned(const struct creature_s *c, const NwCdHall *h)
{
    float x = (c->obj.pos.x - NW_C_X) * NW_C_SCALE, z = (NW_C_Z - c->obj.pos.z) * NW_C_SCALE;
    for (int i = 0; i < h->nwaters; i++) {
        const float *w = h->waters[i];
        if (x > w[0] && x < w[2] && z > w[1] && z < w[3] &&
            c->obj.pos.y < w[4] / NW_C_SCALE_Y + NW_C_Y - 0.4f) {
            return true;
        }
    }
    return false;
}

void nw_castle_pre(struct creature_s *c, struct nupad_s *pad)
{
    if (!c || c != player) {
        return;
    }
    if (!nw_c_wanted() || !CurTerr) {
        nw_c.here = false;
        nw_c.wait = 0;
        return;
    }
    /* Let the Warp Room's own arrival finish first. */
    if (tumble_time < tumble_duration && last_hub != -1) {
        nw_c.wait = 0;
        return;
    }
    if (!nw_c_load()) {
        return;
    }
    if (CurTerr->terr != nw_c.areas[nw_c.area].situs) { /* a freshly loaded Warp Room */
        nw_c.here = false;
        if (++nw_c.wait < 30) {
            return;
        }
        nw_c_install(NW_CD_GROUNDS);
        nw_c_stand(c, nw_c_start, 1.0f);
        nw_c.here = true;
    } else if (nw_c.area == NW_CD_GROUNDS && nw_c_at_door(c, nw_c_outer_door)) {
        nw_c_install(NW_CD_HALL);
        nw_c_stand(c, nw_c_inner_step, 1.0f);
    } else if (nw_c.area == NW_CD_HALL && nw_c_at_door(c, nw_c_inner_door)) {
        nw_c_install(NW_CD_GROUNDS);
        nw_c_stand(c, nw_c_outer_step, -1.0f);
    }
    const NwCArea *a = &nw_c.areas[nw_c.area];
    if (nw_c_drowned(c, a->data)) { /* back to the last dry ground */
        c->obj.pos = c->obj.oldpos = nw_c.safe;
        c->obj.mom = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    } else if (c->obj.ground) {
        nw_c.safe = c->obj.pos;
    }
    if (c->obj.pos.y < a->floor_y - 4.0f) { /* out through a gap */
        if (nw_c.area == NW_CD_GROUNDS) {
            nw_c_stand(c, nw_c_start, 1.0f);
        } else {
            nw_c_stand(c, nw_c_inner_step, 1.0f);
        }
    }
    nw_c.turn = 0;
    if (pad) {
        nw_c.turn = ((pad->paddata & 0x1u) != 0) - ((pad->paddata & 0x2u) != 0); /* L2, R2 */
    }
}

/* How far from a towards b the first wall or floor is, 0..1. */
static float nw_c_ray(struct nuvec_s a, struct nuvec_s b)
{
    float best = 1.0f;
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    const NwCArea *area = &nw_c.areas[nw_c.area];
    for (int i = 0; i < area->nsolid; i++) {
        const float(*v)[3] = area->solid[i];
        float e1x = v[1][0] - v[0][0], e1y = v[1][1] - v[0][1], e1z = v[1][2] - v[0][2];
        float e2x = v[2][0] - v[0][0], e2y = v[2][1] - v[0][1], e2z = v[2][2] - v[0][2];
        float px = dy * e2z - dz * e2y, py = dz * e2x - dx * e2z, pz = dx * e2y - dy * e2x;
        float det = e1x * px + e1y * py + e1z * pz;
        if (fabsf(det) < 0.000001f) {
            continue;
        }
        float tx = a.x - v[0][0], ty = a.y - v[0][1], tz = a.z - v[0][2];
        float u = (tx * px + ty * py + tz * pz) / det;
        if (u < 0.0f || u > 1.0f) {
            continue;
        }
        float qx = ty * e1z - tz * e1y, qy = tz * e1x - tx * e1z, qz = tx * e1y - ty * e1x;
        float w = (dx * qx + dy * qy + dz * qz) / det;
        if (w < 0.0f || u + w > 1.0f) {
            continue;
        }
        float t = (e2x * qx + e2y * qy + e2z * qz) / det;
        if (t > 0.0f && t < best) {
            best = t;
        }
    }
    return best;
}

/* A follow camera: it trails behind at a set distance and L2 / R2 swing it round. */
bool nw_castle_camera(struct cammtx_s *cam)
{
    if (cam != &GameCam[0] || !nw_c.here || !nw_c_wanted() || !player) {
        return false;
    }
    struct nuvec_s look = player->obj.pos;
    look.y += 0.7f;
    float dx = nw_c.cam.x - look.x, dz = nw_c.cam.z - look.z;
    float len = sqrtf(dx * dx + dz * dz);
    if (len < 0.01f) {
        dx = 0.0f, dz = -1.0f, len = 1.0f;
    }
    float angle = atan2f(dx, dz) + (float)nw_c.turn * 0.03f;
    float dist = SDL_clamp(len, NW_C_CAM_NEAR, NW_C_CAM_FAR);
    nw_c.cam.x = look.x + sinf(angle) * dist;
    nw_c.cam.z = look.z + cosf(angle) * dist;
    nw_c.cam.y += (look.y + 1.8f - nw_c.cam.y) * 0.08f;

    float t = nw_c_ray(look, nw_c.cam);
    t = t < 1.0f ? t * 0.9f : 1.0f;
    struct nuvec_s eye = { look.x + (nw_c.cam.x - look.x) * t, look.y + (nw_c.cam.y - look.y) * t,
                           look.z + (nw_c.cam.z - look.z) * t };

    nw_c.eye = eye;
    float fx = look.x - eye.x, fy = look.y - eye.y, fz = look.z - eye.z;
    int x = -NuAtan2D(fy, sqrtf(fx * fx + fz * fz)) & 0xFFFF;
    int y = NuAtan2D(fx, fz) & 0xFFFF;
    cam->pos = cam->newpos = eye;
    cam->xrot = x, cam->yrot = y, cam->zrot = 0;
    cam->new_xrot = (u16)x, cam->new_yrot = (u16)y, cam->new_zrot = 0;
    NuMtxSetIdentity(&cam->m);
    NuMtxTranslate(&cam->m, &cam->pos);
    NuMtxPreRotateY(&cam->m, y);
    NuMtxPreRotateX(&cam->m, x);
    cam->vX = (struct nuvec_s){ cam->m._00, cam->m._01, cam->m._02 };
    cam->vY = (struct nuvec_s){ cam->m._10, cam->m._11, cam->m._12 };
    cam->vZ = (struct nuvec_s){ cam->m._20, cam->m._21, cam->m._22 };
    pNuCam->mtx = cam->m;
    NuCameraSet(pNuCam);
    return true;
}

/* --- drawing ---------------------------------------------------------------------------------- */

static struct numtl_s *nw_c_material(const uint8_t *abgr, int w, int h, const NwCdTexture *tex)
{
    struct nutex_s spec = { 3, w, h, 1, (void *)abgr, NULL };
    struct numtl_s *mtl = NuMtlCreate(1);
    bool water = tex && tex->water, decal = tex && tex->decal, blend = water || decal || (tex && tex->cutout);
    mtl->diffuse.r = mtl->diffuse.g = mtl->diffuse.b = 0.0f;
    mtl->alpha = blend ? 0.999f : 1.0f;
    mtl->attrib.cull = 2;
    mtl->attrib.lighting = 2; /* the light is in the vertex colours */
    mtl->attrib.zmode = decal || water ? 1 : 0;
    mtl->attrib.alpha = blend ? 1 : 0;
    mtl->attrib.afail = 0; /* a hole in a railing or a leaf writes nothing */
    mtl->attrib.filter = 1;
    mtl->attrib.utc = tex && tex->clamp_u ? 1 : 0;
    mtl->attrib.vtc = tex && tex->clamp_v ? 1 : 0;
    mtl->sort_pri = water ? 103 : decal ? 101 : 0;
    mtl->tid = NuTexCreate(&spec);
    NuMtlUpdate(mtl);
    return mtl;
}

static void nw_c_materials(void)
{
    static uint8_t white[4 * 4 * 4];
    memset(white, 0xFF, sizeof(white));
    for (int i = 0; i < NW_CD_AREAS; i++) {
        NwCArea *a = &nw_c.areas[i];
        for (int t = 0; t < a->data->ntextures; t++) {
            const NwCdTexture *tex = &a->data->textures[t];
            a->mtl[t] = nw_c_material(tex->abgr, tex->w, tex->h, tex);
        }
    }
    nw_c.sky = nw_c_material(white, 4, 4, NULL);
    nw_c.mtl_made = true;
}

/* Triangles sharing a material. colour 255 is the texture's own. */
static void nw_c_batch(struct numtl_s *mtl, const NwCdTri *const *tris, int n, uint8_t alpha, float u, float v_off)
{
    NwVuSpriteVertex *v;
    if (!n) {
        return;
    }
    NuRndrStreamAddMtl(&mtl->rs, mtl);
    NuRndrSetLocalMtx(&numtx_identity, 2);
    nw_rndr_verts(&mtl->rs, NW_VERTS_TRIS, (uint32_t)n * 3, &v);
    for (int t = 0; t < n; t++) {
        for (int k = 0; k < 3; k++, v++) {
            const NwCdVert *s = &tris[t]->v[k];
            memset(v, 0, sizeof(*v));
            v->pos[0] = s->pos[0], v->pos[1] = s->pos[1], v->pos[2] = s->pos[2];
            v->tex[0] = (float)(int)((s->uv[0] + u) * 4096.0f);
            v->tex[1] = (float)(int)((s->uv[1] + v_off) * 4096.0f);
            for (int j = 0; j < 3; j++) {
                v->col[j] = (uint8_t)(s->col[j] * (128.0f / 255.0f));
            }
            v->col[3] = alpha;
        }
    }
}

/* A box of graded blue round the camera. */
static void nw_c_draw_sky(void)
{
    static const float corner[8][3] = { { -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 }, { -1, -1, 1 },
                                        { -1, 1, -1 },  { 1, 1, -1 },  { 1, 1, 1 },  { -1, 1, 1 } };
    static const uint8_t face[12][3] = { { 0, 1, 5 }, { 0, 5, 4 }, { 1, 2, 6 }, { 1, 6, 5 }, { 2, 3, 7 }, { 2, 7, 6 },
                                         { 3, 0, 4 }, { 3, 4, 7 }, { 4, 5, 6 }, { 4, 6, 7 }, { 0, 2, 1 }, { 0, 3, 2 } };
    NwCdTri tris[12];
    const NwCdTri *list[12];
    for (int i = 0; i < 12; i++) {
        for (int k = 0; k < 3; k++) {
            const float *p = corner[face[i][k]];
            bool top = p[1] > 0.0f;
            tris[i].v[k] = (NwCdVert){ { nw_c.eye.x + p[0] * NW_C_SKY, nw_c.eye.y + p[1] * NW_C_SKY * 0.6f,
                                         nw_c.eye.z + p[2] * NW_C_SKY },
                                       { 0.0f, 0.0f },
                                       { top ? 70.0f : 190.0f, top ? 130.0f : 220.0f, top ? 235.0f : 255.0f } };
        }
        list[i] = &tris[i];
    }
    nw_c_batch(nw_c.sky, list, 12, 0x80, 0.0f, 0.0f);
}

/* Each tree is one pair of triangles, turned to face the camera. */
static void nw_c_draw_trees(const NwCArea *a)
{
    const NwCdHall *h = a->data;
    for (int i = 0; i < h->ntrees; i++) {
        struct nuvec_s base = nw_c_world(h->trees[i]);
        float dx = base.x - nw_c.eye.x, dz = base.z - nw_c.eye.z;
        float len = sqrtf(dx * dx + dz * dz);
        if (len < 0.01f) {
            continue;
        }
        float rx = dz / len, rz = -dx / len;
        for (int half = 0; half < 2; half++) {
            NwCdTri t = h->tree[half];
            for (int k = 0; k < 3; k++) {
                float side = h->tree[half].v[k].pos[0] / NW_C_SCALE, up = h->tree[half].v[k].pos[1] / NW_C_SCALE_Y;
                t.v[k].pos[0] = base.x + rx * side;
                t.v[k].pos[1] = base.y + up;
                t.v[k].pos[2] = base.z + rz * side;
            }
            const NwCdTri *one = &t;
            nw_c_batch(a->mtl[t.texture], &one, 1, 0x80, 0.0f, 0.0f);
        }
    }
}

void nw_castle_draw(void)
{
    if (!nw_c.here || !nw_c_wanted()) {
        return;
    }
    if (!nw_c.mtl_made) {
        nw_c_materials();
    }
    const NwCArea *a = &nw_c.areas[nw_c.area];
    const NwCdHall *h = a->data;
    nw_c.frames++;
    float flow = (float)(nw_c.frames % 512u) / 512.0f; /* the water moves */
    if (nw_c.area == NW_CD_GROUNDS) {
        nw_c_draw_sky();
    }
    for (int tex = 0; tex < h->ntextures; tex++) {
        bool water = h->textures[tex].water;
        const NwCdTri *batch[128];
        int n = 0;
        for (int i = 0; i <= h->ntris; i++) {
            if (i < h->ntris && h->tris[i].texture == tex) {
                batch[n++] = &h->tris[i];
            }
            if (n == 128 || i == h->ntris) {
                nw_c_batch(a->mtl[tex], batch, n, water ? 0x50 : 0x80, water ? flow : 0.0f, water ? flow : 0.0f);
                n = 0;
            }
        }
    }
    nw_c_draw_trees(a);
}

void nw_castle_release(void)
{
    nw_c.mtl_made = false;
}
