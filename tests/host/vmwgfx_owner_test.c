/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the SVGA II 3D owner on the complete stack
 * (src/kernel/drivers/video/vmwaresvga/vmwgfx_owner.c) behind the real
 * render3d DRM framework (V/drm/drm.c, render3d.c) and the real adapter
 * (linuxdrm/adapter.c), with the vmwgfx seam and the layer's file calls
 * faked at their boundary (tests/host/test_vmwgfx_port.py runs the real
 * module): the stock-QEMU refusal changes nothing; QUERY plans a
 * buffer-object layout without binding anything; the first OPEN lends the
 * FIFO, binds the module and opens a layer file on it; PRESENT reaches
 * vmw_port_present at the lease's origin; CLOSE unbinds and gives the FIFO
 * back; a refused create gives the device back and closes the admission; a
 * module lost at create, present or destroy keeps the device and
 * quarantines the 2D owner; the 2D owner's stop closes everything first.
 * fx-gpuplat round 5: the owner carries the kernel's client-mapping hooks
 * (MAP/UNMAP of a TT object through the adapter) and the adapter refuses
 * a PRESENT record of an impossible shape before the owner sees it. */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/linuxdrm/kernel.h"
#include "src/kernel/drivers/video/vmwaresvga/vmwgfx_owner.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the layer's seam, faked ---- */
static struct { int dummy; } layer_device;
static struct { int dummy; } layer_files[4];
static unsigned opens, closes, ioctls, kernel_inits;
static int kernel_init_error;
static unsigned layer_retained;
unsigned linuxdrm_layer_references(uint32_t lo, uint32_t hi)
{ CHECK(lo < hi); return layer_retained; }
int linuxdrm_kernel_init(void) { kernel_inits++; return kernel_init_error; }
int linuxdrm_open(struct linuxdrm_device *d, uint32_t pid, int render, struct linuxdrm_file **out)
{
    (void)pid;
    CHECK(d == (struct linuxdrm_device *)&layer_device && render == 1);
    *out = (struct linuxdrm_file *)&layer_files[opens % 4];
    opens++;
    return 0;
}
int linuxdrm_close(struct linuxdrm_file *f) { CHECK(f); closes++; return 0; }
int linuxdrm_device_held(const struct linuxdrm_device *d)
{ CHECK(d == (const struct linuxdrm_device *)&layer_device); return 0; }
int linuxdrm_ioctl(struct linuxdrm_file *f, uint32_t cmd, void *argument, uint32_t bytes, linuxdrm_u64 address,
                   const struct linuxdrm_user *user)
{
    (void)f; (void)cmd; (void)argument; (void)bytes; (void)address; (void)user;
    ioctls++;
    return -ENOTTY;
}
uint32_t linuxdrm_ioctl_out(const struct linuxdrm_device *d, uint32_t cmd, uint32_t bytes)
{ (void)d; (void)cmd; (void)bytes; return 0; }
struct linuxdrm_device *linuxdrm_bound(void) { return (struct linuxdrm_device *)&layer_device; }
int linuxdrm_poll(struct linuxdrm_device *d) { (void)d; return 0; }
/* fx-gpunv: adapter.c's CIUKI_DRM_WAIT_VBLANK seam; this owner test never
 * drives a vblank wait, so a call is a fixture failure. */
int linuxdrm_wait_vblank(struct linuxdrm_file *f, struct linuxdrm_vblank *w, int restart)
{ (void)f; (void)w; (void)restart; CHECK(!"unexpected vblank wait"); return -EINVAL; }
/* fx-gpuplat round 5: the layer's mapping seam (adapter.c's MAP/UNMAP) and
 * the kernel's client-mapping hooks (kernel.c), faked: a two-page TT
 * object at mmap offset 0x10000 of the client's file. */
static struct { int dummy; } layer_mapping;
static unsigned maps_live, map_clients, unmap_clients;
static struct linuxdrm_ciuki_map *client_map;
int linuxdrm_map(struct linuxdrm_file *f, linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                 struct linuxdrm_mapping **out, const void **space)
{
    CHECK(f == (struct linuxdrm_file *)&layer_files[0] && writable);
    if (offset != 0x10000u || bytes > 2 * 4096u) return -EINVAL;
    maps_live++;
    *out = (struct linuxdrm_mapping *)&layer_mapping;
    *space = &layer_device;
    return 0;
}
uint32_t linuxdrm_map_size(const struct linuxdrm_mapping *m) { CHECK(m == (void *)&layer_mapping); return 2; }
int linuxdrm_map_pages(struct linuxdrm_mapping *m, uint32_t first, uint32_t count, struct linuxdrm_map_page *pg)
{
    CHECK(m == (void *)&layer_mapping && first + count <= 2);
    for (uint32_t i = 0; i < count; i++)
        pg[i] = (struct linuxdrm_map_page){ .frame = 0x2000000u + (first + i) * 4096u, .caching = 1, .ram = 1 };
    return 0;
}
int linuxdrm_unmap(struct linuxdrm_mapping *m) { CHECK(m == (void *)&layer_mapping && maps_live); maps_live--; return 0; }
/* fx-gpuhist round 26 (lead decision 2): the CPU view of the frame objects (the converted copy reads them once), one
 * event counter orders the wait (vmw_port_frame_prep), the view and the device's update. */
