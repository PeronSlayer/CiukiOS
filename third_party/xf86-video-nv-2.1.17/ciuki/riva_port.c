/* X server role for the complete upstream NV03 DDX. MIT. */
#include "config.h"
#include "xddx.h"
#include "riva_include.h"
#include "riva_port.h"

static bool keep;
static bool display_dirty,restore_full,adjusting_frame;
static unsigned expected_vram;
int ciuki_riva_vram_ok(unsigned bytes) { return !expected_vram || bytes==expected_vram; }
void riva_port_expect_vram(struct xddx *p,unsigned bytes) { if(p && p==xddx_current)expected_vram=bytes; }
int ciuki_riva_keep(void) { return keep && !restore_full && !adjusting_frame; }
void ciuki_riva_restore_done(void)
{ if(!xddx_current || !xddx_current->fault)restore_full=display_dirty=false; }
int ciuki_riva_fault(void) { return !xddx_current || xddx_current->fault != NULL; }
void ciuki_riva_fail(const char *why) { if (xddx_current && !xddx_current->fault) xddx_current->fault=why; }
static Bool probe(DriverPtr d, int flags)
{
    (void)d;
    if (!xddx_current || xddx_current->pci.vendor != PCI_VENDOR_NVIDIA_SGS ||
        xddx_current->pci.device != PCI_CHIP_RIVA128) return FALSE;
    if (flags & PROBE_DETECT) return TRUE;
    /* nv_driver.c's NVProbe hands this exact chip to RivaGetScrnInfoRec. */
    static PciChipsets chips[] = {{PCI_CHIP_RIVA128, PCI_CHIP_RIVA128, RES_SHARED_VGA}, {-1, -1, 0}};
    Bool found=RivaGetScrnInfoRec(chips, PCI_CHIP_RIVA128);
    if(found)for(unsigned i=0;i<XDDX_MAX_SCREENS;i++)if(xddx_current->screens[i].scrn) {
        xddx_current->screens[i].scrn->maxHValue=4128;
        xddx_current->screens[i].scrn->maxVValue=2049;
    }
    return found;
}
static DriverRec nv03 = {.driverVersion = 20117, .driverName = "riva128", .Probe = probe};
int riva_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{
    if (device != PCI_CHIP_RIVA128 || !l || !m ||
        !((l->bpp == 8 && l->depth == 8) || (l->bpp == 16 && l->depth == 15) ||
          (l->bpp == 32 && l->depth == 24)) || l->pitch_pixels < 256 || l->pitch_pixels > 2048 ||
        (l->pitch_pixels & 31) || m->width<256 || m->width > l->pitch_pixels || m->height < 128 || m->height > 2048 ||
        (m->width & 7)) return -22;
    if (kb && (kb <= 32 || (uint64_t)l->pitch_pixels * (l->bpp / 8) * m->height > (kb - 32) * 1024u)) return -22;
    return 0; /* PreInit validates the actual default/EDID timing and clock. */
}
static void generation_end(ScrnInfoPtr s, bool failed)
{
    RivaPtr r = RivaPTR(s);
    if (!r) return;
    if (failed) {
        if (r->AccelInfoRec) XAADestroyInfoRec(r->AccelInfoRec);
        xfree(r->DGAModes); xfree(r->expandBuffer); xfree(r->ShadowPtr);
    }
    r->AccelInfoRec = NULL; r->CursorInfoRec = NULL; r->DGAModes = NULL;
    r->expandBuffer = NULL; r->ShadowPtr = NULL;
    if (r->I2C) xf86DestroyI2CBusRec(r->I2C, TRUE, TRUE);
    r->I2C = NULL;
    r->riva.PMC = NULL; /* remap the persistent upstream windows next ScreenInit */
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static bool kept(void) { return keep; }
static const struct xddx_wait waits[] = {
    {0x800010, 16, true, 0xffff, 0, 1}, {0x802010, 16, true, 0xffff, 0, 1},
    {0x804010, 16, true, 0xffff, 0, 1}, {0x808010, 16, true, 0xffff, 0, 1},
    {0x80a010, 16, true, 0xffff, 0, 1}, {0x80c010, 16, true, 0xffff, 0, 1},
    {0x4006b0, 32, true, 0, 0, 1}
};
static const char *const modules[] = {"ddc", NULL};
static const char *const *driver_modules(void) { return modules; }
/* Shared native I2C/DDC/EDID modules (fx-xddxinteg; the lane used its own
 * xf86i2c view, a hand-written DDC reader and -DXDDX_REAL_I2C). */
static bool driver_i2c(void) { return true; }
static bool driver_ddc(void) { return true; }
static int driver_abort_start(ScrnInfoPtr s)
{
    if (!s->vtSema) return 0; /* ScreenInit refused before mode programming. */
    RivaSync(s);
    if (ciuki_riva_fault()) return xddx_current->fault[0]=='e' ? -110 : -5;
    s->LeaveVT(s->scrnIndex,0);
    if (ciuki_riva_fault()) return -5;
    s->vtSema=FALSE;
    return 0;
}
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = {.driver_modules = driver_modules, .driver_i2c = driver_i2c,
    .driver_ddc = driver_ddc, .driver_abort_start = driver_abort_start};
static const struct xddx_driver driver = {&nv03, waits, sizeof(waits) / sizeof(*waits),
    riva_port_mode_valid, generation_end, last_row, kept, &hooks};

/* Boot only: use the saved firmware mode with the driver's engine loader.
 * Explicit modes take the complete original RivaModeInit path. */
int ciuki_riva_clock_ok(void *scrn)
{
    RivaPtr r=RivaPTR((ScrnInfoPtr)scrn);
    uint32_t pll=RIVA_READ32(r->riva.PRAMDAC[0x504/4]);
    unsigned m=pll&255,n=(pll>>8)&255,p=(pll>>16)&7;
    /* nv3UpdateArbitrationSettings divides by M and then by memory kHz.
     * Refuse an absent/uninitialized clock before that upstream arithmetic. */
    if(pll==0xffffffffu || !m || !n || !((r->riva.CrystalFreqKHz*n/m)>>p) || ciuki_riva_fault()) {
        ciuki_riva_fail("memory_clock_invalid");return 0;
    }
    return 1;
}
int ciuki_riva_attach_mode(void *scrn, void *mode)
{
    ScrnInfoPtr s = scrn;
    RivaPtr r = RivaPTR(s);
    if (!keep) return 0;
    (void)mode;
    vgaHWPtr v = VGAHWPTR(s);
    unsigned format = s->bitsPerPixel == 32 ? 3u : s->bitsPerPixel == 16 ? 2u : 1u;
    unsigned config = (unsigned)(s->displayWidth / 32) | format << 8 | 0x1000u;
    if ((r->SavedReg.config & 0x137fu) != config || (r->SavedReg.cursor1&1) || v->SavedReg.CRTC[0x0c] || v->SavedReg.CRTC[0x0d] ||
        (r->SavedReg.repaint0 & 31) || (r->SavedReg.horiz & 0x60) || (v->SavedReg.Attribute[0x13] & 7) ||
        (RIVA_READ32(r->riva.PMC[0x200/4]) & 0x1100u) != 0x1100u ||
        (RIVA_READ32(r->riva.PFIFO[0x1220/4]) & 1)) return -1;
    if (!r->ModeInit(s,mode) || ciuki_riva_fault()) return -1;
    if (!vgaHWCopyReg(&v->ModeReg,&v->SavedReg)) return -1;
    r->riva.LockUnlock(&r->riva,0);
    r->riva.LoadStateExt(&r->riva, &r->ModeReg);
    RivaResetGraphics(s);
    s->vtSema = TRUE;
    return ciuki_riva_fault() ? -1 : 1;
}
int ciuki_riva_kept_restore(void *scrn)
{
    if (!keep) return 0;
    if (display_dirty) { restore_full=true; return 0; }
    ScrnInfoPtr s = scrn;
    RivaPtr r = RivaPTR(s);
    /* No scanout was changed. The server synchronized and hid the cursor. */
    r->SavedReg.bpp = s->depth < 24 ? s->depth : 32;
    r->riva.LoadStateExt(&r->riva,&r->SavedReg);
    return 1;
}
int riva_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                   const struct xddx_option *o, unsigned count, struct xddx **out)
{
    if (!sv || !sv->physical_read || !sv->physical_write) return -22;
    /* These options need Linux fbdev or X window/rotation consumers. */
    for (unsigned i = 0; i < count; i++)
        if (!o || !xf86NameCmp(o[i].name, "UseFBDev") || !xf86NameCmp(o[i].name, "Rotate") ||
            !xf86NameCmp(o[i].name, "ShadowFB") || !xf86NameCmp(o[i].name, "ShowCache")) return -95;
    return xddx_open(&driver, pci, sv, o, count, out);
}
int riva_port_destroy(struct xddx *p)
{
    if(!p)return 0;
    if(p!=xddx_current)return -22;
    int e=xddx_destroy(p);
    if(e)return e;
    keep=false;expected_vram=0;ciuki_riva_restore_done();
    return 0;
}
int riva_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if(!p || p!=xddx_current || !l || !m)return -22;
    if(riva_port_mode_valid(p->pci.device,l,m,0))return -22;
    if(keep){int e=xddx_close(p);if(e)return e;}
    keep=false;return xddx_enter(p,l,m);
}
int riva_port_attach(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if(!p || p!=xddx_current || !l || !m)return -22;
    if(riva_port_mode_valid(p->pci.device,l,m,0))return -22;
    if(p->current){int e=xddx_close(p);if(e)return e;}
    keep=true;return xddx_enter(p,l,m);
}
int riva_port_leave(struct xddx *p) { return xddx_leave(p); }
int riva_port_close(struct xddx *p) { return xddx_close(p); }
int riva_port_sync(struct xddx *p) { return xddx_sync(p); }
/* 2D hand-back after a 3D client (fx-gpuhist round 15): the upstream DDX caches
 * its ROP/pattern state (pRiva->currentRop) and the clip, so a 3D stream that
 * programmed those objects makes the cache stale. RivaResetGraphics is the
 * upstream entry for exactly this (it is what a VT re-entry runs): pattern
 * shape, clip and ROP are reprogrammed and the cache re-seeded. */
