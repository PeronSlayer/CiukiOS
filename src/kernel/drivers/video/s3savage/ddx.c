/* X.Org Savage DDX platform boundary.
 * Register programs come exclusively from the pinned upstream routines.
 * SPDX-License-Identifier: MIT */
#include "ddx.h"
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
#include "../../../../../third_party/xf86-video-savage-2.3.9/ciuki/xserver.h"

/* X server error-reporting convention: retain the first error until the
 * entry point returns. Never invent success from a failed firmware service. */
static void failed(struct savage_ddx *d, int error)
{ if (!d->error && error) d->error = error < 0 ? error : -5; }
static uint32_t port_read(struct savage_ddx *d, uint32_t offset, unsigned width)
{
    uint32_t value=0;
    if (!d->error) failed(d,d->services.read(d->services.ctx,offset,width,&value));
    return value;
}
static void port_write(struct savage_ddx *d, uint32_t offset, unsigned width, uint32_t value)
{
    if (!d->error) failed(d,d->services.write(d->services.ctx,offset,width,value));
}
static void port_delay(struct savage_ddx *d, unsigned us)
{ if (!d->error) failed(d,d->services.checked_delay_us(d->services.ctx,us)); }
static int pci_device_map_range(struct pci_device *p, unsigned long base, unsigned long size,
                                unsigned flags, void **out)
{
    struct savage_ddx *d=p->port;
    if (d->error) return d->error;
    int e=d->services.checked_map(d->services.ctx,base,size,
                         (flags&PCI_DEV_MAP_FLAG_WRITE_COMBINE)!=0,out);
    failed(d,e);
    if (!e) {
        bool retained=false;
        for (unsigned i=0;i<3;i++) if (!d->maps[i].address) {
            d->maps[i].address=*out;d->maps[i].bytes=size;retained=true;break;
        }
        if (!retained) failed(d,-16);
    }
    return d->error;
}
static int pci_device_unmap_range(struct pci_device *p, void *address, unsigned long size)
{
    struct savage_ddx *d=p->port;
    int e=d->services.checked_unmap(d->services.ctx,address,size);
    failed(d,e);
    if (!e) for (unsigned i=0;i<3;i++) if (d->maps[i].address==address && d->maps[i].bytes==size) {
        d->maps[i].address=NULL;break;
    }
    return e;
}
/* Presence is checked only after upstream MapMem enabled MMIO. Checking
 * before SavageEnableMMIO would reject a valid firmware-disabled aperture. */
static int mapped_presence(struct savage_ddx *d)
{
    uint32_t at=(d->sav.Chipset==S3_SAVAGE3D || d->sav.Chipset==S3_SAVAGE_MX)?0x48c00:0x48c60;
    if(port_read(d,at,4)==UINT32_MAX)failed(d,-5);
    return d->error;
}
static CARD8 read_crtc(vgaHWPtr h, unsigned index);
static void write_crtc(vgaHWPtr h, unsigned index, unsigned value);
static CARD8 read_seq(vgaHWPtr h, unsigned index);
static void write_seq(vgaHWPtr h, unsigned index, unsigned value);
static CARD8 read_status(vgaHWPtr h);
static void vgaHWSave(ScrnInfoPtr s, vgaRegPtr out, unsigned flags)
{
    struct savage_ddx *d=PORT(SAVPTR(s));
    if (!d->error) failed(d,d->services.vga_save(d->services.ctx,out,flags));
}
static void vgaHWRestore(ScrnInfoPtr s, vgaRegPtr in, unsigned flags)
{
    struct savage_ddx *d=PORT(SAVPTR(s));
    if (!d->error) failed(d,d->services.vga_restore(d->services.ctx,in,flags));
}
static Bool vgaHWInit(ScrnInfoPtr s, DisplayModePtr mode)
{
    struct savage_ddx *d=PORT(SAVPTR(s));
    if (!d->error) failed(d,d->services.vga_init(d->services.ctx,mode,&s->vga->ModeReg));
    return !d->error;
}
static void vgaHWProtect(ScrnInfoPtr s, Bool protect)
{
    struct savage_ddx *d=PORT(SAVPTR(s));
    if (!d->error) failed(d,d->services.vga_protect(d->services.ctx,protect!=0));
}
static void xf86ExecX86int10(xf86Int10InfoPtr r)
{
    struct savage_ddx *d=(void *)((char *)r - offsetof(struct savage_ddx,int10));
    unsigned function=r->ax;
    if (!d->error) {
        if (function==0x4f01 && d->bios_scratch_active) {
            /* fx-q3native: the broker substitutes its own real-mode scratch
             * for ES:DI and returns it (DI=0800h). VBE 4F01h changes only AX,
             * so under xorg-server's int10 ES:DI still name the page the
             * caller allocated (SEG_ADDR/SEG_OFF of xf86Int10AllocPages).
             * Give upstream exactly that: SavageGetBIOSModes issues its next
             * 4F14h/0201h without clearing the registers. */
            uint16_t es=r->es;uint32_t di=r->di;
            memset(d->bios_scratch,0,256);
            failed(d,d->services.int10_data ? d->services.int10_data(d->services.ctx,r,d->bios_scratch,256) : -95);
            r->es=es;r->di=di;
        } else failed(d,d->services.int10(d->services.ctx,r));
        /* fx-q3lease: only the transport (a refused, faulted or timed-out
         * firmware call) is an error here. A VBE status other than 004Fh is
         * the BIOS's answer and upstream reads it where it matters, exactly
         * like xorg-server's xf86ExecX86int10: savage_vbe.c ignores it for
         * SavageGetBIOSModes (4F01h per listed mode, 4F14h/0201h refresh
         * query), SavageGetDevice (4F14h/0103h) and the refresh/device sets
         * of SavageSetVESAMode, and VBESetVBEMode checks its own 4F02h. On a
         * 1024x768 panel the S3 BIOS answers 014Fh for listed modes it does
         * not drive; turning that into -EIO faulted every ScreenInit. */
    }
}
static Bool VBESetVBEMode(vbeInfoPtr vbe, int mode, void *crtc)
{
    (void)crtc;
    struct savage_ddx_int10 *r=vbe->pInt10;
    *r=(struct savage_ddx_int10){.num=0x10,.ax=0x4f02,.bx=(uint16_t)mode};
    xf86ExecX86int10(r);
    struct savage_ddx *d=(void *)((char *)r - offsetof(struct savage_ddx,int10));
    if (r->ax!=0x004f) failed(d,-5);
    return !d->error;
}
static void SavageUpdateKey(ScrnInfoPtr s,int r,int g,int b)
{
    (void)r;(void)g;(void)b;
    /* CiukiOS colormaps have no X server overlay pixmap to repaint. */
    if(SAVPTR(s)->FBStart2nd)failed(PORT(SAVPTR(s)),-95);
}
static DevUnion *xf86GetEntityPrivate(int entity, int index)
{
    (void)entity; (void)index;
    return gpScrn ? &PORT(SAVPTR(gpScrn))->entity_private : NULL;
}
static void *xf86Int10AllocPages(xf86Int10InfoPtr r,unsigned pages,int *real)
{
    struct savage_ddx *d=(void *)((char *)r - offsetof(struct savage_ddx,int10));
    if (pages!=1 || d->bios_scratch_active) { failed(d,-16);return NULL; }
    d->bios_scratch_active=true;*real=0x10000;return d->bios_scratch;
}
static void xf86Int10FreePages(xf86Int10InfoPtr r,void *address,unsigned pages)
{
    struct savage_ddx *d=(void *)((char *)r - offsetof(struct savage_ddx,int10));
    if (address!=d->bios_scratch || pages!=1) failed(d,-22);
    d->bios_scratch_active=false;
}
static void port_panel_monitor(struct savage_ddx *d)
{
    /* Monitor constraints are server services. Keep clocks in kHz. */
    struct xddx_crtc_mode native;
    if (!xddx_resolve_mode((unsigned)d->sav.PanelX,(unsigned)d->sav.PanelY,d->edid,&native))
        d->sav.maxClock=d->lcd_clock_khz ? (int)d->lcd_clock_khz : native.Clock;
}
/* Upstream cursor wait has no bound. Bound the service without changing its
 * two-edge sequence; failure aborts the operation through the error latch. */
static void port_hsync(ScrnInfoPtr s, unsigned count)
{
    struct savage_ddx *d=PORT(SAVPTR(s));
    for (unsigned edge=0;edge<count*2 && !d->error;edge++) {
        unsigned i=0;
        while ((read_status(s->vga)&1)==(edge%2 ? 0u : 1u) && ++i<65536 && !d->error) {}
        if (i==65536) failed(d,-110);
    }
}
/* fx-deskaccel: the server side of EXA registration (xorg-server 1.7.7
 * exa/exa.c exaDriverAlloc/exaDriverInit). The record lives in the port
 * context; Init applies the server's own acceptance checks (version, base
 * address, offscreen bounds, the mandatory Solid and Copy hooks) and marks
 * the record live. No pixmap migration or offscreen manager runs here: the
 * kernel offers the engine-only rows to the desktop (CIUKI_ACCEL_OFFSCREEN),
 * whose EXA manager (apps/desktop/accel_backend.c) places its caches. */
