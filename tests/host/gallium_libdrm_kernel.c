/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the kernel half of the libdrm personality's
 * end-to-end host test (gallium_libdrm_test.c; built -m32 by
 * tests/host/test_linuxdrm.py, so user addresses are 32-bit as on CiukiOS).
 *
 * The shared Linux DRM layer with the ciukitest module bound, the render3d
 * DRM framework (V/drm/drm.c) with linuxdrm_ciuki_driver as the service's
 * DRM driver, and the system call's transport: the copy of
 * core/render3d_transport.c direct_control for CONTROL_REF (the
 * ciuki_drm_ioctl_ref read, the argument copied once into kernel memory,
 * drm_dispatch, drm_control_out's reply bytes copied back), the other DRM
 * kinds dispatched with their record as the display worker does. The
 * caller's memory is this process's (a 32-bit address is a pointer). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "tests/host/gallium_libdrm_test.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
_Static_assert(sizeof(void *) == 4, "the end-to-end tier runs with 32-bit user addresses (-m32)");

extern const struct linuxdrm_module ciuki_test_module;
extern unsigned ciuki_test_objects;
void ciuki_test_gpu_step(void);

/* ---- the layer's platform: fake clock, malloc, the polled test "GPU" ---- */
static uint64_t clock_ns = 1000000000ull;
static void *p_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void p_free(void *c, void *p) { (void)c; free(p); }
static linuxdrm_u64 p_now(void *c) { (void)c; return clock_ns; }
static void p_delay(void *c, unsigned us) { (void)c; clock_ns += us * 1000ull; }
static void p_step(void *c) { (void)c; clock_ns += 50000; ciuki_test_gpu_step(); }
static void p_log(void *c, const char *line)
{
    (void)c;
    if (getenv("LINUXDRM_TEST_VERBOSE") || strstr(line, "BUG") || strstr(line, "WARN")) printf("  [layer] %s\n", line);
}
static const struct linuxdrm_platform platform = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = p_log,
};

/* ---- the calling process's memory (ua_read/ua_write) --------------------- */
static int u_read(void *ctx, void *dst, uint32_t a, uint32_t n)
{
    (void)ctx;
    if (a < 0x10000u || (uint64_t)a + n > 0x100000000ull) return -EFAULT;   /* the null page range */
    memcpy(dst, (const void *)(uintptr_t)a, n);
    return 0;
}
static int u_write(void *ctx, uint32_t a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < 0x10000u || (uint64_t)a + n > 0x100000000ull) return -EFAULT;
    memcpy((void *)(uintptr_t)a, src, n);
    return 0;
}
static const struct drm_user_copy user = { NULL, u_read, u_write };

/* ---- the display owner: service, lease, layout ---------------------------- */
#define PID 10u
static struct render3d_service *service;
static struct linuxdrm_device *device;
/* fx-d3d89 round 4: the screen at the depth the client opens with (drm.c refuses another drawable depth at OPEN). */
static struct fb_device fb = { .width = 1024, .height = 768, .bpp = 32, .generation = 7 };
static uint32_t layout_driver, layout_heap;
static unsigned controls;

static void *allocate(void *x, size_t n) { (void)x; return calloc(1, n); }
static void deallocate(void *x, void *p) { (void)x; free(p); }
static bool qualified(void *x, uint32_t g) { (void)x; return g == service->generation; }
static const struct render3d_backend backend = { .drm = &linuxdrm_ciuki_driver, .qualified = qualified };

/* The owner's plan of a buffer-object lease (doc 7.2): the lease's size and
 * formats, no heap, texture heap, AGP heap or aperture. */
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *i)
{
    (void)ctx;
    *i = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = layout_driver, .generation = s->generation,
                                  .width = a->width, .height = a->height, .color_bits = 32, .depth_bits = 24,
                                  .heap_bytes = layout_heap };
    return 0;
}
static struct linuxdrm_ciuki_owner owner;

