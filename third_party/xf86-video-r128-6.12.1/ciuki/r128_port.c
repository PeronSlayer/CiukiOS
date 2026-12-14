/* xf86-video-r128 instance of xddx; hardware sequences stay upstream.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "r128.h"
#include "r128_reg.h"
#include "r128_port.h"
extern DriverRec R128;
extern int gR128EntityIndex;
static bool keep,loading;
static FBAreaPtr cursor_areas[XDDX_MAX_SCREENS];
int ciuki_r128_kept(void){return keep;}
int ciuki_r128_loading(void){return loading;}
static bool kept(void){return keep;}
static bool driver_i2c(void){return true;}
static bool driver_ddc(void){return true;} /* shared DDC module (fx-xddxinteg): native DDC2 reads */
static bool driver_halt_on_fault(void){return true;}
static bool wait_preserve_write(unsigned long at,unsigned width){return at==R128_CLOCK_CNTL_INDEX && width==8;}
static const char *const modules[]={"ddc",NULL};
static const char *const *driver_modules(void){return modules;}
static const struct xddx_wait waits[]={
    {R128_GUI_STAT,32,true,64,0,0},
    {R128_PC_NGUI_CTLSTAT,32,true,0,0,0},
    {R128_CLOCK_CNTL_DATA,32,true,0,0,0},
    {R128_GEN_INT_STATUS,32,false,R128_VSYNC_INT,0,0},
};
static int last_row(ScrnInfoPtr s){return s->virtualY-1;}
int r128_port_mode_valid(uint16_t device,const struct xddx_layout *l,const struct xddx_mode *m,unsigned kb)
{
    (void)device;
    if(!l || !m || !((l->bpp==8 && l->depth==8)||(l->bpp==16 && (l->depth==15||l->depth==16))||
       ((l->bpp==24||l->bpp==32)&&l->depth==24)))return -22;
    if(l->pitch_pixels<320 || l->pitch_pixels>4096 || (l->pitch_pixels&7) || !m->width ||
       m->width>l->pitch_pixels || (m->width&7) || m->height<200 || m->height>4096)return -22;
    if(kb && ((uint64_t)l->pitch_pixels*(l->bpp/8)*m->height+R128_PORT_TAIL_BYTES>(uint64_t)kb*1024))return -22;
    return 0; /* PreInit output modes and the DDX validate the actual timing. */
}
int ciuki_r128_pitch(ScrnInfoPtr s) { return (int)xddx_screen(s)->layout.pitch_pixels; }
void ciuki_r128_memory(ScrnInfoPtr s,BoxPtr box)
{
    /* XAA must not allocate from the private Mesa/DRM heap. */
    box->y2=(short)s->virtualY;
}
FBAreaPtr ciuki_r128_cursor_area(ScreenPtr screen,int w,int h,int gran,MoveAreaCallbackProcPtr move,
                                RemoveAreaCallbackProcPtr remove,pointer data)
{
    (void)gran;(void)move;(void)remove;(void)data;
    ScrnInfoPtr s=xf86ScreenToScrn(screen);
    unsigned pitch=(unsigned)s->displayWidth*(s->bitsPerPixel/8);
    unsigned top=(unsigned)s->videoRam*1024;
    if(top<R128_PORT_TAIL_BYTES || !pitch)return NULL;
    unsigned first=(top-R128_PORT_TAIL_BYTES+pitch-1)/pitch;
    if((uint64_t)(first+h)*pitch>top || first>32767)return NULL;
    FBAreaPtr a=xnfcalloc(1,sizeof(*a));if(!a)return NULL;
    cursor_areas[s->scrnIndex]=a;
    a->pScreen=screen;a->box=(BoxRec){0,(short)first,(short)w,(short)(first+h)};
    return a;
}
static void generation_end(ScrnInfoPtr s,bool failed)
{
    R128InfoPtr i=R128PTR(s); if(!i)return;
    if(failed) {
        if(i->accel) XAADestroyInfoRec(i->accel);
        xfree(i->scratch_save);i->scratch_save=NULL;
        if(i->adaptor){xfree(i->adaptor->pPortPrivates[0].ptr);xf86XVFreeVideoAdaptorRec(i->adaptor);i->adaptor=NULL;}
    }
    i->accel=NULL;
    xfree(cursor_areas[s->scrnIndex]);cursor_areas[s->scrnIndex]=NULL;
}
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks={.driver_i2c=driver_i2c,.driver_ddc=driver_ddc,.driver_halt_on_fault=driver_halt_on_fault,
    .wait_preserve_write=wait_preserve_write,.driver_modules=driver_modules};
