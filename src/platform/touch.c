/* On-screen controls: finger events drive an SDL virtual gamepad, so the game's own input code is unchanged. */
#include <SDL3/SDL.h>

/* x, y: fraction of the window; r: fraction of its height */
static const struct { float x, y, r; int button; } pad_buttons[] = {
    { 0.86f, 0.84f, 0.09f, SDL_GAMEPAD_BUTTON_SOUTH },  { 0.79f, 0.68f, 0.09f, SDL_GAMEPAD_BUTTON_WEST },
    { 0.93f, 0.68f, 0.09f, SDL_GAMEPAD_BUTTON_EAST },   { 0.86f, 0.52f, 0.09f, SDL_GAMEPAD_BUTTON_NORTH },
    { 0.92f, 0.12f, 0.07f, SDL_GAMEPAD_BUTTON_START },  { 0.08f, 0.12f, 0.08f, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER },
    { 0.74f, 0.12f, 0.08f, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER },
};

static SDL_Joystick *pad;
static struct { SDL_FingerID id; int used, button; float x, y; } fingers[10];

/* Called from the game's own event loop, never from Android's UI thread. */
void nw_touch_event(const SDL_Event *e)
{
    Uint32 t = e->type;
    if (t != SDL_EVENT_FINGER_DOWN && t != SDL_EVENT_FINGER_MOTION && t != SDL_EVENT_FINGER_UP &&
        t != SDL_EVENT_FINGER_CANCELED) {
        return;
    }
    if (!pad) return;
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
                SDL_SetJoystickVirtualButton(pad, pad_buttons[i].button, true);
            }
        }
    }
    if (slot < 0) return;

    bool up = t == SDL_EVENT_FINGER_UP || t == SDL_EVENT_FINGER_CANCELED;
    if (fingers[slot].button == -1) { /* stick: drag from where the finger landed */
        float reach = 0.15f * h;
        float sx = up ? 0 : SDL_clamp((e->tfinger.x - fingers[slot].x) * w / reach, -1.0f, 1.0f);
        float sy = up ? 0 : SDL_clamp((e->tfinger.y - fingers[slot].y) * h / reach, -1.0f, 1.0f);
        SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(sx * 32767));
        SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, (Sint16)(sy * 32767));
    } else if (up && fingers[slot].button >= 0) {
        SDL_SetJoystickVirtualButton(pad, fingers[slot].button, false);
    }
    if (up) fingers[slot].used = 0;
}

void nw_touch_init(void)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Touch controls";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    pad = id ? SDL_OpenJoystick(id) : NULL;
    if (!pad) {
        SDL_Log("touch controls: %s", SDL_GetError());
        return;
    }
    /* triggers rest at the bottom of their range */
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
    SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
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
    if (!pad || !SDL_GetWindowSizeInPixels(window, &w, &h)) return;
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
