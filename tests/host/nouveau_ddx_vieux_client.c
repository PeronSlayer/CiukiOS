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
#include "sdk/mesa/drivers/nouveau/wire.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "v3.3 DDX line %u: %s fault=%s\n", __LINE__, #c, port ? nouveau_ddx_fault(port) : "closed"); return -1; } } while (0)
#include "nouveau_ddx_rotation.h"
static int map(void *ctx, enum xddx_map_kind k, uint64_t phys, uint32_t bytes, void **out)
{ (void)ctx; (void)k; (void)phys; (void)bytes; *out = NULL; return -95; }
static void unmap(void *ctx, enum xddx_map_kind k, void *p, uint32_t bytes)
{ (void)ctx; (void)k; (void)p; (void)bytes; }
static uint32_t read_reg(void *ctx, uint32_t at, unsigned width)
{ (void)ctx; (void)at; (void)width; abort(); }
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
struct ddx_gl_fixture {
    struct nv2d_vieux_drm drm;
    struct xddx_pci pci;
    struct xddx_services services;
    struct xddx *port;
};
int nouveau_ddx_vieux_model_begin(struct nv_mesa *nv, uint16_t device, unsigned cpp, void **result)
{
    struct ddx_gl_fixture *f=calloc(1,sizeof(*f));
    if (!f) return -12;
    f->drm=(struct nv2d_vieux_drm){.device=nv,.busid="pci:0000:01:00.0"};
    f->pci=(struct xddx_pci){.vendor=0x10de,.device=device,.bus=1,.primary=true};
    f->services=(struct xddx_services){.ctx=nv,.map=map,.unmap=unmap,.reg_read=read_reg,
        .reg_write=write_reg,.port_in=in,.port_out=out,.delay_us=delay,.now_us=now,
        .alloc=allocate,.free=release,.log=log_message,.gpu_quiesce=quiesce,
        .drm=&nv2d_vieux_drm_ops,.drm_ctx=&f->drm};
    struct xddx_layout l={.bpp=cpp*8,.depth=cpp==4?24:16,.pitch_pixels=640};
    struct xddx_mode m={.width=640,.height=480,.refresh=60};
    struct nouveau_ddx_surface front;
    int ret=nouveau_ddx_start(&f->pci,&f->services,&l,&m,&f->port,&front);
    if (ret) { if (!f->port || !nouveau_ddx_destroy(f->port)) free(f);return ret; }
    *result=f;return 0;
}
int nouveau_ddx_vieux_model_end(void *ctx)
{
    struct ddx_gl_fixture *f=ctx;
    int ret=nouveau_ddx_destroy(f->port);
    if (!ret && (f->drm.references || f->drm.mappings || f->drm.file || f->drm.failed)) return -5;
    if (!ret) free(f);
    return ret;
}
int nouveau_ddx_vieux_model_run(struct nv_mesa *nv, uint16_t device,
                               uint32_t (*read_register)(void *,uint32_t),void *reg_ctx)
{
    struct xddx *port = NULL;
    struct nv2d_vieux_drm drm = {.device = nv, .busid = "pci:0000:01:00.0"};
    struct xddx_pci pci = {.vendor = 0x10de, .device = device, .bus = 1, .primary = true};
    struct xddx_services services = {.ctx = nv, .map = map, .unmap = unmap, .reg_read = read_reg,
        .reg_write = write_reg, .port_in = in, .port_out = out, .delay_us = delay, .now_us = now,
        .alloc = allocate, .free = release, .log = log_message, .gpu_quiesce = quiesce,
        .drm = &nv2d_vieux_drm_ops, .drm_ctx = &drm};
    struct xddx_layout layout = {.bpp = 32, .depth = 24, .pitch_pixels = 1024};
    struct xddx_mode mode = {.width = 1024, .height = 768, .refresh = 60};
    struct nouveau_ddx_surface front;
    int ret = nouveau_ddx_start(&pci, &services, &layout, &mode, &port, &front);
    if (ret) fprintf(stderr, "DDX start=%d native-failed=%u files=%u maps=%u\n", ret, drm.failed, drm.references, drm.mappings);
    CHECK(!ret && !drm.failed);
    CHECK(front.pixels && front.pitch >= 1024 * 4 && front.bytes >= front.pitch * 768);
    struct nv_mesa_scanout actual;
    CHECK(!nv_mesa_display_scanout(nv, &actual));
    CHECK(actual.width == front.width && actual.height == front.height && actual.pitch == front.pitch &&
        actual.cpp * 8 == front.bpp && actual.offset[0] == front.offset && !actual.pixels[0]);
    CHECK(nouveau_ddx_cursor_capable(port));
    uint8_t source[512]={1},mask[512]={3};
    CHECK(!nouveau_ddx_cursor_image(port,source,mask,0x123456,0xabcdef));
    CHECK(!nouveau_ddx_cursor_move(port,23,29) && !nouveau_ddx_cursor_show(port,true) && !drm.failed);
    CHECK(read_register(reg_ctx,0x680300)==0x001d0017 || read_register(reg_ctx,0x682300)==0x001d0017);
    uint32_t cursor0=read_register(reg_ctx,0x680300),cursor1=read_register(reg_ctx,0x682300);
    port->engine_timeouts++;
    CHECK(!nouveau_ddx_cursor_capable(port) && nouveau_ddx_cursor_move(port,99,77)==-5);
    CHECK(nouveau_ddx_cursor_image(port,source,mask,0,0)==-5 && nouveau_ddx_cursor_show(port,true)==-5);
    CHECK(read_register(reg_ctx,0x680300)==cursor0 && read_register(reg_ctx,0x682300)==cursor1);
    port->engine_timeouts--; /* synthetic entry guard, not a hardware recovery */
    CHECK(!nouveau_ddx_cursor_show(port,false));
    CHECK(!nouveau_rotation_test(port));
    CHECK(!nouveau_ddx_fill(port, 3, 5, 32, 16, 0x123456) && !drm.failed);
    uint32_t pixel = 0;
    memcpy(&pixel, (char *)front.pixels + 6 * front.pitch + 4 * 4, 4);
    CHECK((pixel & 0xffffff) == 0x123456);
    struct nv_mesa_config borrowed = {.width = 64, .height = 64, .cpp = 4, .zcpp = 4};
    CHECK(!nv_mesa_drawable_acquire(nv, &borrowed));
    CHECK(nv_mesa_display_cpu(nv,0) == -16);
    CHECK(nv_mesa_display_close(drm.file) == -16);
    CHECK(nv_mesa_display_ioctl(drm.file, DRM_IOCTL_DROP_MASTER, NULL, 0) == -16);
    struct drm_mode_crtc crtc = {.crtc_id=actual.crtc_id};
    CHECK(!nv_mesa_display_ioctl(drm.file, DRM_IOCTL_MODE_GETCRTC, &crtc, sizeof(crtc)));
    CHECK(crtc.fb_id);
    CHECK(nv_mesa_display_ioctl(drm.file, DRM_IOCTL_MODE_SETCRTC, &crtc, sizeof(crtc)) == -16);
    uint32_t fb_id=crtc.fb_id;
    CHECK(nv_mesa_display_ioctl(drm.file, DRM_IOCTL_MODE_RMFB, &fb_id, sizeof(fb_id)) == -16);
    struct drm_mode_crtc_page_flip flip = {.crtc_id=actual.crtc_id,.fb_id=fb_id};
    CHECK(nv_mesa_display_ioctl(drm.file, DRM_IOCTL_MODE_PAGE_FLIP, &flip, sizeof(flip)) == -16);
    struct drm_mode_set_plane plane = {0};
    CHECK(nv_mesa_display_ioctl(drm.file, DRM_IOCTL_MODE_SETPLANE, &plane, sizeof(plane)) == -16);
    CHECK(borrowed.scanout_pitch == front.pitch && !borrowed.scanout_offset);
    const uint32_t high[1][6]={{0,0,1,front.height-8,8,8}};
    CHECK(!nv_mesa_present_window(nv,0,high,1)); /* actual front extends beyond the low reservation */
    const uint32_t outside[1][6]={{0,0,1,front.height,8,8}};
    CHECK(nv_mesa_present_window(nv,0,outside,1) == -22);
    int32_t result = 0;
    CHECK(nv_mesa_control(nv, CM_NOUVEAU_ADMISSION, &result, sizeof(result)) == -22);
    CHECK(!nv_mesa_drawable_release(nv));
    for (unsigned cycle = 0; cycle < 3; cycle++) {
        CHECK(!nouveau_ddx_sync(port));
        CHECK(!nv_mesa_display_cpu(nv, 0));
        CHECK(nv_mesa_drawable_acquire(nv, &borrowed) == -16);
        CHECK(!nv_mesa_suspend(nv));
        CHECK(nv_mesa_display_scanout(nv, &actual) < 0);
        CHECK(!nv_mesa_resume(nv, &actual));
        /* Original suspend may evict and repin the same front at a new
         * VRAM offset. CPU VA and BO identity survive; placement need not. */
        CHECK(actual.pitch == front.pitch && actual.width == front.width && actual.height == front.height &&
              actual.bytes <= front.bytes);
        front.offset=actual.offset[0];
        CHECK(!nv_mesa_display_cpu(nv, 1));
        CHECK(!nouveau_ddx_cursor_move(port,23,29) && !nouveau_ddx_cursor_show(port,true) && !drm.failed);
        CHECK(read_register(reg_ctx,0x680300)==0x001d0017 || read_register(reg_ctx,0x682300)==0x001d0017);
        CHECK(!nouveau_ddx_cursor_show(port,false));
        CHECK(!nouveau_ddx_fill(port, 3, 5, 32, 16, 0x123456) && !drm.failed);
        memcpy(&pixel, (char *)front.pixels + 6 * front.pitch + 4 * 4, 4);
        CHECK((pixel & 0xffffff) == 0x123456);
    }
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
    /* The DDX's master (N-DRIMASTER), as nv30_ddx_client.c since fx-intelops. */
    CHECK(!drmAuthMagic(xddx_kms_master_fd(port->current->scrn), auth.magic));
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
