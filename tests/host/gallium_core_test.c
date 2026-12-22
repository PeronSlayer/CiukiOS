/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the Mesa 21.3.9 Gallium core (state tracker, GLSL/NIR,
 * softpipe) driven through the CiukiOS private cm_* boundary, the way the
 * WGL bridge (sdk/win32/opengl32/mesa.c) drives the classic library: every
 * GL entry point comes from cm_get_proc, contexts from cm_create, frames
 * from cm_swap/cm_finish into the display memory a cm_display names.
 * Expected pixels are computed here from the OpenGL rules (clear values,
 * pixel-centre coverage of axis-aligned and diagonal edges, depth LESS,
 * NEAREST texel selection, a constant fragment shader); the display
 * guard bytes prove every write stays inside the described plane. This is
 * host evidence for the module boundary and the software family only. */
#define GL_GLEXT_PROTOTYPES 1
#include "GL/gl.h"
#include "GL/glext.h"
#include "ciuki_gallium.h"
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TYPE(name) typedef __typeof__(name) name##_t
TYPE(glClearColor); TYPE(glClear); TYPE(glClearDepth); TYPE(glEnable); TYPE(glDisable); TYPE(glDepthFunc);
TYPE(glMatrixMode); TYPE(glLoadIdentity); TYPE(glOrtho); TYPE(glBegin); TYPE(glEnd); TYPE(glVertex3f);
TYPE(glColor3f); TYPE(glTexCoord2f); TYPE(glGenTextures); TYPE(glBindTexture); TYPE(glTexImage2D);
TYPE(glTexParameteri); TYPE(glReadPixels); TYPE(glReadBuffer); TYPE(glDrawBuffer); TYPE(glGetString);
TYPE(glGetError); TYPE(glViewport); TYPE(glFinish); TYPE(glIsTexture); TYPE(glDeleteTextures);
TYPE(glCreateShader); TYPE(glShaderSource); TYPE(glCompileShader); TYPE(glGetShaderiv); TYPE(glCreateProgram);
TYPE(glAttachShader); TYPE(glLinkProgram); TYPE(glGetProgramiv); TYPE(glUseProgram); TYPE(glDeleteProgram);
TYPE(glDeleteShader); TYPE(glGetShaderInfoLog);

static struct gl {
    glClearColor_t *ClearColor; glClear_t *Clear; glClearDepth_t *ClearDepth; glEnable_t *Enable;
    glDisable_t *Disable; glDepthFunc_t *DepthFunc; glMatrixMode_t *MatrixMode; glLoadIdentity_t *LoadIdentity;
    glOrtho_t *Ortho; glBegin_t *Begin; glEnd_t *End; glVertex3f_t *Vertex3f; glColor3f_t *Color3f;
    glTexCoord2f_t *TexCoord2f; glGenTextures_t *GenTextures; glBindTexture_t *BindTexture;
    glTexImage2D_t *TexImage2D; glTexParameteri_t *TexParameteri; glReadPixels_t *ReadPixels;
    glReadBuffer_t *ReadBuffer; glDrawBuffer_t *DrawBuffer; glGetString_t *GetString; glGetError_t *GetError;
    glViewport_t *Viewport; glFinish_t *Finish; glIsTexture_t *IsTexture; glDeleteTextures_t *DeleteTextures;
    glCreateShader_t *CreateShader; glShaderSource_t *ShaderSource; glCompileShader_t *CompileShader;
    glGetShaderiv_t *GetShaderiv; glCreateProgram_t *CreateProgram; glAttachShader_t *AttachShader;
    glLinkProgram_t *LinkProgram; glGetProgramiv_t *GetProgramiv; glUseProgram_t *UseProgram;
    glDeleteProgram_t *DeleteProgram; glDeleteShader_t *DeleteShader; glGetShaderInfoLog_t *GetShaderInfoLog;
} gl;

static void *proc(const char *name) {
    void *p = cm_get_proc(name);
    if (!p) {
        fprintf(stderr, "cm_get_proc(%s) failed\n", name);
        abort();
    }
    return p;
}

