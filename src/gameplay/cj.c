/* CJ mod: the real GTA San Andreas engine (libsacj, on its own thread) moves CJ over the level's
   collision; he is drawn here from his own animations, chosen by what the engine says he is doing.
   While the engine is starting, retail moves the player as before. */
#include "gameplay/cj.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/mods.h"
#include "gfx/rndr.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"
#include "platform/log.h"

extern struct creature_s *player;
extern s32 VEHICLECONTROL;
extern struct numtx_s numtx_identity;
extern struct cursor_s Cursor;
extern struct cammtx_s GameCam[];
extern s32 HitCrates(struct obj_s *obj, s32 destroy);
extern s32 HitCreatures(struct obj_s *obj, s32 destroy, s32 type);
extern s32 KillPlayer(struct obj_s *obj, s32 anim);

/* src/platform/sacj_test.c */
int sacj_live_ready(void);
void sacj_live_ground(const float *xyz, int count);
void sacj_live_place(void);
int sacj_live_step(float stick_x, float stick_z, int jump, int sprint, int attack, int aim, int next, float out[6]);
int sacj_live_pose(float *quats, int max_bones, float extra[7]);
int sacj_live_hud(float out[8]);
extern s32 nurndr_pixel_width, nurndr_pixel_height;
extern void NuRndrRectUV2di(s32 x, s32 y, s32 w, s32 h, f32 u0, f32 v0, f32 u1, f32 v1, s32 colour, struct numtl_s *mtl);
/* the addition at the end of mario.c */
int nw_terrain_tris(struct nuvec_s at, float *out, int max);

#define CJ_MAX_BONES 64
#define CJ_MAX_VERTS 6000
#define CJ_MAX_INDICES 18000
#define CJ_CHUNK 3000     /* vertices per draw call, whole triangles */
#define CJ_HEIGHT 1.35f   /* against Crash's own box */
#define CJ_REACH 0.45f    /* a punch: this far ahead of him, and this wide (Crash units) */
#define CJ_BLEND 0.15f    /* seconds from one animation into the next */
#define CJ_PAD_R2 0x02u     /* next weapon */
#define CJ_PAD_L1 0x04u     /* sprint */
#define CJ_PAD_R1 0x08u     /* aim */
#define CJ_PAD_CROSS 0x40u
#define CJ_PAD_SQUARE 0x80u
#define CJ_TRIS 3000
#define CJ_RELOAD_FRAMES 30 /* the ground is sent again this often (platforms, broken crates) */

/* cj2nwm.py's CLIPS, in its order. */
enum { CJ_IDLE, CJ_WALK, CJ_RUN, CJ_SPRINT, CJ_LAUNCH, CJ_GLIDE, CJ_LAND, CJ_FALL, CJ_PUNCH1, CJ_PUNCH2,
       CJ_PUNCH3, CJ_PUNCH_RUN, CJ_PUNCH_LOW, CJ_CROUCH, CJ_ROLL, CJ_BORED, CJ_CROUCH_WALK, CJ_CLIPS };

typedef struct { uint32_t bone; float weight, p[3]; } CjInfluence;
typedef struct { float uv[2]; CjInfluence in[3]; } CjVertex;

static struct {
    char *root;
    uint8_t *file;
    bool tried;
    uint32_t nbones, nverts, nindices, atlas;
    float low, height, frame[9];
    const uint8_t *tex;
    const uint8_t *bones;  /* parent, position in it: 16 bytes each */
    const CjVertex *verts;
    const uint16_t *index;
    struct { uint32_t frames; float seconds, speed; const float *quat, *trans; } clip[CJ_CLIPS];
    struct numtl_s *mtl;

    /* what he is doing */
    int anim, combo;
    float t, blend, attack, hit_at, air, land, idle, speed;
    bool square, queued, aiming;
    float bone[CJ_MAX_BONES][4][3]; /* where each bone is, from the last skinning */
    struct nuvec_s last_pos;
    Uint64 last_ns;
    float from[CJ_MAX_BONES][4], now[CJ_MAX_BONES][4], root_pos[2][3], from_root[2][3];
    struct nuvec_s skin[CJ_MAX_VERTS], normal[CJ_MAX_VERTS];

    /* the engine */
    bool placed;
    int reload;
    int conj; /* how the engine's rotations read against cj.bin's: 0 not yet known, 1 as is, -1 mirrored */
    struct nuvec_s anchor, loaded_at; /* anchor: where in the level the engine's zero is (feet) */
} cj;

/* --- cj.bin ----------------------------------------------------------------------------------- */

void nw_cj_set_root(const char *root)
{
    SDL_free(cj.root);
    cj.root = root ? SDL_strdup(root) : NULL;
    cj.tried = false;
}

