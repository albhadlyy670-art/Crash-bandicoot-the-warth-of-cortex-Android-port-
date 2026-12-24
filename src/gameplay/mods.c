/* The port's own gameplay mods: mods.toml beside settings.toml, and the screen in the title menu. */
#include "gameplay/mods.h"

#include <SDL3/SDL.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "game/vehicle.h"
#include "nu3d/nuhgobj.h"
#include "nucore/nucoretypes.h"
#include "nucore/nufile.h"
#include "nu3d/nucamera.h"
#include "numath/numtx.h"
#include "nups2/ps2ctl.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "port/heap.h"

/* No header carries it; creature.c and edai.c declare it the same way. */
void NuHGobjRndr(struct NUHGOBJ_s *hobj, struct numtx_s *mtx, s32 nlayers, short *layer);

/* Declared by no header, or not for the port. */
extern struct creature_s *player;
extern struct panelcount_s plr_lives;
extern s32 ExtraMoves, VEHICLECONTROL, GameMode, Level, new_mode, new_level, LivesLost;
extern struct game_s Game; /* where a lost life is counted too */
extern struct GLIDERSTRUCT PlayerGlider;
extern struct NEWBUGGY PlayerAtlas;
extern struct cammtx_s GameCam[];
extern struct nucamera_s *pNuCam;
void ResetAtlas(struct creature_s *c);
void GliderCam(struct cammtx_s *cam);
void NuCameraSet(struct nucamera_s *cam);
void NuQuatToMtx(struct nuquat_s *q, struct numtx_s *m);
u16 NuAtan2D(float x, float z);
extern f32 Level_GliderSpeed, Level_GliderRadius, Level_GliderCentreX, Level_GliderCentreZ,
    Level_GliderCeiling, Level_GliderCurrentCeiling, Level_GliderFloor, Level_DeadTime;

#define NW_MODS_MOON_FALL 0.45f /* of retail's falling speed, every frame */
#define NW_MODS_LIVES 99

/* Noclip: the pad's own speed, twice over, and this much a frame up or down. */
#define NW_MODS_NOCLIP_SPEED 2.0f
#define NW_MODS_NOCLIP_STEP 0.25f

/* The plane: retail's glider, in a level that never set its bounds up. */
#define NW_MODS_PLANE_SPEED 16.0f
#define NW_MODS_PLANE_LIFT 2.0f
#define NW_MODS_PLANE_RADIUS 100000.0f /* never far enough out to be forced back */
#define NW_MODS_PLANE_CEILING 200.0f
#define NW_MODS_PLANE_FLOOR 4000.0f /* only stops the pitch clamp, not the flight */
#define NW_MODS_DEGREES (360.0f / 65536.0f) /* retail's angle units to the glider's */

#define NW_MODS_TRIANGLE 0x10u
#define NW_MODS_CROSS 0x40u
#define NW_MODS_SQUARE 0x80u

/* The plane's body, from chars.dat, only where the level did not load it (its own model list). */
#define NW_MODS_PLANE_BYTES 0x200000u
#define NW_MODS_PLANE_LIFT_DEGREES 15.0f /* DrawGlider's tilt for every level but the tornado and Crashteroids */
#define NW_MODS_PLANE_RAD (32768.0f / 180.0f)

static const struct {
    const char *key;
    const char *name;
} nw_mods_def[NW_MODS_COUNT] = {
    { "moon_jump", "MOON JUMP" },
    { "super_moves", "SUPER MOVES" },
    { "infinite_lives", "INFINITE LIVES" },
    { "noclip", "NOCLIP" },
    { "plane", "PLANE" },
    { "atlas", "ATLAS BALL" },
};

static bool nw_mods_on[NW_MODS_COUNT];
static char *nw_mods_root;

/* ExtraMoves is retail's own switch (game.c's debug menu); it is never saved in the game's save. */
static void nw_mods_apply(void)
{
    ExtraMoves = nw_mods_on[NW_MOD_SUPER_MOVES] ? 1 : 0;
}

int nw_mods_count(void)
{
    return NW_MODS_COUNT;
}

const char *nw_mods_name(int mod)
{
    return mod >= 0 && mod < NW_MODS_COUNT ? nw_mods_def[mod].name : "";
}

