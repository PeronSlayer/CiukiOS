/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4: the seam of the i915 module (i915_port.h) on the shared
 * Linux DRM layer; replaces round 2-3's drm.c (the thin DRM core adapter)
 * and port.c's entry/leave.
 *
 * i915_port_create binds the module with linuxdrm_bind. The layer runs the
 * module's probe glue (i915_module_probe) inside its bind operation: the
 * function's struct device is initialised as the PCI core would, the
 * upstream probe sequence runs on it (probe.c ciuki_i915_probe:
 * i915_module.c's init functions, i915_driver_create's devm_drm_dev_alloc,
 * the GGTT/regions/GEM/GT subset, the polled interrupt) and the device is
 * registered with drm_dev_register, which the layer records as the bound
 * drm_device. The remove glue undoes it: drm_dev_unregister, the upstream
 * teardown (probe.c ciuki_i915_teardown: i915_driver_remove and
 * i915_driver_release in the same subset), the function's devres release
 * (Linux's driver core runs devres_release_all at unbind: the devm action
 * of devm_drm_dev_alloc puts the drm_device, whose managed release frees
 * drm_i915_private) and module_exit.
 *
 * The struct drm_driver is i915_driver.c's (v6.1.100, 1812-1938) minus what
 * the port does not provide, each listed in
 * third_party/linux-i915-6.1.100/PATCHES.md ("linuxdrm module overlay"):
 * DRIVER_MODESET/DRIVER_ATOMIC (KMS is the display owner's until port plan
 * P4; the layer has no KMS core: gpu-platform-complete.md D3), DRIVER_SYNCOBJ
 * and PRIME (refused by the layer, doc 4.2), dumb buffers (KMS), the mmap
 * file operation and the GEM_MMAP/MMAP_OFFSET ioctls (no client maps of
 * i915 objects: the clients' maps are copies, doc 4.3), the lastclose
 * fbdev restore (display), and the ioctls whose units the port does not
 * compile (display, overlay, perf, query, userptr, REG_READ): NULL entries,
 * which upstream drm_ioctl answers with -EINVAL ("no function").
 *
 * Every other seam function runs its Linux code as one layer operation
 * (linuxdrm_call: entry frame, BUG/hang unwinding, deferred work at its
 * end); a quarantined device answers -EIO before any Linux code runs. */
#include "port.h"
#include "gt/intel_gt.h"
#include "gt/intel_gt_pm.h"
#include "gem/i915_gem_context.h"
#include "gem/i915_gem_ioctls.h"
#include "gem/i915_gem_create.h"
#include "gem/i915_gem_domain.h"
#include "gem/i915_gem_tiling.h"
#include "gem/i915_gem_object.h"
#include "i915_getparam.h"
#include "i915_driver.h"
#include "i915_drm_client.h"
#include "i915_file_private.h"
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_ioctl.h>
#include <uapi/drm/i915_drm.h>

/* ---- the driver (i915_driver.c 1030-1072, 1812-1938) ------------------------------ */
static int i915_driver_open(struct drm_device *dev, struct drm_file *file)
{
    struct drm_i915_private *i915 = to_i915(dev);
    int ret;

    ret = i915_gem_open(i915, file);
    if (ret)
        return ret;

    return 0;
}
static void i915_driver_postclose(struct drm_device *dev, struct drm_file *file)
{
    struct drm_i915_file_private *file_priv = file->driver_priv;

    i915_gem_context_close(file);
    i915_drm_client_put(file_priv->client);

    kfree_rcu(file_priv, rcu);

    /* Catch up with all the deferred frees from "this" client */
    i915_gem_flush_free_objects(to_i915(dev));
}
static const struct file_operations i915_driver_fops = {
    .owner = THIS_MODULE,
    .open = drm_open,
    .release = drm_release_noglobal,
    .unlocked_ioctl = drm_ioctl,
    .poll = drm_poll,
    .read = drm_read,
    .llseek = noop_llseek,
};
static int i915_gem_reject_pin_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    return -ENODEV;
}
static const struct drm_ioctl_desc i915_ioctls[] = {
    DRM_IOCTL_DEF_DRV(I915_INIT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_FLUSH, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_FLIP, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_BATCHBUFFER, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_IRQ_EMIT, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_IRQ_WAIT, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_GETPARAM, i915_getparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_SETPARAM, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_ALLOC, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_FREE, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_INIT_HEAP, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_CMDBUFFER, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_DESTROY_HEAP,  drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_SET_VBLANK_PIPE,  drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GET_VBLANK_PIPE,  drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_VBLANK_SWAP, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_HWS_ADDR, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_INIT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_EXECBUFFER, drm_invalid_op, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_GEM_EXECBUFFER2_WR, i915_gem_execbuffer2_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_PIN, i915_gem_reject_pin_ioctl, DRM_AUTH|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_UNPIN, i915_gem_reject_pin_ioctl, DRM_AUTH|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_BUSY, i915_gem_busy_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_CACHING, i915_gem_set_caching_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_CACHING, i915_gem_get_caching_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_THROTTLE, i915_gem_throttle_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_ENTERVT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_LEAVEVT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_CREATE, i915_gem_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CREATE_EXT, i915_gem_create_ext_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_PREAD, i915_gem_pread_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_PWRITE, i915_gem_pwrite_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_MMAP, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_MMAP_OFFSET, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_DOMAIN, i915_gem_set_domain_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SW_FINISH, i915_gem_sw_finish_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_TILING, i915_gem_set_tiling_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_TILING, i915_gem_get_tiling_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_APERTURE, i915_gem_get_aperture_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GET_PIPE_FROM_CRTC_ID, NULL, 0),
    DRM_IOCTL_DEF_DRV(I915_GEM_MADVISE, i915_gem_madvise_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_OVERLAY_PUT_IMAGE, NULL, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_OVERLAY_ATTRS, NULL, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_SET_SPRITE_COLORKEY, NULL, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_GET_SPRITE_COLORKEY, drm_noop, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_GEM_WAIT, i915_gem_wait_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_CREATE_EXT, i915_gem_context_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_DESTROY, i915_gem_context_destroy_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_REG_READ, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GET_RESET_STATS, i915_gem_context_reset_stats_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_USERPTR, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_GETPARAM, i915_gem_context_getparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_SETPARAM, i915_gem_context_setparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_OPEN, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_ADD_CONFIG, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_REMOVE_CONFIG, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_QUERY, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_VM_CREATE, i915_gem_vm_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_VM_DESTROY, i915_gem_vm_destroy_ioctl, DRM_RENDER_ALLOW),
};
#define DRIVER_MAJOR 1
#define DRIVER_MINOR 6
#define DRIVER_PATCHLEVEL 0
const struct drm_driver ciuki_i915_drm_driver = {
    .driver_features = DRIVER_GEM | DRIVER_RENDER,
    .open = i915_driver_open,
    .postclose = i915_driver_postclose,
    .ioctls = i915_ioctls,
    .num_ioctls = ARRAY_SIZE(i915_ioctls),
    .fops = &i915_driver_fops,
    .name = DRIVER_NAME,
    .desc = DRIVER_DESC,
    .date = DRIVER_DATE,
    .major = DRIVER_MAJOR,
    .minor = DRIVER_MINOR,
    .patchlevel = DRIVER_PATCHLEVEL,
};

