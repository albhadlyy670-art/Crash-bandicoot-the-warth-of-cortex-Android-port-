#include "gfx/gl.h"

#include <SDL3/SDL.h>

#include "platform/log.h"

#define NW_GL_DEFINE(ret, name, params) PFN_nw_##name nw_##name;
NW_GL_FUNCTIONS(NW_GL_DEFINE)
#undef NW_GL_DEFINE

#ifdef __ANDROID__
/* Desktop-only calls: ES has no wireframe, and only the float form of glClearDepth. */
static void es_polygon_mode(GLenum face, GLenum mode) { (void)face; (void)mode; }
static void es_clear_depth(GLdouble depth)
{
    ((void (*)(GLfloat))SDL_GL_GetProcAddress("glClearDepthf"))((GLfloat)depth);
}
static SDL_FunctionPointer gl_proc(const char *name)
{
    if (!SDL_strcmp(name, "glPolygonMode")) return (SDL_FunctionPointer)es_polygon_mode;
    if (!SDL_strcmp(name, "glClearDepth")) return (SDL_FunctionPointer)es_clear_depth;
    return SDL_GL_GetProcAddress(name);
}
#else
#define gl_proc SDL_GL_GetProcAddress
#endif

#ifdef __ANDROID__
/* Less work for the phone's driver: the game sets the same GL state and shader values over and over, and every
 * call costs CPU time. These wrappers skip a call whose value is already set. The picture does not change. */
double nw_perf_ms[5];  /* shown fps, game fps, draw ms, swap ms, gpu ms (-1: not measurable): one second's average */
unsigned nw_perf_n[12]; /* per frame: draws, GL calls, skipped, uniform calls, skipped, framebuffer switches, blits,
                         * clears, texture uploads, buffer uploads, buffer KB */
unsigned nw_perf_stat[12];
int nw_perf_show;

#define UNKNOWN 0xFFFFFFFFu
#define REAL(name) static PFN_nw_##name real_##name;
REAL(glUseProgram) REAL(glActiveTexture) REAL(glBindTexture) REAL(glBindFramebuffer) REAL(glBindVertexArray)
REAL(glEnable) REAL(glDisable) REAL(glBlendFuncSeparate) REAL(glBlendEquationSeparate) REAL(glDepthFunc)
REAL(glDepthMask) REAL(glColorMask) REAL(glStencilFunc) REAL(glStencilOp) REAL(glStencilMask) REAL(glViewport)
REAL(glScissor) REAL(glDeleteTextures) REAL(glDeleteFramebuffers) REAL(glDeleteVertexArrays) REAL(glDeleteProgram)
REAL(glLinkProgram) REAL(glDrawElements) REAL(glDrawArrays) REAL(glDrawArraysInstanced)
REAL(glBlitFramebuffer) REAL(glClear) REAL(glTexImage2D) REAL(glBufferData)
REAL(glUniform1i) REAL(glUniform2i) REAL(glUniform3i) REAL(glUniform4i) REAL(glUniform3ui) REAL(glUniform4ui)
REAL(glUniform4uiv) REAL(glUniform3fv) REAL(glUniform4f) REAL(glUniform4fv) REAL(glUniformMatrix3fv)
REAL(glUniformMatrix4fv)

static struct {
    GLuint program, vao, read_fb, draw_fb, active, tex2d[32], texbuf[32];
    int caps[8];
    GLenum blend[4], eq[2], depthfunc, sfunc, sop[3];
    int depthmask, colormask[4];
    GLuint stencilmask, smask;
    GLint sref, viewport[4], scissor[4];
} st;
static const GLenum cap_ids[8] = { 0x0B71, 0x0BE2, 0x0B90, 0x0C11, 0x0B44, 0x8037, 0x0BD0, 0x809E };

typedef struct UniformSlot {
    GLuint program;
    GLint location;
    unsigned kind;
    uint32_t data[16];
} UniformSlot;
static UniformSlot uniforms[4096];

/* Forget what is believed about the GL state, e.g. after other code (the overlay) drew with GL. */
void nw_gl_state_reset(void)
{
    SDL_memset(&st, 0xFF, sizeof(st));
}

#define COUNT() (nw_perf_stat[1]++)
#define SKIP() (nw_perf_stat[2]++)
#define SAME(field, value) \
    do { \
        COUNT(); \
        if (st.field == (value)) { SKIP(); return; } \
        st.field = (value); \
    } while (0)