static unsigned events, prep_event, view_event, update_event, views_open, preps, updates;
static uint16_t frame_pixels[640 * 480];
int linuxdrm_bo_vmap(struct linuxdrm_file *f, uint32_t handle, struct linuxdrm_bo_view *v)
{
    CHECK(f && v && handle == 11 && !views_open);
    *v = (struct linuxdrm_bo_view){ .pixels = frame_pixels, .bytes = sizeof(frame_pixels), .iomem = 1 };
    views_open++; view_event = ++events;
    return 0;
}
int linuxdrm_bo_vmap_object(struct linuxdrm_file *f, struct drm_gem_object *o, struct linuxdrm_bo_view *v)
{
    CHECK(f && o && v && !views_open);
    *v = (struct linuxdrm_bo_view){ .pixels = frame_pixels, .bytes = sizeof(frame_pixels), .iomem = 1 };
    views_open++; view_event = ++events;
    return 0;
}
int linuxdrm_bo_vunmap(struct linuxdrm_file *f, struct linuxdrm_bo_view *v)
{ CHECK(f && v && v->pixels == frame_pixels && views_open == 1); views_open--; return 0; }
/* fx-gpuhist round 25 (lead decision 2): the adapter holds the window's
 * frame object (linuxdrm_bo_hold at the record, linuxdrm_bo_put on the next
 * record or the close); two fake objects with their reference counts. */
static struct fake_bo { uint32_t handle; int refs; } fake_bos[2] = { { 11, 0 }, { 12, 0 } };
static unsigned bo_holds, bo_puts;
int linuxdrm_bo_hold(struct linuxdrm_file *f, uint32_t handle, struct drm_gem_object **out)
{
    CHECK(f && out);
    *out = NULL;
    for (unsigned i = 0; i < 2; i++)
        if (fake_bos[i].handle == handle) {
            fake_bos[i].refs++; bo_holds++;
            *out = (struct drm_gem_object *)&fake_bos[i];
            return 0;
        }
    return -ENOENT;
}
void linuxdrm_bo_put(struct linuxdrm_file *f, struct drm_gem_object *o)
{
    struct fake_bo *b = (struct fake_bo *)o;
    CHECK(f && (b == &fake_bos[0] || b == &fake_bos[1]) && b->refs > 0);
    b->refs--; bo_puts++;
}
linuxdrm_u64 linuxdrm_bo_size(const struct drm_gem_object *o) { CHECK(o); return 4u << 20; }
static int map_client(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address,
                      void **cookie)
{
    (void)ctx;
    CHECK(pages == 2 && prot == (PROT_READ | PROT_WRITE));
    CHECK(linuxdrm_ciuki_map_frame(m, 1) == (0x2001000u | 1u | LINUXDRM_CIUKI_FRAME_VALID));
    map_clients++;
    client_map = m;
    *address = 0x40000000u;
    *cookie = &client_map;
    return 0;
}
static void revoke_client(void *ctx, void *cookie, uint32_t first, uint32_t count)
{ (void)ctx; CHECK(cookie == &client_map && first + count <= 2); }
static int unmap_client(void *ctx, void *cookie)
{
    (void)ctx;
    CHECK(cookie == &client_map);
    unmap_clients++;
    linuxdrm_ciuki_map_released(client_map);
    client_map = NULL;
    return 0;
}
static unsigned owner_hooks;
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o)
{
    owner_hooks++;
    o->map_client = map_client;
    o->revoke_client = revoke_client;
    o->unmap_client = unmap_client;
}

