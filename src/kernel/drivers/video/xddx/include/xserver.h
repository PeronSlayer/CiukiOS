/* Shared X server service layer of the DDX ports: the CiukiOS view of the
 * X server interfaces the ported X.Org drivers call. One header for every
 * driver; a lane adds the declarations its driver needs here, never in a
 * private copy. First users: xf86-video-vesa 2.3.0 and the xorg-server 1.7.7
 * VBE module.
 *
 * Types and prototypes only, no hardware sequence. Structures keep the
 * upstream field names of xorg-server 1.7.7 (hw/xfree86/common/xf86str.h,
 * xf86.h, xf86Opt.h, include/scrnintstr.h, hw/xfree86/int10/xf86int10.h,
 * hw/xfree86/vgahw/vgaHW.h, libpciaccess pciaccess.h) reduced to the members
 * the drivers touch. The upstream headers that are used unmodified are
 * vendored once in third_party/xorg-server-headers. Deviations:
 *   - no floating point exists in the CiukiOS kernel: sync ranges, gamma and
 *     DisplayModeRec.HSync/VRefresh are integers (Hz);
 *   - every service is a static function of the including translation unit
 *     (server.inc), because each driver is compiled as one unit with its
 *     own server instance and no module loader.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_XSERVER_H
#define CIUKI_XDDX_XSERVER_H
#include "services.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- build configuration the upstream configure script would produce ---- */
#define XSERVER_LIBPCIACCESS 1
#define HAVE_PANELID 1
#define HAVE_XEXTPROTO_71 1
#define PACKAGE_VERSION_MAJOR 2
#define PACKAGE_VERSION_MINOR 3
#define PACKAGE_VERSION_PATCHLEVEL 0
#define ABI_VIDEODRV_VERSION 0x00060000
#define GET_ABI_MAJOR(v) (((v) >> 16) & 0xffff)
#define X_LITTLE_ENDIAN 1234
#define X_BYTE_ORDER X_LITTLE_ENDIAN
#define BITMAP_BIT_ORDER 0
#define _X_EXPORT
#define _X_UNUSED

/* ---- X11/Xmd.h, X11/Xdefs.h ---- */
typedef uint8_t CARD8;
typedef uint16_t CARD16;
typedef uint32_t CARD32;
typedef int32_t INT32;
typedef int Bool;
typedef void *pointer;
typedef unsigned long IOADDRESS;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif

#ifndef XDDX_SAVAGE_PORT
/* ---- libc subset (glue implementations, bounded) ---- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
size_t strlen(const char *);
static char *xddx_strcpy(char *, const char *);
static char *xddx_strdup(const char *);
static int xddx_sprintf(char *, const char *, ...);
#define strcpy xddx_strcpy
#define strdup xddx_strdup
#define sprintf xddx_sprintf
#define bzero(p, n) memset((p), 0, (n))
static void *xddx_alloc(size_t bytes, bool zero);
static void xddx_free(void *);
static void *xddx_realloc(void *, size_t);
#define xalloc(n) xddx_alloc((n), false)
#define xnfalloc(n) xddx_alloc((n), false)
#define xcalloc(a, b) xddx_alloc((size_t)(a) * (size_t)(b), true)
#define xnfcalloc(a, b) xddx_alloc((size_t)(a) * (size_t)(b), true)
#define xrealloc(p, n) xddx_realloc((p), (n))
#define xfree(p) xddx_free((void *)(p))

#endif
/* ---- xf86str.h: modes and monitor ---- */
typedef enum {
    MODE_OK = 0, MODE_HSYNC, MODE_VSYNC, MODE_H_ILLEGAL, MODE_V_ILLEGAL,
    MODE_BAD_WIDTH, MODE_NOMODE, MODE_NO_INTERLACE, MODE_NO_DBLESCAN,
    MODE_NO_VSCAN, MODE_MEM, MODE_VIRTUAL_X, MODE_VIRTUAL_Y, MODE_MEM_VIRT,
    MODE_NOCLOCK, MODE_CLOCK_HIGH, MODE_CLOCK_LOW, MODE_CLOCK_RANGE,
    MODE_BAD_HVALUE, MODE_BAD_VVALUE, MODE_BAD_VSCAN, MODE_HSYNC_NARROW,
    MODE_HSYNC_WIDE, MODE_HBLANK_NARROW, MODE_HBLANK_WIDE, MODE_VSYNC_NARROW,
    MODE_VSYNC_WIDE, MODE_VBLANK_NARROW, MODE_VBLANK_WIDE, MODE_PANEL,
    MODE_INTERLACE_WIDTH, MODE_ONE_WIDTH, MODE_ONE_HEIGHT, MODE_ONE_SIZE,
    MODE_NO_REDUCED, MODE_BAD = -2, MODE_ERROR = -1
} ModeStatus;
enum { V_PHSYNC = 0x0001, V_NHSYNC = 0x0002, V_PVSYNC = 0x0004, V_NVSYNC = 0x0008,
       V_INTERLACE = 0x0010, V_DBLSCAN = 0x0020, V_CLKDIV2 = 0x4000 };