/* ---- the module record and its probe/remove glue --------------------------------- */
static struct i915_port the_port;

static int i915_module_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{
    struct i915_port *p = ciuki_i915_current;
    (void)owner;
    if (!p) return -ENODEV;
    p->ldev = ldev;
    p->probe_state = CIUKI_I915_PROBE_ENTERED;
    int err = ciuki_i915_probe(p, linuxdrm_parent_device(ldev));
    if (!err) {
        err = drm_dev_register(&p->i915->drm, 0);
        if (!err) p->registered = true;
    }
    if (err) ciuki_i915_teardown(p);
    p->probe_error = err;
    p->probe_state = CIUKI_I915_PROBE_RETURNED;
    return err;
}
static void i915_module_remove(struct linuxdrm_device *ldev)
{
    struct i915_port *p = ciuki_i915_current;
    (void)ldev;
    if (!p) return;
    if (p->registered) { drm_dev_unregister(&p->i915->drm); p->registered = false; }
    ciuki_i915_teardown(p);
}
/* Gen2 is served by the classic Mesa 7.11.2 i915 driver (registry id 15,
 * sdk/mesa/drivers/i915/wire.h CM_I915_DRIVER_ID), gen3 by the Gallium i915
 * driver (CG_FAMILY_I915, 14: sdk/gallium/ciuki_gallium.h), except the
 * E7221 (round 6, lead decision): Mesa 21.3.9's Gallium i915 does not list
 * it (i915_screen.c 661-682), Mesa 7.11.2's classic i915 driver does
 * (intel_chipset.h PCI_CHIP_E7221_G 39, IS_915 113; intel_context.c 95-96
 * "E7221G (i915)"; intel_screen.c 507-511 creates its i915 context), so it
 * is served by the classic driver's i915 context, on the gen3 hardware
 * paths of this module (classic_client). */
