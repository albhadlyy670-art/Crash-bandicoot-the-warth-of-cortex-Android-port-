/* MARIO mod: SM64's Mario (libsm64) replaces Crash on foot: every level and the Warp Room. */
#ifndef NUWORLD_GAMEPLAY_MARIO_H
#define NUWORLD_GAMEPLAY_MARIO_H

#include <stdbool.h>
#include <stdint.h>

struct creature_s;
struct nupad_s;

void nw_mario_set_root(const char *root); /* where baserom.us.z64 is looked for and kept */
const uint8_t *nw_mario_rom(void);          /* the US ROM, or NULL */
void nw_mario_pick_rom(void);             /* Android file picker, when no ROM is found */
/* Around retail's MovePlayer: _pad returns a pad without buttons while Mario is in charge. */
struct nupad_s *nw_mario_pad(struct creature_s *c, struct nupad_s *pad);
void nw_mario_move(struct creature_s *c, struct nupad_s *pad);
bool nw_mario_active(const struct creature_s *c);
void nw_mario_draw(struct creature_s *c);
void nw_mario_release(void); /* materials are gone (NuMtlRelease) */

#endif