enum { MODECHECK_INITIAL = 0, MODECHECK_FINAL = 1 };
#define M_T_BUILTIN 0x01
#define M_T_DEFAULT 0x10
#define M_T_USERDEF 0x20
#define M_T_DRIVER 0x40
#ifdef XDDX_SAVAGE_PORT
typedef struct xddx_crtc_mode DisplayModeRec, *DisplayModePtr;
#else
typedef struct _DisplayModeRec {
    struct _DisplayModeRec *prev, *next;
    char *name;
    ModeStatus status;
    int type;
    int Clock; /* kHz */
    int HDisplay, HSyncStart, HSyncEnd, HTotal, HSkew;
    int VDisplay, VSyncStart, VSyncEnd, VTotal, VScan;
    int Flags;
    int PrivSize;
    INT32 *Private;
    int HSync, VRefresh; /* integer Hz (upstream: float) */
} DisplayModeRec, *DisplayModePtr;
#endif
typedef struct { int hi, lo; } range; /* integer Hz (upstream: float kHz/Hz) */
#define XDDX_HSYNC_31_5 31500 /* upstream literal 31.5 (kHz) */
#define XDDX_VBE_MODE_LIMIT 512 /* bound of the BIOS mode-list scan (VBE module patch B1) */
typedef struct { unsigned char raw[128]; } xf86Monitor, *xf86MonPtr;
typedef struct {
    int nHsync;
    range hsync[8];
    int nVrefresh;
    range vrefresh[8];
    DisplayModePtr Modes, Last;
    xf86MonPtr DDC;
} MonRec, *MonPtr;
typedef struct { int red, green, blue; } Gamma;
typedef struct { CARD32 red, green, blue; } rgb;
typedef struct { char **modes; int virtualX, virtualY; } DispRec, *DispPtr;
typedef struct { MonPtr monitor; } confScreenRec, *confScreenPtr;
typedef void *ClockRangePtr;
typedef enum { LOOKUP_DEFAULT = 0, LOOKUP_BEST_REFRESH } LookupModeFlags;
#define Support24bppFb 0x01
#define Support32bppFb 0x02
#define SupportConvert24to32 0x04
#define SupportConvert32to24 0x08
#define PreferConvert24to32 0x10
#define PROBE_DETECT 0x01

/* ---- options ---- */
typedef enum { OPTV_NONE = 0, OPTV_BOOLEAN = 5 } OptionValueType;
typedef union { unsigned long num; char *str; Bool bool_; } ValueUnion; /* upstream member: bool */
typedef struct {
    int token;
    const char *name;
    OptionValueType type;
    ValueUnion value;
    Bool found;
} OptionInfoRec, *OptionInfoPtr;
typedef struct { int token; const char *name; } SymTabRec, *SymTabPtr;