#define CIUKI_I915_FAMILY_GEN2 15u
#define CIUKI_I915_FAMILY_GEN3 14u
#define I915_SERVICES (LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_IRQ)
static const struct linuxdrm_module i915_gen2_module = {
    .name = "i915", .family = CIUKI_I915_FAMILY_GEN2, .driver = &ciuki_i915_drm_driver, .firmware = NULL,
    .services = I915_SERVICES, .probe = i915_module_probe, .remove = i915_module_remove,
};
static const struct linuxdrm_module i915_gen3_module = {
    .name = "i915", .family = CIUKI_I915_FAMILY_GEN3, .driver = &ciuki_i915_drm_driver, .firmware = NULL,
    .services = I915_SERVICES, .probe = i915_module_probe, .remove = i915_module_remove,
};
/* Gen2 PCI IDs of the upstream table (i915_pci.c INTEL_I830_IDS ..
 * INTEL_I865G_IDS, include/drm/i915_pciids.h; 0x358e admitted as upstream,
 * round 3 decision 4). */
static bool gen2_id(uint16_t id)
{
    return id == 0x3577 || id == 0x2562 || id == 0x3582 || id == 0x358e || id == 0x2572;
}
/* Gen3: every gen3 chip of the baseline period the upstream table lists
 * (round 4 lead decision 3; round 5: admission follows upstream, E7221 and
 * 945GME included): i915_pci.c INTEL_I915G_IDS (915G 0x2582, E7221 0x258a),
 * INTEL_I915GM_IDS (0x2592), INTEL_I945G_IDS (0x2772), INTEL_I945GM_IDS
 * (945GM 0x27a2, 945GME 0x27ae), include/drm/i915_pciids.h 71-83. G33 and
 * Pineview (2007 on) stay outside the baseline (decision 3). */
static bool gen3_id(uint16_t id)
{
    return id == 0x2582 || id == 0x258a || id == 0x2592 || id == 0x2772 || id == 0x27a2 || id == 0x27ae;
}
/* The chips whose client is the classic Mesa 7.11.2 i915 driver: gen2 and
 * the E7221 (above). */
static bool classic_client(uint16_t id) { return gen2_id(id) || id == 0x258a; }

/* The GT pins at create, each with i915_ggtt_pin, which retries an
 * -ENOSPC for ever ("Unlike i915_vma_pin, we don't take no for an
 * answer!", i915_vma.c 1580-1603): the 16 KiB ring, the status page, the
 * 256 KiB gen2 scratch (gt/intel_gt.c 650-656) and the verifier's 256 KiB
 * shadow pool, with the colour guard pages beside the balloons
 * (gt/intel_ggtt.c 94-98). A leased window or page budget below this is
 * refused here, before any upstream code runs. */
