/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 8: the kernel's half of a client's GTT mapping in the host
 * model (docs/design/f7-family-intel-gen2-gen3.md 19.6), for the harnesses
 * that run the layer's CiukiOS adapter (linuxdrm/adapter.c) with the i915
 * platform: tests/host/mesa_i915_kernel_test.c,
 * tests/host/gallium_i915_port_kernel.c and
 * tests/host/mesa_i915_wgl_kernel_test.c. Include after i915_gpu_model.h.
 *
 * The kernel maps a client's GTT fault frames (the aperture pages of the
 * window, write-combined) into the process (linuxdrm/kernel.c
 * linuxdrm_kernel_owner_hooks: core/vmm.c device areas). On the hardware a
 * CPU access to such a page goes through the GTT and, inside a fence
 * region, the fence register's tiling and the bit-6 swizzle. A host process
 * cannot map the model's aperture, so this file emulates it page by page:
 *
 *  - map_client reserves the mapping's addresses (PROT_NONE; below 4 GiB:
 *    the adapter's map_client answers a 32-bit user address, as on i686);
 *  - the first access to a page faults (SIGSEGV): the handler takes the
 *    page's frame (linuxdrm_ciuki_map_frame, or the owner's fault path
 *    linuxdrm_ciuki_fault for a page a revoke left absent, which runs the
 *    module's GTT fault handler again, as the kernel's ua_fault does), loads
 *    the page with what the CPU reads through the aperture there
 *    (i915_gpu_model.h aperture_rw: GTT entry, fence, swizzle) and keeps a
 *    copy of it;
 *  - the bytes the client changed are written back through the aperture
 *    (the same translation) and the page is dropped (PROT_NONE) when the
 *    kernel runs (ap_sync at every request of the harness's transport: the
 *    GPU may read or write the object there), at a revoke (the module's
 *    fence steal or eviction: i915_vma_revoke_mmap, before the fence or the
 *    GTT entry changes) and at UNMAP;
 *  - unmap_client releases the addresses and the adapter's record
 *    (linuxdrm_ciuki_map_released).
 * The difference from the hardware is the timing of the write-combined
 * stores (here: at the next request; on hardware: at the next WC flush,
 * which the module's GTT domain handling forces before the GPU reads), not
 * where they land. The SIGSEGV and mmap half is i915_aperture_host.c (its
 * own translation unit: the host C library's <signal.h> and <unistd.h>
 * collide with CiukiOS's abi.h). */
#ifndef CIUKI_I915_APERTURE_HOST_H
#define CIUKI_I915_APERTURE_HOST_H
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "i915_aperture_host_api.h"      /* i915_aperture_host.c: the SIGSEGV and mmap half */

static int ap_frame_rw(uint32_t frame, uint32_t off, uint8_t *buf, uint32_t n, int write)
{
    uint32_t bus = frame & ~0xFFFu;
    if (bus >= GMADR_BUS && bus - GMADR_BUS < APERTURE) return aperture_rw(bus - GMADR_BUS + off, buf, n, write != 0);
    uint8_t *p = bus_ptr(bus + off, n);        /* a page of the layer (not the GTT path) */
    if (!p) return -1;
    if (write) memcpy(p, buf, n);
    else memcpy(buf, p, n);
    return 0;
}
static int ap_is_aperture(uint32_t frame) { return ((frame & ~0xFFFu) - GMADR_BUS) < APERTURE; }
#define aps (*aph_stats())
#define ap_sync() aph_sync()
/* driver.c's view for the present (i915_platform.c aperture_map). */
const void *intel2d_i915_aperture_map(uint32_t offset, uint32_t bytes) { return model_aperture_map(NULL, offset, bytes); }
void intel2d_i915_aperture_unmap(const void *view, uint32_t bytes) { model_aperture_unmap(NULL, view, bytes); }
#ifndef I915_APERTURE_HOST_NO_ADAPTER
/* The adapter's mappings (linuxdrm/adapter.c ld_map): the kernel's hooks. */
static int ap_frame(void *map, uint32_t index, uint32_t *frame, int *kernel)
{
    *kernel = 0;
    *frame = linuxdrm_ciuki_map_frame(map, index);
    if (*frame & LINUXDRM_CIUKI_FRAME_VALID) return 0;
    *kernel = 1;
    return linuxdrm_ciuki_fault(map, index, frame);
}
static int ap_map_client(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address,
                         void **cookie)
{
    (void)ctx;
    return aph_map(m, pages, prot, address, cookie);
}
/* The adapter cleared the frames already; the pages still hold the view
 * read through the old fence and GTT entries, which have not changed yet
 * (fence_update revokes before it writes the register; __i915_vma_evict
 * before it unbinds). */
static void ap_revoke_client(void *ctx, void *cookie, uint32_t first, uint32_t count)
{
    (void)ctx;
    aph_revoke(cookie, first, count);
}
static int ap_unmap_client(void *ctx, void *cookie)
{
    (void)ctx;
    linuxdrm_ciuki_map_released(aph_unmap(cookie));
    return 0;
}
/* linuxdrm/kernel.c's hooks for the owner (i915_platform.c attach). */
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o)
{
    static const struct aph_ops ops = {.frame = ap_frame, .rw = ap_frame_rw, .is_aperture = ap_is_aperture};
    aph_init(&ops);
    model_revoke_hook = linuxdrm_ciuki_revoke;
    o->map_client = ap_map_client;
    o->revoke_client = ap_revoke_client;
    o->unmap_client = ap_unmap_client;
}
#endif /* I915_APERTURE_HOST_NO_ADAPTER */
#endif