/* ---- pciaccess.h ---- */
#define PCI_MATCH_ANY (~0u)
struct pci_id_match {
    uint32_t vendor_id, device_id, subvendor_id, subdevice_id;
    uint32_t device_class, device_class_mask;
    intptr_t match_data;
};
struct pci_device { uint16_t vendor_id, device_id; uint32_t device_class;
    struct { uint64_t base_addr; uint32_t size; } regions[3];
    void *port;
};
typedef uint64_t pciaddr_t;
typedef struct {int numChipset, PCIid, res;} PciChipsets;
typedef union {void *ptr;} DevUnion;
#define PCI_DEV_MAP_FLAG_WRITABLE 1u
#define PCI_DEV_MAP_FLAG_WRITE_COMBINE 2u

/* ---- screens ---- */
typedef struct _Screen *ScreenPtr;
typedef struct _ScrnInfoRec *ScrnInfoPtr;
typedef struct _DriverRec *DriverPtr;
typedef Bool (*CloseScreenProcPtr)(int, ScreenPtr);
typedef Bool (*CreateScreenResourcesProcPtr)(ScreenPtr);
typedef void xf86EnableDisableFBAccessProc(int, Bool);
typedef struct {
    short class;
    int offsetRed, offsetGreen, offsetBlue;
    unsigned long redMask, greenMask, blueMask;
} VisualRec, *VisualPtr;
typedef struct _Screen {
    ScrnInfoPtr ciuki_scrn;
    int myNum;
    VisualPtr visuals;
    short numVisuals;
    CreateScreenResourcesProcPtr CreateScreenResources;
    CloseScreenProcPtr CloseScreen;
    Bool (*SaveScreen)(ScreenPtr, int);
    void *(*GetScreenPixmap)(ScreenPtr);
} ScreenRec;
#define StaticGray 0
#define PseudoColor 3
#define TrueColor 4
#define DirectColor 5
#define DynamicClass 1
#define TrueColorMask (1 << TrueColor)
#define SCREEN_SAVER_ON 0
#define SCREEN_SAVER_OFF 1
#define SCREEN_SAVER_FORCER 2
#define DPMSModeOn 0
#define DPMSModeStandby 1
#define DPMSModeSuspend 2
#define DPMSModeOff 3
typedef enum { BUS_NONE, BUS_PCI, BUS_last } BusType;
typedef struct { int index; struct { BusType type; } location; } EntityInfoRec, *EntityInfoPtr;
typedef void *GDevPtr;
typedef struct _ScrnInfoRec {
    struct _vgaHW *vga;
    int colorKey;
    int driverVersion;
    const char *driverName;
    ScreenPtr pScreen;
    int scrnIndex;
    int imageByteOrder, bitmapBitOrder;
    int bitsPerPixel, depth;
    rgb weight, mask, offset;
    int rgbBits, defaultVisual;
    int virtualX, virtualY, displayWidth;
    int frameX0, frameY0;
    DisplayModePtr modePool, modes, currentMode;
    confScreenPtr confScreen;
    MonPtr monitor;
    DispPtr display;
    int *entityList;
    int xDpi, yDpi;
    const char *name;
    pointer driverPrivate;
    const char *chipset;
    Bool progClock;
    int videoRam;
    unsigned long memPhysBase, fbOffset;
    IOADDRESS domainIOBase;
    pointer options;
    Bool vtSema;
    Bool (*Probe)(DriverPtr, int);
    Bool (*PreInit)(ScrnInfoPtr, int);
    Bool (*ScreenInit)(int, ScreenPtr, int, char **);
    Bool (*SwitchMode)(int, DisplayModePtr, int);
    void (*AdjustFrame)(int, int, int, int);
    Bool (*EnterVT)(int, int);
    void (*LeaveVT)(int, int);
    void (*FreeScreen)(int, int);
    ModeStatus (*ValidMode)(int, DisplayModePtr, Bool, int);
    xf86EnableDisableFBAccessProc *EnableDisableFBAccess;
} ScrnInfoRec;
typedef struct _DriverRec {
    int driverVersion;
    const char *driverName;
    void (*Identify)(int);
    Bool (*Probe)(DriverPtr, int);
    const OptionInfoRec *(*AvailableOptions)(int, int);
    pointer module;
    int refCount;
    pointer driverFunc;
    const struct pci_id_match *supported_devices;
    Bool (*PciProbe)(DriverPtr, int, struct pci_device *, intptr_t);
} DriverRec;
typedef enum { X_PROBED, X_CONFIG, X_DEFAULT, X_CMDLINE, X_NOTICE, X_ERROR,
               X_WARNING, X_INFO, X_NONE, X_NOT_IMPLEMENTED, X_UNKNOWN = -1 } MessageType;