bool nw_mods_enabled(int mod)
{
    return mod >= 0 && mod < NW_MODS_COUNT && nw_mods_on[mod];
}

static char *nw_mods_path(void)
{
    char *path = NULL;
    if (nw_mods_root && SDL_asprintf(&path, "%s%s", nw_mods_root, NW_PATHS_MODS) < 0) {
        path = NULL;
    }
    return path;
}

void nw_mods_load(const char *root)
{
    SDL_free(nw_mods_root);
    nw_mods_root = root ? SDL_strdup(root) : NULL;
    for (int m = 0; m < NW_MODS_COUNT; m++) {
        nw_mods_on[m] = false;
    }
    char *path = nw_mods_path();
    size_t size = 0;
    char *text = path ? SDL_LoadFile(path, &size) : NULL;
    SDL_free(path);
    for (char *line = text; line && *line;) {
        char *next = SDL_strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        char *eq = SDL_strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *key = line, *value = eq + 1;
            while (*key == ' ' || *key == '\t') key++;
            char *end = (char *)key + SDL_strlen(key);
            while (end > key && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = '\0';
            while (*value == ' ' || *value == '\t') value++;
            for (int m = 0; m < NW_MODS_COUNT; m++) {
                if (SDL_strcmp(key, nw_mods_def[m].key) == 0) {
                    nw_mods_on[m] = SDL_strncmp(value, "true", 4) == 0 || value[0] == '1';
                }
            }
        }
        line = next;
    }
    SDL_free(text);
    nw_mods_apply();
}

bool nw_mods_save(void)
{
    char *path = nw_mods_path();
    if (!path) {
        return false;
    }
    char text[320];
    size_t len = (size_t)SDL_snprintf(text, sizeof(text), "# CrashWOC mods: title menu, MODS\n");
    for (int m = 0; m < NW_MODS_COUNT && len < sizeof(text); m++) {
        len += (size_t)SDL_snprintf(text + len, sizeof(text) - len, "%s = %s\n", nw_mods_def[m].key,
                                   nw_mods_on[m] ? "true" : "false");
    }
    bool ok = SDL_SaveFile(path, text, SDL_strlen(text));
    if (!ok) {
        nw_log_warn(NW_LOG_APP, "mods: %s: %s", path, SDL_GetError());
    }
    SDL_free(path);
    return ok;
}

void nw_mods_toggle(int mod)
{
    if (mod < 0 || mod >= NW_MODS_COUNT) {
        return;
    }
    nw_mods_on[mod] = !nw_mods_on[mod];
    nw_mods_apply();
    nw_mods_save();
}

/* --- the two vehicles the mods lend Crash, and the state retail had before each ------------------- */

/* The creatures' own models, out of chars.dat, for the levels whose model list never loaded them. */
#define NW_MODS_PLANE_CHARACTER 0x36
#define NW_MODS_ATLAS_CHARACTER 0x53
#define NW_MODS_PLANE_BYTES 0x200000u
#define NW_MODS_ATLAS_BYTES 0x200000u
#define NW_MODS_PLANE_LIFT_DEGREES 15.0f /* DrawGlider's tilt for every level but the tornado and Crashteroids */
#define NW_MODS_PLANE_RAD (32768.0f / 180.0f)

/* What retail handed the creature before a mod put him in a vehicle, to hand back on the way out. */
static struct {
    struct NEWBUGGY *buggy;
    s32 vehicle, control, invincible;
    f32 bot, top, scale, obj_scale;
    u32 flags;
} nw_mods_from;

static struct {
    bool noclip_saved;      /* pos and mom recorded before retail's move */
    bool combo_square;      /* cross + square held last frame */
    bool combo_triangle;    /* cross + triangle held last frame */
    int ride;               /* NW_MODS_RIDE_*, the vehicle he is in */
    short lives;
    s32 new_mode, new_level, lives_lost, game_lives;
    struct nuvec_s pos, mom;
    struct {
        struct NUHGOBJ_s *obj;
        void *buf;
        bool tried;
    } body[2];
} nw_mods;

enum { NW_MODS_RIDE_NONE, NW_MODS_RIDE_PLANE, NW_MODS_RIDE_ATLAS };

