/* On-screen controls. Finger state is merged into the game's pad. The EDIT button lets every control be moved and
 * resized, and the layout is kept in a file in the app's storage. */
#include <SDL3/SDL.h>

#include "platform/item_art.h"
#include "platform/touch_hud.h"
#include "shim/shim.h"

NwHotbar nw_hotbar;

enum { K_BTN, K_STICK, K_F1, K_Q, K_EDIT, K_PERF, K_RSTICK };
typedef struct Ctl {
    float x, y, r; /* centre as a fraction of the window, radius as a fraction of its height */
    int kind;
    unsigned code; /* the pad bit of a K_BTN */
    float c[3];
} Ctl;

#define NCTL 17
#define RSTICK_INDEX 16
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
    { 0.645f, 0.70f, 0.13f, K_RSTICK, 0, { 0.6f, 0.9f, 0.9f } }, /* BLOCK BUILD: looking */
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
static float stick_x, stick_y, look_x, look_y;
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
        if (ctl[i].kind == K_RSTICK && !editing && (nw_hotbar.visible <= 0 || nw_hotbar.no_look)) continue;
        if (inside(&ctl[i], fx, fy, w, h, ctl[i].kind == K_STICK || ctl[i].kind == K_RSTICK ? 1.3f : 1.0f)) return i;
    }
    return -1;
}

static void stick_to(float fx, float fy, int w, int h)
{
    const Ctl *s = &ctl[STICK_INDEX];
    stick_x = SDL_clamp((fx - s->x) * w / (s->r * h), -1.0f, 1.0f);
    stick_y = SDL_clamp((fy - s->y) * h / (s->r * h), -1.0f, 1.0f);
}

static void look_to(float fx, float fy, int w, int h)
{
    const Ctl *s = &ctl[RSTICK_INDEX];
    look_x = SDL_clamp((fx - s->x) * w / (s->r * h), -1.0f, 1.0f);
    look_y = SDL_clamp((fy - s->y) * h / (s->r * h), -1.0f, 1.0f);
}

/* The item bar, bottom centre: its slot size and top left corner in pixels. */
static float bar_slot(int w, int h, float *x, float *y)
{
    float size = h * 0.095f;
    *x = w * 0.5f - size * NW_HOTBAR_SLOTS * 0.5f;
    *y = h - size - h * 0.015f;
    return size;
}

static void release_all(void)
{
    look_x = look_y = 0;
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
        float bx, by, size = bar_slot(w, h, &bx, &by);
        if (!editing && nw_hotbar.visible > 0 && fy * h >= by && fx * w >= bx && fx * w < bx + size * NW_HOTBAR_SLOTS) {
            nw_hotbar.tap = (int)((fx * w - bx) / size) + 1;
            fingers[slot].used = true;
            fingers[slot].id = e->tfinger.fingerID;
            fingers[slot].ctl = -1;
            return;
        }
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
            case K_RSTICK:
                look_to(fx, fy, w, h);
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
        } else if (ctl[i].kind == K_RSTICK) {
            if (up) look_x = look_y = 0;
            else look_to(fx, fy, w, h);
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
    if (nw_hotbar.visible > 0 && (look_x != 0 || look_y != 0)) {
        in->rx = (uint8_t)(128 + look_x * 127);
        in->ry = (uint8_t)(128 + look_y * 127);
    }
    /* menus read the D-pad */
    if (stick_x < -0.6f) in->buttons |= NW_PAD_LEFT;
    if (stick_x > 0.6f) in->buttons |= NW_PAD_RIGHT;
    if (stick_y < -0.6f) in->buttons |= NW_PAD_UP;
    if (stick_y > 0.6f) in->buttons |= NW_PAD_DOWN;
}

/* The controls are drawn as one batch of triangles: one buffer upload and one draw call a frame. */
typedef struct Vert {
    float x, y;
    uint8_t r, g, b, a;
} Vert;
#define MAX_VERTS 98304
static Vert verts[MAX_VERTS];
static int nverts;
static uint8_t cur[4];

