/* SPDX-License-Identifier: MIT
 * fx-nv30 round 1: the seam of the Linux v6.1.100 nouveau port (nv61.h).
 *
 * nv61_create follows nouveau_drm_probe (nouveau_drm.c:776-792: the
 * detect-only nvkm_device_pci_new, then the full one with every subdevice)
 * and the nvif part of nouveau_drm_device_init/nouveau_cli_init
 * (nouveau_drm.c: nvif_driver_init, the NV_DEVICE object, the MMU/VMM/MEM
 * class selection, nouveau_vmm_init). The nvif "nvkm" driver below binds
 * nvif to nvkm with the callbacks of nouveau_nvif.c, which round 3 compiles
 * unchanged once the shared GPU platform supplies nouveau_drv.h's DRM
 * headers (it is the only reason that file is not compiled now).
 *
 * The round-1 submission harness (nv61_chan_*) issues the channel/object
 * sequence of nouveau_chan.c and nouveau_abi16.c and the ring writes of
 * nouveau_dma.h through the unmodified nvif library; each step names the
 * upstream lines it reproduces. Round 3 replaces it with those files. */
#include <core/client.h>
#include <core/device.h>
#include <core/ioctl.h>
#include <core/object.h>
#include <core/pci.h>
#include <subdev/bios.h>
#include <subdev/clk.h>
#include "subdev/clk/priv.h" /* struct nvkm_clk_func: whether the chip's clock unit reads back */
#include <subdev/therm.h>
#include <nvif/client.h>
#include <nvif/device.h>
#include <nvif/driver.h>
#include <nvif/notify.h>
#include <nvif/mmu.h>
#include <nvif/vmm.h>
#include <nvif/class.h>
#include <nvif/cl0002.h>
#include <nvif/cl006b.h>
#include "port.h"

/* ---- nvif_driver_nvkm: nouveau_nvif.c:42-91 ----------------------------- */
static void nvkm_client_unmap(void *priv, void __iomem *ptr, u32 size) { (void)priv; (void)size; iounmap(ptr); }
static void __iomem *nvkm_client_map(void *priv, u64 handle, u32 size) { (void)priv; return ioremap(handle, size); }
static int nvkm_client_ioctl(void *priv, void *data, u32 size, void **hack) { return nvkm_ioctl(priv, data, size, hack); }
static int nvkm_client_resume(void *priv) { struct nvkm_client *client = priv; return nvkm_object_init(&client->object); }
static int nvkm_client_suspend(void *priv) { struct nvkm_client *client = priv; return nvkm_object_fini(&client->object, true); }
static int nvkm_client_driver_init(const char *name, u64 device, const char *cfg, const char *dbg, void **ppriv)
{
    return nvkm_client_new(name, device, cfg, dbg, nvif_notify, (struct nvkm_client **)ppriv);
}
/* .fini is absent upstream; nvif_driver_init (nvif/driver.c:51) calls it
 * when .init fails, so the port supplies the no-op Linux would need there
 * (nvkm_client_new frees its own allocation on failure). Recorded in the
 * design document as an upstream defect contained in the glue. */
static void nvkm_client_driver_fini(void *priv) { (void)priv; }
const struct nvif_driver nvif_driver_nvkm = {
    .name = "nvkm",
    .init = nvkm_client_driver_init,
    .fini = nvkm_client_driver_fini,
    .suspend = nvkm_client_suspend,
    .resume = nvkm_client_resume,
    .ioctl = nvkm_client_ioctl,
    .map = nvkm_client_map,
    .unmap = nvkm_client_unmap,
    .keep = false,
};

struct nv61 {
    struct ciuki_nv61_env env;
    struct pci_bus bus;
    struct pci_dev pdev;
    char name[24];
    struct nvkm_device *device;
    struct nvif_client client;
    struct nvif_device nvdev;
    struct nvif_mmu mmu;
    struct nvif_vmm vmm;
    s32 mem_oclass;
    int have_client, have_device, have_mmu, have_vmm;
    u32 push_slots;          /* round-1 harness: 64 KiB push buffers below ram_user */
};

