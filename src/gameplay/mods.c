/* The port's own gameplay mods: mods.toml beside settings.toml, and the screen in the title menu. */
#include "gameplay/mods.h"

#include <SDL3/SDL.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "game/vehicle.h"
#include "nu3d/nuhgobj.h"
#include "nucore/nucoretypes.h"
#include "nucore/nufile.h"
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

#define NW_MODS_CROSS 0x40u
#define NW_MODS_SQUARE 0x80u

/* The plane's body, from chars.dat, only where the level did not load it (its own model list). */
#define NW_MODS_PLANE_BYTES 0x200000u
#define NW_MODS_PLANE_LIFT_DEGREES 15.0f /* DrawGlider's tilt for every level but the tornado and Crashteroids */
#define NW_MODS_PLANE_RAD (32768.0f / 180.0f)

/* Levels that already fly their own plane, and the hub: no take-off there. */
static bool nw_mods_flies(void)
{
    return Level == 0xD || Level == 0x12 || Level == 0x18 || Level == 0x1A || Level == 0x24 || Level == 0x25;
}

static const struct {
    const char *key;
    const char *name;
} nw_mods_def[NW_MODS_COUNT] = {
    { "moon_jump", "MOON JUMP" },
    { "super_moves", "SUPER MOVES" },
    { "infinite_lives", "INFINITE LIVES" },
    { "noclip", "NOCLIP" },
    { "plane", "PLANE" },
};

static bool nw_mods_on[NW_MODS_COUNT];
static char *nw_mods_root;

static struct {
    bool flying, combo_was, saved, body_tried;
    struct NUHGOBJ_s *body;
    void *body_buf;
    struct nuvec_s pos, mom;
    short lives;
    s32 new_mode, new_level, lives_lost, game_lives;
} nw_mods;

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
    if (mod == NW_MOD_NOCLIP && !nw_mods_on[mod] && nw_mods.saved) {
        nw_mods.saved = false;
    }
    nw_mods_apply();
    nw_mods_save();
}

static void nw_mods_plane_body(void);

/* The glider is retail's, but every flying level sets these up in its own reset; here the level
   around the player becomes the bubble: no force turn, and a ceiling he cannot reach. */
static void nw_mods_plane_take_off(struct creature_s *c)
{
    struct nuvec_s pos = c->obj.pos;

    pos.y += NW_MODS_PLANE_LIFT;
    SDL_memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = c;
    PlayerGlider.Position = pos;
    PlayerGlider.OldPosition = pos;
    PlayerGlider.AngleY = (f32)c->obj.hdg * NW_MODS_DEGREES;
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
    c->obj.bot = CData[0x36].min.y;
    c->obj.top = CData[0x36].max.y;
    c->obj.scale = c->obj.SCALE = 1.0f;
    c->obj.vehicle = 0x36;
    c->obj.flags |= 1; /* DrawCreatures' vehicle branch, as the flying levels have it */
    c->Buggy = (struct NEWBUGGY *)&PlayerGlider;
    VEHICLECONTROL = 1;
    nw_mods_plane_body();
    nw_mods.flying = true;
    nw_log_warn(NW_LOG_APP, "mods: plane up at %.1f %.1f %.1f (level %d)", pos.x, pos.y, pos.z, (int)Level);
}

/* Retail draws the plane from the level's own model list; most levels never load one, so here the
   same file comes out of chars.dat once, into a buffer the port's loader can count. */
static void nw_mods_plane_body(void)
{
    if (nw_mods.body || nw_mods.body_tried) {
        return;
    }
    nw_mods.body_tried = true;
    if (!(nw_mods.body_buf = SDL_malloc(NW_MODS_PLANE_BYTES))) {
        return;
    }
    nw_load_buffer(nw_mods.body_buf, NW_MODS_PLANE_BYTES); /* NuGHGRead loads without a size */
    char name[64];
    SDL_snprintf(name, sizeof(name), "chars\\%s\\%s.ghg", CData[0x36].path, CData[0x36].file);
    union variptr_u buf = { .charptr = nw_mods.body_buf };
    struct nudathdr_s *dat = NuDatOpen("chars.dat", NULL, NULL);
    NuDatSet(dat);
    nw_mods.body = NuGHGRead(&buf, name);
    NuDatSet(NULL);
    if (dat) {
        NuDatClose(dat);
    }
    if (!nw_mods.body) {
        nw_log_warn(NW_LOG_APP, "mods: %s did not load: the plane flies without a body", name);
    }
}