static void put(float x, float y)
{
    if (nverts < MAX_VERTS) verts[nverts++] = (Vert){ x, y, cur[0], cur[1], cur[2], cur[3] };
}
static void quad(float cx, float cy, float hw, float hh)
{
    put(cx - hw, cy - hh); put(cx + hw, cy - hh); put(cx - hw, cy + hh);
    put(cx + hw, cy - hh); put(cx + hw, cy + hh); put(cx - hw, cy + hh);
}
#define SEGMENTS 40
static void ring(float cx, float cy, float outer, float inner)
{
    for (int i = 0; i < SEGMENTS; i++) {
        float a0 = (float)i * 6.2831853f / SEGMENTS, a1 = (float)(i + 1) * 6.2831853f / SEGMENTS;
        float c0 = SDL_cosf(a0), s0 = SDL_sinf(a0), c1 = SDL_cosf(a1), s1 = SDL_sinf(a1);
        put(cx + c0 * outer, cy + s0 * outer); put(cx + c1 * outer, cy + s1 * outer); put(cx + c0 * inner, cy + s0 * inner);
        put(cx + c1 * outer, cy + s1 * outer); put(cx + c1 * inner, cy + s1 * inner); put(cx + c0 * inner, cy + s0 * inner);
    }
}
static void disc(float cx, float cy, float r)
{
    for (int i = 0; i < SEGMENTS; i++) {
        float a0 = (float)i * 6.2831853f / SEGMENTS, a1 = (float)(i + 1) * 6.2831853f / SEGMENTS;
        put(cx, cy); put(cx + SDL_cosf(a0) * r, cy + SDL_sinf(a0) * r); put(cx + SDL_cosf(a1) * r, cy + SDL_sinf(a1) * r);
    }
}
static void colour(const float c[3])
{
    cur[0] = (uint8_t)(c[0] * 255.0f); cur[1] = (uint8_t)(c[1] * 255.0f); cur[2] = (uint8_t)(c[2] * 255.0f); cur[3] = 255;
}

/* GL entry points, fetched once */
typedef unsigned (*fn_u_u)(unsigned);
typedef void (*fn_v_u)(unsigned);
typedef void (*fn_v_uu)(unsigned, unsigned);
static struct {
    bool ready, failed;
    unsigned program, vao, vbo;
    int size_location;
    unsigned (*CreateShader)(unsigned);
    void (*ShaderSource)(unsigned, int, const char *const *, const int *);
    void (*CompileShader)(unsigned);
    unsigned (*CreateProgram)(void);
    void (*AttachShader)(unsigned, unsigned);
    void (*LinkProgram)(unsigned);
    void (*GetProgramiv)(unsigned, unsigned, int *);
    int (*GetUniformLocation)(unsigned, const char *);
    void (*UseProgram)(unsigned);
    void (*Uniform2f)(int, float, float);
    void (*GenBuffers)(int, unsigned *);
    void (*BindBuffer)(unsigned, unsigned);
    void (*BufferData)(unsigned, long, const void *, unsigned);
    void (*GenVertexArrays)(int, unsigned *);
    void (*BindVertexArray)(unsigned);
    void (*EnableVertexAttribArray)(unsigned);
    void (*VertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void *);
    void (*DrawArrays)(unsigned, int, int);
    void (*GetIntegerv)(unsigned, int *);
    unsigned char (*IsEnabled)(unsigned);
    void (*Enable)(unsigned);
    void (*Disable)(unsigned);
    void (*Viewport)(int, int, int, int);
} gl;

