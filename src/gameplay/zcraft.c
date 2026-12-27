/* ZALITH CRAFT mod: Minecraft 1.14.4, running in ZalithLauncher, moves Crash. Two blocks are one
   Crash unit. Movement only: Minecraft does not know the level's shape yet. */
#include "gameplay/zcraft.h"

#include <SDL3/SDL.h>
#include <math.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"

#ifdef __ANDROID__
#include "platform/zclink.h"
#endif

/* Declared by no header. */
extern s32 Level, VEHICLECONTROL;
extern struct cammtx_s GameCam[];
extern struct cursor_s Cursor;
extern s32 warp_level, last_hub;
extern f32 tumble_time, tumble_duration, vtog_time, vtog_duration;

#define WARP_ROOM 0x25
#define PER_UNIT 2.0f
#define BASE_Y 128.0f
#define TICK (1.0f / 20.0f)

#ifdef __ANDROID__
static struct {
    bool made, jump;
    int level;
    float origin_y, acc, yaw;
    Uint64 last_ns;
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

void nw_zc_off(void)
{
#ifdef __ANDROID__
    z.made = false;
#endif
}

void nw_zc_move(struct creature_s *c, struct nupad_s *pad)
{
#ifdef __ANDROID__
    nw_zc_link_start();
    if (nw_zc_link_state() != 2 || scripted(c) || held()) {
        z.made = false; /* Crash plays as usual until Minecraft answers */
        return;
    }
    Uint64 now = SDL_GetTicksNS();
    float dt = SDL_min((float)(now - z.last_ns) * 1e-9f, 0.1f);
    z.last_ns = now;
    if (z.made) { /* restarted or warped */
        float x = c->obj.pos.x - z.last_pos.x, y = c->obj.pos.y - z.last_pos.y, w = c->obj.pos.z - z.last_pos.z;
        z.made = z.level == Level && x * x + y * y + w * w <= 4.0f;
    }
    if (!z.made) {
        struct nuvec_s feet = { c->obj.pos.x, c->obj.pos.y + c->obj.bot * c->obj.SCALE, c->obj.pos.z };
        z.level = Level;
        z.origin_y = feet.y;
        z.feet = z.prev = feet;
        z.acc = 0.0f;
        z.jump = false;
        nw_zc_link_place(feet.x * PER_UNIT, BASE_Y, feet.z * PER_UNIT);
        z.made = true;
    }
    u32 hold = pad && !c->freeze ? pad->paddata : 0;
    z.jump |= (hold & 0x40u) != 0; /* cross; R2 sprints, circle sneaks */
    z.acc += dt;
    for (int n = 0; n < 2 && z.acc >= TICK; n++) {
        z.acc -= TICK;
        struct nuvec_s stick = { c->obj.pad_dx, 0.0f, c->obj.pad_dz };
        NuVecRotateY(&stick, &stick, GameCam[0].yrot);
        float forward = 0.0f;
        if (c->obj.pad_speed > 0.0f && stick.x * stick.x + stick.z * stick.z > 0.000001f) {
            forward = 1.0f;
            z.yaw = atan2f(-stick.x, stick.z) * 57.29578f;
        }
        float out[4];
        if (!nw_zc_link_tick(forward, z.yaw, z.jump || (hold & 0x40u), (hold & 0x02u) != 0, (hold & 0x20u) != 0,
                             out)) {
            z.made = false;
            return;
        }
        z.jump = false;
        z.prev = z.feet;
        z.feet = (struct nuvec_s){ out[0] / PER_UNIT, (out[1] - BASE_Y) / PER_UNIT + z.origin_y, out[2] / PER_UNIT };
        c->obj.ground = out[3] != 0.0f;
    }
    z.acc = SDL_min(z.acc, TICK);
    float t = SDL_clamp(z.acc / TICK, 0.0f, 1.0f);
    c->obj.pos.x = z.prev.x + (z.feet.x - z.prev.x) * t;
    c->obj.pos.y = z.prev.y + (z.feet.y - z.prev.y) * t - c->obj.bot * c->obj.SCALE;
    c->obj.pos.z = z.prev.z + (z.feet.z - z.prev.z) * t;
    c->obj.mom.x = (z.feet.x - z.prev.x) / 3.0f;
    c->obj.mom.y = (z.feet.y - z.prev.y) / 3.0f;
    c->obj.mom.z = (z.feet.z - z.prev.z) / 3.0f;
    c->obj.hdg = (u16)(s32)(atan2f(-sinf(z.yaw / 57.29578f), cosf(z.yaw / 57.29578f)) * 10430.378f);
    z.last_pos = c->obj.pos;
#else
    (void)c, (void)pad;
#endif
}