/* The data folder is private on Android, so the player picks the file and it is copied in. */
static SDL_AtomicInt cj_picked;

static void SDLCALL cj_pick_done(void *user, const char *const *list, int filter)
{
    char *dest = user;
    (void)filter;
    size_t size = 0;
    void *data = list && list[0] ? SDL_LoadFile(list[0], &size) : NULL;
    if (data && size > 64 && memcmp(data, "CJM1", 4) == 0 && SDL_SaveFile(dest, data, size)) {
        SDL_SetAtomicInt(&cj_picked, 1);
    } else {
        nw_log_warn(NW_LOG_APP, "cj: that is not cj.bin");
    }
    SDL_free(data);
    SDL_free(dest);
}

static void SDLCALL cj_show_picker(void *dest)
{
    SDL_ShowOpenFileDialog(cj_pick_done, dest, NULL, NULL, 0, NULL, false);
}

static bool cj_parse(const uint8_t *p, size_t size)
{
    uint32_t h[5];
    size_t at = 4 + sizeof(h) + 8 + sizeof(cj.frame);
    if (size < at || memcmp(p, "CJM1", 4) != 0) {
        return false;
    }
    memcpy(h, p + 4, sizeof(h));
    cj.nbones = h[0], cj.nverts = h[1], cj.nindices = h[2], cj.atlas = h[4];
    if (!cj.nbones || cj.nbones > CJ_MAX_BONES || !cj.nverts || cj.nverts > CJ_MAX_VERTS || !cj.nindices ||
        cj.nindices > CJ_MAX_INDICES || cj.nindices % 3 || h[3] != CJ_CLIPS || !cj.atlas || cj.atlas > 2048) {
        return false;
    }
    memcpy(&cj.low, p + 24, 4);
    memcpy(&cj.height, p + 28, 4);
    memcpy(cj.frame, p + 32, sizeof(cj.frame));
    size_t tex = (size_t)cj.atlas * cj.atlas * 4;
    size_t indices = ((size_t)cj.nindices * 2 + 3) & ~(size_t)3;
    size_t fixed = tex + (size_t)cj.nbones * 16 + (size_t)cj.nverts * sizeof(CjVertex) + indices;
    if (size < at + fixed || !(cj.height > 0.1f)) {
        return false;
    }
    cj.tex = p + at;
    cj.bones = cj.tex + tex;
    cj.verts = (const CjVertex *)(cj.bones + (size_t)cj.nbones * 16);
    cj.index = (const uint16_t *)((const uint8_t *)cj.verts + (size_t)cj.nverts * sizeof(CjVertex));
    at += fixed;
    for (uint32_t b = 0; b < cj.nbones; b++) {
        int32_t parent;
        memcpy(&parent, cj.bones + b * 16, 4);
        if (parent >= (int32_t)b) {
            return false;
        }
    }
    for (uint32_t v = 0; v < cj.nverts; v++) {
        for (int k = 0; k < 3; k++) {
            if (cj.verts[v].in[k].bone >= cj.nbones) {
                return false;
            }
        }
    }
    for (uint32_t i = 0; i < cj.nindices; i++) {
        if (cj.index[i] >= cj.nverts) {
            return false;
        }
    }
    for (int c = 0; c < CJ_CLIPS; c++) {
        uint32_t n;
        if (size < at + 12) {
            return false;
        }
        memcpy(&n, p + at, 4);
        memcpy(&cj.clip[c].seconds, p + at + 4, 4);
        memcpy(&cj.clip[c].speed, p + at + 8, 4);
        at += 12;
        size_t quats = (size_t)n * cj.nbones * 16, trans = (size_t)n * 24;
        if (n < 2 || n > 1000 || size < at + quats + trans || !(cj.clip[c].seconds > 0.0f)) {
            return false;
        }
        cj.clip[c].frames = n;
        cj.clip[c].quat = (const float *)(p + at);
        cj.clip[c].trans = (const float *)(p + at + quats);
        at += quats + trans;
    }
    return at == size;
}

/* cj2nwm.py gives the whole vest mesh the vest's picture, but its bare arms belong to the skin's,
   one cell to the right in the atlas: they came out black. Move the vertices that only lie on black. */