static void load(void) {
#define L(field, name) gl.field = (name##_t *)proc(#name)
    L(ClearColor, glClearColor); L(Clear, glClear); L(ClearDepth, glClearDepth); L(Enable, glEnable);
    L(Disable, glDisable); L(DepthFunc, glDepthFunc); L(MatrixMode, glMatrixMode); L(LoadIdentity, glLoadIdentity);
    L(Ortho, glOrtho); L(Begin, glBegin); L(End, glEnd); L(Vertex3f, glVertex3f); L(Color3f, glColor3f);
    L(TexCoord2f, glTexCoord2f); L(GenTextures, glGenTextures); L(BindTexture, glBindTexture);
    L(TexImage2D, glTexImage2D); L(TexParameteri, glTexParameteri); L(ReadPixels, glReadPixels);
    L(ReadBuffer, glReadBuffer); L(DrawBuffer, glDrawBuffer); L(GetString, glGetString); L(GetError, glGetError);
    L(Viewport, glViewport); L(Finish, glFinish); L(IsTexture, glIsTexture); L(DeleteTextures, glDeleteTextures);
    L(CreateShader, glCreateShader); L(ShaderSource, glShaderSource); L(CompileShader, glCompileShader);
    L(GetShaderiv, glGetShaderiv); L(CreateProgram, glCreateProgram); L(AttachShader, glAttachShader);
    L(LinkProgram, glLinkProgram); L(GetProgramiv, glGetProgramiv); L(UseProgram, glUseProgram);
    L(DeleteProgram, glDeleteProgram); L(DeleteShader, glDeleteShader); L(GetShaderInfoLog, glGetShaderInfoLog);
#undef L
}

/* A display plane with guard bytes before, after and in each row's padding. */
#define GUARD 0xA5u
#define FRONT 4096u
#define TAIL 4096u
#define PAD 64u
struct surface {
    unsigned char *memory;
    struct cm_display display;
};

static struct surface surface(unsigned w, unsigned h, unsigned color_bits, unsigned depth_bits, int double_buffer,
                              void *device) {
    struct surface s;
    unsigned pitch = w * (color_bits / 8) + PAD;
    uint32_t bytes = FRONT + pitch * h + TAIL;
    s.memory = malloc(bytes);
    assert(s.memory);
    memset(s.memory, GUARD, bytes);
    memset(&s.display, 0, sizeof(s.display));
    s.display.driver = CG_FAMILY_SOFTPIPE;
    s.display.width = w;
    s.display.height = h;
    s.display.color_bits = color_bits;
    s.display.depth_bits = depth_bits;
    s.display.double_buffer = double_buffer;
    s.display.framebuffer = s.memory;
    s.display.framebuffer_bytes = bytes;
    s.display.front = FRONT;
    s.display.color_pitch = pitch;
    s.display.opaque = device;
    return s;
}

static void guards_intact(const struct surface *s) {
    const struct cm_display *d = &s->display;
    unsigned row = d->width * (d->color_bits / 8);
    for (uint32_t i = 0; i < FRONT; i++)
        assert(s->memory[i] == GUARD);
    for (unsigned y = 0; y < d->height; y++)
        for (unsigned i = row; i < d->color_pitch; i++)
            assert(s->memory[FRONT + y * d->color_pitch + i] == GUARD);
    for (uint32_t i = FRONT + d->color_pitch * d->height; i < d->framebuffer_bytes; i++)
        assert(s->memory[i] == GUARD);
}

/* Pixel (x, y) in GL window coordinates (y up) of an XRGB8888 plane, as
 * 0xRRGGBB: display row 0 is the top row. */
