/* Matrox instance of the shared X server. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "mga.h"
#include "mga_port.h"
extern DriverRec MGA;
static void screen_dispose(ScrnInfoPtr s)
{
    MGAPtr t=s?MGAPTR(s):NULL;
    if(!t)return;
    if(t->DDC_Bus1)xf86DestroyI2CBusRec(t->DDC_Bus1,TRUE,TRUE);
    if(t->DDC_Bus2)xf86DestroyI2CBusRec(t->DDC_Bus2,TRUE,TRUE);
    if(t->Maven_Bus)xf86DestroyI2CBusRec(t->Maven_Bus,TRUE,TRUE);
    t->DDC_Bus1=t->DDC_Bus2=t->Maven_Bus=NULL;
}
static int mapping_kind(uint64_t base, unsigned flags)
{ (void)flags; return xddx_current && base==xddx_current->pci.bar0 ? XDDX_MAP_FRAMEBUFFER : XDDX_MAP_REGISTERS; }
static unsigned driver_vram_kb(void)
{ return xddx_current ? (unsigned)(xddx_current->pci.bar_bytes[0]/1024) : 0; }
static const char *const modules[]={"ddc",NULL};
/* Shared native I2C/DDC/EDID modules (fx-xddxinteg; the lane compiled the
 * pristine xf86i2c/ddc/interpret_edid/print_edid sources in its recipe). */
static bool driver_i2c(void) { return true; }
static bool driver_ddc(void) { return true; }
static const char *const *driver_modules(void) { return modules; }
int mga_port_mode_valid(uint16_t id, const struct xddx_layout *l, const struct xddx_mode *m, unsigned ram)
{
    if (!l || !m || (id != 0x520 && id != 0x521 && id != 0x525 && id != 0x2527)) return -22;
    if (!((l->bpp==8 && l->depth==8) || (l->bpp==16 && (l->depth==15 || l->depth==16)) ||
          ((l->bpp==24 || l->bpp==32) && l->depth==24))) return -22;
    /* Upstream G-series pitch granularity (mga_dacG.c MGAGInit Roundings, used
     * by MGAValidateModes' pitchInc and MGAGetPitch): 64 pixels at 8/24 bpp,
     * 32 at 16/32 bpp. The shared xf86ValidateModes refuses other pitches. */
    unsigned rounding = (l->bpp==8 || l->bpp==24) ? 64 : 32;
    if (l->pitch_pixels<256 || l->pitch_pixels>2048 || (l->pitch_pixels%rounding) ||
        m->width>l->pitch_pixels || !m->height || m->height>2048) return -22;
    if (ram && (uint64_t)l->pitch_pixels*(l->bpp/8)*m->height+4096 > (uint64_t)ram*1024) return -22;
    return xddx_default_mode(m,12000,id==0x520 || id==0x521 ? 250000 : 300000,4096,4096) ? 0 : -22;
}
static int last_row(ScrnInfoPtr s) { return s->virtualY-1; }
static const struct xddx_wait waits[] = {
    {0x1e10,8,true,255,0,1}, {0x1e16,8,true,0,0,1},
    {0x1e20,32,false,0,512,2}, {0x1e14,32,false,0,8,2}, {0x1fda,8,false,8,8,2},
};
static void generation_end(ScrnInfoPtr s,bool failed)
{
    MGAPtr t=MGAPTR(s);struct xddx_screen *screen=xddx_screen(s);
    if(!t) return;
    if(failed) {
        if(t->AccelInfoRec) XAADestroyInfoRec(t->AccelInfoRec);
        if(t->ExaDriver) { exaDriverFini(&screen->screen); xddx_free(t->ExaDriver); }
        xddx_free(t->ShadowPtr);xddx_free(t->DGAModes);xddx_free(t->adaptor);
        xddx_free(t->portPrivate);xddx_free(t->ScratchBuffer);
    } else screen->cursor=NULL; /* MGACloseScreen already destroyed it */
    t->AccelInfoRec=NULL;t->ExaDriver=NULL;t->CursorInfoRec=NULL;t->ShadowPtr=NULL;t->DGAModes=NULL;
    t->adaptor=NULL;t->portPrivate=NULL;t->ScratchBuffer=NULL;
}
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = {.screen_dispose = screen_dispose, .mapping_kind = mapping_kind,
    .driver_vram_kb = driver_vram_kb, .driver_i2c = driver_i2c, .driver_ddc = driver_ddc,
    .driver_modules = driver_modules};
