/* PEACH CASTLE mod. The hall's collision replaces the Warp Room's in CurTerr, so Crash walks, jumps
   and spins with retail's own physics; it sits far from the Warp Room, out of reach of its portals. */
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
#define NW_C_SCALE 150.0f /* SM64 units per Crash unit */
#define NW_C_X 600.0f     /* where the hall stands in the Warp Room's world */
#define NW_C_Y 150.0f
#define NW_C_Z 600.0f
#define NW_C_SITUS 0x800
#define NW_C_DRAW_TRIS 12000
#define NW_C_SPLIT 3.5f /* longest drawn edge: huge triangles clip badly */
#define NW_C_CAM_FAR 5.0f
#define NW_C_CAM_NEAR 2.5f

typedef struct {
    float pos[3], uv[2], col[3];
} NwCVert;

typedef struct {
    int texture;
    NwCVert v[3];
} NwCTri;

static struct {
    bool failed, loaded, here, cam_set;
    int wait, turn;
    NwCdHall *hall;
    NwCTri *tris;
    int ntris;
    struct numtl_s *mtl[NW_CD_TEXTURES];
    bool mtl_made;
    TerrainSituType *situs;
    void *model;
    float floor_y;
    struct nuvec_s cam;
    float solid[NW_CD_FLOORS][3][3]; /* in the world */
} nw_c;

static struct nuvec_s nw_c_world(const float sm[3])
{
    return (struct nuvec_s){ sm[0] / NW_C_SCALE + NW_C_X, sm[1] / NW_C_SCALE + NW_C_Y, -sm[2] / NW_C_SCALE + NW_C_Z };
}

/* --- loading ---------------------------------------------------------------------------------- */