static void cj_fix_arms(void)
{
    static uint8_t on_black[CJ_MAX_VERTS], on_cloth[CJ_MAX_VERTS];
    CjVertex *verts = (CjVertex *)cj.verts; /* in our own copy of the file */
    memset(on_black, 0, sizeof(on_black));
    memset(on_cloth, 0, sizeof(on_cloth));
    for (uint32_t i = 0; i + 2 < cj.nindices; i += 3) {
        float u = 0.0f, v = 0.0f;
        for (int k = 0; k < 3; k++) {
            u += verts[cj.index[i + k]].uv[0] / 3.0f;
            v += verts[cj.index[i + k]].uv[1] / 3.0f;
        }
        if (u >= 0.5f || v >= 0.5f) continue; /* not in the vest's cell */
        const uint8_t *t = cj.tex + ((size_t)(v * cj.atlas) * cj.atlas + (size_t)(u * cj.atlas)) * 4;
        bool black = t[1] + t[2] + t[3] < 40; /* texels are a, b, g, r */
        for (int k = 0; k < 3; k++) (black ? on_black : on_cloth)[cj.index[i + k]] = 1;
    }
    for (uint32_t n = 0; n < cj.nverts; n++) {
        if (on_black[n] && !on_cloth[n]) verts[n].uv[0] += 0.5f;
    }
}

static bool cj_load(void)
{
    if (cj.file) return true;
    if (SDL_CompareAndSwapAtomicInt(&cj_picked, 1, 0)) cj.tried = false;
    if (cj.tried || !cj.root) return false;
    cj.tried = true; /* until CJ is toggled again, or a file is picked */
    char path[1024];
    size_t size = 0;
    SDL_snprintf(path, sizeof(path), "%scj.bin", cj.root);
    uint8_t *p = SDL_LoadFile(path, &size);
    if (!p || !cj_parse(p, size)) {
        nw_log_warn(NW_LOG_APP, "cj: no valid %s: turn MODS > CJ off and on to choose it", path);
        SDL_free(p);
        return false;
    }
    cj.file = p;
    cj_fix_arms();
    return true;
}

void nw_cj_pick_file(void)
{
    char *dest = NULL;
    cj.tried = false;
    if (cj_load() || !cj.root || SDL_asprintf(&dest, "%scj.bin", cj.root) < 0) {
        return; /* there, and good: no need to ask */
    }
    SDL_RunOnMainThread(cj_show_picker, dest, false);
}

/* --- the pose --------------------------------------------------------------------------------- */

static void cj_nlerp(float *out, const float *a, const float *b, float f)
{
    float sign = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -1.0f : 1.0f;
    float q[4], len = 0.0f;
    for (int i = 0; i < 4; i++) {
        q[i] = a[i] + (b[i] * sign - a[i]) * f;
        len += q[i] * q[i];
    }
    len = len > 0.000001f ? 1.0f / sqrtf(len) : 0.0f;
    for (int i = 0; i < 4; i++) out[i] = q[i] * len;
}

static void cj_play(int anim)
{
    if (anim == cj.anim) return;
    memcpy(cj.from, cj.now, sizeof(cj.from));
    memcpy(cj.from_root, cj.root_pos, sizeof(cj.from_root));
    cj.anim = anim;
    cj.t = 0.0f;
    cj.blend = CJ_BLEND;
}

static void cj_pose(bool loop)
{
    float seconds = cj.clip[cj.anim].seconds;
    uint32_t n = cj.clip[cj.anim].frames;
    float t = loop ? fmodf(cj.t, seconds) : SDL_min(cj.t, seconds);
    float x = SDL_clamp(t / seconds, 0.0f, 1.0f) * (float)(n - 1);
    uint32_t a = (uint32_t)x, b = SDL_min(a + 1, n - 1);
    float f = x - (float)a;
    float in = cj.blend > 0.0f ? 1.0f - cj.blend / CJ_BLEND : 1.0f;
    for (uint32_t bone = 0; bone < cj.nbones; bone++) {
        float q[4];
        cj_nlerp(q, cj.clip[cj.anim].quat + (a * cj.nbones + bone) * 4,
                 cj.clip[cj.anim].quat + (b * cj.nbones + bone) * 4, f);
        cj_nlerp(cj.now[bone], cj.from[bone], q, in);
    }
    for (int r = 0; r < 2; r++) {
        for (int k = 0; k < 3; k++) {
            const float *tr = cj.clip[cj.anim].trans;
            float v = tr[(a * 2 + r) * 3 + k] * (1.0f - f) + tr[(b * 2 + r) * 3 + k] * f;
            cj.root_pos[r][k] = cj.from_root[r][k] * (1.0f - in) + v * in;
        }
    }
}

