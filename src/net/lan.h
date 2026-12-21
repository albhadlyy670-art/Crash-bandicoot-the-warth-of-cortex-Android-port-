/* Two phones on the same Wi-Fi find each other and swap player positions over UDP. */
#ifndef NUWORLD_NET_LAN_H
#define NUWORLD_NET_LAN_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct NwLanState {
    int32_t level; /* the level the player is in */
    float pos[3];
    uint16_t rot[3]; /* xrot, yrot, zrot */
    int16_t character, vehicle, action;
    float anim_time, scale;
    uint8_t valid; /* 0: no player in the game right now */
    uint8_t pad[3];
} NwLanState;

void nw_lan_set_enabled(bool on);
bool nw_lan_enabled(void);
/* the local player's state, called every frame by the game side */
void nw_lan_publish(const NwLanState *state);
/* the other player's latest state; false when nobody is connected or the data is stale */
bool nw_lan_remote(NwLanState *out, float *age_ms);
/* one line for the screen: searching, connected and what arrives */
void nw_lan_status(char *text, size_t size);
#endif
