/* The port's own gameplay mods: mods.toml beside settings.toml, and the screen in the title menu. */
#include "gameplay/mods.h"

#include <SDL3/SDL.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "platform/log.h"
#include "platform/paths.h"

extern struct panelcount_s plr_lives;
extern s32 ExtraMoves;

#define NW_MODS_MOON_FALL 0.45f /* of retail's falling speed, every frame */
#define NW_MODS_LIVES 99

static const struct {
    const char *key;
    const char *name;
} nw_mods_def[NW_MODS_COUNT] = {
    { "moon_jump", "MOON JUMP" },
    { "super_moves", "SUPER MOVES" },
    { "infinite_lives", "INFINITE LIVES" },
};

static bool nw_mods_on[NW_MODS_COUNT];
static char *nw_mods_root;

/* ExtraMoves is retail's own switch (game.c's debug menu); it is never saved in the game's save. */
static void nw_mods_apply(void)
{
    ExtraMoves = nw_mods_on[NW_MOD_SUPER_MOVES] ? 1 : 0;
}

int nw_mods_count(void)
{
    return NW_MODS_COUNT;
}

const char *nw_mods_name(int mod)
{
    return mod >= 0 && mod < NW_MODS_COUNT ? nw_mods_def[mod].name : "";
}

bool nw_mods_enabled(int mod)
{
    return mod >= 0 && mod < NW_MODS_COUNT && nw_mods_on[mod];
}

static char *nw_mods_path(void)
{
    char *path = NULL;
    if (nw_mods_root && SDL_asprintf(&path, "%s%s", nw_mods_root, NW_PATHS_MODS) < 0) {
        path = NULL;
    }
    return path;
}

void nw_mods_load(const char *root)
{
    SDL_free(nw_mods_root);
    nw_mods_root = root ? SDL_strdup(root) : NULL;
    for (int m = 0; m < NW_MODS_COUNT; m++) {
        nw_mods_on[m] = false;
    }
    char *path = nw_mods_path();
    size_t size = 0;
    char *text = path ? SDL_LoadFile(path, &size) : NULL;
    SDL_free(path);
    for (char *line = text; line && *line;) {
        char *next = SDL_strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        char *eq = SDL_strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *key = line, *value = eq + 1;
            while (*key == ' ' || *key == '\t') key++;
            char *end = (char *)key + SDL_strlen(key);
            while (end > key && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = '\0';
            while (*value == ' ' || *value == '\t') value++;
            for (int m = 0; m < NW_MODS_COUNT; m++) {
                if (SDL_strcmp(key, nw_mods_def[m].key) == 0) {
                    nw_mods_on[m] = SDL_strncmp(value, "true", 4) == 0 || value[0] == '1';
                }
            }
        }
        line = next;
    }
    SDL_free(text);
    nw_mods_apply();
}

bool nw_mods_save(void)
{
    char *path = nw_mods_path();
    if (!path) {
        return false;
    }
    char text[256];
    size_t len = (size_t)SDL_snprintf(text, sizeof(text), "# CrashWOC mods: title menu, MODS\n");
    for (int m = 0; m < NW_MODS_COUNT && len < sizeof(text); m++) {
        len += (size_t)SDL_snprintf(text + len, sizeof(text) - len, "%s = %s\n", nw_mods_def[m].key,
                                   nw_mods_on[m] ? "true" : "false");
    }
    bool ok = SDL_SaveFile(path, text, SDL_strlen(text));
    if (!ok) {
        nw_log_warn(NW_LOG_APP, "mods: %s: %s", path, SDL_GetError());
    }
    SDL_free(path);
    return ok;
}

void nw_mods_toggle(int mod)
{
    if (mod < 0 || mod >= NW_MODS_COUNT) {
        return;
    }
    nw_mods_on[mod] = !nw_mods_on[mod];
    nw_mods_apply();
    nw_mods_save();
}

/* Called once a frame for each player retail moves; vehicles keep their own physics. */
void nw_mods_move(struct creature_s *c)
{
    if (!c) {
        return;
    }
    if (nw_mods_on[NW_MOD_MOON_JUMP] && c->obj.vehicle == -1 && !c->obj.ground && !c->obj.dangle &&
        !c->obj.dead && c->obj.mom.y < 0.0f) {
        c->obj.mom.y *= NW_MODS_MOON_FALL;
    }
    if (nw_mods_on[NW_MOD_INFINITE_LIVES] && plr_lives.count < NW_MODS_LIVES) {
        plr_lives.count = NW_MODS_LIVES;
        plr_lives.draw = NW_MODS_LIVES;
    }
}
