/* Connected Mesa/r300 -> real Radeon KMS -> retained ATI DDX back buffer.
 * This host-only bridge uses native kernel views, not process mappings or
 * the ILP32 wire. The fixture still owns server activation/serialization.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE 1
#include "ciuki_mesa.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "ddx_transport.h"
#include "ciuki_radeon_kms.h"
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
    int window_mode;
    unsigned pitch, width, height, presents, present_handle;
    /* fx-r300 c22 (design 21.35): the single run through the KMS provider:
     * PRESENT goes to the kernel's provider backend (its provider_present,
     * the server's copy) instead of being recorded for the fixture. */
    int (*present)(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height);
    void *present_ctx;
    int present_result;
    /* fx-r300 c24 (design 21.42): cm_display.buffers forwarded to the
     * worker test (the kernel's CIUKI_DRM_BUFFERS layout); the new pitch
     * becomes the one PRESENT must carry. */
    int (*buffers)(void *ctx, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
    void *buffers_ctx;
    unsigned buffer_queries;
};
static int bridge_buffers(void *opaque, uint32_t width, uint32_t height, uint32_t *front, uint32_t *back,
                          uint32_t *pitch)
{
    struct bridge *b = opaque;
    unsigned nb = 0, np = 0;
    pthread_mutex_lock(&b->lock);
    b->buffer_queries++;
    pthread_mutex_unlock(&b->lock);
    int e = b->buffers ? b->buffers(b->buffers_ctx, width, height, &nb, &np) : -EOPNOTSUPP;
    if (e) return e;
    pthread_mutex_lock(&b->lock);
    b->pitch = np; b->width = width; b->height = height;
    pthread_mutex_unlock(&b->lock);
    *front = 0; *back = nb; *pitch = np;
    return 0;
}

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
            error = !b->window_mode && b->present ? b->present(b->present_ctx, q->handle, q->pitch, q->width, q->height) : 0;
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

static int wgl_window_copy(void *opaque)
{
    struct bridge *b = opaque;
    return b->present ? b->present(b->present_ctx, b->present_handle, b->pitch, b->width, b->height) : -EINVAL;
}
int rk_classic_render_resize(int fd, unsigned name, unsigned pitch,
                            int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                            int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *));
int rk_classic_render_resize(int fd, unsigned name, unsigned pitch,
                            int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                            int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *))
{
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    if (radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info)) return -ENODEV;
    const char *path = getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE");
    void *module = path ? dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE) : NULL;
    if (!module) return -ENODEV;
#define LOAD(ret, name, args) ret (*name) args = (ret (*) args)dlsym(module, #name); if (!name) abort()
    LOAD(struct cm_context *, cm_create, (const struct cm_display *, struct cm_context *));
    LOAD(int, cm_resize, (struct cm_context *, unsigned, unsigned));
    LOAD(int, cm_swap, (struct cm_context *));
    LOAD(void, cm_destroy, (struct cm_context *));
    LOAD(void *, cm_get_proc, (const char *));
#undef LOAD
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = 1,
        .pitch = pitch, .width = 320, .height = 240, .present = present, .present_ctx = ctx,
        .buffers = buffers, .buffers_ctx = ctx};
    struct cm_display d = {.driver = RADEON_KMS_CLASSIC_FAMILY, .chipset = chipset, .width = 320, .height = 240,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .back = name, .color_pitch = pitch,
        .opaque = &b, .ioctl = transport, .buffers = bridge_buffers};
    struct cm_context *c = cm_create(&d, NULL);
    if (!c) abort();
    void (*viewport)(int, int, int, int) = cm_get_proc("glViewport");
    void (*clear_color)(float, float, float, float) = cm_get_proc("glClearColor");
    void (*clear)(unsigned) = cm_get_proc("glClear");
    void (*color)(float, float, float) = cm_get_proc("glColor3f");
    void (*begin)(unsigned) = cm_get_proc("glBegin");
    void (*vertex)(float, float) = cm_get_proc("glVertex2f");
    void (*end)(void) = cm_get_proc("glEnd");
    unsigned (*error)(void) = cm_get_proc("glGetError");
    static const unsigned sizes[][2] = {{320, 240}, {130, 70}, {402, 302}, {320, 240}};
    clear_color(0, 1, 0, 1); color(0, 0, 1); /* preserved GL state across each resize */
    for (unsigned i = 0; i < 4; i++) {
        unsigned w = sizes[i][0], h = sizes[i][1];
        if (cm_resize(c, w, h)) abort();
        viewport(0, 0, (int)w, (int)h); clear(0x4000);
        begin(4); vertex(-.75f, -.75f); vertex(.75f, -.75f); vertex(0, .75f); end();
        if (error() || cm_swap(c) || error()) abort();
    }
    cm_destroy(c);
    int e = b.presents == 4 && b.buffer_queries == 3 && !b.fallback && b.maps == b.unmaps ? 0 : -EPROTO;
    pthread_mutex_destroy(&b.lock); dlclose(module); return e;
}
int rk_classic_wgl_render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, int window,
                          int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx);
