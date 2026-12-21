#include "gameplay/coop.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "nups2/ps2ctl.h"
#include "platform/log.h"
#include "platform/netplay.h"
#include "port/autosave.h" /* so gems from the other phone reach this phone's save */

extern s32 Level;
extern s32 VEHICLECONTROL;
extern s32 PLAYERCOUNT;
extern struct nupad_s *Pad[];
extern struct nuvec_s *pos_START; /* where this phone respawns: start, then checkpoints */
extern struct game_s Game;
/* The lights the engine gives every creature it moves (ProcessCreatures): a
 * creature without them is drawn black, which the other player's would be. */
extern s32 USELIGHTS;
extern s32 LIGHTCREATURES;
void GetLights(struct nuvec_s *pos, struct Nearest_Light_s *lights, s32 mode);
/* The level's data and the flags the engine's own creature draw depends on. */
extern struct ldata_s *LDATA;
extern s32 level_part_2;
extern int cut_on;
extern int DRAWCREATUREHACK;

/* Distance the other player's Crash may wander from this phone's before it is
 * brought back (the camera is the game's own, on this phone's Crash) and how
 * long it may stay there. */
#define NW_COOP_LEASH 34.0f
/* How far to the side the other player's Crash is put when it comes back, so it
 * never stands inside this phone's Crash and hides it. */
#define NW_COOP_SIDE 1.6f
/* The level's crates and crate groups (game/crate.c): both phones load the same
 * level, so a crate's index means the same crate on both. */
#define NW_COOP_CRATES 256
#define NW_COOP_GROUPS 128
/* Below the respawn point by this much for this long: out of the level. */
#define NW_COOP_FALL 80.0f
#define NW_COOP_FALL_FRAMES 45

/* The world events two phones trade, so both see one world. */
enum {
    NW_COOP_WORLD_CRATE = 1, /* crate index: it broke */
    NW_COOP_WORLD_START = 2, /* respawn point: a checkpoint was taken */
    NW_COOP_WORLD_GEMS = 3,  /* gems, crystals and gem bits taken */
    NW_COOP_WORLD_ENEMY = 4, /* AITab index: that enemy was killed */
};
/* Every event says which level it happened in (bytes 20-21): a change in one
 * player's level must not touch the other player's. */
#define NW_COOP_EV_LEVEL 20
#define NW_COOP_LEASH_FRAMES 90
/* Frames between spawns the level refused (its object pool is full, or the
 * character's model is not loaded yet): short, so the second Crash arrives as
 * soon as the level can take it. */
#define NW_COOP_SPAWN_DELAY 10
/* The highest level id the game plays as a level (0x23, 0x24 and 0x26 are the
 * title, the game over screen and the space hub), and the hub: the warp room is
 * a level too, and the two players can see each other there. */
#define NW_COOP_LAST_LEVEL 0x22
#define NW_COOP_HUB 0x25

static bool nw_coop_wanted_on;
static bool nw_coop_have_input;
static NwPadInput nw_coop_pad_in;
static struct nupad_s nw_coop_pad; /* player 2's controller, in the game's shape */
static bool nw_coop_pad_made;
static u32 nw_coop_pad_buttons;
static s32 nw_coop_blocked;
static s32 nw_coop_away;
static bool nw_coop_live;
static s32 nw_coop_refused; /* spawns the game refused, for the log */
static s32 nw_coop_below;   /* frames the local Crash has been under the level */

/* The shared world: what this phone last saw, so the other phone's changes and
 * ours can be told apart. */
static s32 nw_coop_world_level = -1000;
static unsigned char nw_coop_crate_seen[NW_COOP_CRATES];
static bool nw_coop_crate_known;
static struct nuvec_s nw_coop_start_seen;
static bool nw_coop_start_known;
static struct nuvec_s nw_coop_start_here; /* where a checkpoint from them points us */
static u8 nw_coop_gems_seen[3];
/* Enemies: which creature slot holds which level-authored enemy, and whether it
 * was alive last frame. AITab indices are the level's own, so the same index is
 * the same enemy on the other phone. */