static bool gl_start(void)
{
    if (gl.ready || gl.failed) return gl.ready;
#define LOAD(field, name) gl.field = (void *)SDL_GL_GetProcAddress(name)
    LOAD(CreateShader, "glCreateShader"); LOAD(ShaderSource, "glShaderSource"); LOAD(CompileShader, "glCompileShader");
    LOAD(CreateProgram, "glCreateProgram"); LOAD(AttachShader, "glAttachShader"); LOAD(LinkProgram, "glLinkProgram");
    LOAD(GetProgramiv, "glGetProgramiv"); LOAD(GetUniformLocation, "glGetUniformLocation"); LOAD(UseProgram, "glUseProgram");
    LOAD(Uniform2f, "glUniform2f"); LOAD(GenBuffers, "glGenBuffers"); LOAD(BindBuffer, "glBindBuffer");
    LOAD(BufferData, "glBufferData"); LOAD(GenVertexArrays, "glGenVertexArrays"); LOAD(BindVertexArray, "glBindVertexArray");
    LOAD(EnableVertexAttribArray, "glEnableVertexAttribArray"); LOAD(VertexAttribPointer, "glVertexAttribPointer");
    LOAD(DrawArrays, "glDrawArrays"); LOAD(GetIntegerv, "glGetIntegerv"); LOAD(IsEnabled, "glIsEnabled");
    LOAD(Enable, "glEnable"); LOAD(Disable, "glDisable"); LOAD(Viewport, "glViewport");
#undef LOAD
    static const char *vs =
        "#version 300 es\n"
        "layout(location = 0) in vec2 a_pos;\n"
        "layout(location = 1) in vec4 a_col;\n"
        "uniform vec2 u_size;\n"
        "out vec4 v_col;\n"
        "void main() {\n"
        "  v_col = a_col;\n"
        "  gl_Position = vec4(a_pos.x / u_size.x * 2.0 - 1.0, 1.0 - a_pos.y / u_size.y * 2.0, 0.0, 1.0);\n"
        "}\n";
    static const char *fs =
        "#version 300 es\n"
        "precision mediump float;\n"
        "in vec4 v_col;\n"
        "out vec4 o_col;\n"
        "void main() { o_col = v_col; }\n";
    unsigned v = gl.CreateShader(0x8B31), f = gl.CreateShader(0x8B30); /* vertex, fragment */
    gl.ShaderSource(v, 1, &vs, NULL);
    gl.CompileShader(v);
    gl.ShaderSource(f, 1, &fs, NULL);
    gl.CompileShader(f);
    gl.program = gl.CreateProgram();
    gl.AttachShader(gl.program, v);
    gl.AttachShader(gl.program, f);
    gl.LinkProgram(gl.program);
    int linked = 0;
    gl.GetProgramiv(gl.program, 0x8B82, &linked); /* GL_LINK_STATUS */
    if (!linked) {
        gl.failed = true;
        return false;
    }
    gl.size_location = gl.GetUniformLocation(gl.program, "u_size");
    gl.GenVertexArrays(1, &gl.vao);
    gl.GenBuffers(1, &gl.vbo);
    gl.BindVertexArray(gl.vao);
    gl.BindBuffer(0x8892, gl.vbo); /* GL_ARRAY_BUFFER */
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, 0x1406, 0, sizeof(Vert), (const void *)0); /* GL_FLOAT */
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 4, 0x1401, 1, sizeof(Vert), (const void *)8); /* GL_UNSIGNED_BYTE, normalized */
    gl.ready = true;
    return true;
}

/* A 3x5 digit of s pixels a dot. */
static void digit(float x, float y, float s, int d)
{
    static const unsigned short font[10] = { 0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF };
    for (int k = 0; k < 15; k++) {
        if (font[d] & (0x4000 >> k)) quad(x + (k % 3) * s, y + (k / 3) * s, s * 0.5f, s * 0.5f);
    }
}

/* One texel of the MC PLAYER picture as the colour, shaded. False if it is clear. */
static bool texel(int x, int y, float shade)
{
    uint32_t p = nw_hotbar.art[y * 256 + x];
    cur[0] = (uint8_t)(((p >> 16) & 255) * shade), cur[1] = (uint8_t)(((p >> 8) & 255) * shade);
    cur[2] = (uint8_t)((p & 255) * shade), cur[3] = (uint8_t)(p >> 24);
    return cur[3] != 0;
}

