/* ZALITH CRAFT mod: Minecraft 1.14.4, running in ZalithLauncher, moves Crash. Two blocks are one
   Crash unit. Movement only: Minecraft does not know the level's shape yet. */
#include "gameplay/zcraft.h"

#include <SDL3/SDL.h>
#include <math.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gamelib/terrain.h"
#include "gfx/rndr.h"
#include "nu3d/nucamera.h"
#include "nu3d/nugobj.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"
#include <string.h>
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"

#ifdef __ANDROID__
#include "platform/touch_hud.h"
#include "platform/zclink.h"
#endif

/* Declared by no header. */
extern s32 Level, VEHICLECONTROL;
extern struct cammtx_s GameCam[];
extern struct cursor_s Cursor;
extern s32 warp_level, last_hub;
extern f32 tumble_time, tumble_duration, vtog_time, vtog_duration;
extern TerrainSetType *CurTerr;
extern struct nuvec_s WallSplList[];
extern s32 WallSplCount;
extern struct cratecube_s Crate[];
extern struct crategroup_s CrateGroup[];
extern s32 CRATEGROUPCOUNT;
extern s32 GetCrateType(struct cratecube_s *crt, s32 flags);
extern s32 KillPlayer(struct obj_s *obj, s32 anim);
extern s32 HitCrates(struct obj_s *obj, s32 destroy);
extern s32 HitCreatures(struct obj_s *obj, s32 destroy, s32 type);
extern struct creature_s *player;
extern struct nucamera_s *pNuCam;
extern struct numtx_s numtx_identity;
void NuCameraSet(struct nucamera_s *cam);

#define WARP_ROOM 0x25
#define PER_UNIT 2.0f
#define BASE_Y 128.0f
#define TICK (1.0f / 20.0f)

#ifdef __ANDROID__
static struct {
    bool made;   /* driving Crash this frame */
    bool placed; /* Minecraft has been given its starting point, which outlasts pauses */
    int level;
    float origin_y, yaw, ground_y, reload, jump_left;
    struct nuvec_s loaded_at;
    Uint64 last_ns;
    float look, pitch, walk, stride, health; /* look, pitch: where the camera points, radians */
    bool third, hid;
    int slot;
    float fov, attack_left, use_left; /* fov: the Crash camera's, vertical, degrees */
    u32 last_hold;
    struct nuvec_s feet, prev, last_pos;
} z;

/* The game is moving the player itself. */
static bool scripted(const struct creature_s *c)
{
    return c->obj.dead || c->obj.finished != 0 || c->obj.transporting != 0 || vtog_time < vtog_duration ||
           (c->obj.vehicle != -1 && VEHICLECONTROL != 0) ||
           (Level == WARP_ROOM && ((tumble_time < tumble_duration && last_hub != -1) || warp_level != -1));
}

static bool held(void)
{
    return Cursor.wait != 0 ||
           (Cursor.menu != -1 && Cursor.menu != 0x1F && Cursor.menu != 0x21 && Cursor.menu != 0x10);
}
#endif

#ifdef __ANDROID__
#define REACH 4.0f /* collision gathered this far round him, Crash units */
#define MAX_TRIS 2000

static float tris[MAX_TRIS * 9];
static int ntris;
static float base_y; /* Crash height that sits at BASE_Y blocks */

static struct nuvec_s to_blocks(struct nuvec_s w)
{
    return (struct nuvec_s){ w.x * PER_UNIT, (w.y - base_y) * PER_UNIT + BASE_Y, w.z * PER_UNIT };
}

