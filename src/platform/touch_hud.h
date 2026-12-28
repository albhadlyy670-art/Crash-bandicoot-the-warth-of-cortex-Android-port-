/* BLOCK BUILD's item bar and camera stick on the touch screen (touch.c draws them). */
#ifndef NUWORLD_PLATFORM_TOUCH_HUD_H
#define NUWORLD_PLATFORM_TOUCH_HUD_H

#include <stdint.h>

#define NW_HOTBAR_SLOTS 9

typedef struct NwHotbar {
    int visible;                /* frames left to show it: the mod refreshes it every frame */
    int selected;
    int tap;                    /* slot touched + 1, 0 none */
    int count[NW_HOTBAR_SLOTS]; /* a number on the slot, 0 none */
    int health;                 /* 0 to 20, drawn as ten hearts over the bar */
    int no_look;                /* the bar without the camera stick */
    int no_bar; /* slots still take touches, but something else draws them */
    const uint32_t *art;        /* MC PLAYER: its bar, drawn from this 256x256 0xAARRGGBB picture */
    unsigned char rgb[NW_HOTBAR_SLOTS][3]; /* a block slot's colour */
} NwHotbar;

extern NwHotbar nw_hotbar;

#endif
