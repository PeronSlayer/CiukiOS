/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: client mappings of buffer objects end to end
 * (docs/design/gpu-platform-complete.md 4.3, 12.7, 13.1; lead decision D2),
 * built -m32 with ASan+UBSan+LSan by tests/host/test_linuxdrm.py.
 *
 * User half (this file): the Gallium module's personality as a winsys uses
 * it: drmIoctl for the module's own requests, cg_drm_mmap/cg_drm_munmap
 * (libdrm_macros.h drm_mmap/drm_munmap, os_mmap/os_munmap, bound by
 * drm_platform.h) and the PRESENT request, over sdk/mesa/device.c. Kernel
 * half (gallium_map_kernel.c): the transport, V/drm/drm.c, the adapter's
 * MAP/UNMAP/PRESENT, the shared Linux layer (map.c: the module's own
 * drm_gem_mmap and ttm_bo_vm_fault) and the "ciukimap" TTM module. The
 * mapping is real: the client's stores land in the object's pages, which
 * the module reads back with ttm_bo_kmap. */
#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "tests/host/linuxdrm/ciukimap_drm.h"
#include "tests/host/gallium_libdrm_test.h"
#include "tests/host/gallium_map_test.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s (errno %d)\n", __FILE__, __LINE__, #c, errno); exit(1); } } while (0)
#define PAGE 4096u
#define CACHED 0
#define WC 1

static int fd;

static uint32_t create(uint32_t size, uint32_t domain, uint64_t *offset)
{
    struct drm_ciukimap_create c = { .size = size, .domain = domain };
    CHECK(!drmIoctl(fd, DRM_IOCTL_CIUKIMAP_CREATE, &c) && c.handle && c.offset);
    *offset = c.offset;
    return c.handle;
}
static int move(uint32_t handle, uint32_t domain)
{
    struct drm_ciukimap_move m = { .handle = handle, .domain = domain };
    return drmIoctl(fd, DRM_IOCTL_CIUKIMAP_MOVE, &m);
}
static uint32_t peek(uint32_t handle, uint32_t offset)
{
    struct drm_ciukimap_peek p = { .handle = handle, .offset = offset };
    CHECK(!drmIoctl(fd, DRM_IOCTL_CIUKIMAP_PEEK, &p));
    return p.value;
}
static void poke(uint32_t handle, uint32_t offset, uint32_t value)
{
    struct drm_ciukimap_peek p = { .handle = handle, .offset = offset, .value = value, .write = 1 };
    CHECK(!drmIoctl(fd, DRM_IOCTL_CIUKIMAP_PEEK, &p));
}
static struct drm_ciukimap_info info(void)
{
    struct drm_ciukimap_info i;
    CHECK(!drmIoctl(fd, DRM_IOCTL_CIUKIMAP_INFO, &i));
    return i;
}
static struct kernel_map_counters counters(void) { struct kernel_map_counters c; kernel_map_counters(&c); return c; }

/* A load the kernel may refuse: 1 and the word, or 0 after a refused fault. */
static sigjmp_buf env;
static int try_load(volatile uint32_t *p, uint32_t *value)
{
    if (sigsetjmp(env, 1)) { kernel_arm(NULL); return 0; }
    kernel_arm(&env);
    *value = *p;
    kernel_arm(NULL);
    return 1;
}
static int try_store(volatile uint32_t *p, uint32_t value)
{
    if (sigsetjmp(env, 1)) { kernel_arm(NULL); return 0; }
    kernel_arm(&env);
    *p = value;
    kernel_arm(NULL);
    return 1;
}