/* Bones into the world, row vectors like cj2nwm.py: 3 rows of turn, then the position. */
static void cj_skin(void)
{
    float (*w)[4][3] = cj.bone;
    for (uint32_t b = 0; b < cj.nbones; b++) {
        const float x = cj.now[b][0], y = cj.now[b][1], z = cj.now[b][2], s = cj.now[b][3];
        float l[4][3] = {
            { 1 - 2 * (y * y + z * z), 2 * (x * y - z * s), 2 * (x * z + y * s) },
            { 2 * (x * y + z * s), 1 - 2 * (x * x + z * z), 2 * (y * z - x * s) },
            { 2 * (x * z - y * s), 2 * (y * z + x * s), 1 - 2 * (x * x + y * y) },
        };
        int32_t parent;
        memcpy(&parent, cj.bones + b * 16, 4);
        if (b < 2) {
            memcpy(l[3], cj.root_pos[b], 12);
        } else {
            memcpy(l[3], cj.bones + b * 16 + 4, 12);
        }
        if (parent < 0) {
            memcpy(w[b], l, sizeof(l));
            continue;
        }
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 3; c++) {
                w[b][r][c] = l[r][0] * w[parent][0][c] + l[r][1] * w[parent][1][c] + l[r][2] * w[parent][2][c] +
                             (r == 3 ? w[parent][3][c] : 0.0f);
            }
        }
    }
    for (uint32_t v = 0; v < cj.nverts; v++) {
        float m[3] = { 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < 3; k++) {
            const CjInfluence *in = &cj.verts[v].in[k];
            if (in->weight <= 0.0f) continue;
            float (*bm)[3] = w[in->bone];
            for (int c = 0; c < 3; c++) {
                m[c] += in->weight * (in->p[0] * bm[0][c] + in->p[1] * bm[1][c] + in->p[2] * bm[2][c] + bm[3][c]);
            }
        }
        cj.skin[v].x = m[0] * cj.frame[0] + m[1] * cj.frame[3] + m[2] * cj.frame[6];
        cj.skin[v].y = m[0] * cj.frame[1] + m[1] * cj.frame[4] + m[2] * cj.frame[7] - cj.low;
        cj.skin[v].z = m[0] * cj.frame[2] + m[1] * cj.frame[5] + m[2] * cj.frame[8];
        cj.normal[v] = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    }
    for (uint32_t i = 0; i + 2 < cj.nindices; i += 3) {
        const struct nuvec_s *a = &cj.skin[cj.index[i]], *b = &cj.skin[cj.index[i + 1]], *c = &cj.skin[cj.index[i + 2]];
        struct nuvec_s u = { b->x - a->x, b->y - a->y, b->z - a->z }, t = { c->x - a->x, c->y - a->y, c->z - a->z };
        struct nuvec_s n = { u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x };
        for (int k = 0; k < 3; k++) {
            struct nuvec_s *sum = &cj.normal[cj.index[i + k]];
            sum->x += n.x, sum->y += n.y, sum->z += n.z;
        }
    }
}

#include "gameplay/cj_gta.inc"

/* --- the player ------------------------------------------------------------------------------- */

static bool cj_wanted(const struct creature_s *c)
{
    return c && c == player && !c->obj.dead && nw_mods_enabled(NW_MOD_CJ) && !nw_mods_enabled(NW_MOD_MARIO) &&
           (c->obj.vehicle == -1 || VEHICLECONTROL == 0);
}

bool nw_cj_active(const struct creature_s *c)
{
    return cj_wanted(c) && cj_load();
}

struct nupad_s *nw_cj_pad(struct creature_s *c, struct nupad_s *pad)
{
    static struct nupad_s mine;
    static bool sprinting;
    if (!pad || !nw_cj_active(c)) {
        if (sprinting && c) c->sprint = 0;
        sprinting = false;
        return pad;
    }
    sprinting = (pad->paddata & CJ_PAD_L1) != 0 && !c->crawl && !c->slide;
    c->sprint = sprinting; /* retail then walks him at its SPRINTSPEED, through its own collision */
    mine = *pad;
    const unsigned ours = CJ_PAD_SQUARE | CJ_PAD_R1 | CJ_PAD_L1 | CJ_PAD_R2; /* retail doesn't see these */
    mine.paddata &= ~ours;
    mine.oldpaddata &= ~ours;
    mine.paddata_db &= ~ours;
    return &mine;
}

/* A punch landing: retail's own crate and creature hits, just ahead of him. */
static void cj_hit(const struct creature_s *c)
{
    struct obj_s hit = c->obj;
    struct nuvec_s ahead = { 0.0f, 0.0f, CJ_REACH };
    NuVecRotateY(&ahead, &ahead, c->obj.hdg);
    hit.pos.x += ahead.x;
    hit.pos.z += ahead.z;
    hit.RADIUS = CJ_REACH;
    hit.SCALE = 1.0f;
    hit.bot = c->obj.bot * c->obj.SCALE + 0.05f; /* not the crate he stands on */
    hit.top = c->obj.top * c->obj.SCALE;
    hit.attack = 2; /* the spin's bit */
    HitCrates(&hit, 1);
    HitCreatures(&hit, 1, 2);
}