/* Wound so that the normal agrees with `out`: that says which side is solid. */
static void triangle(struct nuvec_s a, struct nuvec_s b, struct nuvec_s c, struct nuvec_s out)
{
    if (ntris >= MAX_TRIS) {
        return;
    }
    struct nuvec_s v[3] = { to_blocks(a), to_blocks(b), to_blocks(c) };
    float ux = v[1].x - v[0].x, uy = v[1].y - v[0].y, uz = v[1].z - v[0].z;
    float wx = v[2].x - v[0].x, wy = v[2].y - v[0].y, wz = v[2].z - v[0].z;
    float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
    if (nx * out.x + ny * out.y + nz * out.z < 0.0f) {
        struct nuvec_s t = v[1];
        v[1] = v[2];
        v[2] = t;
    }
    float *to = &tris[ntris++ * 9];
    for (int i = 0; i < 3; i++) {
        const struct nuvec_s *m = &v[i == 0 ? 0 : 3 - i]; /* mirrored x, so the winding turns too */
        to[i * 3] = -m->x, to[i * 3 + 1] = m->y, to[i * 3 + 2] = m->z;
    }
}

/* v turned by a platform's matrix, without its translation. */
static struct nuvec_s rotate(struct nuvec_s v, const struct numtx_s *r)
{
    return (struct nuvec_s){ v.x * r->_00 + v.y * r->_10 + v.z * r->_20, v.x * r->_01 + v.y * r->_11 + v.z * r->_21,
                             v.x * r->_02 + v.y * r->_12 + v.z * r->_22 };
}

/* plat: the platform's number, or -1 for the fixed level. A platform's bounds are relative to its
   Location, which moves with it; the level's are in the world. */
static void situation(const TerrainSituType *situ, struct nuvec_s at, int plat)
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
        if (cx + REACH < situ->min.x || cx - REACH > situ->max.x || cz + REACH < situ->min.z ||
            cz - REACH > situ->max.z) {
            return;
        }
    } else if (fabsf(x) > REACH + 8.0f || fabsf(z) > REACH + 8.0f) {
        return;
    }
    const TerrainGroupType *g = (const TerrainGroupType *)situ->model;
    while (g->start >= 0) {
        const tertype *ter = (const tertype *)(g + 1);
        for (int i = 0; i < g->count; i++, ter++) {
            if (ter->info[1] != 0 || (!turn && (x + REACH < ter->minx || x - REACH > ter->maxx ||
                                                z + REACH < ter->minz || z - REACH > ter->maxz))) {
                continue;
            }
            struct nuvec_s p[4], n0 = ter->norm[0], n1 = ter->norm[1];
            bool quad = n1.y < 65535.0f;
            for (int k = 0; k < 4; k++) {
                p[k] = turn ? rotate(ter->pnts[k], turn) : ter->pnts[k];
                p[k].x += situ->Location.x;
                p[k].y += situ->Location.y;
                p[k].z += situ->Location.z;
            }
            if (turn) {
                n0 = rotate(n0, turn);
                if (quad) n1 = rotate(n1, turn);
            }
            triangle(p[0], p[1], p[2], n0);
            if (quad) {
                triangle(p[3], p[2], p[1], n1);
            }
        }
        g = (const TerrainGroupType *)ter;
    }
}

/* A vertical rectangle from a to b, facing out. */
static void wall(struct nuvec_s a, struct nuvec_s b, float y0, float y1, struct nuvec_s out)
{
    struct nuvec_s a0 = { a.x, y0, a.z }, b0 = { b.x, y0, b.z }, a1 = { a.x, y1, a.z }, b1 = { b.x, y1, b.z };
    triangle(a0, b0, b1, out);
    triangle(a0, b1, a1, out);
}

static void crates(struct nuvec_s at)
{
    const struct crategroup_s *group = CrateGroup;
    for (int i = 0; i < CRATEGROUPCOUNT; i++, group++) {
        struct cratecube_s *crate = &Crate[group->iCrate];
        for (int j = 0; j < group->nCrates; j++, crate++) {
            s32 type = crate->on ? GetCrateType(crate, 0) : -1;
            if (type == -1 || type == 0 || fabsf(crate->pos.x - at.x) > 3.0f || fabsf(crate->pos.z - at.z) > 3.0f) {
                continue;
            }
            static const float side[4][2] = { { -0.02f, -0.02f }, { 0.02f, -0.02f }, { 0.02f, 0.02f }, { -0.02f, 0.02f } };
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
                wall(a, b, y0, y1, out);
            }
            struct nuvec_s q[4] = { p[0], p[1], p[2], p[3] };
            for (int k = 0; k < 4; k++) q[k].y = y1;
            struct nuvec_s up = { 0.0f, 1.0f, 0.0f };
            triangle(q[0], q[1], q[2], up);
            triangle(q[0], q[2], q[3], up);
        }
    }
}

