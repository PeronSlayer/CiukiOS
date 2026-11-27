/* SPDX-License-Identifier: MIT
 * fx-nv30 round 5 (directive item 2): the 32-bit libdrm_nouveau test on the
 * real nouveau units. libdrm 2.4.110's libdrm_nouveau (nouveau.c, pushbuf.c,
 * bufctx.c, abi16.c, compiled unchanged with the gpuplat build's flags and
 * its forced include drm_platform.h) runs over fx-gpuplat's libdrm
 * personality (sdk/gallium/libdrm.c: drmIoctl, drmCommand*, drmGetVersion,
 * cg_drm_open, cg_drm_mmap/munmap) whose display ioctl is the host test's
 * DRM file on the Linux 6.1.100 nouveau module bound on the shared layer
 * (tests/host/nv30_port_test.c), in one -m32 process: the kernel's ILP32
 * layout, user pointers that are 32-bit addresses (nouveau.c:93 passes the
 * object's address as args->v0.object).
 *
 * The client does what Mesa's nv30 screen and draw do through libdrm, with
 * the calls of nouveau_screen.c / nv30_screen.c / nv30_vbo.c:
 *   nouveau_drm_new (DRM_IOCTL_VERSION: NVIF for 1.3.1, nouveau.c:361),
 *   nouveau_device_new (NVIF NEW of NV_DEVICE, NV_DEVICE_V0_INFO, GETPARAM),
 *   nouveau_client_new, the channel (abi16 CHANNEL_ALLOC, nv04_fifo), the
 *   pushbuf (nouveau_pushbuf_new learns the suffix with an empty submission),
 *   bufctx, the 3D object and a notifier (abi16 GROBJ/NOTIFIEROBJ), buffer
 *   objects (GEM_NEW) mapped through the personality (MAP: the file's mmap),
 *   the indexed triangle of nv30_port_test.c indexed_triangle with
 *   relocations (nouveau_pushbuf_reloc LOW/OR, pushbuf.c:220-260), kick
 *   (GEM_PUSHBUF), nouveau_bo_wait (CPU_PREP), a hostile submission the
 *   kernel refuses, and the teardown (UNMAP, GEM_CLOSE, GPUOBJ_FREE,
 *   CHANNEL_FREE, NVIF DEL). */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <xf86drm.h>
#include <nouveau.h>
#include <nvif/class.h>
#include <nvif/cl0080.h>
#include "cg_drm.h"
#include "nv30_libdrm_client.h"

static struct nv30l_result *R;

/* cm_display.ioctl (sdk/mesa/ciuki_mesa.h): the personality's MAP/UNMAP
 * (cg_drm.h) become the host's mmap/munmap of the file, every Linux DRM
 * request ('d') goes to the file. */
static int display_ioctl(void *opaque, unsigned request, void *arg, size_t bytes)
{
    const struct nv30l_host *h = opaque;
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *m = arg;
        void *va = bytes == sizeof(*m) ? h->map(h->ctx, m->offset, m->bytes) : NULL;
        if (!va)
            return -ENOMEM;
        m->address = (uint64_t)(uintptr_t)va;
        R->maps++;
        return 0;
    }
    if (request == CG_DRM_IOCTL_UNMAP) {
        const struct cg_drm_unmap *u = arg;
        R->unmaps++;
        return bytes == sizeof(*u) ? h->unmap(h->ctx, (void *)(uintptr_t)u->address, u->bytes) : -EINVAL;
    }
    if (((request >> 8) & 0xffu) != 'd')
        return -ENOTTY;
    return h->ioctl(h->ctx, request, arg);
}

/* Mesa 21.3.9 nouveau_winsys.h PUSH_DATA, BEGIN_NV04/BEGIN_NI04 on the 3D
 * subchannel (nv30_winsys.h SUBC_3D = 7). */
static void out(struct nouveau_pushbuf *p, uint32_t w) { *p->cur++ = w; }
static void begin(struct nouveau_pushbuf *p, uint32_t mthd, uint32_t n) { out(p, n << 18 | 7u << 13 | mthd); }
static void begin_ni(struct nouveau_pushbuf *p, uint32_t mthd, uint32_t n)
{
    out(p, 0x40000000u | n << 18 | 7u << 13 | mthd);
}
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