int rk_classic_wgl_render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, int window,
                          int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx)
{
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    if (radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info)) return -ENODEV;
    const char *path = getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE");
    if (!path) return -ENODEV;
    void *module = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!module) return -ENODEV;
    int (*wgl)(const struct cm_display *, int, int (*)(void *)) =
        (int (*)(const struct cm_display *, int, int (*)(void *)))dlsym(module, "cm_test_wgl_render");
    if (!wgl) { dlclose(module); return -ENOSYS; }
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd, .back_mode = 1, .window_mode = window,
        .pitch = pitch, .width = width, .height = height, .present = present, .present_ctx = ctx};
    struct cm_display d = {.driver = RADEON_KMS_CLASSIC_FAMILY, .chipset = chipset, .width = width, .height = height,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .back = name, .color_pitch = pitch,
        .opaque = &b, .ioctl = transport};
    int e = wgl(&d, window, wgl_window_copy);
    if (!e && (!b.cs || !b.presents || b.fallback || b.maps != b.unmaps)) e = -EPROTO;
    pthread_mutex_destroy(&b.lock); dlclose(module);
    return e;
}

/* back_mode 0: the layout names the buffer as front (the legacy direct
 * path: blit into it and wait); 1: as the KMS provider's DRI2 back (c21:
 * blit, flush without a wait, PRESENT of its handle). Colours follow frame
 * parity. */
static int render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                  int back_mode, int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *present_ctx,
                  int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                  int (*between)(void *), void *between_ctx, unsigned frames);
int rk_gallium_render_back(int fd, unsigned name, unsigned pitch, unsigned width,
                           unsigned height, unsigned frame, int back_mode)
{
    return render(fd, name, pitch, width, height, frame, back_mode, NULL, NULL, NULL, NULL, NULL, NULL, 1);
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
    return render(fd, name, pitch, width, height, frame, 1, present, ctx, NULL, NULL, NULL, NULL, 1);
}
/* fx-r300 c24 (design 21.42): one context, two frames. The first (colours
 * of frame + 1) is presented into the back `name` (the client imports and
 * holds it); `between` then has the server set a mode on the same screen
 * (a DRI2 invalidation); the second frame's present gets the kernel's
 * ESTALE, the production r300.c asks cm_display.buffers (forwarded to
 * `buffers`), imports the new back by name and presents into it. */
