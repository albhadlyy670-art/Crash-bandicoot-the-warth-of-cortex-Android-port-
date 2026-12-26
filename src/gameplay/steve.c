/*
 * STEVE mod: first native integration pass.
 *
 * The original 64x64 Minecraft 1.8.9 Steve skin is rendered as textured cuboids
 * through NuWorld's existing Nu renderer. Movement and collision remain owned
 * by Crash in this pass; this deliberately avoids introducing a second physics
 * or Java runtime into the Android port.
 */
#include "gameplay/steve.h"

#include <math.h>
#include <string.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/mods.h"
#include "gameplay/steve_skin.h"
#include "gfx/rndr.h"
#include "gfx/vu.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"

extern s32 Level, VEHICLECONTROL;
extern struct creature_s *player;
extern struct numtx_s numtx_identity;

#define NW_STEVE_LEVEL 7 /* LevelName[7] is ARCTIC ANTICS in the PAL/USA level table. */
#define NW_STEVE_TEX 64.0f
#define NW_STEVE_TEX_SCALE 4096.0f
#define NW_STEVE_PI 3.14159265358979323846f
#define NW_STEVE_PARTS 6
#define NW_STEVE_FACES 6
#define NW_STEVE_VERTS (NW_STEVE_PARTS * NW_STEVE_FACES * 6)

typedef struct NwSteveUv {
    float x, y, w, h; /* source pixels in the 64x64 skin */
} NwSteveUv;

typedef struct NwStevePart {
    float x, y, z;       /* centre, in player-local Crash units */
    float sx, sy, sz;    /* dimensions */
    float pivot_y;       /* limb hinge, local Y */
    float swing;         /* X rotation around pivot */
    NwSteveUv uv[NW_STEVE_FACES];
} NwStevePart;

/* Face order: front, back, player's right, player's left, top, bottom. */
static const NwSteveUv nw_steve_head_uv[NW_STEVE_FACES] = {
    { 8, 8, 8, 8 }, { 24, 8, 8, 8 }, { 0, 8, 8, 8 }, { 16, 8, 8, 8 },
    { 8, 0, 8, 8 }, { 16, 0, 8, 8 },
};
static const NwSteveUv nw_steve_body_uv[NW_STEVE_FACES] = {
    { 20, 20, 8, 12 }, { 32, 20, 8, 12 }, { 16, 20, 4, 12 }, { 28, 20, 4, 12 },
    { 20, 16, 8, 4 }, { 28, 16, 8, 4 },
};
static const NwSteveUv nw_steve_right_arm_uv[NW_STEVE_FACES] = {
    { 44, 20, 4, 12 }, { 52, 20, 4, 12 }, { 40, 20, 4, 12 }, { 48, 20, 4, 12 },
    { 44, 16, 4, 4 }, { 48, 16, 4, 4 },
};
static const NwSteveUv nw_steve_left_arm_uv[NW_STEVE_FACES] = {
    { 36, 52, 4, 12 }, { 44, 52, 4, 12 }, { 32, 52, 4, 12 }, { 40, 52, 4, 12 },
    { 36, 48, 4, 4 }, { 40, 48, 4, 4 },
};
static const NwSteveUv nw_steve_right_leg_uv[NW_STEVE_FACES] = {
    { 4, 20, 4, 12 }, { 12, 20, 4, 12 }, { 0, 20, 4, 12 }, { 8, 20, 4, 12 },
    { 4, 16, 4, 4 }, { 8, 16, 4, 4 },
};
static const NwSteveUv nw_steve_left_leg_uv[NW_STEVE_FACES] = {
    { 20, 52, 4, 12 }, { 28, 52, 4, 12 }, { 16, 52, 4, 12 }, { 24, 52, 4, 12 },
    { 20, 48, 4, 4 }, { 24, 48, 4, 4 },
};

static struct numtl_s *nw_steve_mtl;
static NwVuSpriteVertex nw_steve_vertices[NW_STEVE_VERTS];