static struct {
    s32 aitab;
    u8 dead;
} nw_coop_enemy_seen[8];
static struct {
    struct obj_s *obj;
    u8 dead;
} nw_coop_obj_seen[64];
static bool nw_coop_enemy_known;

static struct creature_s *nw_coop_p1(void)
{
    return &Character[0];
}

static struct creature_s *nw_coop_p2(void)
{
    return &Character[NW_COOP_SLOT];
}

/* Two Crash only on foot in a level: the camera, the level's events and every
 * vehicle belong to this phone's own Crash. */
static bool nw_coop_level_ok(void)
{
    struct creature_s *p = nw_coop_p1();
    if (player == NULL || PLAYERCOUNT == 0) {
        return false;
    }
    if (Level < 0 || (Level > NW_COOP_LAST_LEVEL && Level != NW_COOP_HUB)) {
        return false;
    }
    if (p->used == 0 || p->on == 0 || p->obj.dead != 0) {
        return false;
    }
    return true;
}

static void nw_coop_place(struct creature_s *c)
{
    struct creature_s *p = nw_coop_p1();
    memset(&c->obj.mom, 0, sizeof(c->obj.mom));
    c->obj.pos = p->obj.pos;
    c->obj.pos.x += NW_COOP_SIDE;
    c->obj.pos.y += 2.0f;
    c->obj.oldpos = c->obj.pos;
    c->obj.startpos = c->obj.pos;
    c->obj.dead = 0;
    c->obj.die_time = 0.0f;
    c->obj.scale = 1.0f;
    c->obj.SCALE = CData[c->obj.character].scale;
    c->obj.ground = 0;
    c->obj.shadow = 2000000.0f; /* no ground yet: the move finds it */
    c->obj.xz_distance = 0.0f;
    ResetPlayerMoves(c);
    /* Keep the action AddCreature picked: it is one this model has an animation
     * for (not every character has 0x22, the idle). */
    c->obj.anim.oldaction = c->obj.anim.action;
    c->obj.anim.newaction = c->obj.anim.action;
    c->obj.anim.anim_time = 0.0f;
}

static bool nw_coop_spawn(void)
{
    struct creature_s *c = nw_coop_p2(), *p = nw_coop_p1();
    s32 character = p->obj.character;
    /* The other player is the character the level loaded for this phone's one,
     * unless it loaded both: then the second one (Coco beside Crash) so the two
     * players can tell which Crash is theirs. */
    if (character == 0 && CRemap[1] != -1) {
        character = 1;
    }
    if (c->used != 0) {
        return false;
    }
    if (CRemap[character] == -1) {
        character = p->obj.character;
    }
    if (CRemap[character] == -1) {
        if (nw_coop_refused < 3) {
            nw_log_warn(NW_LOG_GAME, "coop: no model for character %d in this level", (int)character);
        }
        nw_coop_refused++;
        return false;
    }
    if (AddCreature(character, NW_COOP_SLOT, -1) == 0) {
        /* The level's object pool is full (64 objects) or the slot is busy: try
         * again in a few frames rather than giving up for a second. */
        if (nw_coop_refused < 3) {
            nw_log_warn(NW_LOG_GAME, "coop: AddCreature(%d, %d) refused (model %d, slot used %d)",
                        (int)character, NW_COOP_SLOT, (int)CRemap[character], (int)c->used);
        }
        nw_coop_refused++;
        return false;
    }
    if (c->obj.model == NULL) {
        RemoveCreature(c);
        return false;
    }
    nw_coop_refused = 0;
    {
        /* Where their phone says they are, if it has said: no guessing. */
        NwNetplayCoopState st;
        nw_coop_place(c);
        if (nw_netplay_other_state(&st)) {
            c->obj.pos.x = st.pos[0];
            c->obj.pos.y = st.pos[1];
            c->obj.pos.z = st.pos[2];
            c->obj.oldpos = c->obj.pos;
            c->obj.startpos = c->obj.pos;
        }
    }
    nw_log_info(NW_LOG_GAME, "coop: the other player in creature slot %d, character %d", NW_COOP_SLOT,
                (int)character);
    return true;
}

