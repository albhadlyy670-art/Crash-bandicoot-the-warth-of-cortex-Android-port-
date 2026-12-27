/* Android only: the MC PLAYER mod's calls into Java (platform/mcjni.c). */
#ifndef NUWORLD_PLATFORM_MCJNI_H
#define NUWORLD_PLATFORM_MCJNI_H

#include <stdbool.h>
#include <stdint.h>

void nw_android_mc_start(void);
int nw_android_mc_state(void); /* 0 idle, 1 working, 2 ready, -1 failed */
void nw_android_mc_status(char *out, int size);
/* The mod's textures out of the user's jar: 256x256, 0xAARRGGBB. */
bool nw_android_mc_art(uint32_t *out);
void nw_android_mc_surfaces(const float *triangles, int count); /* nine floats each, in blocks */
void nw_android_mc_place(float x, float y, float z);
bool nw_android_mc_tick(float forward, float yaw, bool jump, bool sprint, bool sneak, float out[4]);
/* The item in `slot` of the bar, held or not. out as McPlayer.act writes it. */
bool nw_android_mc_act(int slot, bool use, float *out, int size);

#endif
