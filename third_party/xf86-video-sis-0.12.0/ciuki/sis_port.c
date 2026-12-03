/* SiS instance of the shared xddx server. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "sis.h"
#include "sis_regs.h"
#include "sis_port.h"
extern DriverRec SIS;
extern void SISWaitRetraceCRT1(ScrnInfoPtr);
static bool lent;
static bool individual_modes(void) { return true; }
int sis_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{
    (void)device;
    if (!l || !m || !m->width || !m->height || m->width > l->pitch_pixels ||
        l->pitch_pixels < 256 || l->pitch_pixels > 4088 || m->height < 128 || m->height > 4096 || (l->pitch_pixels & 7) ||
        !((l->bpp == 8 && l->depth == 8) || (l->bpp == 16 && (l->depth == 15 || l->depth == 16)) ||
          (l->bpp == 32 && l->depth == 24))) return -22;
    if (kb && (uint64_t)l->pitch_pixels * (l->bpp / 8) * m->height > (uint64_t)kb * 1024) return -22;
    return xddx_default_mode(m, 5000, 400000, 8192, 8192) ? 0 : -22;
}
static void generation_end(ScrnInfoPtr s, bool failed)
{
    SISPtr t = SISPTR(s);
    if (!t) return;
    if (failed && t->AccelInfoPtr) { XAADestroyInfoRec(t->AccelInfoPtr); t->AccelInfoPtr = NULL; }
    t->CursorInfoPtr = NULL;
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static struct xddx_wait waits[] = {
    {0x8242, 16, true, 0xffff, 0, 1}, {0x8240, 16, true, 0xffff, 0, 1},
    {0x85ce, 16, true, 0xffff, 0, 2}, {0x85c8, 32, true, 0, 0, 2},
    {0, 8, false, 0, 8, 0}, {XDDX_WAIT_PORT|0x3da, 8, false, 0, 8, 0},
};
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const char *const *driver_modules(void);
static uint32_t wait_answer(const struct xddx_wait *);
static const struct xddx_hooks hooks = {.individual_modes = individual_modes, .driver_modules = driver_modules,
    .wait_answer = wait_answer};
static const struct xddx_driver driver = {
    &SIS, waits, sizeof(waits)/sizeof(*waits), sis_port_mode_valid, generation_end, last_row, NULL, &hooks
};
int sis_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                  const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!pci || pci->vendor != 0x1039 || !pci->primary) return -19;
    if (pci->device!=0x300 && pci->device!=0x5300 && pci->device!=0x6300 &&
        pci->device!=0x310 && pci->device!=0x315 && pci->device!=0x325 &&
        pci->device!=0x5315 && pci->device!=0x6325 && pci->device!=0x330 && pci->device!=0x6330) return -19;
    int e=xddx_open(&driver, pci, sv, options, count, out);
    if (!e) {
        /* The shared server admits only one instance. Rejected opens must
         * not change the live owner's relocated retrace supervision. */
        waits[4].offset=XDDX_WAIT_PORT|((uint32_t)pci->bar[2]+0x5a);
        lent=false;
    }
    return e;
}
void sis_port_destroy(struct xddx *p) { if (!lent) xddx_destroy(p); }
const char *sis_port_fault(const struct xddx *p) { return xddx_fault(p); }
void sis_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int sis_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m) { return lent ? -16 : xddx_enter(p, l, m); }
int sis_port_leave(struct xddx *p) { return lent ? -16 : xddx_leave(p); }
int sis_port_close(struct xddx *p) { return lent ? -16 : xddx_close(p); }
int sis_port_resident_rows(struct xddx *p,unsigned rows) { return lent && rows ? -16 : xddx_resident_rows(p,rows); }
int sis_port_adjust_frame(struct xddx *p,unsigned row)
{
    if(lent)return -16;
    if(!p || !p->current || !p->current->scrn)return -19;
    SISPtr t=SISPTR(p->current->scrn);
    if(!t || t->UseVESA)return -95; /* firmware-only address programming */
    return xddx_adjust_frame(p,row);
}
/* Register-only display reclaim. SISSetStartAddressCRT1/CRT2 and
 * SiS_UnLockCRT2 provide the packing; bypass xddx scopes and their waits. */
