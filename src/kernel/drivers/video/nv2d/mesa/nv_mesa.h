/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: seam of the Linux v3.3 nouveau DRM port. The whole port
 * (the nouveau units of the NV04-NV2x 3D path, TTM, drm_gem.c, drm_mm.c,
 * drm_hashtab.c, drm_global.c, lib/rbtree.c and the CiukiOS glue) is linked
 * into one object that exports only nv_mesa_* (see build.py).
 *
 * Lifecycle: nv_mesa_create loads the TTM and nouveau modules (their own
 * module_init), which probe the owner's PCI function through drm_pci_init
 * and run the original nouveau_load/nouveau_card_init on the owner's
 * registers; then it opens two DRM files with the drm_open semantics: the
 * display server's (the DRI2 buffers, the 2D channel for SWAP and PRESENT)
 * and the client's. Every client request then runs the original ioctl
 * handler (nouveau_ioctls[], drm_gem_*_ioctl). nv_mesa_destroy closes both
 * files and unloads the modules (nouveau_unload/nouveau_card_takedown,
 * ttm_exit). The display owner (nv2d) must have handed PFIFO, PGRAPH and
 * PRAMIN over before create and takes them back after destroy. */
#ifndef CIUKI_NV_MESA_H
#define CIUKI_NV_MESA_H
#include <stdint.h>
#include <stddef.h>

/* Owner services. read/write/read8/write8 reach BAR0 (offsets below
 * 0x01000000, PRAMIN at 0x700000 included); heap is the CPU mapping of the
 * exclusive VRAM heap (card offset heap_first, heap_bytes long), the only
 * VRAM the port maps. dma_alloc returns one pinned, coherent 4 KiB page
 * below 4 GiB and its bus address; the owner reserves at least ram_budget
 * bytes of such pages before create, so dma_alloc does not fail while TTM's
 * own accounting (objects up to half of ram_budget, page pools up to a
 * quarter) admits an allocation: ttm_page_pool_fill_locked miscounts its
 * pool when an allocation fails inside a fill (upstream defect, recorded in
 * docs/validation/fx-mesanv.md). step is one wait step of the owner (on
 * the host: the GPU model advances); it may be NULL. */
struct nv_mesa_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    uint8_t (*read8)(void *, uint32_t);
    void (*write8)(void *, uint32_t, uint8_t);
    uint64_t (*now_ns)(void *);
    void (*delay_us)(void *, unsigned);
    void *(*dma_alloc)(void *, uint32_t *);
    void (*dma_free)(void *, void *, uint32_t);
    int (*bus_master)(void *, int);
    void (*step)(void *);
    void (*log)(void *, const char *);
};

/* The adapter as the owner found it. bar0/bar1 are bus addresses; irq is
 * the PCI line Linux would request (never armed: NV03_PMC_INTR_EN_0 stays 0
 * and the port polls NV03_PMC_INTR_0). mmio_cookie is the base of a
 * reserved, never dereferenced 16 MiB virtual range used as the BAR0
 * ioremap cookie. Linux allocates objects only inside the heap: the port
 * reserves [0, heap_first) and everything above it as pinned objects the
 * moment TTM's VRAM manager exists. width/height/cpp/zcpp describe the DRI2
 * buffers; scanout_offset/scanout_pitch the leased scanout. */
struct nv_mesa_config {
    uint16_t pci_device, pci_subsystem_vendor, pci_subsystem_device;
    uint32_t bar0, bar1, bar1_bytes, irq;
    uint32_t vram_bytes;   /* the owner's sizing (nv2d_vram); Linux's own detection must agree */
    uintptr_t mmio_cookie;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes;
    uint32_t ram_budget;
    uint32_t width, height, cpp, zcpp;
    uint32_t scanout_offset, scanout_pitch;
    uint32_t debug;
};

struct nv_mesa_stats {
    uint64_t ioctls, refused, pushbufs, interrupts, swaps, presents, bo_writes, bo_reads;
    uint64_t write_bytes, read_bytes, wait_steps, works;
    uint32_t chipset, vram_bytes, fb_available, gart_bytes, channels;
};

struct nv_mesa;
int nv_mesa_create(const struct nv_mesa_io *, const struct nv_mesa_config *, struct nv_mesa **);
/* Closes both files, unloads the modules and frees every allocation. A
 * failure leaves the adapter quarantined (the GPU may still own pages). */
