/* MC PLAYER mod. Each game tick (20 a second) the collision round the player goes to the real 1.8.9
   player as triangles, the stick and buttons drive it, and its position is handed back to Crash's
   creature. The gathering follows gameplay/mario.c. Two blocks are one Crash unit. */
#include "gameplay/mcplayer.h"

#include <SDL3/SDL.h>
#include <math.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/mods.h"
#include "gamelib/terrain.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"

#ifdef __ANDROID__
#include "platform/mcjni.h"
#else /* there is no Java to run it elsewhere */
static void nw_android_mc_start(void) {}
static int nw_android_mc_state(void) { return -1; }
static void nw_android_mc_status(char *out, int size) { SDL_strlcpy(out, "ANDROID ONLY", (size_t)size); }
static void nw_android_mc_surfaces(const float *t, int n) { (void)t, (void)n; }
static void nw_android_mc_place(float x, float y, float z) { (void)x, (void)y, (void)z; }
static bool nw_android_mc_tick(float f, float y, bool j, bool r, bool s, float o[4])
{
    (void)f, (void)y, (void)j, (void)r, (void)s, (void)o;
    return false;
}
#endif

/* Declared by no header. */
extern s32 Level, VEHICLECONTROL;
extern struct creature_s *player;
extern TerrainSetType *CurTerr;
extern struct cammtx_s GameCam[];
extern struct cursor_s Cursor;
extern s32 warp_level, last_hub;
extern f32 tumble_time, tumble_duration, vtog_time, vtog_duration;
extern struct nuvec_s WallSplList[];
extern s32 WallSplCount;
extern struct cratecube_s Crate[];
extern struct crategroup_s CrateGroup[];
extern s32 CRATEGROUPCOUNT;
extern s32 GetCrateType(struct cratecube_s *crt, s32 flags);
extern s32 KillPlayer(struct obj_s *obj, s32 anim);
void Text3D(char *txt, f32 x, f32 y, f32 z, f32 scalex, f32 scaley, f32 scalez, s32 align, s32 colour);

#define LEVELS 0x23
#define WARP_ROOM 0x25
#define PER_UNIT 2.0f      /* blocks a Crash unit */
#define BASE_Y 128.0f   /* where the starting height sits: the player's world is 0 to 255 */
#define REACH 4.0f      /* collision gathered this far round him, Crash units */
#define MAX_TRIS 3000
#define RELOAD_TICKS 6
#define TICK (1.0f / 20.0f)

static struct {
    bool asked, made;
    int level, state, reload;
    float origin_y, acc, ground_y;
    bool jump;
    Uint64 last_ns;
    struct nuvec_s feet, prev, last_pos, loaded_at;
    float yaw;
    char status[64];
} m = { .level = -1 };

static float tris[MAX_TRIS * 9];
static int ntris;

static struct nuvec_s to_blocks(struct nuvec_s w)
{
    return (struct nuvec_s){ w.x * PER_UNIT, (w.y - m.origin_y) * PER_UNIT + BASE_Y, w.z * PER_UNIT };
}

/* Wound so that the normal agrees with `out`: that tells the player which side is solid. */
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
        to[i * 3] = v[i].x, to[i * 3 + 1] = v[i].y, to[i * 3 + 2] = v[i].z;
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
                wall(a, b, y0, y1, out);
            }
            struct nuvec_s q[4] = { p[0], p[1], p[2], p[3] };
            for (int k = 0; k < 4; k++) q[k].y = y1;
            struct nuvec_s up = { 0.0f, 1.0f, 0.0f }, down = { 0.0f, -1.0f, 0.0f };
            triangle(q[0], q[1], q[2], up);
            triangle(q[0], q[2], q[3], up);
            triangle(p[0], p[1], p[2], down);
            triangle(p[0], p[2], p[3], down);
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
    for (int i = 0; i + 1 < WallSplCount; i += 2) { /* the level's invisible walls */
        struct nuvec_s a = WallSplList[i], b = WallSplList[i + 1];
        struct nuvec_s out = { b.z - a.z, 0.0f, a.x - b.x };
        wall(a, b, at.y - 8.0f, at.y + 20.0f, out);
    }
    nw_android_mc_surfaces(tris, ntris);
    m.loaded_at = at;
    m.reload = RELOAD_TICKS;
}

static bool wanted(const struct creature_s *c)
{
    return c && c == player && ((Level >= 0 && Level < LEVELS) || Level == WARP_ROOM) &&
           nw_mods_enabled(NW_MOD_MC_PLAYER) && (c->obj.vehicle == -1 || VEHICLECONTROL == 0);
}

/* Retail is moving the player: the end of a level, the Warp Room's warp, leaving a vehicle. */
static bool scripted(const struct creature_s *c)
{
    return c->obj.finished != 0 || c->obj.transporting != 0 || vtog_time < vtog_duration ||
           (Level == WARP_ROOM && ((tumble_time < tumble_duration && last_hub != -1) || warp_level != -1));
}

static bool held(void)
{
    return Cursor.wait != 0 ||
           (Cursor.menu != -1 && Cursor.menu != 0x1F && Cursor.menu != 0x21 && Cursor.menu != 0x10);
}

struct nupad_s *nw_mcp_pad(struct creature_s *c, struct nupad_s *pad)
{
    static struct nupad_s quiet; /* the sticks stay, so retail still works out pad_dx and pad_dz */
    if (!pad || !m.made || !wanted(c) || c->obj.dead || scripted(c)) {
        return pad;
    }
    quiet = *pad;
    quiet.paddata = quiet.oldpaddata = quiet.paddata_db = 0;
    return &quiet;
}