/* Retail draws a vehicle from the level's own model list; most levels never load one, so here the
   same file comes out of chars.dat once, into a buffer the port's loader can count. */
static struct NUHGOBJ_s *nw_mods_body(int ride, int character, unsigned bytes)
{
    if (nw_mods.body[ride].obj || nw_mods.body[ride].tried) {
        return nw_mods.body[ride].obj;
    }
    nw_mods.body[ride].tried = true;
    if (!(nw_mods.body[ride].buf = SDL_malloc(bytes))) {
        return NULL;
    }
    nw_load_buffer(nw_mods.body[ride].buf, bytes); /* NuGHGRead loads without a size */
    char name[64];
    SDL_snprintf(name, sizeof(name), "chars\\%s\\%s.ghg", CData[character].path, CData[character].file);
    union variptr_u buf = { .charptr = nw_mods.body[ride].buf };
    struct nudathdr_s *dat = NuDatOpen("chars.dat", NULL, NULL);
    NuDatSet(dat);
    nw_mods.body[ride].obj = NuGHGRead(&buf, name);
    NuDatSet(NULL);
    if (dat) {
        NuDatClose(dat);
    }
    if (!nw_mods.body[ride].obj) {
        nw_log_warn(NW_LOG_APP, "mods: %s did not load: the vehicle goes without a body", name);
    }
    return nw_mods.body[ride].obj;
}

/* These levels have their own plane game, and their own plane: no take-off there. */
static bool nw_mods_flies(void)
{
    return Level == 0xD || Level == 0x12 || Level == 0x18 || Level == 0x1A || Level == 0x24 || Level == 0x25;
}

static void nw_mods_ride_begin(struct creature_s *c, int ride)
{
    nw_mods_from.buggy = c->Buggy;
    nw_mods_from.vehicle = c->obj.vehicle;
    nw_mods_from.control = VEHICLECONTROL;
    nw_mods_from.invincible = c->obj.invincible;
    nw_mods_from.bot = c->obj.bot;
    nw_mods_from.top = c->obj.top;
    nw_mods_from.scale = c->obj.scale;
    nw_mods_from.obj_scale = c->obj.SCALE;
    nw_mods_from.flags = c->obj.flags;
    nw_mods.ride = ride;
}

static void nw_mods_ride_end(struct creature_s *c)
{
    c->Buggy = nw_mods_from.buggy;
    c->obj.vehicle = nw_mods_from.vehicle;
    VEHICLECONTROL = nw_mods_from.vehicle == -1 ? 0 : nw_mods_from.control; /* walking again, unless the level had him in something */
    c->obj.invincible = nw_mods_from.invincible;
    c->obj.bot = nw_mods_from.bot;
    c->obj.top = nw_mods_from.top;
    c->obj.scale = nw_mods_from.scale;
    c->obj.SCALE = nw_mods_from.obj_scale;
    c->obj.flags = (c->obj.flags & ~1u) | (nw_mods_from.flags & 1u);
    c->obj.mom.x = c->obj.mom.y = c->obj.mom.z = 0.0f;
    nw_mods.ride = NW_MODS_RIDE_NONE;
}

/* Held every frame of a ride: retail's invincibility, at a value whose low bits keep him drawn
   (DrawCreatures hides 0 and 1), so nothing in the level can take a life while he rides. */
#define NW_MODS_INVINCIBLE 3

static bool nw_mods_lost_mode(void)
{
    return new_mode != nw_mods.new_mode || new_level != nw_mods.new_level;
}

/* The life retail spent and the restart it asked for, given back: the ride goes on. */
static void nw_mods_lives_back(void)
{
    new_mode = nw_mods.new_mode;
    new_level = nw_mods.new_level;
    plr_lives.count = nw_mods.lives;
    LivesLost = nw_mods.lives_lost;
    Game.lives = nw_mods.game_lives;
}

/* --- the plane ------------------------------------------------------------------------------- */

/* The glider is retail's, but every flying level sets these up in its own reset; here the level
   around the player becomes the bubble: no force turn, and a ceiling he cannot reach. */