static void nw_coop_pad_from(const NwPadInput *in)
{
    if (!nw_coop_pad_made) {
        /* Start from player 1's pad: it carries the game's calibration (stick
         * scales, deadzone), which this one keeps. */
        if (Pad[0] != NULL) {
            nw_coop_pad = *Pad[0];
        } else {
            memset(&nw_coop_pad, 0, sizeof(nw_coop_pad));
        }
        nw_coop_pad.port = 1;
        nw_coop_pad.slot = 0;
        nw_coop_pad_made = true;
    }
    u32 buttons = in != NULL ? in->buttons : 0u;
    u8 lx = in != NULL ? in->lx : 0x80, ly = in != NULL ? in->ly : 0x80;
    u8 rx = in != NULL ? in->rx : 0x80, ry = in != NULL ? in->ry : 0x80;
    nw_coop_pad.paddata_db = buttons & (buttons ^ nw_coop_pad_buttons);
    nw_coop_pad.oldpaddata = nw_coop_pad_buttons;
    nw_coop_pad.paddata = buttons;
    nw_coop_pad_buttons = buttons;
    nw_coop_pad.valid = 1;
    nw_coop_pad.analogue_sticks = 1;
    nw_coop_pad.analogue_buttons = 1;
    nw_coop_pad.rdata.l_alg_x = lx;
    nw_coop_pad.rdata.l_alg_y = ly;
    nw_coop_pad.rdata.r_alg_x = rx;
    nw_coop_pad.rdata.r_alg_y = ry;
    nw_coop_pad.rdata.l_algpad_u = buttons & NW_PAD_UP ? 0xFF : 0;
    nw_coop_pad.rdata.l_algpad_d = buttons & NW_PAD_DOWN ? 0xFF : 0;
    nw_coop_pad.rdata.l_algpad_l = buttons & NW_PAD_LEFT ? 0xFF : 0;
    nw_coop_pad.rdata.l_algpad_r = buttons & NW_PAD_RIGHT ? 0xFF : 0;
    nw_coop_pad.rdata.r_algpad_u = buttons & NW_PAD_TRIANGLE ? 0xFF : 0;
    nw_coop_pad.rdata.r_algpad_d = buttons & NW_PAD_CROSS ? 0xFF : 0;
    nw_coop_pad.rdata.r_algpad_l = buttons & NW_PAD_SQUARE ? 0xFF : 0;
    nw_coop_pad.rdata.r_algpad_r = buttons & NW_PAD_CIRCLE ? 0xFF : 0;
    nw_coop_pad.rdata.l1_alg = buttons & NW_PAD_L1 ? 0xFF : 0;
    nw_coop_pad.rdata.r1_alg = buttons & NW_PAD_R1 ? 0xFF : 0;
    nw_coop_pad.rdata.l2_alg = in != NULL ? in->l2 : 0;
    nw_coop_pad.rdata.r2_alg = in != NULL ? in->r2 : 0;
    nw_coop_pad.ldx = (s32)lx - 0x80;
    nw_coop_pad.ldy = 0x80 - (s32)ly;
    nw_coop_pad.rdx = (s32)rx - 0x80;
    nw_coop_pad.rdy = 0x80 - (s32)ry;
}

void nw_coop_want(bool on)
{
    nw_coop_wanted_on = on;
    if (!on) {
        nw_coop_away = 0;
        nw_coop_blocked = 0;
    }
}

bool nw_coop_wanted(void)
{
    return nw_coop_wanted_on;
}

void nw_coop_set_input(const NwPadInput *in)
{
    nw_coop_have_input = in != NULL;
    if (in != NULL) {
        nw_coop_pad_in = *in;
    }
}

const NwPadInput *nw_coop_input(void)
{
    return nw_coop_have_input ? &nw_coop_pad_in : NULL;
}

bool nw_coop_running(void)
{
    return nw_coop_live;
}

