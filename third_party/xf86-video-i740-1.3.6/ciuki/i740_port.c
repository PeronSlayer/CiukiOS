/* Platform glue for the complete i740 1.3.6 DDX. SPDX-License-Identifier: MIT */
#include "config.h"
#include "xddx.h"
#include "xf86xv.h"
#include "xf86fbman.h"
#include "i740.h"
#include "i740_port.h"

extern DriverRec I740;
static bool keep_scanout;
static bool transport_away;
static FBAreaPtr resident_area;
static const unsigned char cursor_registers[] = {
    CURSOR_CONTROL, CURSOR_BASEADDR_LO, CURSOR_BASEADDR_HI,
    CURSOR_X_LO, CURSOR_X_HI, CURSOR_Y_LO, CURSOR_Y_HI
};
/* DoRestore's overlay control plus I740ResetVideo's destination color key. */
static const unsigned char overlay_registers[] = {ACQ_CNTL_2, COL_KEY_CNTL_1, 0x3d, 0x3e, 0x3f, 0x40, 0x41, 0x42};
static int restore_failed(void)
{
    if (xddx_current && !xddx_current->fault) xddx_current->fault = "restore_readback";
    return FALSE;
}
void ciuki_i740_save_cursor(void *opaque)
{
    ScrnInfoPtr s = opaque;
    I740Ptr r = I740PTR(s);
    vgaHWPtr v = VGAHWPTR(s);
    unsigned char conf = r->SavedReg.PixelPipeCfg0;
    if (!(v->SavedReg.Attribute[0x10] & 1) && (!v->FontInfo1 || !v->FontInfo2 || !v->TextInfo)) {
        xddx_current->fault = "font_snapshot"; return;
    }
    r->cursorStateSaved = r->cursorBitsSaved = FALSE;
    r->savedStart[0] = v->readCrtc(v, EXT_START_ADDR);
    r->savedStart[1] = v->readCrtc(v, EXT_START_ADDR_HI);
    r->savedDPMS = (unsigned char)r->readControl(r, XRX, DPMS_SYNC_SELECT);
    for (unsigned i = 0; i < sizeof(overlay_registers); i++)
        r->savedOverlay[i] = (unsigned char)r->readControl(r, MRX, overlay_registers[i]);
    for (unsigned i = 0; i < sizeof(cursor_registers); i++)
        r->savedCursorRegs[i] = (unsigned char)r->readControl(r, XRX, cursor_registers[i]);
    if (ciuki_i740_fault()) return;
    /* vgaHW caches the colormap after its first save. Refresh the raw DAC
     * on every VT acquisition, including full i740 DAC_8_BIT components. */
    r->writeStandard(r, DACRX, 0);
    for (unsigned i = 0; i < sizeof(v->SavedReg.DAC); i++)
        v->SavedReg.DAC[i] = (unsigned char)r->readStandard(r, DACDATA);
    r->writeControl(r, XRX, PIXPIPE_CONFIG_0, conf | EXTENDED_PALETTE);
    r->writeStandard(r, DACRX, 4);
    for (unsigned i = 0; i < sizeof(r->savedCursorPalette); i++)
        r->savedCursorPalette[i] = (unsigned char)r->readStandard(r, DACDATA);
    r->writeControl(r, XRX, PIXPIPE_CONFIG_0, conf);
    r->writeStandard(r, DACMASK, r->savedDacMask);
    if (!ciuki_i740_fault()) r->cursorStateSaved = TRUE;
}
int ciuki_i740_save_cursor_bits(void *opaque)
{
    ScrnInfoPtr s = opaque;
    I740Ptr r = I740PTR(s);
    if (ciuki_i740_fault()) return FALSE;
    if (!r->cursorStateSaved || !r->FbBase || !r->CursorStart ||
        r->CursorStart > r->FbMapSize || sizeof(r->savedCursorBits) > r->FbMapSize - r->CursorStart)
        return restore_failed();
    if (r->cursorBitsSaved) return r->savedCursorOffset == r->CursorStart ? TRUE : restore_failed();
    volatile unsigned char *bits = r->FbBase + r->CursorStart;
    for (unsigned i = 0; i < sizeof(r->savedCursorBits); i++) r->savedCursorBits[i] = bits[i];
    r->savedCursorOffset = r->CursorStart;
    r->cursorBitsSaved = TRUE;
    return TRUE;
}
/* These are the pinned cursor accessors/registers, with a snapshot instead
 * of newly computed positions/colors. Restore before the saved enable bit. */