/* ---- the vmwgfx seam, faked ---- */
static struct { int dummy; } port_object;
static unsigned creates, destroys, presents;
static int create_error, destroy_error, present_error;
static struct vmw_port_config created_cfg;
static struct vmw_port_present last_present;
static struct linuxdrm_file *present_file;
static bool lent;
int vmw_port_create(const struct vmw_port_io *io, const struct vmw_port_config *cfg, struct vmw_port **out)
{
    CHECK(lent && kernel_inits && io->port_read && io->port_write && cfg->vram && cfg->pci_device == 0x0405);
    creates++;
    created_cfg = *cfg;
    *out = NULL;
    if (create_error) return create_error;
    *out = (struct vmw_port *)&port_object;
    return 0;
}
int vmw_port_destroy(struct vmw_port *p)
{
    CHECK(p == (struct vmw_port *)&port_object && lent);
    destroys++;
    return destroy_error;
}
struct linuxdrm_device *vmw_port_device(const struct vmw_port *p)
{ return p == (const struct vmw_port *)&port_object ? (struct linuxdrm_device *)&layer_device : NULL; }
int vmw_port_present(struct linuxdrm_file *f, const struct vmw_port_present *pr)
{
    presents++;
    present_file = f;
    last_present = *pr;
    return present_error;
}
/* fx-gpuhist round 24: the window present's seam. */
static unsigned rect_presents, rect_count;
static int rect_error;
static struct vmw_port_present rect_plane;
static struct vmw_port_rect rects_seen[VMW_PORT_PRESENT_RECTS];
static struct drm_gem_object *rect_frame;
int vmw_port_present_rects(struct linuxdrm_file *f, struct drm_gem_object *frame, const struct vmw_port_present *plane,
                           const struct vmw_port_rect *rects, unsigned count)
{
    CHECK(f && frame && count && count <= VMW_PORT_PRESENT_RECTS);
    rect_presents++;
    rect_frame = frame;
    rect_plane = *plane; rect_count = count;
    memcpy(rects_seen, rects, count * sizeof(*rects));
    return rect_error;
}
/* fx-gpuhist round 26: the wait for the frame's GPU work, and the device told of the CPU's writes to screen 0. */
static int prep_error;
static struct vmw_port_rect updates_seen[VMW_PORT_PRESENT_RECTS];
static unsigned update_count;
int vmw_port_frame_prep(struct linuxdrm_file *f, struct drm_gem_object *frame, const struct vmw_port_present *plane)
{
    (void)frame;   /* NULL: the record's handle (a lease's PRESENT) */
    CHECK(f && plane && plane->cpp == 2);
    preps++; prep_event = ++events;
    return prep_error;
}
int vmw_port_update(struct vmw_port *p, const struct vmw_port_rect *rects, unsigned count)
{
    CHECK(p == (struct vmw_port *)&port_object && count && count <= VMW_PORT_PRESENT_RECTS);
    updates++; update_event = ++events; update_count = count;
    memcpy(updates_seen, rects, count * sizeof(*rects));
    return 0;
}
static char last_log[256];
void klog(const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof(last_log), fmt, ap); va_end(ap); }

/* ---- the 2D owner (driver.c) ---- */
static unsigned begins, ends, losts;
static int begin_error, end_error;
static const char *lost_why;
static unsigned char vram[4096];
static int begin(void *ctx, struct vmw_port_config *cfg)
{
    CHECK(!ctx && !lent && !cfg->vram);
    begins++;
    if (begin_error) return begin_error;
    lent = true;
    cfg->vram = vram;
    return 0;
}
static int end(void *ctx)
{
    CHECK(!ctx && lent);
    ends++;
    lent = false;
    return end_error;
}
static void lost(void *ctx, const char *why) { (void)ctx; losts++; lost_why = why; }
static uint32_t port_read(void *ctx, uint32_t port) { (void)ctx; (void)port; return 0; }
static void port_write(void *ctx, uint32_t port, uint32_t v) { (void)ctx; (void)port; (void)v; }
static struct vmsvga_gallium_host host(uint32_t generation)
{
    return (struct vmsvga_gallium_host){ .begin = begin, .end = end, .lost = lost,
        .io = { .port_read = port_read, .port_write = port_write },
        .cfg = { .pci_device = 0x0405, .io_base = 0x4560, .vram_base = 0xe0000000u, .vram_bytes = 16u << 20,
                 .fifo_base = 0xe8000000u, .fifo_bytes = 2u << 20, .scanout_in_vram = true, .scanout_bytes = 3u << 20 },
        .generation = generation, .width = 1024, .height = 768, .bpp = 32 };
}

/* ---- the render3d service and the DRM wire ---- */
static void *allocate(void *x, size_t n) { (void)x; return calloc(1, n); }
static void deallocate(void *x, void *p) { (void)x; free(p); }
static uint64_t now_us(void *x) { (void)x; return 1; }
static const struct render3d_host r3d_host = { .alloc = allocate, .free = deallocate, .now_us = now_us };
static int u_read(void *ctx, void *dst, uint32_t a, uint32_t n) { (void)ctx; memcpy(dst, (void *)(uintptr_t)a, n); return 0; }
static int u_write(void *ctx, uint32_t a, const void *src, uint32_t n) { (void)ctx; (void)a; (void)src; (void)n; return 0; }
static struct fb_device fb = { .width = 1024, .height = 768, .bpp = 32, .generation = 9 };
static struct ciuki_w32_render3d_args args(uint32_t kind, uint32_t width, uint32_t height)
{
    return (struct ciuki_w32_render3d_args){ .action = CIUKI_R3D_DRM, .kind = kind, .token = 4, .generation = 9,
                                             .width = width, .height = height, .format = 32, .levels = 24,
                                             .bytes = sizeof(struct ciuki_drm_info) };
}
static int open_client(struct render3d_service *s, uint32_t width, uint32_t height, struct ciuki_drm_info *info)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_OPEN, width, height);
    /* fx-gpuhist round 24: a full-screen lease's OPEN (display_present_drm_control). */
    return drm_dispatch_lease(s, 10, &a, info, sizeof(*info), &fb);
}
/* fx-gpuhist round 24: a window drawable's OPEN (core/display_drawable.c:
 * drm_dispatch outside the present lease, drm.c window_open). */
