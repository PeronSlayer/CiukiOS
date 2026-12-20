/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: the seam of the Linux v6.1.100 nouveau module (nv61.h)
 * as a whole module of the shared Linux DRM layer (linuxdrm.h).
 *
 * Registration is nouveau's own, as Linux runs it, with the PCI core's
 * part done here:
 *   - nouveau_drm_init (nouveau_drm.c:1371-1397, module_init: the layer
 *     names it ldrm_init_nouveau_drm) runs once and registers
 *     nouveau_drm_pci_driver with pci_register_driver, which records it
 *     (ciuki_nv61_pci_register_driver);
 *   - nv61_bind reads PMC_BOOT_0 through the owner (decision D2: NV30-NV4x
 *     and NV63/67/68 only), then linuxdrm_bind with nv61_probe, which builds
 *     the PCI function record of the owner's function, matches the driver's
 *     ID table as drivers/pci/pci-driver.c pci_match_one_device does, and
 *     calls its probe (nouveau_drm_probe, nouveau_drm.c:762-834) — the
 *     upstream sequence: detect-only nvkm_device_pci_new, aperture removal,
 *     the full nvkm device, drm_dev_alloc, nouveau_drm_device_init (nvif
 *     clients, TTM, BIOS, acceleration, display), drm_dev_register;
 *   - nv61_unbind is linuxdrm_unbind, whose remove calls the driver's remove
 *     (nouveau_drm_remove).
 * The round-1 nvif_driver_nvkm copy and the submission harness are gone:
 * nouveau_nvif.c, nouveau_chan.c, nouveau_dma.c and nouveau_abi16.c are
 * compiled (the missing .fini of nvif_driver_nvkm is handled by a listed
 * change of nvif/driver.c, third_party/linux-nouveau-6.1.100/PATCHES.md). */
#include <core/device.h>
#include <subdev/bios.h>
#include <subdev/clk.h>
#include "subdev/clk/priv.h" /* struct nvkm_clk_func: whether the chip's clock unit reads back */
#include <subdev/therm.h>
#include <subdev/i2c.h>      /* round 7: nv61_stats.i2c_adapters from nvkm's bus/aux lists */
#include <engine/fifo.h>
#include "nouveau_drv.h"
#include "nouveau_bo.h"
#include "nouveau_fence.h"
#include "hwmon.h"         /* fx-nvops final round: nouveau_hwmon.c's attributes */
#include "nouveau_chan.h"     /* round 5: nouveau_channel_idle at the end of the bind */
#include "nouveau_gem.h"      /* round 10: nouveau_gem_object (nv61_cpu_reach) */
#include <linuxdrm.h>
#include "port.h"

/* nouveau_drm.c module_init(nouveau_drm_init) (ciuki_linuxdrm.h names the
 * entry after the unit, CIUKI_LDRM_UNIT=nouveau_drm). */
int ldrm_init_nouveau_drm(void);
int ldrm_init_nv61_ch7006_drv(void);
int ldrm_init_nv61_sil164_drv(void);
void ldrm_exit_nv61_ch7006_drv(void);
void ldrm_exit_nv61_sil164_drv(void);
/* nouveau_drm.c:88-93 nouveau.config / nouveau.debug (ciuki_nv61_linux.h
 * module_param_named): nvkm keeps the pointers (engine/device/base.c
 * nvkm_device_ctor cfgopt/dbgopt), so the strings live in the instance. */
char **ciuki_nv61_param_config(void);
char **ciuki_nv61_param_debug(void);

struct nv61 {
    struct ciuki_nv61_env env;
    struct pci_bus bus;
    struct pci_dev pdev;
    char name[24];
    struct linuxdrm_device *ldev;
    struct linuxdrm_owner owner;      /* the owner's view at bind (D3: its 3D heap) */
    char config[128], debug[128];     /* nouveau.config / nouveau.debug of this bind */
    struct pci_driver *driver;
    int probed;
    /* fx-nvops round A6: the PM core's system sleep of the function
     * (nv61_suspend done, nv61_resume not yet); 2: a resume failed, the
     * device is out of service for the boot. nopm: the function has no PCI
     * PM capability, so the sleep kept it in D0 (see pm_suspend). */
    int suspended, nopm;
    unsigned encoder_drivers;
    /* D3: pinned VRAM objects covering the owner's VRAM outside its 3D
     * heap ([0, vram_first) and [vram_first + vram_bytes, ram_user), or,
     * round 10, up to BAR1's size when VRAM is larger: reserve_end);
     * reserved[2] holds the GPU-only VRAM above BAR1 while the bind runs. */
    struct nouveau_bo *reserved[3];
};

static struct nv61 instance;      /* one bound device per boot, as the layer */
static int registered;            /* nouveau_drm_init ran (1) or failed (<0) */

/* drivers/pci/pci-driver.c pci_register_driver: the PCI core keeps the
 * driver and probes matching functions; here the only function is the
 * owner's, probed by nv61_bind. */
static struct pci_driver *pci_driver_registered;

static void encoder_drivers_fini(struct nv61 *nv)
{
    if (nv->encoder_drivers > 1) ldrm_exit_nv61_sil164_drv();
    if (nv->encoder_drivers) ldrm_exit_nv61_ch7006_drv();
    nv->encoder_drivers = 0;
}