#define CIUKI_I915_WINDOW_MIN 256u
int i915_port_create(const struct i915_port_io *io, const struct i915_port_config *cfg, struct i915_port **out)
{
    if (cfg && ((cfg->gtt_count && cfg->gtt_count < CIUKI_I915_WINDOW_MIN) ||
                (cfg->ram_pages && cfg->ram_pages < CIUKI_I915_WINDOW_MIN)))
        return -ENOSPC;
    if (!io || !cfg || !out || !io->mmio_read || !io->mmio_write || !io->pci_read || !io->pte_read || !io->pte_write ||
        !io->wbinvd || !io->clflush || !io->valid || !cfg->gtt_count || !cfg->ram_pages ||
        !cfg->mmio_bus || !cfg->aperture_bytes || !cfg->aperture_bus ||
        (u64)cfg->gtt_first + cfg->gtt_count > cfg->aperture_bytes / PAGE_SIZE ||
        cfg->ram_pages > (UINT_MAX >> PAGE_SHIFT)) return -EINVAL;
    *out = NULL;
    if (!gen2_id(cfg->pci_device) && !gen3_id(cfg->pci_device)) return -ENODEV;
    if (ciuki_i915_current) return -EBUSY;
    struct i915_port *p = &the_port;
    memset(p, 0, sizeof(*p));
    p->io = *io;
    p->cfg = *cfg;
    p->stats.window_pages = cfg->gtt_count;
    p->stats.ram_pages = cfg->ram_pages;
    ciuki_i915_current = p;
    /* The window the owner leased: unused entries only (its own adoption
     * rule), kept to be put back at destroy. The table is the platform's
     * allocation, outside the layer (it outlives a quarantined device). */
    struct linuxdrm_owner owner = {
        .size = sizeof(owner), .name = "0000:00:02.0", .vendor = PCI_VENDOR_ID_INTEL, .device = cfg->pci_device,
        .subsystem_vendor = cfg->subsystem_vendor, .subsystem_device = cfg->subsystem_device,
        .revision = cfg->revision, .bus = 0, .slot = 2, .function = 0, .pci_class = PCI_CLASS_DISPLAY_VGA << 8,
        .irq = 0,                                   /* polled: GEN2_IER is never written (glue.c) */
        .ram_budget = cfg->ram_pages << PAGE_SHIFT,
    };
    bool gen3 = cfg->gtt_bus != 0;
    owner.bar[gen3 ? 0 : 1] = cfg->mmio_bus; owner.bar_bytes[gen3 ? 0 : 1] = CIUKI_I915_MMIO_BYTES;
    owner.bar[gen3 ? 2 : 0] = cfg->aperture_bus; owner.bar_bytes[gen3 ? 2 : 0] = cfg->aperture_bytes;
    if (gen3) { owner.bar[3] = cfg->gtt_bus; owner.bar_bytes[3] = cfg->aperture_bytes / 1024; }
    int err = linuxdrm_bind(classic_client(cfg->pci_device) ? &i915_gen2_module : &i915_gen3_module, &owner, &p->ldev);
    if (err) {
        if (p->probe_state == CIUKI_I915_PROBE_ENTERED) {
            /* The probe never returned (an upstream BUG or a hung wait
             * unwound it): the layer keeps the device quarantined and
             * retained (gpu-platform-complete.md section 6); the port
             * record stays (stats), the hardware state is unproven. */
            ciuki_i915_log("[i915] create failed (%d): the probe was unwound, the device is quarantined\n", err);
            p->abandoned = true;
            p->ldev = NULL;
            *out = p;
            return -EIO;
        }
        /* A bounded failure: the probe glue ran the upstream teardown and
         * the layer released the bind. After a gate fault no request had
         * started on the hardware (the TAIL gate), so nothing is retained;
         * the caller learns of the fault as -EIO. */
        if (p->fault) {
            ciuki_i915_log("[i915] create failed (%d) after a gate fault: %s\n", err, p->fault);
            err = -EIO;
        }
        p->ldev = NULL;
        ciuki_i915_current = NULL;
        return err;
    }
    *out = p;
    return 0;
}

struct linuxdrm_device *i915_port_device(const struct i915_port *p) { return p ? p->ldev : NULL; }

static int run(struct i915_port *p, int (*fn)(void *), void *arg)
{
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(fn, arg);
    return e == -ETIMEDOUT ? -EIO : e;
}

int i915_port_pread(struct linuxdrm_file *f, uint32_t handle, uint64_t offset, uint64_t bytes, uint64_t to,
                    const struct linuxdrm_user *user)
{
    struct drm_i915_gem_pread pr = { .handle = handle, .offset = offset, .size = bytes, .data_ptr = to };
    return linuxdrm_ioctl(f, DRM_IOCTL_I915_GEM_PREAD, &pr, sizeof(pr), (linuxdrm_u64)(uintptr_t)&pr, user);
}

