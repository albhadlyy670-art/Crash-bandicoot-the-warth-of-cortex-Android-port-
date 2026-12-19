/* On-screen controls. Finger state is merged into the game's pad. The EDIT button lets every control be moved and
 * resized, and the layout is kept in a file in the app's storage. */
#include <SDL3/SDL.h>

#include "shim/shim.h"

enum { K_BTN, K_STICK, K_F1, K_Q, K_EDIT, K_PERF };
typedef struct Ctl {
    float x, y, r; /* centre as a fraction of the window, radius as a fraction of its height */
    int kind;
    unsigned code; /* the pad bit of a K_BTN */
    float c[3];
} Ctl;

#define NCTL 16
#define EDIT_INDEX 14
#define STICK_INDEX 11
static const Ctl defaults[NCTL] = {
    { 0.86f, 0.84f, 0.09f, K_BTN, NW_PAD_CROSS, { 0.3f, 0.5f, 1.0f } },
    { 0.79f, 0.68f, 0.09f, K_BTN, NW_PAD_SQUARE, { 1.0f, 0.4f, 0.8f } },
    { 0.93f, 0.68f, 0.09f, K_BTN, NW_PAD_CIRCLE, { 1.0f, 0.2f, 0.2f } },
    { 0.86f, 0.52f, 0.09f, K_BTN, NW_PAD_TRIANGLE, { 0.2f, 1.0f, 0.4f } },
    { 0.93f, 0.12f, 0.07f, K_BTN, NW_PAD_START, { 1.0f, 1.0f, 1.0f } },
    { 0.07f, 0.12f, 0.07f, K_BTN, NW_PAD_L1, { 1.0f, 1.0f, 0.3f } },
    { 0.14f, 0.12f, 0.07f, K_BTN, NW_PAD_L2, { 1.0f, 0.7f, 0.2f } },
    { 0.21f, 0.12f, 0.06f, K_BTN, NW_PAD_L3, { 0.8f, 0.8f, 0.8f } },
    { 0.77f, 0.12f, 0.07f, K_BTN, NW_PAD_R1, { 1.0f, 1.0f, 0.3f } },
    { 0.85f, 0.12f, 0.07f, K_BTN, NW_PAD_R2, { 1.0f, 0.7f, 0.2f } },
    { 0.69f, 0.12f, 0.06f, K_BTN, NW_PAD_R3, { 0.8f, 0.8f, 0.8f } },
    { 0.15f, 0.72f, 0.15f, K_STICK, 0, { 0.8f, 0.8f, 0.8f } },
    { 0.45f, 0.09f, 0.07f, K_F1, 0, { 0.9f, 0.9f, 0.9f } },
    { 0.58f, 0.09f, 0.07f, K_Q, 0, { 0.6f, 0.9f, 1.0f } },
    { 0.32f, 0.09f, 0.07f, K_EDIT, 0, { 1.0f, 0.6f, 0.1f } },
    { 0.45f, 0.27f, 0.07f, K_PERF, 0, { 0.5f, 1.0f, 0.5f } }, /* shows the speed overlay */
};
/* only while editing: smaller, bigger, back to the defaults */
static const Ctl edit_ctl[3] = {
    { 0.44f, 0.50f, 0.06f, 0, 0, { 0.6f, 1.0f, 0.6f } },
    { 0.56f, 0.50f, 0.06f, 0, 0, { 1.0f, 0.6f, 0.6f } },
    { 0.50f, 0.66f, 0.06f, 0, 0, { 1.0f, 1.0f, 0.6f } },
};

extern int nw_video_quality_cycle(void);
extern int nw_perf_show;

static Ctl ctl[NCTL];
static bool active, editing;
static int selected = -1;
static int quality_mode;
static int pressed[NCTL];
static bool tapped[NCTL];
static float stick_x, stick_y;
static struct { bool used; SDL_FingerID id; int ctl; float gx, gy; } fingers[10];

static const char *layout_path(void)
{
    static char path[600];
    char *dir = SDL_GetPrefPath("nuworld", "crashwoc");
    if (!dir) return NULL;
    SDL_snprintf(path, sizeof(path), "%stouch-layout.txt", dir);
    SDL_free(dir);
    return path;
}

static void save_layout(void)
{
    const char *path = layout_path();
    char text[2048];
    int n = SDL_snprintf(text, sizeof(text), "NWTOUCH1\n");
    for (int i = 0; i < NCTL && path; i++) {
        n += SDL_snprintf(text + n, sizeof(text) - (size_t)n, "%.4f %.4f %.4f\n", ctl[i].x, ctl[i].y, ctl[i].r);
    }
    if (path) SDL_SaveFile(path, text, (size_t)n);
}