/* A bullet: retail's crate and creature hits, stepping out in front of him until something is hit. */
static void cj_shot(const struct creature_s *c)
{
    for (float d = 0.5f; d < 8.0f; d += 0.4f) {
        struct obj_s hit = c->obj;
        struct nuvec_s ahead = { 0.0f, 0.0f, d };
        NuVecRotateY(&ahead, &ahead, c->obj.hdg);
        hit.pos.x += ahead.x;
        hit.pos.z += ahead.z;
        hit.RADIUS = 0.25f;
        hit.SCALE = 1.0f;
        hit.bot = c->obj.bot * c->obj.SCALE + 0.15f;
        hit.top = c->obj.top * c->obj.SCALE;
        hit.attack = 2;
        if (HitCrates(&hit, 1) || HitCreatures(&hit, 1, 2)) {
            break;
        }
    }
}

static void cj_punch(bool running, bool low)
{
    static const int chain[3] = { CJ_PUNCH1, CJ_PUNCH2, CJ_PUNCH3 };
    int anim = low ? CJ_PUNCH_LOW : running ? CJ_PUNCH_RUN : chain[cj.combo % 3];
    cj.combo = running || low ? 0 : cj.combo + 1;
    cj.anim = -1; /* the same punch again starts over */
    cj_play(anim);
    cj.attack = SDL_min(cj.clip[anim].seconds, 0.55f);
    cj.hit_at = cj.attack * 0.6f; /* the fist is out after the first part */
}

/* The level round `feet`, handed to the engine in metres from the anchor. */
static void cj_ground(struct nuvec_s feet, float per_metre)
{
    static float tris[CJ_TRIS * 9];
    int count = nw_terrain_tris(feet, tris, CJ_TRIS);
    for (int i = 0; i < count * 3; i++) {
        tris[i * 3] = (tris[i * 3] - cj.anchor.x) / per_metre;
        tris[i * 3 + 1] = (tris[i * 3 + 1] - cj.anchor.y) / per_metre;
        tris[i * 3 + 2] = (tris[i * 3 + 2] - cj.anchor.z) / per_metre;
    }
    sacj_live_ground(tris, count);
    cj.loaded_at = feet;
    cj.reload = CJ_RELOAD_FRAMES;
}

/* Let the engine move him. Returns true if it did; *rising says he is going up. */
static bool cj_engine(struct creature_s *c, u16 hold, float per_metre, bool *rising)
{
    if (!sacj_live_ready()) {
        cj.placed = false;
        return false; /* still starting: retail moves him */
    }
    float bottom = c->obj.bot * c->obj.SCALE;
    struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + bottom, c->obj.pos.z };
    if (cj.placed) {
        /* Retail moved the player somewhere else (restart, warp), or he is far from the engine's zero. */
        float px = c->obj.pos.x - cj.last_pos.x, py = c->obj.pos.y - cj.last_pos.y, pz = c->obj.pos.z - cj.last_pos.z;
        float fx = feet.x - cj.anchor.x, fz = feet.z - cj.anchor.z;
        if (px * px + py * py + pz * pz > 4.0f || (fx * fx + fz * fz) / (per_metre * per_metre) > 150.0f * 150.0f) {
            cj.placed = false;
        }
    }
    if (!cj.placed) {
        cj.anchor = feet;
        cj_ground(feet, per_metre);
        sacj_live_place();
        cj.placed = true;
        return false;
    }
    float mx = feet.x - cj.loaded_at.x, my = feet.y - cj.loaded_at.y, mz = feet.z - cj.loaded_at.z;
    if (--cj.reload <= 0 || mx * mx + my * my + mz * mz > 1.0f) {
        cj_ground(feet, per_metre);
    }

    /* the stick, turned by the camera as retail's own walk does */
    struct nuvec_s stick = { c->obj.pad_dx, 0.0f, c->obj.pad_dz };
    NuVecRotateY(&stick, &stick, GameCam[0].yrot);
    float len = sqrtf(stick.x * stick.x + stick.z * stick.z);
    float sx = 0.0f, sz = 0.0f;
    if (c->obj.pad_speed > 0.0f && len > 0.001f && !c->freeze) {
        sx = stick.x / len;
        sz = stick.z / len;
    }
    float out[6];
    int state = sacj_live_step(sx, sz, (hold & CJ_PAD_CROSS) != 0, (hold & CJ_PAD_L1) != 0,
                               (hold & CJ_PAD_SQUARE) != 0, (hold & CJ_PAD_R1) != 0,
                               (hold & CJ_PAD_R2) != 0, out);
    if (!state) {
        return false;
    }
    c->obj.pos.x = cj.anchor.x + out[0] * per_metre;
    c->obj.pos.y = cj.anchor.y + out[1] * per_metre - bottom;
    c->obj.pos.z = cj.anchor.z + out[2] * per_metre;
    c->obj.mom = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    c->obj.ground = state == 1;
    if (out[3] * out[3] + out[5] * out[5] > 0.25f) {
        c->obj.hdg = (u16)(s32)(atan2f(out[3], out[5]) * 10430.378f);
    }
    *rising = state == 2 && out[4] > 1.0f;
    cj.last_pos = c->obj.pos;
    if (cj.anchor.y - (c->obj.pos.y + bottom) > 15.0f) { /* fell out of the level */
        KillPlayer(&c->obj, 1);
        cj.placed = false;
    }
    return true;
}