static void surfaces(struct nuvec_s at)
{
    ntris = 0;
    if (CurTerr) {
        const TerrainGroupType *grp = &CurTerr->terrgroup[256]; /* the moving platforms */
        for (int i = 0; i < grp->count; i++) {
            const TerrainSituType *situ = &CurTerr->terr[CurTerr->terrlist[grp->start + i]];
            int id = situ->info;
            if (id >= 0 && id < 128 && CurTerr->platdata[id].curmtx) {
                situation(situ, at, id);
            }
        }
        for (int g = 0; g < CurTerr->terrgroupcnt && g < 256; g++) {
            grp = &CurTerr->terrgroup[g];
            for (int i = 0; i < grp->count; i++) {
                situation(&CurTerr->terr[CurTerr->terrlist[grp->start + i]], at, -1);
            }
        }
    }
    crates(at);
    struct nuvec_s c = to_blocks(at);
    nw_zc_link_surfaces(tris, ntris, -c.x, c.y, c.z);
    z.loaded_at = at;
    z.reload = 0.5f; /* seconds */
}

#endif

#define EYE 0.81f           /* 1.62 blocks, in Crash units */
#define PIXEL (0.9f / 32.0f) /* a skin pixel: the player is 32 high */

#ifdef __ANDROID__
/* Hands Crash back for now. Minecraft stays where it is, so nothing has to be teleported after. */
static void let_go(void)
{
    z.made = false;
    nw_hotbar.no_bar = 0;
    if (z.hid && player) {
        player->obj.invisible = 0;
    }
    z.hid = false;
}
#endif

/* The mod was switched off: the next time starts afresh. */
void nw_zc_off(void)
{
#ifdef __ANDROID__
    let_go();
    z.placed = false;
#endif
}

#ifdef __ANDROID__
/* The game's own blow on crates and creatures, an arm's length ahead of the player. */
static void strike(void)
{
    struct obj_s hit;
    SDL_memset(&hit, 0, sizeof(hit));
    hit.pos.x = z.prev.x + sinf(z.look) * 0.8f;
    hit.pos.y = z.prev.y + 0.45f;
    hit.pos.z = z.prev.z + cosf(z.look) * 0.8f;
    hit.bot = -0.5f;
    hit.top = 0.5f;
    hit.SCALE = 1.0f;
    hit.RADIUS = 0.6f;
    hit.invincible = 1; /* only the blow: this object cannot be hurt */
    HitCrates(&hit, 1);
    HitCreatures(&hit, 1, 2);
}
#endif

