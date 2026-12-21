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
 * DRIVER_SYNCOBJ and PRIME (refused by the layer, doc 4.2). Every ioctl
 * entry has upstream's handler and flags (fx-intelops round 2: REG_READ,
 * the PERF ioctls and QUERY from the compiled i915_ioctl.c, i915_perf.c and
 * i915_query.c; the overlay ioctls since fx-intelops round 2 of 2026-12-03,
 * display/intel_overlay.c). Round 11 (port plan P4a, contract section 22):
 * DRIVER_MODESET/DRIVER_ATOMIC, the dumb buffers, the lastclose fbdev
 * restore and the display ioctls are upstream's; the module is the family's
 * mode provider (gpu-platform-complete.md D3: LINUXDRM_KMS_PROVIDER) when
 * the owner lends the display (cfg.display), and a device without display
 * otherwise (probe.c). Round 8:
 * the mmap file operation (i915_gem_mmap) and the GEM_MMAP/MMAP_OFFSET
 * (= MMAP_GTT) ioctls are upstream's (gem/i915_gem_mman.c): a client maps an
 * object's mmap offset through the layer's client mappings (linuxdrm/map.c,
 * the adapter's MAP), the GTT fault handler pins the object mappable with
 * a fence register and inserts the aperture frames, write-combined, which
 * the layer admits inside the window this owner lent (owner.vram_first/
 * vram_bytes, gpu-platform-complete.md 16.5: D2 amended). USERPTR is
 * upstream's too (gem/i915_gem_userptr.c with CONFIG_MMU_NOTIFIER, on the
 * layer's interval notifiers and pinned user pages).
 *
 * Every other seam function runs its Linux code as one layer operation
 * (linuxdrm_call: entry frame, BUG/hang unwinding, deferred work at its
 * end); a quarantined device answers -EIO before any Linux code runs. */
#include "port.h"
#include "gt/intel_gt.h"
#include "gt/intel_gt_pm.h"
#include "gt/intel_reset.h"
#include "gem/i915_gem_context.h"
#include "gem/i915_gem_ioctls.h"
#include "gem/i915_gem_mman.h"
#include "gem/i915_gem_create.h"
#include "gem/i915_gem_domain.h"
#include "gem/i915_gem_tiling.h"
#include "gem/i915_gem_object.h"
#include "i915_getparam.h"
#include "i915_ioctl.h"
#include "i915_perf.h"
#include "i915_query.h"
#include "i915_driver.h"
#include "i915_irq.h"
#include "i915_drm_client.h"
#include "i915_file_private.h"
#include "display/intel_display.h"
#include "display/intel_fbdev.h"
#include "display/intel_sprite.h"
#include "display/intel_overlay.h"
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_ioctl.h>
#include <uapi/drm/i915_drm.h>

/* ---- the driver (i915_driver.c 1030-1072, 1812-1938) ------------------------------ */
static int i915_driver_open(struct drm_device *dev, struct drm_file *file)
{
    struct drm_i915_private *i915 = to_i915(dev);
    int ret;

    /* Round 11 (contract 22.2 P4.7a): while the firmware has the display
     * no file is opened (a primary one would become the DRM master of a
     * display the module does not drive). CiukiOS glue, not upstream's. */
    if (ciuki_i915_handover_refuses(ciuki_i915_current))
        return -EBUSY;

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
/* i915_driver.c 1054-1059 (vga_switcheroo_process_delayed_switch: no
 * switcheroo). */
static void i915_driver_lastclose(struct drm_device *dev)
{
    intel_fbdev_restore_mode(dev);
}
/* Round 11 (contract 22.2 P4.7a; display.c "the DOS/firmware hand-over"):
 * i915_driver_fops' unlocked_ioctl is drm_ioctl (i915_driver.c 1816).
 * While the firmware has the display no request of a client runs: Linux's
 * processes are frozen then; here a request the owner dispatched anyway is
 * refused whole, so no file sets the DRM master, submits or unbinds
 * anything under the firmware. CiukiOS glue, not upstream's. */
static long i915_driver_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    if (ciuki_i915_handover_refuses(ciuki_i915_current)) return -EBUSY;
    /* A DOS hand-back is not Linux's D3-cold power cycle. Keep the lead's
     * boot-long render failure even if upstream's resume sanitizes GT state.
     * KMS, object cleanup and the CPU console remain usable. */
    if (ciuki_i915_current->render_wedged &&
        (cmd == DRM_IOCTL_I915_GEM_EXECBUFFER || cmd == DRM_IOCTL_I915_GEM_EXECBUFFER2 ||
         cmd == DRM_IOCTL_I915_GEM_EXECBUFFER2_WR)) return -EIO;
    return drm_ioctl(filp, cmd, arg);
}
static const struct file_operations i915_driver_fops = {
    .owner = THIS_MODULE,
    .open = drm_open,
    .release = drm_release_noglobal,
    .unlocked_ioctl = i915_driver_ioctl,
    .mmap = i915_gem_mmap,                  /* round 8 */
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
    DRM_IOCTL_DEF_DRV(I915_GEM_MMAP, i915_gem_mmap_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_MMAP_OFFSET, i915_gem_mmap_offset_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_DOMAIN, i915_gem_set_domain_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SW_FINISH, i915_gem_sw_finish_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_TILING, i915_gem_set_tiling_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_TILING, i915_gem_get_tiling_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_APERTURE, i915_gem_get_aperture_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GET_PIPE_FROM_CRTC_ID, intel_get_pipe_from_crtc_id_ioctl, 0),
    DRM_IOCTL_DEF_DRV(I915_GEM_MADVISE, i915_gem_madvise_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_OVERLAY_PUT_IMAGE, intel_overlay_put_image_ioctl, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_OVERLAY_ATTRS, intel_overlay_attrs_ioctl, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_SET_SPRITE_COLORKEY, intel_sprite_set_colorkey_ioctl, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_GET_SPRITE_COLORKEY, drm_noop, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_GEM_WAIT, i915_gem_wait_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_CREATE_EXT, i915_gem_context_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_DESTROY, i915_gem_context_destroy_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_REG_READ, i915_reg_read_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GET_RESET_STATS, i915_gem_context_reset_stats_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_USERPTR, i915_gem_userptr_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_GETPARAM, i915_gem_context_getparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_SETPARAM, i915_gem_context_setparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_OPEN, i915_perf_open_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_ADD_CONFIG, i915_perf_add_config_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_REMOVE_CONFIG, i915_perf_remove_config_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_QUERY, i915_query_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_VM_CREATE, i915_gem_vm_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_VM_DESTROY, i915_gem_vm_destroy_ioctl, DRM_RENDER_ALLOW),
};
#define DRIVER_MAJOR 1
#define DRIVER_MINOR 6
#define DRIVER_PATCHLEVEL 0
const struct drm_driver ciuki_i915_drm_driver = {
    /* Round 11: DRIVER_MODESET | DRIVER_ATOMIC as upstream (1917); the
     * probe clears DRIVER_ATOMIC before ILK and both for a device without
     * display (probe.c). */
    .driver_features = DRIVER_GEM | DRIVER_RENDER | DRIVER_MODESET | DRIVER_ATOMIC,
    .open = i915_driver_open,
    .lastclose = i915_driver_lastclose,
    .postclose = i915_driver_postclose,
    .dumb_create = i915_gem_dumb_create,
    .dumb_map_offset = i915_gem_dumb_mmap_offset,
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
        if (!err) {
            p->registered = true;
            /* fx-intelops round 2: i915_driver_register 747, after the
             * device is exposed (nothing to expose on gen2/gen3: perf->i915
             * stays NULL, i915_perf_init). */
            i915_perf_register(p->i915);
            /* Round 11: i915_driver_register 745-750 (output polling,
             * power domains enabled). */
            if (ciuki_i915_has_display(p)) ciuki_i915_display_register(p);
        }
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
    /* Round 11: i915_driver_unregister 775-787: the display first (polling
     * off, every CRTC off: drm_atomic_helper_shutdown), then the device. */
    ciuki_i915_display_unregister(p);
    if (p->registered) {
        i915_perf_unregister(p->i915);    /* fx-intelops round 2: i915_driver_unregister 784 */
        drm_dev_unregister(&p->i915->drm);
        p->registered = false;
    }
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
/* Round 11: the KMS object core and vblank (LINUXDRM_SVC_KMS, _VBLANK) with
 * the D3 policy of this family: the DDX release (xf86-video-intel 2.21.15)
 * requires KMS, so the module is the mode provider. A device bound without
 * display has no DRIVER_MODESET and the layer drops the policy to none
 * (linuxdrm/kms.c ldrm_kms_bind). */
#define I915_SERVICES (LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_IRQ | LINUXDRM_SVC_KMS | LINUXDRM_SVC_VBLANK)
static const struct linuxdrm_module i915_gen2_module = {
    .name = "i915", .family = CIUKI_I915_FAMILY_GEN2, .driver = &ciuki_i915_drm_driver, .firmware = NULL,
    .services = I915_SERVICES, .probe = i915_module_probe, .remove = i915_module_remove,
    .kms = LINUXDRM_KMS_PROVIDER,
};
static const struct linuxdrm_module i915_gen3_module = {
    .name = "i915", .family = CIUKI_I915_FAMILY_GEN3, .driver = &ciuki_i915_drm_driver, .firmware = NULL,
    .services = I915_SERVICES, .probe = i915_module_probe, .remove = i915_module_remove,
    .kms = LINUXDRM_KMS_PROVIDER,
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
static int operation_begin(void *ctx)
{
    struct i915_port *p = ctx;
    return p->io.console_enter ? p->io.console_enter(p->io.ctx) : 0;
}
static void operation_end(void *ctx, int error)
{
    struct i915_port *p = ctx;
    if (p->i915 && p->gt_init && !p->abandoned && p->stats.gpu_errors && intel_gt_is_wedged(to_gt(p->i915)))
        p->render_wedged = true;
    if (p->io.console_leave) p->io.console_leave(p->io.ctx, error);
}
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
    /* Round 11: the display comes with the whole GTT (i915_port.h). */
    if (cfg->display && (cfg->gtt_first || cfg->gtt_count != cfg->aperture_bytes / PAGE_SIZE || cfg->irq >= 16)) return -EINVAL;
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
        .irq = cfg->display ? cfg->irq : 0,
        .ram_budget = cfg->ram_pages << PAGE_SHIFT,
        .operation_begin = operation_begin,
        .operation_end = operation_end,
        .operation_ctx = p,
    };
    bool gen3 = cfg->gtt_bus != 0;
    owner.bar[gen3 ? 0 : 1] = cfg->mmio_bus; owner.bar_bytes[gen3 ? 0 : 1] = CIUKI_I915_MMIO_BYTES;
    owner.bar[gen3 ? 2 : 0] = cfg->aperture_bus; owner.bar_bytes[gen3 ? 2 : 0] = cfg->aperture_bytes;
    /* Round 8: the part of the aperture lent for 3D is the window (the GGTT
     * outside it is ballooned, so every mappable vma lies inside): the
     * layer maps a client's GTT fault frames only there, write-combined or
     * uncached (linuxdrm/map.c vram_frame; gpu-platform-complete.md 16.5).
     * The layer applies the range to each BAR; the only I/O frames the
     * module inserts are vm_fault_gtt's, ggtt->gmadr.start + node.start
     * (i915_gem_mman.c 397-401), so none is ever a register frame. */
    owner.vram_first = cfg->gtt_first << PAGE_SHIFT;
    owner.vram_bytes = cfg->gtt_count << PAGE_SHIFT;
    if (gen3) { owner.bar[3] = cfg->gtt_bus; owner.bar_bytes[3] = cfg->aperture_bytes / 1024; }
    /* Round 9 (P4): gem/i915_gem_stolen.c's region is the firmware's stolen
     * memory the owner decoded (present.c). */
    ciuki_i915_stolen_resource(cfg);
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
    /* Round 9 (P4): the present client of the initial plane object, when
     * the probe took the scanout over (present.c); without it PRESENT reads
     * through the GTT. */
    if (p->front || ciuki_i915_has_display(p)) {
        int pe = ciuki_i915_present_open(p);
        if (pe) ciuki_i915_log("[i915] present client: %d, the present reads through the GTT\n", pe);
    }
    *out = p;
    return 0;
}

struct linuxdrm_device *i915_port_device(const struct i915_port *p) { return p ? p->ldev : NULL; }

/* Linux's sysfs event consumers are native owner diagnostics here. Preserve
 * the original event ordering and payload; this is not a second recovery
 * state machine, and no notification revokes the display or GEM lifetime. */
int ciuki_i915_uevent(struct kobject *object, enum kobject_action action, char **env)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->i915 || p->abandoned) return -ENODEV;
    if (!p->i915->drm.primary || !p->i915->drm.primary->kdev ||
        object != &p->i915->drm.primary->kdev->kobj || action != KOBJ_CHANGE || !env)
        return 0;
    for (unsigned i = 0; env[i]; i++) {
        const char *event = env[i];
        if (!strcmp(event, "ERROR=1")) p->stats.gpu_errors++;
        else if (!strcmp(event, "RESET=1")) p->stats.gpu_resets++;
        else if (!strcmp(event, "ERROR=0")) p->stats.gpu_recovered++;
        else continue;
        ciuki_i915_log("[i915] gpu_event=%s\n", event);
        if (p->io.gpu_event) p->io.gpu_event(p->io.ctx, event);
    }
    return 0;
}