static int encoder_drivers_init(struct nv61 *nv)
{
    int ret = ldrm_init_nv61_ch7006_drv();
    if (ret) return ret;
    nv->encoder_drivers = 1;
    ret = ldrm_init_nv61_sil164_drv();
    if (ret) { encoder_drivers_fini(nv); return ret; }
    nv->encoder_drivers = 2;
    return 0;
}
int ciuki_nv61_pci_register_driver(struct pci_driver *d)
{
    if (pci_driver_registered && pci_driver_registered != d)
        return -EBUSY;
    pci_driver_registered = d;
    return 0;
}
void ciuki_nv61_pci_unregister_driver(struct pci_driver *d)
{
    if (pci_driver_registered == d)
        pci_driver_registered = NULL;
}

static bool chipset_in_scope(u32 boot0)
{
    /* engine/device/base.c nvkm_device_ctor: chipset = (boot0 & 0x1ff00000) >> 20
     * when (boot0 & 0x1f000000) > 0; NV04/NV05 boards report 0x20004000. */
    u32 chipset;
    if (!(boot0 & 0x1f000000))
        return false;
    chipset = (boot0 & 0x1ff00000) >> 20;
    return (chipset >= 0x30 && chipset <= 0x4f) || chipset == 0x63 || chipset == 0x67 || chipset == 0x68;
}

/* drivers/pci/pci-driver.c pci_match_one_device. */
static const struct pci_device_id *match(const struct pci_device_id *id, const struct pci_dev *p)
{
    for (; id && (id->vendor || id->subvendor || id->class_mask); id++)
        if ((id->vendor == PCI_ANY_ID || id->vendor == p->vendor) &&
            (id->device == PCI_ANY_ID || id->device == p->device) &&
            (id->subvendor == PCI_ANY_ID || id->subvendor == p->subsystem_vendor) &&
            (id->subdevice == PCI_ANY_ID || id->subdevice == p->subsystem_device) &&
            !((id->class ^ p->class) & id->class_mask))
            return id;
    return NULL;
}

static void pdev_release(struct device *d) { (void)d; }

static int nv61_probe(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner)
{
    struct nv61 *nv = &instance;
    const struct nv61_config *cfg = &nv->env.cfg;
    const struct pci_device_id *id;
    int i, ret;

    (void)ldev;
    nv->owner = *owner;
    memset(&nv->bus, 0, sizeof(nv->bus));
    memset(&nv->pdev, 0, sizeof(nv->pdev));
    nv->bus.number = cfg->bus;
    nv->bus.max_bus_speed = PCI_SPEED_UNKNOWN;
    nv->pdev.bus = &nv->bus;
    nv->pdev.devfn = cfg->devfn;
    nv->pdev.vendor = cfg->vendor;
    nv->pdev.device = cfg->device;
    nv->pdev.subsystem_vendor = cfg->subsystem_vendor;
    nv->pdev.subsystem_device = cfg->subsystem_device;
    nv->pdev.revision = cfg->revision;
    nv->pdev.class = owner->pci_class;
    nv->pdev.irq = cfg->irq;
    nv->pdev.dma_mask = DMA_BIT_MASK(32);
    /* The PLATFORM VBIOS source (bios/shadowpci.c platform_init ioremaps
     * pdev->rom); the owner supplies the image of the boot VGA device's
     * 0xC0000 shadow, if any. */
    if (nv->env.platform_rom && nv->env.platform_rom_bytes) {
        nv->pdev.rom = CIUKI_NV61_PLATFORM_ROM;
        nv->pdev.romlen = nv->env.platform_rom_bytes;
    }
    snprintf(nv->name, sizeof(nv->name), "0000:%02x:%02x.%d", cfg->bus, PCI_SLOT(cfg->devfn), PCI_FUNC(cfg->devfn));
    for (i = 0; i < 6; i++) {
        if (!cfg->bar_bytes[i])
            continue;
        nv->pdev.resource[i].start = cfg->bar_bus[i];
        nv->pdev.resource[i].end = (resource_size_t)cfg->bar_bus[i] + cfg->bar_bytes[i] - 1;
        nv->pdev.resource[i].flags = IORESOURCE_MEM;
    }
    nv->pdev.dev.init_name = nv->name;
    device_initialize(&nv->pdev.dev);
    nv->pdev.dev.release = pdev_release;
    nv->env.pci_device = &nv->pdev.dev;

    nv->driver = pci_driver_registered;
    id = nv->driver ? match(nv->driver->id_table, &nv->pdev) : NULL;
    if (!id || !nv->driver->probe) {
        ldrm_record("[nouveau61] %s: no registered driver matches %04x:%04x class %06x", nv->name,
                    nv->pdev.vendor, nv->pdev.device, nv->pdev.class);
        return -ENODEV;
    }
    ret = encoder_drivers_init(nv);
    if (ret) return ret;
    ret = nv->driver->probe(&nv->pdev, id);
    if (ret) {
        encoder_drivers_fini(nv);
        ldrm_record("[nouveau61] %s: nouveau_drm_probe: %d", nv->name, ret);
        return ret;
    }
    nv->probed = 1;
    return 0;
}

static void nv61_remove(struct linuxdrm_device *ldev)
{
    struct nv61 *nv = &instance;
    (void)ldev;
    if (nv->probed && nv->driver && nv->driver->remove)
        nv->driver->remove(&nv->pdev);
    encoder_drivers_fini(nv);
    nv->probed = 0;
    put_device(&nv->pdev.dev);
}