void nw_coop_report(char *out, size_t size)
{
    struct creature_s *c = nw_coop_p2(), *p = nw_coop_p1();

    if (out == NULL || size == 0) {
        return;
    }
    if (!nw_coop_wanted_on) {
        snprintf(out, size, "off (no other player)");
        return;
    }
    if (nw_coop_live) {
        NwNetplayCoopState st;
        snprintf(out, size, "on (slot %d, %s, %s)", NW_COOP_SLOT,
                 c->obj.character == 1 ? "Coco" : "Crash",
                 nw_netplay_other_state(&st) ? "their phone"
                                             : (nw_coop_have_input ? "their pad only" : "no word yet"));
        return;
    }
    snprintf(out, size, "not yet (level %d, vehicle %d, you %d/%d dead %d, slot %d, their pad %d, refused %d)",
             (int)Level, (int)VEHICLECONTROL, (int)p->used, (int)p->on, (int)p->obj.dead, (int)c->used,
             nw_coop_have_input ? 1 : 0, (int)nw_coop_refused);
}

void nw_coop_draw_other(void)
{
    /* The engine draws slots 1..8 in one batch, but only in a normal level, on
     * a normal frame, outside a cutscene (game/main.c). Where it does not, this
     * draws the other player's Crash so both players are always on screen. */
    bool batch = level_part_2 == 0 && cut_on == 0 && DRAWCREATUREHACK != 0 && LDATA != NULL &&
                 (LDATA->flags & 1) != 0;

    if (!nw_coop_live || batch) {
        return;
    }
    DrawCreatures(nw_coop_p2(), 1, 1, 1);
}

/* The lights a creature is lit by: the engine gathers them in the loop that
 * moves every creature, which does not run for this slot. */
static void nw_coop_lights(struct creature_s *c)
{
    struct nuvec_s pos;

    if (USELIGHTS == 0 || LIGHTCREATURES == 0) {
        return;
    }
    pos.x = c->obj.pos.x;
    pos.y = c->obj.pos.y + (c->obj.bot + c->obj.top) * c->obj.SCALE * 0.5f;
    pos.z = c->obj.pos.z;
    GetLights(&pos, &c->lights, 1);
}

/* This phone's own Crash, for the other phone. */
static void nw_coop_state_of(struct creature_s *c, NwNetplayCoopState *st)
{
    memset(st, 0, sizeof(*st));
    st->pos[0] = c->obj.pos.x;
    st->pos[1] = c->obj.pos.y;
    st->pos[2] = c->obj.pos.z;
    st->scale = c->obj.scale;
    st->shadow = c->obj.shadow;
    st->hdg = c->obj.hdg;
    st->xrot = c->obj.xrot;
    st->zrot = c->obj.zrot;
    st->anim_time = c->obj.anim.anim_time;
    st->blend_src_time = c->obj.anim.blend_src_time;
    st->blend_dst_time = c->obj.anim.blend_dst_time;
    st->action = c->obj.anim.action;
    st->oldaction = c->obj.anim.oldaction;
    st->newaction = c->obj.anim.newaction;
    st->blend_src_action = c->obj.anim.blend_src_action;
    st->blend_dst_action = c->obj.anim.blend_dst_action;
    st->blend_frame = c->obj.anim.blend_frame;
    st->blend_frames = c->obj.anim.blend_frames;
    st->blend = c->obj.anim.blend;
    st->flags = c->obj.anim.flags;
    st->dead = (uint8_t)(c->obj.dead != 0);
    st->level = (int16_t)Level;
}

/* Put the other player's Crash exactly where their phone says it is: both
 * phones then agree on where the two players are. */