static int open_window(struct render3d_service *s, uint32_t width, uint32_t height, struct ciuki_drm_info *info)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_OPEN, width, height);
    return drm_dispatch(s, 10, &a, info, sizeof(*info), &fb, true);
}
static int present_window(struct render3d_service *s, uint32_t plane, const struct fb_device *screen,
                          const struct render3d_window *w)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_PRESENT_WINDOW, 0, 0);
    a.resource = plane; a.bytes = 0; a.context = s->next_handle;
    return drm_present_window(s, 10, &a, screen, w);
}
static int close_client(struct render3d_service *s)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_CLOSE, 0, 0);
    a.bytes = 0;
    a.context = s->next_handle;   /* drm.c: the client's handle is ++next_handle */
    return drm_dispatch(s, 10, &a, NULL, 0, &fb, true);
}
/* The transport's CONTROL_REF of the PRESENT request (render3d_transport.c
 * direct_control): the argument copied once into the kernel. */
static int present(struct render3d_service *s, const struct ciuki_drm_present *p)
{
    static const struct drm_user_copy user = { NULL, u_read, u_write };
    unsigned char k[sizeof(*p)];
    memcpy(k, p, sizeof(k));
    struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref), .argument = k,
                                 .argument_bytes = sizeof(k) };
    r.ioctl.argument_address = (uint32_t)(uintptr_t)p; r.ioctl.argument_bytes = sizeof(k);
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_CONTROL_REF, 0, 0);
    a.resource = CIUKI_DRM_IOCTL_PRESENT; a.format = 0; a.bytes = sizeof(r.ioctl); a.context = s->next_handle;
    int e = drm_dispatch(s, 10, &a, &r, sizeof(r.ioctl), &fb, true);
    CHECK(drm_control_out(s, CIUKI_DRM_IOCTL_PRESENT, k, sizeof(k)) == 0);
    return e;
}
/* The transport's CONTROL_REF of a private request with a record that is
 * copied back (MAP is _IOWR). */
static int private_request(struct render3d_service *s, uint32_t request, void *record, uint32_t bytes)
{
    static const struct drm_user_copy user = { NULL, u_read, u_write };
    unsigned char k[64];
    CHECK(bytes <= sizeof(k));
    memcpy(k, record, bytes);
    struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref), .argument = k,
                                 .argument_bytes = bytes };
    r.ioctl.argument_address = (uint32_t)(uintptr_t)record; r.ioctl.argument_bytes = bytes;
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_CONTROL_REF, 0, 0);
    a.resource = request; a.format = 0; a.bytes = sizeof(r.ioctl); a.context = s->next_handle;
    int e = drm_dispatch(s, 10, &a, &r, sizeof(r.ioctl), &fb, true);
    uint32_t out = drm_control_out(s, request, k, bytes);
    if (out) memcpy(record, k, out);
    return e;
}
static struct vmsvga_gallium_stats stats(void) { struct vmsvga_gallium_stats s; vmsvga_gallium_get_stats(&s); return s; }

static void stock_qemu(void)
{
    /* vmw_port_preflight on QEMU's vmware-svga: no pitch lock, no SVGA3D. */
    struct vmw_port_caps caps = { .refusal = "no_pitchlock" };
    struct vmsvga_gallium_host h = host(9);
    vmsvga_gallium_configure(&h, -ENOSYS, &caps);
    CHECK(!vmsvga_gallium_selected() && !strcmp(stats().reason, "no_pitchlock"));
    struct render3d_service s;
    CHECK(vmsvga_gallium_backend()->attach(&s, &r3d_host, 9) == -ENODEV);
    CHECK(!begins && !creates && !kernel_inits && !vmsvga_gallium_stop());
    vmsvga_gallium_forget();
}

static struct render3d_service *attach_service(void)
{
    struct vmw_port_caps caps = { .pitchlock = true, .svga3d = true };
    struct vmsvga_gallium_host h = host(9);
    vmsvga_gallium_configure(&h, 0, &caps);
    CHECK(vmsvga_gallium_selected() && !vmsvga_gallium_live());
    struct render3d_service *s = calloc(1, sizeof(*s));
    CHECK(s && !vmsvga_gallium_backend()->attach(s, &r3d_host, 9));
    CHECK(s->backend == vmsvga_gallium_backend() && s->backend->drm == &linuxdrm_ciuki_driver && s->admission);
    CHECK(vmsvga_gallium_backend()->attach(s, &r3d_host, 9) == -EBUSY);
    return s;
}