/* D3 (design sections 3 and 16.2): pre-NV50 nouveau gives TTM a plain range
 * manager over [0, ram_user) (nouveau_ttm.c:180-200, :317) and uses the
 * TTM offset as the GPU's VRAM offset (nouveau_bo.c:940-941), so the
 * owner's scanout, cursor and 2D memory must be taken out of that range
 * before nouveau places anything. It runs where nouveau_drm_device_init
 * first has TTM and has allocated nothing (after nouveau_ttm_init, in the
 * nouveau_bios_init slot, nouveau_drm.c:597-603; excluded_drm.c), with
 * nouveau's own pinned objects, as the round-1 design asked ("hand its own
 * scanout/cursor ranges to the platform's TTM VRAM manager as pinned
 * reservations"). Placement follows the documented drm_mm rule TTM's range
 * manager uses (ttm_range_manager.c: DRM_MM_INSERT_BEST without
 * TTM_PL_FLAG_TOPDOWN; drm_mm.c: "the smallest hole that fits, from the
 * bottom of the found hole"): the head object fills [0, vram_first) of the
 * empty manager; a temporary heap-sized object then takes the heap, the
 * tail object the only hole left, and the temporary object is released.
 * Every offset is checked: a mismatch fails the bind (bounded, recorded). */
static int reserve_one(struct nouveau_drm *drm, u64 size, u64 want, struct nouveau_bo **out)
{
    struct nouveau_bo *nvbo = NULL;
    int ret = nouveau_bo_new(&drm->client, size, 0, NOUVEAU_GEM_DOMAIN_VRAM, 0, 0, NULL, NULL, &nvbo);
    if (ret)
        return ret;
    ret = nouveau_bo_pin(nvbo, NOUVEAU_GEM_DOMAIN_VRAM, true);
    if (ret) {
        nouveau_bo_ref(NULL, &nvbo);
        return ret;
    }
    if (nvbo->offset != want || nvbo->bo.base.size != size) {
        ldrm_record("[nouveau61] VRAM reservation at 0x%llx+0x%llx, wanted 0x%llx+0x%llx",
                    (unsigned long long)nvbo->offset, (unsigned long long)nvbo->bo.base.size,
                    (unsigned long long)want, (unsigned long long)size);
        nouveau_bo_unpin(nvbo);
        nouveau_bo_ref(NULL, &nvbo);
        return -ENOSPC;
    }
    *out = nvbo;
    return 0;
}

static void release_reserved(struct nv61 *nv)
{
    for (int i = 0; i < 3; i++)
        if (nv->reserved[i]) {
            nouveau_bo_unpin(nv->reserved[i]);
            nouveau_bo_ref(NULL, &nv->reserved[i]);
        }
}

/* fx-nv30 round 10 (directive "Round 10"; design 22.2): VRAM above BAR1 is
 * reachable by the GPU, as upstream nouveau gives it to TTM. Pre-NV50
 * nouveau's VRAM manager covers [0, ram_user) whatever BAR1's size
 * (nouveau_ttm.c:317 vram_available = ram_user, nouveau_ttm_init_vram); the
 * CPU reaches only the aperture, [0, mappable) with mappable = BAR1's size
 * (nouveau_bo.c:1222), and a CPU access to an object above it moves the
 * object below first (nouveau_bo.c:1238-1252, nouveau_ttm_fault_reserve_notify;
 * nv61_cpu_reach for the owner's PRESENT view). xf86-video-nv 2.1.17 keeps
 * the 2D owner inside the same window (nv_setup.c:319-320, FbMapSize). So on
 * a board whose VRAM is larger than BAR1 the owner's 3D heap (the CPU part,
 * inside the window) is followed by the owner's own VRAM up to mappable
 * (its 2D tail: reserved here) and then by [mappable, ram_user), which no
 * owner uses and which is left to TTM, GPU-only. Before round 10 everything
 * above the heap was reserved, so a 512 MiB GeForce 7 behind a 256 MiB BAR1
 * gave 3D only its window. */
static u64 reserve_end(const struct nv61 *nv, u64 ram_user)
{
    u64 mappable = nv->env.cfg.bar_bytes[1];
    return mappable && mappable < ram_user && nv->owner.vram_first + (u64)nv->owner.vram_bytes <= mappable
           ? mappable : ram_user;
}

int ciuki_nv61_reserve_vram(struct nouveau_drm *drm)
{
    struct nv61 *nv = &instance;
    u64 ram_user = drm->client.device.info.ram_user;
    u64 first = nv->owner.vram_first, bytes = nv->owner.vram_bytes, tail, end;
    struct nouveau_bo *heap = NULL;
    int ret = 0;

    if (!bytes || (first | bytes) & (PAGE_SIZE - 1) || first + bytes > ram_user) {
        ldrm_record("[nouveau61] owner 3D heap 0x%llx+0x%llx unusable (VRAM for nouveau: 0x%llx)",
                    (unsigned long long)first, (unsigned long long)bytes, (unsigned long long)ram_user);
        return -ENOSPC;
    }
    end = reserve_end(nv, ram_user);
    tail = end - first - bytes;
    if (first)
        ret = reserve_one(drm, first, 0, &nv->reserved[0]);
    if (!ret && (tail || end < ram_user)) {
        ret = reserve_one(drm, bytes, first, &heap);
        if (!ret && tail)
            ret = reserve_one(drm, tail, first + bytes, &nv->reserved[1]);
        /* Round 10: while the bind runs, the GPU-only VRAM above BAR1 is
         * held too, so nouveau's own objects that the kernel maps (the NV17
         * fence page, nv17_fence.c:133-140; the cursor objects,
         * dispnv04/crtc.c:1327-1333) are placed in the CPU window, where an
         * empty manager puts them upstream (drm_mm: the bottom of the one
         * hole). nv61_bind releases it once nouveau_drm_device_init is done
         * (release_gpu_hold). */
        if (!ret && end < ram_user)
            ret = reserve_one(drm, ram_user - end, end, &nv->reserved[2]);
        if (heap) {
            nouveau_bo_unpin(heap);
            nouveau_bo_ref(NULL, &heap);
        }
    }
    if (ret) {
        release_reserved(nv);
        return ret;
    }
    nv->env.stats.vram_first = first;
    nv->env.stats.vram_bytes = bytes;
    nv->env.stats.vram_gpu_bytes = ram_user - end;   /* round 10: above BAR1, GPU-only */
    if (end < ram_user)
        ldrm_record("[nouveau61] VRAM above BAR1: 0x%llx+0x%llx for the GPU only (mappable 0x%llx)",
                    (unsigned long long)end, (unsigned long long)(ram_user - end), (unsigned long long)end);
    return 0;
}