/* The pose GTA's own animation system has him in now, in place of the clips above. */
static bool cj_live_pose(struct creature_s *c)
{
    static float q[CJ_MAX_BONES * 4];
    float extra[7];
    if (sacj_live_pose(q, CJ_MAX_BONES, extra) != (int)cj.nbones) {
        return false;
    }
    if (!cj.conj) { /* both are CJ's own data: take the reading that is nearest his idle */
        float same = 0.0f, mirrored = 0.0f;
        for (uint32_t b = 0; b < cj.nbones; b++) {
            const float *a = cj.clip[CJ_IDLE].quat + b * 4, *g = q + b * 4;
            same += fabsf(a[0] * g[0] + a[1] * g[1] + a[2] * g[2] + a[3] * g[3]);
            mirrored += fabsf(-a[0] * g[0] - a[1] * g[1] - a[2] * g[2] + a[3] * g[3]);
        }
        cj.conj = same >= mirrored ? 1 : -1;
        nw_log_warn(NW_LOG_APP, "cj: live pose, as is %.1f, mirrored %.1f of %u", same, mirrored, cj.nbones);
    }
    for (uint32_t b = 0; b < cj.nbones; b++) {
        cj.now[b][0] = q[b * 4] * (float)cj.conj;
        cj.now[b][1] = q[b * 4 + 1] * (float)cj.conj;
        cj.now[b][2] = q[b * 4 + 2] * (float)cj.conj;
        cj.now[b][3] = q[b * 4 + 3];
    }
    memcpy(cj.root_pos, extra, sizeof(cj.root_pos));
    cj.root_pos[0][0] = cj.root_pos[0][1] = 0.0f; /* the engine already moves him: keep the root over his feet */
    c->obj.hdg = (u16)(s32)(-extra[6] * 10430.378f);
    return true;
}

