/*
 * rr_gl.c: the renderer (nativeshvc's rr.h) on OpenGL 4.3 through EGL: the Nintendo Switch's, and Linux's with no window
 * for tests. It follows rr_vulkan.c. With clip control set to depth 0 to 1 and the origin low, a target's first row in
 * memory is the picture's top, as in Vulkan, so the engine's shaders and sums hold as they are; only the window's own
 * surface has its first row at the foot, so the finished picture is copied into it upside down.
 *
 * With no window every picture is drawn into a texture that rr_read gives back.
 *   RR_SIZE=WxH     the size it is drawn at
 *   RR_SCALE=N      as on the Switch: drawn at N times the game's own size, then made as large as RR_SIZE (below, SCALE)
 *   RR_EVERY=N      only each Nth picture is drawn and read (what is drawn into textures always is)
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "rr.h"
#include "rr_window.h"
#include "gen/rr_glsl.h"
#include "data/own_files.h"
#include "nshvc/nshvc.h"

#define GL_FUNCS(X) \
    X(GETSTRING, GetString) X(GETINTEGERV, GetIntegerv) X(GETERROR, GetError) X(ENABLE, Enable) X(DISABLE, Disable) \
    X(CLIPCONTROL, ClipControl) X(VIEWPORT, Viewport) X(SCISSOR, Scissor) X(DEPTHRANGEF, DepthRangef) X(DEPTHFUNC, DepthFunc) \
    X(DEPTHMASK, DepthMask) X(COLORMASK, ColorMask) X(STENCILMASK, StencilMask) X(STENCILFUNC, StencilFunc) \
    X(STENCILOP, StencilOp) X(BLENDFUNC, BlendFunc) X(CULLFACE, CullFace) X(FRONTFACE, FrontFace) \
    X(POLYGONOFFSET, PolygonOffset) X(CLEARBUFFERFV, ClearBufferfv) X(CLEARBUFFERUIV, ClearBufferuiv) \
    X(CLEARBUFFERFI, ClearBufferfi) X(GENTEXTURES, GenTextures) X(DELETETEXTURES, DeleteTextures) X(BINDTEXTURE, BindTexture) \
    X(ACTIVETEXTURE, ActiveTexture) X(TEXSTORAGE2D, TexStorage2D) X(TEXSTORAGE3D, TexStorage3D) \
    X(TEXSUBIMAGE2D, TexSubImage2D) X(TEXSUBIMAGE3D, TexSubImage3D) X(TEXTUREVIEW, TextureView) X(PIXELSTOREI, PixelStorei) \
    X(GENSAMPLERS, GenSamplers) X(BINDSAMPLER, BindSampler) X(SAMPLERPARAMETERI, SamplerParameteri) \
    X(SAMPLERPARAMETERF, SamplerParameterf) X(SAMPLERPARAMETERFV, SamplerParameterfv) X(GENFRAMEBUFFERS, GenFramebuffers) \
    X(DELETEFRAMEBUFFERS, DeleteFramebuffers) X(BINDFRAMEBUFFER, BindFramebuffer) X(FRAMEBUFFERTEXTURE2D, FramebufferTexture2D) \
    X(FRAMEBUFFERTEXTURELAYER, FramebufferTextureLayer) X(FRAMEBUFFERRENDERBUFFER, FramebufferRenderbuffer) \
    X(CHECKFRAMEBUFFERSTATUS, CheckFramebufferStatus) X(BLITFRAMEBUFFER, BlitFramebuffer) \
    X(GENRENDERBUFFERS, GenRenderbuffers) X(DELETERENDERBUFFERS, DeleteRenderbuffers) X(BINDRENDERBUFFER, BindRenderbuffer) \
    X(RENDERBUFFERSTORAGEMULTISAMPLE, RenderbufferStorageMultisample) X(GENBUFFERS, GenBuffers) X(BINDBUFFER, BindBuffer) \
    X(BUFFERDATA, BufferData) X(BINDBUFFERBASE, BindBufferBase) X(BINDBUFFERRANGE, BindBufferRange) \
    X(GENVERTEXARRAYS, GenVertexArrays) X(BINDVERTEXARRAY, BindVertexArray) X(DRAWARRAYSINSTANCED, DrawArraysInstanced) X(DRAWARRAYS, DrawArrays) \
    X(CREATESHADER, CreateShader) X(DELETESHADER, DeleteShader) X(SHADERSOURCE, ShaderSource) X(COMPILESHADER, CompileShader) \
    X(GETSHADERIV, GetShaderiv) X(GETSHADERINFOLOG, GetShaderInfoLog) X(CREATEPROGRAM, CreateProgram) \
    X(ATTACHSHADER, AttachShader) X(LINKPROGRAM, LinkProgram) X(GETPROGRAMIV, GetProgramiv) \
    X(GETPROGRAMINFOLOG, GetProgramInfoLog) X(USEPROGRAM, UseProgram) X(READPIXELS, ReadPixels) X(UNIFORM2F, Uniform2f) X(UNIFORM1I, Uniform1i) X(TEXBUFFER, TexBuffer) \
    X(GENQUERIES, GenQueries) X(BEGINQUERY, BeginQuery) X(ENDQUERY, EndQuery) X(GETQUERYOBJECTUIV, GetQueryObjectuiv)
#define X(up, name) static PFNGL##up##PROC gl##name;
GL_FUNCS(X)
#undef X

static const struct { const char *vs, *fs; } sources[RR_PROGRAMS] = { RR_PROGRAM_TABLE }, sources_many[RR_PROGRAMS] = { RR_MANY_TABLE };

#define MAX_TEXTURES 16384
#define MAX_SHADERS 256
#define OVERLAY 11                      /* the engine's program of that number, P_OVERLAY */
#define UNUSED_FRAMES 120               /* a target unused this many frames is let go */
#define WORDS_UNIT 13
#define FIRST_UNIT 2                    /* binding 2 is texture slot 0 */

typedef struct {
    GLuint t;
    GLuint *fb;                         /* a target's framebuffers: layer * levels + level */
    GLuint *view;                       /* and what reads one level of one layer, made when needed */
    uint8_t *fresh;                     /* each layer: nothing in it yet */
    int w, h, format, levels, layers, array, target;
} Texture;

/* a screen: drawn with samples, depth and stencil, then resolved into the texture `res` */
typedef struct {
    GLuint ms_fb, colour, depth;
    Texture res;
    int w, h, samples, own, sized;
    uint64_t used;
} Screen;

enum { SCREEN_SIDE0 = 3, SCREEN_WINDOW = SCREEN_SIDE0 + RR_SIDES, SCREENS };

#ifdef __SWITCH__
int host_switch_surface_height(void);   /* host_switch.c */
#endif

static EGLDisplay display = EGL_NO_DISPLAY;
static EGLContext context = EGL_NO_CONTEXT;
static EGLSurface surface = EGL_NO_SURFACE;
static GLuint vert[RR_PROGRAMS], frag[RR_PROGRAMS], game_frag[MAX_SHADERS];
static GLuint linked[RR_PROGRAMS][MAX_SHADERS];
static uint8_t link_failed[RR_PROGRAMS][MAX_SHADERS];
static GLuint exact, repeating, bordered;       /* the samplers */
static GLuint uniform_buffer, data_buffer, data_texture;      /* the frame's words: a storage buffer for the game's shaders, a texture for ours */
static Texture tex[MAX_TEXTURES], none_colour, none_index, none_array, picture, whole;
static Screen screens[SCREENS];
static uint64_t frame_no, picture_used;
static int samples_most, window_samples;
/* SCALE: the Switch's GPU is too slow for the engine's shaders at the window's size. The screens are drawn at this many times
 * the game's own size, a sample a pixel, and the finished picture is made as large as the window (`whole`) with the same rule
 * for a pixel that an edge crosses as the engine's (common.glsl sharp_at). The overlays are drawn into that. 0: not so */
static int scale;
static GLuint enlarge, smooth_sampler;