struct nv61_chan {
    struct nv61 *nv;
    struct nvif_object push_ctxdma, user, vram, gart;
    struct nvif_object objects[8];
    int nobjects;
    void __iomem *push_map;   /* BAR1 mapping of the push buffer (nouveau_bo_map) */
    int push_slot;
    u64 push_addr;
    u32 push_bytes;
    int chid;
    u32 user_put, user_get, dma_max, dma_cur, dma_put, dma_free;
};

/* One port operation at a time; the previous environment is restored so a
 * nested owner call (none exists today) would not lose its context. */
#define ENTER(nv) struct ciuki_nv61_env *saved_env = ciuki_nv61_env; ciuki_nv61_env = &(nv)->env
#define LEAVE() (ciuki_nv61_env = saved_env)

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

static void nv61_teardown(struct nv61 *nv)
{
    if (nv->have_vmm)
        nvif_vmm_dtor(&nv->vmm);
    if (nv->have_mmu)
        nvif_mmu_dtor(&nv->mmu);
    if (nv->have_device)
        nvif_device_dtor(&nv->nvdev);
    if (nv->have_client)
        nvif_client_dtor(&nv->client);
    nv->have_vmm = nv->have_mmu = nv->have_device = nv->have_client = 0;
    if (nv->device)
        nvkm_device_del(&nv->device);
}

