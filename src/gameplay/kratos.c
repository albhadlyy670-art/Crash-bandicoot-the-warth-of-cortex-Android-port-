/* KRATOS mod: a player model loaded from kratos.nwm (made by tools/obj2nwm.py from the player's own
   files; nothing from any game is in this source), a wide melee sweep and an air slam. */
#include "gameplay/kratos.h"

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
extern s32 HitCrates(struct obj_s *obj, s32 destroy);
extern s32 HitCreatures(struct obj_s *obj, s32 destroy, s32 type);

#define K_HEIGHT 1.5f  /* against Crash's own box */
#define K_REACH 1.2f   /* sweep radius, Crash units */
#define K_SLAM 1.8f    /* slam radius */
#define K_CHUNK 3000   /* vertices per draw call */
#define K_MAX_VERTS 24000
#define K_FPS 12.0f

enum { K_IDLE, K_RUN, K_AIR, K_ATTACK, K_CLIPS };

static struct {
    char *root;
    uint8_t *file;
    bool tried;
    uint32_t nverts, clip[K_CLIPS], tw, th;
    const uint8_t *tex;
    const float *uv, *pos;
    struct numtl_s *mtl;
    float attack, anim;
    bool slam, square, triangle;
    Uint64 last;
} k;

void nw_kratos_set_root(const char *root)
{
    SDL_free(k.root);
    k.root = root ? SDL_strdup(root) : NULL;
    k.tried = false;
}

/* The data folder is private on Android, so the player picks the file and it is copied in. */
static SDL_AtomicInt k_picked;

static void SDLCALL k_pick_done(void *user, const char *const *list, int filter)
{
    char *dest = user;
    (void)filter;
    size_t size = 0;
    void *data = list && list[0] ? SDL_LoadFile(list[0], &size) : NULL;
    if (data && size > 32 && memcmp(data, "NWM1", 4) == 0 && SDL_SaveFile(dest, data, size)) {
        SDL_SetAtomicInt(&k_picked, 1);
    } else {
        nw_log_warn(NW_LOG_APP, "kratos: no model picked: %s", SDL_GetError());
    }
    SDL_free(data);
    SDL_free(dest);
}

static void k_pick(const char *dest)
{
    static bool asked; /* once a run */
    if (asked) return;
    asked = true;
    char *copy = SDL_strdup(dest);
    if (copy) SDL_ShowOpenFileDialog(k_pick_done, copy, NULL, NULL, 0, NULL, false);
}

/* "NWM1", nverts, 4 clip lengths, tex w, tex h; texture; uv; positions per frame. */
static bool k_load(void)
{
    if (k.file) return true;
    if (SDL_CompareAndSwapAtomicInt(&k_picked, 1, 0)) k.tried = false;
    if (k.tried || !k.root) return false;
    k.tried = true;
    char path[1024];
    size_t size = 0;
    SDL_snprintf(path, sizeof(path), "%skratos2.nwm", k.root);
    uint8_t *p = SDL_LoadFile(path, &size);
    uint32_t h[7];
    if (!p || size < 32 || memcmp(p, "NWM1", 4) != 0) {
        nw_log_warn(NW_LOG_APP, "kratos: no valid %s", path);
        SDL_free(p);
        k_pick(path);
        return false;
    }
    memcpy(h, p + 4, sizeof(h));
    uint64_t frames = (uint64_t)h[1] + h[2] + h[3] + h[4];
    uint64_t need = 32 + (uint64_t)h[5] * h[6] * 4 + (uint64_t)h[0] * 8 + frames * h[0] * 12;
    if (!h[0] || h[0] % 3 || h[0] > K_MAX_VERTS || !h[1] || h[5] > 2048 || h[6] > 2048 || need != size) {
        nw_log_warn(NW_LOG_APP, "kratos: %s is damaged or too big", path);
        SDL_free(p);
        return false;
    }
    k.file = p;
    k.nverts = h[0];
    memcpy(k.clip, h + 1, sizeof(k.clip));
    k.tw = h[5], k.th = h[6];
    k.tex = p + 32;
    k.uv = (const float *)(k.tex + (size_t)k.tw * k.th * 4);
    k.pos = k.uv + (size_t)k.nverts * 2;
    return true;
}

bool nw_kratos_active(const struct creature_s *c)
{
    return c && c == player && !c->obj.dead && nw_mods_enabled(NW_MOD_KRATOS) &&
           !nw_mods_enabled(NW_MOD_MARIO) && (c->obj.vehicle == -1 || VEHICLECONTROL == 0) && k_load();
}