static void mapping_roundtrip(void)
{
    uint64_t off;
    uint32_t h = create(3 * PAGE, CIUKIMAP_TT | CIUKIMAP_WC, &off);
    volatile uint32_t *p = cg_drm_mmap(NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
    CHECK(p != MAP_FAILED && (uintptr_t)p >= 0x10000u);
    /* The page service applied write-combining to the TT pages
     * (ttm_pool_apply_caching -> set_pages_array_wc -> the platform), and
     * the client mapping carries that attribute, never another. */
    CHECK(kernel_map_caching((const void *)p) == WC && counters().set_caching >= 1);
    for (uint32_t i = 0; i < 3 * PAGE / 4; i += 97) p[i] = 0xC1000000u + i;
    for (uint32_t i = 0; i < 3 * PAGE / 4; i += 97) CHECK(peek(h, i * 4) == 0xC1000000u + i);
    poke(h, 2 * PAGE + 8, 0xFEEDF00Du);
    CHECK(p[2 * PAGE / 4 + 2] == 0xFEEDF00Du);
    printf("MAP: the client's stores land in the TT object's own pages (the module's ttm_bo_kmap reads them), the "
           "module's stores reach the client; write-combined pages mapped write-combined PASS\n");

    /* TT -> VRAM: TTM revokes the object's mappings before the move
     * (ttm_bo_unmap_virtual -> drm_vma_node_unmap -> the platform's unmap);
     * the next access faults the VRAM page in through the BAR window,
     * write-combined (round 6, D2 amended: ttm_bo_vm_fault_reserved's
     * io_mem frame, as radeon and nouveau map VRAM). */
    struct kernel_map_counters before = counters();
    CHECK(!move(h, CIUKIMAP_VRAM));
    struct kernel_map_counters after = counters();
    CHECK(after.revokes > before.revokes && after.revoked_pages >= before.revoked_pages + 3);
    uint32_t v = 0;
    CHECK(peek(h, 2 * PAGE + 8) == 0xFEEDF00Du);          /* the contents moved with it */
    CHECK(try_load(&p[2 * PAGE / 4 + 2], &v) && v == 0xFEEDF00Du);
    CHECK(counters().refusals == after.refusals && counters().vram_maps > after.vram_maps);
    CHECK(kernel_map_phys((const void *)(p + 2 * PAGE / 4)) >= 0xE0000000u);
    CHECK(try_store(&p[1], 0x5A5A0001u) && peek(h, 4) == 0x5A5A0001u);   /* the module's view of VRAM */
    poke(h, 8, 0x5A5A0002u);
    CHECK(try_load(&p[2], &v) && v == 0x5A5A0002u);
    /* VRAM -> TT: the next access faults the object's new pages in. */
    CHECK(!move(h, CIUKIMAP_TT));
    unsigned refaults = counters().refaults;
    CHECK(try_load(&p[2 * PAGE / 4 + 2], &v) && v == 0xFEEDF00Du && counters().refaults == refaults + 1);
    CHECK(try_store(&p[0], 0x12345678u) && peek(h, 0) == 0x12345678u);
    CHECK(kernel_map_phys((const void *)p) && kernel_map_phys((const void *)p) != kernel_map_phys((const void *)(p + PAGE / 4)));
    /* TT -> SYSTEM keeps the pages (ttm_bo_move_null), the mapping is
     * still revoked and faults back the same frames. */
    uint32_t phys = kernel_map_phys((const void *)p);
    CHECK(!move(h, CIUKIMAP_SYSTEM));
    CHECK(try_load(&p[0], &v) && v == 0x12345678u && kernel_map_phys((const void *)p) == phys);
    printf("revoke and refault: a move revokes the client's pages (TT->VRAM %u pages), VRAM pages fault in through "
           "the BAR window write-combined (D2 amended) with the object's contents both ways, VRAM->TT and "
           "TT->SYSTEM fault the object's current pages back with its contents PASS\n",
           after.revoked_pages - before.revoked_pages);

    /* The mapping holds the object: the handle's close does not free it. */
    unsigned destroyed = info().destroyed;
    CHECK(!drmCloseBufferHandle(fd, h));
    p[1] = 77;
    CHECK(info().destroyed == destroyed);
    CHECK(!cg_drm_munmap((void *)p, 3 * PAGE));
    CHECK(info().destroyed == destroyed + 1 && counters().records == 0 && counters().slots == 0);
    printf("UNMAP: the vma's close drops the mapping's object reference (freed only then), the record is gone PASS\n");
}

static void refusals(void)
{
    uint64_t off, voff;
    uint32_t h = create(2 * PAGE, CIUKIMAP_TT, &off);
    uint32_t vh = create(PAGE, CIUKIMAP_VRAM, &voff);
    uint64_t coff;
    uint32_t ch = create(PAGE, CIUKIMAP_VRAM | CIUKIMAP_IOCACHED, &coff);
    struct kernel_map_counters c0 = counters();
    /* Round 6 (D2 amended): a VRAM object maps write-combined through the
     * BAR window; a cached I/O mapping of VRAM is refused (EOPNOTSUPP). */
    volatile uint32_t *vp = cg_drm_mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, voff);
    CHECK(vp != MAP_FAILED && kernel_map_caching((const void *)vp) == WC);
    vp[3] = 0x0BADCAFEu;
    CHECK(peek(vh, 12) == 0x0BADCAFEu);
    CHECK(!cg_drm_munmap((void *)vp, PAGE));
    c0 = counters();
    errno = 0;
    CHECK(cg_drm_mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, coff) == MAP_FAILED && errno == EOPNOTSUPP);
    CHECK(cg_drm_mmap(NULL, PAGE, PROT_READ | PROT_EXEC, MAP_SHARED, fd, off) == MAP_FAILED && errno == EACCES);
    CHECK(cg_drm_mmap(NULL, 3 * PAGE, PROT_READ, MAP_SHARED, fd, off) == MAP_FAILED && errno == EINVAL);
    CHECK(cg_drm_mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, off + 0x100000000ull) == MAP_FAILED && errno == EINVAL);
    CHECK(cg_drm_mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, off + 8) == MAP_FAILED && errno == EINVAL);
    CHECK(cg_drm_mmap(NULL, PAGE, PROT_NONE, MAP_SHARED, fd, off) == MAP_FAILED && errno == EINVAL);
    CHECK(counters().records == c0.records && counters().slots == c0.slots);
    /* An unknown private request is ENOTTY, as an unknown ioctl. */
    struct cg_drm_map m = { 0 };
    CHECK(drmIoctl(fd, CG_DRM_REQUEST(3u, 0x09u, struct cg_drm_map), &m) == -1 && errno == ENOTTY);
    /* UNMAP of something that is no mapping. */
    struct cg_drm_unmap u = { 0x40000000u, PAGE };
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_UNMAP, &u) == -1 && errno == EINVAL);
    /* A read-only mapping: stores fault and are not a revoke. */
    volatile uint32_t *r = cg_drm_mmap(NULL, 2 * PAGE, PROT_READ, MAP_SHARED, fd, off);
    CHECK(r != MAP_FAILED);
    unsigned refusals = counters().refusals;
    CHECK(!try_store(&r[3], 1) && counters().refusals == refusals);
    poke(h, 12, 0xABCD0123u);
    uint32_t v;
    CHECK(try_load(&r[3], &v) && v == 0xABCD0123u);
    CHECK(!cg_drm_munmap((void *)r, 2 * PAGE));
    CHECK(!drmCloseBufferHandle(fd, h) && !drmCloseBufferHandle(fd, vh) && !drmCloseBufferHandle(fd, ch));
    printf("refusals: a VRAM object maps write-combined, a cached I/O mapping of VRAM EOPNOTSUPP (D2 amended), "
           "PROT_EXEC EACCES (D6), beyond the object/unknown offset/unaligned "
           "offset/PROT_NONE EINVAL, unknown private request ENOTTY, foreign UNMAP EINVAL, read-only mapping keeps "
           "stores out PASS\n");
}