void kernel_up(void)
{
    CHECK(!linuxdrm_init(&platform));
    struct linuxdrm_owner o = { .size = sizeof(o), .name = "0000:01:00.0", .vendor = 0x15ad, .device = 0x0405 };
    CHECK(!linuxdrm_bind(&ciuki_test_module, &o, &device));
    service = calloc(1, sizeof(*service));
    CHECK(service);
    service->backend = &backend; service->generation = 7; service->admission = true;
    service->host = (struct render3d_host){ .alloc = allocate, .free = deallocate };
    owner = (struct linuxdrm_ciuki_owner){ .service = service, .device = device, .layout = layout };
    CHECK(!linuxdrm_ciuki_register(&owner));
}

void kernel_layout(uint32_t driver, uint32_t heap_bytes) { layout_driver = driver; layout_heap = heap_bytes; }

unsigned kernel_files_open(void)
{
    struct linuxdrm_stats st;
    linuxdrm_get_stats(device, &st);
    return st.files_open;
}
unsigned kernel_objects(void) { return ciuki_test_objects; }
unsigned kernel_controls(void) { return controls; }
int kernel_client_open(void) { return service->drm != NULL; }
/* fx-drmrender: the device's open render clients (drm.c client table). */
unsigned kernel_render_clients(void) { return drm_render_count(service); }

/* The display revokes the lease: the generation moves on (fbdev mode
 * change), so every later request of the old lease is refused. */
void kernel_revoke(void) { service->generation++; fb.generation = service->generation; }
static bool gone(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return false; }
/* The display worker's reap of a client whose lease is gone. */
void kernel_reap(void) { drm_reap(service, gone); }

/* The W32_RENDER3D system call (CIUKI_R3D_DRM) as the transport runs it. */
int kernel_transport(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (a->kind == CIUKI_DRM_CONTROL_REF) {
        struct drm_control_ref r = { .user = &user, .record_bytes = a->bytes };
        if (a->bytes != sizeof(r.ioctl) || !data) return -EINVAL;
        memcpy(&r.ioctl, data, sizeof(r.ioctl));
        uint32_t kbytes = r.ioctl.argument_bytes, at = r.ioctl.argument_address;
        if (kbytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX) return -EINVAL;
        if (kbytes && (!at || (uint64_t)at + kbytes > UINT32_MAX)) return -EFAULT;
        unsigned char *k = NULL;
        if (kbytes) {
            k = malloc(kbytes);
            CHECK(k);
            if (u_read(NULL, k, at, kbytes)) { free(k); return -EFAULT; }
        }
        r.argument = k;
        r.argument_bytes = kbytes;
        controls++;
        int e = drm_dispatch(service, PID, a, &r, a->bytes, &fb, true);
        uint32_t out = drm_control_out(service, a->resource, k, kbytes);
        if (out && u_write(NULL, at, k, out)) e = -EFAULT;
        free(k);
        return e;
    }
    /* fx-drmrender: a render client's OPEN, CLOSE and requests go to
     * drm_dispatch, as the transport's direct control and poll job do
     * (render3d_transport.c, the render token's liveness instead of a lease). */
    if (a->token == CIUKI_DRM_RENDER_TOKEN) return drm_dispatch(service, PID, a, data, a->bytes, &fb, true);
    /* fx-gpuhist round 24: the client is a full-screen lease's (production: display_present_drm_control's
     * drm_dispatch_lease); drm_dispatch's OPEN is a window drawable's (drm.c window_open). */
    if (a->kind == CIUKI_DRM_OPEN) return drm_dispatch_lease(service, PID, a, data, a->bytes, &fb);
    return drm_dispatch(service, PID, a, data, a->bytes, &fb, a->kind != CIUKI_DRM_QUERY);
}

void kernel_down(void)
{
    CHECK(!service->drm && !drm_render_count(service) && kernel_files_open() == 0);
    linuxdrm_ciuki_unregister(&owner);
    struct linuxdrm_stats st;
    linuxdrm_get_stats(device, &st);
    CHECK(st.bugs == 0 && st.hangs == 0 && st.quarantined == 0);
    CHECK(!linuxdrm_unbind(device));
    device = NULL;
    free(service);
    service = NULL;
}
