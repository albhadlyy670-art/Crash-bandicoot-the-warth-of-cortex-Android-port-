/* ZALITH CRAFT mod: talks to the crashbridge mod in Minecraft 1.14.4 over UDP on this phone. */
#include <SDL3/SDL.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <jni.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "platform/zclink.h"

#define PORT 25599
#define LOST_MS 1000
#define BUILD_MS 5000 /* the first answer waits for Minecraft to build */
#define PER_PACKET 40

static int sock = -1;
static int place_id;
static float start[3], last[5];
static Uint64 ready_at, pinged_at, position_at, placed_at;

static void send_text(const char *text)
{
    struct sockaddr_in to = { 0 };
    to.sin_family = AF_INET;
    to.sin_port = htons(PORT);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (sock >= 0) {
        sendto(sock, text, strlen(text), 0, (struct sockaddr *)&to, sizeof(to));
    }
}

/* Takes in every answer that has arrived. Never waits, so Crash cannot freeze. */
static void drain(void)
{
    char text[256];
    ssize_t n;
    while (sock >= 0 && (n = recv(sock, text, sizeof(text) - 1, 0)) > 0) {
        text[n] = '\0';
        int id, ground;
        float x, y, z, health;
        if (strcmp(text, "HI ready") == 0) {
            ready_at = SDL_GetTicks();
        } else if (sscanf(text, "P %d %f %f %f %d %f", &id, &x, &y, &z, &ground, &health) == 6) {
            ready_at = SDL_GetTicks();
            if (id == place_id) {
                last[0] = x, last[1] = y, last[2] = z, last[3] = (float)ground, last[4] = health;
                position_at = ready_at;
            }
        }
    }
}

void nw_zc_link_start(void)
{
    if (sock >= 0) {
        return;
    }
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock >= 0) {
        fcntl(sock, F_SETFL, O_NONBLOCK);
    }
}

int nw_zc_link_state(void)
{
    Uint64 now = SDL_GetTicks();
    if (now - pinged_at >= 200) {
        pinged_at = now;
        send_text("HI");
    }
    drain();
    return ready_at != 0 && now - ready_at < LOST_MS ? 2 : 1;
}

void nw_zc_link_place(float x, float y, float z)
{
    /* Starts from the clock, so that a restarted Crash does not reuse a number. */
    place_id = place_id ? place_id + 1 : (int)(SDL_GetPerformanceCounter() % 1000000) + 1;
    start[0] = last[0] = x, start[1] = last[1] = y, start[2] = last[2] = z;
    last[3] = 1.0f;
    last[4] = 20.0f;
    placed_at = SDL_GetTicks();
    position_at = 0;
}

bool nw_zc_link_tick(float forward, float side, float yaw, float pitch, float fov, bool jump, bool sprint, bool sneak,
                     int slot, bool attack, bool use, float out[5])
{
    char text[200];
    SDL_snprintf(text, sizeof(text), "T %d %.4f %.4f %.4f %.1f %.2f %d %d %d %d %.1f %.2f %.2f %d %d", place_id, start[0], start[1], start[2],
                 forward, yaw, (int)jump, (int)sprint, (int)sneak, slot, side, pitch, fov,
                 (int)attack, (int)use);
    send_text(text);
    drain();
    Uint64 heard = position_at ? position_at : placed_at;
    if (SDL_GetTicks() - heard > (position_at ? LOST_MS : BUILD_MS)) {
        return false;
    }
    memcpy(out, last, sizeof(last));
    return true;
}


void nw_zc_link_surfaces(const float *triangles, int count, float cx, float cy, float cz)
{
    static int batch;
    char text[6000];
    int parts = count ? (count + PER_PACKET - 1) / PER_PACKET : 1;
    batch++;
    for (int part = 0; part < parts; part++) {
        int at = SDL_snprintf(text, sizeof(text), "S %d %d %d %d %.1f %.1f %.1f", place_id, batch, part, parts, cx, cy, cz);
        for (int i = part * PER_PACKET; i < count && i < (part + 1) * PER_PACKET; i++) {
            for (int k = 0; k < 9 && at < (int)sizeof(text) - 16; k++) {
                at += SDL_snprintf(text + at, sizeof(text) - (size_t)at, " %.2f", triangles[i * 9 + k]);
            }
        }
        send_text(text);
    }
}

void nw_zc_link_overlay(void)
{
    static Uint64 at;
    if (SDL_GetTicks() - at < 200) {
        return;
    }
    at = SDL_GetTicks();
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    if (!env || (*env)->PushLocalFrame(env, 16) != 0) {
        return;
    }
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (activity) {
        /* The activity's own loader finds the app's classes from any thread. */
        jclass type = (*env)->GetObjectClass(env, activity);
        jmethodID get = (*env)->GetMethodID(env, type, "getClassLoader", "()Ljava/lang/ClassLoader;");
        jobject loader = (*env)->CallObjectMethod(env, activity, get);
        jclass loader_type = (*env)->GetObjectClass(env, loader);
        jmethodID load = (*env)->GetMethodID(env, loader_type, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        jstring name = (*env)->NewStringUTF(env, "nw.crashcraft.CraftOverlay");
        jclass overlay = (jclass)(*env)->CallObjectMethod(env, loader, load, name);
        if (!(*env)->ExceptionCheck(env) && overlay) {
            jmethodID keep = (*env)->GetStaticMethodID(env, overlay, "keep", "(Landroid/app/Activity;)V");
            if (keep) {
                (*env)->CallStaticVoidMethod(env, overlay, keep, activity);
            }
        }
        if ((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionClear(env);
        }
    }
    (*env)->PopLocalFrame(env, NULL);
}