static void nw_coop_apply(struct creature_s *c, const NwNetplayCoopState *st)
{
    c->obj.oldpos = c->obj.pos;
    c->obj.pos.x = st->pos[0];
    c->obj.pos.y = st->pos[1];
    c->obj.pos.z = st->pos[2];
    c->obj.hdg = st->hdg;
    c->obj.xrot = st->xrot;
    c->obj.zrot = st->zrot;
    c->obj.scale = st->scale;
    c->obj.SCALE = st->scale * CData[c->obj.character].scale;
    c->obj.RADIUS = c->obj.radius * c->obj.SCALE;
    c->obj.shadow = st->shadow;
    c->obj.dead = 0; /* its death is its own phone's: here it shrinks and goes */
    c->on = st->scale > 0.02f ? 1 : 0;
    c->obj.anim.anim_time = st->anim_time;
    c->obj.anim.blend_src_time = st->blend_src_time;
    c->obj.anim.blend_dst_time = st->blend_dst_time;
    c->obj.anim.action = st->action;
    c->obj.anim.oldaction = st->oldaction;
    c->obj.anim.newaction = st->newaction;
    c->obj.anim.blend_src_action = st->blend_src_action;
    c->obj.anim.blend_dst_action = st->blend_dst_action;
    c->obj.anim.blend_frame = st->blend_frame;
    c->obj.anim.blend_frames = st->blend_frames;
    c->obj.anim.blend = st->blend;
    c->obj.anim.flags = st->flags;
}

/* --- The shared world (crates, checkpoints, gems) --- */

extern struct cratecube_s Crate[];
extern struct crategroup_s CrateGroup[];
extern s32 CRATEGROUPCOUNT;

s32 CrateOff(struct crategroup_s *group, struct cratecube_s *crate, s32 how, s32 silent);
s32 KillGameObject(struct obj_s *obj, s32 anim); /* how the game kills anything */
extern struct obj_s *pObj[64];                   /* the level's live objects */

static struct crategroup_s *nw_coop_crate_group(s32 index)
{
    for (s32 i = 0; i < CRATEGROUPCOUNT && i < NW_COOP_GROUPS; i++) {
        if (index >= CrateGroup[i].iCrate && index < CrateGroup[i].iCrate + CrateGroup[i].nCrates) {
            return &CrateGroup[i];
        }
    }
    return NULL;
}

static void nw_coop_world_tag(uint8_t *ev)
{
    ev[NW_COOP_EV_LEVEL] = (uint8_t)(Level & 0xFF);
    ev[NW_COOP_EV_LEVEL + 1] = (uint8_t)((Level >> 8) & 0xFF);
}

static void nw_coop_world_send_crate(s32 index)
{
    uint8_t ev[NW_NETPLAY_WORLD_SIZE];

    if (index < 0 || index >= NW_COOP_CRATES) {
        return;
    }
    memset(ev, 0, sizeof(ev));
    ev[0] = NW_COOP_WORLD_CRATE;
    ev[1] = (uint8_t)(index & 0xFF);
    ev[2] = (uint8_t)((index >> 8) & 0xFF);
    nw_coop_world_tag(ev);
    nw_netplay_send_world(ev, sizeof(ev));
}

/* Something died here: the same level-authored thing dies on the other phone.
 * `kind` 0 is a creature (identified by its AITab entry), 1 a level object
 * (identified by its pObj slot and its character id). */
static void nw_coop_world_send_enemy(s32 kind, s32 id, s32 tag, s32 anim)
{
    uint8_t ev[NW_NETPLAY_WORLD_SIZE];

    if (id < 0) {
        return;
    }
    memset(ev, 0, sizeof(ev));
    ev[0] = NW_COOP_WORLD_ENEMY;
    ev[1] = (uint8_t)(id & 0xFF);
    ev[2] = (uint8_t)((id >> 8) & 0xFF);
    ev[3] = (uint8_t)(anim & 0xFF);
    ev[4] = (uint8_t)kind;
    ev[5] = (uint8_t)(tag & 0xFF);
    ev[6] = (uint8_t)((tag >> 8) & 0xFF);
    nw_coop_world_tag(ev);
    nw_netplay_send_world(ev, sizeof(ev));
}

/* The same level object died there: kill ours, if it is still that object. */
static void nw_coop_world_kill_obj(s32 index, s32 tag, s32 anim)
{
    struct obj_s *o;

    if (index < 0 || index >= 64) {
        return;
    }
    o = pObj[index];
    if (o == NULL || o->dead != 0 || o->character != tag) {
        return;
    }
    KillGameObject(o, anim);
    nw_coop_obj_seen[index].dead = 1; /* ours now too: do not send it back */
}

