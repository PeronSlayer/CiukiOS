/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 3: the PE module itself (ciukigl-voodoo1.dll /
 * ciukigl-voodoo2.dll, sdk/voodoo/mesa/build.py --profile pe) loaded by name
 * under the host's Wine, as tests/host/gallium_pe_wine.c runs the Gallium
 * module: a Win32 console program built with the module's PE profile
 * (sdk/gallium/profiles.py), no C runtime startup, msvcrt.dll for the C
 * library (Wine's msvcrt.dll and kernel32.dll stand for CiukiOS's, which
 * are Wine-derived). The board is the kernel owner and the chip model of the
 * host tests linked into the program: the module's cm_display ioctl calls
 * voodoo_owner_control with a copied record, as the kernel binding copies
 * it. One full-screen session: the GL strings, a black clear, a flat green
 * triangle and a GL_REPLACE textured one, the swap; pixels checked in the
 * model's screen rows (round 4: the model applies fbzMode's Y origin that
 * fxMesa's GR_ORIGIN_LOWER_LEFT selects, so GL window row y is screen row
 * 479 - y; tests/host/voodoo_mesa_test.c checks every pixel exactly).
 * Output: one line per check, exit code 0 when all pass. */
#include "voodoo_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include "ciuki_mesa.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"

#if CIUKI_VOODOO_CHIP_DEVICE == 2
#define CHIP_CVG 1
#define DLL "ciukigl-voodoo2.dll"
#else
#define CHIP_CVG 0
#define DLL "ciukigl-voodoo1.dll"
#endif
#define W 640u
#define H 480u

__declspec(dllimport) void *__stdcall LoadLibraryA(const char *);
__declspec(dllimport) void *__stdcall GetProcAddress(void *, const char *);
__declspec(dllimport) int __stdcall FreeLibrary(void *);
__declspec(dllimport) void __stdcall ExitProcess(unsigned) __attribute__((noreturn));

static int failures;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}

static struct vm m;
static struct voodoo_owner owner;
static int desk_acquire(void *c) { (void)c; return 0; }
static void desk_release(void *c) { (void)c; }
static int refused;
static int transport(void *opaque, unsigned command, void *record, size_t bytes)
{
    (void)opaque;
    void *k = 0;
    if (bytes) {
        k = malloc(bytes);
        memcpy(k, record, bytes);
    }
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI)) m.check = 0;
    int e = voodoo_host_control(&owner, 93u, command, k, (uint32_t)bytes);
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI) && !e) m.check = 1;
    if (bytes) {
        memcpy(record, k, bytes);
        free(k);
    }
    refused += e != 0;
    return e;
}
static uint32_t pixel(int buffer, uint32_t x, uint32_t y)
{
    uint32_t at;
    return vm_phys(&m, buffer, x, y, &at) ? vm_fb_load16(&m, at) : 0xdeadu;
}

typedef struct cm_context *(*create_fn)(const struct cm_display *, struct cm_context *);
typedef void (*destroy_fn)(struct cm_context *);
typedef int (*swap_fn)(struct cm_context *);
typedef void *(*proc_fn)(const char *);
typedef void (*init_fn)(void);
static unsigned char texels[256 * 256 * 3];