static int run(struct i915_port *p, int (*fn)(void *), void *arg)
{
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(fn, arg);
    return e == -ETIMEDOUT ? -EIO : e;
}

static int gpu_error_fn(void *arg)
{
    struct i915_port *p = arg;
    if (ciuki_i915_handover_refuses(p)) return -EBUSY;
    if (!p->gt_init || p->fault || !p->io.valid(p->io.ctx)) return -EIO;
    struct intel_gt *gt = to_gt(p->i915);
    if (p->render_wedged || intel_gt_is_wedged(gt)) return -EIO;
    intel_gt_handle_error(gt, ALL_ENGINES, I915_ERROR_CAPTURE, "native owner reported a GPU hang");
    return intel_gt_is_wedged(gt) ? -EIO : 0;
}
int i915_port_gpu_error(struct i915_port *p) { return run(p, gpu_error_fn, p); }

int i915_port_pread(struct linuxdrm_file *f, uint32_t handle, uint64_t offset, uint64_t bytes, uint64_t to,
                    const struct linuxdrm_user *user)
{
    struct drm_i915_gem_pread pr = { .handle = handle, .offset = offset, .size = bytes, .data_ptr = to };
    return linuxdrm_ioctl(f, DRM_IOCTL_I915_GEM_PREAD, &pr, sizeof(pr), (linuxdrm_u64)(uintptr_t)&pr, user);
}

