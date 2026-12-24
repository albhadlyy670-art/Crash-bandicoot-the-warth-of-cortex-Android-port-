#ifndef NUWORLD_GAMEPLAY_MODS_H
#define NUWORLD_GAMEPLAY_MODS_H

#include <stdbool.h>

struct creature_s;
struct nupad_s;

/* The port's own gameplay mods, switched on and off in the title menu's MODS screen. */
typedef enum NwMod {
    NW_MOD_MOON_JUMP,     /* falling under half speed: longer jumps, soft landings */
    NW_MOD_SUPER_MOVES,   /* retail's ExtraMoves: double jump, super spin, air slam */
    NW_MOD_INFINITE_LIVES,
    NW_MOD_NOCLIP,        /* the pad walks through walls and floors, cross and square fly */
    NW_MOD_PLANE,         /* cross and square take off in retail's glider, in any level */
    NW_MODS_COUNT,
} NwMod;

/* mods.toml beside settings.toml; a missing file, or no root, keeps every mod off. */
void nw_mods_load(const char *root);
bool nw_mods_save(void);

int nw_mods_count(void);
const char *nw_mods_name(int mod); /* upper case ASCII: Text3D draws the menu with it */
bool nw_mods_enabled(int mod);
void nw_mods_toggle(int mod);

/* Game thread, around the local player's MovePlayer: what the frame started from, and what the
   mods make of where retail moved him. */
void nw_mods_pre(struct creature_s *c);
/* DrawCreatures, after retail: the plane's body where the level did not load one. */
void nw_mods_draw_plane(void);
void nw_mods_move(struct creature_s *c, struct nupad_s *pad);

#endif