static void nw_mods_plane_take_off(struct creature_s *c)
{
    struct nuvec_s pos = c->obj.pos;

    pos.y += NW_MODS_PLANE_LIFT;
    nw_mods_ride_begin(c, NW_MODS_RIDE_PLANE);
    SDL_memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = c;
    PlayerGlider.Position = pos;
    PlayerGlider.OldPosition = pos;
    PlayerGlider.AngleY = (f32)c->obj.hdg * NW_MODS_DEGREES;
    PlayerGlider.CamAngleY = PlayerGlider.AngleY;
    PlayerGlider.HitPoints = 100;
    PlayerGlider.TargetSpeed = -NW_MODS_PLANE_SPEED;
    for (int i = 0; i < 16; i++) {
        PlayerGlider.LocatorList[i] = 0x7F;
    }
    Level_GliderSpeed = NW_MODS_PLANE_SPEED;
    Level_GliderRadius = NW_MODS_PLANE_RADIUS;
    Level_GliderCentreX = pos.x;
    Level_GliderCentreZ = pos.z;
    Level_GliderCeiling = pos.y + NW_MODS_PLANE_CEILING;
    Level_GliderCurrentCeiling = Level_GliderCeiling;
    Level_GliderFloor = pos.y - NW_MODS_PLANE_FLOOR;
    Level_DeadTime = 8.0f;
    /* The plane's own box, the way InitGlider sets it from this special's data. */
    c->obj.bot = CData[NW_MODS_PLANE_CHARACTER].min.y;
    c->obj.top = CData[NW_MODS_PLANE_CHARACTER].max.y;
    c->obj.scale = c->obj.SCALE = 1.0f;
    c->obj.invincible = NW_MODS_INVINCIBLE;
    c->obj.vehicle = NW_MODS_PLANE_CHARACTER;
    c->obj.flags |= 1; /* DrawCreatures' vehicle branch, as the flying levels have it */
    c->Buggy = (struct NEWBUGGY *)&PlayerGlider;
    VEHICLECONTROL = 1;
    nw_mods_body(NW_MODS_RIDE_PLANE, NW_MODS_PLANE_CHARACTER, NW_MODS_PLANE_BYTES);
    nw_log_warn(NW_LOG_APP, "mods: plane up at %.1f %.1f %.1f (level %d)", pos.x, pos.y, pos.z, (int)Level);
}

static void nw_mods_plane_land(struct creature_s *c)
{
    c->obj.pos = PlayerGlider.Position;
    nw_mods_ride_end(c);
}

/* The body retail could not find, under the player's own Crash, at the glider's own angles. */
static void nw_mods_plane_draw(void)
{
    struct NUHGOBJ_s *body = nw_mods.body[NW_MODS_RIDE_PLANE].obj;
    if (!body || CRemap[NW_MODS_PLANE_CHARACTER] != -1) {
        return; /* no body, or this level had the plane already */
    }
    struct numtx_s m;
    NuMtxSetRotationZ(&m, (s32)(PlayerGlider.TiltZ * NW_MODS_PLANE_RAD));
    NuMtxRotateX(&m, (s32)((PlayerGlider.TiltX + NW_MODS_PLANE_LIFT_DEGREES) * NW_MODS_PLANE_RAD));
    NuMtxRotateY(&m, (s32)(PlayerGlider.AngleY * NW_MODS_PLANE_RAD));
    NuMtxTranslate(&m, &PlayerGlider.Position);
    NuHGobjRndr(body, &m, 1, NULL);
}

/* ExplodeGlider, instead of retail: the mods' plane is not retail's, and nothing takes it. */
bool nw_mods_plane_safe(struct GLIDERSTRUCT *glider)
{
    return nw_mods.ride == NW_MODS_RIDE_PLANE && glider == &PlayerGlider;
}

/* --- the atlasphere --------------------------------------------------------------------------- */

/* ResetAtlas brings the ball up at his feet with its trail and health; the level's own ball levels
   keep their game because take-off wants him on foot. */
