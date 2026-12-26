/* BLOCK BUILD mod: place and break blocks in any level, on foot, as an original robot builder. */
#ifndef NUWORLD_GAMEPLAY_BLOCKS_H
#define NUWORLD_GAMEPLAY_BLOCKS_H

#include <stdbool.h>

struct creature_s;
struct cammtx_s;
struct nupad_s;

void nw_blocks_set_root(const char *root);
void nw_blocks_pick_pack(void); /* optional: a .jar or .zip with block textures */
/* Around retail's MovePlayer: _pad returns a pad without buttons while the mod is in charge. */
struct nupad_s *nw_blocks_pad(struct creature_s *c, struct nupad_s *pad);
void nw_blocks_move(struct creature_s *c, struct nupad_s *pad);
bool nw_blocks_active(const struct creature_s *c);
bool nw_blocks_camera(struct cammtx_s *cam); /* true: first person */
void nw_blocks_draw(struct creature_s *c);
void nw_blocks_hud(void);
void nw_blocks_release(void); /* materials are gone (NuMtlRelease) */

#endif