#define STEP(call, what)                                                                                       \
    do {                                                                                                       \
        int e_ = (call);                                                                                       \
        if (e_) {                                                                                              \
            r->failed_line = __LINE__;                                                                         \
            r->failed = (what);                                                                                \
            r->error = e_;                                                                                     \
            goto teardown;                                                                                     \
        }                                                                                                      \
    } while (0)

int nv30l_run(const struct nv30l_host *h, uint32_t chipset, uint32_t cls3d, struct nv30l_result *r)
{
    struct cm_display display;
    struct nouveau_drm *drm = NULL;
    struct nouveau_device *dev = NULL;
    struct nouveau_client *client = NULL;
    struct nouveau_object *chan = NULL, *eng3d = NULL, *ntfy = NULL;
    struct nouveau_pushbuf *push = NULL;
    struct nouveau_bufctx *bufctx = NULL;
    struct nouveau_bo *color = NULL, *fp = NULL, *vb = NULL, *ib = NULL;
    int curie = cls3d >= 0x4097, fd;

    memset(r, 0, sizeof(*r));
    R = r;
    memset(&display, 0, sizeof(display));
    display.chipset = chipset;
    display.opaque = (void *)h;
    display.ioctl = display_ioctl;
    fd = cg_drm_open(&display);
    if (fd < 0) {
        r->failed_line = __LINE__;
        r->failed = "cg_drm_open";
        r->error = fd;
        return -1;
    }
    STEP(nouveau_drm_new(fd, &drm), "nouveau_drm_new");
    r->drm_version = drm->version;
    r->nvif = drm->nvif;
    STEP(nouveau_device_new(&drm->client, NV_DEVICE, &(struct nv_device_v0){.device = ~0ULL},
                            sizeof(struct nv_device_v0), &dev), "nouveau_device_new");
    r->chipset = dev->chipset;
    r->vram_size = dev->vram_size;
    r->gart_size = dev->gart_size;
    STEP(nouveau_client_new(dev, &client), "nouveau_client_new");
    /* nouveau_screen.c nouveau_screen_init: an nv04_fifo channel with the
     * VRAM/GART ctxdma handles Mesa's nv30 screen names (nv30_screen.c). */
    struct nv04_fifo fifo = {.vram = 0xbeef0201, .gart = 0xbeef0202};
    STEP(nouveau_object_new(&dev->object, 0, NOUVEAU_FIFO_CHANNEL_CLASS, &fifo, sizeof(fifo), &chan),
         "channel");
    r->channel = (int)((struct nv04_fifo *)chan->data)->base.channel;
    STEP(nouveau_pushbuf_new(client, chan, 4, 512 * 1024, 1, &push), "nouveau_pushbuf_new");
    STEP(nouveau_bufctx_new(client, 2, &bufctx), "nouveau_bufctx_new");
    nouveau_pushbuf_bufctx(push, bufctx);
    STEP(nouveau_object_new(chan, 0xbeef3097, cls3d, NULL, 0, &eng3d), "3D object");
    STEP(nouveau_object_new(chan, 0xbeef0301, NOUVEAU_NOTIFIER_CLASS, &(struct nv04_notify){.length = 32},
                            sizeof(struct nv04_notify), &ntfy), "notifier");
    STEP(nouveau_bo_new(dev, NOUVEAU_BO_VRAM | NOUVEAU_BO_MAP, 4096, 64 * 256, NULL, &color), "colour object");
    STEP(nouveau_bo_new(dev, NOUVEAU_BO_GART | NOUVEAU_BO_MAP, 4096, 4096, NULL, &fp), "program object");
    STEP(nouveau_bo_new(dev, NOUVEAU_BO_GART | NOUVEAU_BO_MAP, 4096, 4096, NULL, &vb), "vertex object");
    STEP(nouveau_bo_new(dev, NOUVEAU_BO_GART | NOUVEAU_BO_MAP, 4096, 4096, NULL, &ib), "index object");
    /* the colour target starts as 0x55 bytes: nothing an earlier user of
     * the same VRAM left can pass the frame check */
    STEP(nouveau_bo_map(color, NOUVEAU_BO_WR, client), "map colour");
    memset(color->map, 0x55, 64 * 256);
    STEP(nouveau_bo_map(fp, NOUVEAU_BO_WR, client), "map program");
    STEP(nouveau_bo_map(vb, NOUVEAU_BO_WR, client), "map vertices");
    STEP(nouveau_bo_map(ib, NOUVEAU_BO_WR, client), "map indices");
    static const uint32_t fpw[4] = {0x01003e81, 0x1c9dc801, 0x0001c800, 0x0001c800};
    memcpy(fp->map, fpw, sizeof(fpw));
    const float pos[3][2] = {{-0.75f, -0.75f}, {0.75f, -0.75f}, {0.0f, 0.75f}};
    float *v = vb->map;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 8; k++)
            v[i * 8 + k] = k < 2 ? pos[i][k] : k == 2 ? 0.0f : k == 3 ? 1.0f : (k - 4 == i || k == 7) ? 1.0f : 0.0f;
    uint16_t *idx = ib->map;
    memset(idx, 0, 4096);
    idx[4] = 0;
    idx[5] = 1;
    idx[6] = 2;
    h->channel(h->ctx, r->channel, idx);

    const uint32_t vp30[2][4] = {{0x001f38d8, 0x0080001b, 0x0836106c, 0x2000f800},
                                 {0x001f38d8, 0x0080021b, 0x0836106c, 0x2000f80d}};
    const uint32_t vp40[2][4] = {{0x401f9c6c, 0x0040000d, 0x8106c083, 0x6041ff80},
                                 {0x401f9c6c, 0x0040010d, 0x8106c083, 0x6041ef85}};
    struct nouveau_pushbuf_refn refs[4] = {{color, NOUVEAU_BO_VRAM | NOUVEAU_BO_WR},
                                           {fp, NOUVEAU_BO_GART | NOUVEAU_BO_RD},
                                           {vb, NOUVEAU_BO_GART | NOUVEAU_BO_RD},
                                           {ib, NOUVEAU_BO_GART | NOUVEAU_BO_RD}};
    STEP(nouveau_pushbuf_space(push, 512, 16, 0), "nouveau_pushbuf_space");
    STEP(nouveau_pushbuf_refn(push, refs, 4), "nouveau_pushbuf_refn");
    begin(push, 0x0000, 1); out(push, 0xbeef3097);
    begin(push, 0x0188, 1); out(push, fifo.gart);                         /* DMA_TEXTURE1 */
    begin(push, 0x0194, 1); out(push, fifo.vram);                         /* DMA_COLOR0 */
    begin(push, 0x019c, 2); out(push, fifo.vram); out(push, fifo.gart);   /* DMA_VTXBUF0/1 */
    begin(push, 0x0200, 3); out(push, 64u << 16); out(push, 64u << 16); out(push, 0x148);
    begin(push, 0x020c, 1); out(push, curie ? 256u : 256u << 16 | 256u);
    begin(push, 0x0210, 1); nouveau_pushbuf_reloc(push, color, 0, NOUVEAU_BO_LOW, 0, 0);
    begin(push, 0x0220, 1); out(push, 1);
    begin(push, 0x0a20, 8);
    out(push, fbits(32)); out(push, fbits(32)); out(push, fbits(0.5f)); out(push, 0);
    out(push, fbits(32)); out(push, fbits(-32)); out(push, fbits(0.5f)); out(push, 0);
    begin(push, 0x0a00, 2); out(push, 64u << 16); out(push, 64u << 16);
    begin(push, 0x08c0, 2); out(push, 4096u << 16); out(push, 4096u << 16);
    begin(push, 0x0324, 1); out(push, 0x01010101);
    begin(push, 0x1d90, 1); out(push, 0xff0080ffu);
    begin(push, 0x1d94, 1); out(push, 0xf0);
    begin(push, 0x1e9c, 1); out(push, 0);
    for (int i = 0; i < 2; i++) {
        begin(push, 0x0b80, 4);
        for (int k = 0; k < 4; k++)
            out(push, curie ? vp40[i][k] : vp30[i][k]);
    }
    begin(push, 0x1ea0, 1); out(push, 0);
    if (curie) {
        begin(push, 0x1ff0, 2); out(push, 3); out(push, 1);
        begin(push, 0x173c, 1); out(push, 0);
    }
    /* nv30_fragprog.c:110-117: FP_ACTIVE_PROGRAM, DMA0 for VRAM, DMA1 for GART */
    begin(push, 0x08e4, 1); nouveau_pushbuf_reloc(push, fp, 0, NOUVEAU_BO_LOW | NOUVEAU_BO_OR, 1, 2);
    begin(push, 0x1740, 16);
    for (int i = 0; i < 16; i++)
        out(push, i < 2 ? 32u << 8 | 4u << 4 | 2u : 0x02u);
    /* nv30_vbo.c:247-250: VTXBUF LOW|OR with NV30_3D_VTXBUF_DMA1 for GART */
    begin(push, 0x1680, 2);
    nouveau_pushbuf_reloc(push, vb, 0, NOUVEAU_BO_LOW | NOUVEAU_BO_OR, 0, 0x80000000u);
    nouveau_pushbuf_reloc(push, vb, 16, NOUVEAU_BO_LOW | NOUVEAU_BO_OR, 0, 0x80000000u);
    /* nv30_vbo.c:483-489 */
    begin(push, 0x181c, 2);
    nouveau_pushbuf_reloc(push, ib, 0, NOUVEAU_BO_LOW, 0, 0);
    nouveau_pushbuf_reloc(push, ib, 0x10, NOUVEAU_BO_OR, 0, 1);
    begin(push, 0x1808, 1); out(push, 5);
    begin_ni(push, 0x1824, 1); out(push, 2u << 24 | 4u);
    begin(push, 0x1808, 1); out(push, 0);
    r->draw = nouveau_pushbuf_kick(push, push->channel);
    r->wait = nouveau_bo_wait(color, NOUVEAU_BO_RD, client);
    r->color_offset = color->offset;
    r->bad = h->frame(h->ctx, color->offset, &r->covered);

    /* A clear of the owner's scanout (VRAM 0, no relocation): the kernel's
     * verifier refuses it, libdrm reports the error, the channel stays
     * usable for the next submission. */
    STEP(nouveau_pushbuf_space(push, 64, 0, 0), "nouveau_pushbuf_space (hostile)");
    begin(push, 0x0210, 1); out(push, 0);
    begin(push, 0x1d94, 1); out(push, 0xf0);
    r->hostile = nouveau_pushbuf_kick(push, push->channel);
    STEP(nouveau_pushbuf_space(push, 64, 4, 0), "nouveau_pushbuf_space (after)");
    STEP(nouveau_pushbuf_refn(push, refs, 1), "nouveau_pushbuf_refn (after)");
    begin(push, 0x0210, 1); nouveau_pushbuf_reloc(push, color, 0, NOUVEAU_BO_LOW, 0, 0);
    begin(push, 0x1d94, 1); out(push, 0xf0);
    r->after = nouveau_pushbuf_kick(push, push->channel);
    if (!r->after)
        r->after = nouveau_bo_wait(color, NOUVEAU_BO_RD, client);

    /* The 3D object deleted through NVIF (nouveau_object_del -> NVIF DEL)
     * and created again under the same handle: the channel's context keeps
     * the old instance, so the subchannel is unbound for the verifier (a
     * method without a bind is refused) and the 3D group is retired (the new
     * object's bind is refused), as for GPUOBJ_FREE. */
    nouveau_object_del(&eng3d);
    STEP(nouveau_object_new(chan, 0xbeef3097, cls3d, NULL, 0, &eng3d), "3D object again");
    STEP(nouveau_pushbuf_space(push, 16, 0, 0), "nouveau_pushbuf_space (freed)");
    begin(push, 0x1d94, 1); out(push, 0xf0);
    r->freed = nouveau_pushbuf_kick(push, push->channel);
    STEP(nouveau_pushbuf_space(push, 16, 0, 0), "nouveau_pushbuf_space (rebind)");
    begin(push, 0x0000, 1); out(push, 0xbeef3097);
    r->rebind = nouveau_pushbuf_kick(push, push->channel);

teardown:
    nouveau_bo_ref(NULL, &ib);
    nouveau_bo_ref(NULL, &vb);
    nouveau_bo_ref(NULL, &fp);
    nouveau_bo_ref(NULL, &color);
    nouveau_object_del(&ntfy);
    nouveau_object_del(&eng3d);
    nouveau_bufctx_del(&bufctx);
    nouveau_pushbuf_del(&push);
    nouveau_object_del(&chan);
    nouveau_client_del(&client);
    nouveau_device_del(&dev);
    nouveau_drm_del(&drm);
    cg_drm_close(fd);
    R = NULL;
    return r->failed_line ? -1 : 0;
}