/* ---- int10 (xf86int10.h) ---- */
#ifdef XDDX_SAVAGE_PORT
typedef struct xddx_regs xf86Int10InfoRec, *xf86Int10InfoPtr;
#else
typedef struct {
    int entityIndex, scrnIndex;
    int Flags;
    int num, ax, bx, cx, dx, si, di, es, bp, flags;
} xf86Int10InfoRec, *xf86Int10InfoPtr;
#endif
#ifndef XDDX_SAVAGE_PORT
#define SEG_ADDR(x) (((x) >> 4) & 0x00F000)
#define SEG_OFF(x) ((x) & 0x0FFFF)
#define SET_BIOS_SCRATCH 0x1
#define RESTORE_BIOS_SCRATCH 0x2
static xf86Int10InfoPtr xf86ExtendedInitInt10(int entityIndex, int Flags);
static void xf86FreeInt10(xf86Int10InfoPtr);
static void *xf86Int10AllocPages(xf86Int10InfoPtr, int num, int *off);
static void xf86Int10FreePages(xf86Int10InfoPtr, void *pbase, int num);
static pointer xf86int10Addr(xf86Int10InfoPtr, CARD32 addr);
static void xf86ExecX86int10(xf86Int10InfoPtr);

#endif
/* ---- vgaHW.h register names (xorg-server 1.7.7 hw/xfree86/vgahw/vgaHW.h) ---- */
#define VGA_ATTR_INDEX 0x3C0
#define VGA_ATTR_DATA_W 0x3C0
#define VGA_ATTR_DATA_R 0x3C1
#define VGA_MISC_OUT_W 0x3C2
#define VGA_SEQ_INDEX 0x3C4
#define VGA_SEQ_DATA 0x3C5
#define VGA_MISC_OUT_R 0x3CC
#define VGA_GRAPH_INDEX 0x3CE
#define VGA_GRAPH_DATA 0x3CF
#define VGA_IOBASE_COLOR 0x3D0
#define VGA_CRTC_INDEX_OFFSET 0x04
#define VGA_CRTC_DATA_OFFSET 0x05
#define VGA_IN_STAT_1_OFFSET 0x0A
#ifndef XDDX_SAVAGE_PORT
static unsigned char xddx_inb(unsigned long port);
static void xddx_outb(unsigned long port, unsigned char value);
#define inb(p) xddx_inb(p)
#define outb(p, v) xddx_outb((p), (unsigned char)(v))
static void slowbcopy_frombus(unsigned char *src, unsigned char *dst, int count);
static void slowbcopy_tobus(const unsigned char *src, unsigned char *dst, int count);

#endif
/* ---- shadow.h ---- */
typedef struct _shadowBuf *shadowBufPtr;
typedef void (*ShadowUpdateProc)(ScreenPtr, shadowBufPtr);
typedef void *(*ShadowWindowProc)(ScreenPtr, CARD32 row, CARD32 offset, int mode,
                                  CARD32 *size, void *closure);
#define SHADOW_WINDOW_WRITE 4
#ifndef XDDX_SAVAGE_PORT
static void shadowUpdatePacked(ScreenPtr, shadowBufPtr);
static Bool shadowSetup(ScreenPtr);
static Bool shadowAdd(ScreenPtr, void *pixmap, ShadowUpdateProc, ShadowWindowProc, int, void *);
static void shadowRemove(ScreenPtr, void *pixmap);