/* ---- round 7: GTT_COPY, the fenced GTT view of an object (i915_port.h) ----
 * Upstream clients read and write a tiled object through
 * drm_intel_gem_bo_map_gtt: a CPU mapping of the aperture whose fault
 * handler (gem/i915_gem_mman.c vm_fault_gtt 293-, i915_vma_pin_fence 392)
 * pins the object mappable with a fence register, so the fence turns the linear CPU
 * addresses into the tiled, swizzled layout the GPU uses. No CiukiOS client
 * maps the aperture (contract 4.3), and Linux's PREAD/PWRITE move raw bytes
 * ("pread/pwrite currently are reading and writing from the CPU perspective,
 * requiring manual detiling by the client", i915_gem.c 776-781; for a tiled
 * object they never take the fenced GTT path: i915_gem_gtt_prepare 324). So
 * the kernel performs the fence's address translation for the copy, on the
 * object's own pages, with the module's own geometry and swizzle:
 *  - X tiles are tile_width bytes by tile_height rows, row-major inside the
 *    tile, the tiles of one tile row side by side: 128 x 16 on gen2 (Linux
 *    gem/i915_gem_tiling.c i915_tiling_ok 148-153: tile_width 128 for GRAPHICS_VER 2; libdrm 2.4.33
 *    drm_intel_gem_bo_alloc_tiled height alignment 16; xf86-video-intel
 *    2.21.15 sna/kgem.c kgem_get_tile_size 128 x 16 = 2048 below gen 030),
 *    512 x 8 on gen3 (the same sources: 512, 8, 4096);
 *  - the bit-6 swizzle the module detected (ggtt->bit_6_swizzle_x,
 *    gt/intel_ggtt_fencing.c detect_bit_6_swizzle 570-738: none on gen2 (626-632) and
 *    single or asymmetric channels; bits 9/10, 9/10/11 or 9/10/17 on dual
 *    interleaved 9xx memory, 666-735), bit 17 from the page's physical address as
 *    Linux's own bit-17 handling takes it (gt/intel_ggtt_fencing.c
 *    i915_gem_object_do_bit_17_swizzle 776-798: page_to_phys(page) >> 17);
 *  - bytes of the view beyond the object (the fence covers a power-of-two
 *    region, the rest of the vma node maps the scratch page) read as zero and
 *    are not written;
 *  - Y tiling: -EOPNOTSUPP (no upstream client of these chips allocates Y
 *    objects: Mesa 7.11.2 intel_mipmap_tree.c 124-130 and intel_fbo.c
 *    162-172 ask X below gen 4; Mesa 21.3.9's Gallium i915 asks Y only
 *    without I915_USE_BLITTER, whose default is on: i915_debug.c 54).
 * Locking, waits and cache maintenance are i915_gem_shmem_pread/pwrite's
 * (i915_gem.c 227-277, 651-708) and the ioctls' waits (pread: interruptible;
 * pwrite: all fences). */