/* A w by h piece of the picture at u, v, its top left corner at x, y, s pixels a texel. */
static void blit(float x, float y, float s, int u, int v, int w, int h, float shade)
{
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (texel(u + i, v + j, shade)) quad(x + (i + 0.5f) * s, y + (j + 0.5f) * s, s * 0.5f, s * 0.5f);
        }
    }
}

/* The same as a slanted face: (ox, oy) its corner, (ax, ay) and (bx, by) one texel across and down. */
static void face(float ox, float oy, float ax, float ay, float bx, float by, int u, int v, float shade)
{
    for (int j = 0; j < 16; j++) {
        for (int i = 0; i < 16; i++) {
            if (!texel(u + i, v + j, shade)) continue;
            float x = ox + i * ax + j * bx, y = oy + i * ay + j * by;
            put(x, y); put(x + ax, y + ay); put(x + bx, y + by);
            put(x + ax, y + ay); put(x + ax + bx, y + ay + by); put(x + bx, y + by);
        }
    }
}

/* A block as the game's own bar shows one: top and two sides. cx, cy its middle, s a GUI pixel. */
static void block_icon(float cx, float cy, float s, int top, int side)
{
    float a = 7.0f * s / 16.0f, h = 3.5f * s / 16.0f, down = 8.0f * s / 16.0f;
    face(cx, cy - 7.5f * s, a, h, -a, h, top, 80, 1.0f);
    face(cx - 7.0f * s, cy - 4.0f * s, a, h, 0.0f, down, side, 80, 0.8f);
    face(cx, cy - 0.5f * s, a, -h, 0.0f, down, side, 80, 0.6f);
}

/* The game's bar, hearts and counts, on the slots bar_slot gives. A GUI pixel is a twentieth of a slot. */
static void draw_mc_bar(int w, int h)
{
    static const short items[NW_HOTBAR_SLOTS] = { 0, 16, 32, -1, 48, -2, -3, -3, -3 };
    float x, y, size = bar_slot(w, h, &x, &y), s = size / 20.0f;
    blit(x - s, y - s, s, 0, 96, 182, 22, 1.0f);
    blit(x - 2 * s + nw_hotbar.selected * size, y - 2 * s, s, 0, 120, 24, 24, 1.0f);
    for (int i = 0; i < NW_HOTBAR_SLOTS; i++) {
        float cx = x + size * (i + 0.5f), cy = y + size * 0.5f;
        if (items[i] >= 0) blit(cx - 8 * s, cy - 8 * s, s, items[i], 64, 16, 16, 1.0f);
        else if (items[i] == -1) block_icon(cx, cy, s, 48, 64); /* TNT */
        else if (items[i] == -2) block_icon(cx, cy, s, 0, 16);  /* grass */
        int n = nw_hotbar.count[i] % 100;
        if (n > 0) {
            for (int shadow = 1; shadow >= 0; shadow--) {
                float right = cx + (9 + shadow) * s, top = cy + (1 + shadow) * s, shade = shadow ? 0.25f : 1.0f;
                blit(right - 6 * s, top, s, (n % 10) * 8, 152, 6, 8, shade);
                if (n >= 10) blit(right - 12 * s, top, s, (n / 10) * 8, 152, 6, 8, shade);
            }
        }
    }
    for (int i = 0; i < 10; i++) {
        float left = x - s + i * 8 * s, top = y - 12 * s;
        blit(left, top, s, 32, 120, 9, 9, 1.0f);
        if (nw_hotbar.health >= i * 2 + 2) blit(left, top, s, 48, 120, 9, 9, 1.0f);
        else if (nw_hotbar.health == i * 2 + 1) blit(left, top, s, 64, 120, 9, 9, 1.0f);
    }
}