#endif
/* ---- colormap, DGA ---- */
typedef struct { unsigned short red, green, blue; } LOCO;
typedef void xf86LoadPaletteProc(ScrnInfoPtr, int, int *, LOCO *, VisualPtr);
#define CMAP_RELOAD_ON_MODE_SWITCH 0x0004
typedef struct {
    DisplayModePtr mode;
    int flags, byteOrder, depth, bitsPerPixel;
    unsigned long red_mask, green_mask, blue_mask;
    short visualClass;
    int xViewportStep, yViewportStep, viewportWidth, viewportHeight;
    int bytesPerScanline, imageWidth, imageHeight, pixmapWidth, pixmapHeight;
    int maxViewportX, maxViewportY;
    unsigned char *address;
} DGAModeRec, *DGAModePtr;
#define DGA_CONCURRENT_ACCESS 0x00000001
#define DGA_PIXMAP_AVAILABLE 0x00000080
#define DGA_NEED_ROOT 0x00000001
typedef struct {
    Bool (*OpenFramebuffer)(ScrnInfoPtr, char **, unsigned char **, int *, int *, int *);
    void (*CloseFramebuffer)(ScrnInfoPtr);
    Bool (*SetMode)(ScrnInfoPtr, DGAModePtr);
    void (*SetViewport)(ScrnInfoPtr, int, int, int);
    int (*GetViewport)(ScrnInfoPtr);
    void (*Sync)(ScrnInfoPtr);
    void *FillRect, *BlitRect, *BlitTransRect;
} DGAFunctionRec, *DGAFunctionPtr;

#ifndef XDDX_SAVAGE_PORT
/* ---- server services (each implemented once in ddx.c) ---- */
static ScrnInfoPtr *xf86Screens;
static unsigned long serverGeneration;
static void xf86DrvMsg(int scrnIndex, MessageType, const char *format, ...);
static void xf86DrvMsgVerb(int scrnIndex, MessageType, int verb, const char *format, ...);
static void xf86ErrorF(const char *format, ...);
static void xf86ErrorFVerb(int verb, const char *format, ...);
static void ErrorF(const char *format, ...);
#define DebugF(...) ((void)0) /* upstream debug text only; its arguments use doubles */
static void xf86PrintChipsets(const char *, const char *, SymTabPtr);
static ScrnInfoPtr xf86ConfigPciEntity(ScrnInfoPtr, int, int, void *, void *, void *, void *, void *, void *);
static int xf86MatchDevice(const char *, GDevPtr **);
static EntityInfoPtr xf86GetEntityInfo(int);
static ScrnInfoPtr xf86FindScreenForEntity(int);
static pointer xf86LoadSubModule(ScrnInfoPtr, const char *);
static void xf86UnloadSubModule(pointer);
static Bool xf86SetDepthBpp(ScrnInfoPtr, int depth, int bpp, int fbbpp, int depth24flags);
static void xf86PrintDepthBpp(ScrnInfoPtr);
static Bool xf86SetWeight(ScrnInfoPtr, rgb weight, rgb mask);
static Bool xf86SetDefaultVisual(ScrnInfoPtr, int visual);
static Bool xf86SetGamma(ScrnInfoPtr, Gamma);
static void xf86SetDpi(ScrnInfoPtr, int, int);
static void xf86CollectOptions(ScrnInfoPtr, pointer);
static void xf86ProcessOptions(int scrnIndex, pointer options, OptionInfoPtr);
static Bool xf86ReturnOptValBool(const OptionInfoRec *, int token, Bool def);
static Bool xf86GetOptValBool(const OptionInfoRec *, int token, Bool *value);
static void xf86ShowUnusedOptions(int scrnIndex, pointer options);
static xf86MonPtr xf86InterpretEDID(int scrnIndex, unsigned char *block);
static void xf86PrintEDID(xf86MonPtr);
static Bool xf86SetDDCproperties(ScrnInfoPtr, xf86MonPtr);
static ModeStatus xf86CheckModeForMonitor(DisplayModePtr, MonPtr);
/* Stands for the CVT-derived sync ranges of VBEInterpretPanelID (PATCHES.md B2). */
static void xddx_panel_ranges(ScrnInfoPtr, int width, int height);
static DisplayModePtr xf86GTFMode(int h_pixels, int v_lines, int freq, int interlaced, int margins);
static int xf86ValidateModes(ScrnInfoPtr, DisplayModePtr availModes, char **modeNames,
    ClockRangePtr, int *linePitches, int minPitch, int maxPitch, int pitchInc,
    int minHeight, int maxHeight, int virtualX, int virtualY, int apertureSize, LookupModeFlags);
