/* sacj_test.c: live test. The real GTA engine runs CJ on its own thread; your cj.c sends it
 * the controls and the level's triangles, and draws CJ where the engine says he is. Everything printed goes to reSA/sacj_log.txt. */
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

typedef struct { SacjVec v[3]; int surface; } SacjTri;
typedef void (*SpawnFn)(SacjVec, float);
typedef void (*GroundFn)(const SacjTri *, int);
typedef int (*PoseFn)(float *, int, float *);
typedef int (*HudFn)(float *);
typedef int (*ShotFn)(const char *);
#define MAX_BONES 64
typedef void (*TickFn)(const SacjInput *, float, SacjState *);

#define MAX_TRIS 3000

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static SacjInput input;                 /* from Crash */
static SacjTri pending[MAX_TRIS];
static int pending_count = -1;          /* -1: no new ground */
static int place_wanted, placed;
static SacjState state;                 /* from the engine */
static int running, started;
static float pose_quat[MAX_BONES * 4], pose_extra[7];
static int pose_bones;
static float hud_values[8];
static int hud_ok;

static void *engine_run(void *unused)
{
    static SacjTri tris[MAX_TRIS];
    int (*init)(const char *);
    SpawnFn spawn;
    TickFn tick;
    GroundFn ground;
    PoseFn pose;
    HudFn hud;
    ShotFn shot;
    int frames = 0;
    void *lib;
    int fd, have_cj = 0;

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
    ground = lib ? (GroundFn)dlsym(lib, "sacj_set_collision") : NULL;
    pose = lib ? (PoseFn)dlsym(lib, "sacj_get_pose") : NULL; /* NULL: an older library */
    hud = lib ? (HudFn)dlsym(lib, "sacj_get_hud") : NULL;
    shot = lib ? (ShotFn)dlsym(lib, "sacj_shot") : NULL; /* only the drawing test's library */
    if (!init || !spawn || !tick || !ground) {
        fprintf(stderr, "sacj live: cannot load: %s\n", dlerror());
        return NULL;
    }
    mkdir(GTA_DIR "/sacj_user", 0755);
    setenv("GTASA_USER_DIR", GTA_DIR "/sacj_user", 1);
    if (!init(GTA_DIR)) {
        fprintf(stderr, "sacj live: sacj_init returned 0\n");
        return NULL;
    }
    pthread_mutex_lock(&lock);
    running = 1;
    pthread_mutex_unlock(&lock);

    for (;;) {
        SacjInput in;
        SacjState out = {0};
        SacjVec start = {0.0f, 1.1f, 0.0f}; /* CJ's middle is 1 m above his feet */
        int count, place;

        pthread_mutex_lock(&lock);
        in = input;
        count = pending_count;
        if (count > 0)
            memcpy(tris, pending, (size_t)count * sizeof tris[0]);
        pending_count = -1;
        place = place_wanted;
        place_wanted = 0;
        pthread_mutex_unlock(&lock);

        if (count >= 0)
            ground(tris, count);
        if (place) {
            fprintf(stderr, "sacj live: placing CJ, %d triangles\n", count);
            spawn(start, 0.0f);
            have_cj = 1;
        }
        if (have_cj) {
            float quat[MAX_BONES * 4], extra[7], values[8];
            int have_hud;
            int bones;
            tick(&in, 1.0f / 60.0f, &out);
            bones = pose ? pose(quat, MAX_BONES, extra) : 0;
            have_hud = hud ? hud(values) : 0;
            if (shot && ++frames == 180) /* CJ has settled: GTA draws him once */
                fprintf(stderr, "sacj live: picture %s\n", shot(GTA_DIR "/sacj_shot.bmp") ? "saved" : "FAILED");
            pthread_mutex_lock(&lock);
            state = out;
            pose_bones = bones;
            hud_ok = have_hud;
            if (have_hud)
                memcpy(hud_values, values, sizeof values);
            if (bones) {
                memcpy(pose_quat, quat, (size_t)bones * 4 * sizeof quat[0]);
                memcpy(pose_extra, extra, sizeof extra);
            }
            if (place)
                placed = !place_wanted;
            pthread_mutex_unlock(&lock);
        }
        usleep(16000);
    }
}

/* Starts the engine the first time. 1 once it is running. */
int sacj_live_ready(void)
{
    int ok;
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
    pthread_mutex_lock(&lock);
    ok = running;
    pthread_mutex_unlock(&lock);
    return ok;
}

/* The ground round CJ: 9 numbers per triangle, metres from where he was placed. */
void sacj_live_ground(const float *xyz, int count)
{
    int i;
    if (count > MAX_TRIS)
        count = MAX_TRIS;
    pthread_mutex_lock(&lock);
    for (i = 0; i < count; i++) {
        memcpy(pending[i].v, xyz + i * 9, sizeof pending[i].v);
        pending[i].surface = 0;
    }
    pending_count = count;
    pthread_mutex_unlock(&lock);
}

/* Puts CJ back at the starting point, on the ground just given. */
void sacj_live_place(void)
{
    pthread_mutex_lock(&lock);
    place_wanted = 1;
    placed = 0;
    pthread_mutex_unlock(&lock);
}

/* out: x, y, z of his feet in metres from the start, then his speed in metres a second.
 * Returns 0 while he isn't placed, 1 on the ground, 2 in the air. */
int sacj_live_step(float stick_x, float stick_z, int jump, int sprint, int attack, int aim, int next, float out[6])
{
    int result = 0;
    pthread_mutex_lock(&lock);
    input.stick_x = stick_x;
    input.stick_y = stick_z;
    input.jump = jump;
    input.sprint = sprint;
    input.attack = attack;
    input.aim = aim;
    input.next_weapon = next;
    if (placed) {
        out[0] = state.pos.x;
        out[1] = state.pos.y - 1.0f;
        out[2] = state.pos.z;
        out[3] = state.vel.x;
        out[4] = state.vel.y;
        out[5] = state.vel.z;
        result = state.on_ground ? 1 : 2;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

/* CJ's live pose (see sacj.h). Returns the number of bones, 0 if there is none. */
int sacj_live_pose(float *quats, int max_bones, float extra[7])
{
    int bones;
    pthread_mutex_lock(&lock);
    bones = placed && pose_bones <= max_bones ? pose_bones : 0;
    if (bones) {
        memcpy(quats, pose_quat, (size_t)bones * 4 * sizeof quats[0]);
        memcpy(extra, pose_extra, sizeof pose_extra);
    }
    pthread_mutex_unlock(&lock);
    return bones;
}

/* health, money, hours, minutes, weapon, ammo in the clip, ammo in all, right hand's bone. */
int sacj_live_hud(float out[8])
{
    int ok;
    pthread_mutex_lock(&lock);
    ok = placed && hud_ok;
    if (ok)
        memcpy(out, hud_values, sizeof hud_values);
    pthread_mutex_unlock(&lock);
    return ok;
}