/* Many draws as one. A picture whose colours or scroll change from line to line comes as hundreds of draws, a strip each, and
 * on the Switch each costs some 50 us. Tiles and rectangles that are drawn by depth, and write no stencil, may go in any order
 * (compose.c, screen_draws: no two layers share a depth, a layer's own strips do not overlap). So of such draws in a row, those
 * with the same program, textures and state are drawn together: their blocks side by side, and in the frame's words a map from
 * each instance to its draw and its place in it. */
enum { LIST_FIRST = 6, LIST_LAST = 7, LIST_MESH = 17, TILES = 1, TILES_SOLID = 13 };    /* the engine's programs that draw lists (rr.h's order) */
enum { MANY_MOST = 64, MANY_LEAST = 3, GROUPS = 32 };
typedef struct { const rr_cmd *c; uint32_t n, instances, block_at, map_at, cmd[MANY_MOST]; int layer; } Batch;   /* layer: drawn by port/layer.*, two rectangles a draw */
static Batch *batches;
static size_t nbatches, cap_batches;
static int32_t *role;                   /* each draw of the frame: its own (-1), drawn with an earlier one (-2), or the batch drawn in its place */
static size_t cap_role, calls, shapes;     /* shapes: what the draws' instances come to */
static int one_by_one;                  /* RR_MANY=0, for a test: no draws together */
static GLuint many_program[RR_PROGRAMS], layer_program;
static int read_w, read_h;                      /* the picture that rr_read gives; 0 none */
static GLuint bound[RR_TEX_SLOTS], program_used;

/* ---- the context ---- */

static void take_context(void)
{
    if (eglGetCurrentContext() != context && !eglMakeCurrent(display, surface, surface, context)) {
        fprintf(stderr, "rr: gl: the context could not be taken (0x%x)\n", (unsigned)eglGetError());
        exit(70);
    }
}

/* a thread that drew ends: another may take the context (host_switch.c) */
void rr_gl_leave(void)
{
    if (display != EGL_NO_DISPLAY && eglGetCurrentContext() == context)
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

static int open_context(void)
{
    const EGLint context_as[] = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                  EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    const EGLint config_as[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE,
                                 host_windowed() ? EGL_WINDOW_BIT : EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                 EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLConfig config;
    EGLint n = 0;
#ifdef __SWITCH__
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
#else
    PFNEGLGETPLATFORMDISPLAYEXTPROC get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    display = get ? get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
#endif
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL) || !eglBindAPI(EGL_OPENGL_API)
        || !eglChooseConfig(display, config_as, &config, 1, &n) || n < 1)
        return 0;
    if (host_windowed()) {
        surface = eglCreateWindowSurface(display, config, (EGLNativeWindowType)host_window_handle(), NULL);
        if (surface == EGL_NO_SURFACE)
            return 0;
    }
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_as);
    if (context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context))
        return 0;
    if (host_windowed())
        eglSwapInterval(display, 1);
#define X(up, name) \
    if (!(gl##name = (PFNGL##up##PROC)eglGetProcAddress("gl" #name))) { \
        fprintf(stderr, "rr: gl: no gl" #name "\n"); \
        return 0; \
    }
    GL_FUNCS(X)
#undef X
    return 1;
}

/* ---- programs ---- */

static GLuint compile(GLenum stage, const char *text, size_t bytes, const char *what, int number)
{
    GLuint s = glCreateShader(stage);
    GLint length = (GLint)bytes, ok = 0;
    glShaderSource(s, 1, &text, &length);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = "";
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "rr: gl: %s %d could not be compiled:\n%s\n", what, number, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static uint64_t made_ns;                /* for the log: how long programs took to make, and how many */
static unsigned made_count;

/* an engine's program's own stage, compiled when first asked for; several share a text */
static GLuint stage_of(int program, int fragment)
{
    GLuint *own = fragment ? frag : vert;
    const char *text = fragment ? sources[program].fs : sources[program].vs;
    int k;
    for (k = 0; k < RR_PROGRAMS && text && !own[program]; k++)
        if (own[k] && !strcmp(fragment ? sources[k].fs : sources[k].vs, text))
            own[program] = own[k];
    if (text && !own[program])
        own[program] = compile(fragment ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER, text, strlen(text), fragment ? "fragment stage" : "vertex stage", program);
    return own[program];
}

/* a program with its own fragment stage (0) or a game's, made when first used */
static GLuint program_of(int program, int shader)
{
    GLuint p, fs;
    GLint ok = 0;
    uint64_t began;
    if (linked[program][shader] || link_failed[program][shader])
        return linked[program][shader];
    began = host_ticks_ns();
    fs = shader ? game_frag[shader] : stage_of(program, 1);
    link_failed[program][shader] = 1;
    if (!stage_of(program, 0) || !fs)
        return 0;
    p = glCreateProgram();
    glAttachShader(p, vert[program]);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = "";
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "rr: gl: program %d (game shader %d) could not be linked:\n%s\n", program, shader, log);
        return 0;
    }
    link_failed[program][shader] = 0;
    made_ns += host_ticks_ns() - began;
    made_count++;
    return linked[program][shader] = p;
}

/* ---- textures ---- */

static void *some(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size);
    if (!p)
        exit(70);
    return p;
}

static int level_size(int full, int level) { return full >> level ? full >> level : 1; }

static GLenum internal_of(int f) { return f == RR_R8U ? GL_R8UI : f == RR_R32U ? GL_R32UI : GL_RGBA8; }
static GLenum layout_of(int f) { return f == RR_BGRA8 ? GL_BGRA : GL_RED_INTEGER; }
static GLenum type_of(int f) { return f == RR_R32U ? GL_UNSIGNED_INT : GL_UNSIGNED_BYTE; }

/* bound to be made or written; the draws' units are left alone */
static void bind_to_change(const Texture *t)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(t->array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, t->t);
}

static void texture_free(Texture *t)
{
    int n = t->layers * t->levels;
    if (t->t) {
        if (t->fb)
            glDeleteFramebuffers(n, t->fb);
        if (t->view)
            glDeleteTextures(n, t->view);
        glDeleteTextures(1, &t->t);
        memset(bound, 0, sizeof bound);         /* its number may be given to another */
    }
    free(t->fb);
    free(t->view);
    free(t->fresh);
    memset(t, 0, sizeof *t);
}

/* a texture that reads 0 everywhere */
static void texture_make(Texture *t, int format, int w, int h, int flags, int layers)
{
    int k, ly, lv;
    void *zeros;
    texture_free(t);
    t->format = format;
    t->w = w;
    t->h = h;
    t->array = (flags & RR_TEX_ARRAY) != 0;
    t->target = (flags & RR_TEX_TARGET) != 0;
    t->layers = t->array && layers ? layers : 1;
    t->levels = 1;
    if (flags & RR_TEX_MIPS && format == RR_BGRA8)
        while (w >> t->levels || h >> t->levels)
            t->levels++;
    glGenTextures(1, &t->t);
    bind_to_change(t);
    zeros = some((size_t)w * (size_t)h, 4);
    if (t->array)
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, t->levels, internal_of(format), w, h, t->layers);
    else
        glTexStorage2D(GL_TEXTURE_2D, t->levels, internal_of(format), w, h);
    for (lv = 0; lv < t->levels; lv++)
        for (ly = 0; ly < t->layers; ly++) {
            if (t->array)
                glTexSubImage3D(GL_TEXTURE_2D_ARRAY, lv, 0, 0, ly, level_size(w, lv), level_size(h, lv), 1, layout_of(format),
                                type_of(format), zeros);
            else
                glTexSubImage2D(GL_TEXTURE_2D, lv, 0, 0, level_size(w, lv), level_size(h, lv), layout_of(format), type_of(format),
                                zeros);
        }
    free(zeros);
    t->fresh = some((size_t)t->layers, 1);
    memset(t->fresh, 1, (size_t)t->layers);
    if (!t->target)
        return;
    t->fb = some((size_t)(t->layers * t->levels), sizeof *t->fb);
    t->view = some((size_t)(t->layers * t->levels), sizeof *t->view);
    glGenFramebuffers(t->layers * t->levels, t->fb);
    for (k = 0; k < t->layers * t->levels; k++) {
        glBindFramebuffer(GL_FRAMEBUFFER, t->fb[k]);
        if (t->array)
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, t->t, k % t->levels, k / t->levels);
        else
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->t, k);
    }
}

