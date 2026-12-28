#ifndef NUWORLD_GAMEPLAY_ZCRAFT_H
#define NUWORLD_GAMEPLAY_ZCRAFT_H

#include <stdbool.h>

struct creature_s;
struct nupad_s;
struct cammtx_s;

/* After retail's MovePlayer: puts Crash where the Minecraft player is. */
void nw_zc_move(struct creature_s *c, struct nupad_s *pad);
void nw_zc_off(void);
bool nw_zc_camera(struct cammtx_s *cam); /* true: the camera is ours this frame */
void nw_zc_draw(void);
void nw_zc_release(void);

#endif