static void lifecycle(void)
{
    struct render3d_service *s = attach_service();
    /* QUERY: a buffer-object layout (sdk/mesa/device.c bo_device_open), no bind. */
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 800, 600);
    CHECK(!drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false));
    CHECK(info.driver == VMSVGA_GALLIUM_FAMILY && info.chipset == 0x0405 && info.width == 800 && info.height == 600 &&
          info.color_bits == 32 && info.depth_bits == 24 && !info.heap_bytes && !info.texture_bytes &&
          !info.aperture_pitch && !begins && !creates);
    q.format = 16;
    CHECK(drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false) == -EOPNOTSUPP);
    /* OPEN: the reserve lends the FIFO and binds the module first. */
    CHECK(!open_client(s, 1024, 768, &info) && s->drm && info.width == 1024);
    CHECK(begins == 1 && creates == 1 && kernel_inits == 1 && opens == 1 && lent && vmsvga_gallium_live());
    CHECK(created_cfg.vram == vram && created_cfg.vram_bytes == 16u << 20 && created_cfg.scanout_bytes == 3u << 20);
    /* PRESENT: at the lease's origin, bounded by the lease. */
    struct ciuki_drm_present p = { .handle = 7, .offset = 0, .pitch = 4096, .width = 1024, .height = 768, .cpp = 4 };
    CHECK(!present(s, &p) && presents == 1 && present_file == (struct linuxdrm_file *)&layer_files[0]);
    CHECK(last_present.handle == 7 && last_present.pitch == 4096 && last_present.width == 1024 &&
          last_present.height == 768 && last_present.cpp == 4 && !last_present.dst_x && !last_present.dst_y);
    p.width = 1025;
    CHECK(present(s, &p) == -EINVAL && presents == 1);
    p.width = 1024;
    present_error = -EOPNOTSUPP;   /* no screen objects: the client keeps its CPU path */
    CHECK(present(s, &p) == -EOPNOTSUPP && !stats().lost);
    present_error = 0;
    /* A record of an impossible shape never reaches the owner (adapter). */
    p.cpp = 3;
    CHECK(present(s, &p) == -EINVAL && presents == 2);
    p.cpp = 4;
    CHECK(!ioctls);   /* PRESENT never reached drm_ioctl */
    /* fx-gpuplat round 5: the owner record carries the kernel's client
     * mapping hooks, so a client's MAP of a TT object reaches them through
     * the adapter, and its UNMAP gives everything back. */
    CHECK(owner_hooks == 1);
    struct ciuki_drm_map mp = { .offset = 0x10000u, .bytes = 2 * 4096u, .prot = PROT_READ | PROT_WRITE };
    CHECK(!private_request(s, CIUKI_DRM_IOCTL_MAP, &mp, sizeof(mp)) && mp.address == 0x40000000u);
    CHECK(map_clients == 1 && maps_live == 1 && client_map && !ioctls);
    struct ciuki_drm_unmap um = { .address = mp.address, .bytes = mp.bytes };
    CHECK(!private_request(s, CIUKI_DRM_IOCTL_UNMAP, &um, sizeof(um)) && unmap_clients == 1 && !maps_live && !client_map);
    mp.prot = PROT_READ | PROT_WRITE | PROT_EXEC;
    CHECK(private_request(s, CIUKI_DRM_IOCTL_MAP, &mp, sizeof(mp)) == -EACCES && map_clients == 1);
    /* A second OPEN while a client lives: drm.c's one client per service. */
    CHECK(open_client(s, 640, 480, &info) == -EBUSY && creates == 1);
    /* CLOSE: the client's file, then the module, then the FIFO back. */
    CHECK(!close_client(s) && !s->drm && closes == 1 && destroys == 1 && ends == 1 && !lent && !vmsvga_gallium_live());
    /* Every OPEN binds again (the DDX keeps the FIFO between clients). */
    CHECK(!open_client(s, 640, 480, &info) && creates == 2 && begins == 2 && lent);
    /* The 2D owner's stop: the service closed (client, module, FIFO). */
    CHECK(!vmsvga_gallium_stop() && !lent && destroys == 2 && ends == 2 && closes == 2);
    CHECK(!s->admission && stats().attaches == 1 && stats().creates == 2 && stats().destroys == 2);
    vmsvga_gallium_forget();
    CHECK(!vmsvga_gallium_selected());
    free(s);
}

static void refused_create(void)
{
    struct render3d_service *s = attach_service();
    struct ciuki_drm_info info;
    /* The DDX refuses to lend (a FIFO window in progress): transient, nothing bound. */
    begin_error = -EBUSY;
    unsigned c0 = creates;
    CHECK(open_client(s, 1024, 768, &info) == -EBUSY && creates == c0 && !lent && vmsvga_gallium_selected());
    begin_error = 0;
    /* The module refuses to load (-ENOMEM): the device goes back to the DDX,
     * and 3D is off for this start (QUERY refused by the framework). */
    create_error = -ENOMEM;
    unsigned e0 = ends;
    CHECK(open_client(s, 1024, 768, &info) == -ENOMEM && !s->drm && ends == e0 + 1 && !lent && !losts);
    CHECK(!vmsvga_gallium_selected() && !strcmp(stats().reason, "create_refused"));
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 800, 600);
    CHECK(drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false) == -EACCES);
    create_error = 0;
    CHECK(!vmsvga_gallium_stop() && !lent);
    vmsvga_gallium_forget();
    free(s);
}

static void lost_module(void)
{
    /* A BUG during the module's probe: the layer keeps the device, the FIFO
     * is not given back, the 2D owner is quarantined. */
    struct render3d_service *s = attach_service();
    struct ciuki_drm_info info;
    create_error = -EIO;
    unsigned e0 = ends;
    CHECK(open_client(s, 1024, 768, &info) == -EIO && ends == e0 && lent && losts == 1);
    CHECK(!strcmp(lost_why, "vmwgfx_probe_lost") && stats().lost && vmsvga_gallium_live() && s->quarantined);
    CHECK(vmsvga_gallium_stop() == -EIO);   /* the module keeps the device: the stop stays refused */
    /* Lost for the boot: a later start does not select the module again. */
    struct vmw_port_caps caps = { .pitchlock = true, .svga3d = true };
    struct vmsvga_gallium_host h = host(10);
    vmsvga_gallium_configure(&h, 0, &caps);
    CHECK(!vmsvga_gallium_selected());
    free(s);
}