static void run_texops(const rr_frame *f)
{
    size_t i;
    for (i = 0; i < f->ntexops; i++) {
        const rr_tex_op *o = &f->texops[i];
        Texture *t;
        if (o->id >= MAX_TEXTURES) {
            fprintf(stderr, "rr: gl: texture %u past the most\n", o->id);
            continue;
        }
        t = &tex[o->id];
        if (o->op == RR_TEX_CREATE) {
            texture_make(t, o->format, (int)o->w, (int)o->h, o->flags, (int)o->layers);
            continue;
        }
        if (!t->t || !o->w || !o->h || (uint64_t)o->x + o->w > (uint64_t)t->w || (uint64_t)o->y + o->h > (uint64_t)t->h) {
            if (t->t)
                fprintf(stderr, "rr: gl: a write past texture %u's edge left out\n", o->id);
            continue;
        }
        bind_to_change(t);
        if (t->array)
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, (GLint)o->x, (GLint)o->y, 0, (GLsizei)o->w, (GLsizei)o->h, 1, layout_of(t->format),
                            type_of(t->format), f->upload + o->at);
        else
            glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)o->x, (GLint)o->y, (GLsizei)o->w, (GLsizei)o->h, layout_of(t->format),
                            type_of(t->format), f->upload + o->at);
        t->fresh[0] = 0;
    }
}

/* what a slot reads: a texture of another kind than the slot's reads as none */
static const Texture *slot_texture(int32_t id, int slot)
{
    const Texture *t = NULL;
    if (id == RR_TEX_FRAME)
        t = &screens[0].res;
    else if (id == RR_TEX_EXTRA0 || id == RR_TEX_EXTRA1)
        t = &screens[id == RR_TEX_EXTRA0 ? 1 : 2].res;
    else if (id == RR_TEX_PICTURE)
        t = &picture;
    else if (id <= RR_TEX_SIDE0 && id > RR_TEX_SIDE0 - RR_SIDES)
        t = &screens[SCREEN_SIDE0 + (RR_TEX_SIDE0 - id)].res;
    else if (id > 0 && id < MAX_TEXTURES)
        t = &tex[id];
    if (t && t->t) {
        int integer = t->format != RR_BGRA8;
        if (slot < 3 || slot >= 9 ? !t->array && !integer : slot < 6 ? !t->array && integer : t->array && !integer)
            return t;
    }
    return slot < 3 || slot >= 9 ? &none_colour : slot >= 6 ? &none_array : &none_index;
}

static void bind_slot(int slot, GLuint t, int array)
{
    if (bound[slot] == t)
        return;
    bound[slot] = t;
    glActiveTexture((GLenum)(GL_TEXTURE0 + FIRST_UNIT + slot));
    glBindTexture(array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, t);
}

/* ---- screens ---- */

static void screen_free(Screen *s)
{
    if (s->ms_fb)
        glDeleteFramebuffers(1, &s->ms_fb);
    if (s->colour)
        glDeleteRenderbuffers(1, &s->colour);
    if (s->depth)
        glDeleteRenderbuffers(1, &s->depth);
    texture_free(&s->res);
    memset(s, 0, sizeof *s);
}

static void screen_fit(Screen *s, int w, int h, int samples, int own)
{
    GLenum depth_at = own ? GL_DEPTH_ATTACHMENT : GL_DEPTH_STENCIL_ATTACHMENT;
    if (s->w == w && s->h == h && s->samples == samples && s->own == own)
        return;
    screen_free(s);
    texture_make(&s->res, RR_BGRA8, w, h, RR_TEX_TARGET, 1);
    glGenFramebuffers(1, &s->ms_fb);
    glBindFramebuffer(GL_FRAMEBUFFER, s->ms_fb);
    glGenRenderbuffers(1, &s->depth);
    glBindRenderbuffer(GL_RENDERBUFFER, s->depth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples > 1 ? samples : 0, own ? GL_DEPTH_COMPONENT32F : GL_DEPTH32F_STENCIL8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, depth_at, GL_RENDERBUFFER, s->depth);
    if (samples > 1) {
        glGenRenderbuffers(1, &s->colour);
        glBindRenderbuffer(GL_RENDERBUFFER, s->colour);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s->colour);
    } else {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->res.t, 0);
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        fprintf(stderr, "rr: gl: a screen of %d x %d, %d samples, cannot be drawn into\n", w, h, samples);
    s->w = w;
    s->h = h;
    s->samples = samples;
    s->own = own;
}

static int sized(const rr_pass *ps) { return ps->target == RR_TARGET_SIDE && ps->width && ps->height; }

/* the screen a pass draws into; NULL a texture or the picture */
static Screen *screen_of(const rr_pass *ps)
{
    return ps->target <= RR_TARGET_EXTRA1 ? &screens[ps->target] : ps->target == RR_TARGET_WINDOW ? &screens[SCREEN_WINDOW]
         : ps->target == RR_TARGET_SIDE ? &screens[SCREEN_SIDE0 + ps->layer % RR_SIDES] : NULL;
}

/* what is drawn into textures of the frame's is always drawn, the rest only in a picture that is seen */
static int left_out(const rr_pass *ps, int seen) { return !seen && ps->target != RR_TARGET_TEXTURE && ps->target != RR_TARGET_PICTURE && (!sized(ps) || !host_windowed()); }     /* a test leaves out the small screens too, or it takes four times as long */

static void targets_fit(const rr_frame *f, int w, int h, int seen)
{
    size_t p;
    int k, pic = 0;
    for (p = 0; p < f->npasses; p++) {
        const rr_pass *ps = &f->passes[p];
        Screen *s = screen_of(ps);
        if (left_out(ps, seen))
            continue;
        if (s) {
            int own = sized(ps);
            screen_fit(s, own ? (int)ps->width : w, own ? (int)ps->height : h, ps->target == RR_TARGET_SIDE ? (int)ps->samples : window_samples,
                       ps->target == RR_TARGET_SIDE && ps->depth_own);
            s->sized = own;
            s->used = frame_no;
        } else if (ps->target == RR_TARGET_PICTURE) {
            pic = 1;
        }
    }
    for (k = 0; k < SCREENS; k++)
        if (screens[k].w && screens[k].used != frame_no
            && (frame_no - screens[k].used > UNUSED_FRAMES || (!screens[k].sized && (screens[k].w != w || screens[k].h != h))))
            screen_free(&screens[k]);
    if (pic) {
        if (!picture.t || picture.w != w || picture.h != h)
            texture_make(&picture, RR_BGRA8, w, h, RR_TEX_TARGET, 1);
        picture_used = frame_no;
    } else if (picture.t && frame_no - picture_used > UNUSED_FRAMES) {
        texture_free(&picture);
    }
}

/* ---- drawing ---- */

/* what clears and copies go by: all of the target */
static void open_masks(void)
{
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
}

static void use_program(GLuint p)
{
    if (program_used != p)
        glUseProgram(program_used = p);
}

static void stencil_state(const rr_cmd *c)
{
    if (c->stencil == RR_STENCIL_OFF) {
        glDisable(GL_STENCIL_TEST);
        return;
    }
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(c->stencil == RR_STENCIL_SET ? GL_ALWAYS : GL_EQUAL, c->ref, c->read_mask);
    glStencilMask(c->write_mask);
    switch (c->stencil) {
    case RR_STENCIL_EQUAL_INC: glStencilOp(GL_KEEP, GL_INCR, GL_INCR); break;
    case RR_STENCIL_SET: glStencilOp(GL_KEEP, GL_REPLACE, GL_REPLACE); break;
    case RR_STENCIL_MARK: glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); break;
    default: glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); break;
    }
}

