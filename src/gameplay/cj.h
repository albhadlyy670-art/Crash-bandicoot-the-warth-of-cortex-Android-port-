/* CJ mod: a player model and animations from cj.bin (tools/cj2nwm.py, the player's own GTA San
   Andreas files; no game data is in this source) on top of retail's movement and collision. */
#ifndef NUWORLD_GAMEPLAY_CJ_H
#define NUWORLD_GAMEPLAY_CJ_H

#include <stdbool.h>

struct creature_s;
struct nupad_s;

void nw_cj_set_root(const char *root); /* where cj.bin is looked for and kept */
void nw_cj_pick_file(void);            /* file picker, when cj.bin is not there yet */
bool nw_cj_active(const struct creature_s *c);
/* Around retail's MovePlayer: _pad takes square and R1 away from retail and sets the sprint. */
struct nupad_s *nw_cj_pad(struct creature_s *c, struct nupad_s *pad);
void nw_cj_move(struct creature_s *c, struct nupad_s *pad);
void nw_cj_draw(struct creature_s *c);
void nw_cj_release(void); /* materials are gone (NuMtlRelease) */

#endif