static uint32_t pixel32(const struct surface *s, unsigned x, unsigned y) {
    const struct cm_display *d = &s->display;
    const unsigned char *p = s->memory + FRONT + (d->height - 1 - y) * d->color_pitch + x * 4;
    return (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static uint16_t pixel16(const struct surface *s, unsigned x, unsigned y) {
    const struct cm_display *d = &s->display;
    const unsigned char *p = s->memory + FRONT + (d->height - 1 - y) * d->color_pitch + x * 2;
    return (uint16_t)(p[0] | p[1] << 8);
}

static void pixel_space(unsigned w, unsigned h) {
    gl.Viewport(0, 0, (GLsizei)w, (GLsizei)h);
    gl.MatrixMode(GL_PROJECTION);
    gl.LoadIdentity();
    gl.Ortho(0, w, 0, h, -1, 1);
    gl.MatrixMode(GL_MODELVIEW);
    gl.LoadIdentity();
}

static void quad(float x0, float y0, float x1, float y1, float z) {
    gl.Begin(GL_QUADS);
    gl.TexCoord2f(0, 0); gl.Vertex3f(x0, y0, z);
    gl.TexCoord2f(1, 0); gl.Vertex3f(x1, y0, z);
    gl.TexCoord2f(1, 1); gl.Vertex3f(x1, y1, z);
    gl.TexCoord2f(0, 1); gl.Vertex3f(x0, y1, z);
    gl.End();
}

static int near(unsigned a, unsigned b) { return a > b ? a - b <= 1 : b - a <= 1; }

static void test_refusals(void) {
    assert(!cm_create(NULL, NULL));
    struct surface s = surface(16, 16, 32, 24, 1, &s);
    struct cm_display d = s.display;
    d.driver = 1; /* the classic Savage registry value: not a Gallium family */
    assert(!cm_create(&d, NULL));
    d = s.display; d.width = 0; assert(!cm_create(&d, NULL));
    d = s.display; d.width = 4096; assert(!cm_create(&d, NULL));
    d = s.display; d.color_pitch = 16 * 4 - 4; assert(!cm_create(&d, NULL));
    d = s.display; d.color_pitch = 16 * 4 + 1; assert(!cm_create(&d, NULL));
    d = s.display; d.front = d.framebuffer_bytes - 16; assert(!cm_create(&d, NULL));
    d = s.display; d.framebuffer = NULL; assert(!cm_create(&d, NULL));
    d = s.display; d.color_bits = 24; assert(!cm_create(&d, NULL));
    d = s.display; d.depth_bits = 32; assert(!cm_create(&d, NULL));
    d = s.display; d.depth_bits = 16; d.stencil_bits = 8; assert(!cm_create(&d, NULL));
    d = s.display; d.color_bits = 16; d.alpha_bits = 8; assert(!cm_create(&d, NULL));
    assert(cm_swap(NULL) < 0 && cm_finish(NULL) < 0 && !cm_share(NULL, NULL));
    assert(!cm_get_proc(NULL) && !cm_get_proc("wglSwapBuffers") && !cm_get_proc("glNoSuchFunction"));
    guards_intact(&s);
    free(s.memory);
    puts("PASS refusals: unknown family, sizes, pitch, bounds, formats, null calls");
}

/* Clear, a half-plane triangle, depth LESS and a swap: every pixel checked. */
static void test_raster(void) {
    enum { W = 64, H = 64 };
    struct surface s = surface(W, H, 32, 24, 1, &s);
    struct cm_context *c = cm_create(&s.display, NULL);
    assert(c);
    load();
    const char *renderer = (const char *)gl.GetString(GL_RENDERER);
    const char *version = (const char *)gl.GetString(GL_VERSION);
    assert(renderer && strstr(renderer, "softpipe") && version);
    printf("INFO renderer=\"%s\" version=\"%s\"\n", renderer, version);
    pixel_space(W, H);
    gl.ClearColor(0.0f, 0.0f, 1.0f, 1.0f);
    gl.ClearDepth(1.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LESS);
    /* glOrtho(.., -1, 1) maps object z to window depth (1 - z) / 2. Near red
     * triangle (0,0)-(W,0)-(0,H) at z=0.5: depth 0.25. */
    gl.Color3f(1, 0, 0);
    gl.Begin(GL_TRIANGLES);
    gl.Vertex3f(0, 0, 0.5f); gl.Vertex3f(W, 0, 0.5f); gl.Vertex3f(0, H, 0.5f);
    gl.End();
    /* Far green quad at z=-0.5 (depth 0.75) over everything: fails LESS
     * where red is, passes over the cleared depth 1.0. */
    gl.Color3f(0, 1, 0);
    quad(0, 0, W, H, -0.5f);
    assert(gl.GetError() == GL_NO_ERROR);
    struct cm_cost before, after;
    cm_get_cost(c, &before);
    assert(cm_swap(c) == 0);
    cm_get_cost(c, &after);
    assert(after.submissions == before.submissions + 1 && !after.error);
    unsigned red = 0, green = 0, edge = 0;
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++) {
            uint32_t p = pixel32(&s, x, y);
            /* Pixel centre (x+.5, y+.5) inside x+y < W: red; outside: green;
             * on the diagonal (x+y+1 == W) the tie rule decides. */
            if (x + y + 1 < W) { assert(p == 0xff0000); red++; }
            else if (x + y + 1 > W) { assert(p == 0x00ff00); green++; }
            else { assert(p == 0xff0000 || p == 0x00ff00); edge++; }
        }
    printf("PASS raster: %u red (depth-kept), %u green (LESS over clear), %u diagonal tie pixels\n", red, green, edge);
    /* After SwapBuffers the front buffer holds the frame. */
    uint32_t front[W * H];
    gl.ReadBuffer(GL_FRONT);
    gl.ReadPixels(0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, front);
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            assert((front[y * W + x] & 0xffffff) == pixel32(&s, x, y));
    gl.ReadBuffer(GL_BACK);
    assert(gl.GetError() == GL_NO_ERROR);
    puts("PASS swap: display plane == glReadPixels(GL_FRONT) after SwapBuffers");
    /* cm_error raises the GL error on the current context. */
    cm_error(GL_INVALID_OPERATION);
    assert(gl.GetError() == GL_INVALID_OPERATION && gl.GetError() == GL_NO_ERROR);
    guards_intact(&s);
    cm_destroy(c);
    free(s.memory);
    puts("PASS boundary: cm_error, cost counters, guards intact");
}

/* NEAREST texel selection through a 2x2 texture over the whole plane. */
static void test_texture_and_share(void) {
    enum { W = 32, H = 32 };
    int device;
    struct surface a = surface(W, H, 32, 16, 1, &device), b = surface(W, H, 32, 16, 1, &device);
    struct cm_context *ca = cm_create(&a.display, NULL);
    assert(ca);
    const unsigned char texels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    GLuint name = 0;
    gl.GenTextures(1, &name);
    gl.BindTexture(GL_TEXTURE_2D, name);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    /* A second context sharing the first one's objects (wglShareLists). */
    struct cm_context *cb = cm_create(&b.display, ca);
    assert(cb && cm_make_current(cb));
    assert(gl.IsTexture(name));
    pixel_space(W, H);
    gl.ClearColor(0, 0, 0, 1);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    gl.Enable(GL_TEXTURE_2D);
    gl.BindTexture(GL_TEXTURE_2D, name);
    gl.Color3f(1, 1, 1);
    quad(0, 0, W, H, 0);
    assert(gl.GetError() == GL_NO_ERROR);
    assert(cm_swap(cb) == 0);
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++) {
            unsigned t = (y >= H / 2) * 2 + (x >= W / 2);
            uint32_t want = (uint32_t)texels[t * 4] << 16 | (uint32_t)texels[t * 4 + 1] << 8 | texels[t * 4 + 2];
            assert(pixel32(&b, x, y) == want);
        }
    /* The first display received nothing: its context never swapped. */
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            assert(a.memory[FRONT + y * a.display.color_pitch + x * 4] == GUARD);
    /* A context of another device cannot share with these. */
    int other;
    struct surface o = surface(W, H, 32, 16, 1, &other);
    assert(!cm_create(&o.display, ca));
    struct cm_context *co = cm_create(&o.display, NULL);
    assert(co && !cm_share(co, ca));
    cm_destroy(co);
    guards_intact(&a); guards_intact(&b); guards_intact(&o);
    assert(cm_make_current(ca));
    gl.DeleteTextures(1, &name);
    cm_destroy(cb); cm_destroy(ca);
    free(a.memory); free(b.memory); free(o.memory);
    puts("PASS texture: NEAREST 2x2 quadrants on a shared context; cross-device sharing refused");
}