static uint8_t home_read(struct xddx *p,uint16_t port,uint8_t index)
{
    uint8_t old=p->sv->port_in(p->sv->ctx,port);
    p->sv->port_out(p->sv->ctx,port,index);
    uint8_t value=p->sv->port_in(p->sv->ctx,port+1);
    p->sv->port_out(p->sv->ctx,port,old);return value;
}
static void home_write(struct xddx *p,uint16_t port,uint8_t index,uint8_t value)
{
    uint8_t old=p->sv->port_in(p->sv->ctx,port);
    p->sv->port_out(p->sv->ctx,port,index);p->sv->port_out(p->sv->ctx,port+1,value);
    p->sv->port_out(p->sv->ctx,port,old);
}
void sis_port_scanout_home(struct xddx *p)
{
    if(!p || !p->current || !p->current->scrn || !p->sv->port_in || !p->sv->port_out)return;
    SISPtr t=SISPTR(p->current->scrn);if(!t || t->UseVESA)return;
    uint16_t cr=(uint16_t)(t->RelIO+CROFFSET),sr=(uint16_t)(t->RelIO+SROFFSET);
    uint8_t lock=home_read(p,cr,0x11);home_write(p,cr,0x11,lock&0x7f);
    home_write(p,cr,0x0d,0);home_write(p,cr,0x0c,0);home_write(p,sr,0x0d,0);
    if(t->VGAEngine==SIS_315_VGA)home_write(p,sr,0x37,home_read(p,sr,0x37)&0xfe);
    home_write(p,cr,0x11,lock);
    if(t->VBFlags & CRT2_ENABLE) {
        uint16_t part=(uint16_t)(t->RelIO+PART1OFFSET);
        uint8_t reg=t->VGAEngine==SIS_315_VGA?0x2f:0x24;
        lock=home_read(p,part,reg);home_write(p,part,reg,lock|1);
        home_write(p,part,0x06,0);home_write(p,part,0x05,0);home_write(p,part,0x04,0);
        if(t->VGAEngine==SIS_315_VGA)home_write(p,part,0x02,home_read(p,part,0x02)&0x7f);
        home_write(p,part,reg,lock);
    }
}
int sis_port_sync(struct xddx *p) { return xddx_sync(p); }
int sis_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { return lent ? -16 : xddx_fill(p, x, y, w, h, pixel); }
int sis_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return lent ? -16 : xddx_copy(p, sx, sy, dx, dy, w, h); }
int sis_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return lent ? -16 : xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int sis_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return lent ? -16 : xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int sis_port_image(struct xddx *p, int x, int y, int w, int h, const void *rows, unsigned stride, int rop) { return lent ? -16 : xddx_image(p, x, y, w, h, rows, stride, rop); }
int sis_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]) { return lent ? -16 : xddx_cursor_image(p, source, mask); }
int sis_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return lent ? -16 : xddx_cursor_colors(p, bg, fg); }
int sis_port_cursor_move(struct xddx *p, int x, int y) { return lent ? -16 : xddx_cursor_move(p, x, y); }
int sis_port_cursor_show(struct xddx *p, bool show) { return lent ? -16 : xddx_cursor_show(p, show); }
int sis_port_dpms(struct xddx *p, int mode) { return lent ? -16 : xddx_dpms(p, mode); }
int sis_port_blank(struct xddx *p, bool blank) { return lent ? -16 : xddx_blank(p, blank); }
int sis_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return lent ? -16 : xddx_palette(p, first, count, rgb); }