int ciuki_i740_restore_cursor(void *opaque)
{
    ScrnInfoPtr s = opaque;
    I740Ptr r = I740PTR(s);
    if (ciuki_i740_fault()) return FALSE;
    if (xddx_fbman_restore_pattern(xddx_screen(s))) return restore_failed();
    if (!r->cursorStateSaved) return TRUE; /* failure before cursor takeover */
    unsigned char conf = r->SavedReg.PixelPipeCfg0;
    r->writeControl(r, XRX, PIXPIPE_CONFIG_0, conf & ~HW_CURSOR_ENABLE);
    if (ciuki_i740_fault()) return FALSE;
    if (r->cursorBitsSaved) {
        if (!r->FbBase || r->savedCursorOffset > r->FbMapSize ||
            sizeof(r->savedCursorBits) > r->FbMapSize - r->savedCursorOffset) return restore_failed();
        volatile unsigned char *bits = r->FbBase + r->savedCursorOffset;
        for (unsigned i = 0; i < sizeof(r->savedCursorBits); i++) bits[i] = r->savedCursorBits[i];
        for (unsigned i = 0; i < sizeof(r->savedCursorBits); i++)
            if (bits[i] != r->savedCursorBits[i]) return restore_failed();
    }
    for (unsigned i = 0; i < sizeof(cursor_registers); i++) {
        r->writeControl(r, XRX, cursor_registers[i], r->savedCursorRegs[i]);
        if ((unsigned char)r->readControl(r, XRX, cursor_registers[i]) != r->savedCursorRegs[i])
            return restore_failed();
    }
    r->writeControl(r, XRX, PIXPIPE_CONFIG_0, (conf & ~HW_CURSOR_ENABLE) | EXTENDED_PALETTE);
    r->writeStandard(r, DACWX, 4);
    for (unsigned i = 0; i < sizeof(r->savedCursorPalette); i++)
        r->writeStandard(r, DACDATA, r->savedCursorPalette[i]);
    r->writeStandard(r, DACRX, 4);
    for (unsigned i = 0; i < sizeof(r->savedCursorPalette); i++)
        if ((unsigned char)r->readStandard(r, DACDATA) != r->savedCursorPalette[i]) return restore_failed();
    r->writeControl(r, XRX, PIXPIPE_CONFIG_0, conf & ~HW_CURSOR_ENABLE);
    vgaHWPtr v = VGAHWPTR(s);
    v->writeCrtc(v, EXT_START_ADDR, r->savedStart[0]);
    v->writeCrtc(v, EXT_START_ADDR_HI, r->savedStart[1]);
    r->writeControl(r, XRX, DPMS_SYNC_SELECT, r->savedDPMS);
    if (v->readCrtc(v, EXT_START_ADDR) != r->savedStart[0] ||
        v->readCrtc(v, EXT_START_ADDR_HI) != r->savedStart[1] ||
        (unsigned char)r->readControl(r, XRX, DPMS_SYNC_SELECT) != r->savedDPMS) return restore_failed();
    return !ciuki_i740_fault();
}
void ciuki_i740_restore_check(void *opaque)
{
    ScrnInfoPtr s = opaque;
    I740Ptr r = I740PTR(s);
    vgaHWPtr v = VGAHWPTR(s);
    if (ciuki_i740_fault()) return;
    for (unsigned i = 0; i < sizeof(overlay_registers); i++) {
        r->writeControl(r, MRX, overlay_registers[i], r->savedOverlay[i]);
        if ((unsigned char)r->readControl(r, MRX, overlay_registers[i]) != r->savedOverlay[i]) {
            restore_failed(); return;
        }
    }
    /* DoRestore's final vgaHWProtect(FALSE) unblanks unconditionally. Keep
     * the firmware/DOS owner's saved screen-off state as well. */
    v->writeSeq(v, 1, v->SavedReg.Sequencer[1]);
    if (v->readSeq(v, 1) != v->SavedReg.Sequencer[1]) { restore_failed(); return; }
    /* Check the fields restored by upstream DoRestore, with its masks for
     * reserved bits. A posted write with no effect is not a restore proof. */
    const unsigned char indices[] = {PIXPIPE_CONFIG_0, PIXPIPE_CONFIG_1, BITBLT_CNTL,
        VCLK2_VCO_M, VCLK2_VCO_N, VCLK2_VCO_MN_MSBS, VCLK2_VCO_DIV_SEL, PLL_CNTL};
    const unsigned char values[] = {r->SavedReg.PixelPipeCfg0, r->SavedReg.PixelPipeCfg1,
        r->SavedReg.BitBLTControl, r->SavedReg.VideoClk2_M, r->SavedReg.VideoClk2_N,
        r->SavedReg.VideoClk2_MN_MSBs, r->SavedReg.VideoClk2_DivisorSel, r->SavedReg.PLLControl};
    const unsigned char masks[] = {0x9b, DISPLAY_COLOR_MODE, COLEXP_MODE, 255, 255, 255, 255, 255};
    for (unsigned i = 0; i < sizeof(indices); i++)
        if (((unsigned char)r->readControl(r, XRX, indices[i]) & masks[i]) != (values[i] & masks[i])) {
            restore_failed(); return;
        }
    for (unsigned i = 0; i < 25; i++) {
        unsigned char value = v->readCrtc(v, i);
        /* vgaHWLock changes the protection bit after this check. */
        if (value != v->SavedReg.CRTC[i]) { restore_failed(); return; }
    }
    const unsigned char cr_indices[] = {EXT_VERT_TOTAL, EXT_VERT_DISPLAY, EXT_VERT_SYNC_START,
        EXT_VERT_BLANK_START, EXT_HORIZ_TOTAL, EXT_HORIZ_BLANK, EXT_OFFSET, INTERLACE_CNTL};
    const unsigned char cr_values[] = {r->SavedReg.ExtVertTotal, r->SavedReg.ExtVertDispEnd,
        r->SavedReg.ExtVertSyncStart, r->SavedReg.ExtVertBlankStart, r->SavedReg.ExtHorizTotal,
        r->SavedReg.ExtHorizBlank, r->SavedReg.ExtOffset, r->SavedReg.InterlaceControl};
    for (unsigned i = 0; i < sizeof(cr_indices); i++)
        if (v->readCrtc(v, cr_indices[i]) != cr_values[i]) { restore_failed(); return; }
    r->writeStandard(r, DACRX, 0);
    for (unsigned i = 0; i < sizeof(v->SavedReg.DAC); i++)
        if ((unsigned char)r->readStandard(r, DACDATA) != v->SavedReg.DAC[i]) { restore_failed(); return; }
    r->writeStandard(r, DACMASK, r->savedDacMask);
    if ((unsigned char)r->readStandard(r, DACMASK) != r->savedDacMask || ciuki_i740_fault()) {
        restore_failed(); return;
    }
    r->cursorStateSaved = r->cursorBitsSaved = FALSE;
}
int ciuki_i740_probe(void)
{
    const struct xddx *p=xddx_current;
    return p && (p->pci.vendor==PCI_VENDOR_INTEL || p->pci.vendor==PCI_VENDOR_REAL3D) &&
        (p->pci.device==PCI_CHIP_I740_AGP || p->pci.device==PCI_CHIP_I740_PCI);
}
int ciuki_i740_keep(void) { return keep_scanout; }
int ciuki_i740_attach(void *opaque)
{
    ScrnInfoPtr s=opaque;
    I740Ptr r=I740PTR(s);
    vgaHWPtr v=VGAHWPTR(s);
    unsigned format=s->bitsPerPixel==8?DISPLAY_8BPP_MODE:s->bitsPerPixel==16?
        (s->depth==15?DISPLAY_15BPP_MODE:DISPLAY_16BPP_MODE):s->bitsPerPixel==24?DISPLAY_24BPP_MODE:DISPLAY_32BPP_MODE;
    unsigned pitch=((unsigned)r->SavedReg.ExtOffset<<8|v->SavedReg.CRTC[0x13])*8;
    unsigned width=((unsigned)v->SavedReg.CRTC[1]+1)*8;
    unsigned height=((unsigned)r->SavedReg.ExtVertDispEnd<<8|v->SavedReg.CRTC[0x12])+1;
    unsigned colexp=s->bitsPerPixel==8?COLEXP_8BPP:s->bitsPerPixel==16?COLEXP_16BPP:
        s->bitsPerPixel==24?COLEXP_24BPP:COLEXP_RESERVED;
    /* vgaReg.CRTC contains only standard registers. Extended offsets must
     * use the driver's existing checked VGA accessor. */
    unsigned origin=v->readCrtc(v,EXT_START_ADDR),origin_hi=v->readCrtc(v,EXT_START_ADDR_HI);
    if(ciuki_i740_fault() || (r->SavedReg.PixelPipeCfg1&DISPLAY_COLOR_MODE)!=format ||
       (r->SavedReg.BitBLTControl&COLEXP_MODE)!=colexp ||
       (r->SavedReg.PixelPipeCfg0&HW_CURSOR_ENABLE) ||
       pitch!=(unsigned)s->displayWidth*(s->bitsPerPixel/8) || width!=(unsigned)s->currentMode->HDisplay ||
       height!=(unsigned)s->currentMode->VDisplay || (r->SavedReg.InterlaceControl&INTERLACE_ENABLE) ||
       v->SavedReg.CRTC[0x0c] || v->SavedReg.CRTC[0x0d] ||
       (origin&0x7f) || origin_hi)return FALSE;
    r->ModeReg=r->SavedReg;
    return TRUE;
}