static void run(void)
{
    if (CHIP_CVG) vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);
    else vm_init(&m, 0, DAC_ATT, 2, 1, 2, 0);
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display desk = {0, desk_acquire, desk_release};
    check(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &desk) == 0, "owner claim");
    void *dll = LoadLibraryA(DLL);
    check(dll != 0, "LoadLibraryA " DLL);
    if (!dll) return;
    init_fn initialize = (init_fn)GetProcAddress(dll, "cm_platform_initialize");
    create_fn create = (create_fn)GetProcAddress(dll, "cm_create");
    destroy_fn destroy = (destroy_fn)GetProcAddress(dll, "cm_destroy");
    swap_fn swap = (swap_fn)GetProcAddress(dll, "cm_swap");
    proc_fn proc = (proc_fn)GetProcAddress(dll, "cm_get_proc");
    check(initialize && create && destroy && swap && proc, "cm_* exports resolved");
    if (!initialize || !create || !destroy || !swap || !proc) return;
    initialize();
    uint32_t *ram = calloc(W * H, 4);
    struct cm_display d = {.driver = 22, .chipset = CHIP_CVG ? 0x0002u : 0x0001u, .width = W, .height = H,
                           .color_bits = 32, .depth_bits = 16, .double_buffer = 1, .color_pitch = W * 4u,
                           .framebuffer = (unsigned char *)ram, .framebuffer_bytes = W * H * 4u,
                           .ioctl = transport, .page_flip = 1};
    struct cm_context *c = create(&d, 0);
    check(c != 0, "cm_create (fxMesaCreateBestContext 640x480, full screen)");
    if (!c) return;
    check(owner.state == VOODOO_SESSION && owner.fullscreen, "board session holds the relay");
    const GLubyte *(*getstring)(GLenum) = (const GLubyte *(*)(GLenum))proc("glGetString");
    void (*clearcolor)(GLclampf, GLclampf, GLclampf, GLclampf) = (void (*)(GLclampf, GLclampf, GLclampf, GLclampf))proc("glClearColor");
    void (*clear)(GLbitfield) = (void (*)(GLbitfield))proc("glClear");
    void (*viewport)(GLint, GLint, GLsizei, GLsizei) = (void (*)(GLint, GLint, GLsizei, GLsizei))proc("glViewport");
    void (*matrixmode)(GLenum) = (void (*)(GLenum))proc("glMatrixMode");
    void (*loadidentity)(void) = (void (*)(void))proc("glLoadIdentity");
    void (*ortho)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble) =
        (void (*)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble))proc("glOrtho");
    void (*color3f)(GLfloat, GLfloat, GLfloat) = (void (*)(GLfloat, GLfloat, GLfloat))proc("glColor3f");
    void (*begin)(GLenum) = (void (*)(GLenum))proc("glBegin");
    void (*end)(void) = (void (*)(void))proc("glEnd");
    void (*vertex2f)(GLfloat, GLfloat) = (void (*)(GLfloat, GLfloat))proc("glVertex2f");
    void (*texcoord2f)(GLfloat, GLfloat) = (void (*)(GLfloat, GLfloat))proc("glTexCoord2f");
    void (*teximage2d)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *) =
        (void (*)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *))proc("glTexImage2D");
    void (*texparameteri)(GLenum, GLenum, GLint) = (void (*)(GLenum, GLenum, GLint))proc("glTexParameteri");
    void (*texenvi)(GLenum, GLenum, GLint) = (void (*)(GLenum, GLenum, GLint))proc("glTexEnvi");
    void (*enable)(GLenum) = (void (*)(GLenum))proc("glEnable");
    void (*disable)(GLenum) = (void (*)(GLenum))proc("glDisable");
    GLenum (*geterror)(void) = (GLenum (*)(void))proc("glGetError");
    check(getstring && clearcolor && clear && viewport && matrixmode && loadidentity && ortho && color3f && begin &&
          end && vertex2f && texcoord2f && teximage2d && texparameteri && texenvi && enable && disable && geterror,
          "GL entry points through cm_get_proc");
    if (!getstring || !texenvi || !geterror) return;
    const char *renderer = (const char *)getstring(GL_RENDERER), *version = (const char *)getstring(GL_VERSION);
    printf("GL_VENDOR %s\nGL_RENDERER %s\nGL_VERSION %s\nGL_EXTENSIONS %s\n", (const char *)getstring(GL_VENDOR),
           renderer, version, (const char *)getstring(GL_EXTENSIONS));
    check(renderer && strstr(renderer, CHIP_CVG ? "Voodoo2" : "Voodoo Graphics") != 0, "GL_RENDERER names the board");
    check(version && !strcmp(version, "1.2 Mesa 6.2.1"), "GL_VERSION 1.2 Mesa 6.2.1");
    viewport(0, 0, W, H);
    matrixmode(GL_PROJECTION); loadidentity(); ortho(0, W, 0, H, -1, 1);
    matrixmode(GL_MODELVIEW); loadidentity();
    disable(GL_DEPTH_TEST);
    clearcolor(0, 0, 0, 1);
    clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    color3f(0, 1, 0);
    begin(GL_TRIANGLES); vertex2f(100, 100); vertex2f(300, 100); vertex2f(100, 300); end();
    for (unsigned y = 0; y < 256; y++)
        for (unsigned x = 0; x < 256; x++) {
            unsigned char *t = texels + (y * 256u + x) * 3u;
            t[0] = 255; t[1] = x < 128 ? 255 : 0; t[2] = x < 128 ? 0 : 255;
        }
    texparameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    texparameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    teximage2d(GL_TEXTURE_2D, 0, GL_RGB, 256, 256, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
    texenvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    enable(GL_TEXTURE_2D);
    begin(GL_TRIANGLES);
    texcoord2f(0, 0); vertex2f(100, 330); texcoord2f(1, 0); vertex2f(300, 330); texcoord2f(0, 1); vertex2f(100, 470);
    end();
    disable(GL_TEXTURE_2D);
    check(geterror() == GL_NO_ERROR, "no GL error");
    check(swap(c) == 1, "cm_swap: the board shows the frame");
    unsigned covered = 0, textured = 0, other = 0;        /* GL window coordinates: screen row 479 - y */
    for (uint32_t y = 110; y < 180; y += 9)
        for (uint32_t x = 110; x < 180; x += 13) covered += pixel(0, x, 479u - y) == 0x07e0u;
    for (uint32_t y = 340; y < 440; y += 5)
        for (uint32_t x = 110; x < 100 + (470 - y) * 200 / 140 - 10; x += 9) {
            uint32_t p = pixel(0, x, 479u - y);
            if (p == 0xffe0u || p == 0xf81fu) textured++; else other++;
        }
    check(pixel(0, 20, 479u - 20) == 0 && pixel(0, 450, 479u - 250) == 0, "clear colour around the triangles");
    check(covered >= 40, "flat triangle covered");
    check(textured > 50 && other == 0, "textured triangle: texel colours");
    check(!m.outside && !m.fifo_hits && !owner.stats.refused && !refused, "verified streams, nothing refused");
    printf("MODEL draws=%u pixels=%u tex_writes=%u swaps=%u\n", (unsigned)m.draws, (unsigned)m.pixels,
           (unsigned)m.tex_writes, (unsigned)m.swaps);
    destroy(c);
    check(owner.state == VOODOO_IDLE, "cm_destroy closes the session");
    check(FreeLibrary(dll) != 0, "FreeLibrary");
    free(ram);
    vm_free(&m);
}

int __stdcall entry(void);
int __stdcall entry(void)
{
    run();
    printf("voodoo-mesa-pe %s: %s\n", DLL, failures ? "FAIL" : "PASS");
    fflush(NULL);   /* all streams: no stdout reference (UCRT-style __acrt_iob_func in the headers) */
    ExitProcess(failures ? 1u : 0u);
}