void ciuki_nv61_release_vram(struct nouveau_drm *drm)
{
    (void)drm;
    release_reserved(&instance);
}

/* The family number of sdk/gallium/ciuki_gallium.h CG_FAMILY_NV30. */
#define NV61_FAMILY_NV30 12u
static const struct linuxdrm_module nv61_module = {
    .name = "nouveau",
    .family = NV61_FAMILY_NV30,
    .driver = NULL,   /* nouveau's driver_pci, registered by its own probe */
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM | LINUXDRM_SVC_IRQ,
    /* Round 9 (design 21.5): the display units are linked; their CRTCs,
     * encoders and connectors are created and probed, never committed
     * (gpu-platform-complete.md 13.2): nv2d keeps the scanout until the
     * nouveau DDX makes the module the family's mode provider. */
    .kms = LINUXDRM_KMS_OBJECTS,
    .probe = nv61_probe,
    .remove = nv61_remove,
};
static const struct linuxdrm_module nv61_display_module = {
    .name = "nouveau", .family = NV61_FAMILY_NV30,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM | LINUXDRM_SVC_IRQ | LINUXDRM_SVC_KMS,
    .kms = LINUXDRM_KMS_PROVIDER, .probe = nv61_probe, .remove = nv61_remove,
};

static int run_module_init(void *arg)
{
    (void)arg;
    return ldrm_init_nouveau_drm();
}

/* Round 5 (design section 17.4, upstream defect contained in glue):
 * nouveau_bo_move_init queues the M2MF SET_OBJECT and SET_CONTEXT_DMA_NOTIFIES
 * on the kernel channel without a kick (nouveau_bo0039.c:97-109), and at
 * teardown nouveau_accel_ce_fini destroys drm->ttm.copy after idling only
 * drm->cechan, which is NULL before Kepler, while the M2MF object lives on
 * drm->channel; nouveau_accel_gr_fini then kicks drm->channel
 * (nouveau_drm.c:313-357). A bind followed by an unbind with no kick in
 * between (a DOS session entered right after the restore's bind) makes
 * PFIFO execute SET_OBJECT of a destroyed object: a CACHE_ERROR. The bind
 * therefore ends with the kernel channel idle (nouveau_channel_idle, as the
 * first TTM move or fence leaves it on Linux); the upstream units are
 * unchanged. */
static int kernel_idle(void *arg)
{
    struct nv61 *nv = arg;
    struct drm_device *dev = linuxdrm_drm_device(nv->ldev);
    struct nouveau_drm *drm = dev ? nouveau_drm(dev) : NULL;
    return drm && drm->channel ? nouveau_channel_idle(drm->channel) : 0;
}

/* Round 10: the end of the bind gives the GPU-only VRAM above BAR1 to
 * nouveau's manager (reserved[2], ciuki_nv61_reserve_vram). */
static int release_gpu_hold(void *arg)
{
    struct nv61 *nv = arg;
    if (nv->reserved[2]) {
        nouveau_bo_unpin(nv->reserved[2]);
        nouveau_bo_ref(NULL, &nv->reserved[2]);
    }
    return 0;
}

static void hwmon_after_removal(const char *why);   /* below, with the attributes */

static int bind_module(const struct nv61_io *io, const struct nv61_config *cfg, const struct linuxdrm_owner *owner,
                        struct nv61 **out, const struct linuxdrm_module *module)
{
    struct nv61 *nv = &instance;
    int ret;