/* A destroy the layer refuses (quarantined device): the module keeps the
 * device, nothing is reclaimed, the stop stays refused. */
static void lost_at_destroy(void)
{
    struct render3d_service *s = attach_service();
    struct ciuki_drm_info info;
    CHECK(!open_client(s, 1024, 768, &info) && lent);
    destroy_error = -EIO;
    unsigned e0 = ends;
    CHECK(!close_client(s) && !s->drm && closes == 1 && destroys == 1 && ends == e0 && lent && losts == 1);
    CHECK(!strcmp(lost_why, "vmwgfx_lost") && vmsvga_gallium_live() && s->quarantined);
    CHECK(vmsvga_gallium_stop() == -EIO);
    free(s);
}

/* A present that finds the device lost: the service is quarantined at once
 * (its client is refused), the stop's teardown still closes the client. */
static void lost_at_present(void)
{
    struct render3d_service *s = attach_service();
    struct ciuki_drm_info info;
    CHECK(!open_client(s, 1024, 768, &info) && lent);
    struct ciuki_drm_present p = { .handle = 7, .pitch = 4096, .width = 1024, .height = 768, .cpp = 4 };
    present_error = -EIO;
    CHECK(present(s, &p) == -EIO && losts == 1 && !strcmp(lost_why, "present_lost") && s->quarantined);
    CHECK(present(s, &p) == -EACCES && presents == 1);
    present_error = 0;
    CHECK(!vmsvga_gallium_stop() && closes == 1 && destroys == 1 && !lent && !vmsvga_gallium_live());
    free(s);
}

/* fx-gpuhist round 24 (lead decision 4): a window drawable's client. Its
 * PRESENT is recorded by the adapter (vmw_port_present not called); its
 * PRESENT_WINDOW reaches vmw_port_present_rects with the recorded object and
 * one rectangle per box of a window at 100,50 on the 1024x768 screen; a
 * screen of another depth or size is refused before the device; no box sends
 * nothing; a lost device at the window present quarantines as present. */
static void window(void)
{
    struct render3d_service *s = attach_service();
    struct ciuki_drm_info info;
    CHECK(!drm_window_open_refused(s));
    CHECK(!open_window(s, 640, 480, &info) && s->drm && info.width == 640 && lent);
    unsigned presents0 = presents;
    struct ciuki_drm_present p = { .handle = 11, .offset = 256, .pitch = 2560, .width = 640, .height = 480, .cpp = 4 };
    CHECK(!present(s, &p) && presents == presents0 && !rect_presents);
    struct render3d_window w = { .x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                 .box = { { 100, 50, 420, 530 }, { 420, 50, 740, 290 } } };
    CHECK(!present_window(s, CIUKI_DRM_FRONT, &fb, &w) && rect_presents == 1 && rect_count == 2);
    CHECK(rect_plane.handle == 11 && rect_plane.offset == 256 && rect_plane.pitch == 2560 && rect_plane.width == 640 &&
          rect_plane.height == 480 && rect_plane.cpp == 4);
    CHECK(rects_seen[0].src_x == 0 && rects_seen[0].src_y == 0 && rects_seen[0].dst_x == 100 && rects_seen[0].dst_y == 50 &&
          rects_seen[0].width == 320 && rects_seen[0].height == 480);
    CHECK(rects_seen[1].src_x == 320 && rects_seen[1].src_y == 0 && rects_seen[1].dst_x == 420 && rects_seen[1].dst_y == 50 &&
          rects_seen[1].width == 320 && rects_seen[1].height == 240);
    CHECK(!present_window(s, CIUKI_DRM_BACK, &fb, &w) && rect_presents == 2 && stats().window_presents == 2);
    /* Round 25: the record holds object 11 once and PRESENT_WINDOW passes
     * that object (vmw_port_present_rects copies from it, not from the
     * handle); a record of an unknown handle is refused (ENOENT) and keeps
     * it; the next record (object 12) drops 11's reference. */
    CHECK(rect_frame == (struct drm_gem_object *)&fake_bos[0] && fake_bos[0].refs == 1 && bo_holds == 1);
    struct ciuki_drm_present unknown = p;
    unknown.handle = 13;
    CHECK(present(s, &unknown) == -ENOENT && fake_bos[0].refs == 1 && bo_holds == 1);
    struct ciuki_drm_present next = p;
    next.handle = 12;
    CHECK(!present(s, &next) && !fake_bos[0].refs && fake_bos[1].refs == 1 && bo_puts == 1);
    CHECK(!present_window(s, CIUKI_DRM_FRONT, &fb, &w) && rect_presents == 3 && rect_plane.handle == 12 &&
          rect_frame == (struct drm_gem_object *)&fake_bos[1]);
    /* Another screen than the mode the owner set: refused, nothing sent. */
    struct fb_device other = fb;
    other.width = 800; other.height = 600;
    CHECK(present_window(s, CIUKI_DRM_FRONT, &other, &(struct render3d_window){ .x = 0, .y = 0, .count = 1,
          .box = { { 0, 0, 64, 64 } } }) == -EACCES && rect_presents == 3);
    /* No box: nothing sent, the device has nothing in flight. */
    struct render3d_window none = { .x = 100, .y = 50 };
    CHECK(!present_window(s, CIUKI_DRM_FRONT, &fb, &none) && rect_presents == 3);
    /* The device's refusal fails that request alone. */
    rect_error = -EINVAL;
    CHECK(present_window(s, CIUKI_DRM_FRONT, &fb, &w) == -EINVAL && !stats().lost && !s->quarantined);
    /* A lost device: the service is quarantined, as for present. */
    rect_error = -EIO;
    CHECK(present_window(s, CIUKI_DRM_FRONT, &fb, &w) == -EIO && stats().lost && s->quarantined &&
          !strcmp(lost_why, "present_lost"));
    rect_error = 0;
    CHECK(!vmsvga_gallium_stop() && !lent && !vmsvga_gallium_live());
    /* The client's close dropped the frame's reference exactly once. */
    CHECK(!fake_bos[0].refs && !fake_bos[1].refs && bo_holds == 2 && bo_puts == 2);
    free(s);
}