int nv61_create(const struct nv61_io *io, const struct nv61_config *cfg, struct nv61 **out)
{
    static const struct nvif_mclass mems[] = {
        { NVIF_CLASS_MEM_GF100, -1 }, { NVIF_CLASS_MEM_NV50, -1 }, { NVIF_CLASS_MEM_NV04, -1 }, {}
    };
    static const struct nvif_mclass mmus[] = {
        { NVIF_CLASS_MMU_GF100, -1 }, { NVIF_CLASS_MMU_NV50, -1 }, { NVIF_CLASS_MMU_NV04, -1 }, {}
    };
    static const struct nvif_mclass vmms[] = {
        { NVIF_CLASS_VMM_GP100, -1 }, { NVIF_CLASS_VMM_GM200, -1 }, { NVIF_CLASS_VMM_GF100, -1 },
        { NVIF_CLASS_VMM_NV50, -1 }, { NVIF_CLASS_VMM_NV04, -1 }, {}
    };
    struct nv61 *nv;
    struct nvkm_device *probe = NULL;
    u64 name;
    int ret, i;

    *out = NULL;
    if (!io || !cfg || !io->alloc || !io->free || !io->read || !io->write || !io->read8 || !io->write8 ||
        !io->read16 || !io->write16 || !cfg->bar_bytes[0] || !cfg->cookie_base || !cfg->cookie_bytes)
        return -EINVAL;
    if (cfg->vendor != PCI_VENDOR_ID_NVIDIA)
        return -ENODEV;
    /* The owner's ownership decision is by PMC_BOOT_0 (D2): read it once
     * through the owner before any Linux code runs. */
    if (!chipset_in_scope(io->read(io->ctx, 0, 0x000000)))
        return -ENODEV;
    nv = io->alloc(io->ctx, sizeof(*nv));
    if (!nv)
        return -ENOMEM;
    memset(nv, 0, sizeof(*nv));
    nv->env.io = *io;
    nv->env.cfg = *cfg;
    INIT_LIST_HEAD(&nv->env.works);

    ENTER(nv);
    nv->bus.number = cfg->bus;
    nv->bus.max_bus_speed = PCI_SPEED_UNKNOWN;
    nv->pdev.bus = &nv->bus;
    nv->pdev.devfn = cfg->devfn;
    nv->pdev.vendor = cfg->vendor;
    nv->pdev.device = cfg->device;
    nv->pdev.subsystem_vendor = cfg->subsystem_vendor;
    nv->pdev.subsystem_device = cfg->subsystem_device;
    nv->pdev.revision = cfg->revision;
    nv->pdev.irq = cfg->irq;
    nv->pdev.is_pcie = cfg->pcie ? 1 : 0;
    nv->pdev.dev.is_pci = true;
    /* Round 2: the PLATFORM VBIOS source (bios/shadowpci.c platform_init
     * ioremaps pdev->rom); the owner supplies the image of the boot VGA
     * device's 0xC0000 shadow, if any. */
    if (io->rom && (nv->env.platform_rom = io->rom(io->ctx, 1, &nv->env.platform_rom_bytes)) &&
        nv->env.platform_rom_bytes) {
        nv->pdev.rom = CIUKI_NV61_PLATFORM_ROM;
        nv->pdev.romlen = nv->env.platform_rom_bytes;
    }
    snprintf(nv->name, sizeof(nv->name), "0000:%02x:%02x.%d", cfg->bus, PCI_SLOT(cfg->devfn), PCI_FUNC(cfg->devfn));
    nv->pdev.dev.init_name = nv->name;
    for (i = 0; i < 6; i++) {
        if (!cfg->bar_bytes[i])
            continue;
        nv->pdev.resource[i].start = cfg->bar_bus[i];
        nv->pdev.resource[i].end = (resource_size_t)cfg->bar_bus[i] + cfg->bar_bytes[i] - 1;
        nv->pdev.resource[i].flags = IORESOURCE_MEM;
    }

    /* nouveau_drm.c:776-792 */
    ret = nvkm_device_pci_new(&nv->pdev, cfg->cfg, "error", true, false, 0, &probe);
    if (ret)
        goto fail;
    nvkm_device_del(&probe);
    ret = nvkm_device_pci_new(&nv->pdev, cfg->cfg, cfg->dbg, true, true, ~0ULL, &nv->device);
    if (ret)
        goto fail;
    pci_set_master(&nv->pdev);

    /* nouveau_cli_init for the master client: nouveau_name() is the PCI
     * domain/bus/slot/function handle nvkm_device_pci_new registered. */
    name = (u64)nv->bus.number << 16 | PCI_SLOT(cfg->devfn) << 8 | PCI_FUNC(cfg->devfn);
    ret = nvif_driver_init(NULL, cfg->cfg, cfg->dbg, "DRM-master", name, &nv->client);
    if (ret)
        goto fail;
    nv->have_client = 1;
    ret = nvif_device_ctor(&nv->client.object, "drmDevice", 0, NV_DEVICE,
                           &(struct nv_device_v0) { .device = ~0, .priv = true }, sizeof(struct nv_device_v0),
                           &nv->nvdev);
    if (ret)
        goto fail;
    nv->have_device = 1;
    ret = nvif_mclass(&nv->nvdev.object, mmus);
    if (ret < 0)
        goto fail;
    ret = nvif_mmu_ctor(&nv->nvdev.object, "drmMmu", mmus[ret].oclass, &nv->mmu);
    if (ret)
        goto fail;
    nv->have_mmu = 1;
    ret = nvif_mclass(&nv->mmu.object, vmms);
    if (ret < 0)
        goto fail;
    ret = nvif_vmm_ctor(&nv->mmu, "drmVmm", vmms[ret].oclass, false, PAGE_SIZE, 0, NULL, 0, &nv->vmm);
    if (ret)
        goto fail;
    nv->have_vmm = 1;
    ret = nvif_mclass(&nv->mmu.object, mems);
    if (ret < 0)
        goto fail;
    nv->mem_oclass = mems[ret].oclass;

    nv->env.stats.chipset = nv->device->chipset;
    nv->env.stats.chiprev = nv->device->chiprev;
    nv->env.stats.card_type = nv->device->card_type;
    nv->env.stats.family = nv->nvdev.info.family;
    nv->env.stats.ram_size = nv->nvdev.info.ram_size;
    nv->env.stats.ram_user = nv->nvdev.info.ram_user;
    nv->env.stats.channels_max = nv->device->fifo ? (u32)nv->device->fifo->nr : 0;
    if (nv->env.quarantined) {
        ret = -EIO;
        goto fail;
    }
    LEAVE();
    *out = nv;
    return 0;
fail:
    nv61_teardown(nv);
    LEAVE();
    io->free(io->ctx, nv);
    return ret < 0 ? ret : -ENODEV;
}