static void draw_bar(int w, int h)
{
    if (nw_hotbar.art) {
        draw_mc_bar(w, h);
        return;
    }
    float x, y, size = bar_slot(w, h, &x, &y);
    for (int i = 0; i < NW_HOTBAR_SLOTS; i++) {
        float cx = x + size * (i + 0.5f), cy = y + size * 0.5f, half = size * 0.47f;
        static const float frame[3] = { 0.45f, 0.24f, 0.62f }, chosen[3] = { 1.0f, 0.75f, 0.17f }, back[3] = { 0.10f, 0.08f, 0.16f };
        colour(i == nw_hotbar.selected ? chosen : frame);
        quad(cx, cy, half, half);
        colour(back);
        float in = half - size * (i == nw_hotbar.selected ? 0.09f : 0.05f);
        quad(cx, cy, in, in);
        if (i < NW_ITEMS) {
            float dot = size * 0.085f;
            for (int py = 0; py < 8; py++) {
                for (int px = 0; px < 8; px++) {
                    char k = nw_item_art[i][py][px];
                    if (k == '.') continue;
                    nw_item_colour(k, cur);
                    cur[3] = 255;
                    quad(cx + (px - 3.5f) * dot, cy + (py - 3.5f) * dot, dot * 0.5f, dot * 0.5f);
                }
            }
        } else {
            cur[0] = nw_hotbar.rgb[i][0], cur[1] = nw_hotbar.rgb[i][1], cur[2] = nw_hotbar.rgb[i][2], cur[3] = 255;
            quad(cx, cy, size * 0.27f, size * 0.27f);
        }
        if (nw_hotbar.count[i] > 0) {
            int n = nw_hotbar.count[i] % 100;
            float s = size * 0.055f;
            cur[0] = cur[1] = cur[2] = cur[3] = 255;
            if (n >= 10) digit(cx + size * 0.08f, cy + size * 0.12f, s, n / 10);
            digit(cx + size * 0.28f, cy + size * 0.12f, s, n % 10);
        }
    }
    /* Ten hearts, two points each. */
    static const char *const heart[5] = { ".#.#.", "#####", "#####", ".###.", "..#.." };
    float dot = size * 0.07f;
    for (int i = 0; i < 10; i++) {
        float left = x + i * dot * 6.0f, top = y - dot * 7.0f;
        for (int py = 0; py < 5; py++) {
            for (int px = 0; px < 5; px++) {
                if (heart[py][px] != '#') continue;
                bool full = nw_hotbar.health >= i * 2 + 2 || (nw_hotbar.health == i * 2 + 1 && px < 3);
                cur[0] = full ? 230 : 60, cur[1] = full ? 40 : 40, cur[2] = full ? 60 : 45, cur[3] = 255;
                quad(left + px * dot, top + py * dot, dot * 0.5f, dot * 0.5f);
            }
        }
    }
}

