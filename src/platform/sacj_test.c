/* sacj_test.c: live test. The real GTA engine runs CJ on its own thread; your cj.c sends it
 * the controls and draws CJ where the engine says he went. He is still on GTA's ground, so
 * he walks through Crash's walls. Everything printed goes to reSA/sacj_log.txt. */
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

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static SacjInput input;   /* from Crash */
static SacjVec position;  /* from the engine */
static int ready, started;

static void *engine_run(void *unused)
{
    int (*init)(const char *);
    SpawnFn spawn;
    TickFn tick;
    SacjVec grove = {2495.0f, 14.0f, -1687.0f};
    SacjState st = {0};
    void *lib;
    int fd, i;

    (void)unused;
    fd = open(GTA_DIR "/sacj_log.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        dup2(fd, 1);
        dup2(fd, 2);
        close(fd);
        setvbuf(stdout, NULL, _IONBF, 0);
        setvbuf(stderr, NULL, _IONBF, 0);
    }
    lib = dlopen("libsacj.so", RTLD_NOW | RTLD_LOCAL);
    init = lib ? (int (*)(const char *))dlsym(lib, "sacj_init") : NULL;
    spawn = lib ? (SpawnFn)dlsym(lib, "sacj_spawn") : NULL;
    tick = lib ? (TickFn)dlsym(lib, "sacj_tick") : NULL;
    if (!init || !spawn || !tick) {
        fprintf(stderr, "sacj live: cannot load: %s\n", dlerror());
        return NULL;
    }
    mkdir(GTA_DIR "/sacj_user", 0755);
    setenv("GTASA_USER_DIR", GTA_DIR "/sacj_user", 1);
    if (!init(GTA_DIR)) {
        fprintf(stderr, "sacj live: sacj_init returned 0\n");
        return NULL;
    }
    spawn(grove, 0.0f);
    for (i = 0;; i++) {
        SacjInput in;
        pthread_mutex_lock(&lock);
        in = input;
        pthread_mutex_unlock(&lock);
        tick(&in, 1.0f / 60.0f, &st);
        pthread_mutex_lock(&lock);
        position = st.pos;
        if (i == 120) /* two seconds: he has settled on the street */
            ready = 1;
        pthread_mutex_unlock(&lock);
        usleep(16000);
    }
}

/* Called by cj.c every frame. moved[] is how far CJ went, in metres, since the anchor.
 * Returns 0 while the engine is starting, 2 when the anchor was just set, else 1. */
int sacj_live(float stick_x, float stick_y, int jump, int sprint, int attack, int anchor, float moved[3])
{
    static SacjVec base;
    static int based;
    int state = 0;

    if (!started) {
        pthread_attr_t attr;
        pthread_t thread;
        started = 1;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 16 * 1024 * 1024);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_create(&thread, &attr, engine_run, NULL);
        pthread_attr_destroy(&attr);
    }
    moved[0] = moved[1] = moved[2] = 0.0f;
    pthread_mutex_lock(&lock);
    input.stick_x = stick_x;
    input.stick_y = stick_y;
    input.jump = jump;
    input.sprint = sprint;
    input.attack = attack;
    if (anchor)
        based = 0;
    if (ready) {
        state = 1;
        if (!based) {
            base = position;
            based = 1;
            state = 2;
        }
        moved[0] = position.x - base.x;
        moved[1] = position.y - base.y;
        moved[2] = position.z - base.z;
    }
    pthread_mutex_unlock(&lock);
    return state;
}
