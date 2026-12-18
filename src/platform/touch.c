/* On-screen controls: finger state is merged into the game's pad. */
#include <SDL3/SDL.h>

#include "shim/shim.h"

/* x, y: fraction of the window; r: fraction of its height */
static const struct { float x, y, r; int button; } pad_buttons[] = {
    { 0.86f, 0.84f, 0.09f, SDL_GAMEPAD_BUTTON_SOUTH },  { 0.79f, 0.68f, 0.09f, SDL_GAMEPAD_BUTTON_WEST },
    { 0.93f, 0.68f, 0.09f, SDL_GAMEPAD_BUTTON_EAST },   { 0.86f, 0.52f, 0.09f, SDL_GAMEPAD_BUTTON_NORTH },
    { 0.92f, 0.12f, 0.07f, SDL_GAMEPAD_BUTTON_START },  { 0.08f, 0.12f, 0.08f, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER },
    { 0.74f, 0.12f, 0.08f, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER },
};

static bool active;
static int held[SDL_GAMEPAD_BUTTON_COUNT]; /* fingers on each button */
static bool tapped[SDL_GAMEPAD_BUTTON_COUNT]; /* so a tap shorter than one frame still counts */
static float stick_x, stick_y;
#define STICK_X 0.15f /* stick centre and radius, like pad_buttons */
#define STICK_Y 0.72f
#define STICK_R 0.15f
#define F1_X 0.5f /* opens and closes the port's menu */
#define F1_Y 0.09f
#define F1_R 0.07f
#define Q_X 0.62f /* cycles the picture quality: smooth, sharp, sharp without shadow volumes */
#define Q_Y 0.09f
#define Q_R 0.07f
extern int nw_video_quality_cycle(void);
static int quality_mode;

static void press_f1(SDL_WindowID window, bool down)
{
    SDL_Event key = { 0 };
    key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    key.key.windowID = window;
    key.key.scancode = SDL_SCANCODE_F1;
    key.key.key = SDLK_F1;
    key.key.down = down;
    SDL_PushEvent(&key);
}
static struct { SDL_FingerID id; int used, button; float x, y; } fingers[10];

/* Called from the game's own event loop, never from Android's UI thread. */
void nw_touch_event(const SDL_Event *e)
{
    Uint32 t = e->type;
    if (t != SDL_EVENT_FINGER_DOWN && t != SDL_EVENT_FINGER_MOTION && t != SDL_EVENT_FINGER_UP &&
        t != SDL_EVENT_FINGER_CANCELED) {
        return;
    }
    if (!active) return;
    int w = 16, h = 9;
    SDL_Window *win = SDL_GetWindowFromID(e->tfinger.windowID);
    if (win) SDL_GetWindowSize(win, &w, &h);

    int slot = -1, free_slot = -1;
    for (int i = 0; i < 10; i++) {
        if (fingers[i].used && fingers[i].id == e->tfinger.fingerID) slot = i;
        else if (!fingers[i].used && free_slot < 0) free_slot = i;
    }
    if (t == SDL_EVENT_FINGER_DOWN && free_slot >= 0) {
        slot = free_slot;
        fingers[slot].used = 1;
        fingers[slot].id = e->tfinger.fingerID;
        fingers[slot].x = e->tfinger.x;
        fingers[slot].y = e->tfinger.y;
        fingers[slot].button = -2; /* nothing */
        if (e->tfinger.x < 0.45f && e->tfinger.y > 0.3f) fingers[slot].button = -1; /* stick */
        float fx = (e->tfinger.x - F1_X) * w, fy = (e->tfinger.y - F1_Y) * h;
        if (SDL_sqrtf(fx * fx + fy * fy) <= F1_R * h) {
            fingers[slot].button = -3;
            press_f1(e->tfinger.windowID, true);
        }
        float qx = (e->tfinger.x - Q_X) * w, qy = (e->tfinger.y - Q_Y) * h;
        if (t == SDL_EVENT_FINGER_DOWN && SDL_sqrtf(qx * qx + qy * qy) <= Q_R * h) {
            quality_mode = nw_video_quality_cycle();
            fingers[slot].button = -3 - 1; /* nothing more on release */
        }
        for (int i = 0; i < (int)SDL_arraysize(pad_buttons); i++) {
            float dx = (e->tfinger.x - pad_buttons[i].x) * w, dy = (e->tfinger.y - pad_buttons[i].y) * h;
            if (SDL_sqrtf(dx * dx + dy * dy) <= pad_buttons[i].r * h) {
                fingers[slot].button = pad_buttons[i].button;
                held[pad_buttons[i].button]++;
                tapped[pad_buttons[i].button] = true;
            }
        }
    }
    if (slot < 0) return;

    bool up = t == SDL_EVENT_FINGER_UP || t == SDL_EVENT_FINGER_CANCELED;
    if (fingers[slot].button == -1) { /* stick: distance from its centre */
        float reach = STICK_R * h;
        float sx = up ? 0 : SDL_clamp((e->tfinger.x - STICK_X) * w / reach, -1.0f, 1.0f);
        float sy = up ? 0 : SDL_clamp((e->tfinger.y - STICK_Y) * h / reach, -1.0f, 1.0f);
        stick_x = sx;
        stick_y = sy;
    } else if (up && fingers[slot].button == -3) {
        press_f1(e->tfinger.windowID, false);
    } else if (up && fingers[slot].button >= 0) {
        held[fingers[slot].button]--;
    }
    if (up) fingers[slot].used = 0;
}

void nw_touch_init(void)
{
    active = true;
}