static void xf86PruneDriverModes(ScrnInfoPtr);
static void xf86PrintModes(ScrnInfoPtr);
static const char *xf86ModeStatusToString(ModeStatus);
static void miClearVisualTypes(void);
static Bool miSetVisualTypes(int depth, int visuals, int bitsPerRGB, int preferred);
static int miGetDefaultVisualMask(int depth);
static Bool miSetPixmapDepths(void);
static Bool fbScreenInit(ScreenPtr, pointer bits, int xsize, int ysize, int dpix, int dpiy, int width, int bpp);
static Bool fbPictureInit(ScreenPtr, void *, int);
static void xf86SetBlackWhitePixels(ScreenPtr);
static void miInitializeBackingStore(ScreenPtr);
static void xf86SetBackingStore(ScreenPtr);
static pointer xf86GetPointerScreenFuncs(void);
static Bool miDCInitialize(ScreenPtr, pointer);
static Bool miCreateDefColormap(ScreenPtr);
static Bool xf86HandleColormaps(ScreenPtr, int maxColors, int sigRGBbits, xf86LoadPaletteProc *,
                                void *setOverscan, unsigned int flags);
static Bool xf86DPMSInit(ScreenPtr, void (*set)(ScrnInfoPtr, int, int), int flags);
static Bool xf86IsUnblank(int mode);
static void SetTimeSinceLastInputEvent(void);
static Bool DGAInit(ScreenPtr, DGAFunctionPtr, DGAModePtr, int num);
static int pci_device_map_range(struct pci_device *, unsigned long base, unsigned long size,
                                unsigned flags, void **addr);
static int pci_device_unmap_range(struct pci_device *, void *memory, unsigned long size);
static pointer xf86MapDomainMemory(int scrnIndex, int flags, struct pci_device *, unsigned long base,
                                   unsigned long size);
static void xf86UnMapVidMem(int scrnIndex, pointer base, unsigned long size);
#endif /* server registration services */

#include "../../../../../../third_party/xorg-server-headers/ciuki/vga_constants.h"
typedef struct xddx_vga vgaRegRec, *vgaRegPtr;
#ifdef XDDX_SAVAGE_PORT
typedef enum {
    DDC_UNCHECKED,
    DDC_NONE,
    DDC_1,
    DDC_2,
    DDC_1_2
}
ddc_lvl;

typedef struct {
    xf86Int10InfoPtr pInt10;
    int version;
    pointer memory;
    int real_mode_base;
    int num_pages;
    Bool init_int10;
    ddc_lvl ddc;
    Bool ddc_blank;
} vbeInfoRec, *vbeInfoPtr;
#endif
typedef uint32_t Pixel;
typedef struct {
    struct { ScreenPtr pScreen; unsigned bitsPerPixel; } drawable;
    unsigned offset, pitch;
} PixmapRec, *PixmapPtr;
#define xf86ScreenToScrn(s) ((s)->ciuki_scrn)
#define exaGetPixmapOffset(p) ((p)->offset)
#define exaGetPixmapPitch(p) ((p)->pitch)
#define exaMarkSync(s) ((void)(s))
typedef struct { unsigned FullPlanemask; } XAAInfoRec, *XAAInfoRecPtr;
typedef struct { unsigned Flags; } xf86CursorInfoRec, *xf86CursorInfoPtr;
typedef struct _vgaHW {
    vgaRegRec SavedReg, ModeReg;
    int IOBase;
    Bool ShowOverscan;
    void *port;
    uint8_t (*readCrtc)(struct _vgaHW *, unsigned);
    uint8_t (*readSeq)(struct _vgaHW *, unsigned);
    uint8_t (*readST01)(struct _vgaHW *);
    void (*writeCrtc)(struct _vgaHW *, unsigned, unsigned);
    void (*writeSeq)(struct _vgaHW *, unsigned, unsigned);
} vgaHWRec, *vgaHWPtr;
typedef void *I2CBusPtr, *XF86VideoAdaptorPtr, *XF86OffscreenImagePtr;
/* fx-deskaccel: the EXA driver record (xorg-server 1.7.7 exa/exa.h, struct
 * _ExaDriver, EXA 2.x), upstream field names and order. A DDX fills it in
 * its EXAInit; the port reads the hooks back. Render/composite and
 * migration hooks are not a CiukiOS service and keep untyped slots. */