/* fx-gpuhist round 26 (lead decision 2): a 5:5:5 desktop (16 bpp, green size 5) and the SVGA family's R5G6B5 frames:
 * PRESENT_WINDOW converts inside the owner's copy. The object is made idle for the CPU first (vmw_port_frame_prep), its
 * view read once and drm_convert_copy writes the screen (the model of the mapped scanout), then SVGA_CMD_UPDATE for the
 * destination boxes (vmw_port_update); the device's BLIT_GMRFB_TO_SCREEN (vmw_port_present_rects) never runs. Every pixel of
 * the boxes is drm_pixel_0565_to_1555 of the frame, the rest keeps its bytes. A lease's PRESENT converts the same way when
 * the 2D owner lends its screen (host.screen). */
static uint16_t scan16[1024 * 768];
static struct fb_device screen16 = { .width = 1024, .height = 768, .bpp = 16, .pitch = 2048, .generation = 9,
                                     .red_size = 5, .green_size = 5, .blue_size = 5, .red_pos = 10, .green_pos = 5,
                                     .present = true, .size = 2048u * 768u };
static const struct fb_device *screen_hook(void *ctx) { (void)ctx; return &screen16; }
static void convert(void)
{
    screen16.mapped = (uint8_t *)scan16;
    for (unsigned i = 0; i < 640 * 480; i++) frame_pixels[i] = (uint16_t)(i * 40503u + (i >> 6));
    struct vmw_port_caps caps = { .pitchlock = true, .svga3d = true };
    struct vmsvga_gallium_host h = host(9);
    h.bpp = 16; h.screen = screen_hook;
    vmsvga_gallium_configure(&h, 0, &caps);
    struct render3d_service *s = calloc(1, sizeof(*s));
    CHECK(s && !vmsvga_gallium_backend()->attach(s, &r3d_host, 9));
    struct fb_device screen = screen16;
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_OPEN, 640, 480);
    a.format = 16;
    struct ciuki_drm_info info;
    /* fx-d3d89 round 4: the 16-bit client opens on the 16 bpp screen (drm.c refuses another depth at OPEN). */
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &screen, true) && s->drm);
    struct ciuki_drm_present p = { .handle = 11, .offset = 512, .pitch = 1280, .width = 600, .height = 470, .cpp = 2 };
    CHECK(!present(s, &p));
    struct render3d_window w = { .x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                 .box = { { 100, 50, 420, 330 }, { 420, 50, 600, 190 } } };
    for (unsigned i = 0; i < 1024 * 768; i++) scan16[i] = 0xd15cu;
    unsigned rects0 = rect_presents, preps0 = preps, updates0 = updates;
    CHECK(!present_window(s, CIUKI_DRM_FRONT, &screen, &w));
    CHECK(rect_presents == rects0 && preps == preps0 + 1 && updates == updates0 + 1 && !views_open);   /* the device's blit did not run */
    CHECK(prep_event < view_event && view_event < update_event);                                          /* wait, read, update */
    CHECK(update_count == 2 && updates_seen[0].dst_x == 100 && updates_seen[0].dst_y == 50 && updates_seen[0].width == 320 &&
          updates_seen[0].height == 280 && updates_seen[1].dst_x == 420 && updates_seen[1].width == 180);
    unsigned bad = 0;
    for (unsigned y = 0; y < 768; y++)
        for (unsigned x = 0; x < 1024; x++) {
            bool in1 = x >= 100 && x < 420 && y >= 50 && y < 330, in2 = x >= 420 && x < 600 && y >= 50 && y < 190;
            uint16_t want = 0xd15cu;
            if (in1 || in2) {
                uint16_t src;
                memcpy(&src, (const uint8_t *)frame_pixels + p.offset + (y - 50) * p.pitch + (x - 100) * 2u, 2);
                want = drm_pixel_0565_to_1555(src);
            }
            bad += scan16[y * 1024 + x] != want;
        }
    CHECK(!bad);
    /* a wait that fails is the request's answer and nothing is written; a lost device quarantines as the blit's */
    for (unsigned i = 0; i < 1024 * 768; i++) scan16[i] = 0xd15cu;
    prep_error = -EINVAL;
    updates0 = updates;
    CHECK(present_window(s, CIUKI_DRM_FRONT, &screen, &w) == -EINVAL && updates == updates0 && scan16[60 * 1024 + 110] == 0xd15cu);
    /* a 5:6:5 screen is the family's own layout: the device's blit runs, no conversion, no wait */
    prep_error = 0;
    {
        struct fb_device native = screen;
        native.green_size = 6; native.red_pos = 11;
        preps0 = preps; rects0 = rect_presents;
        CHECK(!present_window(s, CIUKI_DRM_FRONT, &native, &w) && preps == preps0 && rect_presents == rects0 + 1);
    }
    /* a lease's PRESENT (present_bo) with the 2D owner's screen converts from the screen's origin the same way */
    CHECK(!close_client(s) && !lent);
    {
        struct ciuki_w32_render3d_args la = args(CIUKI_DRM_OPEN, 640, 480);
        la.format = 16;
        CHECK(!drm_dispatch_lease(s, 10, &la, &info, sizeof(info), &screen));
        struct ciuki_drm_present lp = { .handle = 11, .offset = 0, .pitch = 1280, .width = 64, .height = 48, .cpp = 2 };
        for (unsigned i = 0; i < 1024 * 768; i++) scan16[i] = 0xd15cu;
        unsigned presents_before = presents;
        preps0 = preps; updates0 = updates;
        CHECK(!present(s, &lp) && presents == presents_before && preps == preps0 + 1 && updates == updates0 + 1);
        bad = 0;
        for (unsigned y = 0; y < 60; y++)
            for (unsigned x = 0; x < 80; x++) {
                uint16_t want = 0xd15cu;
                if (x < 64 && y < 48) want = drm_pixel_0565_to_1555(frame_pixels[y * 640 + x]);
                bad += scan16[y * 1024 + x] != want;
            }
        CHECK(!bad && updates_seen[0].dst_x == 0 && updates_seen[0].dst_y == 0 && updates_seen[0].width == 64);
        CHECK(!close_client(s));
        la.kind = CIUKI_DRM_OPEN;
        CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &screen, true));
        CHECK(!present(s, &p));
    }
    prep_error = -EIO;
    CHECK(present_window(s, CIUKI_DRM_FRONT, &screen, &w) == -EIO && stats().lost && s->quarantined);
    prep_error = 0;
    CHECK(!vmsvga_gallium_stop() && !lent);
    free(s);
    vmsvga_gallium_forget();
}