int nv61_destroy(struct nv61 *nv)
{
    int quarantined;
    long leak;
    if (!nv)
        return 0;
    ENTER(nv);
    nv61_teardown(nv);
    quarantined = nv->env.quarantined;
    leak = nv->env.allocations + nv->env.pages;
    LEAVE();
    nv->env.io.free(nv->env.io.ctx, nv);
    return quarantined ? -EIO : leak ? -EBUSY : 0;
}

int nv61_poll(struct nv61 *nv)
{
    ENTER(nv);
    if (!nv->env.quarantined)
        ciuki_nv61_deliver();
    LEAVE();
    return nv->env.quarantined;
}

void nv61_get_stats(const struct nv61 *nv, struct nv61_stats *s)
{
    struct nvkm_device *device = nv->device;
    *s = nv->env.stats;
    s->clk_core_khz = s->clk_shader_khz = s->clk_mem_khz = s->temperature = -ENODEV;
    s->i2c_adapters = (u32)nv->env.i2c_adapters;
    if (!device || nv->env.quarantined)
        return;
    ENTER((struct nv61 *)nv);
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
    LEAVE();
}

const char *nv61_excluded_name(const struct nv61 *nv, unsigned n)
{
    return n < nv->env.excluded_count ? nv->env.excluded[n] : NULL;
}

/* ---- round-1 submission harness ----------------------------------------- */
#define NV61_DMA_SKIPS (128 / 4)   /* nouveau_dma.h NOUVEAU_DMA_SKIPS */
static int ring_space(struct nv61_chan *chan, int size);
static void out_ring(struct nv61_chan *chan, u32 data);

int nv61_chan_new(struct nv61 *nv, u32 vram_handle, u32 gart_handle, struct nv61_chan **out)
{
    static const u16 oclasses[] = { NV40_CHANNEL_DMA, NV17_CHANNEL_DMA, NV10_CHANNEL_DMA, NV03_CHANNEL_DMA, 0 };
    const u16 *oclass = oclasses;
    struct nv03_channel_dma_v0 args;
    struct nv_dma_v0 dma = {};
    struct nv61_chan *chan;
    int ret, i;

    *out = NULL;
    ENTER(nv);
    if (nv->env.quarantined) {
        LEAVE();
        return -EIO;
    }
    chan = kzalloc(sizeof(*chan), GFP_KERNEL);
    if (!chan) {
        LEAVE();
        return -ENOMEM;
    }
    chan->nv = nv;
    chan->chid = -1;
    /* nouveau_channel_prep (nouveau_chan.c:137-247) with nouveau_vram_pushbuf:
     * a 64 KiB VRAM buffer. Pre-NV50 VRAM is TTM's range manager over
     * [0, ram_user) (nouveau_ttm.c), which the platform builds in round 3;
     * here each channel's buffer is one of eight 64 KiB slots at the top
     * of ram_user, directly below the RAMIN reservation, a range the
     * display owner never scans out of (design document D3). The CPU
     * writes it through a BAR1 mapping, as nouveau_bo_map/nouveau_bo_wr32
     * do. */
    chan->push_bytes = 0x10000;
    chan->push_slot = -1;
    for (i = 0; i < 8; i++)
        if (!(nv->push_slots & BIT(i)))
            break;
    if (i == 8 || nv->nvdev.info.ram_user < 8ULL * chan->push_bytes || !nv->env.cfg.bar_bytes[1]) {
        ret = -ENOSPC;
        goto fail;
    }
    chan->push_slot = i;
    nv->push_slots |= BIT(i);
    chan->push_addr = nv->nvdev.info.ram_user - (u64)(i + 1) * chan->push_bytes;
    chan->push_map = ioremap(nv->env.cfg.bar_bus[1] + chan->push_addr, chan->push_bytes);
    if (!chan->push_map) {
        ret = -ENOMEM;
        goto fail;
    }
    dma.target = NV_DMA_V0_TARGET_VRAM;
    dma.access = NV_DMA_V0_ACCESS_RDWR;
    dma.start = 0;
    dma.limit = nv->nvdev.info.ram_user - 1;
    ret = nvif_object_ctor(&nv->nvdev.object, "abi16PushCtxDma", 0, NV_DMA_FROM_MEMORY, &dma, sizeof(dma),
                           &chan->push_ctxdma);
    if (ret)
        goto fail;

    /* nouveau_channel_dma (nouveau_chan.c:341-378) */
    args.version = 0;
    args.pushbuf = nvif_handle(&chan->push_ctxdma);
    args.offset = (u32)chan->push_addr;
    do {
        ret = nvif_object_ctor(&nv->nvdev.object, "abi16ChanUser", 0, *oclass++, &args, sizeof(args), &chan->user);
        if (ret == 0) {
            chan->chid = args.chid;
            break;
        }
    } while (ret && *oclass);
    if (ret)
        goto fail;

    /* nouveau_channel_init (nouveau_chan.c:380-502), pre-Fermi, no AGP */
    ret = nvif_object_map(&chan->user, NULL, 0);
    if (ret)
        goto fail;
    dma.target = NV_DMA_V0_TARGET_VRAM;
    dma.access = NV_DMA_V0_ACCESS_RDWR;
    dma.start = 0;
    dma.limit = nv->nvdev.info.ram_user - 1;
    ret = nvif_object_ctor(&chan->user, "abi16ChanVramCtxDma", vram_handle, NV_DMA_IN_MEMORY, &dma, sizeof(dma),
                           &chan->vram);
    if (ret)
        goto fail;
    dma.target = NV_DMA_V0_TARGET_VM;
    dma.access = NV_DMA_V0_ACCESS_RDWR;
    dma.start = 0;
    dma.limit = nv->vmm.limit - 1;
    ret = nvif_object_ctor(&chan->user, "abi16ChanGartCtxDma", gart_handle, NV_DMA_IN_MEMORY, &dma, sizeof(dma),
                           &chan->gart);
    if (ret)
        goto fail;
    /* case 0x006b / 0x006e: NV03/NV10/NV17/NV40 DMA channels */
    chan->user_put = 0x40;
    chan->user_get = 0x44;
    chan->dma_max = (0x10000 / 4) - 2;
    chan->dma_put = 0;
    chan->dma_cur = 0;
    chan->dma_free = chan->dma_max - chan->dma_cur;
    /* PUSH_WAIT(NOUVEAU_DMA_SKIPS) + the skip words */
    ret = ring_space(chan, NV61_DMA_SKIPS);
    if (ret)
        goto fail;
    for (i = 0; i < NV61_DMA_SKIPS; i++)
        out_ring(chan, 0x00000000);
    /* The NV_SW fence object is pre-Celsius only; the nv17 fence context
     * (nv17_fence.c, round 3) belongs to the DRM side. */
    LEAVE();
    *out = chan;
    return 0;
fail:
    LEAVE();
    nv61_chan_del(&chan);
    return ret;
}