#define EXA_OFFSCREEN_PIXMAPS (1 << 0)
typedef struct _ExaDriver {
    int exa_major, exa_minor;
    CARD8 *memoryBase;
    unsigned long offScreenBase;
    unsigned long memorySize;
    int pixmapOffsetAlign;
    int pixmapPitchAlign;
    int flags;
    int maxX;
    int maxY;
    void *offScreenAreas;
    Bool needsSync;
    int lastMarker;
    Bool (*PrepareSolid)(PixmapPtr pPixmap, int alu, Pixel planemask, Pixel fg);
    void (*Solid)(PixmapPtr pPixmap, int x1, int y1, int x2, int y2);
    void (*DoneSolid)(PixmapPtr pPixmap);
    Bool (*PrepareCopy)(PixmapPtr pSrcPixmap, PixmapPtr pDstPixmap, int dx, int dy, int alu, Pixel planemask);
    void (*Copy)(PixmapPtr pDstPixmap, int srcX, int srcY, int dstX, int dstY, int width, int height);
    void (*DoneCopy)(PixmapPtr pDstPixmap);
    void *CheckComposite, *PrepareComposite, *Composite, *DoneComposite;
    Bool (*UploadToScreen)(PixmapPtr pDst, int x, int y, int w, int h, char *src, int src_pitch);
    void *UploadToScratch;
    Bool (*DownloadFromScreen)(PixmapPtr pSrc, int x, int y, int w, int h, char *dst, int dst_pitch);
    int (*MarkSync)(ScreenPtr pScreen);
    void (*WaitMarker)(ScreenPtr pScreen, int marker);
    void *PrepareAccess, *FinishAccess, *PixmapIsOffscreen;
} ExaDriverRec, *ExaDriverPtr;
typedef struct {int16_t x,y;uint16_t width,height;} xRectangle;

#ifdef XDDX_SAVAGE_PORT
#define TRACE(x) ((void)0)
#define xf86DrvMsg(...) ((void)0)
#define xf86Msg(...) ((void)0)
#define ErrorF(...) ((void)0)
#define xf86GetVerbosity() 0
#define strerror(e) "service error"
#define mem_barrier() __asm__ volatile("" ::: "memory")
#define RES_SHARED_VGA 0
#define RES_UNDEFINED 0
#define VF_STREAMS_ON 1
#define GXclear 0
#define GXcopy 3
#define GXnoop 5
#define GXinvert 10
#define GXset 15
#define ROP_PAT 1
#define ROP_SRC 2
#define NO_SRC_ROP(r) ((r)==GXclear || (r)==GXset || (r)==GXnoop || (r)==GXinvert)
#define HARDWARE_CURSOR_TRUECOLOR_AT_8BPP 1
#define SCRN_ARG_TYPE ScrnInfoPtr
#define SCRN_INFO_PTR(arg) ScrnInfoPtr pScrn = (arg)
#define VT_FUNC_ARGS_DECL ScrnInfoPtr arg
#define SWITCH_MODE_ARGS_DECL ScrnInfoPtr arg, DisplayModePtr mode
#define ADJUST_FRAME_ARGS_DECL ScrnInfoPtr arg, int x, int y
#define ADJUST_FRAME_ARGS(p,x,y) p,x,y
#endif
#endif