int ciuki_i740_fault(void)
{ return !xddx_current || xddx_current->fault != NULL; }

/* Upstream's exact wait predicates, with a deadline and a frozen-clock cap.
 * A timeout suppresses subsequent writes through the shared checked I/O
 * boundary. Nothing resets the engine or replays a submitted operation. */
int ciuki_i740_wait(void *opaque, unsigned kind, unsigned count)
{
    I740Ptr r = opaque;
    struct xddx *p = xddx_current;
    if (!p || !r || p->fault) return -5;
    if (kind > 3 || ((kind == 2 || kind == 3) && count > 15)) return -22;
    uint64_t start = p->sv->now_us(p->sv->ctx);
    for (unsigned reads = 0; reads < 262144; reads++) {
        uint32_t value;
        bool busy;
        if (kind == 0) {
            value = (unsigned char)r->readControl(r, XRX, BITBLT_CNTL);
            busy = (value & BITBLT_STATUS) != 0;
        } else if (kind == 1) {
            value = MMIO_IN32(r->MMIOBase, BITBLT_CONTROL);
            busy = (value & BLTR_STATUS) != 0;
        } else {
            value = MMIO_IN8(r->MMIOBase, kind == 2 ? LP_FIFO_COUNT : HP_FIFO_COUNT);
            busy = value > 15 - count;
        }
        if (p->fault) return -5;
        if (value == (kind == 0 || kind == 2 || kind == 3 ? 255u : UINT32_MAX)) {
            p->fault = "engine_dead";
            return -5;
        }
        if (!busy) return 0;
        if ((reads & 63u) == 63u && p->sv->now_us(p->sv->ctx) - start >= 100000) break;
    }
    p->fault = "engine_timeout";
    p->engine_timeouts++;
    return -110;
}

