/* Reads the local player from the game and hands it to the LAN link (called every frame on Android). */
#include "game/gametypes.h"
#include "game/creature.h"
#include "net/lan.h"
#include "port/level.h"

extern s32 PLAYERCOUNT;

void nw_lan_tick(void)
{
    if (!nw_lan_enabled()) return;
    NwLanState s = { 0 };
    if (PLAYERCOUNT != 0 && player != NULL) {
        s.valid = 1;
        s.level = nw_level_current();
        s.pos[0] = player->obj.pos.x;
        s.pos[1] = player->obj.pos.y;
        s.pos[2] = player->obj.pos.z;
        s.rot[0] = player->obj.xrot;
        s.rot[1] = player->obj.yrot;
        s.rot[2] = player->obj.zrot;
        s.character = player->obj.character;
        s.vehicle = player->obj.vehicle;
        s.action = player->obj.anim.action;
        s.anim_time = player->obj.anim.anim_time;
        s.scale = player->obj.scale;
    }
    nw_lan_publish(&s);
}
