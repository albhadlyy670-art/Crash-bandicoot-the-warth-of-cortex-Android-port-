/* MC PLAYER mod: calls GameActivity's mc* methods from the game thread. */
#include <SDL3/SDL.h>
#include <jni.h>
#include <stdbool.h>

#include "platform/mcjni.h"

typedef struct Call {
    JNIEnv *env;
    jobject activity;
    jmethodID method;
} Call;

static bool begin(Call *c, const char *name, const char *signature)
{
    c->env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    c->activity = c->env ? (jobject)SDL_GetAndroidActivity() : NULL;
    if (!c->activity) {
        return false;
    }
    jclass type = (*c->env)->GetObjectClass(c->env, c->activity);
    c->method = (*c->env)->GetMethodID(c->env, type, name, signature);
    (*c->env)->DeleteLocalRef(c->env, type);
    if (!c->method) {
        (*c->env)->ExceptionClear(c->env);
        (*c->env)->DeleteLocalRef(c->env, c->activity);
        return false;
    }
    return true;
}

/* False when Java threw. */
static bool finish(Call *c)
{
    bool ok = !(*c->env)->ExceptionCheck(c->env);
    if (!ok) {
        (*c->env)->ExceptionDescribe(c->env);
        (*c->env)->ExceptionClear(c->env);
    }
    (*c->env)->DeleteLocalRef(c->env, c->activity);
    return ok;
}

void nw_android_mc_start(void)
{
    Call c;
    if (begin(&c, "mcStart", "()V")) {
        (*c.env)->CallVoidMethod(c.env, c.activity, c.method);
        finish(&c);
    }
}

int nw_android_mc_state(void)
{
    Call c;
    if (!begin(&c, "mcState", "()I")) {
        return -1;
    }
    int state = (*c.env)->CallIntMethod(c.env, c.activity, c.method);
    return finish(&c) ? state : -1;
}

void nw_android_mc_status(char *out, int size)
{
    Call c;
    out[0] = '\0';
    if (!begin(&c, "mcStatus", "()Ljava/lang/String;")) {
        return;
    }
    jstring text = (jstring)(*c.env)->CallObjectMethod(c.env, c.activity, c.method);
    if (text) {
        const char *utf = (*c.env)->GetStringUTFChars(c.env, text, NULL);
        if (utf) {
            SDL_strlcpy(out, utf, (size_t)size);
            (*c.env)->ReleaseStringUTFChars(c.env, text, utf);
        }
        (*c.env)->DeleteLocalRef(c.env, text);
    }
    finish(&c);
}

bool nw_android_mc_art(uint32_t *out)
{
    Call c;
    if (!begin(&c, "mcArt", "()[I")) {
        return false;
    }
    bool ok = false;
    jintArray array = (jintArray)(*c.env)->CallObjectMethod(c.env, c.activity, c.method);
    if (array && !(*c.env)->ExceptionCheck(c.env)) {
        ok = (*c.env)->GetArrayLength(c.env, array) == 256 * 256;
        if (ok) {
            (*c.env)->GetIntArrayRegion(c.env, array, 0, 256 * 256, (jint *)out);
        }
        (*c.env)->DeleteLocalRef(c.env, array);
    }
    return finish(&c) && ok;
}

void nw_android_mc_surfaces(const float *triangles, int count)
{
    Call c;
    if (!begin(&c, "mcSurfaces", "([FI)V")) {
        return;
    }
    jfloatArray array = (*c.env)->NewFloatArray(c.env, count * 9);
    if (array) {
        (*c.env)->SetFloatArrayRegion(c.env, array, 0, count * 9, triangles);
        (*c.env)->CallVoidMethod(c.env, c.activity, c.method, array, (jint)count);
        (*c.env)->DeleteLocalRef(c.env, array);
    }
    finish(&c);
}

void nw_android_mc_place(float x, float y, float z)
{
    Call c;
    if (begin(&c, "mcPlace", "(FFF)V")) {
        (*c.env)->CallVoidMethod(c.env, c.activity, c.method, x, y, z);
        finish(&c);
    }
}

bool nw_android_mc_tick(float forward, float yaw, bool jump, bool sprint, bool sneak, float out[4])
{
    Call c;
    if (!begin(&c, "mcTick", "(FFZZZ[F)Z")) {
        return false;
    }
    bool ok = false;
    jfloatArray array = (*c.env)->NewFloatArray(c.env, 4);
    if (array) {
        ok = (*c.env)->CallBooleanMethod(c.env, c.activity, c.method, forward, yaw, (int)jump, (int)sprint, (int)sneak,
                                         array);
        if (ok && !(*c.env)->ExceptionCheck(c.env)) {
            (*c.env)->GetFloatArrayRegion(c.env, array, 0, 4, out);
        }
        (*c.env)->DeleteLocalRef(c.env, array);
    }
    return finish(&c) && ok;
}

bool nw_android_mc_act(int slot, bool use, float *out, int size)
{
    Call c;
    if (!begin(&c, "mcAct", "(IZ[F)Z")) {
        return false;
    }
    bool ok = false;
    jfloatArray array = (*c.env)->NewFloatArray(c.env, size);
    if (array) {
        ok = (*c.env)->CallBooleanMethod(c.env, c.activity, c.method, (jint)slot, (int)use, array);
        if (ok && !(*c.env)->ExceptionCheck(c.env)) {
            (*c.env)->GetFloatArrayRegion(c.env, array, 0, size, out);
        }
        (*c.env)->DeleteLocalRef(c.env, array);
    }
    return finish(&c) && ok;
}