void nw_cj_move(struct creature_s *c, struct nupad_s *pad)
{
    if (!nw_cj_active(c)) {
        cj.last_ns = 0;
        cj.placed = false;
        return;
    }
    Uint64 now = SDL_GetTicksNS();
    bool fresh = !cj.last_ns || now - cj.last_ns > 1000000000u;
    float dt = fresh ? 0.0f : SDL_min((float)(now - cj.last_ns) * 1e-9f, 0.05f);
    cj.last_ns = now;
    if (fresh) {
        cj.last_pos = c->obj.pos;
        cj.anim = -1;
        cj.attack = cj.air = cj.land = cj.idle = cj.speed = 0.0f;
        cj.combo = 0;
        cj.queued = cj.square = false;
        cj.placed = false;
    }
    if (Cursor.menu != -1 && Cursor.menu != 0x1F && Cursor.menu != 0x21 && Cursor.menu != 0x10 && !fresh) {
        float out[6];
        if (cj.placed) sacj_live_step(0.0f, 0.0f, 0, 0, 0, 0, 0, out); /* let go of the stick */
        return; /* a menu holds the game still */
    }
    float height = (c->obj.top - c->obj.bot) * c->obj.SCALE * CJ_HEIGHT;
    float per_metre = height > 0.01f ? height / cj.height : 1.0f;
    u16 hold = pad && !c->freeze ? pad->paddata : 0;
    cj.aiming = (hold & CJ_PAD_R1) != 0;

    struct nuvec_s before = cj.last_pos;
    bool rising = false;
    bool engine = cj_engine(c, hold, per_metre, &rising);

    float dx = c->obj.pos.x - before.x, dz = c->obj.pos.z - before.z;
    cj.last_pos = c->obj.pos;
    if (dt > 0.0f && dx * dx + dz * dz < 1.0f) { /* a warp is not running */
        float v = sqrtf(dx * dx + dz * dz) / dt / per_metre; /* in his own metres a second */
        cj.speed += (v - cj.speed) * SDL_min(dt * 12.0f, 1.0f);
    }

    bool square = (hold & CJ_PAD_SQUARE) != 0 && !(hold & CJ_PAD_CROSS); /* cross + square is the plane's */
    bool pressed = square && !cj.square;
    cj.square = square;
    bool ground = c->obj.ground != 0;
    bool moving = c->obj.pad_speed > 0.0f && cj.speed > 0.3f;
    bool jumping = engine ? rising : c->jump != 0;

    if (pressed) {
        if (cj.attack > 0.0f) {
            cj.queued = true;
        } else {
            cj_punch(moving || !ground, c->crawl != 0);
        }
    }
    if (cj.attack > 0.0f) {
        cj.attack -= dt;
        c->obj.attack = 2; /* what touches him mid-punch is punched */
        if (cj.hit_at > 0.0f && (cj.hit_at -= dt) <= 0.0f) {
            cj_hit(c);
        }
        if (cj.attack <= 0.0f && cj.queued) {
            cj.queued = false;
            cj_punch(moving || !ground, c->crawl != 0);
        }
    }

    if (!ground) {
        cj.air += dt;
    } else if (cj.air > 0.25f) {
        cj.land = cj.clip[CJ_LAND].seconds;
        cj.air = 0.0f;
    } else {
        cj.air = 0.0f;
    }

    bool loop = true;
    float rate = 1.0f;
    if (cj.attack > 0.0f) {
        loop = false;
    } else if (c->slide != 0) {
        cj_play(CJ_ROLL);
        loop = false;
    } else if (!ground && (jumping || cj.air > 0.15f)) {
        cj.combo = 0;
        if (jumping && cj.air < cj.clip[CJ_LAUNCH].seconds) {
            cj_play(CJ_LAUNCH);
            loop = false;
        } else {
            cj_play(cj.air > 0.8f ? CJ_FALL : CJ_GLIDE);
        }
    } else if (c->crawl != 0) {
        if (moving) {
            cj_play(CJ_CROUCH_WALK);
            rate = SDL_clamp(cj.speed / SDL_max(cj.clip[CJ_CROUCH_WALK].speed, 0.1f), 0.6f, 1.6f);
        } else {
            cj_play(CJ_CROUCH);
            loop = false;
        }
    } else if (moving) {
        int anim = c->sprint ? CJ_SPRINT : cj.speed < 3.5f ? CJ_WALK : CJ_RUN;
        cj_play(anim);
        if (cj.clip[anim].speed > 0.1f) { /* feet keep pace with the ground */
            rate = SDL_clamp(cj.speed / cj.clip[anim].speed, 0.6f, 1.6f);
        }
        cj.idle = 0.0f;
        cj.land = 0.0f;
        cj.combo = 0;
    } else if (cj.land > 0.0f) {
        cj.land -= dt;
        cj_play(CJ_LAND);
        loop = false;
    } else {
        cj.idle += dt;
        if (cj.idle > 8.0f && cj.idle < 8.0f + cj.clip[CJ_BORED].seconds) {
            cj_play(CJ_BORED);
        } else {
            if (cj.idle >= 8.0f) cj.idle = 0.0f;
            cj_play(CJ_IDLE);
        }
    }
    cj.t += dt * rate;
    if (cj.blend > 0.0f) cj.blend = SDL_max(cj.blend - dt, 0.0f);
    if (fresh) cj.blend = 0.0f; /* no pose yet to blend from */
    cj_pose(loop);
    if (engine) {
        cj_live_pose(c);
        float v[8];
        if (sacj_live_hud(v)) {
            int ammo = (int)v[6];
            if (ammo < gta.last_ammo && (int)v[4] == 30) {
                cj_shot(c); /* one of GTA's bullets left the gun */
            }
            gta.last_ammo = ammo;
        }
    }
}

/* --- drawing ---------------------------------------------------------------------------------- */

static void cj_material(void)
{
    struct nutex_s tex = { 3, (int)cj.atlas, (int)cj.atlas, 1, (uint8_t *)cj.tex, NULL };
    cj.mtl = NuMtlCreate(1);
    cj.mtl->diffuse.r = cj.mtl->diffuse.g = cj.mtl->diffuse.b = 1.0f;
    cj.mtl->alpha = 1.0f;
    cj.mtl->attrib.cull = 2;
    cj.mtl->attrib.lighting = 2; /* unlit: the shade is in the vertex colour */
    cj.mtl->attrib.filter = 1;
    cj.mtl->tid = NuTexCreate(&tex);
    NuMtlUpdate(cj.mtl);
}