static void present(void)
{
    uint64_t off;
    uint32_t h = create(64 * 16 * 4, CIUKIMAP_TT, &off);
    uint32_t *p = cg_drm_mmap(NULL, 64 * 16 * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
    CHECK(p != MAP_FAILED);
    for (uint32_t y = 0; y < 16; y++) for (uint32_t x = 0; x < 64; x++) p[y * 64 + x] = 0xFF000000u | y << 8 | x;
    struct cg_drm_present pr = { .handle = h, .offset = 0, .pitch = 256, .width = 64, .height = 16, .cpp = 4 };
    CHECK(!drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &pr));
    const uint32_t *fbp = kernel_fb();
    CHECK(fbp[0] == 0xFF000000u && fbp[5 * 256 + 7] == (0xFF000000u | 5u << 8 | 7u) && fbp[15 * 256 + 63] == (0xFF000000u | 15u << 8 | 63u));
    struct cg_drm_present bad = pr;
    bad.cpp = 3;
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &bad) == -1 && errno == EINVAL);
    bad = pr; bad.height = 17;
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &bad) == -1 && errno == EINVAL);
    bad = pr; bad.pitch = 200;
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &bad) == -1 && errno == EINVAL);
    bad = pr; bad.handle = 999;
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &bad) == -1 && errno == ENOENT);
    CHECK(counters().presents == 1);
    CHECK(!cg_drm_munmap(p, 64 * 16 * 4) && !drmCloseBufferHandle(fd, h));
    printf("PRESENT: the object's rows reach the owner's scanout through the module's vmap; cpp/rows/pitch/handle "
           "refused PASS\n");
}