/* A GLSL program: GLSL compiler -> NIR -> TGSI -> softpipe. */
static void test_glsl(void) {
    enum { W = 16, H = 16 };
    struct surface s = surface(W, H, 32, 0, 1, &s);
    struct cm_context *c = cm_create(&s.display, NULL);
    assert(c);
    static const char *vs = "#version 110\nvoid main() { gl_Position = ftransform(); }\n";
    static const char *fs = "#version 110\nuniform float unused;\n"
                            "void main() { gl_FragColor = vec4(0.25, 0.5, 0.75, 1.0); }\n";
    GLuint v = gl.CreateShader(GL_VERTEX_SHADER), f = gl.CreateShader(GL_FRAGMENT_SHADER);
    gl.ShaderSource(v, 1, &vs, NULL); gl.CompileShader(v);
    gl.ShaderSource(f, 1, &fs, NULL); gl.CompileShader(f);
    GLint ok = 0;
    gl.GetShaderiv(v, GL_COMPILE_STATUS, &ok); assert(ok);
    gl.GetShaderiv(f, GL_COMPILE_STATUS, &ok); assert(ok);
    GLuint program = gl.CreateProgram();
    gl.AttachShader(program, v); gl.AttachShader(program, f);
    gl.LinkProgram(program);
    gl.GetProgramiv(program, GL_LINK_STATUS, &ok); assert(ok);
    /* A shader that does not compile reports it (no crash, no frame). */
    static const char *bad = "#version 110\nvoid main() { gl_FragColor = undefined_symbol; }\n";
    GLuint broken = gl.CreateShader(GL_FRAGMENT_SHADER);
    gl.ShaderSource(broken, 1, &bad, NULL); gl.CompileShader(broken);
    gl.GetShaderiv(broken, GL_COMPILE_STATUS, &ok); assert(!ok);
    char log[256] = {0};
    gl.GetShaderInfoLog(broken, sizeof(log), NULL, log);
    assert(strstr(log, "undefined_symbol"));
    pixel_space(W, H);
    gl.ClearColor(0, 0, 0, 1);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    gl.UseProgram(program);
    quad(0, 0, W, H, 0);
    gl.UseProgram(0);
    assert(gl.GetError() == GL_NO_ERROR);
    assert(cm_swap(c) == 0);
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++) {
            uint32_t p = pixel32(&s, x, y);
            /* UNORM8 of 0.25/0.5/0.75 is 64, 128, 191 (round to nearest; 127/128 tolerated). */
            assert(near(p >> 16 & 255, 64) && near(p >> 8 & 255, 128) && near(p & 255, 191));
        }
    gl.DeleteProgram(program); gl.DeleteShader(v); gl.DeleteShader(f); gl.DeleteShader(broken);
    guards_intact(&s);
    cm_destroy(c);
    free(s.memory);
    puts("PASS glsl: #version 110 program compiled, linked and drawn; compile error reported");
}