int i740_port_mode_valid(uint16_t device, const struct xddx_layout *l,
                         const struct xddx_mode *m, unsigned kb)
{
    if ((device != PCI_CHIP_I740_AGP && device != PCI_CHIP_I740_PCI) || !l || !m ||
        !((l->bpp == 8 && l->depth == 8) || (l->bpp == 16 && (l->depth == 15 || l->depth == 16)) ||
          ((l->bpp == 24 || l->bpp == 32) && l->depth == 24)) ||
        l->pitch_pixels < 320 || l->pitch_pixels > 1600 || (l->pitch_pixels & 7) ||
        m->width < 320 || m->width > l->pitch_pixels || (m->width & 7) ||
        m->height < 200 || m->height > 1200) return -22;
    if (kb && (uint64_t)l->pitch_pixels * (l->bpp / 8) * m->height > (uint64_t)kb * 1024) return -22;
    return 0;
}

static bool halt_on_fault(void) { return true; }
static bool offscreen(void) { return true; }
static bool ddc(void) { return true; }
static bool kept(void) { return keep_scanout; }
static int idle(I740Ptr r)
{
    int e=ciuki_i740_wait(r,2,15);
    if(!e)e=ciuki_i740_wait(r,3,15);
    if(!e)e=ciuki_i740_wait(r,1,0);
    if(!e)e=ciuki_i740_wait(r,0,0);
    return e;
}
static bool release_ready(ScrnInfoPtr s)
{
    if(ciuki_i740_fault())return false;
    /* Away: firmware may own the backing. An untouched failed start needs
     * no engine probe; every VT-owning screen must prove the FIFOs drained. */
    if(!s->vtSema)return true;
    return !idle(I740PTR(s));
}
static int abort_start(ScrnInfoPtr s)
{
    if (ciuki_i740_fault()) return -5;
    if (!s->vtSema) return 0;
    I740Ptr r = I740PTR(s);
    int e = idle(r);
    if (e) return e;
    s->LeaveVT(s->scrnIndex, 0);
    if (ciuki_i740_fault()) return -5;
    s->vtSema = FALSE;
    return 0;
}
static void generation_end(ScrnInfoPtr s, bool failed)
{
    I740Ptr r = I740PTR(s);
    if (!r) return;
    resident_area = NULL; /* framebuffer manager frees the generation */
    if (failed && r->AccelInfoRec) XAADestroyInfoRec(r->AccelInfoRec);
    r->AccelInfoRec = NULL;
    if(failed && r->CursorInfoRec && xddx_screen(s)->cursor!=r->CursorInfoRec)
        xf86DestroyCursorInfoRec(r->CursorInfoRec);
    r->CursorInfoRec = NULL; /* server owns a failed generation's cursor */
    xfree(r->DGAModes); r->DGAModes = NULL; r->numDGAModes = 0;
    if(r->rc_i2c)xf86DestroyI2CBusRec(r->rc_i2c,TRUE,TRUE);
    r->rc_i2c=NULL;
    ciuki_i740_video_fini(s);
    r->MMIOBase = r->FbBase = NULL;
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static const struct xddx_hooks hooks = {
    .driver_halt_on_fault = halt_on_fault,
    .driver_abort_start = abort_start,
    .release_ready = release_ready,
    .driver_offscreen = offscreen,
    .driver_i2c = ddc, .driver_ddc = ddc
};
static const struct xddx_driver descriptor = {
    .driver = &I740, .mode_valid = i740_port_mode_valid,
    .generation_end = generation_end, .last_row = last_row, .hooks = &hooks,
    .scanout_kept = kept
};
int i740_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                   const struct xddx_option *o, unsigned n, struct xddx **out)
{
    if (!sv || !sv->physical_read || !sv->physical_write) return -22;
    int e=xddx_open(&descriptor, pci, sv, o, n, out);
    if(!e)transport_away=false;
    return e;
}
int i740_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if(!p || p!=xddx_current || i740_port_mode_valid(p->pci.device,l,m,0))return -22;
    if(transport_away)return -16;
    if(p->fault)return -5;
    if(keep_scanout){int e=xddx_close(p);if(e)return e;}
    keep_scanout=false;return xddx_enter(p,l,m);
}
int i740_port_attach(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if(!p || p!=xddx_current || i740_port_mode_valid(p->pci.device,l,m,0))return -22;
    if(transport_away)return -16;
    if(p->fault)return -5;
    if(p->current){int e=xddx_close(p);if(e)return e;}
    keep_scanout=true;return xddx_enter(p,l,m);
}
int i740_port_leave(struct xddx *p)
{if(transport_away)return -16;if(p && p==xddx_current && p->fault)return -5;int e=xddx_leave(p);if(!e)keep_scanout=false;return e;}
int i740_port_close(struct xddx *p)
{if(transport_away)return -16;if(p && p==xddx_current && p->fault)return -5;int e=xddx_close(p);if(!e)keep_scanout=false;return e;}
int i740_port_destroy(struct xddx *p)
{if(!p)return 0;if(transport_away)return -16;if(p==xddx_current && p->fault)return -5;int e=xddx_destroy(p);if(!e)keep_scanout=false;return e;}
int i740_port_idle(struct xddx *p)
{
    if(transport_away)return -16;
    if (!p || p != xddx_current || p->state==XDDX_AWAY) return -22;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        ScrnInfoPtr s = p->screens[i].scrn;
        I740Ptr r = s ? I740PTR(s) : NULL;
        if (r && r->MMIOBase) return idle(r);
    }
    return -5;
}
bool i740_port_suspended(const struct xddx *p)
{return p && p==xddx_current && transport_away;}
int i740_port_suspend(struct xddx *p)
{
    if(!p || p!=xddx_current || p->state!=XDDX_ACTIVE || !p->current || p->fault)return -5;
    if(transport_away)return 0;
    int e=i740_port_idle(p);
    if(!e && p->current->cursor)e=xddx_cursor_show(p,false);
    if(e)return e;
    I740Ptr r=I740PTR(p->current->scrn);
    unsigned conf=(unsigned char)r->readControl(r,XRX,PIXPIPE_CONFIG_0);
    if(ciuki_i740_fault())return -5;
    if(conf&HW_CURSOR_ENABLE) {p->fault="cursor_hide_readback";return -5;}
    transport_away=true;
    return 0;
}
int i740_port_resume(struct xddx *p)
{
    if(!i740_port_suspended(p) || p->fault)return -5;
    /* Reacquisition consumes the old idle proof even if the new probe
     * fails. An unsafe live engine must not look suspended/releasable. */
    transport_away=false;
    return i740_port_idle(p);
}
int i740_port_sync(struct xddx *p) { return transport_away ? -16 : xddx_sync(p); }
unsigned i740_port_capabilities(const struct xddx *p)
{
    if (transport_away || !p || p!=xddx_current || p->state!=XDDX_ACTIVE || p->fault || !p->current) return 0;
    const struct xddx_screen *s=p->current;
    I740Ptr r=I740PTR(s->scrn);
    unsigned caps=s->xaa && s->xaa->SetupForSolidFill && s->xaa->SubsequentSolidFillRect &&
        s->xaa->SetupForScreenToScreenCopy && s->xaa->SubsequentScreenToScreenCopy ? 1u:0u;
    if(s->cursor && r->CursorStart && r->CursorStart<4u*1024u*1024u &&
        r->CursorStart<=r->FbMapSize && r->FbMapSize-r->CursorStart>=1024 &&
        !(s->scrn->currentMode->Flags&V_DBLSCAN))caps|=2;
    return caps;
}
/* fx-i740 round 3: the first VRAM byte the DDX does not use: past the scanout
 * and every framebuffer-manager allocation (the cursor/overlay area of
 * I740CursorInit, the borrowed mono pattern). 0 when the port is not active.
 * fx-gpuedges E1: the resident band is not counted. It is the presenter's
 * off-screen rows, which the 3D OPEN retires through the presenter's prepare
 * step before it places its planes (i740_3d_drm.c, owner.c i740_3d_open), and
 * no band is allocated while a session holds the planes (owner.c offscreen).
 * Counting it made every QUERY and OPEN after the desktop's first cached
 * frame plan above a band that reaches the top of VRAM (-ENOSPC). */