void nw_zc_move(struct creature_s *c, struct nupad_s *pad)
{
#ifdef __ANDROID__
    nw_zc_link_start();
    if (nw_zc_link_state() != 2 || scripted(c) || held()) {
        if (c->obj.dead) {
            z.placed = false; /* he comes back somewhere else */
        }
        let_go(); /* Crash plays as usual until Minecraft answers */
        return;
    }
    Uint64 now = SDL_GetTicksNS();
    float dt = SDL_min((float)(now - z.last_ns) * 1e-9f, 0.1f);
    z.last_ns = now;
    if (z.placed) { /* restarted or warped; the game's own nudges are smaller and are simply overwritten */
        float x = c->obj.pos.x - z.last_pos.x, y = c->obj.pos.y - z.last_pos.y, w = c->obj.pos.z - z.last_pos.z;
        z.placed = z.level == Level && x * x + y * y + w * w <= 100.0f;
    }
    if (!z.placed) {
        struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };
        z.level = Level;
        z.origin_y = feet.y;
        z.feet = z.prev = feet;
        z.jump_left = 0.0f;
        z.health = 20.0f;
        z.look = (float)c->obj.hdg / 10430.378f;
        z.pitch = 0.0f;
        z.fov = 70.0f;
        z.ground_y = base_y = feet.y;
        nw_zc_link_place(-feet.x * PER_UNIT, BASE_Y + 0.2f, feet.z * PER_UNIT);
        surfaces(feet);
        z.last_pos = c->obj.pos;
        z.placed = true;
    }
    z.made = true;
    u32 hold = pad && !c->freeze ? pad->paddata : 0;
    u32 pressed = hold & ~z.last_hold;
    z.last_hold = hold;

    /* The camera stick (or a gamepad's right stick). */
    if (pad && !c->freeze && (pad->rdata.r_alg_x || pad->rdata.r_alg_y)) {
        float rx = ((float)pad->rdata.r_alg_x - 128.0f) / 127.0f, ry = ((float)pad->rdata.r_alg_y - 128.0f) / 127.0f;
        if (fabsf(rx) > 0.15f) {
            z.look += rx * 2.8f * dt;
        }
        if (fabsf(ry) > 0.15f) {
            z.pitch = SDL_clamp(z.pitch + ry * 1.8f * dt, -1.4f, 1.4f);
        }
    }
    if (pressed & 0x04u) { /* L1 */
        z.slot = (z.slot + NW_HOTBAR_SLOTS - 1) % NW_HOTBAR_SLOTS;
    }
    if (pressed & 0x08u) { /* R1 */
        z.slot = (z.slot + 1) % NW_HOTBAR_SLOTS;
    }
    if (nw_hotbar.tap > 0 && nw_hotbar.tap <= NW_HOTBAR_SLOTS) {
        z.slot = nw_hotbar.tap - 1;
    }
    nw_hotbar.tap = 0;
    if (pressed & 0x80u) { /* square also strikes what is in front, in Crash's own world */
        strike();
    }

    z.jump_left = (hold & 0x40u) ? 0.12f : z.jump_left - dt; /* cross; a short tap must reach a tick */
    z.attack_left = (hold & 0x80u) ? 0.12f : z.attack_left - dt; /* square: attack, break */
    z.use_left = (hold & 0x02u) ? 0.12f : z.use_left - dt;       /* R2: use, place */
    float dx = z.feet.x - z.loaded_at.x, dy = z.feet.y - z.loaded_at.y, dz = z.feet.z - z.loaded_at.z;
    z.reload -= dt;
    if (z.reload <= 0.0f || dx * dx + dy * dy + dz * dz > 1.0f) {
        surfaces(z.feet);
    }
    /* Minecraft looks exactly where Crash's camera looks; the stick is its W, A, S and D. */
    float forward = 0.0f, side = 0.0f;
    if (c->obj.pad_speed > 0.0f) {
        forward = c->obj.pad_dz > 0.35f ? 1.0f : c->obj.pad_dz < -0.35f ? -1.0f : 0.0f;
        side = c->obj.pad_dx > 0.35f ? 1.0f : c->obj.pad_dx < -0.35f ? -1.0f : 0.0f;
    }
    /* Minecraft looks along the Crash camera's own forward, so neither angle's sign is guessed. */
    struct nuvec_s fwd = GameCam[0].vZ;
    if (fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z < 0.5f) {
        fwd = (struct nuvec_s){ sinf(z.look), 0.0f, cosf(z.look) };
    }
    z.yaw = atan2f(fwd.x, fwd.z) * 57.29578f;
    float look_down = atan2f(-fwd.y, SDL_sqrtf(fwd.x * fwd.x + fwd.z * fwd.z)) * 57.29578f;
    bool sneak = (hold & 0x20u) != 0; /* circle; otherwise sprinting when going forward */
    float out[5];
    if (!nw_zc_link_tick(forward, side, z.yaw, look_down, z.fov, z.jump_left > 0.0f, !sneak && forward > 0.0f,
                         sneak, z.slot, z.attack_left > 0.0f, z.use_left > 0.0f, out)) {
        return; /* a slow moment in Minecraft: wait for it, never start over */
    }
    z.feet = (struct nuvec_s){ -out[0] / PER_UNIT, (out[1] - BASE_Y) / PER_UNIT + z.origin_y, out[2] / PER_UNIT };
    z.health = out[4];
    c->obj.ground = out[3] != 0.0f;
    if (out[3] != 0.0f) {
        z.ground_y = z.feet.y;
    }
    if (z.ground_y - z.feet.y > 12.0f) { /* fell out of the level */
        KillPlayer(&c->obj, 1);
        let_go();
        z.placed = false;
        return;
    }
    struct nuvec_s was = z.prev;
    float k = 30.0f * dt / (1.0f + 30.0f * dt);
    z.prev.x += (z.feet.x - z.prev.x) * k;
    z.prev.y += (z.feet.y - z.prev.y) * k;
    z.prev.z += (z.feet.z - z.prev.z) * k;
    float per_frame = dt > 0.0f ? 1.0f / (dt * 60.0f) : 0.0f;
    c->obj.pos.x = z.prev.x;
    c->obj.pos.y = z.prev.y - c->obj.bot * c->obj.SCALE;
    c->obj.pos.z = z.prev.z;
    c->obj.mom.x = (z.prev.x - was.x) * per_frame;
    c->obj.mom.y = (z.prev.y - was.y) * per_frame;
    c->obj.mom.z = (z.prev.z - was.z) * per_frame;
    c->obj.hdg = (u16)(s32)(z.look * 10430.378f);
    z.last_pos = c->obj.pos;
    c->obj.invisible = 1; /* first person */
    z.hid = true;

    nw_hotbar.visible = 3;
    nw_hotbar.no_look = 0;
    nw_hotbar.selected = z.slot;
    nw_hotbar.health = (int)(z.health + 0.5f);
    nw_hotbar.art = NULL;
    nw_hotbar.no_bar = 1; /* Minecraft's own bar is in the picture */
    nw_zc_link_overlay();
    for (int i = 0; i < NW_HOTBAR_SLOTS; i++) {
        nw_hotbar.count[i] = 0;
        nw_hotbar.rgb[i][0] = nw_hotbar.rgb[i][1] = nw_hotbar.rgb[i][2] = 70;
    }