/* fx-gpuhist round 24 (lead decision 4): the Gallium module's windowed
 * swap end to end. A window drawable's client of the R300 family (the
 * module's cm_driver says window_present) names its finished frame with
 * PRESENT, which the kernel's adapter records for the window instead of
 * showing it on a lease; cm_device_present_window (opengl32's windowed swap)
 * then has the owner copy the recorded object into the window's visible
 * boxes. Scaled plane (160x120) of a window at 100,50 on a 1024x768 screen,
 * every screen pixel compared; the exposure repaint is refused after a
 * module request until the next record. */
#define T_FRONT 2u   /* abi.h CIUKI_DRM_FRONT (abi.h shares no unit with <unistd.h>: gallium_libdrm_device.c) */
#define T_BACK 3u    /* abi.h CIUKI_DRM_BACK */
static void window(void)
{
    kernel_window(1);
    struct cm_device *dev = t_device_open(0);
    CHECK(dev && kernel_files_open() == 1 && t_device_window_present(dev) == 1);
    const struct cm_display *d = t_device_context(dev, 1, 8, 8);
    CHECK(d);
    int lease_fd = fd;
    fd = cg_drm_open(d);
    CHECK(fd >= 0);
    uint64_t off;
    uint32_t h = create(160 * 120 * 4, CIUKIMAP_TT, &off);
    uint32_t *p = cg_drm_mmap(NULL, 160 * 120 * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
    CHECK(p != MAP_FAILED);
    for (uint32_t i = 0; i < 160 * 120; i++) p[i] = 0xFF000000u | (i * 2654435761u >> 8);
    unsigned lease_presents = counters().presents;
    /* Nothing recorded yet: the window present is refused. */
    CHECK(t_device_present_window(dev, T_FRONT) == -EINVAL && !kernel_window_copies());
    struct cg_drm_present pr = { .handle = h, .offset = 0, .pitch = 160 * 4, .width = 160, .height = 120, .cpp = 4 };
    CHECK(!drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &pr));
    CHECK(counters().presents == lease_presents && !kernel_window_copies());   /* recorded, not shown on a lease */
    CHECK(!t_device_present_window(dev, T_FRONT) && kernel_window_copies() == 1);
    const uint32_t *screen = kernel_screen();
    unsigned bad = 0;
    for (uint32_t y = 0; y < 768; y++)
        for (uint32_t x = 0; x < 1024; x++) {
            int in = (x >= 100 && x < 180 && y >= 50 && y < 170) || (x >= 180 && x < 260 && y >= 50 && y < 110);
            bad += screen[y * 1024 + x] != (in ? p[(y - 50) * 160 + (x - 100)] : 0u);
        }
    CHECK(!bad);
    /* BACK names the same object; the repaint shows the last frame while the
     * client sent nothing after its record... */
    CHECK(!t_device_present_window(dev, T_BACK) && kernel_window_copies() == 2);
    CHECK(!kernel_repaint() && kernel_window_copies() == 3);
    /* ...and is refused once a module request followed it, until the next
     * record (the client's own swap still copies). */
    (void)peek(h, 0);
    CHECK(kernel_repaint() == -EAGAIN && kernel_window_copies() == 3);
    CHECK(!t_device_present_window(dev, T_FRONT) && kernel_window_copies() == 4);
    CHECK(!drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &pr));
    CHECK(!kernel_repaint() && kernel_window_copies() == 5);
    /* A record beyond the drawable is refused (the window's OPEN was 640x480). */
    struct cg_drm_present bad_pr = pr;
    bad_pr.width = 641; bad_pr.pitch = 641 * 4;
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &bad_pr) == -1 && errno == EINVAL);
    /* fx-gpuhist round 25 (lead decision 2): the record holds the object, as
     * a Linux framebuffer holds its GEM objects. The client unmaps and closes
     * its handle after the swap (GEM_CLOSE): the object stays alive, held by
     * the adapter, and both the repaint (GEM_CLOSE does not refuse it) and
     * the client's PRESENT_WINDOW copy its pixels; a record through the
     * closed handle is refused (ENOENT, drm_gem_fb_init_with_funcs's answer)
     * and keeps the frame. */
    static uint32_t frame[160 * 120];
    memcpy(frame, p, sizeof(frame));
    CHECK(kernel_frame_holds() == 1);
    unsigned destroyed0 = info().destroyed;
    CHECK(!drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &pr) && kernel_frame_holds() == 1);   /* the record after the info request */
    CHECK(!cg_drm_munmap(p, 160 * 120 * 4) && !drmCloseBufferHandle(fd, h));
    CHECK(kernel_frame_holds() == 1);
    unsigned copies = kernel_window_copies();
    for (int round = 0; round < 2; round++) {
        kernel_screen_clear();
        CHECK(!(round ? t_device_present_window(dev, T_FRONT) : kernel_repaint()) &&
              kernel_window_copies() == copies + 1 + (unsigned)round);
        bad = 0;
        for (uint32_t y = 0; y < 768; y++)
            for (uint32_t x = 0; x < 1024; x++) {
                int in = (x >= 100 && x < 180 && y >= 50 && y < 170) || (x >= 180 && x < 260 && y >= 50 && y < 110);
                bad += screen[y * 1024 + x] != (in ? frame[(y - 50) * 160 + (x - 100)] : 0u);
            }
        CHECK(!bad);
    }
    CHECK(drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &pr) == -1 && errno == ENOENT && kernel_frame_holds() == 1);
    kernel_screen_clear();
    CHECK(!kernel_repaint() && kernel_window_copies() == copies + 3 && screen[50 * 1024 + 100] == frame[0]);
    CHECK(info().destroyed == destroyed0);                                  /* still alive */
    /* A second frame drops the first: its last reference goes (destroyed). */
    uint64_t off2;
    uint32_t h2 = create(160 * 120 * 4, CIUKIMAP_TT, &off2);
    struct cg_drm_present pr2 = pr;
    pr2.handle = h2;
    CHECK(!drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &pr2) && kernel_frame_holds() == 1);
    CHECK(info().destroyed == destroyed0 + 1);
    cg_drm_close(fd);
    t_device_close(dev);
    CHECK(kernel_files_open() == 0 && !kernel_client_open() && kernel_frame_holds() == 0);
    fd = lease_fd;
    kernel_window(0);
    printf("PASS fx-gpuhist round 24 window present (Gallium wire end to end): the module's cm_driver presents windows; "
           "a window drawable's PRESENT recorded (no lease present), cm_device_present_window copies it into two boxes "
           "of a window at 100,50 on 1024x768 (every pixel compared), BACK the same object, the repaint refused after a "
           "module request until the next record, a record beyond the drawable refused\n");
    printf("PASS fx-gpuhist round 25 window frame held (Gallium wire end to end): after the record the client unmaps "
           "and closes its handle; the object stays alive (held once), the repaint and PRESENT_WINDOW copy its pixels "
           "(every screen pixel compared), a record through the closed handle ENOENT keeps it; a second frame frees the "
           "first; the window's close drops the last reference\n");
}