static bool nw_steve_make_material(void)
{
    if (nw_steve_mtl) return true;
    struct nutex_s tex = { 3, 64, 64, 1, (void *)nw_steve_skin_abgr, NULL };
    struct numtl_s *mtl = NuMtlCreate(1);
    if (!mtl) return false;
    mtl->diffuse.r = mtl->diffuse.g = mtl->diffuse.b = 1.0f;
    mtl->alpha = 1.0f;
    mtl->attrib.cull = 2;
    mtl->attrib.lighting = 2;
    mtl->attrib.zmode = 0;
    mtl->attrib.alpha = 0;
    mtl->attrib.filter = 1;
    mtl->tid = NuTexCreate(&tex);
    if (mtl->tid == 0) return false;
    NuMtlUpdate(mtl);
    nw_steve_mtl = mtl;
    return true;
}

bool nw_steve_active(const struct creature_s *c)
{
    return c && c == player && Level == NW_STEVE_LEVEL &&
           nw_mods_enabled(NW_MOD_STEVE) && c->obj.vehicle == -1 &&
           VEHICLECONTROL == 0 && !c->obj.dead;
}

static void nw_steve_vertex(NwVuSpriteVertex *v, float x, float y, float z, float u, float vv)
{
    memset(v, 0, sizeof(*v));
    v->pos[0] = x;
    v->pos[1] = y;
    v->pos[2] = z;
    v->pos[3] = 1.0f;
    v->tex[0] = u * NW_STEVE_TEX_SCALE;
    v->tex[1] = vv * NW_STEVE_TEX_SCALE;
    v->col[0] = v->col[1] = v->col[2] = v->col[3] = 0x80;
}

static void nw_steve_emit_face(NwVuSpriteVertex **out, const float p[4][3], NwSteveUv uv)
{
    /* Half-texel inset keeps neighbouring skin regions from bleeding at filtered edges. */
    float u0 = (uv.x + 0.5f) / NW_STEVE_TEX;
    float v0 = (uv.y + 0.5f) / NW_STEVE_TEX;
    float u1 = (uv.x + uv.w - 0.5f) / NW_STEVE_TEX;
    float v1 = (uv.y + uv.h - 0.5f) / NW_STEVE_TEX;
    nw_steve_vertex((*out)++, p[0][0], p[0][1], p[0][2], u0, v0);
    nw_steve_vertex((*out)++, p[1][0], p[1][1], p[1][2], u1, v0);
    nw_steve_vertex((*out)++, p[2][0], p[2][1], p[2][2], u0, v1);
    nw_steve_vertex((*out)++, p[1][0], p[1][1], p[1][2], u1, v0);
    nw_steve_vertex((*out)++, p[3][0], p[3][1], p[3][2], u1, v1);
    nw_steve_vertex((*out)++, p[2][0], p[2][1], p[2][2], u0, v1);
}

static void nw_steve_part(NwVuSpriteVertex **out, const NwStevePart *part, float yaw,
                          float feet_x, float feet_y, float feet_z)
{
    float x0 = part->x - part->sx * 0.5f, x1 = part->x + part->sx * 0.5f;
    float y0 = part->y - part->sy * 0.5f, y1 = part->y + part->sy * 0.5f;
    float z0 = part->z - part->sz * 0.5f, z1 = part->z + part->sz * 0.5f;
    float local[6][4][3] = {
        {{x0,y0,z1},{x1,y0,z1},{x0,y1,z1},{x1,y1,z1}}, /* front */
        {{x1,y0,z0},{x0,y0,z0},{x1,y1,z0},{x0,y1,z0}}, /* back */
        {{x0,y0,z0},{x0,y0,z1},{x0,y1,z0},{x0,y1,z1}}, /* right */
        {{x1,y0,z1},{x1,y0,z0},{x1,y1,z1},{x1,y1,z0}}, /* left */
        {{x0,y1,z1},{x1,y1,z1},{x0,y1,z0},{x1,y1,z0}}, /* top */
        {{x0,y0,z0},{x1,y0,z0},{x0,y0,z1},{x1,y0,z1}}, /* bottom */
    };
    float sy = sinf(yaw), cy = cosf(yaw);
    for (int f = 0; f < NW_STEVE_FACES; f++) {
        float p[4][3];
        for (int k = 0; k < 4; k++) {
            float x = local[f][k][0], y = local[f][k][1], z = local[f][k][2];
            if (part->swing != 0.0f) {
                float py = part->pivot_y;
                float dy = y - py;
                float cs = cosf(part->swing), sn = sinf(part->swing);
                y = py + dy * cs - z * sn;
                z = dy * sn + z * cs;
            }
            p[k][0] = feet_x + x * cy + z * sy;
            p[k][1] = feet_y + y;
            p[k][2] = feet_z - x * sy + z * cy;
        }
        nw_steve_emit_face(out, p, part->uv[f]);
    }
}