static const struct xddx_driver driver={&R128,waits,sizeof(waits)/sizeof(*waits),r128_port_mode_valid,generation_end,last_row,kept,&hooks};
int r128_port_open(const struct xddx_pci *pci,const struct xddx_services *sv,const struct xddx_option *o,unsigned n,struct xddx **out)
{
    if(xddx_current)return -16;
    gR128EntityIndex=-1;keep=loading=false;
    return xddx_open(&driver,pci,sv,o,n,out);
}
void r128_port_destroy(struct xddx *p){xddx_destroy(p);keep=loading=false;gR128EntityIndex=-1;}
int r128_port_attach(struct xddx *p,const struct xddx_layout *l,const struct xddx_mode *m)
{
    if(!p || !l || !m || p!=xddx_current)return -22;
    /* Verify firmware's linear primary scanout before any DDX operation. */
    uint32_t ctl=p->sv->reg_read(p->sv->ctx,R128_CRTC_GEN_CNTL,32);
    unsigned format=(ctl>>8)&7;
    unsigned expected=l->bpp==8?2:l->bpp==16?(l->depth==15?3:4):l->bpp==24?5:6;
    uint32_t h=p->sv->reg_read(p->sv->ctx,R128_CRTC_H_TOTAL_DISP,32);
    uint32_t v=p->sv->reg_read(p->sv->ctx,R128_CRTC_V_TOTAL_DISP,32);
    if(!(ctl&R128_CRTC_EN) || !(ctl&R128_CRTC_EXT_DISP_EN) || (ctl&R128_CRTC_CUR_EN) || format!=expected ||
       (((h>>16)&0x1ff)+1)*8!=m->width || (((v>>16)&0x7ff)+1)!=m->height ||
       p->sv->reg_read(p->sv->ctx,R128_CRTC_OFFSET,32)!=0 ||
       p->sv->reg_read(p->sv->ctx,R128_CRTC_OFFSET_CNTL,32)!=0 ||
       (p->sv->reg_read(p->sv->ctx,R128_CRTC_PITCH,32)&0x7ff)*8!=l->pitch_pixels)return -95;
    if(p->current){int e=xddx_close(p);if(e)return e;}
    keep=loading=true;
    int e=xddx_enter(p,l,m);loading=false;return e;
}
int r128_port_enter(struct xddx *p,const struct xddx_layout *l,const struct xddx_mode *m)
{
    if(keep && p && p->current){int e=xddx_close(p);if(e)return e;}
    keep=false; return xddx_enter(p,l,m);
}
int r128_port_leave(struct xddx *p) { return xddx_leave(p); }
int r128_port_close(struct xddx *p) { return xddx_close(p); }
int r128_port_sync(struct xddx *p) { return xddx_sync(p); }
int r128_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { return xddx_fill(p, x, y, w, h, pixel); }
int r128_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy(p, sx, sy, dx, dy, w, h); }
int r128_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int r128_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int r128_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]) { return xddx_cursor_image(p, source, mask); }
int r128_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return xddx_cursor_colors(p, bg, fg); }
int r128_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int r128_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int r128_port_dpms(struct xddx *p, int mode) { return xddx_dpms(p, mode); }
int r128_port_blank(struct xddx *p, bool blank) { return xddx_blank(p, blank); }
int r128_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return xddx_palette(p, first, count, rgb); }