static void nw_mods_atlas_enter(struct creature_s *c)
{
    nw_mods_ride_begin(c, NW_MODS_RIDE_ATLAS);
    ResetAtlas(c);
    c->obj.invincible = NW_MODS_INVINCIBLE;
    c->obj.flags |= 1;
    VEHICLECONTROL = 1;
    nw_mods_body(NW_MODS_RIDE_ATLAS, NW_MODS_ATLAS_CHARACTER, NW_MODS_ATLAS_BYTES);
    nw_log_warn(NW_LOG_APP, "mods: atlasphere at %.1f %.1f %.1f (level %d)", c->obj.pos.x, c->obj.pos.y,
                c->obj.pos.z, (int)Level);
}

static void nw_mods_atlas_leave(struct creature_s *c)
{
    nw_mods_ride_end(c);
}

/* DrawAtlas, instead of retail: its own model where the level has none, since the level's atlas
   index is not ours to trust. */
bool nw_mods_draw_atlas(struct creature_s *c)
{
    if (nw_mods.ride != NW_MODS_RIDE_ATLAS || c != player) {
        return false;
    }
    struct NUHGOBJ_s *body = nw_mods.body[NW_MODS_RIDE_ATLAS].obj;
    if (!body) {
        return true; /* no body to draw beats retail's stray one */
    }
    struct numtx_s m;
    NuQuatToMtx(&PlayerAtlas.rotquat, &m);
    NuMtxTranslate(&m, &PlayerAtlas.ball_pos);
    NuHGobjRndr(body, &m, 1, NULL);
    return true;
}

/* --- the frame hooks ------------------------------------------------------------------------- */

/* DrawCreatures, after retail: the vehicle body the level did not load. */
void nw_mods_draw(void)
{
    if (nw_mods.ride == NW_MODS_RIDE_PLANE) {
        nw_mods_plane_draw();
    }
}

/* MoveGameCamera, instead of retail: while the plane is up, the glider's own chase camera -
   retail's case 0xE and Finish, which the walking camera would otherwise overwrite. */
bool nw_mods_camera(struct cammtx_s *cam)
{
    if (nw_mods.ride != NW_MODS_RIDE_PLANE || cam != &GameCam[0]) {
        return false;
    }
    GliderCam(cam);
    cam->vX.x = cam->m._00;
    cam->vX.y = cam->m._01;
    cam->vX.z = cam->m._02;
    cam->vY.x = cam->m._10;
    cam->vY.y = cam->m._11;
    cam->vY.z = cam->m._12;
    cam->vZ.x = cam->m._20;
    cam->vZ.y = cam->m._21;
    cam->vZ.z = cam->m._22;
    pNuCam->mtx = cam->m;
    NuCameraSet(pNuCam);
    if (player && player->used) {
        cam->hdg_to_player = (u16)NuAtan2D(player->obj.pos.x - cam->pos.x, player->obj.pos.z - cam->pos.z);
    }
    return true;
}

/* MovePlayer, before retail: the frame's start, and the vehicle branch it will not take on its own.
   Only the local player: the co-op partner moves from this phone's wire, not from a pad. */
void nw_mods_pre(struct creature_s *c)
{
    if (!c || c != player) {
        return;
    }
    nw_mods.noclip_saved = false;
    nw_mods.lives = plr_lives.count;
    nw_mods.new_mode = new_mode;
    nw_mods.new_level = new_level;
    nw_mods.lives_lost = LivesLost;
    nw_mods.game_lives = Game.lives;
    if (nw_mods.ride != NW_MODS_RIDE_NONE) {
        /* No level bit says "vehicle" here, so retail would drop back to walking, and its damage
           would take a life the level never gave him: hold both while he rides. */
        VEHICLECONTROL = 1;
        c->obj.invincible = NW_MODS_INVINCIBLE;
    } else if (nw_mods_on[NW_MOD_NOCLIP]) {
        nw_mods.pos = c->obj.pos;
        nw_mods.mom = c->obj.mom;
        nw_mods.noclip_saved = true;
    }
}

static void nw_mods_plane_frame(struct creature_s *c, bool land_pressed)
{
    c->obj.invincible = NW_MODS_INVINCIBLE; /* retail counts it down every frame */
    /* Scenery, or out of hit points: retail would blow the plane up and start the level again.
       Both are undone and the plane flies on through, so the air is his to fly in. */
    if (PlayerGlider.Dead != 0 || PlayerGlider.TerminalDive != 0 || nw_mods_lost_mode()) {
        nw_mods_lives_back();
        PlayerGlider.Dead = 0;
        PlayerGlider.TerminalDive = 0;
    }
    if (PlayerGlider.HitPoints < 100) {
        PlayerGlider.HitPoints = 100;
    }
    if (land_pressed) {
        nw_mods_plane_land(c);
    }
}