    *out = NULL;
    if (!io || !cfg || !owner || !io->read || !io->write || !io->read8 || !io->write8 || !io->read16 ||
        !io->write16 || !cfg->bar_bytes[0] || !cfg->cookie_base || !cfg->cookie_bytes)
        return -EINVAL;
    if (ciuki_nv61_env)
        return -EBUSY;
    if (cfg->vendor != PCI_VENDOR_ID_NVIDIA)
        return -ENODEV;
    /* The owner's ownership decision is by PMC_BOOT_0 (D2): read it once
     * through the owner before any Linux code runs. */
    if (!chipset_in_scope(io->read(io->ctx, 0, 0x000000)))
        return -ENODEV;
    memset(nv, 0, sizeof(*nv));
    nv->env.io = *io;
    nv->env.cfg = *cfg;
    if (io->rom)
        nv->env.platform_rom = io->rom(io->ctx, 1, &nv->env.platform_rom_bytes);
    if (!nv->env.platform_rom)
        nv->env.platform_rom_bytes = 0;
    if ((cfg->cfg && strlen(cfg->cfg) >= sizeof(nv->config)) || (cfg->dbg && strlen(cfg->dbg) >= sizeof(nv->debug)))
        return -EINVAL;
    strscpy(nv->config, cfg->cfg ? cfg->cfg : "", sizeof(nv->config));
    strscpy(nv->debug, cfg->dbg ? cfg->dbg : "", sizeof(nv->debug));
    *ciuki_nv61_param_config() = nv->config[0] ? nv->config : NULL;
    *ciuki_nv61_param_debug() = nv->debug[0] ? nv->debug : NULL;
    nv->env.cfg.cfg = nv->config;
    nv->env.cfg.dbg = nv->debug;
    ciuki_nv61_env = &nv->env;
    if (!registered) {
        /* Once per boot, as Linux's module load (one layer operation). */
        ret = linuxdrm_call(run_module_init, NULL);
        registered = ret ? (ret < 0 ? ret : -EIO) : 1;
        if (!pci_driver_registered && registered > 0) {
            ldrm_record("[nouveau61] nouveau_drm_init registered no PCI driver (modeset off)");
            registered = -ENODEV;
        }
    }
    if (registered < 0) {
        ciuki_nv61_env = NULL;
        return registered;
    }
    ret = linuxdrm_bind(module, owner, &nv->ldev);
    if (ret) {
        /* An I/O unwind retains the original device, callbacks and PCI
         * handles. Never clear the environment or permit another bind. */
        if (!nv->env.pci_failed) {
            hwmon_after_removal("the unwound probe");
            ciuki_nv61_pci_cleanup();
            ciuki_nv61_env = NULL;
        }
        return ret;
    }
    ret = linuxdrm_call(kernel_idle, nv);
    if (!ret)
        ret = linuxdrm_call(release_gpu_hold, nv);   /* round 10: the VRAM above BAR1 to TTM */
    if (ret) {
        ldrm_record("[nouveau61] the kernel channel did not go idle after the bind (%d)", ret);
        if (!linuxdrm_unbind(nv->ldev)) {
            hwmon_after_removal("the removal");
            nv->ldev = NULL;
            ciuki_nv61_env = NULL;
        }
        return ret;
    }
    *out = nv;
    return 0;
}

int nv61_bind(const struct nv61_io *io, const struct nv61_config *cfg, const struct linuxdrm_owner *owner,
              struct nv61 **out)
{ return bind_module(io, cfg, owner, out, &nv61_module); }
int nv61_bind_display(const struct nv61_io *io, const struct nv61_config *cfg, const struct linuxdrm_owner *owner,
                       struct nv61 **out)
{ return bind_module(io, cfg, owner, out, &nv61_display_module); }

int nv61_unbind(struct nv61 *nv)
{
    int ret;
    if (!nv || nv != &instance || !nv->ldev)
        return -EINVAL;
    /* round A6: no removal in system sleep (resume first); after a failed
     * resume the device is retained as after an I/O fault */
    if (nv->suspended) return nv->suspended > 1 || nv->env.pci_failed ? -EIO : -EBUSY;
    if (nv->env.pci_failed || nv->env.pci_d3) return -EIO;
    ret = linuxdrm_unbind(nv->ldev);
    if (ret)
        return ret;
    hwmon_after_removal("the removal");
    ciuki_nv61_pci_cleanup();
    nv->ldev = NULL;
    ciuki_nv61_env = NULL;
    return 0;
}

struct linuxdrm_device *nv61_device(struct nv61 *nv)
{
    return nv ? nv->ldev : NULL;
}

int nv61_poll(struct nv61 *nv)
{
    if (nv && nv->suspended) return nv->suspended > 1 ? -EIO : -EBUSY;   /* round A6 */
    return nv && nv->ldev ? linuxdrm_poll(nv->ldev) : -EINVAL;
}

/* fx-nvops round A6 (docs/design/f7-family-nvidia-nv30.md section 33): the
 * PCI core's system sleep of the one function, with the registered
 * driver's own dev_pm_ops (nouveau_drm.c:1315-1325 nouveau_pm_ops, the
 * .driver.pm of nouveau_drm_pci_driver, :1333), in the order of
 * drivers/base/power/main.c and drivers/pci/pci-driver.c (v6.1.100):
 *   suspend: pci_pm_suspend -> pm->suspend (nouveau_pmops_suspend,
 *     nouveau_drm.c:960-980: nouveau_do_suspend, pci_save_state,
 *     pci_disable_device, pci_set_power_state(D3hot), udelay(200));
 *   resume: pci_pm_resume_noirq (pci_pm_default_resume_early: the function
 *     back in D0, pci_restore_state), resume_device_irqs (kernel/irq/pm.c),
 *     pci_pm_resume -> pm->resume (nouveau_pmops_resume, :982-1005).
 * nouveau_pmops_suspend ignores pci_set_power_state's answer. Here that
 * answer is the owner's proof of its retained boundary (nv61_io
 * power_ready: interrupts drained, CPU views revoked); a refusal leaves
 * nvkm suspended in D0, which the PM core's own error path undoes as
 * dpm_resume does (pm->resume), and the suspend is refused (-EBUSY).
 * A function without a PM capability (pci.c pci_set_power_state: -ENODEV;
 * Linux 6.1 pci_set_low_power_state and pci_power_up: -EIO without
 * pm_cap, both answers ignored by nouveau_pmops_suspend/_resume) sleeps in
 * D0 as on Linux; the owner's boundary is still due, as the PM core's
 * suspend_device_irqs/resume_device_irqs run for every device, so it is
 * asked here with the state the function was meant to enter. */
