/* STEVE mod: Minecraft 1.8.9's classic Steve skin rendered by Crash's native renderer. */
#ifndef NUWORLD_GAMEPLAY_STEVE_H
#define NUWORLD_GAMEPLAY_STEVE_H

#include <stdbool.h>

struct creature_s;

bool nw_steve_active(const struct creature_s *c);
void nw_steve_draw(struct creature_s *c);
void nw_steve_release(void);

#endif