int rk_gallium_render_requery(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                              int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                              int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                              int (*between)(void *), void *between_ctx);
int rk_gallium_render_requery(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                              int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                              int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                              int (*between)(void *), void *between_ctx)
{
    return render(fd, name, pitch, width, height, frame, 1, present, ctx, buffers, buffers_ctx, between, between_ctx, 2);
}
int rk_classic_render_lifecycle(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                                int (*between)(void *), void *between_ctx);
int rk_classic_render_lifecycle(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                                int (*between)(void *), void *between_ctx)
{
    return render(fd, name, pitch, width, height, 1, 1, present, ctx, NULL, NULL, between, between_ctx, 3);
}
static int render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                  int back_mode, int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *present_ctx,
                  int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                  int (*between)(void *), void *between_ctx, unsigned frames)
{
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "live Mesa check line %d: %s\n", __LINE__, #c); \
    abort(); } } while (0)
    uint32_t chipset = 0;
    struct drm_radeon_info info = {.request = RADEON_INFO_DEVICE_ID, .value = (uintptr_t)&chipset};
    CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_INFO, &info));
    unsigned renderer = radeon_kms_renderer(0x1002, chipset);
    const int classic = renderer == RADEON_KMS_CLASSIC_FAMILY;
    const char *path = getenv(classic ? "CIUKI_RADEON_CLASSIC_DDX_MODULE" : "CIUKI_R300_GALLIUM_DDX_MODULE");
    CHECK(path && *path);
    /* A process keeps its Mesa driver module mapped until exit, as CiukiOS's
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
                       .width = width, .height = height, .present = present, .present_ctx = present_ctx,
                       .buffers = buffers, .buffers_ctx = buffers_ctx};
    struct cm_display display = {.driver = renderer, .chipset = chipset, .width = width, .height = height,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .front = back_mode ? 0 : name,
        .back = back_mode ? name : 0, .color_pitch = pitch, .opaque = &b, .ioctl = transport,
        .buffers = buffers ? bridge_buffers : NULL};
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
    /* c24: with `between`, a first frame (frame + 1's colours) before it. */
    for (unsigned pass = 0; pass < frames; pass++) {
        const unsigned odd = (pass + 1 == frames ? frame : frame + pass + 1u) & 1u;
        glClearColor(0, odd ? 1 : 0, odd ? 0 : 1, 1);
        glClear(0x4000); /* GL_COLOR_BUFFER_BIT */
        glShadeModel(0x1d00); /* GL_FLAT */
        glColor3f(odd ? 0 : 1, 0, odd ? 1 : 0);
        glBegin(4); /* GL_TRIANGLES */
        glVertex2f(-0.75f, -0.75f); glVertex2f(0.75f, -0.75f); glVertex2f(0, 0.75f);
        glEnd();
        CHECK(!glGetError());
        int swapped = cm_swap(context);
        if (swapped) fprintf(stderr, "live Mesa: cm_swap %d (PRESENT %u, result %d, buffers queried %u, fallback %u, "
                             "imports %u)\n", swapped, b.presents, b.present_result, b.buffer_queries, b.fallback, b.imports);
        CHECK(!swapped && !glGetError());
        if (pass + 1 < frames) {
            CHECK(b.presents == pass + 1 && !b.present_result && (classic ? b.imports > 1 : b.imports == 1) && !b.buffer_queries);
            CHECK(!between(between_ctx));
        }
    }
    /* c21: the DRI2 back path presents once and never waits for its own
     * fence (the server's copy is ordered by the kernel). */
    const unsigned swap_waits = b.waits;
    /* c24: after the invalidation the stale back's PRESENT answers ESTALE,
     * one query, the new back's PRESENT succeeds (3 with the first frame). */
    const unsigned want_presents = frames + (buffers ? 1u : 0u);
    if (back_mode) CHECK(b.presents == want_presents && b.present_handle && (classic || !swap_waits) && !b.fallback &&
                         !b.present_result && b.buffer_queries == (buffers ? 1u : 0u));
    CHECK(cm_make_current(NULL));
    cm_destroy(context); /* drain the real winsys submission worker before releasing b */
    cm_platform_shutdown();
    CHECK(b.cs && (classic ? b.imports > 1 : b.imports == (buffers ? 2u : 1u)) &&
          (back_mode || b.waits) && !b.fallback && b.maps == b.unmaps);
    printf("live Mesa: frame %u (%s), real CS %u/import %u/wait %u (at swap %u), views %u/%u, PRESENT %u, CPU fallback %u, "
           "buffers queried %u\n", frame, buffers ? "DRI2 back, re-queried after ESTALE" : back_mode ? "DRI2 back" : "front",
           b.cs, b.imports, b.waits, swap_waits, b.maps, b.unmaps, b.presents, b.fallback, b.buffer_queries);
    CHECK(!pthread_mutex_destroy(&b.lock));
    CHECK(!dlclose(module));
    return 0;
#undef CHECK
}