/* Adds the touch state to what the game reads this frame. */
void nw_touch_apply(NwPadInput *in)
{
    static const struct { int button; uint16_t bit; } map[] = {
        { SDL_GAMEPAD_BUTTON_SOUTH, NW_PAD_CROSS },      { SDL_GAMEPAD_BUTTON_WEST, NW_PAD_SQUARE },
        { SDL_GAMEPAD_BUTTON_EAST, NW_PAD_CIRCLE },      { SDL_GAMEPAD_BUTTON_NORTH, NW_PAD_TRIANGLE },
        { SDL_GAMEPAD_BUTTON_START, NW_PAD_START },      { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, NW_PAD_L1 },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, NW_PAD_R1 },
    };
    for (int i = 0; i < (int)SDL_arraysize(map); i++) {
        if (held[map[i].button] > 0 || tapped[map[i].button]) in->buttons |= map[i].bit;
        tapped[map[i].button] = false;
    }
    if (stick_x != 0 || stick_y != 0) {
        in->lx = (uint8_t)(128 + stick_x * 127);
        in->ly = (uint8_t)(128 + stick_y * 127);
    }
    /* menus read the D-pad */
    if (stick_x < -0.6f) in->buttons |= NW_PAD_LEFT;
    if (stick_x > 0.6f) in->buttons |= NW_PAD_RIGHT;
    if (stick_y < -0.6f) in->buttons |= NW_PAD_UP;
    if (stick_y > 0.6f) in->buttons |= NW_PAD_DOWN;
}

/* Hollow squares drawn with scissored clears: no shaders or textures needed. */
typedef void (*nw_box4)(int, int, int, int);
typedef void (*nw_rgba)(float, float, float, float);
typedef void (*nw_u)(unsigned int);

/* A ring (inner > 0) or disc out of thin scissored rows. */
static void circle(nw_box4 scissor, nw_u clear, int cx, int cy, int outer, int inner, int row)
{
    for (int y = -outer; y < outer; y += row) {
        float m = y + row * 0.5f;
        int a = (int)SDL_sqrtf(SDL_max((float)outer * outer - m * m, 0.0f));
        int b = (int)SDL_sqrtf(SDL_max((float)inner * inner - m * m, 0.0f));
        if (b > 0) {
            scissor(cx - a, cy + y, a - b, row);
            clear(0x4000);
            scissor(cx + b, cy + y, a - b, row);
        } else {
            scissor(cx - a, cy + y, 2 * a, row);
        }
        clear(0x4000); /* GL_COLOR_BUFFER_BIT */
    }
}

void nw_touch_draw(SDL_Window *window)
{
    nw_box4 scissor = (nw_box4)SDL_GL_GetProcAddress("glScissor");
    nw_rgba color = (nw_rgba)SDL_GL_GetProcAddress("glClearColor");
    nw_u clear = (nw_u)SDL_GL_GetProcAddress("glClear");
    nw_u enable = (nw_u)SDL_GL_GetProcAddress("glEnable");
    nw_u disable = (nw_u)SDL_GL_GetProcAddress("glDisable");
    int w, h;
    if (!active || !SDL_GetWindowSizeInPixels(window, &w, &h)) return;
    enable(0x0C11); /* GL_SCISSOR_TEST */
    static const float rgb[][3] = { {0.3f,0.5f,1}, {1,0.4f,0.8f}, {1,0.2f,0.2f}, {0.2f,1,0.4f},
                                    {1,1,1}, {1,1,0.3f}, {1,1,0.3f} };
    int line = h / 180 + 1;
    for (int i = 0; i < (int)SDL_arraysize(pad_buttons); i++) {
        int r = (int)(pad_buttons[i].r * 0.8f * h);
        color(rgb[i][0], rgb[i][1], rgb[i][2], 1.0f);
        circle(scissor, clear, (int)(pad_buttons[i].x * w), (int)((1.0f - pad_buttons[i].y) * h), r, r - line, line);
    }
    /* F1: three bars, the usual menu sign */
    int fx = (int)(F1_X * w), fy = (int)((1.0f - F1_Y) * h), fr = (int)(F1_R * 0.5f * h);
    color(0.9f, 0.9f, 0.9f, 1.0f);
    for (int i = -1; i <= 1; i++) {
        scissor(fx - fr, fy + i * fr * 2 / 3 - line, 2 * fr, 2 * line);
        clear(0x4000);
    }
    /* Q: a ring with one, two or three dots for the quality mode */
    color(0.6f, 0.9f, 1.0f, 1.0f);
    int qxp = (int)(Q_X * w), qyp = (int)((1.0f - Q_Y) * h), qr = (int)(Q_R * 0.8f * h);
    circle(scissor, clear, qxp, qyp, qr, qr - line, line);
    for (int i = 0; i <= quality_mode; i++) {
        int dot = qr / 4, dx = (int)((i - quality_mode * 0.5f) * dot * 3);
        scissor(qxp + dx - dot, qyp - dot, 2 * dot, 2 * dot);
        clear(0x4000);
    }
    /* analog stick: base ring and a knob that follows the finger */
    float len = SDL_sqrtf(stick_x * stick_x + stick_y * stick_y), fit = len > 1.0f ? 1.0f / len : 1.0f;
    int sx = (int)(STICK_X * w), sy = (int)((1.0f - STICK_Y) * h), sr = (int)(STICK_R * h);
    color(0.8f, 0.8f, 0.8f, 1.0f);
    circle(scissor, clear, sx, sy, sr, sr - 2 * line, line);
    circle(scissor, clear, sx + (int)(stick_x * fit * sr), sy - (int)(stick_y * fit * sr), sr * 2 / 5, 0, line);
    disable(0x0C11);
}