static void nw_coop_world_kill_enemy(s32 aitab, s32 anim)
{
    for (s32 i = 1; i < 9; i++) {
        struct creature_s *e = &Character[i];

        if (i == NW_COOP_SLOT || e->used == 0 || e->on == 0 || e->obj.dead != 0) {
            continue;
        }
        if (e->i_aitab == aitab) {
            KillGameObject(&e->obj, anim);
            return;
        }
    }
}

/* Crate `index` broke on the other phone: break the same one here. */
static void nw_coop_world_break(s32 index)
{
    struct crategroup_s *group;

    if (index < 0 || index >= NW_COOP_CRATES || Crate[index].on == 0) {
        return;
    }
    group = nw_coop_crate_group(index);
    if (group == NULL) {
        return;
    }
    CrateOff(group, &Crate[index], 0, 0);
    nw_coop_crate_seen[index] = 0; /* ours now too: do not send it back */
}

static void nw_coop_world_frame(void)
{
    uint8_t ev[NW_NETPLAY_WORLD_SIZE];

    if (nw_coop_world_level != Level) {
        nw_coop_world_level = Level;
        nw_coop_crate_known = false;
        nw_coop_start_known = false;
        nw_coop_enemy_known = false; /* the new level's enemies are its own */
    }

    /* Crates: one going out here is one broken here, ours or the AI's. */
    {
        s32 sent = 0;
        for (s32 i = 0; i < NW_COOP_CRATES; i++) {
            unsigned char on = Crate[i].on != 0 ? 1 : 0;
            if (nw_coop_crate_known && nw_coop_crate_seen[i] != 0 && on == 0 && sent < 8) {
                nw_coop_world_send_crate(i);
                sent++;
            }
            nw_coop_crate_seen[i] = on;
        }
        nw_coop_crate_known = true;
    }

    /* Enemies and anything else that dies: alive going to dead here is a kill
     * there. The level's AI creatures first, then the level's objects. */
    if (!nw_coop_enemy_known) {
        for (s32 i = 1; i < 9; i++) {
            nw_coop_enemy_seen[i - 1].aitab = Character[i].i_aitab;
            nw_coop_enemy_seen[i - 1].dead = (u8)(Character[i].obj.dead != 0);
        }
        for (s32 i = 0; i < 64; i++) {
            nw_coop_obj_seen[i].obj = pObj[i];
            nw_coop_obj_seen[i].dead = (u8)(pObj[i] != NULL && pObj[i]->dead != 0);
        }
        nw_coop_enemy_known = true;
    } else {
        s32 sent = 0;
        for (s32 i = 1; i < 9 && sent < 8; i++) {
            struct creature_s *e = &Character[i];
            u8 dead = (u8)(e->obj.dead != 0);

            if (i != NW_COOP_SLOT && nw_coop_enemy_seen[i - 1].dead == 0 && dead != 0 &&
                nw_coop_enemy_seen[i - 1].aitab == e->i_aitab && e->i_aitab != 0) {
                nw_coop_world_send_enemy(0, e->i_aitab, e->i_aitab, e->obj.dead);
                sent++;
            }
            nw_coop_enemy_seen[i - 1].aitab = e->i_aitab;
            nw_coop_enemy_seen[i - 1].dead = dead;
        }
        for (s32 i = 0; i < 64 && sent < 8; i++) {
            struct obj_s *o = pObj[i];
            u8 dead = (u8)(o != NULL && o->dead != 0);

            if (nw_coop_obj_seen[i].dead == 0 && dead != 0 && o != NULL && nw_coop_obj_seen[i].obj == o) {
                nw_coop_world_send_enemy(1, i, o->character, o->dead);
                sent++;
            }
            nw_coop_obj_seen[i].obj = o;
            nw_coop_obj_seen[i].dead = dead;
        }
    }

    /* Respawn point: the checkpoints both players take. */
    if (pos_START != NULL && (!nw_coop_start_known || memcmp(&nw_coop_start_seen, pos_START, sizeof(struct nuvec_s)) != 0)) {
        memset(ev, 0, sizeof(ev));
        ev[0] = NW_COOP_WORLD_START;
        memcpy(ev + 1, pos_START, sizeof(struct nuvec_s));
        nw_coop_world_tag(ev);
        nw_netplay_send_world(ev, sizeof(ev));
        nw_coop_start_seen = *pos_START;
        nw_coop_start_known = true;
    }

    /* Gems and crystals: whoever takes one, both have it. */
    if (Game.gems != nw_coop_gems_seen[0] || Game.crystals != nw_coop_gems_seen[1] ||
        Game.gembits != nw_coop_gems_seen[2]) {
        memset(ev, 0, sizeof(ev));
        ev[0] = NW_COOP_WORLD_GEMS;
        ev[1] = Game.gems;
        ev[2] = Game.crystals;
        ev[3] = Game.gembits;
        nw_coop_world_tag(ev);
        nw_netplay_send_world(ev, sizeof(ev));
        nw_coop_gems_seen[0] = Game.gems;
        nw_coop_gems_seen[1] = Game.crystals;
        nw_coop_gems_seen[2] = Game.gembits;
    }

    /* What they did, here. */
    while (nw_netplay_take_world(ev)) {
        s32 ev_level = (s32)ev[NW_COOP_EV_LEVEL] | ((s32)ev[NW_COOP_EV_LEVEL + 1] << 8);
        if (ev[0] != NW_COOP_WORLD_GEMS && ev_level != (s32)Level) {
            continue; /* their level, not ours */
        }
        switch (ev[0]) {
        case NW_COOP_WORLD_ENEMY:
            if (ev[4] == 1) {
                nw_coop_world_kill_obj((s32)ev[1] | ((s32)ev[2] << 8),
                                       (s32)(short)((s32)ev[5] | ((s32)ev[6] << 8)), (s32)ev[3]);
            } else {
                nw_coop_world_kill_enemy((s32)ev[1] | ((s32)ev[2] << 8), (s32)ev[3]);
            }
            break;
        case NW_COOP_WORLD_CRATE:
            nw_coop_world_break((s32)ev[1] | ((s32)ev[2] << 8));
            break;
        case NW_COOP_WORLD_START:
            memcpy(&nw_coop_start_here, ev + 1, sizeof(struct nuvec_s));
            pos_START = &nw_coop_start_here;
            nw_coop_start_seen = nw_coop_start_here;
            nw_coop_start_known = true;
            break;
        case NW_COOP_WORLD_GEMS:
            if (ev[1] > Game.gems) {
                Game.gems = ev[1];
            }
            if (ev[2] > Game.crystals) {
                Game.crystals = ev[2];
            }
            if (ev[3] > Game.gembits) {
                Game.gembits = ev[3];
            }
            nw_coop_gems_seen[0] = Game.gems;
            nw_coop_gems_seen[1] = Game.crystals;
            nw_coop_gems_seen[2] = Game.gembits;
            /* Their gem is progress here too: save it, so it is still there
             * after a level change or a restart (no-op if nothing changed). */
            nw_autosave_checkpoint(false);
            break;
        default:
            break;
        }
    }
}