static void w_UseProgram(GLuint p) { SAME(program, p); real_glUseProgram(p); }
static void w_ActiveTexture(GLenum t) { SAME(active, t); real_glActiveTexture(t); }
static void w_BindVertexArray(GLuint v) { SAME(vao, v); real_glBindVertexArray(v); }
static void w_BindTexture(GLenum target, GLuint tex)
{
    GLuint *slot = NULL;
    GLuint unit = st.active - 0x84C0;
    if (unit < 32) slot = target == 0x0DE1 ? &st.tex2d[unit] : target == 0x8C2A ? &st.texbuf[unit] : NULL;
    if (slot) {
        COUNT();
        if (*slot == tex) { SKIP(); return; }
        *slot = tex;
    }
    real_glBindTexture(target, tex);
}
static void w_BindFramebuffer(GLenum target, GLuint fb)
{
    COUNT();
    if (target == 0x8D40) {
        if (st.draw_fb == fb && st.read_fb == fb) { SKIP(); return; }
        st.draw_fb = st.read_fb = fb;
        nw_perf_stat[5]++;
    } else if (target == 0x8CA9) {
        if (st.draw_fb == fb) { SKIP(); return; }
        st.draw_fb = fb;
        nw_perf_stat[5]++;
    } else if (target == 0x8CA8) {
        if (st.read_fb == fb) { SKIP(); return; }
        st.read_fb = fb;
    }
    real_glBindFramebuffer(target, fb);
}
static void set_cap(GLenum cap, int on)
{
    for (int i = 0; i < 8; i++) {
        if (cap_ids[i] == cap) {
            COUNT();
            if (st.caps[i] == on) { SKIP(); return; }
            st.caps[i] = on;
            break;
        }
    }
    if (on) real_glEnable(cap); else real_glDisable(cap);
}
static void w_Enable(GLenum cap) { set_cap(cap, 1); }
static void w_Disable(GLenum cap) { set_cap(cap, 0); }
static void w_BlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d)
{
    COUNT();
    if (st.blend[0] == a && st.blend[1] == b && st.blend[2] == c && st.blend[3] == d) { SKIP(); return; }
    st.blend[0] = a; st.blend[1] = b; st.blend[2] = c; st.blend[3] = d;
    real_glBlendFuncSeparate(a, b, c, d);
}
static void w_BlendEquationSeparate(GLenum a, GLenum b)
{
    COUNT();
    if (st.eq[0] == a && st.eq[1] == b) { SKIP(); return; }
    st.eq[0] = a; st.eq[1] = b;
    real_glBlendEquationSeparate(a, b);
}
static void w_DepthFunc(GLenum f) { SAME(depthfunc, f); real_glDepthFunc(f); }
static void w_DepthMask(GLboolean f) { SAME(depthmask, (int)f); real_glDepthMask(f); }
static void w_StencilMask(GLuint m) { SAME(stencilmask, m); real_glStencilMask(m); }
static void w_ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    COUNT();
    if (st.colormask[0] == r && st.colormask[1] == g && st.colormask[2] == b && st.colormask[3] == a) { SKIP(); return; }
    st.colormask[0] = r; st.colormask[1] = g; st.colormask[2] = b; st.colormask[3] = a;
    real_glColorMask(r, g, b, a);
}
static void w_StencilFunc(GLenum f, GLint ref, GLuint mask)
{
    COUNT();
    if (st.sfunc == f && st.sref == ref && st.smask == mask) { SKIP(); return; }
    st.sfunc = f; st.sref = ref; st.smask = mask;
    real_glStencilFunc(f, ref, mask);
}
static void w_StencilOp(GLenum a, GLenum b, GLenum c)
{
    COUNT();
    if (st.sop[0] == a && st.sop[1] == b && st.sop[2] == c) { SKIP(); return; }
    st.sop[0] = a; st.sop[1] = b; st.sop[2] = c;
    real_glStencilOp(a, b, c);
}
static void w_Viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
    COUNT();
    if (st.viewport[0] == x && st.viewport[1] == y && st.viewport[2] == w && st.viewport[3] == h) { SKIP(); return; }
    st.viewport[0] = x; st.viewport[1] = y; st.viewport[2] = w; st.viewport[3] = h;
    real_glViewport(x, y, w, h);
}
static void w_Scissor(GLint x, GLint y, GLsizei w, GLsizei h)
{
    COUNT();
    if (st.scissor[0] == x && st.scissor[1] == y && st.scissor[2] == w && st.scissor[3] == h) { SKIP(); return; }
    st.scissor[0] = x; st.scissor[1] = y; st.scissor[2] = w; st.scissor[3] = h;
    real_glScissor(x, y, w, h);
}

