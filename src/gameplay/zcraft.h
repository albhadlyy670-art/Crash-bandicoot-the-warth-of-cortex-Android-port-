#ifndef NUWORLD_GAMEPLAY_ZCRAFT_H
#define NUWORLD_GAMEPLAY_ZCRAFT_H

struct creature_s;
struct nupad_s;

/* After retail's MovePlayer: puts Crash where the Minecraft player is. */
void nw_zc_move(struct creature_s *c, struct nupad_s *pad);
void nw_zc_off(void);

#endif