/* depth, stencil, culling and bias: a screen's draws alone have them */
static void screen_state(const rr_pass *ps, const rr_cmd *c, int screen)
{
    if (!screen || c->depth == RR_DEPTH_OFF) {
        glDisable(GL_DEPTH_TEST);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(c->depth == RR_DEPTH_KEEP ? GL_FALSE : GL_TRUE);
        glDepthFunc(c->depth == RR_DEPTH_SET ? GL_ALWAYS : ps->depth_greater ? GL_GEQUAL : GL_LEQUAL);
    }
    if (!screen || (ps->target == RR_TARGET_SIDE && ps->depth_own))
        glDisable(GL_STENCIL_TEST);
    else
        stencil_state(c);
    if (!screen || c->cull == RR_CULL_NONE) {
        glDisable(GL_CULL_FACE);
    } else {
        /* OpenGL judges a winding with y up, the draw's view has it down: the other way round */
        glEnable(GL_CULL_FACE);
        glCullFace(c->cull == RR_CULL_FRONT ? GL_FRONT : GL_BACK);
        glFrontFace(c->front_ccw ? GL_CW : GL_CCW);
    }
    if (screen && (c->bias != 0.0f || c->slope != 0.0f)) {
        float nearer = ps->depth_greater ? 1.0f : -1.0f;
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(nearer * c->slope, nearer * c->bias);
    } else {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
}

static void draw(const rr_frame *f, const rr_pass *ps, const rr_cmd *c, const Batch *b, int screen, int integer, int tw, int th, const int view[4])
{
    GLuint p = b ? b->layer ? layer_program : many_program[c->program] : program_of(c->program, c->shader < MAX_SHADERS ? c->shader : 0);
    int in_view = c->space == RR_SPACE_VIEW, k;
    if (!p || !c->vertices || !c->instances)
        return;
    /* A list is drawn once for each group of strips, and only the stencil keeps it to them: the GPU worked out all of it each
     * time (the map of the era: 32 times). Its rectangle holds its strips (compose.c, list_draws), so it is kept to that */
    if (c->scissor || (scale && screen && c->program >= LIST_FIRST && (c->program <= LIST_LAST || c->program == LIST_MESH))) {
        int x0, y0, x1, y1;
        rr_scissor(f->uniforms[c->uniform].f[2], in_view ? f->width : tw, in_view ? f->height : th, in_view ? view[0] : 0,
                   in_view ? view[1] : 0, in_view ? view[2] : tw, in_view ? view[3] : th, &x0, &y0, &x1, &y1);
        if (x1 <= x0 || y1 <= y0)
            return;
        glEnable(GL_SCISSOR_TEST);
        glScissor(x0, y0, x1 - x0, y1 - y0);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    if (in_view)
        glViewport(view[0], view[1], view[2], view[3]);
    else
        glViewport(0, 0, tw, th);
    glDepthRangef(0.0f, c->depth_max > 0.0f ? c->depth_max : 1.0f);
    screen_state(ps, c, screen);
    if (c->blend == RR_BLEND_NOCOLOUR)
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    else
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (c->blend == RR_BLEND_OVER && !integer)
        glEnable(GL_BLEND);
    else
        glDisable(GL_BLEND);
    for (k = 0; k < RR_TEX_SLOTS; k++) {
        const Texture *t = slot_texture(c->tex[k], k);
        bind_slot(k, t->t, t->array);
    }
    if (b)
        glBindBufferRange(GL_UNIFORM_BUFFER, 0, uniform_buffer, (GLintptr)b->block_at * 256, MANY_MOST * 256);
    else
        glBindBufferRange(GL_UNIFORM_BUFFER, 0, uniform_buffer, (GLintptr)c->uniform * 256, 256);
    use_program(p);
    if (b)
        glUniform1i(0, (GLint)b->map_at);
    calls++;
    shapes += b ? b->instances : c->instances * c->vertices / 6;
    for (k = 0; k < 3; k++)
        if (c->program == RR_CLIP_PROGRAM)
            glEnable((GLenum)(GL_CLIP_DISTANCE0 + k));
        else
            glDisable((GLenum)(GL_CLIP_DISTANCE0 + k));
    /* Six vertices an instance, sent as plain triangles (build-shaders.sh, FLAT): the GPU starts each instance's vertices
     * anew, slow for the thousands of small squares that tiles are */
    if (c->program == LIST_MESH)
        glDrawArraysInstanced(GL_TRIANGLES, 0, (GLsizei)c->vertices, (GLsizei)c->instances);
    else
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(c->vertices * (b ? b->instances : c->instances)));
}

/* a texture's smaller levels, each from the one before, by the engine's own program */
static void make_levels(Texture *t, int layer, size_t block)
{
    GLuint p = program_of(t->array ? RR_MIPS_LAYER : RR_MIPS, 0);
    int lv, k;
    if (!p)
        return;
    open_masks();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthRangef(0.0f, 1.0f);
    for (k = 0; k < 3; k++)
        glDisable((GLenum)(GL_CLIP_DISTANCE0 + k));
    use_program(p);
    glBindBufferRange(GL_UNIFORM_BUFFER, 0, uniform_buffer, (GLintptr)block * 256, 256);
    for (lv = 1; lv < t->levels; lv++) {
        GLuint *view = &t->view[layer * t->levels + lv - 1];
        if (!*view) {
            glGenTextures(1, view);
            glTextureView(*view, t->array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, t->t, GL_RGBA8, (GLuint)(lv - 1), 1, (GLuint)layer, 1);
        }
        bind_slot(0, *view, t->array);
        glBindFramebuffer(GL_FRAMEBUFFER, t->fb[layer * t->levels + lv]);
        glViewport(0, 0, level_size(t->w, lv), level_size(t->h, lv));
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, 1);
    }
    /* an array was in a slot for plain textures: the next draw binds it anew */
    if (t->array) {
        glActiveTexture(GL_TEXTURE0 + FIRST_UNIT);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    }
    bound[0] = 0;
}

static void run_passes(const rr_frame *f, int w, int h, float aspect, int seen)
{
    size_t p, i;
    for (p = 0; p < f->npasses; p++) {
        const rr_pass *ps = &f->passes[p];
        Screen *s = screen_of(ps);
        Texture *t = NULL;
        int tw, th, view[4], integer = 0, layer = 0;
        if (left_out(ps, seen))
            continue;
        if (s) {
            tw = s->w;
            th = s->h;
            glBindFramebuffer(GL_FRAMEBUFFER, s->ms_fb);
            open_masks();
            glClearBufferfv(GL_COLOR, 0, ps->clear);
            if (s->own)
                glClearBufferfv(GL_DEPTH, 0, &ps->depth_clear);
            else
                glClearBufferfi(GL_DEPTH_STENCIL, 0, ps->depth_greater ? 0.0f : 1.0f, 0);
        } else {
            t = ps->target == RR_TARGET_PICTURE ? &picture : ps->texture < MAX_TEXTURES ? &tex[ps->texture] : NULL;
            layer = t && t->array ? (int)ps->layer : 0;
            if (!t || !t->target || layer >= t->layers) {
                if (ps->count)
                    fprintf(stderr, "rr: gl: a pass into no target (%u, texture %u, layer %u) left out\n", ps->target, ps->texture, ps->layer);
                continue;
            }
            tw = t->w;
            th = t->h;
            integer = t->format != RR_BGRA8;
            glBindFramebuffer(GL_FRAMEBUFFER, t->fb[layer * t->levels]);
            if (!ps->load || t->fresh[layer]) {
                open_masks();
                if (integer) {
                    GLuint clear[4] = { (GLuint)ps->clear[0], 0, 0, 0 };
                    glClearBufferuiv(GL_COLOR, 0, clear);
                } else {
                    glClearBufferfv(GL_COLOR, 0, ps->clear);
                }
            }
            t->fresh[layer] = 0;
        }
        rr_view(ps->target == RR_TARGET_TEXTURE || sized(ps) ? f->aspect : aspect, tw, th, &view[0], &view[1], &view[2], &view[3]);
        for (i = ps->first; i < ps->first + ps->count; i++)
            if ((!scale || f->cmds[i].program != OVERLAY) && role[i] != -2)
                draw(f, ps, &f->cmds[i], role[i] >= 0 ? &batches[role[i]] : NULL, s != NULL, integer, tw, th, view);
        if (s && s->samples > 1) {
            open_masks();
            glBindFramebuffer(GL_READ_FRAMEBUFFER, s->ms_fb);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s->res.fb[0]);
            glBlitFramebuffer(0, 0, tw, th, 0, 0, tw, th, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }
        if (t && ps->mips && t->levels > 1)
            make_levels(t, layer, f->nuniforms);
    }
}