static int pm_ops_ready(const struct nv61 *nv)
{
    const struct dev_pm_ops *pm = nv->driver ? nv->driver->driver.pm : NULL;
    return pm && pm->suspend && pm->resume ? 0 : -EOPNOTSUPP;
}

static int pm_suspend(void *arg)
{
    struct nv61 *nv = arg;
    const struct dev_pm_ops *pm = nv->driver->driver.pm;
    int ret = pm->suspend(&nv->pdev.dev);
    if (ret)
        return ret;        /* nouveau_do_suspend unwound itself (fail_client/fail_display) */
    if (nv->env.pci_failed)
        return -EIO;
    if (nv->env.pci_d3)
        return 0;
    if (!pci_find_capability(&nv->pdev, 1 /* PCI_CAP_ID_PM */) && !nv->env.pci_failed &&
        nv->env.io.power_ready && !nv->env.io.power_ready(nv->env.io.ctx, PCI_D3hot)) {
        nv->nopm = 1;
        return 0;
    }
    ldrm_record("[nouveau61] %s: suspend kept D0 (the owner's boundary was not proven): resumed again", nv->name);
    ret = pm->resume(&nv->pdev.dev);
    return ret || nv->env.pci_failed ? -EIO : -EBUSY;
}

static int pm_resume(void *arg)
{
    struct nv61 *nv = arg;
    const struct dev_pm_ops *pm = nv->driver->driver.pm;
    int ret = pci_set_power_state(&nv->pdev, PCI_D0);
    if (ret == -ENODEV && nv->nopm)
        ret = nv->env.io.power_ready(nv->env.io.ctx, PCI_D0);
    if (ret || nv->env.pci_failed || nv->env.pci_d3)
        return ret ? ret : -EIO;
    pci_restore_state(&nv->pdev);
    if (nv->env.pci_failed)
        return -EIO;
    ret = linuxdrm_irq_resume(nv->ldev);
    if (!ret)
        ret = pm->resume(&nv->pdev.dev);
    return ret ? ret : nv->env.pci_failed || linuxdrm_quarantined(nv->ldev) ? -EIO : 0;
}

int nv61_suspend(struct nv61 *nv)
{
    int ret;
    if (!nv || nv != &instance || !nv->ldev || !nv->probed)
        return -EINVAL;
    if (nv->suspended)
        return nv->suspended > 1 ? -EIO : -EBUSY;
    if (nv->env.pci_failed || nv->env.pci_d3 || linuxdrm_quarantined(nv->ldev))
        return -EIO;
    ret = pm_ops_ready(nv);
    if (ret)
        return ret;
    nv->nopm = 0;
    ret = linuxdrm_call(pm_suspend, nv);
    if (!ret) {
        nv->suspended = 1;
        nv->env.stats.pm_suspends++;
    } else {
        nv->env.stats.pm_refusals++;
        ldrm_record("[nouveau61] %s: system suspend refused (%d)", nv->name, ret);
    }
    return ret == -ETIMEDOUT ? -EIO : ret;
}

int nv61_resume(struct nv61 *nv)
{
    int ret;
    if (!nv || nv != &instance || !nv->ldev)
        return -EINVAL;
    if (nv->suspended != 1)
        return nv->suspended ? -EIO : -EINVAL;
    ret = linuxdrm_call(pm_resume, nv);
    if (ret == -ETIMEDOUT)
        ret = -EIO;
    if (ret) {
        /* nouveau_pmops_resume has no unwind: the device state is unknown. */
        nv->suspended = 2;
        nv->env.stats.pm_resume_failures++;
        ldrm_record("[nouveau61] %s: system resume failed (%d); out of service", nv->name, ret);
        return ret;
    }
    nv->suspended = 0;
    nv->nopm = 0;
    nv->env.stats.pm_resumes++;
    return 0;
}

struct stats_call {
    const struct nv61 *nv;
    struct nv61_stats *s;
};

static int read_stats(void *arg)
{
    struct stats_call *c = arg;
    struct drm_device *dev = linuxdrm_drm_device(c->nv->ldev);
    struct nouveau_drm *drm = dev ? nouveau_drm(dev) : NULL;
    struct nvkm_device *device;
    struct nv61_stats *s = c->s;
    if (!drm)
        return -ENODEV;
    device = nvxx_device(&drm->client.device);
    s->chipset = device->chipset;
    s->chiprev = device->chiprev;
    s->card_type = device->card_type;
    s->family = drm->client.device.info.family;
    s->ram_size = drm->client.device.info.ram_size;
    s->ram_user = drm->client.device.info.ram_user;
    s->channels_max = device->fifo ? (u32)device->fifo->nr : 0;
    if (device->bios) {
        s->bios_version[0] = device->bios->version.major;
        s->bios_version[1] = device->bios->version.chip;
        s->bios_version[2] = device->bios->version.minor;
        s->bios_version[3] = device->bios->version.micro;
        s->bios_version[4] = device->bios->version.patch;
    }
    /* clk/nv04.c has no read method (NV30-NV36 clocks stay the VBIOS's). */
    if (device->clk && device->clk->func->read) {
        s->clk_core_khz = nvkm_clk_read(device->clk, nv_clk_src_core);
        s->clk_shader_khz = nvkm_clk_read(device->clk, nv_clk_src_shader);
        s->clk_mem_khz = nvkm_clk_read(device->clk, nv_clk_src_mem);
    }
    if (device->therm)
        s->temperature = nvkm_therm_temp_get(device->therm);
    /* Round 7: the registered adapters are nvkm's own buses and AUX
     * channels (i2c/bus.c nvkm_i2c_bus_init, aux.c: each one registered
     * with the layer's i2c_add_adapter, unlinked when deleted). */
    if (device->i2c) {
        struct nvkm_i2c_bus *bus;
        struct nvkm_i2c_aux *aux;
        s->i2c_adapters = 0;
        list_for_each_entry(bus, &device->i2c->bus, head)
            s->i2c_adapters++;
        list_for_each_entry(aux, &device->i2c->aux, head)
            s->i2c_adapters++;
    }
    return 0;
}