static void nw_c_split(int texture, NwCVert a, NwCVert b, NwCVert c, int depth)
{
    NwCVert v[3] = { a, b, c };
    float longest = 0.0f;
    for (int i = 0; i < 3; i++) {
        float d = 0.0f;
        for (int k = 0; k < 3; k++) {
            float e = v[i].pos[k] - v[(i + 1) % 3].pos[k];
            d += e * e;
        }
        longest = d > longest ? d : longest;
    }
    if (depth < 4 && longest > NW_C_SPLIT * NW_C_SPLIT) {
        NwCVert mid[3];
        for (int i = 0; i < 3; i++) {
            const float *p = (const float *)&v[i], *q = (const float *)&v[(i + 1) % 3];
            float *m = (float *)&mid[i];
            for (size_t k = 0; k < sizeof(NwCVert) / sizeof(float); k++) m[k] = (p[k] + q[k]) * 0.5f;
        }
        nw_c_split(texture, v[0], mid[0], mid[2], depth + 1);
        nw_c_split(texture, mid[0], v[1], mid[1], depth + 1);
        nw_c_split(texture, mid[2], mid[1], v[2], depth + 1);
        nw_c_split(texture, mid[0], mid[1], mid[2], depth + 1);
    } else if (nw_c.ntris < NW_C_DRAW_TRIS) {
        NwCTri *t = &nw_c.tris[nw_c.ntris++];
        t->texture = texture;
        t->v[0] = a, t->v[1] = b, t->v[2] = c;
    }
}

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
static bool nw_c_terrain(const NwCdHall *h)
{
    size_t size = sizeof(TerrainGroupType) * 2 + sizeof(tertype) * (size_t)h->nsolid;
    nw_c.model = SDL_calloc(1, size);
    nw_c.situs = SDL_calloc(NW_C_SITUS, sizeof(TerrainSituType));
    if (!nw_c.model || !nw_c.situs) {
        return false;
    }
    TerrainGroupType *group = nw_c.model;
    tertype *ter = (tertype *)(group + 1);
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
    int count = 0;
    for (int i = 0; i < h->nsolid; i++) {
        /* SM64's normal, from its winding, then mirrored with the points. */
        const float(*s)[3] = h->solid[i];
        float ux = s[1][0] - s[0][0], uy = s[1][1] - s[0][1], uz = s[1][2] - s[0][2];
        float wx = s[2][0] - s[1][0], wy = s[2][1] - s[1][1], wz = s[2][2] - s[1][2];
        struct nuvec_s n = { uy * wz - uz * wy, uz * wx - ux * wz, -(ux * wy - uy * wx) };
        float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        if (len < 1.0f) {
            continue;
        }
        n.x /= len, n.y /= len, n.z /= len;
        struct nuvec_s p[3];
        for (int k = 0; k < 3; k++) {
            p[k] = nw_c_world(s[k]);
        }
        /* Retail winds a triangle so that (p1 - p0) x (p2 - p0) points away from its normal. */
        float ax = p[1].x - p[0].x, ay = p[1].y - p[0].y, az = p[1].z - p[0].z;
        float bx = p[2].x - p[0].x, by = p[2].y - p[0].y, bz = p[2].z - p[0].z;
        if ((ay * bz - az * by) * n.x + (az * bx - ax * bz) * n.y + (ax * by - ay * bx) * n.z > 0.0f) {
            struct nuvec_s t = p[1];
            p[1] = p[2];
            p[2] = t;
        }
        for (int k = 0; k < 3; k++) {
            nw_c.solid[count][k][0] = p[k].x, nw_c.solid[count][k][1] = p[k].y, nw_c.solid[count][k][2] = p[k].z;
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
    nw_c.floor_y = lo[1];
    nw_c.hall->nsolid = count;
    for (int i = 0; i < NW_C_SITUS; i++) {
        nw_c.situs[i].type = -1;
    }
    TerrainSituType *situ = &nw_c.situs[0];
    situ->type = 0;
    situ->Location = (struct nuvec_s){ NW_C_X, NW_C_Y, NW_C_Z };
    situ->model = (s16 *)nw_c.model;
    situ->min = (struct nuvec_s){ lo[0], lo[1], lo[2] };
    situ->max = (struct nuvec_s){ hi[0], hi[1], hi[2] };
    return count > 0;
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
    nw_c.hall = SDL_calloc(1, sizeof(*nw_c.hall));
    nw_c.tris = SDL_calloc(NW_C_DRAW_TRIS, sizeof(*nw_c.tris));
    if (!nw_c.hall || !nw_c.tris || !nw_castle_decode(rom, 8u * 1024u * 1024u, nw_c.hall)) {
        nw_log_warn(NW_LOG_APP, "castle: the hall could not be read from the ROM");
        return false;
    }
    for (int i = 0; i < nw_c.hall->ntris; i++) {
        const NwCdTri *t = &nw_c.hall->tris[i];
        NwCVert v[3];
        for (int k = 0; k < 3; k++) {
            struct nuvec_s p = nw_c_world(t->v[k].pos);
            v[k] = (NwCVert){ { p.x, p.y, p.z },
                              { t->v[k].uv[0], t->v[k].uv[1] },
                              { t->v[k].col[0], t->v[k].col[1], t->v[k].col[2] } };
        }
        nw_c_split(t->texture, v[0], v[1], v[2], 0);
    }
    if (!nw_c_terrain(nw_c.hall)) {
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

static void nw_c_spawn(struct creature_s *c)
{
    static const float spawn[3] = { -1023.0f, 0.0f, 1152.0f }; /* where SM64 puts Mario */
    struct nuvec_s p = nw_c_world(spawn);
    c->obj.pos = (struct nuvec_s){ p.x, p.y - c->obj.bot * c->obj.SCALE + 0.3f, p.z };
    c->obj.oldpos = c->obj.pos;
    c->obj.mom = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    c->obj.shadow = p.y;
    nw_c.cam = (struct nuvec_s){ p.x, p.y + 2.5f, p.z - NW_C_CAM_FAR };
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
    if (CurTerr->terr != nw_c.situs) { /* a freshly loaded Warp Room */
        nw_c.here = false;
        if (++nw_c.wait < 30) {
            return;
        }
        CurTerr->terr = nw_c.situs;
        CurTerr->terrlist[0] = 0;
        CurTerr->terrgroupcnt = 1;
        CurTerr->terrgroup[0].start = 0;
        CurTerr->terrgroup[0].count = 1;
        CurTerr->terrgroup[0].bounds[0] = nw_c.situs[0].min.x;
        CurTerr->terrgroup[0].bounds[1] = nw_c.situs[0].min.z;
        CurTerr->terrgroup[0].bounds[2] = nw_c.situs[0].max.x;
        CurTerr->terrgroup[0].bounds[3] = nw_c.situs[0].max.z;
        CurTerr->terrgroup[256].count = 0;              /* no moving platforms */
        memset(CurTerr->pollist, 0, sizeof(CurTerr->pollist)); /* cached scans of the old terrain */
        nw_c_spawn(c);
        nw_c.here = true;
    }
    if (c->obj.pos.y < nw_c.floor_y - 4.0f) { /* out through a doorway */
        nw_c_spawn(c);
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
    for (int i = 0; i < nw_c.hall->nsolid; i++) {
        const float(*v)[3] = nw_c.solid[i];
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

static void nw_c_materials(void)
{
    for (int i = 0; i < nw_c.hall->ntextures; i++) {
        const NwCdTexture *tex = &nw_c.hall->textures[i];
        struct nutex_s spec = { 3, tex->w, tex->h, 1, tex->abgr, NULL };
        struct numtl_s *mtl = NuMtlCreate(1);
        mtl->diffuse.r = mtl->diffuse.g = mtl->diffuse.b = 0.0f;
        bool blend = tex->cutout || tex->decal;
        mtl->alpha = blend ? 0.999f : 1.0f;
        mtl->attrib.cull = 2;
        mtl->attrib.lighting = 2; /* the light is in the vertex colours */
        mtl->attrib.zmode = tex->decal ? 1 : 0;
        mtl->attrib.alpha = blend ? 1 : 0;
        mtl->attrib.afail = 0; /* a hole in a railing writes nothing */
        mtl->attrib.filter = 1;
        mtl->attrib.utc = tex->clamp_u ? 1 : 0;
        mtl->attrib.vtc = tex->clamp_v ? 1 : 0;
        mtl->sort_pri = tex->decal ? 101 : 0;
        mtl->tid = NuTexCreate(&spec);
        NuMtlUpdate(mtl);
        nw_c.mtl[i] = mtl;
    }
    nw_c.mtl_made = true;
}

void nw_castle_draw(void)
{
    if (!nw_c.here || !nw_c_wanted()) {
        return;
    }
    if (!nw_c.mtl_made) {
        nw_c_materials();
    }
    for (int tex = 0; tex < nw_c.hall->ntextures; tex++) {
        struct numtl_s *mtl = nw_c.mtl[tex];
        int i = 0;
        while (i < nw_c.ntris) {
            const NwCTri *batch[256];
            int n = 0;
            for (; i < nw_c.ntris && n < 256; i++) {
                if (nw_c.tris[i].texture == tex) {
                    batch[n++] = &nw_c.tris[i];
                }
            }
            if (!n) {
                break;
            }
            NwVuSpriteVertex *v;
            NuRndrStreamAddMtl(&mtl->rs, mtl);
            NuRndrSetLocalMtx(&numtx_identity, 2);
            nw_rndr_verts(&mtl->rs, NW_VERTS_TRIS, (uint32_t)n * 3, &v);
            for (int t = 0; t < n; t++) {
                for (int k = 0; k < 3; k++, v++) {
                    const NwCVert *s = &batch[t]->v[k];
                    memset(v, 0, sizeof(*v));
                    v->pos[0] = s->pos[0], v->pos[1] = s->pos[1], v->pos[2] = s->pos[2];
                    v->tex[0] = (float)(int)(s->uv[0] * 4096.0f);
                    v->tex[1] = (float)(int)(s->uv[1] * 4096.0f);
                    for (int j = 0; j < 3; j++) {
                        v->col[j] = (uint8_t)(s->col[j] * (128.0f / 255.0f));
                    }
                    v->col[3] = 0x80;
                }
            }
        }
    }
}

void nw_castle_release(void)
{
    nw_c.mtl_made = false;
}