static int may_join(const rr_cmd *c)
{
    return many_program[c->program] && !c->shader && !c->scissor && c->depth == RR_DEPTH_LEQUAL && c->blend == RR_BLEND_REPLACE
        && (c->stencil == RR_STENCIL_OFF || c->stencil == RR_STENCIL_EQUAL) && (c->space == RR_SPACE_VIEW || c->space == RR_SPACE_TARGET) && c->cull == RR_CULL_NONE
        && c->bias == 0.0f && c->slope == 0.0f && c->vertices == 6 && c->instances > 0 && c->instances < 1u << 24;
}

static int joins(const rr_cmd *a, const rr_cmd *b)
{
    return a->program == b->program && a->space == b->space && a->stencil == b->stencil && a->read_mask == b->read_mask && a->ref == b->ref
        && a->depth_max == b->depth_max && !memcmp(a->tex, b->tex, sizeof a->tex);
}

/* no offset-per-tile: port/layer.* can draw it */
static int is_layer(const rr_frame *f, const rr_cmd *b)
{
    return layer_program && b->program == TILES && !f->uniforms[b->uniform].i[3][3];
}

/* A layer's solid tiles, a, and its mixed ones, b, that b's draw can do alone: where port/layer.* draws it, and in a strip
 * thinner than a tile, the same small squares worked out twice (tiles.vert, i[6].x 3) */
static int one_of_two(const rr_frame *f, const rr_cmd *a, const rr_cmd *b)
{
    const rr_uniform *u = &f->uniforms[a->uniform], *v = &f->uniforms[b->uniform];
    rr_uniform same = *u;
    if (a->program != TILES_SOLID || b->program != TILES || a->uniform == b->uniform || (!is_layer(f, b) && u->f[2][3] - u->f[2][1] >= 8.0f)
        || a->stencil != b->stencil || a->read_mask != b->read_mask || a->ref != b->ref || a->depth_max != b->depth_max
        || a->instances != b->instances || memcmp(a->tex, b->tex, sizeof a->tex))
        return 0;
    same.i[6][0] = v->i[6][0];
    return !memcmp(&same, v, sizeof same);
}

static void plan_batches(const rr_frame *f, int seen)
{
    size_t p, i, k, from;
    nbatches = 0;
    if (cap_role < f->ncmds) {
        free(role);
        role = some(cap_role = f->ncmds * 2, sizeof *role);
    }
    memset(role, 0xFF, f->ncmds * sizeof *role);
    if (!scale || one_by_one)
        return;
    for (p = 0; p < f->npasses; p++) {
        const rr_pass *ps = &f->passes[p];
        if (left_out(ps, seen) || !screen_of(ps))
            continue;
        from = nbatches;                /* the open ones: of this run of draws */
        for (i = ps->first; i < ps->first + ps->count; i++) {
            const rr_cmd *c = &f->cmds[i];
            Batch *b = NULL;
            int layer;
            if (!may_join(c)) {
                from = nbatches;
                continue;
            }
            if (i + 1 < ps->first + ps->count && may_join(c + 1) && one_of_two(f, c, c + 1)) {
                role[i] = -2;
                continue;
            }
            layer = i > ps->first && role[i - 1] == -2 && one_of_two(f, c - 1, c) && is_layer(f, c);
            for (k = nbatches > from + GROUPS ? nbatches - GROUPS : from; k < nbatches && !b; k++)
                if (batches[k].n < MANY_MOST && batches[k].layer == layer && joins(batches[k].c, c))
                    b = &batches[k];
            if (!b) {
                if (nbatches == cap_batches) {
                    cap_batches = cap_batches ? cap_batches * 2 : 64;
                    if (!(batches = realloc(batches, cap_batches * sizeof *batches)))
                        exit(70);
                }
                b = &batches[nbatches++];
                b->c = c;
                b->n = b->instances = 0;
                b->layer = layer;
            }
            b->cmd[b->n++] = (uint32_t)i;
            b->instances += layer ? 2 : c->instances;
        }
    }
    for (k = 0; k < nbatches; k++)
        for (i = 0; (batches[k].layer || batches[k].n >= MANY_LEAST) && i < batches[k].n; i++)
            role[batches[k].cmd[i]] = i ? -2 : (int32_t)k;
}

/* the window's screen made as large as the window, and the overlays over it */
static void finish_whole(const rr_frame *f, int w, int h)
{
    static const float black[4] = { 0, 0, 0, 1 };
    const Texture *from = &screens[SCREEN_WINDOW].res;
    int view[4], k;
    size_t p, i;
    if (whole.w != w || whole.h != h)
        texture_make(&whole, RR_BGRA8, w, h, RR_TEX_TARGET, 1);
    rr_view(f->aspect, w, h, &view[0], &view[1], &view[2], &view[3]);
    glBindFramebuffer(GL_FRAMEBUFFER, whole.fb[0]);
    open_masks();
    glClearBufferfv(GL_COLOR, 0, black);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthRangef(0.0f, 1.0f);
    for (k = 0; k < 3; k++)
        glDisable((GLenum)(GL_CLIP_DISTANCE0 + k));
    glViewport(view[0], view[1], view[2], view[3]);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, from->t);
    glBindSampler(1, smooth_sampler);
    use_program(enlarge);
    glUniform2f(0, (float)view[2] / (float)from->w, (float)view[3] / (float)from->h);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 3, 1);
    for (p = 0; p < f->npasses; p++) {
        const rr_pass *ps = &f->passes[p];
        for (i = ps->first; ps->target == RR_TARGET_WINDOW && i < ps->first + ps->count; i++)
            if (f->cmds[i].program == OVERLAY)
                draw(f, ps, &f->cmds[i], NULL, 0, 0, w, h, view);
    }
}