uint32_t i740_port_offscreen_end(const struct xddx *p)
{
    if (transport_away || !p || p!=xddx_current || p->state!=XDDX_ACTIVE || p->fault || !p->current) return 0;
    const struct xddx_screen *s=p->current;
    uint32_t end=xddx_fbman_end_except(p,resident_area);
    uint64_t screen=(uint64_t)s->scrn->displayWidth*(unsigned)s->scrn->virtualY*((unsigned)s->scrn->bitsPerPixel/8u);
    I740Ptr r=I740PTR(s->scrn);
    if(r->CursorStart && (uint64_t)r->CursorStart+4096u>end)end=r->CursorStart+4096u; /* cursor and overlay page */
    return screen>end?(uint32_t)screen:end;
}
int i740_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t c)
{ return transport_away ? -16 : xddx_fill(p, x, y, w, h, c); }
int i740_port_copy(struct xddx *p, int x, int y, int dx, int dy, int w, int h)
{ return transport_away ? -16 : xddx_copy(p, x, y, dx, dy, w, h); }
int i740_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t *b, uint32_t fg, uint32_t bg)
{
    if(transport_away)return -16;
    /* Upstream uses signed -1 to request transparency. The native API's
     * colors are storage pixels: discard unused high bytes first, so an
     * all-ones opaque background never requests a transparent pattern. */
    if(p && p==xddx_current && p->current) {
        unsigned bpp=(unsigned)p->current->scrn->bitsPerPixel;
        uint32_t mask=bpp==8?255u:bpp==16?65535u:bpp==24?0xffffffu:UINT32_MAX;
        fg&=mask;bg&=mask;
    }
    return xddx_pattern(p, x, y, w, h, b, fg, bg);
}
int i740_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *b, unsigned stride, uint32_t fg, uint32_t bg)
{ return transport_away ? -16 : xddx_expand(p, x, y, w, h, b, stride, fg, bg); }
int i740_port_cursor_image(struct xddx *p, const uint8_t *s, const uint8_t *m)
{ return i740_port_capabilities(p)&2 ? xddx_cursor_image(p, s, m) : -95; }
int i740_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg)
{
    if(transport_away)return -16;
    if(p && p==xddx_current && p->current && p->state==XDDX_ACTIVE && !p->fault) {
        I740Ptr r=I740PTR(p->current->scrn);
        unsigned conf=(unsigned char)r->readControl(r,XRX,PIXPIPE_CONFIG_0);
        if(ciuki_i740_fault())return -5;
        if(!(conf&DAC_8_BIT)) {bg=(bg>>2)&0x3f3f3f;fg=(fg>>2)&0x3f3f3f;}
    }
    return xddx_cursor_colors(p, bg, fg);
}
int i740_port_cursor_move(struct xddx *p, int x, int y) { return transport_away ? -16 : xddx_cursor_move(p, x, y); }
int i740_port_cursor_show(struct xddx *p, bool on)
{ return transport_away ? -16 : on && !(i740_port_capabilities(p)&2) ? -95 : xddx_cursor_show(p, on); }
int i740_port_dpms(struct xddx *p, int mode) { return transport_away ? -16 : xddx_dpms(p, mode); }
int i740_port_palette(struct xddx *p, unsigned start, unsigned n, const uint8_t *rgb) { return transport_away ? -16 : xddx_palette(p, start, n, rgb); }
const char *i740_port_fault(const struct xddx *p) { return xddx_fault(p); }
void i740_port_fault_clear(struct xddx *p) { if(p && p==xddx_current)xddx_fault_clear(p); }