int nv61_chan_info(const struct nv61_chan *chan, struct nv61_chan_info *info)
{
    info->chid = chan->chid;
    info->oclass = (u32)chan->user.oclass;
    info->push_addr = chan->push_addr;
    info->push_bytes = chan->push_bytes;
    info->user_put = chan->user_put;
    info->user_get = chan->user_get;
    return 0;
}

/* nouveau_abi16_ioctl_grobj_alloc (nouveau_abi16.c): an engine object on
 * the channel with the client's handle and class. */
int nv61_chan_object(struct nv61_chan *chan, u32 handle, u32 oclass)
{
    int ret;
    ENTER(chan->nv);
    if (chan->nobjects == (int)ARRAY_SIZE(chan->objects)) {
        LEAVE();
        return -ENOSPC;
    }
    ret = nvif_object_ctor(&chan->user, "abi16EngObj", handle, (s32)oclass, NULL, 0, &chan->objects[chan->nobjects]);
    if (ret == 0)
        chan->nobjects++;
    LEAVE();
    return ret;
}

/* READ_GET and nouveau_dma_wait (nouveau_dma.c:40-69, 164-245) for the
 * NV03-NV40 DMA channels (no IB ring), with OUT_RING/WRITE_PUT on the
 * BAR1 mapping. The wait steps deliver interrupts (udelay -> owner delay). */