/* ---- round 8: the present through the fenced GTT (i915_port.h) -----------
 * Round 7's GTT_COPY (a software fence emulation behind a private request)
 * is gone: a client reaches a tiled object as Linux does, through the GTT
 * mmap path (gem/i915_gem_mman.c, the layer's client mappings). The
 * present, the X server's DRI2 copy of the back buffer, reads the object
 * the same way from the kernel: the sequence of vm_fault_gtt
 * (i915_gem_mman.c 316-394: object lock under a ww context, pages pinned,
 * the object pinned PIN_MAPPABLE into the GGTT, i915_vma_pin_fence) after
 * the waits of a GTT read (i915_gem_object_wait, then
 * i915_gem_object_set_to_gtt_domain, as i915_gem_gtt_pread prepares its
 * GTT access, i915_gem.c 384-445), then the rows through the aperture,
 * which the owner maps write-combined for the read (io.aperture_map: on
 * hardware the fence register detiles and swizzles, as for a client's GTT
 * mapping; no software translation and no swizzle knowledge are needed, so
 * a machine whose swizzle Linux cannot detect presents correctly). An
 * untiled object needs no fence (i915_vma_pin_fence returns 0). */
struct present_args {
    struct linuxdrm_file *f;
    struct drm_gem_object *held;   /* fx-gpuhist round 25: a held object instead of the handle */
    u32 handle, pitch, row, rows, to_pitch;
    u64 offset, to;
    const struct linuxdrm_user *user;
};
static int present_fn(void *arg)
{
    struct present_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_file *file = a->held ? NULL : linuxdrm_drm_file(a->f);
    struct drm_i915_gem_object *obj = a->held ? i915_gem_object_get(to_intel_bo(a->held)) :
                                      file ? i915_gem_object_lookup(file, a->handle) : NULL;
    if (!obj) return -ENOENT;
    u64 span = (u64)(a->rows - 1) * a->pitch + a->row;
    struct i915_gem_ww_ctx ww;
    struct i915_vma *vma = NULL;
    bool fenced = false;
    int ret = -EINVAL;
    struct drm_i915_private *i915 = to_i915(obj->base.dev);
    struct i915_ggtt *ggtt = to_gt(i915)->ggtt;
    intel_wakeref_t wakeref;
    int srcu;
    if (!p || !p->io.aperture_map || !p->io.aperture_unmap) { ret = -EOPNOTSUPP; goto out; }
    if (range_overflows_t(u64, a->offset, span, obj->base.size)) goto out;
    ret = i915_gem_object_wait(obj, I915_WAIT_INTERRUPTIBLE, MAX_SCHEDULE_TIMEOUT);
    if (ret) goto out;
    wakeref = intel_runtime_pm_get(&i915->runtime_pm);
    i915_gem_ww_ctx_init(&ww, true);
retry:
    ret = i915_gem_object_lock(obj, &ww);
    if (ret) goto err_ww;
    ret = i915_gem_object_set_to_gtt_domain(obj, false);
    if (ret) goto err_ww;
    ret = intel_gt_reset_trylock(ggtt->vm.gt, &srcu);
    if (ret) goto err_ww;
    vma = i915_gem_object_ggtt_pin_ww(obj, &ww, NULL, 0, 0, PIN_MAPPABLE);
    if (IS_ERR(vma)) { ret = PTR_ERR(vma); vma = NULL; goto err_reset; }
    ret = i915_vma_pin_fence(vma);
    if (ret) goto err_unpin;
    fenced = vma->fence != NULL;
    {
        u64 at = vma->node.start + a->offset;
        const u8 *view = p->io.aperture_map(p->io.ctx, (u32)at, (u32)span);
        if (!view) ret = -ENOMEM;
        for (u32 y = 0; view && !ret && y < a->rows; y++)
            if (a->user->write(a->user->ctx, a->to + (u64)y * a->to_pitch, view + (u64)y * a->pitch, a->row)) ret = -EFAULT;
        if (view) p->io.aperture_unmap(p->io.ctx, view, (u32)span);
    }
    i915_vma_unpin_fence(vma);
err_unpin:
    __i915_vma_unpin(vma);
err_reset:
    intel_gt_reset_unlock(ggtt->vm.gt, srcu);
err_ww:
    if (ret == -EDEADLK) {
        ret = i915_gem_ww_ctx_backoff(&ww);
        if (!ret) goto retry;
    }
    i915_gem_ww_ctx_fini(&ww);
    intel_runtime_pm_put(&i915->runtime_pm, wakeref);
    if (!ret) {
        p->stats.gtt_presents++;
        if (fenced) p->stats.fenced_presents++;
    }
out:
    i915_gem_object_put(obj);
    return ret;
}
int i915_port_present_gtt(struct linuxdrm_file *f, uint32_t handle, uint64_t offset, uint32_t pitch, uint32_t row,
                          uint32_t rows, uint64_t to, uint32_t to_pitch, const struct linuxdrm_user *user)
{
    struct i915_port *p = ciuki_i915_current;
    if (!f || !user || !row || !rows || row > pitch) return -EINVAL;
    struct present_args a = { .f = f, .handle = handle, .pitch = pitch, .row = row, .rows = rows,
                              .to_pitch = to_pitch, .offset = offset, .to = to, .user = user };
    return run(p, present_fn, &a);
}
int i915_port_present_gtt_object(struct linuxdrm_file *f, struct drm_gem_object *obj, uint64_t offset, uint32_t pitch,
                                 uint32_t row, uint32_t rows, uint64_t to, uint32_t to_pitch,
                                 const struct linuxdrm_user *user)
{
    struct i915_port *p = ciuki_i915_current;
    if (!f || !obj || !user || !row || !rows || row > pitch) return -EINVAL;
    struct present_args a = { .f = f, .held = obj, .pitch = pitch, .row = row, .rows = rows,
                              .to_pitch = to_pitch, .offset = offset, .to = to, .user = user };
    return run(p, present_fn, &a);
}