static void load_layout(void)
{
    const char *path = layout_path();
    size_t size = 0;
    char *text = path ? SDL_LoadFile(path, &size) : NULL;
    if (!text) return;
    if (size > 9 && !SDL_strncmp(text, "NWTOUCH1\n", 9)) {
        const char *p = text + 9;
        for (int i = 0; i < NCTL; i++) {
            float x, y, r;
            if (SDL_sscanf(p, "%f %f %f", &x, &y, &r) != 3) break;
            ctl[i].x = SDL_clamp(x, 0.02f, 0.98f);
            ctl[i].y = SDL_clamp(y, 0.02f, 0.98f);
            ctl[i].r = SDL_clamp(r, 0.03f, 0.25f);
            p = SDL_strchr(p, '\n');
            if (!p) break;
            p++;
        }
    }
    SDL_free(text);
}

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

static bool inside(const Ctl *c, float fx, float fy, int w, int h, float grow)
{
    float dx = (fx - c->x) * w, dy = (fy - c->y) * h;
    return SDL_sqrtf(dx * dx + dy * dy) <= c->r * h * grow;
}

/* 0..NCTL-1 a control, 100..102 an edit control, -1 none */
static int hit(float fx, float fy, int w, int h)
{
    if (editing) {
        for (int i = 0; i < 3; i++) {
            if (inside(&edit_ctl[i], fx, fy, w, h, 1.0f)) return 100 + i;
        }
    }
    for (int i = 0; i < NCTL; i++) {
        if (inside(&ctl[i], fx, fy, w, h, ctl[i].kind == K_STICK ? 1.4f : 1.0f)) return i;
    }
    return -1;
}

static void stick_to(float fx, float fy, int w, int h)
{
    const Ctl *s = &ctl[STICK_INDEX];
    stick_x = SDL_clamp((fx - s->x) * w / (s->r * h), -1.0f, 1.0f);
    stick_y = SDL_clamp((fy - s->y) * h / (s->r * h), -1.0f, 1.0f);
}

static void release_all(void)
{
    SDL_zero(pressed);
    SDL_zero(tapped);
    stick_x = stick_y = 0;
}

/* Called from the game's own event loop, never from Android's UI thread. */
void nw_touch_event(const SDL_Event *e)
{
    Uint32 t = e->type;
    if (!active || (t != SDL_EVENT_FINGER_DOWN && t != SDL_EVENT_FINGER_MOTION && t != SDL_EVENT_FINGER_UP &&
                    t != SDL_EVENT_FINGER_CANCELED)) {
        return;
    }
    int w = 16, h = 9;
    SDL_Window *win = SDL_GetWindowFromID(e->tfinger.windowID);
    if (win) SDL_GetWindowSize(win, &w, &h);
    float fx = e->tfinger.x, fy = e->tfinger.y;

    int slot = -1, free_slot = -1;
    for (int i = 0; i < 10; i++) {
        if (fingers[i].used && fingers[i].id == e->tfinger.fingerID) slot = i;
        else if (!fingers[i].used && free_slot < 0) free_slot = i;
    }
    if (t == SDL_EVENT_FINGER_DOWN && free_slot >= 0) {
        slot = free_slot;
        int i = hit(fx, fy, w, h);
        fingers[slot].used = true;
        fingers[slot].id = e->tfinger.fingerID;
        fingers[slot].ctl = -1;
        if (i == EDIT_INDEX) {
            editing = !editing;
            selected = -1;
            release_all();
            if (!editing) save_layout();
        } else if (editing) {
            if (i >= 100) {
                int c = selected;
                if (i == 102) {
                    SDL_memcpy(ctl, defaults, sizeof(ctl));
                    save_layout();
                } else if (c >= 0) {
                    ctl[c].r = SDL_clamp(ctl[c].r + (i == 100 ? 0.01f : -0.01f), 0.03f, 0.25f);
                }
            } else if (i >= 0) {
                selected = i;
                fingers[slot].ctl = i;
                fingers[slot].gx = fx - ctl[i].x;
                fingers[slot].gy = fy - ctl[i].y;
            }
        } else if (i >= 0) {
            fingers[slot].ctl = i;
            switch (ctl[i].kind) {
            case K_BTN:
                pressed[i]++;
                tapped[i] = true;
                break;
            case K_STICK:
                stick_to(fx, fy, w, h);
                break;
            case K_F1:
                press_f1(e->tfinger.windowID, true);
                break;
            case K_Q:
                quality_mode = nw_video_quality_cycle();
                break;
            case K_PERF:
                nw_perf_show = !nw_perf_show;
                break;
            }
        }
        return;
    }
    if (slot < 0) return;

    int i = fingers[slot].ctl;
    bool up = t == SDL_EVENT_FINGER_UP || t == SDL_EVENT_FINGER_CANCELED;
    if (editing) {
        if (i >= 0 && i < NCTL && i != EDIT_INDEX && !up) {
            ctl[i].x = SDL_clamp(fx - fingers[slot].gx, 0.02f, 0.98f);
            ctl[i].y = SDL_clamp(fy - fingers[slot].gy, 0.02f, 0.98f);
        }
    } else if (i >= 0 && i < NCTL) {
        if (ctl[i].kind == K_STICK) {
            if (up) stick_x = stick_y = 0;
            else stick_to(fx, fy, w, h);
        } else if (up && ctl[i].kind == K_BTN && pressed[i] > 0) {
            pressed[i]--;
        } else if (up && ctl[i].kind == K_F1) {
            press_f1(e->tfinger.windowID, false);
        }
    }
    if (up) fingers[slot].used = false;
}