static void nw_mods_atlas_frame(struct creature_s *c, bool leave_pressed)
{
    c->obj.invincible = NW_MODS_INVINCIBLE;
    if (c->obj.dead != 0 || c->obj.vehicle != NW_MODS_ATLAS_CHARACTER || nw_mods_lost_mode()) {
        nw_mods_lives_back();
        c->obj.dead = 0;
        nw_mods_atlas_leave(c);
    } else if (leave_pressed) {
        nw_mods_atlas_leave(c);
    }
}

/* MovePlayer, after retail. */
void nw_mods_move(struct creature_s *c, struct nupad_s *pad)
{
    u16 hold = pad ? pad->paddata : 0;
    bool square_combo = (hold & (NW_MODS_CROSS | NW_MODS_SQUARE)) == (NW_MODS_CROSS | NW_MODS_SQUARE);
    bool triangle_combo = (hold & (NW_MODS_CROSS | NW_MODS_TRIANGLE)) == (NW_MODS_CROSS | NW_MODS_TRIANGLE);
    bool square_pressed = square_combo && !nw_mods.combo_square;
    bool triangle_pressed = triangle_combo && !nw_mods.combo_triangle;

    if (!c || c != player) {
        return; /* the co-op partner moves from the other phone's wire */
    }
    nw_mods.combo_square = square_combo;
    nw_mods.combo_triangle = triangle_combo;

    if (nw_mods.ride == NW_MODS_RIDE_PLANE) {
        nw_mods_plane_frame(c, square_pressed);
        return;
    }
    if (nw_mods.ride == NW_MODS_RIDE_ATLAS) {
        nw_mods_atlas_frame(c, triangle_pressed);
        return;
    }

    /* On foot: no vehicle of his own, or one the level stamped on him while retail has him walking. */
    if (!c->obj.dead && (c->obj.vehicle == -1 || VEHICLECONTROL == 0)) {
        if (square_pressed && nw_mods_on[NW_MOD_PLANE] && Level > 0 && !nw_mods_flies()) {
            nw_mods_plane_take_off(c);
            return;
        }
        if (triangle_pressed && nw_mods_on[NW_MOD_ATLAS] && Level > 0) {
            nw_mods_atlas_enter(c);
            return;
        }
    }

    /* Noclip: undo everything retail's move did with the frame's start, then walk the pad there.
       pad_speed is retail's own per-frame walk, so the same scale is a walk at this multiplier. */
    if (nw_mods_on[NW_MOD_NOCLIP] && nw_mods.noclip_saved) {
        f32 speed = c->obj.pad_speed > 0.0f ? c->obj.pad_speed * NW_MODS_NOCLIP_SPEED : 0.0f;
        c->obj.pos = nw_mods.pos;
        c->obj.pos.x += c->obj.pad_dx * speed;
        c->obj.pos.z += c->obj.pad_dz * speed;
        if (hold & NW_MODS_CROSS) {
            c->obj.pos.y += NW_MODS_NOCLIP_STEP;
        }
        if (hold & NW_MODS_SQUARE) {
            c->obj.pos.y -= NW_MODS_NOCLIP_STEP;
        }
        c->obj.mom.x = c->obj.mom.y = c->obj.mom.z = 0.0f;
        nw_mods.noclip_saved = false;
    }

    if (nw_mods_on[NW_MOD_MOON_JUMP] && c->obj.vehicle == -1 && !c->obj.ground && !c->obj.dangle &&
        !c->obj.dead && c->obj.mom.y < 0.0f) {
        c->obj.mom.y *= NW_MODS_MOON_FALL;
    }
    if (nw_mods_on[NW_MOD_INFINITE_LIVES] && plr_lives.count < NW_MODS_LIVES) {
        plr_lives.count = NW_MODS_LIVES;
        plr_lives.draw = NW_MODS_LIVES;
    }
}