void nw_touch_draw(SDL_Window *window)
{
    int w, h;
    if (!active || !SDL_GetWindowSizeInPixels(window, &w, &h) || !gl_start()) return;
    nverts = 0;
    float line = SDL_max(2.0f, (float)h / 150.0f);
    for (int i = 0; i < NCTL; i++) {
        const Ctl *c = &ctl[i];
        float cx = c->x * w, cy = c->y * h;
        float r = c->r * (c->kind == K_STICK || c->kind == K_RSTICK ? 1.0f : 0.8f) * h;
        if (c->kind == K_RSTICK && !editing && (nw_hotbar.visible <= 0 || nw_hotbar.no_look)) continue;
        colour(c->c);
        if (c->kind == K_STICK) {
            float len = SDL_sqrtf(stick_x * stick_x + stick_y * stick_y), fit = len > 1.0f ? 1.0f / len : 1.0f;
            ring(cx, cy, r, r - 2 * line);
            disc(cx + stick_x * fit * r, cy + stick_y * fit * r, r * 0.4f);
            continue;
        }
        if (c->kind == K_RSTICK) {
            float len = SDL_sqrtf(look_x * look_x + look_y * look_y), fit = len > 1.0f ? 1.0f / len : 1.0f;
            ring(cx, cy, r, r - 2 * line);
            disc(cx + look_x * fit * r, cy + look_y * fit * r, r * 0.4f);
            if (editing && i == selected) ring(cx, cy, r + 4 * line, r + 2 * line);
            continue;
        }
        ring(cx, cy, r, r - line);
        if (c->kind == K_F1) { /* three bars: the menu */
            for (int k = -1; k <= 1; k++) quad(cx, cy + k * r / 3, r / 2, line * 0.6f);
        } else if (c->kind == K_Q) { /* one or two dots: the picture quality */
            for (int k = 0; k <= quality_mode; k++) {
                float dot = r / 4, dx = (k - quality_mode * 0.5f) * dot * 3;
                quad(cx + dx, cy, dot, dot);
            }
        } else if (c->kind == K_PERF) { /* three bars of different heights, thicker when the overlay is on */
            for (int k = -1; k <= 1; k++) quad(cx + k * r / 3, cy, line * (nw_perf_show ? 1.5f : 0.6f), r / 4 + (k + 1) * r / 8);
        } else if (c->kind == K_EDIT) { /* a filled centre while editing */
            quad(cx, cy, editing ? r / 2 : r / 5, editing ? r / 2 : line * 0.6f);
        }
        if (editing && i == selected) ring(cx, cy, r + 4 * line, r + 2 * line);
    }
    if (editing) {
        for (int i = 0; i < 3; i++) {
            const Ctl *c = &edit_ctl[i];
            float cx = c->x * w, cy = c->y * h, r = c->r * 0.8f * h;
            colour(c->c);
            ring(cx, cy, r, r - line);
            quad(cx, cy, r / 2, line * 0.6f); /* the bar of + and - */
            if (i == 0) quad(cx, cy, line * 0.6f, r / 2); /* + */
            if (i == 2) quad(cx, cy, r / 3, r / 3); /* reset: a filled square */
        }
    }
    if (nw_hotbar.visible > 0) {
        nw_hotbar.visible--;
        if (!nw_hotbar.no_bar) draw_bar(w, h);
    }
    if (!nverts) return;

    /* remember what the game had set, draw, and put it back */
    int program = 0, vao = 0, abuf = 0, viewport[4] = { 0, 0, w, h };
    gl.GetIntegerv(0x8B8D, &program); /* GL_CURRENT_PROGRAM */
    gl.GetIntegerv(0x85B5, &vao);     /* GL_VERTEX_ARRAY_BINDING */
    gl.GetIntegerv(0x8894, &abuf);    /* GL_ARRAY_BUFFER_BINDING */
    gl.GetIntegerv(0x0BA2, viewport); /* GL_VIEWPORT */
    static const unsigned caps[5] = { 0x0B71, 0x0B44, 0x0B90, 0x0C11, 0x0BE2 }; /* depth, cull, stencil, scissor, blend */
    bool was[5];
    for (int i = 0; i < 5; i++) {
        was[i] = gl.IsEnabled(caps[i]);
        if (was[i]) gl.Disable(caps[i]);
    }
    gl.Viewport(0, 0, w, h);
    gl.UseProgram(gl.program);
    gl.Uniform2f(gl.size_location, (float)w, (float)h);
    gl.BindVertexArray(gl.vao);
    gl.BindBuffer(0x8892, gl.vbo);
    gl.BufferData(0x8892, (long)nverts * (long)sizeof(Vert), verts, 0x88E0); /* GL_STREAM_DRAW */
    gl.DrawArrays(0x0004, 0, nverts);                                        /* GL_TRIANGLES */
    gl.BindBuffer(0x8892, (unsigned)abuf);
    gl.BindVertexArray((unsigned)vao);
    gl.UseProgram((unsigned)program);
    gl.Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    for (int i = 0; i < 5; i++) {
        if (was[i]) gl.Enable(caps[i]);
    }
}