struct gtt_copy_args {
    struct linuxdrm_file *f;
    u32 handle;
    u64 offset, bytes, data;
    bool write;
    const struct linuxdrm_user *user;
};
#define GTT_COPY_CHUNK 64u          /* the swizzle's granule: bit 6 moves whole 64-byte halves */
#define GTT_COPY_BOUNCE 4096u
static u8 gtt_bounce[GTT_COPY_BOUNCE];
/* The object byte of view byte L: the tiled address before the swizzle. */
static u64 gtt_tiled(u64 l, u32 stride, u32 tw, u32 th)
{
    u64 y = div_u64(l, stride);
    u32 xb = (u32)(l - y * stride);
    u64 band = div_u64(y, th);
    u32 row = (u32)(y - band * th);
    return band * stride * th + (u64)(xb / tw) * tw * th + (u64)row * tw + xb % tw;
}
static u32 gtt_swizzle(u32 mode, u64 address, phys_addr_t phys)
{
    u64 a = address;
    u32 b9 = (a >> 9) & 1, b10 = (a >> 10) & 1, b11 = (a >> 11) & 1, b17 = (u32)((phys >> 17) & 1);
    switch (mode) {
    case I915_BIT_6_SWIZZLE_9: return b9 << 6;
    case I915_BIT_6_SWIZZLE_9_10: return (b9 ^ b10) << 6;
    case I915_BIT_6_SWIZZLE_9_11: return (b9 ^ b11) << 6;
    case I915_BIT_6_SWIZZLE_9_10_11: return (b9 ^ b10 ^ b11) << 6;
    case I915_BIT_6_SWIZZLE_9_17: return (b9 ^ b17) << 6;
    case I915_BIT_6_SWIZZLE_9_10_17: return (b9 ^ b10 ^ b17) << 6;
    default: return 0;
    }
}
static int gtt_copy_fn(void *arg)
{
    struct gtt_copy_args *a = arg;
    struct drm_file *file = linuxdrm_drm_file(a->f);
    struct drm_i915_gem_object *obj = file ? i915_gem_object_lookup(file, a->handle) : NULL;
    if (!obj) return -ENOENT;
    struct drm_i915_private *i915 = to_i915(obj->base.dev);
    unsigned int tiling = i915_gem_object_get_tiling(obj), stride = i915_gem_object_get_stride(obj);
    unsigned int needs_clflush = 0;
    u32 tw = 0, th = 0, mode = I915_BIT_6_SWIZZLE_NONE;
    int ret = -EINVAL;
    if (range_overflows_t(u64, a->offset, a->bytes, obj->base.size) ||
        (a->write && i915_gem_object_is_readonly(obj)))
        goto out;
    ret = -ENODEV;
    if (!i915_gem_object_has_struct_page(obj)) goto out;
    if (tiling == I915_TILING_X) {
        ret = -EOPNOTSUPP;
        if (i915->gem_quirks & GEM_QUIRK_PIN_SWIZZLED_PAGES) {
            ciuki_i915_log("[i915] GTT_COPY: the machine's bit-6 swizzle is unknown (MCHBAR unreadable)\n");
            goto out;
        }
        tw = GRAPHICS_VER(i915) == 2 ? 128u : 512u;
        th = GRAPHICS_VER(i915) == 2 ? 16u : 8u;
        mode = GRAPHICS_VER(i915) == 2 ? I915_BIT_6_SWIZZLE_NONE : to_gt(i915)->ggtt->bit_6_swizzle_x;
        ret = -EINVAL;
        if (!stride || stride % tw) goto out;        /* i915_tiling_ok refuses it: never set */
    } else if (tiling != I915_TILING_NONE) {
        ret = -EOPNOTSUPP;
        goto out;
    }
    ret = i915_gem_object_wait(obj, I915_WAIT_INTERRUPTIBLE | (a->write ? I915_WAIT_ALL : 0), MAX_SCHEDULE_TIMEOUT);
    if (ret) goto out;
    ret = i915_gem_object_lock_interruptible(obj, NULL);
    if (ret) goto out;
    ret = i915_gem_object_pin_pages(obj);
    if (ret) { i915_gem_object_unlock(obj); goto out; }
    ret = a->write ? i915_gem_object_prepare_write(obj, &needs_clflush) : i915_gem_object_prepare_read(obj, &needs_clflush);
    if (ret) { i915_gem_object_unpin_pages(obj); i915_gem_object_unlock(obj); goto out; }
    i915_gem_object_finish_access(obj);
    i915_gem_object_unlock(obj);
    for (u64 done = 0; !ret && done < a->bytes;) {
        u32 span = (u32)min_t(u64, a->bytes - done, GTT_COPY_BOUNCE);
        if (a->write) ret = a->user->read(a->user->ctx, gtt_bounce, a->data + done, span);
        for (u32 k = 0; !ret && k < span;) {
            u64 l = a->offset + done + k;
            u32 n = min_t(u32, span - k, GTT_COPY_CHUNK - (u32)(l & (GTT_COPY_CHUNK - 1)));
            u64 t = tiling == I915_TILING_NONE ? l : gtt_tiled(l, stride, tw, th);
            if (t >= obj->base.size) {                   /* the scratch page of the fence region */
                if (!a->write) memset(gtt_bounce + k, 0, n);
                k += n;
                continue;
            }
            if (tiling == I915_TILING_NONE) n = min_t(u32, n, PAGE_SIZE - (u32)(t & ~PAGE_MASK));
            struct page *page = i915_gem_object_get_page(obj, (unsigned long)(t >> PAGE_SHIFT));
            if (mode != I915_BIT_6_SWIZZLE_NONE) t ^= gtt_swizzle(mode, t, page_to_phys(page));
            u8 *vaddr = (u8 *)kmap(page) + (t & ~PAGE_MASK);
            if (a->write) {
                if (needs_clflush & CLFLUSH_BEFORE) drm_clflush_virt_range(vaddr, n);
                memcpy(vaddr, gtt_bounce + k, n);
                if (needs_clflush & CLFLUSH_AFTER) drm_clflush_virt_range(vaddr, n);
            } else {
                if (needs_clflush) drm_clflush_virt_range(vaddr, n);
                memcpy(gtt_bounce + k, vaddr, n);
            }
            kunmap(page);
            k += n;
        }
        if (!ret && !a->write) ret = a->user->write(a->user->ctx, a->data + done, gtt_bounce, span);
        if (ret) ret = -EFAULT;
        done += span;
    }
    if (a->write) i915_gem_object_flush_frontbuffer(obj, ORIGIN_CPU);
    i915_gem_object_unpin_pages(obj);
    if (!ret && ciuki_i915_current) {
        ciuki_i915_current->stats.gtt_copies++;
        if (tiling != I915_TILING_NONE) ciuki_i915_current->stats.gtt_tiled_bytes += (u32)a->bytes;
    }
out:
    i915_gem_object_put(obj);
    return ret;
}
int i915_port_gtt_copy(struct linuxdrm_file *f, uint32_t handle, uint64_t offset, uint64_t bytes, uint64_t data,
                       bool write, const struct linuxdrm_user *user)
{
    struct i915_port *p = ciuki_i915_current;
    if (!f || !user || !bytes) return -EINVAL;
    struct gtt_copy_args a = { f, handle, offset, bytes, data, write, user };
    return run(p, gtt_copy_fn, &a);
}

