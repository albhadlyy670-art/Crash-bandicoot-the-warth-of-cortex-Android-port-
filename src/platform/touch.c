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
    if (fingers[slot].button == -1) { /* stick: drag from where the finger landed */
        float reach = 0.15f * h;
        float sx = up ? 0 : SDL_clamp((e->tfinger.x - fingers[slot].x) * w / reach, -1.0f, 1.0f);
        float sy = up ? 0 : SDL_clamp((e->tfinger.y - fingers[slot].y) * h / reach, -1.0f, 1.0f);
        stick_x = sx;
        stick_y = sy;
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
    for (int i = 0; i <= (int)SDL_arraysize(pad_buttons); i++) {
        static const float rgb[][3] = { {0.3f,0.5f,1}, {1,0.4f,0.8f}, {1,0.2f,0.2f}, {0.2f,1,0.4f},
                                        {1,1,1}, {1,1,0.3f}, {1,1,0.3f}, {0.8f,0.8f,0.8f} };
        bool stick = i == (int)SDL_arraysize(pad_buttons); /* last: the stick area */
        int r = (int)((stick ? 0.13f : pad_buttons[i].r * 0.75f) * h);
        int x = (int)((stick ? 0.14f : pad_buttons[i].x) * w) - r;
        int y = (int)((1.0f - (stick ? 0.72f : pad_buttons[i].y)) * h) - r;
        int line = h / 150 + 1;
        color(rgb[i][0], rgb[i][1], rgb[i][2], 1.0f);
        const int edge[4][4] = { {x, y, 2*r, line}, {x, y+2*r-line, 2*r, line},
                                 {x, y, line, 2*r}, {x+2*r-line, y, line, 2*r} };
        for (int e = 0; e < 4; e++) {
            scissor(edge[e][0], edge[e][1], edge[e][2], edge[e][3]);
            clear(0x4000); /* GL_COLOR_BUFFER_BIT */
        }
    }
    disable(0x0C11);
}