/* DrawCreatures, after retail: the body retail could not find, under the player's own Crash. */
void nw_mods_draw_plane(void)
{
    if (!nw_mods.flying || !nw_mods.body || CRemap[0x36] != -1) {
        return; /* not flying, no body, or this level had the plane already */
    }
    struct numtx_s m;
    NuMtxSetRotationZ(&m, (s32)(PlayerGlider.TiltZ * NW_MODS_PLANE_RAD));
    NuMtxRotateX(&m, (s32)((PlayerGlider.TiltX + NW_MODS_PLANE_LIFT_DEGREES) * NW_MODS_PLANE_RAD));
    NuMtxRotateY(&m, (s32)(PlayerGlider.AngleY * NW_MODS_PLANE_RAD));
    NuMtxTranslate(&m, &PlayerGlider.Position);
    NuHGobjRndr(nw_mods.body, &m, 1, NULL);
}

static void nw_mods_plane_land(struct creature_s *c)
{
    u32 character = (u32)c->obj.character < 0xBF ? (u32)c->obj.character : 0u;

    c->obj.pos = PlayerGlider.Position;
    c->obj.mom.x = c->obj.mom.y = c->obj.mom.z = 0.0f;
    c->obj.vehicle = -1;
    c->obj.flags &= ~1u;
    c->Buggy = NULL;
    c->obj.bot = CData[character].min.y;
    c->obj.top = CData[character].max.y;
    c->obj.scale = c->obj.SCALE = 1.0f;
    VEHICLECONTROL = 0;
    nw_mods.flying = false;
}

/* MovePlayer, before retail: the frame's start, and the vehicle branch it will not take on its own.
   Only the local player: the co-op partner moves from this phone's wire, not from a pad. */
void nw_mods_pre(struct creature_s *c)
{
    if (!c || c != player) {
        return;
    }
    nw_mods.saved = false;
    nw_mods.lives = plr_lives.count;
    nw_mods.new_mode = new_mode;
    nw_mods.new_level = new_level;
    nw_mods.lives_lost = LivesLost;
    nw_mods.game_lives = Game.lives;
    if (nw_mods.flying) {
        /* No level bit says "vehicle" here, so retail would drop back to walking. */
        VEHICLECONTROL = 1;
    } else if (nw_mods_on[NW_MOD_NOCLIP]) {
        nw_mods.pos = c->obj.pos;
        nw_mods.mom = c->obj.mom;
        nw_mods.saved = true;
    }
}

/* MovePlayer, after retail. */
void nw_mods_move(struct creature_s *c, struct nupad_s *pad)
{
    u16 hold = pad ? pad->paddata : 0;
    bool combo = (hold & (NW_MODS_CROSS | NW_MODS_SQUARE)) == (NW_MODS_CROSS | NW_MODS_SQUARE);
    bool pressed = combo && !nw_mods.combo_was;

    if (!c || c != player) {
        return; /* the co-op partner moves from the other phone's wire */
    }
    nw_mods.combo_was = combo;

    if (nw_mods.flying) {
        /* Into a wall or out of hit points: retail would spend a life and restart the level, so
           land him on the spot instead. */
        if (PlayerGlider.Dead != 0 || PlayerGlider.TerminalDive != 0 || new_mode != nw_mods.new_mode ||
            new_level != nw_mods.new_level) {
            new_mode = nw_mods.new_mode;
            new_level = nw_mods.new_level;
            plr_lives.count = nw_mods.lives;
            LivesLost = nw_mods.lives_lost;
            Game.lives = nw_mods.game_lives;
            nw_mods_plane_land(c);
        } else if (PlayerGlider.HitPoints < 100) {
            PlayerGlider.HitPoints = 100; /* no lives lost to the plane's own hits */
        } else if (pressed) {
            nw_mods_plane_land(c);
        }
        if (nw_mods.flying) {
            return;
        }
    } else if (pressed && nw_mods_on[NW_MOD_PLANE] && !nw_mods_on[NW_MOD_NOCLIP] && Level > 0 &&
               !nw_mods_flies() && c->obj.vehicle == -1 && VEHICLECONTROL == 0) {
        nw_mods_plane_take_off(c);
        return;
    }

    /* Noclip: undo everything retail's move did with the frame's start, then walk the pad there. */
    if (nw_mods_on[NW_MOD_NOCLIP] && nw_mods.saved) {
        f32 speed = c->obj.pad_speed > 0.0f ? c->obj.pad_speed * NW_MODS_NOCLIP_SPEED : 0.0f;
        c->obj.pos = nw_mods.pos;
        c->obj.pos.x += c->obj.pad_dx * speed * 0.02f;
        c->obj.pos.z += c->obj.pad_dz * speed * 0.02f;
        if (hold & NW_MODS_CROSS) {
            c->obj.pos.y += NW_MODS_NOCLIP_STEP;
        }
        if (hold & NW_MODS_SQUARE) {
            c->obj.pos.y -= NW_MODS_NOCLIP_STEP;
        }
        c->obj.mom.x = c->obj.mom.y = c->obj.mom.z = 0.0f;
        nw_mods.saved = false;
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
