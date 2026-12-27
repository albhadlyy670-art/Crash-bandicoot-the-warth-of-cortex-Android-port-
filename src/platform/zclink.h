#ifndef NUWORLD_PLATFORM_ZCLINK_H
#define NUWORLD_PLATFORM_ZCLINK_H

#include <stdbool.h>

void nw_zc_link_start(void);
int nw_zc_link_state(void); /* 2: a Minecraft world is answering */
void nw_zc_link_place(float x, float y, float z);
bool nw_zc_link_tick(float forward, float yaw, bool jump, bool sprint, bool sneak, float out[4]);

#endif