int nv_mesa_destroy(struct nv_mesa *);
/* One copied wire request (sdk/mesa/drivers/nouveau/wire.h): payload holds
 * bytes of the record; the reply is written in place. */
int nv_mesa_control(struct nv_mesa *, uint32_t command, void *payload, uint32_t bytes);
/* The same request still in its wire header (struct cm_nouveau_wire):
 * version, command and length are checked before nv_mesa_control. */
int nv_mesa_wire(struct nv_mesa *, uint32_t command, void *record, uint32_t bytes);
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 items 1-2): the
 * transport's copy_from_user/copy_to_user of the calling process (render3d
 * drm.h drm_user_copy; restated so the port needs no framework header). */
struct nv_mesa_user {
    void *ctx;
    int (*read)(void *, void *, uint32_t, uint32_t);
    int (*write)(void *, uint32_t, const void *, uint32_t);
};
/* CONTROL_REF (ciuki_drm_ioctl_ref): argument is the kernel's copy of the
 * wire header and the Linux ioctl record (Linux drm_ioctl's kdata, replies
 * written in place, copied back by the transport with nv_mesa_reply_bytes).
 * GEM_PUSHBUF keeps its three user pointers (buffers, push, relocs): the
 * original nouveau_gem_ioctl_pushbuf copies them with its own u_memcpya and
 * writes the presumed offsets back with DRM_COPY_TO_USER, here through user.
 * BO_WRITE/BO_READ name the bytes as the data range (one copy between the
 * caller and the object). */
int nv_mesa_control_ref(struct nv_mesa *, uint32_t command, void *argument, uint32_t argument_bytes,
                        uint32_t data_address, uint32_t data_bytes, const struct nv_mesa_user *);
/* Linux drm_ioctl's out_size for a CONTROL record (wire header first) or a
 * CONTROL_REF argument: the header and the ioctl record when the ioctl is
 * _IOR/_IOWR (the command's DRM_IOCTL_* direction in the ioctl table, as
 * drm_ioctl reads it), GEM_PUSHBUF's flattened buffer list (presumed
 * offsets) and BO_READ's bytes too on the inline record; 0 otherwise. */
uint32_t nv_mesa_reply_bytes(uint32_t command, const void *record, uint32_t bytes);
/* Back to front (DRI2 SWAP) and front to the leased scanout (PRESENT), both
 * with the 2D engine on the server's channel (xf86-video-nouveau copy). */
int nv_mesa_swap(struct nv_mesa *);
int nv_mesa_present(struct nv_mesa *);
/* fx-gpuhist round 24: a window drawable's swap, the front (back 0) or back
 * (back 1) DRI2 buffer copied per rectangle rect[i] = {sx, sy in the buffer,
 * dx, dy on the scanout, width, height} with the same 2D engine, then the
 * scanout's fence waited (GEM_CPU_PREP); count 0 waits alone. A rectangle
 * outside the buffer or the scanout reservation: -EINVAL, nothing sent. */
int nv_mesa_present_window(struct nv_mesa *, uint32_t back, const uint32_t (*rect)[6], unsigned count);
/* fx-gpuhist round 26 (lead decision 2): the CPU copy of a 16-bit frame of the other layout than the desktop's. The
 * DRI2 front (back 0) or back (back 1) buffer is waited for (GEM_CPU_PREP) and mapped (nouveau_bo_map), then
 * copy(ctx, plane, pitch, plane_bytes) runs on it (the owner passes drm_convert_copy with the same rectangles
 * nv_mesa_present_window takes); the 2D engine is not used. -EINVAL for a rectangle outside the buffer: nothing
 * waited, mapped or copied. */
typedef int (*nv_mesa_cpu_copy)(void *ctx, const volatile void *plane, uint32_t pitch, uint64_t plane_bytes);
int nv_mesa_present_cpu(struct nv_mesa *, uint32_t back, const uint32_t (*rect)[6], unsigned count,
                        nv_mesa_cpu_copy copy, void *ctx);
/* Deliver pending interrupts and due work; nonzero after a lost device. */
int nv_mesa_poll(struct nv_mesa *);
void nv_mesa_get_stats(const struct nv_mesa *, struct nv_mesa_stats *);
#endif
