/* SPDX-License-Identifier: MIT
 * Retained PCI/heap power boundary for the actual Mesa+v3.3 composition.
 * Models BAR/VRAM/PRAMIN loss, not a complete physical GPU power reset.
 */
static struct {
    struct nv_mesa_io original;
    struct nv_mesa_config cfg;
    uint32_t pci[64];
    unsigned heap_live, releases, acquisitions, bios_maps;
} pm_model;
static int pm_model_master(void *ctx, int on)
{
    (void)ctx;
    pm_model.pci[1] = (pm_model.pci[1] & ~4u) | (on ? 4u : 0);
    return pm_model.original.bus_master(pm_model.original.ctx, on);
}
static int pm_model_read(void *ctx, uint16_t bdf, unsigned at, unsigned width, uint32_t *out)
{
    (void)ctx;
    if (bdf != pm_model.cfg.pci_bdf) return -ENODEV;
    assert(at < 256 && (width==1 || width==2 || width==4) && !(at & (width-1)));
    *out = pm_model.pci[at/4] >> ((at & 3)*8);
    if (width<4) *out &= (1u << (width*8))-1;
    return 0;
}
static int pm_model_write(void *ctx, uint16_t bdf, unsigned at, unsigned width, uint32_t value)
{
    (void)ctx;
    assert(bdf == pm_model.cfg.pci_bdf && at < 256 && (width==1 || width==2 || width==4) && !(at & (width-1)));
    uint32_t mask = width==4 ? UINT32_MAX : (1u << (width*8))-1;
    pm_model.pci[at/4] = (pm_model.pci[at/4] & ~(mask << ((at&3)*8))) | ((value&mask) << ((at&3)*8));
    if (at==4) assert(!pm_model.original.bus_master(pm_model.original.ctx, !!(value&4)));
    if (at==0x44 && (value&3)==3) {
        assert(!pm_model.heap_live && !(pm_model.pci[1]&7));
        memset(gpu.vram,0xa5,gpu.vram_bytes);memset(gpu.ramin,0,sizeof(gpu.ramin));
        pm_model.pci[4]=pm_model.pci[5]=0;
    }
    return 0;
}
static int pm_model_release(void *ctx)
{
    (void)ctx;assert(pm_model.heap_live && !(pm_model.pci[1]&7));
    if (gpu.agp_gatt) {
        assert(!model_agp.maps);
        for (unsigned i=0;i<NVGM_PAGES;i++) assert(!gpu.agp_gatt[i]);
    }
    pm_model.heap_live=0;pm_model.releases++;return 0;
}
static int pm_model_acquire(void *ctx, uint32_t first, uint32_t bytes, volatile uint8_t **out)
{
    (void)ctx;assert(!pm_model.heap_live && first==pm_model.cfg.heap_first && bytes==pm_model.cfg.heap_bytes);
    pm_model.heap_live=1;pm_model.acquisitions++;*out=pm_model.cfg.heap;return 0;
}
static void *pm_model_bios_map(void *ctx,uint32_t bytes)
{ (void)ctx;assert(!pm_model.heap_live && bytes==pm_model.cfg.bar1_bytes);pm_model.bios_maps++;return gpu.vram; }
static void pm_model_bios_unmap(void *ctx,void *map,uint32_t bytes)
{ (void)ctx;assert(map==gpu.vram && bytes==pm_model.cfg.bar1_bytes); }
static void pm_model_init(struct nv_mesa_io *io,const struct nv_mesa_config *cfg)
{
    memset(&pm_model,0,sizeof(pm_model));pm_model.original=*io;pm_model.cfg=*cfg;
    pm_model.pci[0]=0x10deu | (uint32_t)cfg->pci_device<<16;
    pm_model.pci[1]=0x00100002u;pm_model.pci[4]=cfg->bar0;pm_model.pci[5]=cfg->bar1;
    pm_model.pci[0x34/4]=0x40;pm_model.pci[0x40/4]=1 | (gpu.agp_gatt ? 0x5000 : 0);
    if (gpu.agp_gatt) { pm_model.pci[0x50/4]=2;pm_model.pci[0x54/4]=0x217; }
    pm_model.heap_live=1;
    io->pci_read=pm_model_read;io->pci_write=pm_model_write;io->bus_master=pm_model_master;
    io->heap_release=pm_model_release;io->heap_acquire=pm_model_acquire;
    io->bios_fb_map=pm_model_bios_map;io->bios_fb_unmap=pm_model_bios_unmap;
}
