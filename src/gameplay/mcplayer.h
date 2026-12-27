/* MC PLAYER mod: the real 1.8.9 player, from the user's own jar, moves Crash. */
#ifndef NUWORLD_GAMEPLAY_MCPLAYER_H
#define NUWORLD_GAMEPLAY_MCPLAYER_H

#include <stdbool.h>

struct creature_s;
struct nupad_s;

/* The mod was just switched on: load the player, or ask for its files. */
void nw_mcp_start(void);
/* The pad retail's MovePlayer should see: its buttons are the mod's while it moves him. */
struct nupad_s *nw_mcp_pad(struct creature_s *c, struct nupad_s *pad);
void nw_mcp_move(struct creature_s *c, struct nupad_s *pad);
/* True while the player is drawn in Crash's place. */
bool nw_mcp_body(struct creature_s *c);
void nw_mcp_draw(struct creature_s *c);
void nw_mcp_hud(void);
void nw_mcp_release(void);

#endif