void nw_steve_draw(struct creature_s *c)
{
    if (!nw_steve_active(c) || c->obj.invisible || c->obj.finished != 0 || !nw_steve_make_material()) {
        return;
    }

    float feet_x = c->obj.pos.x;
    float feet_y = c->obj.pos.y + c->obj.bot * c->obj.SCALE;
    float feet_z = c->obj.pos.z;
    float yaw = (float)c->obj.hdg * (2.0f * NW_STEVE_PI / 65536.0f);
    float stride = c->obj.pad_speed > 0.02f ? sinf((float)c->obj.frame * 0.22f) * 0.42f : 0.0f;

    NwStevePart parts[NW_STEVE_PARTS] = {
        { 0.0f, 1.75f, 0.0f, 0.50f, 0.50f, 0.50f, 0.0f, 0.0f, {{0}} },
        { 0.0f, 1.125f, 0.0f, 0.50f, 0.75f, 0.25f, 0.0f, 0.0f, {{0}} },
        { -0.375f, 1.125f, 0.0f, 0.25f, 0.75f, 0.25f, 1.50f, -stride, {{0}} },
        { 0.375f, 1.125f, 0.0f, 0.25f, 0.75f, 0.25f, 1.50f, stride, {{0}} },
        { -0.125f, 0.375f, 0.0f, 0.25f, 0.75f, 0.25f, 0.75f, stride, {{0}} },
        { 0.125f, 0.375f, 0.0f, 0.25f, 0.75f, 0.25f, 0.75f, -stride, {{0}} },
    };
    memcpy(parts[0].uv, nw_steve_head_uv, sizeof(nw_steve_head_uv));
    memcpy(parts[1].uv, nw_steve_body_uv, sizeof(nw_steve_body_uv));
    memcpy(parts[2].uv, nw_steve_right_arm_uv, sizeof(nw_steve_right_arm_uv));
    memcpy(parts[3].uv, nw_steve_left_arm_uv, sizeof(nw_steve_left_arm_uv));
    memcpy(parts[4].uv, nw_steve_right_leg_uv, sizeof(nw_steve_right_leg_uv));
    memcpy(parts[5].uv, nw_steve_left_leg_uv, sizeof(nw_steve_left_leg_uv));

    NwVuSpriteVertex *v = nw_steve_vertices;
    for (int i = 0; i < NW_STEVE_PARTS; i++) {
        nw_steve_part(&v, &parts[i], yaw, feet_x, feet_y, feet_z);
    }

    struct rndrstream_s *rs = &nw_steve_mtl->rs;
    NuRndrStreamAddMtl(rs, nw_steve_mtl);
    NuRndrSetLocalMtx(&numtx_identity, 2);
    NwVuSpriteVertex *dst = NULL;
    if (!nw_rndr_verts(rs, NW_VERTS_TRIS, NW_STEVE_VERTS, &dst) || !dst) {
        return;
    }
    memcpy(dst, nw_steve_vertices, sizeof(nw_steve_vertices));
}

void nw_steve_release(void)
{
    nw_steve_mtl = NULL;
}
