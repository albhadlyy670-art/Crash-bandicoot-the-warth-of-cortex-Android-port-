/* sacj_test.c: temporary test. Loads libsacj.so inside the Crash app, starts the
 * GTA engine with the files in /storage/emulated/0/reSA, creates CJ, makes him
 * stand, walk and jump without drawing him, and shows where he went.
 * Everything printed goes to reSA/sacj_log.txt. */
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GTA_DIR "/storage/emulated/0/reSA"

/* the same layouts as in sacj.h */
typedef struct { float x, y, z; } SacjVec;
typedef struct {
    float stick_x, stick_y, camera_yaw;
    int jump, sprint, crouch, attack, aim, next_weapon, prev_weapon;
} SacjInput;
typedef struct {
    SacjVec pos, vel;
    float heading;
    int on_ground, weapon, ammo;
} SacjState;

typedef void (*SpawnFn)(SacjVec, float);
typedef void (*TickFn)(const SacjInput *, float, SacjState *);

/* runs one action for some frames and writes where CJ ends up (y is height) */
static void phase(TickFn tick, const char *name, SacjInput in, int frames,
                  char *report, size_t size)
{
    SacjState st = {0};
    float top = -100000.0f;
    int i;
    size_t used;

    fprintf(stderr, "sacj test: %s\n", name);
    for (i = 0; i < frames; i++) {
        tick(&in, 1.0f / 60.0f, &st);
        if (st.pos.y > top)
            top = st.pos.y;
        if (i % 30 == 0)
            fprintf(stderr, "sacj test: frame %d pos %.2f %.2f %.2f ground %d\n",
                    i, st.pos.x, st.pos.y, st.pos.z, st.on_ground);
        usleep(16000);
    }
    used = strlen(report);
    snprintf(report + used, size - used, "%s: %.1f, %.1f, %.1f (top %.1f) ground %d\n",
             name, st.pos.x, st.pos.y, st.pos.z, top, st.on_ground);
}

static void show(const char *text)
{
    fprintf(stderr, "sacj test: %s\n", text);
    fflush(stderr);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "CJ engine test", text, NULL);
}

static void *sacj_test_run(void *unused)
{
    int (*init)(const char *);
    char cwd[1024], text[512];
    void *lib;
    int fd, ok;

    (void)unused;
    sleep(8);
    fd = open(GTA_DIR "/sacj_log.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        show("Cannot write in the reSA folder. Allow 'All files access' for this app, then open it again.");
        return NULL;
    }
    dup2(fd, 1);
    dup2(fd, 2);
    close(fd);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    lib = dlopen("libsacj.so", RTLD_NOW | RTLD_LOCAL);
    init = lib ? (int (*)(const char *))dlsym(lib, "sacj_init") : NULL;
    if (!init) {
        snprintf(text, sizeof text, "FAILED to load:\n%s", dlerror());
        show(text);
        return NULL;
    }
    mkdir(GTA_DIR "/sacj_user", 0755);
    setenv("GTASA_USER_DIR", GTA_DIR "/sacj_user", 1);
    if (!getcwd(cwd, sizeof cwd))
        cwd[0] = 0;
    fprintf(stderr, "sacj test: starting the engine\n");
    ok = init(GTA_DIR);
    /* the engine stays in its data folder while CJ runs: it loads files from there */
    if (!ok) {
        show("sacj_init returned 0: send sacj_log.txt");
        return NULL;
    }

    {
        SpawnFn spawn = (SpawnFn)dlsym(lib, "sacj_spawn");
        TickFn tick = (TickFn)dlsym(lib, "sacj_tick");
        SacjVec grove = {2495.0f, 14.0f, -1687.0f}; /* Grove Street */
        SacjInput still = {0}, walk = {0}, jump = {0};

        walk.stick_y = 1.0f;
        jump.jump = 1;
        text[0] = 0;
        fprintf(stderr, "sacj test: creating CJ\n");
        spawn(grove, 0.0f);
        fprintf(stderr, "sacj test: CJ created\n");
        phase(tick, "stand", still, 180, text, sizeof text);
        phase(tick, "walk", walk, 180, text, sizeof text);
        phase(tick, "jump", jump, 20, text, sizeof text);
        phase(tick, "land", still, 100, text, sizeof text);
        /* give Crash its folder back */
        if (cwd[0] && chdir(cwd) != 0)
            fprintf(stderr, "sacj test: could not restore the folder\n");
        show(text);
    }
    return NULL;
}

__attribute__((constructor)) static void sacj_test_start(void)
{
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16 * 1024 * 1024); /* the engine expects a big stack */
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&thread, &attr, sacj_test_run, NULL);
    pthread_attr_destroy(&attr);
}
