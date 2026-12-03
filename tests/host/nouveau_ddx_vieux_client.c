/* SPDX-License-Identifier: MIT
 * Complete original nouveau DDX/server/private libdrm on the v3.3 device.
 * Localized before linking beside the original DRM personality. */
#include "xddx_objects.h"
#include "xddx_accel.h"
#include "xddx_dri.h"
#include "dri2.h"
#include <xf86drm.h>
#include <nouveau_drm.h>
#include "nouveau_port.h"
#include "../../src/kernel/drivers/video/nv2d/ddx_vieux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "v3.3 DDX line %u: %s fault=%s\n", __LINE__, #c, port ? nouveau_ddx_fault(port) : "closed"); return -1; } } while (0)
static int map(void *ctx, enum xddx_map_kind k, uint64_t phys, uint32_t bytes, void **out)
{ (void)ctx; (void)k; (void)phys; (void)bytes; *out = NULL; return -95; }
static void unmap(void *ctx, enum xddx_map_kind k, void *p, uint32_t bytes)
{ (void)ctx; (void)k; (void)p; (void)bytes; }
static uint32_t read_reg(void *ctx, uint32_t at, unsigned width)
{ (void)ctx; (void)at; (void)width; return ~0u; }
static void write_reg(void *ctx, uint32_t at, unsigned width, uint32_t value)
{ (void)ctx; (void)at; (void)width; (void)value; abort(); }
static uint8_t in(void *ctx, uint16_t at) { (void)ctx; (void)at; abort(); }
static void out(void *ctx, uint16_t at, uint8_t value) { (void)ctx; (void)at; (void)value; abort(); }
static void delay(void *ctx, unsigned us) { (void)ctx; (void)us; }
static uint64_t now(void *ctx) { (void)ctx; static uint64_t t; return ++t; }
static void *allocate(void *ctx, size_t bytes) { (void)ctx; return calloc(1, bytes); }
static void release(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; free(p); }
static void log_message(void *ctx, const char *format, va_list args) { (void)ctx; vfprintf(stderr, format, args); }
static int quiesce(void *ctx) { return nv_mesa_idle(ctx); }
int nouveau_ddx_vieux_model_run(struct nv_mesa *nv, uint16_t device)
{
    struct xddx *port = NULL;
    struct nv2d_vieux_drm drm = {.device = nv, .busid = "pci:0000:01:00.0"};
    struct xddx_pci pci = {.vendor = 0x10de, .device = device, .bus = 1, .primary = true};
    struct xddx_services services = {.ctx = nv, .map = map, .unmap = unmap, .reg_read = read_reg,
        .reg_write = write_reg, .port_in = in, .port_out = out, .delay_us = delay, .now_us = now,
        .alloc = allocate, .free = release, .log = log_message, .gpu_quiesce = quiesce,
        .drm = &nv2d_vieux_drm_ops, .drm_ctx = &drm};
    struct xddx_layout layout = {.bpp = 32, .depth = 24, .pitch_pixels = 640};
    struct xddx_mode mode = {.width = 640, .height = 480, .refresh = 60};
    struct nouveau_ddx_surface front;
    int ret = nouveau_ddx_start(&pci, &services, &layout, &mode, &port, &front);
    if (ret) fprintf(stderr, "DDX start=%d native-failed=%u files=%u maps=%u\n", ret, drm.failed, drm.references, drm.mappings);
    CHECK(!ret && !drm.failed);
    CHECK(front.pixels && front.pitch >= 640 * 4 && front.bytes >= front.pitch * 480);
    CHECK(!nouveau_ddx_fill(port, 3, 5, 32, 16, 0x123456) && !drm.failed);
    uint32_t pixel = 0;
    memcpy(&pixel, (char *)front.pixels + 6 * front.pitch + 4 * 4, 4);
    CHECK((pixel & 0xffffff) == 0x123456);
    CHECK(!nouveau_ddx_copy(port, 3, 5, 41, 25, 32, 16) && !drm.failed);
    memcpy(&pixel, (char *)front.pixels + 26 * front.pitch + 42 * 4, 4);
    CHECK((pixel & 0xffffff) == 0x123456);
    PixmapPtr screen = &port->current->screen.pixmap;
    PixmapPtr pix = screen->drawable.pScreen->CreatePixmap(screen->drawable.pScreen, 32, 16, 24, 0);
    CHECK(pix);
    ClientRec client = {.index = 1};
    CHECK(!xddx_dri2_create(&pix->drawable, &client));
    unsigned attachments[] = {DRI2BufferFrontLeft, DRI2BufferBackLeft}, formats[] = {24, 24};
    DRI2BufferPtr buffers[2];
    CHECK(!xddx_dri2_buffers(&pix->drawable, &client, attachments, formats, 2, buffers));
    CHECK(buffers[0]->name && buffers[1]->name && buffers[0]->name != buffers[1]->name);
    struct nv_mesa_display_file *primary = NULL;
    CHECK(!nv_mesa_display_open(nv, 0, &primary));
    struct drm_auth auth = {0};
    CHECK(!nv_mesa_display_ioctl(primary, DRM_IOCTL_GET_MAGIC, &auth, sizeof(auth)));
    CHECK(!drmAuthMagic(DRIMasterFD(port->current->scrn), auth.magic));
    struct drm_gem_open imported = {.name = buffers[1]->name};
    CHECK(!nv_mesa_display_ioctl(primary, DRM_IOCTL_GEM_OPEN, &imported, sizeof(imported)));
    CHECK(imported.handle && imported.size >= 32 * 16 * 4);
    struct drm_nouveau_gem_info info = {.handle = imported.handle};
    CHECK(!nv_mesa_display_ioctl(primary, DRM_IOWR(DRM_COMMAND_BASE + DRM_NOUVEAU_GEM_INFO,
                                    struct drm_nouveau_gem_info), &info, sizeof(info)));
    void *back = NULL;
    struct nv_mesa_display_map *view = NULL;
    CHECK(!nv_mesa_display_map(primary, info.map_handle, info.size, &back, &view));
    for (unsigned y = 0; y < 16; y++) for (unsigned x = 0; x < 32; x++) {
        uint32_t color = 0x654321;
        memcpy((char *)back + y * buffers[1]->pitch + x * 4, &color, 4);
    }
    CHECK(!nv_mesa_display_unmap(view));
    CHECK(!nv_mesa_display_close(primary));
    CARD64 target = 0;
    CHECK(!xddx_dri2_swap(&pix->drawable, &client, 0, 1, &target, 0, 0, NULL, NULL));
    CHECK(!xddx_dri2_busy(pix->drawable.pScreen) && !drm.failed);
    void *saved;
    CHECK(!xddx_exa_prepare_cpu(pix, EXA_PREPARE_SRC, &saved));
    memcpy(&pixel, (char *)pix->devPrivate.ptr + pix->devKind + 4, 4);
    xddx_exa_finish_cpu(pix, EXA_PREPARE_SRC, saved);
    CHECK((pixel & 0xffffff) == 0x654321);
    CHECK(!xddx_dri2_destroy(&pix->drawable, &client));
    CHECK(screen->drawable.pScreen->DestroyPixmap(pix));
    CHECK(!nouveau_ddx_leave(port));
    CHECK(!nouveau_ddx_enter(port, &layout, &mode));
    CHECK(!nouveau_ddx_fill(port, 1, 1, 8, 8, 0x778899) && !drm.failed);
    CHECK(!nouveau_ddx_destroy(port));
    CHECK(!drm.references && !drm.mappings && !drm.file && !drm.failed);
    puts("original nouveau 1.0.1 DDX on v3.3: KMS, EXA solid/copy, authenticated DRI2 name import/swap, VT and clean teardown PASS");
    return 0;
}