void nw_touch_init(void)
{
    SDL_memcpy(ctl, defaults, sizeof(ctl));
    load_layout();
    active = true;
}

/* Adds the touch state to what the game reads this frame. */
void nw_touch_apply(NwPadInput *in)
{
    for (int i = 0; i < NCTL; i++) {
        if (ctl[i].kind != K_BTN) continue;
        if (pressed[i] > 0 || tapped[i]) {
            in->buttons |= (uint16_t)ctl[i].code;
            if (ctl[i].code == NW_PAD_L2) in->l2 = 0xFF;
            if (ctl[i].code == NW_PAD_R2) in->r2 = 0xFF;
        }
        tapped[i] = false;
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

/* Rings and discs out of thin scissored rows: no shaders or textures needed. */
typedef void (*nw_box4)(int, int, int, int);
typedef void (*nw_rgba)(float, float, float, float);
typedef void (*nw_u)(unsigned int);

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

static void bar(nw_box4 scissor, nw_u clear, int cx, int cy, int hw, int hh)
{
    scissor(cx - hw, cy - hh, 2 * hw, 2 * hh);
    clear(0x4000);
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
    int line = h / 180 + 1;
    for (int i = 0; i < NCTL; i++) {
        const Ctl *c = &ctl[i];
        int cx = (int)(c->x * w), cy = (int)((1.0f - c->y) * h);
        int r = (int)(c->r * (c->kind == K_BTN ? 0.8f : c->kind == K_STICK ? 1.0f : 0.8f) * h);
        color(c->c[0], c->c[1], c->c[2], 1.0f);
        if (c->kind == K_STICK) {
            float len = SDL_sqrtf(stick_x * stick_x + stick_y * stick_y), fit = len > 1.0f ? 1.0f / len : 1.0f;
            circle(scissor, clear, cx, cy, r, r - 2 * line, line);
            circle(scissor, clear, cx + (int)(stick_x * fit * r), cy - (int)(stick_y * fit * r), r * 2 / 5, 0, line);
            continue;
        }
        circle(scissor, clear, cx, cy, r, r - line, line);
        if (c->kind == K_F1) { /* three bars: the menu */
            for (int k = -1; k <= 1; k++) bar(scissor, clear, cx, cy + k * r / 3, r / 2, line);
        } else if (c->kind == K_Q) { /* one or two dots: the picture quality */
            for (int k = 0; k <= quality_mode; k++) {
                int dot = r / 4, dx = (int)((k - quality_mode * 0.5f) * dot * 3);
                bar(scissor, clear, cx + dx, cy, dot, dot);
            }
        } else if (c->kind == K_PERF) { /* three bars of different heights, filled when the overlay is on */
            for (int k = -1; k <= 1; k++) bar(scissor, clear, cx + k * r / 3, cy, line * (nw_perf_show ? 3 : 1), r / 4 + (k + 1) * r / 8);
        } else if (c->kind == K_EDIT) { /* a filled centre while editing */
            bar(scissor, clear, cx, cy, editing ? r / 2 : r / 5, editing ? r / 2 : line);
        }
        if (editing && i == selected) circle(scissor, clear, cx, cy, r + 4 * line, r + 2 * line, line);
    }
    if (editing) {
        for (int i = 0; i < 3; i++) {
            const Ctl *c = &edit_ctl[i];
            int cx = (int)(c->x * w), cy = (int)((1.0f - c->y) * h), r = (int)(c->r * 0.8f * h);
            color(c->c[0], c->c[1], c->c[2], 1.0f);
            circle(scissor, clear, cx, cy, r, r - line, line);
            bar(scissor, clear, cx, cy, r / 2, line); /* the bar of + and - */
            if (i == 0) bar(scissor, clear, cx, cy, line, r / 2); /* + */
            if (i == 2) bar(scissor, clear, cx, cy, r / 3, r / 3); /* reset: a filled square */
        }
    }
    disable(0x0C11);
}