/* Single-buffered context: glFinish presents the front buffer. RGB565. */
static void test_single_buffered_565(void) {
    enum { W = 24, H = 8 };
    struct surface s = surface(W, H, 16, 16, 0, &s);
    struct cm_context *c = cm_create(&s.display, NULL);
    assert(c);
    pixel_space(W, H);
    gl.ClearColor(1, 0, 0, 1);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Color3f(0, 1, 0);
    quad(0, 0, W / 2, H, 0);
    assert(cm_finish(c) == 0);
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            assert(pixel16(&s, x, y) == (x < W / 2 ? 0x07e0 : 0xf800));
    struct cm_cost cost;
    cm_get_cost(c, &cost);
    assert(cost.submissions >= 1 && !cost.error);
    /* cm_swap of a single-buffered context is a finish: the same plane. */
    assert(cm_swap(c) == 0);
    assert(pixel16(&s, 0, 0) == 0x07e0 && pixel16(&s, W - 1, 0) == 0xf800);
    guards_intact(&s);
    cm_destroy(c);
    free(s.memory);
    puts("PASS single-buffered RGB565: glFinish presents the front buffer");
}

/* A read-only capability context answers queries and presents nothing. */
static void test_capability(void) {
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    d.driver = CG_FAMILY_SOFTPIPE;
    d.width = 640; d.height = 480; d.color_bits = 32; d.depth_bits = 24; d.stencil_bits = 8;
    d.double_buffer = 1; d.read_only = 1; d.opaque = &d;
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    const char *extensions = (const char *)gl.GetString(GL_EXTENSIONS);
    assert(extensions && strstr(extensions, "GL_ARB_multitexture"));
    pixel_space(640, 480);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    assert(cm_swap(c) == 0 && cm_finish(c) == 0);
    struct cm_cost cost;
    cm_get_cost(c, &cost);
    assert(cost.submissions == 0 && !cost.error);
    cm_destroy(c);
    assert(cm_make_current(NULL));
    puts("PASS capability: read-only context answers GL queries, presents nothing");
}