int riva_port_reset_graphics(struct xddx *p)
{
    if (!p || p!=xddx_current) return -22;
    xddx_wait_begin();
    for (unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        ScrnInfoPtr s=p->screens[i].scrn;
        RivaPtr r=s?RivaPTR(s):NULL;
        if (!r || !r->riva.PMC || !r->riva.Rop || !r->riva.PGRAPH || !r->riva.Busy) continue;
        RivaSync(s);
        if (p->fault) return p->fault[0]=='e'?-110:-5;
        RivaResetGraphics(s);
        RivaSync(s);
        return p->fault ? p->fault[0]=='e'?-110:-5 : 0;
    }
    return -5;
}
int riva_port_idle(struct xddx *p)
{
    if (!p || p!=xddx_current) return -22;
    xddx_wait_begin();
    for (unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        ScrnInfoPtr s=p->screens[i].scrn;
        RivaPtr r=s?RivaPTR(s):NULL;
        if (!r || !r->riva.PMC || !r->riva.Rop || !r->riva.PGRAPH || !r->riva.Busy) continue;
        RivaSync(s);
        return p->fault ? p->fault[0]=='e'?-110:-5 : 0;
    }
    return -5;
}
int riva_port_restore_failed(struct xddx *p)
{
    if(!p || p!=xddx_current || p->fault)return -5;
    if(p->state!=XDDX_CLOSED)return 0;
    /* The production owner performs another idle proof before releasing
     * leases. Restore here, retaining the checked maps until close/destroy. */
    if (!p->current || !p->current->failed_start) return 0;
    xddx_wait_begin();
    return driver_abort_start(p->current->scrn);
}
int riva_port_fill(struct xddx *p,int x,int y,int w,int h,uint32_t c) { return xddx_fill(p,x,y,w,h,c); }
int riva_port_copy(struct xddx *p,int x,int y,int dx,int dy,int w,int h) { return xddx_copy(p,x,y,dx,dy,w,h); }
int riva_port_pattern(struct xddx *p,int x,int y,int w,int h,const uint8_t *b,uint32_t fg,uint32_t bg)
{ return xddx_pattern(p,x,y,w,h,b,fg,bg); }
int riva_port_expand(struct xddx *p,int x,int y,int w,int h,const uint8_t *b,unsigned stride,uint32_t fg,uint32_t bg)
{ return xddx_expand(p,x,y,w,h,b,stride,fg,bg); }
int riva_port_cursor_image(struct xddx *p,const uint8_t *s,const uint8_t *m) { return xddx_cursor_image(p,s,m); }
int riva_port_cursor_colors(struct xddx *p,uint32_t bg,uint32_t fg) { return xddx_cursor_colors(p,bg,fg); }
int riva_port_cursor_move(struct xddx *p,int x,int y) { return xddx_cursor_move(p,x,y); }
int riva_port_cursor_show(struct xddx *p,bool on) { return xddx_cursor_show(p,on); }
int riva_port_cursor_off(struct xddx *p)
{
    if(!p || p!=xddx_current)return -22;
    if(p->state!=XDDX_ACTIVE || !p->current || !p->current->cursor)return 0;
    /* Cursor control is independent of the draw engine. Isolate the old
     * engine fault for this one upstream hide, then retain it for callers. */
    const char *old=p->fault;p->fault=NULL;
    int e=xddx_cursor_show(p,false);
    if(!p->fault)p->fault=old;
    return e;
}
int riva_port_dpms(struct xddx *p,int mode)
{
    /* Even a partially failed display update requires the full saved state. */
    if(p && p==xddx_current && p->state==XDDX_ACTIVE && mode>=0 && mode<=3)display_dirty=true;
    return xddx_dpms(p,mode);
}
int riva_port_palette(struct xddx *p,unsigned start,unsigned count,const uint8_t *rgb)
{
    if(p && p==xddx_current && p->state==XDDX_ACTIVE && count && rgb && start<256 && count<=256-start)
        display_dirty=true;
    return xddx_palette(p,start,count,rgb);
}
const char *riva_port_fault(const struct xddx *p) { return xddx_fault(p); }
void riva_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
void riva_port_info(const struct xddx *p,struct riva_port_info *info)
{
    if(!info)return;
    memset(info,0,sizeof(*info));
    if (!p) return;
    info->state=p->state; info->kept=keep; info->engine_timeouts=p->engine_timeouts;
    if (!p->current) return;
    ScrnInfoPtr s=p->current->scrn;
    info->width=p->mode.width; info->height=p->mode.height; info->bpp=s->bitsPerPixel;
    info->depth=s->depth; info->pitch=s->displayWidth*(s->bitsPerPixel/8); info->vram_bytes=s->videoRam*1024;
    info->accel=p->current->xaa!=NULL; info->cursor=p->current->cursor!=NULL;
}

int riva_port_resident_rows(struct xddx *p,unsigned rows){return xddx_resident_rows(p,rows);}
int riva_port_adjust_frame(struct xddx *p,unsigned row)
{
    /* Boot attachment preserves the firmware viewport; an explicitly
     * admitted resident page must reach the original AdjustFrame instead. */
    adjusting_frame=true;
    int e=xddx_adjust_frame(p,row);
    adjusting_frame=false;
    if(p && p==xddx_current && (!e || p->fault))display_dirty=true;
    return e;
}
int riva_port_wait_vblank(struct xddx *p){return xddx_wait_vblank(p);}