/* each draw's block given its target's size and samples; ow x oh: the window's */
static void send_buffers(const rr_frame *f, int w, int h, int ow, int oh, int seen)
{
    static rr_uniform *blocks;
    static uint32_t *data;
    static size_t cap, data_cap;
    size_t p, i, k, nblocks = f->nuniforms + 1, nwords = f->data_words;
    plan_batches(f, seen);
    for (k = 0; k < nbatches; k++)
        if (batches[k].layer || batches[k].n >= MANY_LEAST) {
            batches[k].block_at = (uint32_t)nblocks;
            batches[k].map_at = (uint32_t)nwords;
            nblocks += batches[k].n;
            nwords += batches[k].instances;
        }
    if (cap < nblocks + MANY_MOST) {    /* past the last: a batch's range is always whole */
        cap = (nblocks + MANY_MOST) * 2;
        free(blocks);
        blocks = some(cap, sizeof *blocks);
    }
    memcpy(blocks, f->uniforms, f->nuniforms * sizeof *blocks);
    for (p = 0; p < f->npasses; p++) {
        const rr_pass *ps = &f->passes[p];
        const Screen *s = screen_of(ps);
        const Texture *t = ps->target == RR_TARGET_TEXTURE && ps->texture < MAX_TEXTURES ? &tex[ps->texture] : NULL;
        if (left_out(ps, seen))
            continue;
        for (i = ps->first; i < ps->first + ps->count; i++) {
            /* a block that several draws share, in passes of different sizes, would need its own copies: as in rr_vulkan.c, it is
               taken that none does */
            float *at = blocks[f->cmds[i].uniform].f[0];
            at[0] = (float)(s ? s->w : t ? t->w : w);
            at[1] = (float)(s ? s->h : t ? t->h : h);
            at[2] = (float)(s ? s->samples : 1);
            at[3] = 1.0f;
            if (scale && f->cmds[i].program == OVERLAY) {
                at[0] = (float)ow;
                at[1] = (float)oh;
            }
        }
    }
    for (i = 0; scale && !one_by_one && i + 1 < f->ncmds; i++)
        if (role[i] == -2 && one_of_two(f, &f->cmds[i], &f->cmds[i + 1]))
            blocks[f->cmds[i + 1].uniform].i[6][0] = 3;
    /* A layer scrolled by a part of a pixel can have a pixel's centre right on the edge of two texels, taken by either as the
     * GPU rounds: moved by less than the finest scroll (1/256), it is always the same one's */
    for (i = 0; scale && i < f->ncmds; i++)
        if (f->cmds[i].program == TILES || f->cmds[i].program == TILES_SOLID)
            for (k = 2; k < 4; k++)
                blocks[f->cmds[i].uniform].f[4][k] = f->uniforms[f->cmds[i].uniform].f[4][k] + 1.0f / 1024.0f;
    /* the smaller levels' block, past the frame's */
    memset(&blocks[f->nuniforms], 0, sizeof *blocks);
    blocks[f->nuniforms].f[0][2] = 1.0f;
    blocks[f->nuniforms].f[0][3] = 1.0f;
    if (data_cap < nwords + 1) {
        data_cap = (nwords + 1) * 2;
        free(data);
        data = some(data_cap, sizeof *data);
    }
    if (f->data_words)
        memcpy(data, f->data, f->data_words * 4);
    for (k = 0; k < nbatches; k++) {
        uint32_t *at = &data[batches[k].map_at], n;
        for (i = 0; (batches[k].layer || batches[k].n >= MANY_LEAST) && i < batches[k].n; i++) {
            const rr_cmd *c = &f->cmds[batches[k].cmd[i]];
            blocks[batches[k].block_at + i] = blocks[c->uniform];
            for (n = 0; n < (batches[k].layer ? 2 : c->instances); n++)
                *at++ = (uint32_t)i << 24 | n;
        }
    }
    glBindBuffer(GL_UNIFORM_BUFFER, uniform_buffer);
    glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)((nblocks + MANY_MOST) * sizeof *blocks), blocks, GL_STREAM_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, data_buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)(nwords ? nwords * 4 : 4), nwords ? data : NULL, GL_STREAM_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, data_buffer);
    glActiveTexture(GL_TEXTURE0 + WORDS_UNIT);
    glBindTexture(GL_TEXTURE_BUFFER, data_texture);
    glTexBuffer(GL_TEXTURE_BUFFER, GL_R32UI, data_buffer);
}

/* A list is drawn once for each group of strips, all of it, and the map of the era is a list of 224 shapes, one for each line,
 * with 32 strips: 7000 shapes for the 224 that are seen. Each draw keeps the shapes from the first to the last that reach
 * into its strip (list.vert: a vertex's place is y * f[6].y whatever its w is, if that is not behind the eye) */
static void lists_kept_short(rr_frame *f)
{
    size_t i;
    for (i = 0; scale && !one_by_one && i < f->ncmds; i++) {
        rr_cmd *c = &f->cmds[i];
        rr_uniform *u = &f->uniforms[c->uniform];
        const uint32_t *words = f->data + u->i[0][0];
        float top = u->f[2][1] - 1.0f, foot = u->f[2][3] + 1.0f;       /* a dot more, for the rounding to whole pixels */
        uint32_t v, first = c->vertices, end = 0;
        if (c->program != LIST_FIRST || c->instances != 1 || c->vertices < 12 || c->vertices % 6 || c->space != RR_SPACE_VIEW
            || foot - top >= (float)f->height)
            continue;
        for (v = 0; v < c->vertices; v += 6) {
            float least = 1e30f, most = -1e30f;
            uint32_t k;
            for (k = v; k < v + 6; k++) {
                float at[3];                    /* y, z, w */
                memcpy(at, &words[k * 7 + 1], sizeof at);
                if (!(at[2] >= 0.0f))
                    break;
                at[0] *= u->f[6][1];
                least = at[0] < least ? at[0] : least;
                most = at[0] > most ? at[0] : most;
            }
            if (k < v + 6)
                break;
            if (most >= top && least <= foot) {
                first = v < first ? v : first;
                end = v + 6;
            }
        }
        if (v < c->vertices || end <= first)
            continue;
        u->i[0][0] += (int32_t)(first * 7);
        c->vertices = end - first;
    }
}

static void load_shaders(rr_frame *f)
{
    uint32_t i;
    int k;
    for (i = 0; i < f->nshaders; i++) {
        uint32_t id = f->shaders[i].id;
        if (id && id < MAX_SHADERS) {
            game_frag[id] = compile(GL_FRAGMENT_SHADER, f->shaders[i].code, f->shaders[i].size, "game shader", (int)id);
            for (k = 0; k < RR_PROGRAMS; k++)
                linked[k][id] = link_failed[k][id] = 0;
        }
        free((void *)f->shaders[i].code);
        f->shaders[i].code = NULL;
    }
    f->nshaders = 0;
}

/* where a picture's time goes: a line in the log each 300 pictures, the averages in ms. Drawing waits
 * for the GPU where that is behind */
enum { T_FIT, T_TEXTURES, T_BUFFERS, T_DRAWS, T_SWAP, T_COUNT };
static uint64_t t_sum[T_COUNT], t_last;
/* the GPU's own time for a picture, asked for when it is long known, so that nothing waits */
static GLuint gpu_query[8];
static uint64_t gpu_sum, gpu_counted, gpu_most;
static struct { uint64_t ns; unsigned draws, calls; } slowest;
static void gpu_begin(void)
{
    static uint64_t n;
    GLuint ready = 0, ns = 0, *q = &gpu_query[n++ % 8];
    if (*q) {
        glGetQueryObjectuiv(*q, GL_QUERY_RESULT_AVAILABLE, &ready);
        if (ready) {
            glGetQueryObjectuiv(*q, GL_QUERY_RESULT, &ns);
            gpu_sum += ns;
            gpu_most = ns > gpu_most ? ns : gpu_most;
            gpu_counted++;
        }
    } else {
        glGenQueries(1, q);
    }
    glBeginQuery(GL_TIME_ELAPSED, *q);
}
static void time_to(int k)
{
    uint64_t now = host_ticks_ns();
    t_sum[k] += now - t_last;
    t_last = now;
}

static void times_say(const rr_frame *f, int w, int h)
{
    static uint64_t since, draws, words, upload, passes;
    static uint32_t kinds[RR_PROGRAMS + 1];     /* the draws of each program; the last: with a game's shader */
    uint64_t now = host_ticks_ns();
    int k;
    static uint64_t before;
    static size_t calls_before;
    if (before && now - before > slowest.ns) {
        slowest.ns = now - before;
        slowest.draws = (unsigned)f->ncmds;
        slowest.calls = (unsigned)(calls - calls_before);
    }
    before = now;
    calls_before = calls;
    draws += f->ncmds;
    for (k = 0; k < (int)f->ncmds; k++)
        kinds[f->cmds[k].shader ? RR_PROGRAMS : f->cmds[k].program]++;
    passes += f->npasses;
    words += f->data_words;
    for (k = 0; k < (int)f->ntexops; k++)
        if (f->texops[k].op != RR_TEX_CREATE)
            upload += (uint64_t)f->texops[k].w * f->texops[k].h;
    if (frame_no % 300)
        return;
    if (since)
        fprintf(stderr, "rr: gl: %.1f a second, %dx%d, %d samples: fit %.2f textures %.2f buffers %.2f draws %.2f swap %.2f, gpu %.2f ms; "
                "%u draws in %u calls of %u shapes %u passes %u KB data %u K texels\n", 300e9 / (double)(now - since), w, h, window_samples, t_sum[T_FIT] / 300e6,
                t_sum[T_TEXTURES] / 300e6, t_sum[T_BUFFERS] / 300e6, t_sum[T_DRAWS] / 300e6, t_sum[T_SWAP] / 300e6, gpu_counted ? (double)gpu_sum / 1e6 / (double)gpu_counted : 0.0,
                (unsigned)(draws / 300), (unsigned)(calls / 300), (unsigned)(shapes / 300), (unsigned)(passes / 300), (unsigned)(words / 300 / 256), (unsigned)(upload / 300 / 1024));
    fprintf(stderr, "rr: gl: programs:");
    for (k = 0; k <= RR_PROGRAMS; k++)
        if (kinds[k] >= 30)
            fprintf(stderr, " %d x%.1f", k, kinds[k] / 300.0);
    fprintf(stderr, "\nrr: gl: the slowest picture took %.1f ms (%u draws in %u calls), the GPU %.1f ms at most; %u programs made in %.0f ms\n",
            (double)slowest.ns / 1e6, slowest.draws, slowest.calls, (double)gpu_most / 1e6, made_count, (double)made_ns / 1e6);
    memset(&slowest, 0, sizeof slowest);
    gpu_most = made_ns = made_count = 0;
    calls_before = 0;
    memset(kinds, 0, sizeof kinds);
    memset(t_sum, 0, sizeof t_sum);
    gpu_sum = gpu_counted = 0;
    calls = shapes = 0;
    draws = words = upload = passes = 0;
    since = host_ticks_ns();
}