int i740_port_resident_rows(struct xddx *p, unsigned rows)
{
    int e=xddx_resident_rows(p,rows);
    if(!e && !rows && resident_area) {xf86FreeOffscreenArea(resident_area);resident_area=NULL;}
    return e;
}
int i740_port_resident_band(struct xddx *p,unsigned *first,unsigned *end)
{
    if(!p || p!=xddx_current || !p->current || !(i740_port_capabilities(p)&1))return -95;
    struct xddx_screen *s=p->current;
    /* Keep XAA's cached mono pattern outside the resident surface heap. */
    if(!s->mono_pattern)s->mono_pattern=xf86AllocateOffscreenArea(&s->screen,8,1,8,NULL,NULL,NULL);
    if(!s->mono_pattern)return -12;
    bool fresh=!resident_area;
    if(fresh) {
        int width=0,height=0;
        if(!xf86QueryLargestOffscreenArea(&s->screen,&width,&height,0,0,0) || height<=0)return -95;
        resident_area=xf86AllocateOffscreenArea(&s->screen,width,height,0,NULL,NULL,NULL);
        if(!resident_area)return -12;
    }
    unsigned begin=(unsigned)resident_area->box.y1,last=(unsigned)resident_area->box.y2;
    int e=xddx_resident_rows(p,last);
    if(e) {
        /* fx-gpuedges E6: an area allocated by this call and refused by the server
         * was never published (no row of it was drawn or shown): it goes back to
         * the framebuffer manager at once, as XAA and the DDXs free an offscreen
         * area they cannot use (xf86FreeOffscreenArea), instead of holding the
         * manager's end up (3D planes start past it) until the generation ends.
         * A band published earlier stays: it goes back only through
         * i740_port_resident_rows(p,0), after the owner homed the display. */
        if(fresh) {xf86FreeOffscreenArea(resident_area);resident_area=NULL;}
        return e;
    }
    *first=begin;*end=last;return 0;
}
int i740_port_adjust_frame(struct xddx *p, unsigned row)
{ return xddx_adjust_frame(p, row); }
int i740_port_wait_vblank(struct xddx *p)
{ return xddx_wait_vblank(p); }
/* Address bits from the upstream AdjustFrame above. The fatal path cannot
 * call that entry point: it may poll retrace or move a cursor. Direct owner
 * services bypass the ordinary DDX fault latch and preserve unrelated bits. */
void i740_port_home(struct xddx *p)
{
    if (!p || !p->current || !p->sv) return;
    const struct xddx_services *sv = p->sv;
    uint16_t cr = (sv->port_in(sv->ctx, 0x3cc) & 1) ? 0x3d4 : 0x3b4;
    uint8_t previous = sv->port_in(sv->ctx, cr);
    sv->port_out(sv->ctx, cr, 0x0c); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, 0x0d); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, EXT_START_ADDR_HI); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, EXT_START_ADDR); sv->port_out(sv->ctx, cr + 1, EXT_START_ADDR_ENABLE);
    sv->port_out(sv->ctx, cr, previous);
}