/* An object that is deleted can have its name given to a new one: forget it. */
static void w_DeleteTextures(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; i < n; i++) {
        for (int u = 0; u < 32; u++) {
            if (st.tex2d[u] == ids[i]) st.tex2d[u] = UNKNOWN;
            if (st.texbuf[u] == ids[i]) st.texbuf[u] = UNKNOWN;
        }
    }
    real_glDeleteTextures(n, ids);
}
static void w_DeleteFramebuffers(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; i < n; i++) {
        if (st.draw_fb == ids[i]) st.draw_fb = UNKNOWN;
        if (st.read_fb == ids[i]) st.read_fb = UNKNOWN;
    }
    real_glDeleteFramebuffers(n, ids);
}
static void w_DeleteVertexArrays(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; i < n; i++) {
        if (st.vao == ids[i]) st.vao = UNKNOWN;
    }
    real_glDeleteVertexArrays(n, ids);
}
static void forget_program(GLuint p)
{
    for (int i = 0; i < 4096; i++) {
        if (uniforms[i].program == p) uniforms[i].program = 0;
    }
    if (st.program == p) st.program = UNKNOWN;
}
static void w_DeleteProgram(GLuint p) { forget_program(p); real_glDeleteProgram(p); }
static void w_LinkProgram(GLuint p) { forget_program(p); real_glLinkProgram(p); }

static void w_BlitFramebuffer(GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum n)
{
    nw_perf_stat[6]++;
    real_glBlitFramebuffer(a, b, c, d, e, f, g, h, m, n);
}
static void w_Clear(GLbitfield m) { nw_perf_stat[7]++; real_glClear(m); }
static void w_TexImage2D(GLenum t, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void *p)
{
    nw_perf_stat[8]++;
    real_glTexImage2D(t, l, i, w, h, b, f, ty, p);
}
static void w_BufferData(GLenum t, GLsizeiptr size, const void *data, GLenum usage)
{
    nw_perf_stat[9]++;
    nw_perf_stat[10] += (unsigned)(size / 1024);
    real_glBufferData(t, size, data, usage);
}

static void w_DrawElements(GLenum m, GLsizei c, GLenum t, const void *i) { nw_perf_stat[0]++; real_glDrawElements(m, c, t, i); }
static void w_DrawArrays(GLenum m, GLint f, GLsizei c) { nw_perf_stat[0]++; real_glDrawArrays(m, f, c); }
static void w_DrawArraysInstanced(GLenum m, GLint f, GLsizei c, GLsizei n)
{
    nw_perf_stat[0]++;
    real_glDrawArraysInstanced(m, f, c, n);
}

