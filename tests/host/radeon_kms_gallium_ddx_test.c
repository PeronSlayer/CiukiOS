/* Connected Mesa/r300 -> real Radeon KMS -> retained ATI DDX back buffer.
 * This host-only bridge uses native kernel views, not process mappings or
 * the ILP32 wire. The fixture still owns server activation/serialization.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE 1
#include "ciuki_mesa.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "ddx_transport.h"
#include <drm.h>
#include <radeon_drm.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct bridge {
    pthread_mutex_t lock;
    int fd;
    unsigned cs, imports, waits, maps, unmaps, fallback;
    /* fx-r300 c21 (design 21.34): the KMS provider's DRI2 back mode, where
     * PRESENT names the imported back (the kernel side, the server's copy,
     * is the fixture's radeon_ddx_present_submit). */
    int back_mode;
    unsigned pitch, width, height, presents, present_handle;
    /* fx-r300 c22 (design 21.35): the single run through the KMS provider:
     * PRESENT goes to the kernel's provider backend (its provider_present,
     * the server's copy) instead of being recorded for the fixture. */
    int (*present)(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height);
    void *present_ctx;
    int present_result;
};

static int transport(void *opaque, unsigned request, void *data, size_t bytes)
{
    struct bridge *b = opaque;
    if (bytes != CG_DRM_IOC_SIZE(request) || (bytes && !data)) return -EINVAL;
    pthread_mutex_lock(&b->lock);
    int error;
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *q = data;
        error = -EINVAL;
        if (!q->pad && (q->prot == 1 || q->prot == 3) && q->bytes && q->bytes <= SIZE_MAX) {
            void *view = radeon_kms_ddx_map(b->fd, q->offset, (size_t)q->bytes, &error);
            if (view) { q->address = (uintptr_t)view; b->maps++; }
        }
    } else if (request == CG_DRM_IOCTL_UNMAP) {
        const struct cg_drm_unmap *q = data;
        error = q->bytes > SIZE_MAX ? -EINVAL :
            radeon_kms_ddx_unmap((void *)(uintptr_t)q->address, (size_t)q->bytes);
        if (!error) b->unmaps++;
    } else if (request == CG_DRM_IOCTL_PRESENT) {
        const struct cg_drm_present *q = data;
        if (b->back_mode && q->handle && !q->offset && q->pitch == b->pitch && q->width == b->width &&
            q->height == b->height && q->cpp == 4) {
            b->presents++;
            b->present_handle = q->handle;
            error = b->present ? b->present(b->present_ctx, q->handle, q->pitch, q->width, q->height) : 0;
            b->present_result = error;
        } else {
            /* A refused import must never pass via the legacy CPU fallback. */
            b->fallback++;
            error = -EOPNOTSUPP;
        }
    } else {
        error = radeon_kms_ddx_ioctl(b->fd, request, data);
        if (!error && request == DRM_IOCTL_RADEON_CS) b->cs++;
        if (!error && request == DRM_IOCTL_GEM_OPEN) b->imports++;
        if (!error && request == DRM_IOCTL_RADEON_GEM_WAIT_IDLE) b->waits++;
    }
    pthread_mutex_unlock(&b->lock);
    return error;
}

/* back_mode 0: the layout names the buffer as front (the legacy direct
 * path: blit into it and wait); 1: as the KMS provider's DRI2 back (c21:
 * blit, flush without a wait, PRESENT of its handle). Colours follow frame
 * parity. */
static int render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                  int back_mode, int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *present_ctx);
int rk_gallium_render_back(int fd, unsigned name, unsigned pitch, unsigned width,
                           unsigned height, unsigned frame, int back_mode)
{
    return render(fd, name, pitch, width, height, frame, back_mode, NULL, NULL);
}
/* fx-r300 c22: the DRI2 back mode with PRESENT given to `present` (the
 * worker test's forwarding to the kernel's provider backend). */
int rk_gallium_render_provider(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                               unsigned frame, int (*present)(void *, unsigned, unsigned, unsigned, unsigned),
                               void *ctx);