/* fx-chromeh6 part 6 (review r1 finding 12): softpipe answers a proxy
 * depth TexImage as upstream Mesa (21.3.9 and 26.2.2 st_TestProxyTexImage:
 * only a LINEAR/NEAREST min filter makes it test one level), not with the
 * VIA Chrome9 level-0 answer that core patch 0007 gives that family alone.
 * GL_DEPTH_COMPONENT24 is 4 bytes per texel on softpipe; a 16384x16384
 * level is exactly SP_MAX_TEXTURE_SIZE (1 GiB, refused only when larger:
 * sp_texture.c softpipe_resource_layout) and a full chain is 4/3 of it.
 * The proxy object's default min filter is GL_NEAREST_MIPMAP_LINEAR, so
 * upstream asks about the full chain and refuses; the level-0 answer
 * would accept. The immutable one-level query shows the single level
 * fits, so the refusal comes from the full-chain assumption alone. */
TYPE(glGetTexLevelParameteriv); TYPE(glTexStorage2D);
static void test_proxy_depth(void) {
    struct surface s = surface(16, 16, 32, 24, 1, &s);
    struct cm_context *c = cm_create(&s.display, NULL);
    assert(c);
    glGetTexLevelParameteriv_t *level_parameter = (glGetTexLevelParameteriv_t *)proc("glGetTexLevelParameteriv");
    glTexStorage2D_t *storage = (glTexStorage2D_t *)proc("glTexStorage2D");
    GLint width = -1;
    gl.TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 16384, 16384, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
                  NULL);
    level_parameter(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    assert(width == 0);
    width = -1;
    gl.TexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 8192, 8192, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
                  NULL);
    level_parameter(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    assert(width == 8192);
    width = -1;
    storage(GL_PROXY_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, 16384, 16384);
    level_parameter(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    assert(width == 16384);
    assert(gl.GetError() == GL_NO_ERROR);
    cm_destroy(c);
    assert(cm_make_current(NULL));
    free(s.memory);
    puts("PASS proxy depth: softpipe refuses a 16384x16384 GL_DEPTH_COMPONENT24 TexImage proxy as upstream "
         "(full chain over 1 GiB), accepts 8192x8192 and the one-level TexStorage proxy");
}

int main(void) {
    test_refusals();
    test_raster();
    test_texture_and_share();
    test_glsl();
    test_single_buffered_565();
    test_capability();
    test_proxy_depth();
    cm_platform_shutdown();
    puts("PASS gallium core: all cases");
    return 0;
}