static void k_hit(const struct creature_s *c, float radius)
{
    struct obj_s hit = c->obj;
    hit.RADIUS = radius;
    hit.SCALE = 1.0f;
    hit.bot = c->obj.bot * c->obj.SCALE - 0.2f;
    hit.top = c->obj.top * c->obj.SCALE + 0.2f;
    hit.attack = 2; /* the spin's bit */
    HitCrates(&hit, 1);
    HitCreatures(&hit, 1, 2);
}

void nw_kratos_move(struct creature_s *c, struct nupad_s *pad)
{
    if (!nw_kratos_active(c)) {
        k.slam = false;
        return;
    }
    u16 hold = pad && !c->freeze ? pad->paddata : 0;
    bool square = (hold & 0x80u) != 0, triangle = (hold & 0x10u) != 0;
    if (square && !k.square && !(hold & 0x40u) && k.attack <= 0.0f) {
        k.attack = 0.35f;
        k_hit(c, K_REACH);
    }
    if (triangle && !k.triangle && !(hold & 0x40u) && !c->obj.ground) {
        k.slam = true;
    }
    if (k.slam) {
        if (c->obj.ground) {
            k.slam = false;
            k.attack = 0.35f;
            k_hit(c, K_SLAM);
        } else {
            c->obj.mom.y = -0.25f;
        }
    }
    k.square = square, k.triangle = triangle;
}

static void k_material(void)
{
    struct nutex_s tex = { 3, (int)k.tw, (int)k.th, 1, (uint8_t *)k.tex, NULL };
    k.mtl = NuMtlCreate(1);
    k.mtl->diffuse.r = k.mtl->diffuse.g = k.mtl->diffuse.b = 1.0f;
    k.mtl->alpha = 1.0f;
    k.mtl->attrib.cull = 2;
    k.mtl->attrib.lighting = 2;
    k.mtl->attrib.filter = 1;
    k.mtl->tid = NuTexCreate(&tex);
    NuMtlUpdate(k.mtl);
}

void nw_kratos_draw(struct creature_s *c)
{
    if (!nw_kratos_active(c) || c->obj.invisible || c->obj.finished != 0 ||
        (c->obj.invincible != 0 && (c->obj.invincible & 3) < 2)) {
        return;
    }
    if (!k.mtl) k_material();

    Uint64 now = SDL_GetTicksNS();
    float dt = SDL_min((float)(now - k.last) * 1e-9f, 0.1f);
    k.last = now;
    k.anim += dt * K_FPS;
    if (k.attack > 0.0f) k.attack -= dt;

    int clip = k.attack > 0.0f ? K_ATTACK : !c->obj.ground ? K_AIR : c->obj.pad_speed > 0.0f ? K_RUN : K_IDLE;
    if (!k.clip[clip]) clip = K_IDLE;
    uint32_t frame = (uint32_t)k.anim % k.clip[clip];
    for (int i = 0; i < clip; i++) frame += k.clip[i];
    const float *pos = k.pos + (size_t)frame * k.nverts * 3;

    float scale = (c->obj.top - c->obj.bot) * c->obj.SCALE * K_HEIGHT;
    struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };

    for (uint32_t first = 0; first < k.nverts; first += K_CHUNK) {
        uint32_t n = SDL_min(k.nverts - first, (uint32_t)K_CHUNK);
        struct rndrstream_s *rs = &k.mtl->rs;
        NwVuSpriteVertex *v;
        NuRndrStreamAddMtl(rs, k.mtl);
        NuRndrSetLocalMtx(&numtx_identity, 2);
        nw_rndr_verts(rs, NW_VERTS_TRIS, n, &v);
        for (uint32_t i = first; i < first + n; i++, v++) {
            memset(v, 0, sizeof(*v));
            struct nuvec_s p = { pos[i * 3] * scale, pos[i * 3 + 1] * scale, pos[i * 3 + 2] * scale };
            NuVecRotateY(&p, &p, c->obj.hdg);
            v->pos[0] = feet.x + p.x, v->pos[1] = feet.y + p.y, v->pos[2] = feet.z + p.z;
            v->tex[0] = (float)(int)(k.uv[i * 2] * 4096.0f);
            v->tex[1] = (float)(int)(k.uv[i * 2 + 1] * 4096.0f);
            v->col[0] = v->col[1] = v->col[2] = v->col[3] = 0x80;
        }
    }
}