/* The movies, for a processor as slow as this one (build-switch.sh has movie_draw.c call these). With one core there is no
 * net. What the packing left in a frame is not taken out: that alone took a frame's time and more. So the frame goes on as
 * it was unpacked, in the place of its parts, and the GPU draws it larger. */
uint32_t movie_cores(void);
void movie_keep(const uint32_t *texels, uint32_t coarse, void *parts);
void movie_kept(const void *parts, uint32_t *texels);
enum { MOVIE_TEXELS = 320 * 178 };      /* chronotrigger/native/ct/src/movie/movie.h; its parts are larger */

uint32_t movie_cores(void) { return 1; }
void movie_keep(const uint32_t *texels, uint32_t coarse, void *parts)
{
    (void)coarse;
    memcpy(parts, texels, MOVIE_TEXELS * sizeof *texels);
}
void movie_kept(const void *parts, uint32_t *texels) { memcpy(texels, parts, MOVIE_TEXELS * sizeof *texels); }

/* The movie's file, read ahead by one of the engine's jobs (build-switch.sh has movie_stream.c call these): on the Switch the
 * read that comes to the next 2 MB of a file takes a quarter of a second, and the game would stand still for it. One part is
 * read from while the other is filled; a part is a second and a half of the movie. */
size_t movie_read(OwnFile *file, void *to, size_t bytes);
void movie_close(OwnFile *file);
enum { MOVIE_PART = 512 << 10 };
static struct { uint8_t bytes[MOVIE_PART]; size_t size; } movie_part[2];
static OwnFile *movie_file;             /* the one in work */
static nshvc_job_group movie_fills;
static size_t movie_at;                 /* in the part that is read from */
static int movie_front;

static void movie_fill(void *file, uint32_t k)
{
    k = (uint32_t)!movie_front;         /* it stays while a job is at work */
    movie_part[k].size = own_file_read(file, movie_part[k].bytes, MOVIE_PART);
}

size_t movie_read(OwnFile *file, void *to, size_t bytes)
{
    size_t got = 0, n;
    if (movie_file != file) {
        movie_file = file;
        movie_front = 1;
        movie_at = MOVIE_PART;
        movie_part[1].size = MOVIE_PART;        /* as if it had been read from: the first is filled now */
        movie_fills = nshvc_jobs_begin(movie_fill, file, 1);
    }
    while (got < bytes) {
        if (movie_at == MOVIE_PART) {
            nshvc_jobs_wait(movie_fills);
            movie_front ^= 1;
            movie_at = 0;
            movie_fills = nshvc_jobs_begin(movie_fill, file, 1);
        }
        n = movie_part[movie_front].size - movie_at;
        n = n < bytes - got ? n : bytes - got;
        if (!n)
            break;                      /* the file's end: its last part is not full */
        memcpy((uint8_t *)to + got, movie_part[movie_front].bytes + movie_at, n);
        movie_at += n;
        got += n;
    }
    return got;
}

void movie_close(OwnFile *file)
{
    if (file == movie_file) {
        nshvc_jobs_wait(movie_fills);
        movie_file = NULL;
    }
    own_file_close(file);
}

volatile int rr_gl_rate;                /* on Switch both sticks pressed turn it over (host_switch.c) */

/* the pictures a second, small, in the upper right corner of the bound target; up: its first row is at the foot, h rows high */
static void rate_show(int w, int h, int up, int dot)
{
    static const uint16_t digit[10] = { 0x7B6F, 0x2492, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF };   /* 3 x 5 */
    static const float white[4] = { 1, 1, 1, 1 }, black[4] = { 0, 0, 0, 1 };
    static uint64_t since;
    static int shown, count;
    uint64_t now = host_ticks_ns();
    int x = w - 16 * dot, y = 5 * dot, k, b, n;
    count++;
    if (!since || now - since >= 500000000) {
        shown = since ? (int)((double)count * 1e9 / (double)(now - since) + 0.5) : 0;
        shown = shown > 999 ? 999 : shown;
        since = now;
        count = 0;
    }
    open_masks();
    glEnable(GL_SCISSOR_TEST);
#define BOX(x0, y0, bw, bh, colour) (glScissor(x0, up ? h - (y0) - (bh) : (y0), bw, bh), glClearBufferfv(GL_COLOR, 0, colour))
    BOX(x - 2 * dot, y - 2 * dot, 15 * dot, 9 * dot, black);
    for (k = 2, n = shown; k >= 0 && (n || k == 2); k--, n /= 10)
        for (b = 0; b < 15; b++)
            if (digit[n % 10] >> (14 - b) & 1)
                BOX(x + (k * 4 + b % 3) * dot, y + b / 3 * dot, dot, dot, white);
#undef BOX
    glDisable(GL_SCISSOR_TEST);
}