/* true: this program's uniform already holds exactly these words */
static bool uniform_same(GLint location, unsigned kind, const void *data, unsigned words)
{
    nw_perf_stat[3]++;
    if (location < 0 || words > 16 || st.program == UNKNOWN || st.program == 0) return false;
    unsigned slot = ((st.program * 2654435761u) ^ ((unsigned)location * 40503u)) & 4095u;
    UniformSlot *u = &uniforms[slot];
    if (u->program == st.program && u->location == location && u->kind == kind &&
        !SDL_memcmp(u->data, data, words * 4)) {
        nw_perf_stat[4]++;
        return true;
    }
    u->program = st.program;
    u->location = location;
    u->kind = kind;
    SDL_memcpy(u->data, data, words * 4);
    return false;
}
#define K(id, count) ((id) | ((unsigned)(count) << 8))
static void w_Uniform1i(GLint l, GLint a)
{
    uint32_t w[1] = { (uint32_t)a };
    if (!uniform_same(l, K(1, 1), w, 1)) real_glUniform1i(l, a);
}
static void w_Uniform2i(GLint l, GLint a, GLint b)
{
    uint32_t w[2] = { (uint32_t)a, (uint32_t)b };
    if (!uniform_same(l, K(2, 1), w, 2)) real_glUniform2i(l, a, b);
}
static void w_Uniform3i(GLint l, GLint a, GLint b, GLint c)
{
    uint32_t w[3] = { (uint32_t)a, (uint32_t)b, (uint32_t)c };
    if (!uniform_same(l, K(3, 1), w, 3)) real_glUniform3i(l, a, b, c);
}
static void w_Uniform4i(GLint l, GLint a, GLint b, GLint c, GLint d)
{
    uint32_t w[4] = { (uint32_t)a, (uint32_t)b, (uint32_t)c, (uint32_t)d };
    if (!uniform_same(l, K(4, 1), w, 4)) real_glUniform4i(l, a, b, c, d);
}
static void w_Uniform3ui(GLint l, GLuint a, GLuint b, GLuint c)
{
    uint32_t w[3] = { a, b, c };
    if (!uniform_same(l, K(5, 1), w, 3)) real_glUniform3ui(l, a, b, c);
}
static void w_Uniform4ui(GLint l, GLuint a, GLuint b, GLuint c, GLuint d)
{
    uint32_t w[4] = { a, b, c, d };
    if (!uniform_same(l, K(6, 1), w, 4)) real_glUniform4ui(l, a, b, c, d);
}
static void w_Uniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d)
{
    GLfloat f[4] = { a, b, c, d };
    if (!uniform_same(l, K(7, 1), f, 4)) real_glUniform4f(l, a, b, c, d);
}
static void w_Uniform4uiv(GLint l, GLsizei n, const GLuint *v)
{
    if (!uniform_same(l, K(8, n), v, (unsigned)n * 4)) real_glUniform4uiv(l, n, v);
}
static void w_Uniform3fv(GLint l, GLsizei n, const GLfloat *v)
{
    if (!uniform_same(l, K(9, n), v, (unsigned)n * 3)) real_glUniform3fv(l, n, v);
}
static void w_Uniform4fv(GLint l, GLsizei n, const GLfloat *v)
{
    if (!uniform_same(l, K(10, n), v, (unsigned)n * 4)) real_glUniform4fv(l, n, v);
}
static void w_UniformMatrix3fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v)
{
    if (!uniform_same(l, K(11 + (t ? 100 : 0), n), v, (unsigned)n * 9)) real_glUniformMatrix3fv(l, n, t, v);
}
static void w_UniformMatrix4fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v)
{
    if (!uniform_same(l, K(12 + (t ? 100 : 0), n), v, (unsigned)n * 16)) real_glUniformMatrix4fv(l, n, t, v);
}

/* How long the graphics chip really took for a frame, with EXT_disjoint_timer_query where the phone has it. */
typedef void (*PFN_genq)(int, unsigned *);
typedef void (*PFN_beginq)(unsigned, unsigned);
typedef void (*PFN_endq)(unsigned);
typedef void (*PFN_getq)(unsigned, unsigned, unsigned *);
typedef void (*PFN_getq64)(unsigned, unsigned, unsigned long long *);
typedef void (*PFN_geti)(unsigned, int *);
static PFN_genq t_gen;
static PFN_beginq t_begin;
static PFN_endq t_end;
static PFN_getq t_get;
static PFN_getq64 t_get64;
static PFN_geti t_geti;
static unsigned t_ids[4];
static bool t_pending[4], t_active, t_ready, t_supported;
static int t_next;
static double t_sum_ms;
static int t_count;

void nw_gpu_timer_begin(void)
{
    if (!nw_perf_show) return; /* only while the P overlay is on: some phone drivers misdraw with timer queries */
    if (!t_ready) {
        t_ready = true;
        t_gen = (PFN_genq)SDL_GL_GetProcAddress("glGenQueriesEXT");
        t_begin = (PFN_beginq)SDL_GL_GetProcAddress("glBeginQueryEXT");
        t_end = (PFN_endq)SDL_GL_GetProcAddress("glEndQueryEXT");
        t_get = (PFN_getq)SDL_GL_GetProcAddress("glGetQueryObjectuivEXT");
        t_get64 = (PFN_getq64)SDL_GL_GetProcAddress("glGetQueryObjectui64vEXT");
        t_geti = (PFN_geti)SDL_GL_GetProcAddress("glGetIntegerv");
        t_supported = SDL_GL_ExtensionSupported("GL_EXT_disjoint_timer_query") && t_gen && t_begin && t_end && t_get &&
                      t_get64 && t_geti;
        if (t_supported) t_gen(4, t_ids);
    }
    if (!t_supported || t_active || t_pending[t_next]) return;
    t_begin(0x88BF, t_ids[t_next]); /* GL_TIME_ELAPSED_EXT */
    t_active = true;
}