int rk_gallium_render_provider(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                               unsigned frame, int (*present)(void *, unsigned, unsigned, unsigned, unsigned),
                               void *ctx)
{
    return render(fd, name, pitch, width, height, frame, 1, present, ctx);
}
static int render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                  int back_mode, int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *present_ctx)
{
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "live Gallium check line %d: %s\n", __LINE__, #c); \
    abort(); } } while (0)
    const char *path = getenv("CIUKI_R300_GALLIUM_DDX_MODULE");
    CHECK(path && *path);
    /* A process keeps its Gallium module mapped until exit, as CiukiOS's
     * per-process loader does. NODELETE keeps that lifetime across this
     * fixture's repeated frames: dlclose would otherwise unmap the module's
     * pthread_once-initialized globals (still referenced, never freed by
     * upstream Mesa) and turn them into unsymbolizable leak reports. */
    void *module = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!module) fprintf(stderr, "dlopen: %s\n", dlerror());
    CHECK(module);
#define ENTRY(ret, name, args) ret (*name) args = (ret (*) args)dlsym(module, #name); CHECK(name)
    ENTRY(void, cm_platform_initialize, (void));
    ENTRY(void, cm_platform_shutdown, (void));
    ENTRY(struct cm_context *, cm_create, (const struct cm_display *, struct cm_context *));
    ENTRY(int, cm_make_current, (struct cm_context *));
    ENTRY(int, cm_swap, (struct cm_context *));
    ENTRY(void, cm_destroy, (struct cm_context *));
    ENTRY(void *, cm_get_proc, (const char *));
#undef ENTRY
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = back_mode, .pitch = pitch,
                       .width = width, .height = height, .present = present, .present_ctx = present_ctx};
    struct cm_display display = {.driver = CG_FAMILY_R300, .width = width, .height = height,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .front = back_mode ? 0 : name,
        .back = back_mode ? name : 0, .color_pitch = pitch, .opaque = &b, .ioctl = transport};
    const char *debug = getenv("RADEON_DEBUG");
    char *saved_debug = debug ? strdup(debug) : NULL;
    CHECK(!debug || saved_debug);
    /* Same runtime linear-surface setting as the existing byte-oracled
     * Gallium command fixtures; no production driver/build option changes. */
    CHECK(!setenv("RADEON_DEBUG", "notiling", 1));
    cm_platform_initialize();
    struct cm_context *context = cm_create(&display, NULL);
    CHECK(saved_debug ? !setenv("RADEON_DEBUG", saved_debug, 1) : !unsetenv("RADEON_DEBUG"));
    free(saved_debug);
    CHECK(context && cm_make_current(context));
#define PROC(ret, name, args) ret (*name) args = (ret (*) args)cm_get_proc(#name); CHECK(name)
    PROC(void, glViewport, (int, int, int, int));
    PROC(void, glClearColor, (float, float, float, float));
    PROC(void, glClear, (unsigned));
    PROC(void, glShadeModel, (unsigned));
    PROC(void, glColor3f, (float, float, float));
    PROC(void, glBegin, (unsigned));
    PROC(void, glVertex2f, (float, float));
    PROC(void, glEnd, (void));
    PROC(unsigned, glGetError, (void));
#undef PROC
    glViewport(0, 0, (int)width, (int)height);
    const unsigned odd = frame & 1u;
    glClearColor(0, odd ? 1 : 0, odd ? 0 : 1, 1);
    glClear(0x4000); /* GL_COLOR_BUFFER_BIT */
    glShadeModel(0x1d00); /* GL_FLAT */
    glColor3f(odd ? 0 : 1, 0, odd ? 1 : 0);
    glBegin(4); /* GL_TRIANGLES */
    glVertex2f(-0.75f, -0.75f); glVertex2f(0.75f, -0.75f); glVertex2f(0, 0.75f);
    glEnd();
    CHECK(!glGetError());
    CHECK(!cm_swap(context) && !glGetError());
    /* c21: the DRI2 back path presents once and never waits for its own
     * fence (the server's copy is ordered by the kernel). */
    const unsigned swap_waits = b.waits;
    if (back_mode) CHECK(b.presents == 1 && b.present_handle && !swap_waits && !b.fallback && !b.present_result);
    CHECK(cm_make_current(NULL));
    cm_destroy(context); /* drain the real winsys submission worker before releasing b */
    cm_platform_shutdown();
    CHECK(b.cs && b.imports == 1 && (back_mode || b.waits) && !b.fallback && b.maps == b.unmaps);
    printf("live Gallium: frame %u (%s), real CS %u/import %u/wait %u (at swap %u), views %u/%u, PRESENT %u, CPU fallback %u\n",
           frame, back_mode ? "DRI2 back" : "front", b.cs, b.imports, b.waits, swap_waits, b.maps, b.unmaps,
           b.presents, b.fallback);
    CHECK(!pthread_mutex_destroy(&b.lock));
    CHECK(!dlclose(module));
    return 0;
#undef CHECK
}