int rr_draw(rr_frame *f)
{
    int w = f->width, h = f->height, ow, oh, has_window = 0, seen, window = host_windowed();
    float aspect = f->aspect;
    size_t p;
    GLenum e;
    take_context();
    frame_no++;
    for (p = 0; p < f->npasses; p++)
        has_window |= f->passes[p].target == RR_TARGET_WINDOW;
    if (window) {
        host_window_take(&w, &h);
        seen = has_window && w > 0 && h > 0;
    } else {
        const char *size = getenv("RR_SIZE"), *every = getenv("RR_EVERY");
        int n = every ? atoi(every) : 1;
        if (size)
            sscanf(size, "%dx%d", &w, &h);
        else
            aspect = 0;
        seen = has_window && frame_no % (uint64_t)(n > 0 ? n : 1) == 0;
    }
    if (w < 1 || h < 1)
        w = h = 1;
    ow = w;
    oh = h;
    if (window)
        scale = h > 720 ? 3 : 2;
    if (scale) {
        w = f->width * scale;
        h = f->height * scale;
        aspect = 0;
    }
    t_last = host_ticks_ns();
    gpu_begin();
    load_shaders(f);
    targets_fit(f, w, h, seen);
    time_to(T_FIT);
    run_texops(f);
    time_to(T_TEXTURES);
    lists_kept_short(f);
    send_buffers(f, w, h, ow, oh, seen);
    time_to(T_BUFFERS);
    run_passes(f, w, h, aspect, seen);
    if (scale && seen)
        finish_whole(f, ow, oh);
    read_w = seen && !window ? ow : 0;
    read_h = oh;
    if (window && seen) {
        EGLint surface_h = oh;
#ifdef __SWITCH__
        surface_h = host_switch_surface_height();       /* eglQuerySurface says 0 there */
#endif
        open_masks();
        glBindFramebuffer(GL_READ_FRAMEBUFFER, (scale ? whole : screens[SCREEN_WINDOW].res).fb[0]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        /* into the surface's upper left corner, which is what the host shows of it */
        glBlitFramebuffer(0, 0, ow, oh, 0, surface_h, ow, surface_h - oh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (rr_gl_rate)
            rate_show(ow, surface_h, 1, oh / 180);
    }
    if (!window && seen && getenv("RR_RATE") && *getenv("RR_RATE")) {
        glBindFramebuffer(GL_FRAMEBUFFER, (scale ? whole : screens[SCREEN_WINDOW].res).fb[0]);
        rate_show(ow, oh, 0, 4);
    }
    if ((e = glGetError()) != GL_NO_ERROR) {
        static int said;
        if (said++ < 20)
            fprintf(stderr, "rr: gl: error 0x%x in picture %llu\n", e, (unsigned long long)frame_no);
    }
    time_to(T_DRAWS);
    glEndQuery(GL_TIME_ELAPSED);
    if (window && seen && !eglSwapBuffers(display, surface)) {
        static int told;
        if (told++ < 5)
            fprintf(stderr, "rr: gl: picture %llu could not be shown (0x%x)\n", (unsigned long long)frame_no, (unsigned)eglGetError());
    }
    time_to(T_SWAP);
    if (window || getenv("RR_TIMES"))
        times_say(f, w, h);
    if (window)
        host_window_give(host_window_handle());
    return window && seen;
}

int rr_read(uint32_t *argb, int *w, int *h)
{
    *w = read_w;
    *h = read_h;
    if (!read_w)
        return 0;
    if (argb) {
        take_context();
        glBindFramebuffer(GL_READ_FRAMEBUFFER, (scale ? whole : screens[SCREEN_WINDOW].res).fb[0]);
        glReadPixels(0, 0, read_w, read_h, GL_BGRA, GL_UNSIGNED_BYTE, argb);
    }
    return 1;
}

/* ---- opening ---- */

static GLuint sampler_make(GLenum wrap, int linear)
{
    static const float nothing[4] = { 0 };
    GLuint s;
    glGenSamplers(1, &s);
    glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_S, (GLint)wrap);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_T, (GLint)wrap);
    glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR, nothing);
    if (linear)
        glSamplerParameterf(s, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY */, 4.0f);
    return s;
}

int rr_open(void)
{
    static const uint8_t at_once[] = { 0, 1, 2, 11, 13, 15, 16, 22 };
    GLuint many_vs = 0;                 /* tiles and solid tiles have the same vertex stage */
    GLint in_vertex = 0;
    GLuint vao;
    int k;
    uint64_t began = host_ticks_ns();
    if (!open_context()) {
        fprintf(stderr, "rr: gl: no OpenGL 4.3 (EGL 0x%x)\n", (unsigned)eglGetError());
        rr_close();
        return 0;
    }
    glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &in_vertex);
    glGetIntegerv(GL_MAX_SAMPLES, &samples_most);
    fprintf(stderr, "rr: gl: %s, %s, %d samples at most, %d storage blocks in the vertex stage\n", (const char *)glGetString(GL_RENDERER),
            (const char *)glGetString(GL_VERSION), samples_most, in_vertex);
    one_by_one = getenv("RR_MANY") && !atoi(getenv("RR_MANY"));
    if (getenv("RR_SCALE"))
        scale = atoi(getenv("RR_SCALE"));
    window_samples = scale || host_windowed() ? 1 : rr_samples_at_most(4);
    glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &uniform_buffer);
    glGenBuffers(1, &data_buffer);
    glGenTextures(1, &data_texture);
    exact = sampler_make(GL_CLAMP_TO_EDGE, 0);
    repeating = sampler_make(GL_REPEAT, 1);
    bordered = sampler_make(GL_CLAMP_TO_BORDER, 1);
    for (k = 0; k < RR_TEX_SLOTS; k++)
        glBindSampler((GLuint)(FIRST_UNIT + k), k == 1 || k == 6 ? repeating : k == 2 || k == 7 || k == 8 ? bordered : exact);
    {
        static const char vs[] = "#version 430 core\nlayout(location = 0) out vec2 at;\nvoid main()\n{\n"
            "    at = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);\n    gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);\n}\n";
        static const char fs[] = "#version 430 core\nlayout(location = 0) in vec2 at;\nlayout(location = 0) out vec4 o;\n"
            "layout(binding = 1) uniform sampler2D t;\nlayout(location = 0) uniform vec2 larger;\nvoid main()\n{\n"
            "    vec2 size = vec2(textureSize(t, 0)), p = at * size, b = floor(p + 0.5);\n"
            "    o = vec4(texture(t, (b - 0.5 + clamp((p - b) * larger + 0.5, 0.0, 1.0)) / size).rgb, 1.0);\n}\n";
        GLint ok = 0;
        enlarge = glCreateProgram();
        glAttachShader(enlarge, compile(GL_VERTEX_SHADER, vs, strlen(vs), "enlarging", 0));
        glAttachShader(enlarge, compile(GL_FRAGMENT_SHADER, fs, strlen(fs), "enlarging", 1));
        glLinkProgram(enlarge);
        glGetProgramiv(enlarge, GL_LINK_STATUS, &ok);
        if (!ok)
            fprintf(stderr, "rr: gl: the enlarging program could not be linked\n");
        smooth_sampler = sampler_make(GL_CLAMP_TO_EDGE, 0);
        glSamplerParameteri(smooth_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glSamplerParameteri(smooth_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    texture_make(&none_colour, RR_BGRA8, 1, 1, 0, 1);
    texture_make(&none_index, RR_R8U, 1, 1, 0, 1);
    texture_make(&none_array, RR_BGRA8, 1, 1, RR_TEX_ARRAY, 1);
    /* Each takes the Switch some 0.1 s and more: here those that this game draws nearly everything with, the others when they are first drawn */
    for (k = 0; k < (int)sizeof at_once; k++)
        if (!program_of(at_once[k], 0)) {
            rr_close();
            return 0;
        }
    for (k = 0; k <= RR_PROGRAMS; k++) {
        const char *vs = k < RR_PROGRAMS ? sources_many[k].vs : k_layer_vs_many, *fs = k < RR_PROGRAMS ? sources_many[k].fs : k_layer_fs_many;
        if (vs) {
            GLint ok = 0;
            GLuint m = glCreateProgram();
            if (k != TILES_SOLID || !many_vs)
                many_vs = compile(GL_VERTEX_SHADER, vs, strlen(vs), "vertex stage, many", k);
            glAttachShader(m, many_vs);
            glAttachShader(m, compile(GL_FRAGMENT_SHADER, fs, strlen(fs), "fragment stage, many", k));
            glLinkProgram(m);
            glGetProgramiv(m, GL_LINK_STATUS, &ok);
            if (ok)
                *(k < RR_PROGRAMS ? &many_program[k] : &layer_program) = m;    /* else its draws stay one by one */
            else
                fprintf(stderr, "rr: gl: program %d for many draws could not be linked\n", k);
        }
    }
    fprintf(stderr, "rr: gl: open after %llu ms\n", (unsigned long long)((host_ticks_ns() - began) / 1000000));
    rr_gl_leave();                      /* the render thread takes it */
    return 1;
}

void rr_close(void)
{
    if (display == EGL_NO_DISPLAY)
        return;
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context != EGL_NO_CONTEXT)
        eglDestroyContext(display, context);        /* and everything made in it */
    if (surface != EGL_NO_SURFACE)
        eglDestroySurface(display, surface);
    eglTerminate(display);
    display = EGL_NO_DISPLAY;
    context = EGL_NO_CONTEXT;
    surface = EGL_NO_SURFACE;
}

void rr_window(void) {}                 /* this window never goes */
const char *rr_name(void) { return "gl"; }
int rr_samples(void) { return window_samples ? window_samples : 1; }
int rr_samples_at_most(int n)
{
    int c = 16;
    while (c > 1 && (c > n || c > samples_most))
        c /= 2;
    return c;
}
int rr_depth_float(void) { return 1; }
int rr_depth_own(void) { return 1; }
const char *rr_shader_ext(void) { return "glsl"; }
const char *rr_shader_ext_source(void) { return NULL; }