void nw_cj_draw(struct creature_s *c)
{
    if (!nw_cj_active(c) || !cj.last_ns || c->obj.invisible || c->obj.finished != 0 ||
        (c->obj.invincible != 0 && (c->obj.invincible & 3) < 2)) {
        return;
    }
    if (!cj.mtl) cj_material();
    cj_skin();

    float scale = (c->obj.top - c->obj.bot) * c->obj.SCALE * CJ_HEIGHT / cj.height;
    /* His roll goes to his left: turned a quarter, it goes the way he slides. */
    u16 heading = (u16)(c->obj.hdg - (cj.anim == CJ_ROLL ? 0x4000 : 0));
    struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };
    static struct nuvec_s world[CJ_MAX_VERTS];
    static uint8_t shade[CJ_MAX_VERTS];
    for (uint32_t i = 0; i < cj.nverts; i++) {
        struct nuvec_s p = { cj.skin[i].x * scale, cj.skin[i].y * scale, cj.skin[i].z * scale };
        NuVecRotateY(&p, &p, heading);
        world[i] = (struct nuvec_s){ feet.x + p.x, feet.y + p.y, feet.z + p.z };
        const struct nuvec_s *n = &cj.normal[i];
        float len = sqrtf(n->x * n->x + n->y * n->y + n->z * n->z);
        float light = 0.75f + 0.25f * (len > 0.0f ? SDL_clamp(n->y / len * 0.8f + 0.4f, -1.0f, 1.0f) : 0.0f);
        shade[i] = (uint8_t)SDL_clamp(light * 128.0f, 0.0f, 255.0f);
    }
    for (uint32_t first = 0; first < cj.nindices; first += CJ_CHUNK) {
        uint32_t n = SDL_min(cj.nindices - first, (uint32_t)CJ_CHUNK);
        struct rndrstream_s *rs = &cj.mtl->rs;
        NwVuSpriteVertex *v;
        NuRndrStreamAddMtl(rs, cj.mtl);
        NuRndrSetLocalMtx(&numtx_identity, 2);
        nw_rndr_verts(rs, NW_VERTS_TRIS, n, &v);
        for (uint32_t i = first; i < first + n; i++, v++) {
            uint32_t at = cj.index[i];
            memset(v, 0, sizeof(*v));
            v->pos[0] = world[at].x, v->pos[1] = world[at].y, v->pos[2] = world[at].z;
            v->tex[0] = (float)(int)(cj.verts[at].uv[0] * 4096.0f);
            v->tex[1] = (float)(int)(cj.verts[at].uv[1] * 4096.0f);
            v->col[0] = v->col[1] = v->col[2] = shade[at];
            v->col[3] = 0x80;
        }
    }

    float v[8];
    gta_load();
    if (!sacj_live_hud(v)) {
        return;
    }
    int hand = (int)v[7];
    if ((int)v[4] == 30 && gta.ntris && gta.aktex.abgr && hand >= 0 && hand < (int)cj.nbones) {
        if (!gta.mtl) {
            struct nutex_s tex = { 3, gta.aktex.w, gta.aktex.h, 1, gta.aktex.abgr, NULL };
            gta.mtl = NuMtlCreate(1);
            gta.mtl->diffuse.r = gta.mtl->diffuse.g = gta.mtl->diffuse.b = 1.0f;
            gta.mtl->alpha = 1.0f;
            gta.mtl->attrib.cull = 2;
            gta.mtl->attrib.lighting = 2;
            gta.mtl->attrib.filter = 1;
            gta.mtl->tid = NuTexCreate(&tex);
            NuMtlUpdate(gta.mtl);
        }
        struct rndrstream_s *rs = &gta.mtl->rs;
        NwVuSpriteVertex *out;
        NuRndrStreamAddMtl(rs, gta.mtl);
        NuRndrSetLocalMtx(&numtx_identity, 2);
        nw_rndr_verts(rs, NW_VERTS_TRIS, (uint32_t)gta.ntris * 3, &out);
        for (int i = 0; i < gta.ntris * 3; i++, out++) {
            int at = gta.index[i];
            const float *p = gta.pos + at * 3;
            float m[3];
            for (int k = 0; k < 3; k++) { /* the gun sits on the hand bone, as in GTA */
                m[k] = p[0] * cj.bone[hand][0][k] + p[1] * cj.bone[hand][1][k] + p[2] * cj.bone[hand][2][k] +
                       cj.bone[hand][3][k];
            }
            struct nuvec_s q = { (m[0] * cj.frame[0] + m[1] * cj.frame[3] + m[2] * cj.frame[6]) * scale,
                                 (m[0] * cj.frame[1] + m[1] * cj.frame[4] + m[2] * cj.frame[7] - cj.low) * scale,
                                 (m[0] * cj.frame[2] + m[1] * cj.frame[5] + m[2] * cj.frame[8]) * scale };
            NuVecRotateY(&q, &q, heading);
            memset(out, 0, sizeof(*out));
            out->pos[0] = feet.x + q.x, out->pos[1] = feet.y + q.y, out->pos[2] = feet.z + q.z;
            out->tex[0] = (float)(int)(gta.uv[at * 2] * 4096.0f);
            out->tex[1] = (float)(int)(gta.uv[at * 2 + 1] * 4096.0f);
            out->col[0] = out->col[1] = out->col[2] = 128;
            out->col[3] = 0x80;
        }
    }
    gta_hud(v, cj.aiming);
}

void nw_cj_release(void)
{
    gta.mtl = NULL;
    cj.mtl = NULL;
}