static void place(struct nuvec_s feet)
{
    m.origin_y = feet.y;
    m.level = Level;
    surfaces(feet);
    struct nuvec_s at = to_blocks(feet);
    nw_android_mc_place(at.x, at.y + 0.2f, at.z);
    m.feet = m.prev = feet;
    m.ground_y = feet.y;
    m.acc = 0.0f;
    m.jump = false;
    m.made = true;
}

static bool tick(struct creature_s *c, u32 hold)
{
    float dx = m.feet.x - m.loaded_at.x, dy = m.feet.y - m.loaded_at.y, dz = m.feet.z - m.loaded_at.z;
    if (--m.reload <= 0 || dx * dx + dy * dy + dz * dz > 1.0f) {
        surfaces(m.feet);
    }
    /* The raw stick, turned by the camera as retail's own walk does. */
    struct nuvec_s stick = { c->obj.pad_dx, 0.0f, c->obj.pad_dz };
    NuVecRotateY(&stick, &stick, GameCam[0].yrot);
    float forward = 0.0f;
    if (c->obj.pad_speed > 0.0f && stick.x * stick.x + stick.z * stick.z > 0.000001f) {
        forward = 1.0f;
        m.yaw = atan2f(-stick.x, stick.z) * 57.29578f; /* 1.8.9: 0 looks along +Z */
    }
    float out[4];
    if (!nw_android_mc_tick(forward, m.yaw, m.jump || (hold & 0x40u), (hold & 0x80u) != 0, (hold & 0x20u) != 0, out)) {
        return false;
    }
    m.jump = false;
    m.prev = m.feet;
    m.feet = (struct nuvec_s){ out[0] / PER_UNIT, (out[1] - BASE_Y) / PER_UNIT + m.origin_y, out[2] / PER_UNIT };
    if (out[3] != 0.0f) {
        m.ground_y = m.feet.y;
    }
    c->obj.ground = out[3] != 0.0f;
    return true;
}

void nw_mcp_move(struct creature_s *c, struct nupad_s *pad)
{
    if (!c || c != player) {
        return;
    }
    if (!nw_mods_enabled(NW_MOD_MC_PLAYER)) {
        m.asked = m.made = false;
        return;
    }
    if (!m.asked) {
        m.asked = true;
        nw_android_mc_start(); /* the first time, this asks for the zip */
    }
    m.state = nw_android_mc_state();
    if (m.state != 2 || !wanted(c) || c->obj.dead || scripted(c)) {
        m.made = false; /* retail's to move; the player is put back afterwards */
        return;
    }
    Uint64 now = SDL_GetTicksNS();
    float dt = SDL_min((float)(now - m.last_ns) * 1e-9f, 0.1f);
    m.last_ns = now;
    if (held()) {
        return;
    }
    if (m.made) {
        /* Retail moved him somewhere else (restart, warp), or he climbed out of the player's world. */
        float px = c->obj.pos.x - m.last_pos.x, py = c->obj.pos.y - m.last_pos.y, pz = c->obj.pos.z - m.last_pos.z;
        if (m.level != Level || px * px + py * py + pz * pz > 4.0f || fabsf(m.feet.y - m.origin_y) > 40.0f) {
            m.made = false;
        }
    }
    if (!m.made) {
        place((struct nuvec_s){ c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z });
    }
    u32 hold = pad && !c->freeze ? pad->paddata : 0;
    m.jump |= (hold & 0x40u) != 0; /* cross; square sprints, circle sneaks */
    m.acc += dt;
    for (int n = 0; n < 2 && m.acc >= TICK; n++) {
        m.acc -= TICK;
        if (!tick(c, hold)) {
            m.made = false;
            return;
        }
    }
    m.acc = SDL_min(m.acc, TICK);

    /* Between two of its ticks. */
    float t = SDL_clamp(m.acc / TICK, 0.0f, 1.0f);
    struct nuvec_s feet = { m.prev.x + (m.feet.x - m.prev.x) * t, m.prev.y + (m.feet.y - m.prev.y) * t,
                            m.prev.z + (m.feet.z - m.prev.z) * t };
    c->obj.pos = (struct nuvec_s){ feet.x, feet.y - c->obj.bot * c->obj.SCALE, feet.z };
    c->obj.mom.x = (m.feet.x - m.prev.x) * (20.0f / 60.0f);
    c->obj.mom.y = (m.feet.y - m.prev.y) * (20.0f / 60.0f);
    c->obj.mom.z = (m.feet.z - m.prev.z) * (20.0f / 60.0f);
    c->obj.hdg = (u16)(s32)(atan2f(-sinf(m.yaw / 57.29578f), cosf(m.yaw / 57.29578f)) * 10430.378f);
    m.last_pos = c->obj.pos;
    if (m.ground_y - feet.y > 15.0f) {
        KillPlayer(&c->obj, 1);
        m.ground_y = feet.y;
    }
}

void nw_mcp_hud(void)
{
    if (!nw_mods_enabled(NW_MOD_MC_PLAYER) || !m.asked) {
        return;
    }
    nw_android_mc_status(m.status, (int)sizeof(m.status));
    SDL_strupr(m.status);
    Text3D(m.status, 0.0f, 0.75f, 1.0f, 0.3f, 0.3f, 0.3f, 1, 0);
}