static const char *const *driver_modules(void) { static const char *const names[]={"ddc",NULL}; return names; }
static uint32_t wait_answer(const struct xddx_wait *w)
{
    if (w->offset==0x85c8 && xddx_current) {
        for(unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
            ScrnInfoPtr s=xddx_current->screens[i].scrn;
            if (s && s->driverPrivate) {
                SISPtr t=SISPTR(s);
                if (t->cmdQ_SharedWritePort) return *t->cmdQ_SharedWritePort;
            }
        }
    }
    return w->done;
}
void sis_port_info(const struct xddx *p, struct sis_info *out)
{
    if (!out) return;
    memset(out,0,sizeof(*out));
    if (!p) return;
    out->state=p->state; out->engine_timeouts=p->engine_timeouts;
    out->retrace_timeouts=p->retrace_timeouts; out->bios_bytes=p->bios_bytes;
    const struct xddx_screen *s=p->current;
    if (!s || !s->scrn || !s->scrn->driverPrivate) return;
    SISPtr t=SISPTR(s->scrn);
    out->vram_bytes=(unsigned)s->scrn->videoRam*1024;
    out->width=p->mode.width; out->height=p->mode.height;
    out->pitch_bytes=(unsigned)s->scrn->displayWidth*(unsigned)s->scrn->bitsPerPixel/8;
    out->bpp=(unsigned)s->scrn->bitsPerPixel;
    out->queue_offset=t->cmdQueueOffset; out->queue_bytes=t->cmdQueueSize;
    if(t->VGAEngine==SIS_300_VGA) {
        out->queue_bytes=t->TurboQueue ? t->cursorOffset*1024u : 0;
        out->queue_offset=out->queue_bytes ? out->vram_bytes-out->queue_bytes : 0;
    }
    out->cursor_offset=out->vram_bytes-t->cursorOffset*1024u-(unsigned)t->CursorSize;
    out->scratch_first=(uint32_t)t->availMem;
    unsigned expand=(unsigned)t->ColorExpandBufferNumber*(unsigned)t->PerColorExpandBufferSize;
    if (t->maxxfbmem < out->scratch_first) out->scratch_first=(uint32_t)t->maxxfbmem;
    if (out->scratch_first>=expand) out->scratch_first-=expand;
    out->scratch_first &= ~4095u;
    out->accel=s->xaa && s->xaa->SetupForSolidFill && s->xaa->SubsequentSolidFillRect;
    out->cursor=s->cursor != NULL;
    out->bridge_flags=t->VBFlags; out->bridge_flags2=t->VBFlags2;
}

int sis_port_wait_vblank(struct xddx *p)
{
    if (!p || p!=xddx_current || p->state!=XDDX_ACTIVE || !p->current) return -22;
    if (lent) return -16;
    unsigned timeouts=p->retrace_timeouts;
    xddx_wait_begin(); SISWaitRetraceCRT1(p->current->scrn);
    if(p->fault) return -5;
    /* Upstream returns early when CRT1 is off, without polling status.
     * Each original watchdog exhausts after 65536 reads; shared supervision
     * may expire earlier. Neither case proves an observed retrace. */
    if(!p->poll || p->poll->engine || !p->polls) return -19;
    return p->poll_expired || p->retrace_timeouts!=timeouts || p->polls>=65536 ? -110 : 0;
}
int sis_port_lend(struct xddx *p,bool take)
{
    if (!p || p!=xddx_current || p->state!=XDDX_ACTIVE || !p->current) return -22;
    if (take && (lent || (p->pci.device!=0x300 && p->pci.device!=0x5300 && p->pci.device!=0x6300))) return -16;
    if (!take && !lent) return -22;
    int e=xddx_sync(p);
    if (e) return e;
    SISPtr t=SISPTR(p->current->scrn);
    if (t->cmdQueueLenPtr) *t->cmdQueueLenPtr=0;
    lent=take;
    return 0;
}

void sis_port_subsystem(struct xddx *p,uint16_t vendor,uint16_t device)
{ xddx_subsystem(p,vendor,device); }