int main(int argc, char **argv)
{
    layer_retained = 3;
    CHECK(linuxdrm_references(0x1000, 0x1001) == 3);
    layer_retained = 0;
    if (argc > 1 && !strcmp(argv[1], "lost-destroy")) { lost_at_destroy(); printf("vmwgfx owner: lost at destroy PASS\n"); return 0; }
    if (argc > 1 && !strcmp(argv[1], "lost-present")) { lost_at_present(); printf("vmwgfx owner: lost at present PASS\n"); return 0; }
    /* fx-gpuhist round 24: tests/host/test_gpuhist_window_present.py builds
     * this program with -DWINDOW_PRESENT_RUNNER and runs it without
     * arguments: the window scenario alone. */
#ifdef WINDOW_PRESENT_RUNNER
    if (argc == 1) { static char mode[] = "window"; static char *args[] = { NULL, mode, NULL }; args[0] = argv[0]; argv = args; argc = 2; }
#endif
    if (argc > 1 && !strcmp(argv[1], "window")) {
        window();
        printf("vmwgfx owner: fx-gpuhist round 24 window present: the window client's PRESENT recorded, PRESENT_WINDOW "
               "FRONT/BACK as vmw_port_present_rects of the record, one rectangle per box of a window at 100,50 on "
               "1024x768; another screen refused, no box sends nothing, a device refusal fails the request alone, a lost "
               "device quarantines PASS\n");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "convert")) {
        convert();
        printf("vmwgfx owner: fx-gpuhist round 26 conversion: a 5:6:5 window frame on a 5:5:5 desktop idle-waited, read once, "
               "converted into the boxes (every pixel compared), the device told of the update, the blit not run; a failed wait "
               "writes nothing, a lost device quarantines; a 5:6:5 screen keeps the blit PASS\n");
        return 0;
    }
    stock_qemu();
    lifecycle();
    refused_create();
    lost_module();
    printf("vmwgfx owner: stock-QEMU refusal, QUERY without bind, OPEN binds around the DDX lend, PRESENT at the "
           "lease origin, MAP/UNMAP through the kernel's client-mapping hooks, CLOSE unbinds and reclaims, refused create gives the device back, lost module keeps it "
           "and quarantines the 2D owner PASS\n");
    return 0;
}