/* A player who has sunk under the level (a bad spawn, or a hole): put them back
 * on the respawn point rather than leaving them under the floor. */
static void nw_coop_rescue(void)
{
    struct creature_s *p = nw_coop_p1();

    if (pos_START == NULL || p->used == 0 || p->obj.dead != 0) {
        nw_coop_below = 0;
        return;
    }
    if (p->obj.pos.y >= pos_START->y - NW_COOP_FALL) {
        nw_coop_below = 0;
        return;
    }
    if (++nw_coop_below < NW_COOP_FALL_FRAMES) {
        return;
    }
    nw_coop_below = 0;
    p->obj.pos = *pos_START;
    p->obj.pos.y += 2.0f;
    p->obj.oldpos = p->obj.pos;
    memset(&p->obj.mom, 0, sizeof(p->obj.mom));
    nw_log_info(NW_LOG_GAME, "coop: player under the level, back to the respawn point");
}

int nw_coop_slot(int slot)
{
    /* Claimed whether or not player 2 exists right now, so the AI never takes
     * the slot and then leaves it mid-level. */
    return nw_coop_wanted_on && slot == NW_COOP_SLOT;
}

void nw_coop_frame(void)
{
    struct creature_s *c = nw_coop_p2();

    if (nw_coop_wanted_on) {
        nw_coop_world_frame();
        nw_coop_rescue();
    }
    if (!nw_coop_wanted_on || !nw_coop_level_ok()) {
        if (c->used != 0) {
            RemoveCreature(c);
            nw_log_info(NW_LOG_GAME, "coop: the other player gone (level %d, vehicle %d, pad %d)", (int)Level,
                        (int)VEHICLECONTROL, nw_coop_have_input ? 1 : 0);
        }
        nw_coop_live = false;
        nw_coop_away = 0;
        nw_coop_blocked = 0;
        return;
    }
    {
        /* Each phone owns its own Crash: say where it is, whatever becomes of the
         * copy of theirs here. That is what keeps the two screens in agreement. */
        NwNetplayCoopState mine;
        nw_coop_state_of(nw_coop_p1(), &mine);
        nw_netplay_send_own(&mine);
    }
    if (c->used == 0) {
        if (nw_coop_blocked > 0) {
            nw_coop_blocked--;
            nw_coop_live = false;
            return;
        }
        if (!nw_coop_spawn()) {
            nw_coop_blocked = NW_COOP_SPAWN_DELAY;
            nw_coop_live = false;
            return;
        }
    }
    nw_coop_live = true;
    {
        /* Draw theirs where their phone says it is - but only in the level we are
         * in: two players may be in different levels, and then neither is here. */
        NwNetplayCoopState st;
        if (nw_netplay_other_state(&st)) {
            if (st.level != (int16_t)Level) {
                if (c->used != 0) {
                    RemoveCreature(c);
                }
                nw_coop_live = false;
                nw_coop_blocked = NW_COOP_SPAWN_DELAY;
                return;
            }
            nw_coop_apply(c, &st);
            nw_coop_lights(c);
            nw_coop_away = 0;
            return;
        }
    }
    /* No word from them (a pad only, or a lost packet): move it ourselves, so a
     * player is never a statue - but never while this phone is driving a
     * vehicle, where MovePlayer would take the vehicle's state for theirs. */
    if (VEHICLECONTROL != 0) {
        return;
    }
    nw_coop_pad_from(nw_coop_have_input ? &nw_coop_pad_in : NULL);

    c->obj.pos_adjusted = 0;
    c->obj.got_shadow = 0;
    c->obj.old_SCALE = c->obj.SCALE;
    MovePlayer(c, &nw_coop_pad);
    /* The lights are what the AI loop would have gathered for it: without them
     * the model is drawn as a black silhouette. */
    nw_coop_lights(c);

    if (c->obj.dead == 1) {
        c->obj.scale = 1.0f - c->obj.die_time / c->obj.die_duration;
    } else {
        c->obj.scale = 1.0f;
    }
    c->obj.SCALE = c->obj.scale * CData[c->obj.character].scale;
    c->obj.RADIUS = c->obj.radius * c->obj.SCALE;

    if (c->obj.dead != 0) {
        /* Its death is its own: player 1's lives and the level's restart are
         * untouched, it stands up again at player 1. */
        c->obj.die_time += 0.02f;
        if (c->obj.die_time >= c->obj.die_duration) {
            nw_coop_place(c);
        }
        nw_coop_away = 0;
        return;
    }

    {
        struct nuvec_s d;
        d.x = c->obj.pos.x - player->obj.pos.x;
        d.z = c->obj.pos.z - player->obj.pos.z;
        if (d.x * d.x + d.z * d.z > NW_COOP_LEASH * NW_COOP_LEASH) {
            if (++nw_coop_away >= NW_COOP_LEASH_FRAMES) {
                nw_coop_place(c);
                nw_coop_away = 0;
                nw_log_debug(NW_LOG_GAME, "coop: the other player leashed back");
            }
        } else {
            nw_coop_away = 0;
        }
    }
}