static const struct xddx_driver driver = {
    &MGA, waits, sizeof(waits)/sizeof(*waits), mga_port_mode_valid, generation_end, last_row, NULL, &hooks
};
int mga_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                  const struct xddx_option *opt, unsigned count, struct xddx **out)
{
    if(!pci || !out)return -22;
    if(pci->vendor!=0x102b || !pci->primary || (pci->device!=0x520 && pci->device!=0x521 && pci->device!=0x525 && pci->device!=0x2527))return -19;
    if(!pci->bar_bytes[0] || pci->bar_bytes[0]>32u*1024*1024 || pci->bar_bytes[1]!=0x4000)return -22;
    return xddx_open(&driver,pci,sv,opt,count,out);
}
int mga_port_destroy(struct xddx *p) { return xddx_destroy(p); }
static int palette_flush(struct xddx *p)
{
    /* Xorg's block handler runs the G400+ deferred palette load. Native
     * colormap/mode requests finish that same callback synchronously. */
    if(p && p==xddx_current && p->current && p->state==XDDX_ACTIVE && !p->fault){
        ScrnInfoPtr s=p->current->scrn;MGAPtr t=MGAPTR(s);
        if(t->PaletteLoadCallback)t->PaletteLoadCallback(s);
    }
    return p && p->fault ? -5 : 0;
}
int mga_port_enter(struct xddx *p,const struct xddx_layout *l,const struct xddx_mode *m)
{ int e=xddx_enter(p,l,m);return e ? e : palette_flush(p); }
int mga_port_leave(struct xddx *p) { return xddx_leave(p); }
int mga_port_close(struct xddx *p) { return xddx_close(p); }
int mga_port_rebind(struct xddx *p,void *registers,void *framebuffer,void *vga)
{
    if(!p || p!=xddx_current || !registers || !framebuffer || !vga ||
       p->state!=XDDX_ACTIVE || p->cursor_shown || p->fault)return -22;
    p->reg_map=registers;p->fb_map=framebuffer;p->vga_map=vga;
    for(unsigned n=0;n<XDDX_MAX_SCREENS;n++) {
        struct xddx_screen *s=&p->screens[n];
        if(!s->used || !s->scrn || !s->scrn->driverPrivate)continue;
        MGAPtr t=MGAPTR(s->scrn);
        if(!s->open)continue;
        t->IOBase=registers;t->FbBase=framebuffer;
        t->FbStart=t->FbBase+t->YDstOrg*(s->scrn->bitsPerPixel/8);
        t->ColorExpandBase=registers; /* iload_bar == -1 in this profile */
        vgaHWPtr h=VGAHWPTR(s->scrn);
        h->Base=vga;vgaHWSetMmioFuncs(h,registers,PORT_OFFSET);
        s->screen.pixmap.devPrivate.ptr=t->FbStart;
        if(t->ExaDriver)t->ExaDriver->memoryBase=t->FbStart;
    }
    return 0;
}
int mga_port_sync(struct xddx *p) { return xddx_sync(p); }
const char *mga_port_fault(const struct xddx *p) { return xddx_fault(p); }
static ScrnInfoPtr active(struct xddx *p)
{ return p && p==xddx_current && p->current && p->state==XDDX_ACTIVE ? p->current->scrn : NULL; }
int mga_port_restore(struct xddx *p)
{
    ScrnInfoPtr s=active(p);
    if(!s || p->fault) return -5;
    MGAStormSync(s);
    if(p->fault) return -110;
    MGAStormEngineInit(s);
    MGAStormSync(s);
    return p->fault ? -110 : 0;
}
void mga_port_info(const struct xddx *p,struct mga_info *i)
{
    *i=(struct mga_info){0};
    if(!p) return;
    i->state=p->state;i->engine_timeouts=p->engine_timeouts;i->retrace_timeouts=p->retrace_timeouts;
    i->config_writes=p->config_writes;i->bios_bytes=p->bios_bytes;
    if(!p->current) return;
    ScrnInfoPtr s=p->current->scrn; MGAPtr t=MGAPTR(s);
    i->width=p->mode.width;i->height=p->mode.height;i->bpp=s->bitsPerPixel;i->depth=s->depth;
    i->pitch_bytes=s->displayWidth*(s->bitsPerPixel/8);i->vram_kb=s->videoRam;
    i->cursor_offset=t->FbCursorOffset;i->fb_offset=t->YDstOrg*(s->bitsPerPixel/8);
    i->maccess=t->MAccess;i->accel=p->current->xaa!=NULL || p->current->exa!=NULL;i->hw_cursor=p->current->cursor!=NULL;
    i->edid=s->monitor && s->monitor->DDC!=NULL;
}
int mga_port_fill(struct xddx *p,int x,int y,int w,int h,uint32_t c) { return xddx_fill(p,x,y,w,h,c); }
int mga_port_copy(struct xddx *p,int sx,int sy,int dx,int dy,int w,int h) { return xddx_copy(p,sx,sy,dx,dy,w,h); }
int mga_port_pattern(struct xddx *p,int x,int y,int w,int h,const uint8_t bits[8],uint32_t fg,uint32_t bg) { return xddx_pattern(p,x,y,w,h,bits,fg,bg); }
int mga_port_expand(struct xddx *p,int x,int y,int w,int h,const uint8_t *bits,unsigned stride,uint32_t fg,uint32_t bg) { return xddx_expand(p,x,y,w,h,bits,stride,fg,bg); }
int mga_port_image(struct xddx *p,int x,int y,int w,int h,const void *rows,unsigned stride,int rop) { return xddx_image(p,x,y,w,h,rows,stride,rop); }
int mga_port_cursor_image(struct xddx *p,const uint8_t src[512],const uint8_t mask[512]) { return xddx_cursor_image(p,src,mask); }
int mga_port_cursor_colors(struct xddx *p,uint32_t bg,uint32_t fg) { return xddx_cursor_colors(p,bg,fg); }
int mga_port_cursor_move(struct xddx *p,int x,int y) { return xddx_cursor_move(p,x,y); }
int mga_port_cursor_show(struct xddx *p,bool v) { return xddx_cursor_show(p,v); }
int mga_port_dpms(struct xddx *p,int v) { return xddx_dpms(p,v); }
int mga_port_blank(struct xddx *p,bool v) { return xddx_blank(p,v); }
int mga_port_palette(struct xddx *p,unsigned first,unsigned count,const uint8_t *rgb)
{
    if(!p || p!=xddx_current || p->fault)return -5;
    int e=xddx_palette(p,first,count,rgb);
    return e ? e : palette_flush(p);
}
int mga_port_palette_mapped(struct xddx *p,void *registers,unsigned first,unsigned count,const uint8_t *rgb)
{
    ScrnInfoPtr s=active(p);
    if(!s || !registers || s->bitsPerPixel!=8 || p->fault)return -22;
    MGAPtr t=MGAPTR(s);
    void *was_map=p->reg_map;unsigned char *was_io=t->IOBase;
    p->reg_map=registers;t->IOBase=registers;
    int e=mga_port_palette(p,first,count,rgb);
    t->IOBase=was_io;p->reg_map=was_map;
    return e;
}

int mga_port_resident_rows(struct xddx *p,unsigned rows){return xddx_resident_rows(p,rows);}
int mga_port_adjust_frame(struct xddx *p,unsigned row){return xddx_adjust_frame(p,row);}
int mga_port_wait_vblank(struct xddx *p){return xddx_wait_vblank(p);}