static ExaDriverPtr exaDriverAlloc(void)
{
    if (!gpScrn) return NULL;
    struct savage_ddx *d=PORT(SAVPTR(gpScrn));
    memset(&d->exa,0,sizeof(d->exa)); d->exa_ready=false;
    return &d->exa;
}
static Bool exaDriverInit(ScreenPtr screen, ExaDriverPtr info)
{
    struct savage_ddx *d=PORT(SAVPTR(xf86ScreenToScrn(screen)));
    if (!info || info!=&d->exa || info->exa_major!=2 || info->exa_minor>5 || !info->memoryBase ||
        info->offScreenBase>info->memorySize || !info->PrepareSolid || !info->Solid || !info->DoneSolid ||
        !info->PrepareCopy || !info->Copy || !info->DoneCopy || !info->WaitMarker) return FALSE;
    d->exa_ready=true;
    return TRUE;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../../../../../third_party/xf86-video-savage-2.3.9/ciuki/entrypoints.inc"
#pragma GCC diagnostic pop
#ifdef SAVAGE_DDX_HOST_TEST
void savage_ddx_test_clock(unsigned frequency,unsigned *m,unsigned *n,unsigned *r)
{ SavageCalcClock(frequency,1,1,127,0,4,180000,360000,m,n,r); }
#endif

static int port_unsupported_rop(int rop)
{ (void)rop; failed(PORT(SAVPTR(gpScrn)),-95); return 0; }
static int XAAHelpPatternROP(ScrnInfoPtr s, int *fg, int *bg, unsigned mask, int *rop)
{
    (void)fg; (void)bg;
    if (mask!=PORT(SAVPTR(s))->xaa.FullPlanemask) { failed(PORT(SAVPTR(s)),-95); return 0; }
    bool source=!NO_SRC_ROP(*rop);
    *rop=SavageGetSolidROP(*rop);
    return source ? ROP_PAT : 0;
}
static void port_fb_write(struct savage_ddx *d, uint32_t offset, const void *data, uint32_t bytes)
{
    if (!d->error) failed(d,d->services.fb_write ?
        d->services.fb_write(d->services.ctx,offset,data,bytes) : -95);
}
/* fx-q3cpu round 7: ShadowWait/ShadowWaitQueue's status words (generate.py
 * routes their ShadowVirtual reads here). Only while the owner has turned
 * the waits over; errors latch and end the wait as a failed register read
 * does (PATCHES.md item 6). */
static CARD32 port_shadow_word(struct savage_ddx *d, int word)
{
    uint32_t value=0;
    if (d->error) return 0;
    if (!d->shadow_waits || word<0 || word>2 || !d->services.status_read) { failed(d,-95); return 0; }
    failed(d,d->services.status_read(d->services.ctx,(unsigned)word,&value));
    return value;
}
static void port_bci_bulk(struct savage_ddx *d, volatile CARD32 *dst, const CARD32 *src, unsigned words)
{
    uint32_t offset=(uint32_t)((uintptr_t)dst-(uintptr_t)d->sav.MapBase);
    for (unsigned i=0;i<words && !d->error;i++) {
        uint32_t word;memcpy(&word,src+i,4);
        port_write(d,offset+i*4,4,word);
    }
}

static CARD8 read_crtc(vgaHWPtr h, unsigned index)
{
    port_write(h->port,0x8000+h->IOBase+4,1,(CARD8)index);
    return (CARD8)port_read(h->port,0x8000+h->IOBase+5,1);
}
static void write_crtc(vgaHWPtr h, unsigned index, unsigned value)
{
    port_write(h->port,0x8000+h->IOBase+4,1,(CARD8)index);
    port_write(h->port,0x8000+h->IOBase+5,1,(CARD8)value);
}
static CARD8 read_seq(vgaHWPtr h, unsigned index)
{
    port_write(h->port,0x83c4,1,(CARD8)index);
    return (CARD8)port_read(h->port,0x83c5,1);
}
static void write_seq(vgaHWPtr h, unsigned index, unsigned value)
{
    port_write(h->port,0x83c4,1,(CARD8)index);
    port_write(h->port,0x83c5,1,(CARD8)value);
}
static CARD8 read_status(vgaHWPtr h)
{ return (CARD8)port_read(h->port,0x8000+h->IOBase+0xa,1); }

size_t savage_ddx_context_bytes(void) { return sizeof(struct savage_ddx); }
size_t savage_ddx_context_align(void) { return _Alignof(struct savage_ddx); }
static bool services_valid(const struct savage_ddx_services *s)
{
    return s && s->checked_map && s->checked_unmap && s->read && s->write && s->checked_delay_us &&
        s->vga_init && s->vga_save && s->vga_restore && s->vga_protect;
}
int savage_ddx_open(void *memory, size_t bytes, const struct savage_ddx_config *c,
                    const struct savage_ddx_services *services, struct savage_ddx **out)
{
    const struct savage_ddx_bios_mode *bios=c ? c->bios_modes : NULL;
    unsigned count=c ? c->bios_mode_count : 0;
    if (!memory || bytes<sizeof(struct savage_ddx) ||
        (uintptr_t)memory%_Alignof(struct savage_ddx) || !out || !c ||
        !services_valid(services) || (count && !bios) || count>SAVAGE_DDX_MAX_BIOS_MODES ||
        (c->use_bios && !services->int10) ||
        c->vendor!=0x5333 || !c->vram_bytes || c->vram_bytes>0x10000000 ||
        c->usable_fb_bytes>c->vram_bytes || c->usable_fb_bytes<1024*1024 ||
        c->cob_offset>=c->vram_bytes || c->cob_index>7 ||
        (c->cursor_offset && ((c->cursor_offset&4095) ||
            c->cursor_offset>c->vram_bytes-4096 || c->usable_fb_bytes>c->cursor_offset))) return -22;
    int chipset=0;
    for (const PciChipsets *p=SavagePciChipsets;p->PCIid>=0;p++)
        if (p->PCIid==c->device) { chipset=p->numChipset; break; }
    if (!chipset) return -95;
    for (unsigned i=0;i<count;i++) {
        if (!bios[i].width || !bios[i].height || bios[i].number<=0x13 ||
            bios[i].number>0x1ff || !bios[i].count || bios[i].count>SAVAGE_DDX_MAX_REFRESH) return -22;
        for (unsigned j=0;j<bios[i].count;j++) if (!bios[i].refresh[j]) return -22;
    }
    struct savage_ddx *d=memory;
    memset(d,0,sizeof(*d));
    d->services=*services;
    d->pci.port=d;
    for (unsigned i=0;i<3;i++) {
        d->pci.regions[i].base_addr=c->bar[i];
        d->pci.regions[i].size=c->bar_bytes[i];
    }
    d->sav=(SavageRec){.Chipset=chipset,.ChipId=c->device,.PciInfo=&d->pci,
        .vgaIOBase=0x3d0,.videoRambytes=(int)c->vram_bytes,
        .videoRamKbytes=(int)(c->vram_bytes/1024),.endfb=(int)c->usable_fb_bytes,
        .cobOffset=c->cob_offset,.cobIndex=c->cob_index,
        .UseBIOS=c->use_bios && count!=0,.pVbe=services->int10?&d->vbe:NULL,.MCLK=0,.hwc_on=FALSE,
        .bDisableTile=chipset==S3_SUPERSAVAGE || c->disable_tile,
        .disableCOB=c->disable_cob,.bciThresholdLo=c->bci_threshold_lo,
        .bciThresholdHi=c->bci_threshold_hi,.CrtOnly=c->crt_only,.ForceInit=c->force_init,
        .ShadowStatus=c->shadow_status && c->shadow_physical,.ShadowPhysical=c->shadow_physical,
        .ConfigShadowStatus=c->shadow_area && c->cursor_offset,
        .hwcursor=TRUE,.CursorKByte=(int)(c->cursor_offset/1024),.CursorInfoRec=&d->cursor};
    d->cursor.Flags=chipset==S3_SAVAGE4 ? 0 : HARDWARE_CURSOR_TRUECOLOR_AT_8BPP;
    d->xscreen.ciuki_scrn=&d->screen;
    d->screen=(ScrnInfoRec){.driverPrivate=&d->sav,.vga=&d->vga,.currentMode=&d->current,.colorKey=-1,.entityList=d->entities,.pScreen=&d->xscreen};
    d->vga=(vgaHWRec){.IOBase=0x3d0,.port=d,.readCrtc=read_crtc,.writeCrtc=write_crtc,
        .readSeq=read_seq,.writeSeq=write_seq,.readST01=read_status};
    d->vbe.pInt10=&d->int10;
    d->table.NumModes=(uint16_t)count;
    for (unsigned i=0;i<count;i++) {
        memcpy(d->refresh[i],bios[i].refresh,bios[i].count);
        d->table.Modes[i]=(SavageModeEntry){bios[i].width,bios[i].height,
            bios[i].number,bios[i].count,d->refresh[i]};
    }
    _Static_assert(offsetof(SavageModeTableRec,Modes)==offsetof(struct savage_ddx,table.Modes)-offsetof(struct savage_ddx,table),"DDX BIOS table prefix");
    d->sav.ModeTable=(SavageModeTablePtr)&d->table;
    /* fx-hlshell: a catalogue enumerated earlier in this boot for this depth
     * (upstream builds it once, at PreInit): catalogue() keeps it. */
    if (count && c->bios_modes_depth) {
        if (c->bios_modes_depth!=8 && c->bios_modes_depth!=15 && c->bios_modes_depth!=16 && c->bios_modes_depth!=32)
            return -22;
        d->catalogue_bpp=c->bios_modes_depth;
    }
    d->page_phys=c->shadow_status ? c->shadow_physical : 0;
    d->entity_private.ptr=&d->entity;
    d->entity.HasSecondary=c->primary || c->secondary;
    d->sav.IsPrimary=c->primary;d->sav.IsSecondary=c->secondary;
    d->sav.TvOn=c->tv_on || c->pal;d->sav.PAL=c->pal;d->sav.dvi=c->dvi;
    d->sav.TVSizeX=720;d->sav.TVSizeY=c->pal ? 576 : 480;
    d->edid=c->edid;d->lcd_clock_khz=c->lcd_clock_khz;
    d->requested_bios=c->use_bios;
    if (c->bios_mode_id_count>256 || (c->bios_mode_id_count && !c->bios_mode_ids)) return -22;
    for (unsigned i=0;i<c->bios_mode_id_count;i++) d->mode_ids[i]=c->bios_mode_ids[i];
    d->mode_ids[c->bios_mode_id_count]=0xffff;
    struct {const char *name; Bool *value;} options[]={
        {"UseBIOS",&d->sav.UseBIOS},{"DisableTile",&d->sav.bDisableTile},
        {"DisableCOB",&d->sav.disableCOB},{"CrtOnly",&d->sav.CrtOnly},
        {"TvOn",&d->sav.TvOn},{"PAL",&d->sav.PAL},{"DVI",&d->sav.dvi},
        {"ForceInit",&d->sav.ForceInit},{"NoAccel",&d->sav.NoAccel},
        {"ShadowFB",&d->sav.shadowFB},{"IgnoreEDID",&d->sav.IgnoreEDID}};
    for (unsigned i=0;i<sizeof(options)/sizeof(options[0]);i++) {
        bool value=*options[i].value!=0;
        int e=xddx_option_bool(c->options,c->option_count,options[i].name,&value);
        if (e<0) return e;
        if (e) *options[i].value=value;
    }
    unsigned lcd=d->lcd_clock_khz;
    int option=xddx_option_int(c->options,c->option_count,"LCDClockKHz",&lcd);
    if (option<0 || lcd>250000) return -22;
    option=xddx_option_clock(c->options,c->option_count,"LCDClock",&lcd);
    if(option<0 || lcd>250000)return -22;
    d->lcd_clock_khz=lcd;
    if(d->sav.shadowFB)d->sav.NoAccel=TRUE;
    bool hw=!d->sav.shadowFB,sw=false;
    if(xddx_option_bool(c->options,c->option_count,"HWCursor",&hw)<0 ||
        xddx_option_bool(c->options,c->option_count,"SWCursor",&sw)<0)return -22;
    d->sav.hwcursor=hw && !sw;
    /* The existing owner exposes PIO primitives, not the X server's raw
     * AGP mappings, overlay window, rotation or shadow-status allocation. */
    const char *server_only[]={"Rotate","Overlay","TransparencyKey","ShadowStatus","BCIforXv","AGPforXv",
        "DmaMode","DmaType","BusType","AGPMode","AGPSize","DRI"};
    for(unsigned i=0;i<sizeof(server_only)/sizeof(server_only[0]);i++)
        if(xddx_option_string(c->options,c->option_count,server_only[i]))return -95;
    bool use_bios=d->requested_bios;
    option=xddx_option_bool(c->options,c->option_count,"UseBIOS",&use_bios);
    if(option<0)return option;
    d->requested_bios=use_bios;
    if(d->sav.IgnoreEDID)d->edid=NULL;
    if(d->sav.PAL){d->sav.TvOn=true;d->sav.TVSizeY=576;}
    if(d->sav.TvOn)SavageGetTvMaxSize(&d->sav);
    d->entity.pPrimaryScrn=c->primary?&d->screen:NULL;
    d->entity.pSecondaryScrn=c->secondary?&d->screen:NULL;
    d->screen.videoRam=(int)c->vram_bytes/1024;
    d->sav.HasCRTC2=chipset==S3_SAVAGE_MX || chipset==S3_SUPERSAVAGE;
    if(c->primary || c->secondary){
        if(!d->sav.HasCRTC2 || !c->use_bios)return -95;
        d->screen.videoRam/=2;
        d->screen.fbOffset=c->secondary?(int)c->vram_bytes/2:0;
    }
    d->sav.maxClock=250000;
    SavageInitStatus(&d->screen);
    d->state=SAVAGE_DDX_READY;
    *out=d;
    return 0;
}
static int catalogue(struct savage_ddx *d,unsigned bpp)
{
    if (d->catalogue_bpp==bpp || d->mode_ids[0]==0xffff) return 0;
    if (d->requested_bios) {
        VbeInfoBlock info={d->mode_ids};
        memset(d->table.Modes,0,sizeof(d->table.Modes));
        d->table.NumModes=SavageGetBIOSModes(&d->sav,&info,(int)bpp,d->table.Modes);
        if (d->error) return d->error;
        d->sav.UseBIOS=d->table.NumModes!=0;
    }
    d->catalogue_bpp=bpp;return 0;
}
/* fx-gpuhist round 27 (lead decision 5): `bpp` of this interface is the X depth where it differs, 15 for the RGB 5-5-5
 * format xf86-video-savage 2.3.9 offers (savage_driver.c SavagePreInit: depth 15 at requiredBpp 16; SavageModeInit
 * CR67 = 0x20/0x30 "15bpp"; savage_xaa.c PlaneMask 0x7FFF): 16 bits per pixel in memory. */
static unsigned storage_bits(unsigned bpp) { return bpp==15 ? 16u : bpp; }
static int timing_valid(const struct savage_ddx *d, const DisplayModeRec *m, unsigned depth)
{
    unsigned bpp=storage_bits(depth);
    if (!d || !m || (depth!=8 && depth!=15 && depth!=16 && depth!=32) ||
        m->Clock<10000 || m->Clock>250000 || m->HDisplay<256 || m->HDisplay>2048 ||
        m->VDisplay<200 || m->VDisplay>2048 || m->HTotal<m->HDisplay || m->HTotal>4096 ||
        m->VTotal<m->VDisplay || m->VTotal>4096 || m->CrtcHDisplay!=m->HDisplay ||
        m->CrtcVDisplay!=m->VDisplay || m->CrtcHTotal!=m->HTotal || m->CrtcVTotal!=m->VTotal ||
        m->CrtcHSyncStart<m->CrtcHDisplay || m->CrtcHSyncEnd<m->CrtcHSyncStart ||
        m->CrtcHSyncEnd>m->CrtcHTotal || m->CrtcVSyncStart<m->CrtcVDisplay ||
        m->CrtcVSyncEnd<m->CrtcVSyncStart || m->CrtcVSyncEnd>m->CrtcVTotal ||
        (uint64_t)((m->HDisplay*(bpp/8)+127)&~127)*m->VDisplay>(unsigned)d->sav.endfb)
        return -22;
    return 0;
}
int savage_ddx_valid_mode(struct savage_ddx *d, const struct savage_ddx_mode *m, unsigned bpp)
{
    int e=timing_valid(d,m,bpp);
    if (e) return e;
    if (d->mapped && (e=catalogue(d,bpp))) return e;
    unsigned max_clock=bpp==32?220000:250000;
    if(d->sav.DisplayType==MT_LCD && d->lcd_clock_khz && d->lcd_clock_khz<max_clock)max_clock=d->lcd_clock_khz;
    if((unsigned)m->Clock>max_clock)return -95;
    if((d->sav.IsPrimary || d->sav.IsSecondary) && !d->sav.UseBIOS)return -95;
    if(d->sav.IsSecondary && d->sav.Chipset==S3_SAVAGE_MX && bpp>16 && !d->sav.NoAccel)return -95;
    DisplayModeRec mode=*m;
    return SavageValidMode(&d->screen,&mode,FALSE,0)==MODE_OK ? 0 : -95;
}
static void set_format(struct savage_ddx *d, unsigned depth)
{
    unsigned bpp=storage_bits(depth);
    d->screen.bitsPerPixel=(int)bpp;
    d->screen.depth=depth==32 ? 24 : (int)depth;   /* round 27: depth 15 stays 15 (SavageModeInit, XAA, cursor) */
    d->screen.virtualX=d->screen.displayWidth=d->current.HDisplay;
    d->screen.virtualY=d->current.VDisplay;
    d->sav.primStreamBpp=(int)bpp;
    d->sav.Bpp=(int)bpp/8;
    d->sav.Bpl=d->current.HDisplay*(int)bpp/8;
    d->sav.ScissB=d->current.VDisplay;
    d->xaa.FullPlanemask=bpp==32 ? UINT32_MAX : (1u<<(unsigned)d->screen.depth)-1;   /* XAA: the depth's planes */
}
/* fx-q3cpu round 7: the DDX's register waits (SavageInitStatus), with
 * ShadowVirtual NULL so WaitQueue4/WaitIdle4/WaitIdleEmpty4 keep reading
 * MM48C60, and the port's NoPCIRetry (unset: WaitQueue4 returns at once,
 * savage_driver.c 505-506; the owner bounds every burst). */
static void register_waits(struct savage_ddx *d)
{
    d->sav.ShadowVirtual=NULL; d->sav.NoPCIRetry=FALSE; d->shadow_waits=false;
    SavageInitStatus(&d->screen);
}
/* SavageScreenInit's order (savage_driver.c 3256-3257, before ModeInit):
 * SavageInitShadowStatus with ConfigShadowStatus, ShadowCounter 0; then the
 * DRI page the owner programmed, as SAVAGEDRIScreenInit replaces the area
 * (savage_dri.c 658-686). The waits stay on the registers until the owner
 * qualifies the shadow and turns them over (savage_ddx_shadow_waits). */
static void shadow_program(struct savage_ddx *d)
{
    SavageInitShadowStatus(&d->screen);
    d->sav.ShadowCounter=0;
    if (d->page_phys) { d->sav.ShadowStatus=TRUE; d->sav.ShadowPhysical=d->page_phys; }
    register_waits(d);
}
int savage_ddx_screen_init(struct savage_ddx *d, const struct savage_ddx_mode *m, unsigned bpp)
{
    if (!d || d->state!=SAVAGE_DDX_READY) return -16;
    int e=timing_valid(d,m,bpp);
    if (e) return e;
    d->error=0;gpScrn=&d->screen;
    if (!SavageMapMem(&d->screen)) { d->state=SAVAGE_DDX_FAULT; return d->error ? d->error : -5; }
    d->mapped=true;
    if(mapped_presence(d)){d->state=SAVAGE_DDX_FAULT;return d->error;}
    SavageDetectOutput(&d->screen);
    if (d->sav.DisplayType==MT_LCD) SavageGetPanelInfo(&d->screen);
    if (d->error) { d->state=SAVAGE_DDX_FAULT; return d->error; }
    if ((e=savage_ddx_valid_mode(d,m,bpp))) { d->state=SAVAGE_DDX_FAULT; return e; }
    d->current=*m;
    set_format(d,bpp);
    SavageSave(&d->screen);
    if (!d->error) d->saved=true;
    shadow_program(d);
    if (!d->error && !SavageModeInit(&d->screen,&d->current)) failed(d,-5);
    d->state=d->error ? SAVAGE_DDX_FAULT : SAVAGE_DDX_ACTIVE;
    return d->error;
}
static int attach(struct savage_ddx *d,const struct savage_ddx_mode *m,unsigned bpp,unsigned pitch,bool reset)
{
    if (!d || d->state!=SAVAGE_DDX_READY || !m || m->HDisplay<1 || m->VDisplay<1 ||
        m->HDisplay>2048 || m->VDisplay>2048 || (bpp!=8 && bpp!=15 && bpp!=16 && bpp!=32) ||
        pitch<storage_bits(bpp)/8u*(unsigned)m->HDisplay || pitch%(storage_bits(bpp)/8u)) return -22;
    d->error=0;gpScrn=&d->screen;
    if (!SavageMapMem(&d->screen)) { d->state=SAVAGE_DDX_FAULT;return d->error?d->error:-5; }
    d->mapped=true;
    if(mapped_presence(d)){d->state=SAVAGE_DDX_FAULT;return d->error;}
    d->current=*m;set_format(d,bpp);
    SavageDetectOutput(&d->screen);
    if(d->sav.DisplayType==MT_LCD)SavageGetPanelInfo(&d->screen);
    d->screen.virtualX=d->screen.displayWidth=(int)(pitch/(storage_bits(bpp)/8u));
    d->sav.Bpl=(int)pitch;
    SavageSave(&d->screen);
    /* fx-modeset round 2 (F4): upstream EnterVT's order, SavageModeInit ->
     * SavageWriteMode(..., TRUE): SavageGEReset "if (Entering)" before
     * SavageInitialize2DEngine and SavageSetGBD (xf86-video-savage 2.3.9
     * savage_driver.c 2875-2876, 2904-2909); from_timeout 0 as there. */
    if (!d->error && reset) SavageGEReset(&d->screen,0,__LINE__,__FILE__);
    if (!d->error) {
        shadow_program(d);
        SavageInitialize2DEngine(&d->screen);
        SavageSetGBD(&d->screen);
    }
    d->state=d->error?SAVAGE_DDX_FAULT:SAVAGE_DDX_ACTIVE;
    return d->error;
}
int savage_ddx_attach(struct savage_ddx *d,const struct savage_ddx_mode *m,unsigned bpp,unsigned pitch)
{ return attach(d,m,bpp,pitch,false); }
int savage_ddx_attach_reset(struct savage_ddx *d,const struct savage_ddx_mode *m,unsigned bpp,unsigned pitch)
{ return attach(d,m,bpp,pitch,true); }
int savage_ddx_switch_mode(struct savage_ddx *d, const struct savage_ddx_mode *m, unsigned bpp)
{
    if (!d || d->state!=SAVAGE_DDX_ACTIVE) return -16;
    if(d->sav.IsPrimary){
        SavageEntPtr ent=d->entity_private.ptr;
        if(!ent || !ent->pSecondaryScrn || PORT(SAVPTR(ent->pSecondaryScrn))->state!=SAVAGE_DDX_ACTIVE)return -16;
    }
    int e=savage_ddx_valid_mode(d,m,bpp);
    if (e) return e;
    d->error=0;gpScrn=&d->screen;
    DisplayModeRec previous=d->current;
    unsigned previous_bpp=d->screen.depth==15 ? 15u : (unsigned)d->screen.bitsPerPixel;
    d->current=*m;
    set_format(d,bpp);
    if (!SavageSwitchMode(&d->screen,&d->current)) failed(d,-5);
    if(d->sav.IsPrimary){
        SavageEntPtr ent=d->entity_private.ptr;struct savage_ddx *second=PORT(SAVPTR(ent->pSecondaryScrn));
        if(second->error){second->state=SAVAGE_DDX_FAULT;failed(d,second->error);}
    }
    if (d->error) { d->current=previous; set_format(d,previous_bpp); d->state=SAVAGE_DDX_FAULT; }
    return d->error;
}
int savage_ddx_leave_vt(struct savage_ddx *d)
{
    if (!d || !d->saved || (d->state!=SAVAGE_DDX_ACTIVE && d->state!=SAVAGE_DDX_FAULT)) return -16;
    d->error=0;
    SavageLeaveVT(&d->screen);
    if (!d->error) { d->screen.vtSema=FALSE; d->away=true; }
    d->state=d->error ? SAVAGE_DDX_FAULT : SAVAGE_DDX_AWAY;
    return d->error;
}
int savage_ddx_enter_vt(struct savage_ddx *d)
{
    if (!d || d->state!=SAVAGE_DDX_AWAY) return -16;
    d->error=0;d->away=false;
    if(!d->sav.IsSecondary)d->saved=false;
    if (!SavageEnterVT(&d->screen)) failed(d,-5);
    d->state=d->error ? SAVAGE_DDX_FAULT : SAVAGE_DDX_ACTIVE;
    return d->error;
}
int savage_ddx_commit(struct savage_ddx *d)
{
    if(!d || d->state!=SAVAGE_DDX_ACTIVE || d->error)return -16;
    d->away=true;SavageUnmapMem(&d->screen,TRUE);d->mapped=false;
    d->state=d->error?SAVAGE_DDX_FAULT:SAVAGE_DDX_CLOSED;
    return d->error;
}
int savage_ddx_close(struct savage_ddx *d)
{
    if (!d || d->state==SAVAGE_DDX_CLOSED) return -22;
    if (d->save_started && !d->saved) return -5; /* Partial snapshot: owner recovery required. */
    if (d->saved && !d->away) {
        int e=savage_ddx_leave_vt(d);
        if (e) return e;
    }
    d->error=0;
    if (d->mapped) {
        SavageUnmapMem(&d->screen,TRUE);
        d->mapped=false;
    } else {
        /* The upstream unmap clears its fields even on a failed platform
         * release. Keep an independent lease ledger so the owner can retry. */
        for (unsigned i=0;i<3;i++) if (d->maps[i].address)
            pci_device_unmap_range(&d->pci,d->maps[i].address,d->maps[i].bytes);
    }
    d->state=d->error ? SAVAGE_DDX_FAULT : SAVAGE_DDX_CLOSED;
    return d->error;
}
enum savage_ddx_state savage_ddx_state(const struct savage_ddx *d)
{ return d ? d->state : SAVAGE_DDX_CLOSED; }
uint32_t savage_ddx_pitch(const struct savage_ddx *d)
{ return d ? (uint32_t)d->sav.lDelta : 0; }
bool savage_ddx_tiled(const struct savage_ddx *d) { return d && d->sav.bTiled; }
/* fx-biosfast round 2: the bytes the next mode's frame will cover, before
 * its SavageSetGBD has run (the mode-set pre-clear, platform.c
 * platform_blank). The pitch is the lDelta upstream SavageSetGBD computes
 * (xf86-video-savage 2.3.9 savage_accel.c 241-268): virtualX * Bpp, rounded
 * to 128 bytes when tiling 16/32 bpp (!bDisableTile), otherwise to 32 bytes
 * ("Alignment for nontiled mode"); set_format makes virtualX the mode's
 * HDisplay, as here. A tiled frame covers whole 16-row tiles (Mesa 7.11.2 and
 * savage3d_owner.c target_plane round the height the same way). The host
 * tests compare it with savage_ddx_pitch after each mode set. */
uint32_t savage_ddx_frame_bytes(const struct savage_ddx *d, unsigned width, unsigned height, unsigned bpp)
{
    unsigned bits=storage_bits(bpp);
    if (!d || !width || !height || (bits!=8 && bits!=16 && bits!=32) || width>2048 || height>2048) return 0;
    uint32_t pitch=(uint32_t)width*(bits>>3);
    bool tiled=!d->sav.bDisableTile && (bits==16 || bits==32);
    if (tiled) { pitch=((pitch+127)>>7)<<7; height=(height+15u)&~15u; }
    else pitch=((pitch+31)>>5)<<5;
    return pitch*height;
}
int savage_ddx_panel(const struct savage_ddx *d, unsigned *width, unsigned *height)
{
    if (!d || !width || !height) return -22;
    *width=(unsigned)d->sav.PanelX; *height=(unsigned)d->sav.PanelY;
    return 0;
}
int savage_ddx_panel_active(const struct savage_ddx *d, unsigned *width, unsigned *height)
{
    if (!d || !width || !height) return -22;
    if (d->sav.DisplayType!=MT_LCD || !S3_SAVAGE_MOBILE_SERIES(d->sav.Chipset) ||
        d->sav.PanelX<=0 || d->sav.PanelY<=0) return -19;
    *width=(unsigned)d->sav.PanelX; *height=(unsigned)d->sav.PanelY;
    /* fx-hlshell round 2 (H2): SavageGetPanelInfo's (SR61 + (SR66&2)<<7 + 1)
     * * 8 reads an SXGA+ panel as 1408 wide; upstream corrects it where it
     * uses the panel size for expansion (xf86-video-savage 2.3.9
     * savage_streams.c 492 InitStreamsForExpansion: "if( PanelSizeX == 1408 )
     * PanelSizeX = 1400;"). Without it the panel's native 1400x1050 mode
     * counted as a smaller mode and got expansion written. */
    if (*width==1408) *width=1400;
    return 0;
}
int savage_ddx_saved_panel(const struct savage_ddx *d, uint8_t out[4])
{
    if (!d || !out) return -22;
    if (!d->saved || !S3_SAVAGE_MOBILE_SERIES(d->sav.Chipset)) return -19;
    memcpy(out,d->sav.SavedReg.SR54,4);
    return 0;
}
unsigned savage_ddx_catalogue(const struct savage_ddx *d, unsigned *depth, struct savage_ddx_bios_mode *out,
                              unsigned capacity)
{
    if (!d || !depth || !d->catalogue_bpp || !d->sav.UseBIOS) return 0;
    unsigned n=d->table.NumModes;
    if (n>SAVAGE_DDX_MAX_BIOS_MODES || n>capacity || (n && !out)) return 0;
    for (unsigned i=0;i<n;i++) {
        const SavageModeEntry *m=&d->table.Modes[i];
        if (!m->RefreshCount || m->RefreshCount>SAVAGE_DDX_MAX_REFRESH || !m->RefreshRate) return 0;
        out[i]=(struct savage_ddx_bios_mode){(uint16_t)m->Width,(uint16_t)m->Height,(uint16_t)m->VesaMode,
            (uint8_t)m->RefreshCount,{0}};
        memcpy(out[i].refresh,m->RefreshRate,m->RefreshCount);
    }
    *depth=d->catalogue_bpp;
    return n;
}

static int active(struct savage_ddx *d)
{
    if (!d || d->state!=SAVAGE_DDX_ACTIVE) return -16;
    gpScrn=&d->screen;
    return d->error;
}
static int drawing(struct savage_ddx *d)
{int e=active(d);return e?e:d->sav.NoAccel?-95:0;}
static int operation_done(struct savage_ddx *d)
{
    if (d->error) d->state=SAVAGE_DDX_FAULT;
    return d->error;
}
static bool rectangle(const struct savage_ddx *d,int x,int y,int w,int h)
{
    return x>=0 && y>=0 && w>=0 && h>=0 && x<=d->current.HDisplay &&
        y<=d->sav.ScissB && w<=d->current.HDisplay-x && h<=d->sav.ScissB-y;
}
int savage_ddx_sync(struct savage_ddx *d)
{
    int e=active(d);if (e) return e;
    if (d->exa_ready) d->exa.WaitMarker(&d->xscreen,0);   /* SavageEXASync */
    else SavageAccelSync(&d->screen);
    return operation_done(d);
}
/* fx-deskaccel: SavageInitAccel's EXA branch, after the engine is attached:
 * EXAendfb as upstream computes it is the end of the memory EXA may use
 * (here the owner's usable framebuffer end); SavageEXAInit then fills and
 * registers the hook record. A record the server checks refuse leaves the
 * XAA entry points in use, as before. */
static PixmapRec screen_pixmap(struct savage_ddx *d)
{ return (PixmapRec){{&d->xscreen,(unsigned)d->screen.bitsPerPixel},0,(unsigned)d->sav.lDelta}; }
int savage_ddx_exa_init(struct savage_ddx *d, uint32_t endfb)
{
    int e=active(d);if (e) return e;
    if (d->sav.NoAccel || !endfb) return -95;
    d->sav.useEXA=TRUE; d->sav.EXAendfb=endfb;
    if (!SavageEXAInit(&d->xscreen)) { d->exa_ready=false; d->sav.useEXA=FALSE; return d->error ? d->error : -95; }
    return operation_done(d);
}
bool savage_ddx_exa(const struct savage_ddx *d, struct savage_ddx_exa_info *out)
{
    if (!d || !d->exa_ready) return false;
    if (out) *out=(struct savage_ddx_exa_info){.offscreen_base=(uint32_t)d->exa.offScreenBase,
        .memory_size=(uint32_t)d->exa.memorySize,.flags=(unsigned)d->exa.flags,
        .pitch_align=(unsigned)d->exa.pixmapPitchAlign,.offset_align=(unsigned)d->exa.pixmapOffsetAlign,
        .max_x=(unsigned)d->exa.maxX,.max_y=(unsigned)d->exa.maxY,
        .download=d->exa.DownloadFromScreen!=NULL,.upload=d->exa.UploadToScreen!=NULL};
    return true;
}
/* fx-deskaccel: the DDX's vertical-blank wait (savage_regs.h
 * VerticalRetraceWait, as SavageSetGBD and the streams code use it): when
 * CR17 bit 7 shows the CRTC running, wait out a retrace in progress, then
 * for the next one to begin, each loop bounded by upstream's 0x10000 reads. */
int savage_ddx_wait_vblank(struct savage_ddx *d)
{
    int e=active(d);if (e) return e;
    SavagePtr psav=&d->sav;
    VerticalRetraceWait();
    return operation_done(d);
}
/* fx-wormsflick round 2: the same register reads as upstream
 * VerticalRetraceWait (savage_regs.h 244-254: CR17 through 3D4h/3D5h, then
 * input status 1 at 3DAh, bit 3, out of a retrace in progress and into the
 * next, each loop bounded by 0x10000 reads), with the outcome the macro
 * discards: 0 only when a read with bit 3 clear was followed by one with it
 * set (the start of a retrace was seen); SAVAGE_DDX_RETRACE_OFF when CR17
 * bit 7 (CRTC timing enable) is clear and upstream skips both loops;
 * SAVAGE_DDX_RETRACE_TIMEOUT when a loop ran out of its reads (stuck in or
 * out of retrace). Neither is a transport error: the DDX stays active. */
int savage_ddx_wait_retrace(struct savage_ddx *d)
{
    int e=active(d);if (e) return e;
    SavagePtr psav=&d->sav;
    int result=SAVAGE_DDX_RETRACE_OFF;
    INREG8(CRT_ADDRESS_REG);
    OUTREG8(CRT_ADDRESS_REG, 0x17);
    if (INREG8(CRT_DATA_REG) & 0x80) {
        int i = 0x10000;
        while ((INREG8(SYSTEM_CONTROL_REG) & 0x08) == 0x08 && i--) ;
        bool out_of_retrace = i >= 0;
        i = 0x10000;
        while ((INREG8(SYSTEM_CONTROL_REG) & 0x08) == 0x00 && i--) ;
        result = out_of_retrace && i >= 0 ? 0 : SAVAGE_DDX_RETRACE_TIMEOUT;
    }
    e=operation_done(d);
    return e ? e : result;
}
/* fx-deskaccel round 3: page flip. Upstream's display start is
 * SavageAdjustFrame/SavageDoAdjustFrame (savage_driver.c: primary stream
 * frame buffer address MM81C0/MM81C4 per chip family, tiled modes rounded
 * down to a tile row of 16, Savage2000 32), the same entry the DGA viewport
 * flip uses (savage_dga.c Savage_SetViewport, DGA_FLIP_RETRACE). Upstream's
 * Savage_SetViewport does not wait; the retrace order is the one of
 * xf86-video-i810 1.7.4 i810_dga.c I810_SetViewport (AdjustFrame, then
 * out of and into retrace), with the Savage's own VerticalRetraceWait. A
 * row that is not a multiple of 32 would be rounded by upstream and show
 * other rows: refused. The engine is idle first (SavageEXASync or
 * SavageAccelSync), so the page shown is the one drawn. */
int savage_ddx_flip(struct savage_ddx *d, uint32_t row, bool wait)
{
    int e=active(d);if (e) return e;
    if ((row&31u) || row>(uint32_t)INT32_MAX) return -22;
    if (d->exa_ready) d->exa.WaitMarker(&d->xscreen,0);
    else SavageAccelSync(&d->screen);
    if (d->error) return operation_done(d);
    SavageAdjustFrame(ADJUST_FRAME_ARGS(&d->screen,0,(int)row));
    if (wait) { SavagePtr psav=&d->sav; VerticalRetraceWait(); }
    return operation_done(d);
}
/* fx-hlblack: what the chip holds after SavageDoAdjustFrame's stores, for the
 * owner's one record per shown page (savage_streams.h PRI_STREAM_FBUF_ADDR0
 * 0x81c0, PRI_STREAM_FBUF_ADDR1 0x81c4). Diagnostic: nothing is decided on
 * the values, and a failed read leaves the DDX active. */
int savage_ddx_scanout_read(struct savage_ddx *d, uint32_t address[2])
{
    int e=active(d);if (e) return e;
    SavagePtr psav=&d->sav;
    address[0]=INREG32(PRI_STREAM_FBUF_ADDR0);
    address[1]=INREG32(PRI_STREAM_FBUF_ADDR1);
    e=d->error;d->error=0;
    return e;
}
/* fx-hlplay round 5: also after a transport error. port_write drops every
 * register write once d->error holds the entry's first error (the X server
 * convention above), so a quarantine caused by a failed DDX request left the
 * display start on the flipped page. The display start program is two MMIO
 * stores (SavageDoAdjustFrame) and no engine access; the retained error is
 * restored afterwards. No wait and no lock: also the panic path. */
void savage_ddx_scanout_home(struct savage_ddx *d)
{
    if (!d || !d->mapped) return;
    int retained=d->error;
    d->error=0;
    gpScrn=&d->screen;
    SavageAdjustFrame(ADJUST_FRAME_ARGS(&d->screen,0,0));
    if (retained) d->error=retained;
}
int savage_ddx_reset(struct savage_ddx *d)
{
    if (!d || !d->mapped || !d->saved ||
        (d->state!=SAVAGE_DDX_ACTIVE && d->state!=SAVAGE_DDX_FAULT)) return -16;
    d->error=0;
    SavageGEReset(&d->screen,1,__LINE__,__FILE__);
    return operation_done(d);
}
/* fx-q3cpu round 5. With DRI, X enables ShadowStatus and points
 * ShadowPhysical/ShadowVirtual at the DRM status page (savage_dri.c
 * 649-686), and after a change of setting reruns SavageInitialize2DEngine
 * and SavageSetGBD (savage_driver.c 3483-3486). The DDX's 2D waits then
 * switch themselves to ShadowWaitQueue/ShadowWait whenever ShadowVirtual is
 * set (WaitQueue4/WaitIdle4/WaitIdleEmpty4, savage_driver.c 499-570), and
 * ShadowWait emits an event tag (429-452) that X keeps in step with the
 * DRM through the DRI lock and status word 1023 (savage_dri.c 270-320).
 * Here the waits stay on the registers after this call; the owner turns
 * them over per entry (savage_ddx_shadow_waits, fx-q3cpu round 7) only
 * with display3d.cfg shadow=1 and no DRM work outstanding, its ring
 * reconciling event tags by exact match. The owner's DRM waits read the
 * page (owner.c). Off: X's sequence after the page goes (see ddx.h). */
int savage_ddx_shadow_status(struct savage_ddx *d,bool on,uint32_t physical)
{
    if (!d || d->state!=SAVAGE_DDX_ACTIVE || !d->mapped || (on && (!physical || (physical&4095u)))) return -22;
    d->error=0;gpScrn=&d->screen;
    if (on) { d->page_phys=physical; d->sav.ShadowStatus=TRUE; d->sav.ShadowPhysical=physical; register_waits(d); }
    else {
        d->page_phys=0; d->sav.ShadowVirtual=NULL; d->sav.ShadowPhysical=0;   /* savage_dri.c 1317-1319 */
        SavageInitShadowStatus(&d->screen);                                  /* savage_driver.c 3485 */
        register_waits(d);
    }
    SavageInitialize2DEngine(&d->screen);
    SavageSetGBD(&d->screen);
    return operation_done(d);
}
int savage_ddx_shadow_config(struct savage_ddx *d,bool on)
{
    if (!d || d->state!=SAVAGE_DDX_ACTIVE || !d->mapped || (on && !d->sav.CursorKByte)) return -22;
    d->error=0;gpScrn=&d->screen;
    d->sav.ConfigShadowStatus=on;
    if (d->page_phys) return 0;   /* the DRI page stays; Config applies when it goes */
    SavageInitShadowStatus(&d->screen);
    register_waits(d);
    SavageInitialize2DEngine(&d->screen);
    SavageSetGBD(&d->screen);
    return operation_done(d);
}
bool savage_ddx_shadow_area(const struct savage_ddx *d,uint32_t *physical)
{
    bool area=d && d->mapped && d->sav.ConfigShadowStatus && d->sav.ShadowStatus && !d->page_phys;
    if (physical) *physical=area ? (uint32_t)d->sav.ShadowPhysical : 0;
    return area;
}
int savage_ddx_shadow_waits(struct savage_ddx *d,bool on,uint16_t counter)
{
    if (!d || !d->mapped) return -22;
    if (!on) { register_waits(d); return 0; }
    if (!d->sav.ShadowStatus || !d->sav.ShadowPhysical || !d->services.status_read) return -95;
    /* An address token (as FBBase): every read is port_shadow_word. */
    d->sav.ShadowVirtual=(CARD32 volatile *)(uintptr_t)d->sav.ShadowPhysical;
    d->sav.WaitQueue=ShadowWaitQueue; d->sav.WaitIdle=ShadowWait; d->sav.WaitIdleEmpty=ShadowWait;
    d->sav.NoPCIRetry=TRUE; d->sav.ShadowCounter=counter; d->shadow_waits=true;
    return 0;
}
uint16_t savage_ddx_shadow_counter(const struct savage_ddx *d)
{ return d ? (uint16_t)d->sav.ShadowCounter : 0; }
int savage_ddx_fill(struct savage_ddx *d,int x,int y,int w,int h,uint32_t color,bool invert)
{
    int e=drawing(d);if (e) return e;
    if (!rectangle(d,x,y,w,h)) return -22;
    if (!w || !h) return 0;
    if (d->exa_ready) {
        /* fx-deskaccel: EXA PrepareSolid/Solid/DoneSolid. Savage's PrepareSolid
         * declines 32 bpp ("HW seems to ignore alpha"); the X server then
         * fills without the engine, the port with the same driver's XAA fill. */
        PixmapRec pixmap=screen_pixmap(d);
        if (d->exa.PrepareSolid(&pixmap,invert ? GXinvert : GXcopy,d->xaa.FullPlanemask,color)) {
            d->exa.Solid(&pixmap,x,y,x+w,y+h);
            d->exa.DoneSolid(&pixmap);
            return operation_done(d);
        }
        if (d->error) return operation_done(d);
    }
    SavageSetupForSolidFill(&d->screen,(int)color,invert ? GXinvert : GXcopy,d->xaa.FullPlanemask);
    SavageSubsequentSolidFillRect(&d->screen,x,y,w,h);
    return operation_done(d);
}
int savage_ddx_copy(struct savage_ddx *d,int sx,int sy,int dx,int dy,int w,int h,int key)
{
    int e=drawing(d);if (e) return e;
    if (!rectangle(d,sx,sy,w,h) || !rectangle(d,dx,dy,w,h)) return -22;
    if (!w || !h) return 0;
    if (key==-1) {
        PixmapRec pixmap=screen_pixmap(d);
        /* EXA's exaCopyNtoN: directions from the overlap, then Prepare/Copy/
         * Done through the registered record (fx-deskaccel), or the same
         * upstream routines directly before registration. */
        Bool (*prepare)(PixmapPtr,PixmapPtr,int,int,int,Pixel)=d->exa_ready ? d->exa.PrepareCopy : SavagePrepareCopy;
        if (!prepare(&pixmap,&pixmap,dx>sx ? -1 : 1,dy>sy ? -1 : 1,GXcopy,d->xaa.FullPlanemask)) failed(d,-95);
        else if (d->exa_ready) { d->exa.Copy(&pixmap,sx,sy,dx,dy,w,h); d->exa.DoneCopy(&pixmap); }
        else SavageCopy(&pixmap,sx,sy,dx,dy,w,h);
    } else {
        SavageSetupForScreenToScreenCopy(&d->screen,dx>sx ? -1 : 1,dy>sy ? -1 : 1,
                                         GXcopy,d->xaa.FullPlanemask,key);
        SavageSubsequentScreenToScreenCopy(&d->screen,sx,sy,dx,dy,w,h);
    }
    return operation_done(d);
}
int savage_ddx_pattern(struct savage_ddx *d,int x,int y,int w,int h,
                        uint32_t low,uint32_t high,uint32_t fg,int bg)
{
    int e=drawing(d);if (e) return e;
    if (!rectangle(d,x,y,w,h)) return -22;
    if (!w || !h) return 0;
    /* XAA HW_PROGRAMMED_BITS: the caller rotates bits to its origin. */
    SavageSetupForMono8x8PatternFill(&d->screen,0,0,(int)fg,bg,GXcopy,d->xaa.FullPlanemask);
    SavageSubsequentMono8x8PatternFillRect(&d->screen,(int)low,(int)high,x,y,w,h);
    return operation_done(d);
}
int savage_ddx_mono(struct savage_ddx *d,int x,int y,int w,int h,const void *source,
                     size_t bytes,unsigned pitch,uint32_t fg,int bg)
{
    int e=drawing(d);if (e) return e;
    if (!rectangle(d,x,y,w,h)) return -22;
    if (!w || !h) return 0;
    unsigned row=((unsigned)w+31)/32*4;
    if (!source || pitch<row || pitch>INT32_MAX || (uint64_t)(h-1)*pitch+row>bytes) return -22;
    /* XAA consumes aligned DWORD rows, LSB first. Preserve its bitmap body
     * while adapting arbitrary CiukiOS byte alignment at the boundary. */
    for (int line=0;line<h && !d->error;line++) {
        memcpy(d->upload_row,(const uint8_t *)source+(size_t)line*pitch,row);
        d->sav.WaitQueue(&d->sav,22);
        SavageWriteBitmapCPUToScreenColorExpand(&d->screen,x,y+line,w,1,
            (void *)d->upload_row,(int)row,0,(int)fg,bg,GXcopy,d->xaa.FullPlanemask);
    }
    return operation_done(d);
}
/* fx-deskaccel round 5: CPU-to-screen colour expansion through upstream's XAA
 * scanline hooks (savage_xaa.c 293-312: NO_PLANEMASK | CPU_TRANSFER_PAD_DWORD |
 * SCANLINE_PAD_DWORD | BIT_ORDER_IN_BYTE_MSBFIRST | LEFT_EDGE_CLIPPING |
 * ROP_NEEDS_SOURCE; SavageSetupForCPUToScreenColorExpandFill 590,
 * SavageSubsequentScanlineCPUToScreenColorExpandFill 624,
 * SavageSubsequentColorExpandScanline 661), driven as xorg-server 1.7.7
 * hw/xfree86/xaa/xaaBitmap.c XAAWriteBitmapScanlineColorExpand (380-470,
 * release SHA-256 54c4d32b...26ff) does: with
 * LEFT_EDGE_CLIPPING and skipleft <= x it starts the rectangle skipleft pixels
 * early (x -= skipleft, w += skipleft) and the engine clips them (CLIP_LR);
 * otherwise (no LEFT_EDGE_CLIPPING_NEGATIVE_X) it shifts the bits itself and
 * passes skipleft 0. Each scanline is DWORD padded and written to
 * ColorExpandBase, the BCI window (psav->BciMem), then SubsequentColorExpandScanline
 * sends the next row's X_Y/W_H. `bit` is the first source bit of every row
 * (MSB first within each byte, the CIUKI_CMD_MONO order); bg -1 leaves the 0
 * bits untouched (BCI_CMD_SRC_TRANSPARENT). */
int savage_ddx_color_expand(struct savage_ddx *d,int x,int y,int w,int h,const void *source,
                            size_t bytes,unsigned pitch,unsigned bit,uint32_t fg,int bg)
{
    int e=drawing(d);if (e) return e;
    if (!rectangle(d,x,y,w,h)) return -22;
    if (!w || !h) return 0;
    uint64_t last=(uint64_t)bit+(unsigned)w-1;   /* the last source bit of a row */
    if (!source || last/8>=pitch || pitch>INT32_MAX || (uint64_t)(h-1)*pitch+last/8+1>bytes) return -22;
    unsigned skipleft=bit%8u, shift=0;
    if (skipleft>(unsigned)x) { shift=skipleft; skipleft=0; }   /* XAA's BitmapScanline_Shifted */
    unsigned span=((unsigned)w+skipleft+31u)/32u;            /* DWORDs per scanline */
    if (span>sizeof(d->upload_row)/4) return -22;
    const uint8_t *first=(const uint8_t *)source+bit/8u;
    unsigned have=(unsigned)(last/8-bit/8)+1;               /* source bytes of a row */
    SavageSetupForCPUToScreenColorExpandFill(&d->screen,(int)fg,bg,GXcopy,d->xaa.FullPlanemask);
    SavageSubsequentScanlineCPUToScreenColorExpandFill(&d->screen,x-(int)skipleft,y,w+(int)skipleft,h,(int)skipleft);
    for (int line=0;line<h && !d->error;line++) {
        const uint8_t *row=first+(size_t)line*pitch;
        uint8_t *out=(uint8_t *)d->upload_row;
        memset(out,0,span*4u);
        if (!shift) memcpy(out,row,have);
        else for (unsigned k=0;k<have;k++)
            out[k]=(uint8_t)(row[k]<<shift | (k+1<have ? row[k+1]>>(8u-shift) : 0u));
        port_bci_bulk(d,(volatile CARD32 *)d->sav.BciMem,d->upload_row,span);
        SavageSubsequentColorExpandScanline(&d->screen,0);
    }
    return operation_done(d);
}
int savage_ddx_upload(struct savage_ddx *d,int x,int y,int w,int h,
                       const void *source,size_t bytes,unsigned pitch)
{
    int e=drawing(d);if (e) return e;
    if (!rectangle(d,x,y,w,h)) return -22;
    if (!w || !h) return 0;
    unsigned row=(unsigned)w*(unsigned)d->screen.bitsPerPixel/8;
    if (!source || pitch<row || (uint64_t)(h-1)*pitch+row>bytes) return -22;
    PixmapRec pixmap=screen_pixmap(d);
    Bool (*upload)(PixmapPtr,int,int,int,int,char *,int)=d->exa_ready && d->exa.UploadToScreen ?
        d->exa.UploadToScreen : SavageUploadToScreen;
    /* fx-animhw: rows that are whole DWORDs (32 bpp, or even widths at
     * 16 bpp) from an aligned source go to UploadToScreen several at a
     * time, as EXA calls it with a whole box (one BCI rectangle command,
     * the rows' words after it, exaMarkSync once: xf86-video-savage 2.3.9
     * src/savage_exa.c 433-561), instead of one command and one
     * exaWaitSync (WaitIdle) per row. At most 1024 words a call: what a
     * single 1024-pixel row at 32 bpp already sends here, and the size of
     * the kernel's 4 KiB staging band (grants.c accel_write). */
    unsigned per=!(row&3u) && row<=4096u && !(((uintptr_t)source|pitch)&3u) && pitch<=INT32_MAX ? 4096u/row : 1u;
    /* Other rows: EXA uploads read whole DWORDs; keep their padding in
     * private storage. */
    for (int line=0;line<h && !d->error;) {
        int n=h-line<(int)per ? h-line : (int)per;
        if (n>1) {
            if (!upload(&pixmap,x,y+line,w,n,(char *)(uintptr_t)((const uint8_t *)source+(size_t)line*pitch),(int)pitch)) failed(d,-5);
            line+=n; continue;
        }
        memset(d->upload_row,0,(row+3)&~3u);
        memcpy(d->upload_row,(const uint8_t *)source+(size_t)line*pitch,row);
        if (!upload(&pixmap,x,y+line,w,1,(void *)d->upload_row,(int)((row+3)&~3u))) failed(d,-5);
        line++;
    }
    return operation_done(d);
}
int savage_ddx_cursor_image(struct savage_ddx *d,const uint8_t image[1024],uint32_t fg,uint32_t bg)
{
    int e=active(d);if (e) return e;
    if(!d->sav.hwcursor)return -95;
    if (!image) return -22;
    if (!d->sav.CursorKByte || !d->services.fb_write) return -95;
    SavageHideCursor(&d->screen);
    SavageLoadCursorImage(&d->screen,(void *)image);
    SavageSetCursorColors(&d->screen,(int)bg,(int)fg);
    return operation_done(d);
}
int savage_ddx_cursor_move(struct savage_ddx *d,int x,int y)
{
    int e=active(d);if (e) return e;
    if (x < -64 || y < -64 || x>65535 || y>65535) return -22;
    SavageSetCursorPosition(&d->screen,x,y);
    return operation_done(d);
}
int savage_ddx_cursor_show(struct savage_ddx *d,bool show)
{
    int e=active(d);if (e) return e;
    if (show) SavageShowCursor(&d->screen);else SavageHideCursor(&d->screen);
    return operation_done(d);
}
int savage_ddx_dpms(struct savage_ddx *d,unsigned mode)
{
    int e=active(d);if (e) return e;
    if (mode>3) return -22;
    SavageDPMS(&d->screen,(int)mode,0);
    return operation_done(d);
}

int savage_ddx_set_rows(struct savage_ddx *d,unsigned rows)
{
    if (!d || rows<(unsigned)d->current.VDisplay || rows>2048 ||
        (uint64_t)rows*(unsigned)d->sav.lDelta>(unsigned)d->sav.endfb) return -22;
    d->sav.ScissB=(int)rows;return 0;
}
uint32_t savage_ddx_descriptor(const struct savage_ddx *d)
{ return d ? d->sav.GlobalBD.bd2.HiPart : 0; }

void savage_ddx_cursor_convert(const uint32_t mask[32],const uint32_t bits[32],uint8_t image[1024])
{
    for (unsigned y=0;y<64;y++) for (unsigned group=0;group<4;group++) {
        uint16_t m=0,b=0;
        if (y<32 && group<2) { unsigned shift=16-group*16;m=(uint16_t)(mask[y]>>shift);b=(uint16_t)(bits[y]>>shift)&m; }
        uint8_t *p=image+y*16+group*4;uint16_t a=(uint16_t)~m;
        p[0]=(uint8_t)(a>>8);p[1]=(uint8_t)a;p[2]=(uint8_t)(b>>8);p[3]=(uint8_t)b;
    }
}
int savage_ddx_cursor_quiesce(struct savage_ddx *d)
{
    if (!d || !d->mapped) return -16;
    int retained=d->error;d->error=0;SavageHideCursor(&d->screen);
    int e=d->error;d->error=retained?retained:e;return e;
}
bool savage_ddx_cursor_truecolor(const struct savage_ddx *d)
{ return d && (d->cursor.Flags&HARDWARE_CURSOR_TRUECOLOR_AT_8BPP)!=0; }
int savage_ddx_cursor_visible(struct savage_ddx *d)
{
    if (!d || !d->mapped || d->error) return -16;
    return (read_crtc(&d->vga,0x45)&1)!=0;
}

int savage_ddx_dri_resume(struct savage_ddx *d,const struct savage_ddx_dri *c)
{
    if (!d || !c || !c->context || d->state!=SAVAGE_DDX_ACTIVE ||
        (c->bpp!=16 && c->bpp!=32) || !c->width || !c->height ||
        c->width>2048 || c->height>2048 || c->pitch<c->width*(c->bpp/8) ||
        !c->heap_bytes || c->heap_first<(uint32_t)d->current.VDisplay*(uint32_t)d->sav.lDelta ||
        (uint64_t)c->heap_first+c->heap_bytes>(unsigned)d->sav.endfb) return -22;
    unsigned offsets[]={c->front,c->back,c->depth};
    for(unsigned i=0;i<3;i++) if ((offsets[i]&2047) || offsets[i]<c->heap_first ||
        (uint64_t)offsets[i]+(uint64_t)c->pitch*c->height>(uint64_t)c->heap_first+c->heap_bytes) return -22;
    d->dri=(SAVAGEDRIRec){.chipset=(unsigned)d->sav.Chipset,.width=c->width,.height=c->height,
        .cpp=c->bpp/8,.frontOffset=c->front,.backOffset=c->back,.depthOffset=c->depth};
    d->dri_info.devPrivate=&d->dri;d->dri_context=c->context;
    SAVAGEDRIResume(&d->xscreen);
    return operation_done(d);
}
int savage_ddx_duoview(struct savage_ddx *primary,struct savage_ddx *secondary)
{
    if (!primary || !secondary || primary==secondary || !primary->sav.IsPrimary ||
        !secondary->sav.IsSecondary || primary->sav.Chipset!=secondary->sav.Chipset ||
        primary->state!=SAVAGE_DDX_READY || secondary->state!=SAVAGE_DDX_READY) return -22;
    primary->entity=(SavageEntRec){.HasSecondary=TRUE,.TvOn=primary->sav.TvOn,
        .pPrimaryScrn=&primary->screen,.pSecondaryScrn=&secondary->screen};
    secondary->entity_private.ptr=&primary->entity;
    secondary->screen.fbOffset=primary->sav.videoRambytes/2;
    return 0;
}

int savage_ddx_layout(uint16_t device,uint32_t vram,bool disable_cob,struct savage_ddx_layout *out)
{
    if(!out || vram<1024*1024 || vram>32u*1024*1024)return -22;
    int chipset=0;
    for(const PciChipsets *p=SavagePciChipsets;p->PCIid>=0;p++)if(p->PCIid==device){chipset=p->numChipset;break;}
    if(!chipset)return -95;
    SavageRec sav={.Chipset=chipset,.videoRambytes=(int)vram,.disableCOB=disable_cob};
    SavageLayout(&sav);
    if(sav.CursorKByte<=0 || sav.endfb<=0 || (sav.cobSize && ((sav.cobOffset+sav.cobSize)&0x3fffff)))return -22;
    *out=(struct savage_ddx_layout){(uint32_t)sav.cobOffset,(uint32_t)sav.cobSize,(uint32_t)sav.cobIndex,
        (uint32_t)sav.CursorKByte*1024,(uint32_t)sav.endfb,(uint32_t)sav.bciThresholdLo,(uint32_t)sav.bciThresholdHi,vram};
    return 0;
}
static int ddx_chipset(uint16_t device)
{
    for(const PciChipsets *p=SavagePciChipsets;p->PCIid>=0;p++)if(p->PCIid==device)return p->numChipset;
    return 0;
}
/* fx-savagecob. xf86-video-savage 2.3.9 savage_driver.c SavagePreInit,
 * "Next go on to detect amount of installed ram" (lines 1818-1871), and the
 * identical Linux savagefb_driver.c savage_init_hw tables: CR36 CONFG_REG1
 * selects the size; on Savage4, CR68 bits 7:6 = 01 turns the 4 MiB code
 * into 8 MiB. Upstream patches its static RamSavage4 table for that case;
 * here the substitution is per call. The VBE TotalMemory is upstream's
 * fallback only when this probe yields nothing (lines 1885-1900). */
uint32_t savage_ddx_installed_vram(uint16_t device,uint8_t cr36,uint8_t cr68)
{
    static const unsigned char RamSavage3D[] = { 8, 4, 4, 2 };
    static const unsigned char RamSavage4[] =  { 2, 4, 8, 12, 16, 32, 64, 32 };
    static const unsigned char RamSavageMX[] = { 2, 8, 4, 16, 8, 16, 4, 16 };
    static const unsigned char RamSavageNB[] = { 0, 2, 4, 8, 16, 32, 16, 2 };
    unsigned mb=0;
    switch(ddx_chipset(device)) {
    case S3_SAVAGE3D: mb=RamSavage3D[(cr36&0xC0)>>6]; break;
    case S3_SAVAGE4:
        mb=RamSavage4[(cr36&0xE0)>>5];
        if(((cr36&0xE0)>>5)==1 && (cr68&0xC0)==(0x01<<6)) mb=8;
        break;
    case S3_SAVAGE2000: mb=RamSavage4[(cr36&0xE0)>>5]; break;
    case S3_SAVAGE_MX: case S3_SUPERSAVAGE: mb=RamSavageMX[(cr36&0x0E)>>1]; break;
    case S3_PROSAVAGE: case S3_PROSAVAGEDDR: case S3_TWISTER: mb=RamSavageNB[(cr36&0xE0)>>5]; break;
    default: mb=0; break;
    }
    return (uint32_t)mb<<20;
}
/* fx-savagecob. Upstream SavagePreInit leaves DisableCOB off ("3D requires
 * the COB", savage.man, ChangeLog 2005-01-31) and lays the 128 KiB COB at
 * the end of the installed memory (savage_driver.c 1903-1946). The cursor
 * and the usable framebuffer stay inside the firmware total: when the COB
 * lies above it (trial machine: VBE 15532032 bytes, CR36 16 MiB) they keep
 * the existing firmware-total placement; otherwise they sit below the COB
 * exactly as upstream. */
int savage_ddx_cob_plan(uint16_t device,uint32_t firmware_vram,uint32_t installed_vram,struct savage_ddx_layout *out)
{
    int chipset=ddx_chipset(device);
    if(!out || !chipset)return -22;
    bool optional=S3_SAVAGE4_SERIES(chipset) || chipset==S3_SUPERSAVAGE;
    uint32_t vram=installed_vram>=firmware_vram && installed_vram<=32u*1024*1024 ? installed_vram : firmware_vram;
    struct savage_ddx_layout cob;
    int e=savage_ddx_layout(device,vram,false,&cob);
    if(e && vram!=firmware_vram) { vram=firmware_vram; e=savage_ddx_layout(device,vram,false,&cob); }
    if(e || !cob.cob_bytes) return optional ? savage_ddx_layout(device,firmware_vram,true,out) : (e ? e : -22);
    if(cob.cob<firmware_vram) { *out=cob; return 0; }
    struct savage_ddx_layout below;
    e=savage_ddx_layout(device,firmware_vram,true,&below);
    if(e || !optional) return e ? e : -22;
    *out=cob; out->cursor=below.cursor; out->usable=below.usable;
    return 0;
}

int savage_ddx_dac_bits(struct savage_ddx *d)
{
    int e=active(d);if(e)return e;
    unsigned value=read_seq(&d->vga,0x1b);
    return d->error?d->error:(value&0x10)?8:6;
}
/* fx-d3dsav round 2: SR1B as upstream SavageWriteMode left it (bit 3: the
 * CLUT in the 32 bpp pixel path, "Enable gamma correction"; bit 4: 8-bit
 * CLUT), read like savage_ddx_dac_bits. */
int savage_ddx_sr1b(struct savage_ddx *d)
{
    int e=active(d);if(e)return e;
    unsigned value=read_seq(&d->vga,0x1b);
    return d->error?d->error:(int)value;
}
int savage_ddx_palette(struct savage_ddx *d,unsigned first,unsigned count,const uint8_t *bgr0)
{
    int e=active(d);if(e)return e;
    if(first>256 || count>256-first || (count && !bgr0))return -22;
    LOCO colors[256];int indices[256];
    for(unsigned i=0;i<count;i++) {
        indices[i]=(int)(first+i);
        colors[first+i]=(LOCO){bgr0[i*4+2],bgr0[i*4+1],bgr0[i*4]};
    }
    if(d->sav.Chipset==S3_SAVAGE4)SavageLoadPaletteSavage4(&d->screen,(int)count,indices,colors,NULL);
    else SavageLoadPalette(&d->screen,(int)count,indices,colors,NULL);
    return operation_done(d);
}
