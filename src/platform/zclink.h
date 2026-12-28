#ifndef NUWORLD_PLATFORM_ZCLINK_H
#define NUWORLD_PLATFORM_ZCLINK_H

#include <stdbool.h>

void nw_zc_link_start(void);
int nw_zc_link_state(void); /* 2: a Minecraft world is answering */
void nw_zc_link_place(float x, float y, float z);
bool nw_zc_link_tick(float forward, float side, float yaw, float pitch, float fov, bool jump, bool sprint, bool sneak,
                     int slot, bool attack, bool use, float out[5]);

/* The level's floors and walls near the player: 9 floats a triangle, in blocks. */
void nw_zc_link_surfaces(const float *triangles, int count, float cx, float cy, float cz);

/* Keeps Minecraft's hand and HUD on the screen; call every frame while the mod plays. */
void nw_zc_link_overlay(void);

#endif