const char *r128_port_fault(const struct xddx *p){return xddx_fault(p);}
void r128_port_fault_clear(struct xddx *p){xddx_fault_clear(p);}
int r128_port_reclaim(struct xddx *p)
{
    if(!p || p!=xddx_current || !p->current || p->state!=XDDX_ACTIVE)return -19;
    R128InfoPtr i=R128PTR(p->current->scrn);i->fifo_slots=0;
    return xddx_sync(p);
}
/* fx-xddxinteg round 2: accel_ops.wait_vblank of the DDX owner is the
 * driver's own R128WaitForVerticalSync (r128_driver.c:364-374, declared in
 * r128.h:518): acknowledge GEN_INT_STATUS VSYNC, poll until the CRTC sets
 * it. The poll is the waits[] retrace entry, so a missing vertical sync ends
 * the wait without a fault, as upstream falls out after R128_TIMEOUT. */
int r128_port_wait_vblank(struct xddx *p)
{
    if(!p || p!=xddx_current || !p->current || p->state!=XDDX_ACTIVE)return -19;
    if(p->fault)return -5;
    xddx_wait_begin();
    R128WaitForVerticalSync(p->current->scrn);
    return p->fault?-5:0;
}
/* The bytes r128_crtc_load_cursor_image copies per CRTC:
 * CURSOR_WIDTH * CURSOR_HEIGHT / 4 (r128_cursor.c 62-63, 187). */
#define R128_PORT_CURSOR_IMAGE (64u*64u/4u)
void r128_port_info(const struct xddx *p,struct r128_port_info *out)
{
    if(!out)return;memset(out,0,sizeof(*out));if(!p)return;
    out->state=p->state;out->scanout_kept=keep;out->engine_timeouts=p->engine_timeouts;out->retrace_timeouts=p->retrace_timeouts;
    const struct xddx_screen *s=p->current;if(!s || !s->scrn)return;
    out->width=p->mode.width;out->height=p->mode.height;out->bpp=s->layout.bpp;
    out->pitch_bytes=s->scrn->displayWidth*s->layout.bpp/8;out->video_ram_kb=s->scrn->videoRam;
    out->accel=s->xaa!=NULL;out->hw_cursor=s->cursor!=NULL;
    R128EntPtr e=R128EntPriv(s->scrn);
    if(e && e->Controller[0])out->cursor_offset=e->Controller[0]->cursor_offset;
    R128InfoPtr i=R128PTR(s->scrn);
    xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(s->scrn);
    if(out->hw_cursor && i && i->FB && c) {
        unsigned end=out->cursor_offset;
        for(int n=0;n<c->num_crtc;n++) {
            R128CrtcPrivatePtr r=c->crtc[n]?c->crtc[n]->driver_private:NULL;
            if(!r)continue;
            if(r->cursor_offset<out->cursor_offset){end=0;break;}   /* not R128CursorInit's layout */
            if(r->cursor_offset+R128_PORT_CURSOR_IMAGE>end)end=r->cursor_offset+R128_PORT_CURSOR_IMAGE;
        }
        out->cursor_image=(const volatile unsigned char *)i->FB+out->cursor_offset+s->scrn->fbOffset;
        out->cursor_bytes=end>out->cursor_offset?end-out->cursor_offset:0;
    }
}
uint32_t ciuki_r128_bios(const unsigned char *rom,unsigned at,unsigned bytes)
{
    if(!rom || at>65536u-bytes){if(xddx_current && !xddx_current->fault)xddx_current->fault="invalid_video_bios";return 0;}
    uint32_t v=0;for(unsigned i=0;i<bytes;i++)v|=(uint32_t)rom[at+i]<<(i*8);return v;
}

void ciuki_r128_keep_controllers(ScrnInfoPtr s)
{
    R128InfoPtr i=R128PTR(s);xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(s);
    if(!c)return;
    for(int n=0;n<c->num_crtc;n++) {
        R128CrtcPrivatePtr private=c->crtc[n]->driver_private;
        uint32_t ctl=private->crtc_id?i->SavedReg.crtc2_gen_cntl:i->SavedReg.crtc_gen_cntl;
        c->crtc[n]->enabled=!!(ctl&(private->crtc_id?R128_CRTC2_EN:R128_CRTC_EN));
    }
}

int r128_port_resident_rows(struct xddx *p,unsigned rows){return xddx_resident_rows(p,rows);}
int r128_port_adjust_frame(struct xddx *p,unsigned row){return xddx_adjust_frame(p,row);}