void nv61_get_stats(const struct nv61 *nv, struct nv61_stats *s)
{
    struct stats_call c = {nv, s};
    *s = nv->env.stats;
    s->clk_core_khz = s->clk_shader_khz = s->clk_mem_khz = s->temperature = -ENODEV;
    s->excluded_calls = nv->env.excluded_count;
    s->cookie_used = nv->env.cookie_next;   /* round 8 */
    /* Round A6: the subdevices are not read in system sleep (D3hot). */
    if (nv->ldev && !linuxdrm_quarantined(nv->ldev) && !nv->suspended && !nv->env.pci_d3 && !nv->env.pci_failed)
        (void)linuxdrm_call(read_stats, &c);
}

/* One fence round trip on the kernel's own channel (nouveau_accel_init's
 * drm->channel): nouveau_fence_new emits the NV10 reference-counter method
 * (nv10_fence.c nv10_fence_emit), the board's DMA pusher fetches it from the
 * GART push buffer and PFIFO updates the counter that nouveau_fence_wait
 * reads through the USER area. */
static int smoke(void *arg)
{
    struct nv61 *nv = arg;
    struct drm_device *dev = linuxdrm_drm_device(nv->ldev);
    struct nouveau_drm *drm = dev ? nouveau_drm(dev) : NULL;
    struct nouveau_fence *fence = NULL;
    int ret;
    if (!drm || !drm->channel)
        return -ENODEV;
    ret = nouveau_fence_new(drm->channel, false, &fence);
    if (!ret) {
        ret = nouveau_fence_wait(fence, false, false);
        nouveau_fence_unref(&fence);
    }
    return ret;
}

int nv61_smoke(struct nv61 *nv)
{
    if (!nv || nv != &instance || !nv->ldev)
        return -EINVAL;
    if (nv->suspended)
        return nv->suspended > 1 ? -EIO : -EBUSY;   /* round A6: no engine work in system sleep */
    return linuxdrm_call(smoke, nv);
}

const char *nv61_excluded_name(const struct nv61 *nv, unsigned n)
{
    return n < nv->env.excluded_count ? nv->env.excluded[n] : NULL;
}

/* fx-nvops final round: the attributes nouveau_hwmon_init registered
 * (nouveau_drm.c:617 -> hwmon_device_register_with_info, the module's
 * hwmon.c). Enumeration and reads run in the layer's call context, where
 * the show callbacks reach nvkm therm/volt/fan as they do from a sysfs
 * read; a quarantined device refuses as its clients' requests do, and a
 * read refuses while the board's PCI access failed or it sits in D3 (the
 * module's register gate, port.c). */
struct attr_call {
    u32 id;
    struct nv61_attribute *a;
    char *buf;
    u32 bytes;
};

static int attr_next(void *arg)
{
    struct attr_call *c = arg;
    return ciuki_nv61_hwmon_next(c->id, c->a);
}

static int attr_read(void *arg)
{
    struct attr_call *c = arg;
    return ciuki_nv61_hwmon_read(c->id, c->buf, c->bytes);
}

static int attr_ready(const struct nv61 *nv)
{
    if (!nv || nv != &instance)
        return -EINVAL;
    if (!nv->ldev)
        return -ENODEV;
    return linuxdrm_quarantined(nv->ldev) ? -EIO : 0;
}

int nv61_attribute_next(struct nv61 *nv, uint32_t after, struct nv61_attribute *out)
{
    struct attr_call c = {.id = after, .a = out};
    int ret = attr_ready(nv);
    if (ret)
        return ret;
    if (!out)
        return -EINVAL;
    return linuxdrm_call(attr_next, &c);
}

int nv61_attribute_read(struct nv61 *nv, uint32_t id, char *buf, uint32_t bytes)
{
    struct attr_call c = {.id = id, .buf = buf, .bytes = bytes};
    int ret = attr_ready(nv);
    if (ret)
        return ret;
    if (!buf || !bytes)
        return -EINVAL;
    if (nv->suspended)
        return nv->suspended > 1 ? -EIO : -EBUSY;   /* round A6: no sensor read in system sleep */
    if (nv->env.pci_failed || nv->env.pci_d3)
        return -EIO;
    return linuxdrm_call(attr_read, &c);
}

void nv61_hwmon_get_stats(struct nv61 *nv, struct nv61_hwmon_stats *out)
{
    (void)nv;
    ciuki_nv61_hwmon_stats(out);
}

/* After the original removal (nouveau_drm_device_fini -> nouveau_hwmon_fini
 * -> hwmon_device_unregister) or a probe that unwound, no hwmon device may
 * remain: its callbacks' driver data was the freed drm_device. */
static void hwmon_after_removal(const char *why)
{
    unsigned left = ciuki_nv61_hwmon_teardown();
    if (left)
        ldrm_record("[nouveau61] %s left %u hwmon device(s); withdrawn", why, left);
}

