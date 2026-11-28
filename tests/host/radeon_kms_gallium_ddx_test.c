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
        /* A refused import must never pass via the legacy CPU fallback. */
        b->fallback++;
        error = -EOPNOTSUPP;
    } else {
        error = radeon_kms_ddx_ioctl(b->fd, request, data);
        if (!error && request == DRM_IOCTL_RADEON_CS) b->cs++;
        if (!error && request == DRM_IOCTL_GEM_OPEN) b->imports++;
        if (!error && request == DRM_IOCTL_RADEON_GEM_WAIT_IDLE) b->waits++;
    }
    pthread_mutex_unlock(&b->lock);
    return error;
}

int rk_gallium_render_back(int fd, unsigned name, unsigned pitch, unsigned width,
                           unsigned height, unsigned frame)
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
    struct bridge b = {.lock = PTHREAD_MUTEX_INITIALIZER, .fd = fd};
    struct cm_display display = {.driver = CG_FAMILY_R300, .width = width, .height = height,
        .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .front = name, .color_pitch = pitch,
        .opaque = &b, .ioctl = transport};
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
    glClearColor(0, frame ? 1 : 0, frame ? 0 : 1, 1);
    glClear(0x4000); /* GL_COLOR_BUFFER_BIT */
    glShadeModel(0x1d00); /* GL_FLAT */
    glColor3f(frame ? 0 : 1, 0, frame ? 1 : 0);
    glBegin(4); /* GL_TRIANGLES */
    glVertex2f(-0.75f, -0.75f); glVertex2f(0.75f, -0.75f); glVertex2f(0, 0.75f);
    glEnd();
    CHECK(!glGetError());
    CHECK(!cm_swap(context) && !glGetError());
    CHECK(cm_make_current(NULL));
    cm_destroy(context); /* drain the real winsys submission worker before releasing b */
    cm_platform_shutdown();
    CHECK(b.cs && b.imports == 1 && b.waits && !b.fallback && b.maps == b.unmaps);
    printf("live Gallium: frame %u, real CS %u/import %u/wait %u, views %u/%u, CPU fallback %u\n",
           frame, b.cs, b.imports, b.waits, b.maps, b.unmaps, b.fallback);
    CHECK(!pthread_mutex_destroy(&b.lock));
    CHECK(!dlclose(module));
    return 0;
#undef CHECK
}