#else
    (void)c, (void)pad;
#endif
}

bool nw_zc_camera(struct cammtx_s *cam)
{
#ifdef __ANDROID__
    if (!z.made || cam != &GameCam[0]) {
        return false;
    }
    struct numtx_s m;
    s32 yaw = (s32)(z.look * 10430.378f);
    NuMtxSetRotationX(&m, (s32)(z.pitch * 10430.378f));
    NuMtxRotateY(&m, yaw);
    struct nuvec_s eye = { z.prev.x, z.prev.y + ((z.last_hold & 0x20u) ? 0.635f : EYE), z.prev.z };
    NuMtxTranslate(&m, &eye);
    cam->m = m;
    cam->pos = eye;
    cam->vX = (struct nuvec_s){ m._00, m._01, m._02 };
    cam->vY = (struct nuvec_s){ m._10, m._11, m._12 };
    cam->vZ = (struct nuvec_s){ m._20, m._21, m._22 };
    cam->yrot = (u16)yaw;
    cam->hdg_to_player = (u16)yaw;
    pNuCam->mtx = m;
    NuCameraSet(pNuCam);
    const struct numtx_s *projection = NuCameraGetProjectionMtx();
    z.fov = SDL_clamp(2.0f * atan2f(1.0f, fabsf(projection->_11)) * 57.29578f, 30.0f, 110.0f);
    return true;
#else
    (void)cam;
    return false;
#endif
}

/* The hand, items and HUD are Minecraft's own picture (CraftOverlay.java): nothing is drawn here. */
void nw_zc_release(void)
{
}

void nw_zc_draw(void)
{
}