void nw_gpu_timer_end(void)
{
    if (!t_supported) return;
    if (t_active) {
        t_end(0x88BF);
        t_pending[t_next] = true;
        t_next = (t_next + 1) % 4;
        t_active = false;
    }
    int disjoint = 0;
    t_geti(0x8FBB, &disjoint); /* GL_GPU_DISJOINT_EXT: the GPU was interrupted, so these times are not valid */
    for (int i = 0; i < 4; i++) {
        unsigned ready = 0;
        if (!t_pending[i]) continue;
        t_get(t_ids[i], 0x8867, &ready); /* GL_QUERY_RESULT_AVAILABLE_EXT */
        if (!ready) continue;
        unsigned long long ns = 0;
        t_get64(t_ids[i], 0x8866, &ns); /* GL_QUERY_RESULT_EXT */
        t_pending[i] = false;
        if (!disjoint) {
            t_sum_ms += (double)ns / 1e6;
            t_count++;
        }
    }
}

/* the average since the last call, or -1 */
double nw_gpu_timer_take(void)
{
    double ms = t_count ? t_sum_ms / t_count : -1.0;
    t_sum_ms = 0;
    t_count = 0;
    return ms;
}

static void nw_gl_wrap(void)
{
    nw_gl_state_reset();
#define WRAP(name, wrapper) real_##name = nw_##name; nw_##name = wrapper;
    WRAP(glUseProgram, w_UseProgram) WRAP(glActiveTexture, w_ActiveTexture) WRAP(glBindTexture, w_BindTexture)
    WRAP(glBindFramebuffer, w_BindFramebuffer) WRAP(glBindVertexArray, w_BindVertexArray)
    WRAP(glEnable, w_Enable) WRAP(glDisable, w_Disable) WRAP(glBlendFuncSeparate, w_BlendFuncSeparate)
    WRAP(glBlendEquationSeparate, w_BlendEquationSeparate) WRAP(glDepthFunc, w_DepthFunc)
    WRAP(glDepthMask, w_DepthMask) WRAP(glColorMask, w_ColorMask) WRAP(glStencilFunc, w_StencilFunc)
    WRAP(glStencilOp, w_StencilOp) WRAP(glStencilMask, w_StencilMask) WRAP(glViewport, w_Viewport)
    WRAP(glScissor, w_Scissor) WRAP(glDeleteTextures, w_DeleteTextures)
    WRAP(glDeleteFramebuffers, w_DeleteFramebuffers) WRAP(glDeleteVertexArrays, w_DeleteVertexArrays)
    WRAP(glDeleteProgram, w_DeleteProgram) WRAP(glLinkProgram, w_LinkProgram)
    WRAP(glDrawElements, w_DrawElements) WRAP(glDrawArrays, w_DrawArrays)
    WRAP(glDrawArraysInstanced, w_DrawArraysInstanced)
    WRAP(glBlitFramebuffer, w_BlitFramebuffer) WRAP(glClear, w_Clear) WRAP(glTexImage2D, w_TexImage2D)
    WRAP(glBufferData, w_BufferData)
    WRAP(glUniform1i, w_Uniform1i) WRAP(glUniform2i, w_Uniform2i) WRAP(glUniform3i, w_Uniform3i)
    WRAP(glUniform4i, w_Uniform4i) WRAP(glUniform3ui, w_Uniform3ui) WRAP(glUniform4ui, w_Uniform4ui)
    WRAP(glUniform4uiv, w_Uniform4uiv) WRAP(glUniform3fv, w_Uniform3fv) WRAP(glUniform4f, w_Uniform4f)
    WRAP(glUniform4fv, w_Uniform4fv) WRAP(glUniformMatrix3fv, w_UniformMatrix3fv)
    WRAP(glUniformMatrix4fv, w_UniformMatrix4fv)
#undef WRAP
}
#else
void nw_gl_state_reset(void) {}
void nw_gpu_timer_begin(void) {}
void nw_gpu_timer_end(void) {}
double nw_gpu_timer_take(void) { return -1.0; }
#endif


bool nw_gl_load(void)
{
    bool ok = true;
#define NW_GL_LOAD(ret, name, params) \
    nw_##name = (PFN_nw_##name)gl_proc(#name); \
    if (!nw_##name) { \
        nw_log_error(NW_LOG_GL, "GL function %s is missing", #name); \
        ok = false; \
    }
    NW_GL_FUNCTIONS(NW_GL_LOAD)
#undef NW_GL_LOAD
#ifdef __ANDROID__
    if (ok) nw_gl_wrap();
#endif
    return ok;
}