int i915_port_poll(struct i915_port *p)
{
    if (!p || !p->ldev) return -EINVAL;
    if (p->abandoned) return -EIO;
    int e = linuxdrm_poll(p->ldev);
    if (!e && p->fault) e = -EIO;
    return e;
}

/* The engine is proven idle at the last TAIL it was given: the upstream
 * wait for idle (gt/intel_gt.c intel_gt_wait_for_idle, 100 ms); after a
 * gate fault (a refused TAIL) the requests it carried never reached the
 * hardware, so the proof is the ring stopped at its last accepted TAIL. */
static int idle_fn(void *arg)
{
    struct i915_port *p = arg;
    if (!p->gt_init) return 0;
    struct intel_gt *gt = to_gt(p->i915);
    bool idle = p->fault ? ciuki_i915_engine_stopped(p) : intel_gt_wait_for_idle(gt, (long)msecs_to_jiffies(100)) == 0;
    return idle ? 0 : -EBUSY;
}
int i915_port_destroy(struct i915_port *p)
{
    if (!p) return 0;
    if (p->abandoned) return -EIO;
    if (!p->io.valid(p->io.ctx)) return -ENODEV;   /* lease lost: i915_port_abandon */
    int e = run(p, idle_fn, p);
    if (e == -EBUSY) {
        ciuki_i915_log("[i915] destroy refused: the engine is not idle; everything is kept\n");
        return -EBUSY;
    }
    if (e) return -EIO;
    bool faulted = p->fault != NULL;
    e = linuxdrm_unbind(p->ldev);
    if (e == -EBUSY) return -EBUSY;                 /* a file is still open */
    if (e) return -EIO;                             /* quarantined during the teardown: retained */
    if (ciuki_i915_pages_held())
        ciuki_i915_log("[i915] destroy: %u pages in %u runs left after the teardown\n", ciuki_i915_pages_held(),
                       ciuki_i915_runs_held());
    ciuki_i915_current = NULL;
    p->ldev = NULL;
    return faulted ? -EIO : 0;
}

/* A lost lease: the gate refuses every access from now on (glue.c
 * p->abandoned), and the device is quarantined by an unwound layer
 * operation (BUG(): the layer's quarantine, gpu-platform-complete.md
 * section 6), so no Linux code of the module runs again and everything it
 * allocated stays retained. */
static int abandon_fn(void *arg)
{
    (void)arg;
    ciuki_i915_log("[i915] the lease was revoked: the device is quarantined\n");
    BUG();
    return 0;
}
int i915_port_abandon(struct i915_port *p)
{
    if (!p) return 0;
    if (p->io.valid(p->io.ctx) && !p->abandoned) return -EBUSY;
    if (!p->abandoned) {
        p->abandoned = true;
        if (p->ldev && !linuxdrm_quarantined(p->ldev)) (void)linuxdrm_call(abandon_fn, p);
    }
    return 0;
}

void i915_port_stats(const struct i915_port *p, struct i915_port_stats *out)
{
    if (!p || !out) return;
    *out = p->stats;
    struct linuxdrm_stats ls;
    linuxdrm_get_stats(p->ldev, &ls);
    out->layer_bugs = ls.bugs;
    out->layer_hangs = ls.hangs;
    out->quarantined = p->ldev ? (uint32_t)linuxdrm_quarantined(p->ldev) : 0;
    out->files = ls.files_open;
    out->ioctls = (uint32_t)ls.ioctls;
    if (p->i915 && p->gt_init && !p->abandoned) {
        struct intel_engine_cs *engine = to_gt(p->i915)->engine[RCS0];
        if (engine && engine->legacy.timeline) out->seqno = engine->legacy.timeline->seqno;
    }
}