int main(void)
{
    kernel_up();
    kernel_layout(CG_FAMILY_R300, 0);
    struct cm_device *dev = t_device_open(0);
    CHECK(dev && kernel_files_open() == 1);
    const struct cm_display *d = t_device_context(dev, 1, 8, 8);
    CHECK(d);
    fd = cg_drm_open(d);
    CHECK(fd >= 0);
    mapping_roundtrip();
    refusals();
    present();

    /* (1) The library's close with a live mapping: cm_device_close
     * retires the device's saved mappings (cg_drm_retire: UNMAP while the
     * authenticated client is still open) before its CLOSE, so no saved
     * release callback outlives the device that owns it. */
    uint64_t off;
    uint32_t h = create(2 * PAGE, CIUKIMAP_TT, &off);
    (void)h;
    volatile uint32_t *p = cg_drm_mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
    CHECK(p != MAP_FAILED);
    p[0] = 5;
    unsigned unmaps = counters().unmaps;
    cg_drm_close(fd);
    t_device_close(dev);
    CHECK(kernel_files_open() == 0 && !kernel_client_open());
    CHECK(counters().records == 0 && counters().slots == 0 && counters().unmaps == unmaps + 1);
    printf("client close with a live mapping: the library retires it (UNMAP before CLOSE), no record left PASS\n");
    window();

    /* (2) The lease ends with a live mapping (revoke, then the display
     * worker's reap): its pages are revoked, the layer's vma closes, the
     * object goes with the file; the process's mapping stays until it
     * exits, and its accesses are refused. The library's later close
     * cannot release a mapping of a client the kernel no longer has: it
     * drops the saved release and frees the device (LSan checks it). */
    dev = t_device_open(0);
    CHECK(dev && kernel_files_open() == 1);
    d = t_device_context(dev, 1, 8, 8);
    CHECK(d);
    fd = cg_drm_open(d);
    CHECK(fd >= 0);
    h = create(2 * PAGE, CIUKIMAP_TT, &off);
    p = cg_drm_mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
    CHECK(p != MAP_FAILED);
    p[0] = 5;
    kernel_revoke();
    kernel_reap();
    CHECK(kernel_files_open() == 0 && !kernel_client_open());
    uint32_t v;
    unsigned refusals = counters().refusals;
    CHECK(!try_load(&p[0], &v) && counters().refusals == refusals + 1);
    CHECK(counters().records == 1 && counters().slots == 1);
    /* cm_device_close: cg_drm_retire's UNMAP is refused EACCES (drm.c: no
     * client), the saved release is dropped and the device is disposed. */
    cg_drm_close(fd);
    unmaps = counters().unmaps;
    t_device_close(dev);
    CHECK(counters().unmaps == unmaps && counters().records == 1 && counters().slots == 1);
    kernel_process_exit();
    CHECK(counters().records == 0 && counters().slots == 0);
    printf("lease end with a live mapping: pages revoked, the vma closed before the file's release, accesses "
           "refused until the process exits; the record goes with the process's mapping; the library's close "
           "frees its device PASS\n");
    kernel_down();
    printf("gallium client mappings (end to end, -m32) PASS\n");
    return 0;
}