static int read_get(struct nv61_chan *chan, u64 *prev_get, int *timeout)
{
    u64 val = nvif_rd32(&chan->user, chan->user_get);
    if (val != *prev_get) {
        *prev_get = val;
        *timeout = 0;
    }
    if ((++*timeout & 0xff) == 0) {
        udelay(1);
        if (*timeout > 100000)
            return -EBUSY;
    }
    if (val < chan->push_addr || val > chan->push_addr + (chan->dma_max << 2))
        return -EINVAL;
    return (int)((val - chan->push_addr) >> 2);
}

static void out_ring(struct nv61_chan *chan, u32 data)
{
    iowrite32_native(data, (u8 __iomem *)chan->push_map + 4 * chan->dma_cur++);
}

static void write_put(struct nv61_chan *chan, u32 val)
{
    mb();
    (void)ioread32_native(chan->push_map);
    nvif_wr32(&chan->user, chan->user_put, (val << 2) + (u32)chan->push_addr);
}

static int ring_space(struct nv61_chan *chan, int size)
{
    u64 prev_get = 0;
    int cnt = 0, get;

    while ((int)chan->dma_free < size) {
        get = read_get(chan, &prev_get, &cnt);
        if (unlikely(get == -EBUSY))
            return -EBUSY;
        if (unlikely(get == -EINVAL) || get < NV61_DMA_SKIPS)
            continue;
        if (get <= (int)chan->dma_cur) {
            chan->dma_free = chan->dma_max - chan->dma_cur;
            if ((int)chan->dma_free >= size)
                break;
            out_ring(chan, (u32)chan->push_addr | 0x20000000);
            do {
                get = read_get(chan, &prev_get, &cnt);
                if (unlikely(get == -EBUSY))
                    return -EBUSY;
                if (unlikely(get == -EINVAL))
                    continue;
            } while (get <= NV61_DMA_SKIPS);
            write_put(chan, NV61_DMA_SKIPS);
            chan->dma_cur = chan->dma_put = NV61_DMA_SKIPS;
        }
        chan->dma_free = get - chan->dma_cur - 1;
    }
    /* RING_SPACE (nouveau_dma.h): the caller's reservation */
    chan->dma_free -= size;
    return 0;
}

int nv61_chan_emit(struct nv61_chan *chan, const u32 *words, u32 count)
{
    int ret;
    u32 i;
    ENTER(chan->nv);
    ret = chan->nv->env.quarantined ? -EIO : count > chan->dma_max / 2 ? -E2BIG : ring_space(chan, (int)count);
    for (i = 0; ret == 0 && i < count; i++)
        out_ring(chan, words[i]);
    LEAVE();
    return ret;
}

int nv61_chan_kick(struct nv61_chan *chan)
{
    ENTER(chan->nv);
    if (chan->dma_cur != chan->dma_put) {
        /* FIRE_RING -> WRITE_PUT (nouveau_dma.h) */
        write_put(chan, chan->dma_cur);
        chan->dma_put = chan->dma_cur;
    }
    LEAVE();
    return chan->nv->env.quarantined ? -EIO : 0;
}

u32 nv61_chan_get(struct nv61_chan *chan)
{
    u32 v;
    ENTER(chan->nv);
    v = nvif_rd32(&chan->user, chan->user_get) - (u32)chan->push_addr;
    LEAVE();
    return v;
}

void nv61_chan_del(struct nv61_chan **pchan)
{
    struct nv61_chan *chan = *pchan;
    int i;
    if (!chan)
        return;
    {
        ENTER(chan->nv);
        /* nouveau_channel_del order: objects, ctxdmas, unmap, channel, push ctxdma */
        for (i = chan->nobjects - 1; i >= 0; i--)
            nvif_object_dtor(&chan->objects[i]);
        nvif_object_dtor(&chan->gart);
        nvif_object_dtor(&chan->vram);
        nvif_object_unmap(&chan->user);
        nvif_object_dtor(&chan->user);
        nvif_object_dtor(&chan->push_ctxdma);
        if (chan->push_map)
            iounmap(chan->push_map);
        if (chan->push_slot >= 0)
            chan->nv->push_slots &= ~BIT(chan->push_slot);
        kfree(chan);
        LEAVE();
    }
    *pchan = NULL;
}
