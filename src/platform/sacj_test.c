/* sacj_test.c: temporary test. Loads libsacj.so inside the Crash app and shows
 * the result in a message box. It does not start the GTA engine. */
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

static void *sacj_test_run(void *unused)
{
    static const char *const names[] = {
        "sacj_init", "sacj_shutdown", "sacj_set_collision", "sacj_spawn", "sacj_tick",
        "sacj_give_weapon", "sacj_mesh_count", "sacj_get_mesh", "sacj_poll_hit"};
    char text[512];
    void *lib;
    int i, found = 0;

    (void)unused;
    sleep(8); /* let the game open its window first */
    lib = dlopen("libsacj.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        snprintf(text, sizeof text, "FAILED to load:\n%s", dlerror());
    } else {
        for (i = 0; i < 9; i++)
            found += dlsym(lib, names[i]) != NULL;
        snprintf(text, sizeof text, "libsacj.so loaded. Functions found: %d of 9", found);
    }
    SDL_Log("sacj test: %s", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "CJ library test", text, NULL);
    return NULL;
}

__attribute__((constructor)) static void sacj_test_start(void)
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, sacj_test_run, NULL) == 0)
        pthread_detach(thread);
}