/* fx-nv30 round 10 (design 22.2): the CPU access rule of pre-NV50 nouveau
 * for a kernel view. A client's CPU access to a VRAM object faults through
 * nouveau_ttm_fault (nouveau_gem.c:42-67), which reserves the object and
 * calls nouveau_ttm_fault_reserve_notify (nouveau_bo.c:1217-1260): an object
 * that ends at or above BAR1's size (`mappable`) gets its placements limited
 * to [0, mappable) and is validated there (TTM moves it: nouveau's M2MF copy
 * on the kernel channel). The owner's PRESENT reads the client's colour
 * object through the layer's kernel view (linuxdrm_bo_vmap, TTM's ioremap of
 * BAR1 + the object's offset), so the same upstream function runs first,
 * under the same reservation, and the object is pinned (ttm_bo_pin, as
 * nouveau_bo_pin ends) until nv61_cpu_release, so no eviction moves it while
 * the view is read. Nothing else of upstream's fault path runs. */
struct reach_call {
    struct linuxdrm_file *file;
    u32 handle;
    struct drm_gem_object *held;   /* fx-gpuhist round 25: a held object instead of the handle */
    struct nouveau_bo *nvbo;
    u64 before, after;
};

static int reach(void *arg)
{
    struct reach_call *c = arg;
    struct drm_file *priv = c->held ? NULL : linuxdrm_drm_file(c->file);
    struct drm_gem_object *obj = c->held ? c->held : priv ? drm_gem_object_lookup(priv, c->handle) : NULL;
    struct nouveau_bo *nvbo;
    vm_fault_t fault;
    int ret;
    if (!obj)
        return -ENOENT;
    if (c->held)
        drm_gem_object_get(obj);   /* the pin's reference, as the lookup's */
    nvbo = nouveau_gem_object(obj);
    if (c->held) {
        /* fx-gpuhist round 25: GEM_CPU_PREP's body (flags 0) on the held
         * object (nouveau_gem.c:949-979 nouveau_gem_ioctl_cpu_prep). */
        long lret = dma_resv_wait_timeout(nvbo->bo.base.resv, dma_resv_usage_rw(false), true, 30 * HZ);
        ret = !lret ? -EBUSY : lret > 0 ? 0 : (int)lret;
        nouveau_bo_sync_for_cpu(nvbo);
        if (ret) {
            drm_gem_object_put(obj);
            return ret;
        }
    }
    ret = ttm_bo_reserve(&nvbo->bo, false, false, NULL);
    if (ret) {
        drm_gem_object_put(obj);
        return ret;
    }
    c->before = nvbo->bo.resource ? (u64)nvbo->bo.resource->start << PAGE_SHIFT : 0;
    fault = nouveau_ttm_fault_reserve_notify(&nvbo->bo);
    if (!fault)
        ttm_bo_pin(&nvbo->bo);
    c->after = nvbo->bo.resource ? (u64)nvbo->bo.resource->start << PAGE_SHIFT : 0;
    ttm_bo_unreserve(&nvbo->bo);
    if (fault) {
        drm_gem_object_put(obj);
        /* nouveau_ttm_fault_reserve_notify: VM_FAULT_NOPAGE for -EBUSY or
         * -ERESTARTSYS (try again), VM_FAULT_SIGBUS otherwise (no room
         * below mappable: the object stays where it is). */
        return fault == VM_FAULT_NOPAGE ? -EBUSY : -ENOMEM;
    }
    c->nvbo = nvbo;   /* the lookup's reference, dropped by nv61_cpu_release */
    return 0;
}

static int cpu_reach(struct nv61 *nv, struct reach_call *call, void **pin);
int nv61_cpu_reach(struct nv61 *nv, struct linuxdrm_file *file, uint32_t handle, void **pin)
{
    struct reach_call c = {.file = file, .handle = handle};
    *pin = NULL;
    if (!file)
        return -EINVAL;
    return cpu_reach(nv, &c, pin);
}

int nv61_cpu_reach_object(struct nv61 *nv, struct drm_gem_object *obj, void **pin)
{
    struct reach_call c = {.held = obj};
    *pin = NULL;
    if (!obj)
        return -EINVAL;
    return cpu_reach(nv, &c, pin);
}

static int cpu_reach(struct nv61 *nv, struct reach_call *call, void **pin)
{
    struct reach_call c = *call;
    int ret;
    if (!nv || nv != &instance || !nv->ldev)
        return -EINVAL;
    if (nv->suspended)
        return nv->suspended > 1 ? -EIO : -EBUSY;   /* round A6: no placement in system sleep */
    ret = linuxdrm_call(reach, &c);
    if (ret)
        return ret;
    if (c.after != c.before)
        nv->env.stats.cpu_moves++;
    nv->env.stats.cpu_pins++;
    *pin = c.nvbo;
    return 0;
}

static int release_pin(void *arg)
{
    struct nouveau_bo *nvbo = arg;
    int ret = ttm_bo_reserve(&nvbo->bo, false, false, NULL);
    if (!ret) {
        ttm_bo_unpin(&nvbo->bo);
        ttm_bo_unreserve(&nvbo->bo);
        drm_gem_object_put(&nvbo->bo.base);
    }
    return ret;
}

int nv61_cpu_release_checked(struct nv61 *nv, void *pin)
{
    if (!nv || nv != &instance || !nv->ldev || !pin)
        return -EINVAL;
    int ret = linuxdrm_call(release_pin, pin);
    if (ret)
        nv->env.stats.cpu_pin_leaks++;   /* the object stays pinned (bounded: recorded) */
    else
        nv->env.stats.cpu_pins--;
    return ret;
}

void nv61_cpu_release(struct nv61 *nv, void *pin)
{
    (void)nv61_cpu_release_checked(nv, pin);
}
