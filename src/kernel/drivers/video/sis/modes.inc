/* Display-service DOS transaction on the same SiS DDX owner.
 * Included by register.c; no chip programming. SPDX-License-Identifier: GPL-2.0-only */
static struct fb_device mode_desktop;
static const struct pci_func *mode_gpu;
static uint16_t mode_number;
static bool mode_prepared;
static unsigned mode_strikes;
static bool mode_adapter(const struct pci_func *p)
{ return sis_pci_supported(p,SIS_300) || sis_pci_supported(p,SIS_315); }
static bool mode_supported(const struct fb_device *f,uint16_t number)
{
    const struct dos_video_mode *m=dos_video_mode(number);
    const struct pci_func *p=display_driver_owner();
    if(!f || !f->present || !m || !p || !mode_adapter(p) || !dos_video_native_legacy(number) ||
       !engine.ddx_start || engine.quarantined || blocked || mode_strikes>=3 ||
       f->phys!=(p->bar[0]&~15u) || f->size<DOS_VBE_LEGACY_BYTES) return false;
    struct xddx_layout l={m->bpp,m->bpp,m->pitch/(m->bpp/8)};
    struct xddx_mode want={m->width,m->height,0};
    return !sis_port_mode_valid(p->device,&l,&want,bootinfo_get()->display.vram_bytes/1024);
}
static int mode_prepare(const struct fb_device *f,uint16_t number)
{
    if(!mode_supported(f,number)) return -EOPNOTSUPP;
    mode_desktop=*f; mode_gpu=display_driver_owner(); mode_prepared=true; mode_number=0;
    return 0;
}
static bool mode_frame_leased(void)
{
    const struct resource *r=registry_get(mode_desktop.handle);
    return r && r->generation==mode_desktop.generation && r->state==RS_QUIESCING && r->type==RES_MMIO &&
        r->start==mode_desktop.phys && r->end-r->start>=DOS_VBE_LEGACY_BYTES;
}
static void mode_frame(const struct dos_video_mode *m)
{
    engine.fb=(struct fb_device){.phys=mode_desktop.phys,.size=m->pitch*m->height,.mapped=cursor_mapping,
        .pitch=m->pitch,.width=m->width,.height=m->height,.bpp=m->bpp,.present=true,
        .generation=mode_desktop.generation,.handle=mode_desktop.handle,
        .red_size=m->bpp==16 ? 5 : 0,.red_pos=m->bpp==16 ? 11 : 0,
        .green_size=m->bpp==16 ? 6 : 0,.green_pos=m->bpp==16 ? 5 : 0,.blue_size=m->bpp==16 ? 5 : 0};
}
static int mode_begin(uint16_t number)
{
    const struct dos_video_mode *m=dos_video_mode(number);
    if(!mode_prepared || !mode_gpu || !m || !dos_video_native_legacy(number) || !mode_frame_leased()) return -EINVAL;
    if(engine.ddx || engine.active || engine.quarantined || mode_strikes>=3) return -EBUSY;
    int e=display_fullscreen_checkpoint("native-claim",0);
    if(e) return e;
    gpu=mode_gpu;
    engine.generation=probe300(gpu) ? SIS_300 : SIS_315;
    engine.cursor_offset=bootinfo_get()->display.vram_bytes-SIS_DDX_SCRATCH_BYTES;
    claim_cursor_phys=mode_desktop.phys+engine.cursor_offset;
    claim_scratch_end=mode_desktop.phys+bootinfo_get()->display.vram_bytes;
    if(!map_resources()) return -EIO;
    mode_frame(m);
    sis_ddx_bind(&engine,gpu,&ddx_services);
    e=engine.ddx_start(&engine);
    if(e) { mode_strikes++; return e; }
    mode_number=number;
    return 0;
}
static int mode_set(uint16_t number)
{
    const struct dos_video_mode *m=dos_video_mode(number);
    if(!mode_number || !engine.ddx || !mode_frame_leased() || !dos_video_native_legacy(number) || !m) return -EOPNOTSUPP;
    struct xddx_layout l={m->bpp,m->bpp,m->pitch/(m->bpp/8)};
    struct xddx_mode want={m->width,m->height,0};
    int e=sis_port_enter(engine.ddx,&l,&want);
    if(engine.access_failed) e=-EIO;
    if(e) { mode_number=0; mode_strikes++; engine.cpu_safe=false; sis_quarantine(&engine,"ddx_mode_failed"); return e; }
    mode_frame(m); mode_number=number; return 0;
}
static int mode_write(uint32_t at,const void *data,uint32_t bytes)
{
    if(!mode_number || !mode_frame_leased() || !cursor_mapping || at>DOS_VBE_LEGACY_BYTES ||
       bytes>DOS_VBE_LEGACY_BYTES-at || (!data && bytes)) return -EIO;
    memcpy(cursor_mapping+at,data,bytes); framebuffer_write_drain(); return 0;
}
static int mode_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m=dos_video_mode(mode_number);
    if(!out || !mode_number || !m || !cursor_mapping || !mode_frame_leased()) return -EOPNOTSUPP;
    uint32_t flags=0;
    if(!vmm_cache_alias_ok(mode_desktop.phys,DOS_VBE_LEGACY_BYTES,flags)) {
        flags=PTE_PCD|PTE_PWT;
        if(!vmm_cache_alias_ok(mode_desktop.phys,DOS_VBE_LEGACY_BYTES,flags)) return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=mode_desktop.phys,.bytes=DOS_VBE_LEGACY_BYTES,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.cache_flags=flags,.mapped=cursor_mapping};
    return 0;
}
static int mode_end(void)
{
    mode_number=0;
    int e=runtime_stop(&engine);
    if(!e) { engine.fb=mode_desktop; mode_prepared=false; }
    else mode_strikes++;
    return e;
}
static void mode_complete(bool recovered)
{ if(recovered && !engine.ddx) mode_prepared=false; }
static const struct display_mode_provider modes={
    .supported=mode_supported,.prepare=mode_prepare,.begin=mode_begin,.set_mode=mode_set,
    .write=mode_write,.lfb=mode_lfb,.end=mode_end,.complete=mode_complete,.indexed_dac_bits=8
};
