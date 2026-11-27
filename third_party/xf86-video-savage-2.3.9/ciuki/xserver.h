/* Savage upstream state and entry-point plumbing for the compilation view.
 * X vocabulary and platform services come from the shared xddx layer.
 * No X server ABI or userspace types escape this translation unit.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SAVAGE_XSERVER_H
#define CIUKI_SAVAGE_XSERVER_H
#include "../../../src/kernel/drivers/video/s3savage/ddx.h"
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif

#define XDDX_SAVAGE_PORT 1
#include "../../../src/kernel/drivers/video/xddx/include/xserver.h"
#define exaWaitSync(s) SavageAccelSync(xf86ScreenToScrn(s))
#define SAVPTR(p) ((SavagePtr)(p)->driverPrivate)
#define VGAHWPTR(p) ((p)->vga)
#define DEPTH_BPP(depth) ((depth)==24 ? 32 : ((depth)+7)&~7)
#define vgaHWGetIOBase(h) ((h)->IOBase=(port_read((h)->port,0x83cc,1)&1)?0x3d0:0x3b0)
#define DEPTH_2ND(p) ((p)->depth > 8 ? (p)->depth : SAVPTR(p)->overlayDepth)
#include "../upstream/src/savage_regs.h"
#include "../upstream/src/savage_pciids.h"
#include "../upstream/src/savage_streams.h"
#include "../upstream/src/savage_vbe.h"
#include "types.inc"
#include "../upstream/src/savage_bci.h"
#include "pci.inc"

typedef struct { unsigned chipset,width,height,cpp,frontOffset,backOffset,depthOffset; } SAVAGEDRIRec,*SAVAGEDRIPtr;
typedef struct { unsigned ctxOwner; } SAVAGESAREAPrivRec,*SAVAGESAREAPrivPtr;
struct savage_ddx {
    SavageRec sav;
    ScrnInfoRec screen;
    ScreenRec xscreen;
    int entities[1];
    vgaHWRec vga;
    struct pci_device pci;
    vbeInfoRec vbe;
    xf86Int10InfoRec int10;
    struct savage_ddx_services services;
    XAAInfoRec xaa;
    xf86CursorInfoRec cursor;
    uint32_t upload_row[2048];
    DisplayModeRec current;
    struct {
        uint16_t NumModes;
        SavageModeEntry Modes[SAVAGE_DDX_MAX_BIOS_MODES];
    } table;
    uint8_t refresh[SAVAGE_DDX_MAX_BIOS_MODES][SAVAGE_DDX_MAX_REFRESH];
    struct { void *devPrivate; } dri_info;
    SAVAGEDRIRec dri;
    SAVAGESAREAPrivRec sarea;
    unsigned dri_context;
    SavageEntRec entity;
    DevUnion entity_private;
    uint16_t mode_ids[257];
    uint8_t bios_scratch[4096];
    uint8_t catalogue_refresh[SAVAGE_DDX_MAX_BIOS_MODES][SAVAGE_DDX_MAX_REFRESH];
    bool bios_scratch_active, requested_bios;
    unsigned catalogue_bpp, lcd_clock_khz;
    const uint8_t *edid;
    unsigned bios_device_saved;
    enum savage_ddx_state state;
    int error;
    bool mapped, saved, save_started, away;
    struct { void *address; uint32_t bytes; } maps[3];
    /* fx-deskaccel: the record SavageEXAInit fills (exaDriverAlloc returns
     * it) and the pixmap describing the framebuffer for its hooks. */
    ExaDriverRec exa;
    bool exa_ready;
    /* fx-q3cpu round 7: the DRI page the owner programmed (0: none) and
     * whether the 2D waits currently read the status shadow. */
    uint32_t page_phys;
    bool shadow_waits;
};
#define PORT(p) ((struct savage_ddx *)((char *)(p) - offsetof(struct savage_ddx, sav)))
static uint32_t port_read(struct savage_ddx *, uint32_t, unsigned);
static void port_write(struct savage_ddx *, uint32_t, unsigned, uint32_t);
#define MMIO_OFF(base, addr) ((uint32_t)((uintptr_t)(base) - (uintptr_t)psav->MapBase + (addr)))
#define MMIO_IN8(base, addr) ((CARD8)port_read(PORT(psav),MMIO_OFF(base,addr),1))
#define MMIO_IN16(base, addr) ((CARD16)port_read(PORT(psav),MMIO_OFF(base,addr),2))
#define MMIO_IN32(base, addr) port_read(PORT(psav),MMIO_OFF(base,addr),4)
#define MMIO_OUT8(base, addr, value) port_write(PORT(psav),MMIO_OFF(base,addr),1,(CARD8)(value))
#define MMIO_OUT16(base, addr, value) port_write(PORT(psav),MMIO_OFF(base,addr),2,(CARD16)(value))
#define MMIO_OUT32(base, addr, value) port_write(PORT(psav),MMIO_OFF(base,addr),4,(CARD32)(value))
#undef BCI_SEND
#define BCI_SEND(value) do { port_write(PORT(psav),(uint32_t)((uintptr_t)bci_ptr-(uintptr_t)psav->MapBase),4,(value)); bci_ptr++; } while (0)
#define GET_XAAINFORECPTR_FROM_SCRNINFOPTR(s) (&PORT(SAVPTR(s))->xaa)
#define XAAGetCopyROP(r) SavageGetCopyROP(r)
#define XAAGetCopyROP_PM(r) port_unsupported_rop(r)
static int port_unsupported_rop(int);
static int XAAHelpPatternROP(ScrnInfoPtr, int *, int *, unsigned, int *);
static void port_fb_write(struct savage_ddx *, uint32_t, const void *, uint32_t);
static CARD32 port_shadow_word(struct savage_ddx *, int);
static void port_bci_bulk(struct savage_ddx *, volatile CARD32 *, const CARD32 *, unsigned);
#define usleep(us) port_delay(PORT(psav),us)
static void port_delay(struct savage_ddx *, unsigned);
static int pci_device_map_range(struct pci_device *, unsigned long, unsigned long, unsigned, void **);
static int pci_device_unmap_range(struct pci_device *, void *, unsigned long);
#define xf86IsPrimaryPci(p) ((void)(p), TRUE)
static void vgaHWSave(ScrnInfoPtr, vgaRegPtr, unsigned);
static void vgaHWRestore(ScrnInfoPtr, vgaRegPtr, unsigned);
static Bool vgaHWInit(ScrnInfoPtr, DisplayModePtr);
static void vgaHWProtect(ScrnInfoPtr, Bool);
#define vgaHWCopyReg(d,s) (*(d)=*(s))
#define vgaHWSetStdFuncs(h) ((void)(h))
#define vgaHWSetMmioFuncs(h,b,o) ((void)(h),(void)(b),(void)(o))
#define vgaHWUnmapMem(s) ((void)(s))
static void xf86ExecX86int10(xf86Int10InfoPtr);
static Bool VBESetVBEMode(vbeInfoPtr, int, void *);
#define xf86LoaderCheckSymbol(n) ((void)(n), TRUE)
static DevUnion *xf86GetEntityPrivate(int, int);
typedef struct { uint16_t *VideoModePtr; } VbeInfoBlock;
#define SEG_ADDR(a) ((unsigned)(a)>>4)
#define SEG_OFF(a) ((unsigned)(a)&15)
#define xf86ErrorFVerb(...) ((void)0)
#define xf86EnableIO() ((void)0)
static void *xf86Int10AllocPages(xf86Int10InfoPtr, unsigned, int *);
static void xf86Int10FreePages(xf86Int10InfoPtr, void *, unsigned);
static void port_panel_monitor(struct savage_ddx *);
/* fx-deskaccel: EXA server entry points used by SavageEXAInit (exa.c). */
static ExaDriverPtr exaDriverAlloc(void);
static Bool exaDriverInit(ScreenPtr, ExaDriverPtr);
static void SavageUpdateKey(ScrnInfoPtr,int,int,int);
#define DRIGetSAREAPrivate(s) (&PORT(SAVPTR(xf86ScreenToScrn(s)))->sarea)
#define DRIGetContext(s) (PORT(SAVPTR(xf86ScreenToScrn(s)))->dri_context)
static void SavageStreamsOn(ScrnInfoPtr);
static void SavageStreamsOff(ScrnInfoPtr);
static void SavageInitSecondaryStream(ScrnInfoPtr);
#define inCRReg(r) (VGAHWPTR(pScrn))->readCrtc(VGAHWPTR(pScrn),r)
#define outCRReg(r,v) (VGAHWPTR(pScrn))->writeCrtc(VGAHWPTR(pScrn),r,v)
static void port_hsync(ScrnInfoPtr, unsigned);
#define waitHSync(n) port_hsync(pScrn,n)
#define iabs(a) ((int)(a)>0?(a):(-(a)))
static ScrnInfoPtr gpScrn;
static int gSavageEntityIndex;
#endif
