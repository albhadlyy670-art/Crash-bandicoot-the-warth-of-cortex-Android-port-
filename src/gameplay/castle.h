/* PEACH CASTLE mod: entering the Warp Room takes the player into SM64's castle main hall. */
#ifndef NUWORLD_GAMEPLAY_CASTLE_H
#define NUWORLD_GAMEPLAY_CASTLE_H

#include <stdbool.h>

struct creature_s;
struct cammtx_s;
struct nupad_s;

void nw_castle_pre(struct creature_s *c, struct nupad_s *pad); /* before retail's MovePlayer */
bool nw_castle_camera(struct cammtx_s *cam);                   /* true: the castle has the camera */
void nw_castle_draw(void);
void nw_castle_release(void); /* materials are gone (NuMtlRelease) */

#endif