int i915_port_poll(struct i915_port *p)
{
    if (!p || !p->ldev) return -EINVAL;
    if (p->abandoned) return -EIO;
    if (p->display_suspended) return 0; /* no dispatch while firmware owns it */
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
int i915_port_retire_ready(struct i915_port *p)
{
    if (!p) return 0;
    if (p->abandoned) return -EIO;
    if (!p->io.valid(p->io.ctx)) return -ENODEV;   /* lease lost: i915_port_abandon */
    if (linuxdrm_device_held(p->ldev)) return -EBUSY;
    /* A failed upstream gen3 reset can leave display interrupts disabled.
     * The saved-state commit then has outstanding flip completions: engine
     * idle alone cannot authorize removing its framebuffer or module. */
    if (p->display_irq && !intel_irqs_enabled(p->i915)) {
        ciuki_i915_log("[i915] destroy refused: display interrupt service is disabled; everything is kept\n");
        return -EBUSY;
    }
    int e = run(p, idle_fn, p);
    if (e == -EBUSY) {
        ciuki_i915_log("[i915] destroy refused: the engine is not idle; everything is kept\n");
        return -EBUSY;
    }
    if (e) return -EIO;
    return 0;
}
int i915_port_stop_ready(struct i915_port *p, struct linuxdrm_file *server)
{
    int e = i915_port_retire_ready(p);
    if (e || !p) return e;
    struct linuxdrm_stats stats;
    linuxdrm_get_stats(p->ldev, &stats);
    struct drm_file *file = server ? linuxdrm_drm_file(server) : NULL;
    if (server && (!file || file->minor->dev != &p->i915->drm)) return -EINVAL;
    if (stats.files_open > (server ? 1u : 0u) + (p->present_file ? 1u : 0u)) return -EBUSY;
    return 0;
}
int i915_port_destroy(struct i915_port *p)
{
    int e = i915_port_stop_ready(p, NULL);
    if (e || !p) return e;
    bool faulted = p->fault != NULL;
    ciuki_i915_present_close(p);                    /* round 9: the present client's file */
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
    /* fx-intelops round 2, addendum 2: the class devices are the layer's. */
    out->backlights = p->ldev ? ldrm_backlight_count(p->ldev) : 0;
    struct linuxdrm_stats ls;
    linuxdrm_get_stats(p->ldev, &ls);
    out->layer_bugs = ls.bugs;
    out->layer_hangs = ls.hangs;
    out->quarantined = p->ldev ? (uint32_t)linuxdrm_quarantined(p->ldev) : 0;
    out->files = ls.files_open;
    out->ioctls = (uint32_t)ls.ioctls;
    out->irq_mode = ls.irq_mode;
    /* Resident pagecache and physical DMA objects use the common page
     * service directly, in addition to the module's internal allocations. */
    if (p->ldev) {
        out->pages_used = ls.pages_live;
        out->pages_peak = ls.pages_peak;
        out->runs = ls.runs_live;
    }
    out->render_wedged = p->render_wedged;
    out->display = p->i915 && !p->abandoned && drm_core_check_feature(&p->i915->drm, DRIVER_MODESET);   /* round 11 */
    if (p->i915 && p->gt_init && !p->abandoned) {
        out->wedged = intel_gt_is_wedged(to_gt(p->i915));
        struct intel_engine_cs *engine = to_gt(p->i915)->engine[RCS0];
        if (engine && engine->legacy.timeline) out->seqno = engine->legacy.timeline->seqno;
    }
}
