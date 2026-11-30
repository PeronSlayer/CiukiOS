/* CiukiOS host harness: DirectDraw emulation and the recording GFXDD32
 * replacement for the Intel740 capture (fx-i740 round 2).
 *
 * Surfaces follow the DirectX 5 DDK internal layout (DDRAWI_DDRAWSURFACE_INT
 * -> _LCL -> _GBL with fpVidMem/lPitch), because Win9x vendor ICDs read the
 * global surface record directly.  Video memory is one host block standing
 * for the i740 local memory; the AGP aperture is another.  GFXDD32 entry
 * points hand out 8 KiB DMA buffers inside the fake aperture and record each
 * submitted buffer with the dword count the raster layer reports.
 */
#define _GNU_SOURCE
#include "capture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef uint32_t DWORD;
typedef int32_t LONG;
typedef int BOOL;
typedef int32_t HRESULT;

static uint8_t *local_mem, *agp_mem;
static uint32_t local_next = 0, agp_next = 0;

static void mem_init(void)
{
    if (local_mem) return;
    local_mem = mmap(NULL, FAKE_LOCAL_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    agp_mem = mmap(NULL, FAKE_AGP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (local_mem == MAP_FAILED || agp_mem == MAP_FAILED) { perror("fake memory"); _exit(4); }
}
uint8_t *fake_local_mem(void) { mem_init(); return local_mem; }
uint8_t *fake_agp_mem(void) { mem_init(); return agp_mem; }
uint32_t fake_agp_phys(const void *p)
{
    uintptr_t a = (uintptr_t)p, b = (uintptr_t)agp_mem;
    if (a >= b && a < b + FAKE_AGP_SIZE) return FAKE_AGP_BASE + (uint32_t)(a - b);
    return 0xdead0000u;
}
static uint32_t local_alloc(uint32_t size)
{
    mem_init();
    uint32_t o = (local_next + 0xfff) & ~0xfffu;
    if (o + size > FAKE_LOCAL_SIZE) { fprintf(stderr, "i740-capture: local memory exhausted\n"); _exit(6); }
    local_next = o + size;
    return o;
}
static void *agp_alloc(uint32_t size)
{
    mem_init();
    uint32_t o = (agp_next + 0xfff) & ~0xfffu;
    if (o + size > FAKE_AGP_SIZE) { fprintf(stderr, "i740-capture: AGP aperture exhausted\n"); _exit(6); }
    agp_next = o + size;
    return agp_mem + o;
}

/* ------------------------------------------------------------------ */
/* COM plumbing                                                       */
/* ------------------------------------------------------------------ */
static const char *const dd_names[] = {
    "QueryInterface", "AddRef", "Release", "Compact", "CreateClipper", "CreatePalette", "CreateSurface",
    "DuplicateSurface", "EnumDisplayModes", "EnumSurfaces", "FlipToGDISurface", "GetCaps", "GetDisplayMode",
    "GetFourCCCodes", "GetGDISurface", "GetMonitorFrequency", "GetScanLine", "GetVerticalBlankStatus",
    "Initialize", "RestoreDisplayMode", "SetCooperativeLevel", "SetDisplayMode", "WaitForVerticalBlank",
    "GetAvailableVidMem" };
static const char *const dds_names[] = {
    "QueryInterface", "AddRef", "Release", "AddAttachedSurface", "AddOverlayDirtyRect", "Blt", "BltBatch",
    "BltFast", "DeleteAttachedSurface", "EnumAttachedSurfaces", "EnumOverlayZOrders", "Flip",
    "GetAttachedSurface", "GetBltStatus", "GetCaps", "GetClipper", "GetColorKey", "GetDC", "GetFlipStatus",
    "GetOverlayPosition", "GetPalette", "GetPixelFormat", "GetSurfaceDesc", "Initialize", "IsLost", "Lock",
    "ReleaseDC", "Restore", "SetClipper", "SetColorKey", "SetOverlayPosition", "SetPalette", "Unlock",
    "UpdateOverlay", "UpdateOverlayDisplay", "UpdateOverlayZOrder", "GetDDInterface", "PageLock",
    "PageUnlock", "SetSurfaceDesc" };
static const char *const clip_names[] = {
    "QueryInterface", "AddRef", "Release", "GetClipList", "GetHWnd", "Initialize", "IsClipListChanged",
    "SetClipList", "SetHWnd" };

static void fill_vtbl(void **vt, int n, const char *iface, const char *const *names)
{
    for (int i = 0; i < n; i++) {
        if (vt[i]) continue;
        char nm[64];
        snprintf(nm, sizeof nm, "%s(slot %d)", names[i], i);
        vt[i] = pe_make_trap(iface, nm);
    }
}

/* DDSURFACEDESC (DX5, 108 bytes) */
struct ddpixelformat { DWORD size, flags, fourcc, bits, r, g, b, a; };
struct ddsd {
    DWORD size, flags, height, width;
    LONG pitch;
    DWORD backbuffers, zbits_or_refresh, alpha_bits, reserved;
    void *surface;
    DWORD ck[8];
    struct ddpixelformat pf;
    DWORD caps;
};

/* DDK internal records (only the fields Win9x drivers read) */
struct dd_gbl {
    DWORD ref, gflags, rectlist, vidmemheap, lpdd;
    uint32_t fpVidMem;       /* +0x14 */
    LONG lPitch;             /* +0x18 */
    uint16_t wHeight, wWidth;/* +0x1c */
    DWORD usage, reserved1;
    struct ddpixelformat pf; /* +0x28 */
    DWORD driver_reserved[16];
};
struct dd_lcl {
    void *more;              /* +0x00 */
    struct dd_gbl *gbl;      /* +0x04 */
    DWORD hsurf, attach, attach_from, localref, pid, flags; /* +0x08..+0x1c */
    DWORD caps;              /* +0x20 */
    DWORD pad[32];
};
struct surface {
    void **vtbl;             /* DDRAWI_DDRAWSURFACE_INT */
    struct dd_lcl *lcl;
    void *link;
    DWORD intref;
    /* harness */
    struct dd_lcl lcl_s;
    struct dd_gbl gbl_s;
    DWORD caps, width, height, bpp, zbits;
    uint32_t offset;         /* local-memory or AGP offset */
    int agp;
    uint8_t *mem;
    struct surface *attached;
    int locked;
    char role[16];
};

static void *dd_vtbl[24], *dds_vtbl[40], *clip_vtbl[9];
static struct surface *surfaces[64];
static int surface_count;
static struct surface *primary;

struct ddobj { void **vtbl; void *lcl; void *link; DWORD ref; };
static struct ddobj the_dd;
struct clipper { void **vtbl; DWORD ref; };
static struct clipper the_clipper;

#define DDSCAPS_BACKBUFFER 0x4
#define DDSCAPS_COMPLEX 0x8
#define DDSCAPS_FLIP 0x10
#define DDSCAPS_FRONTBUFFER 0x20
#define DDSCAPS_OFFSCREENPLAIN 0x40
#define DDSCAPS_PRIMARYSURFACE 0x200
#define DDSCAPS_SYSTEMMEMORY 0x800
#define DDSCAPS_TEXTURE 0x1000
#define DDSCAPS_3DDEVICE 0x2000
#define DDSCAPS_VIDEOMEMORY 0x4000
#define DDSCAPS_ZBUFFER 0x20000
#define DDSCAPS_MIPMAP 0x400000
#define DDSCAPS_LOCALVIDMEM 0x10000000
#define DDSCAPS_NONLOCALVIDMEM 0x20000000

#define DDSD_CAPS 1
#define DDSD_HEIGHT 2
#define DDSD_WIDTH 4
#define DDSD_PITCH 8
#define DDSD_BACKBUFFERCOUNT 0x20
#define DDSD_ZBUFFERBITDEPTH 0x40
#define DDSD_LPSURFACE 0x800
#define DDSD_PIXELFORMAT 0x1000

static struct surface *new_surface(DWORD caps, DWORD w, DWORD h, DWORD bpp, const char *role, const struct ddpixelformat *pf)
{
    struct surface *s = calloc(1, sizeof *s);
    s->vtbl = dds_vtbl;
    s->lcl = &s->lcl_s;
    s->lcl_s.gbl = &s->gbl_s;
    s->lcl_s.caps = caps;
    s->lcl_s.pid = 0xFFF71234u;
    s->intref = 1;
    s->caps = caps; s->width = w; s->height = h; s->bpp = bpp;
    DWORD pitch = ((w * (bpp / 8)) + 7) & ~7u;
    DWORD size = pitch * h;
    if (caps & DDSCAPS_NONLOCALVIDMEM) {
        s->agp = 1;
        s->mem = agp_alloc(size);
        s->offset = fake_agp_phys(s->mem);
    } else {
        s->offset = local_alloc(size);
        s->mem = fake_local_mem() + s->offset;
    }
    s->gbl_s.ref = 1;
    s->gbl_s.fpVidMem = (uint32_t)(uintptr_t)s->mem;
    s->gbl_s.lPitch = (LONG)pitch;
    s->gbl_s.wHeight = (uint16_t)h; s->gbl_s.wWidth = (uint16_t)w;
    if (pf) s->gbl_s.pf = *pf;
    else {
        s->gbl_s.pf.size = 32; s->gbl_s.pf.flags = 0x40; s->gbl_s.pf.bits = bpp;
        s->gbl_s.pf.r = 0xf800; s->gbl_s.pf.g = 0x07e0; s->gbl_s.pf.b = 0x001f;
    }
    snprintf(s->role, sizeof s->role, "%s", role);
    if (surface_count < 64) surfaces[surface_count++] = s;
    char note[160];
    snprintf(note, sizeof note, "surface %s caps=%08x %ux%u bpp=%u pitch=%u %s offset=%08x linear=%08x", role, caps, w, h, bpp, pitch,
             s->agp ? "agp" : "local", s->offset, s->gbl_s.fpVidMem);
    capture_note("ddraw", note);
    return s;
}

static void fill_desc(struct surface *s, struct ddsd *d)
{
    DWORD sz = d->size ? d->size : 108;
    memset(d, 0, sz);
    d->size = sz;
    d->flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT;
    d->width = s->width; d->height = s->height; d->pitch = s->gbl_s.lPitch;
    d->pf = s->gbl_s.pf;
    d->caps = s->caps;
    if (s->caps & DDSCAPS_ZBUFFER) { d->flags |= DDSD_ZBUFFERBITDEPTH; d->zbits_or_refresh = s->zbits ? s->zbits : 16; }
}

/* IUnknown */
static HRESULT W32 com_QueryInterface(void *self, const void *iid, void **out)
{
    (void)iid;
    *out = self;
    return 0;
}
static DWORD W32 com_AddRef(void *self) { (void)self; return 2; }
static DWORD W32 com_Release(void *self) { (void)self; return 1; }

/* IDirectDraw2 */
static HRESULT W32 dd_SetCooperativeLevel(void *self, void *hwnd, DWORD f)
{ (void)self; char n[64]; snprintf(n, sizeof n, "SetCooperativeLevel(%p,%#x)", hwnd, f); capture_note("ddraw", n); return 0; }
static HRESULT W32 dd_SetDisplayMode(void *self, DWORD w, DWORD h, DWORD bpp, DWORD r, DWORD f)
{ (void)self; char n[96]; snprintf(n, sizeof n, "SetDisplayMode(%u,%u,%u,%u,%#x)", w, h, bpp, r, f); capture_note("ddraw", n); return 0; }
static HRESULT W32 dd_GetAvailableVidMem(void *self, DWORD *caps, DWORD *total, DWORD *freem)
{
    (void)self;
    DWORD c = caps ? caps[0] : 0;
    DWORD t = (c & DDSCAPS_NONLOCALVIDMEM) ? FAKE_AGP_SIZE : FAKE_LOCAL_SIZE;
    DWORD f = (c & DDSCAPS_NONLOCALVIDMEM) ? FAKE_AGP_SIZE - agp_next : FAKE_LOCAL_SIZE - local_next;
    if (total) *total = t;
    if (freem) *freem = f;
    return 0;
}
static HRESULT W32 dd_GetDisplayMode(void *self, struct ddsd *d)
{
    (void)self;
    DWORD sz = d->size ? d->size : 108;
    memset(d, 0, sz); d->size = sz;
    d->flags = DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT;
    d->width = 640; d->height = 480;
    d->pitch = (LONG)(d->width * 2);
    d->pf.size = 32; d->pf.flags = 0x40; d->pf.bits = 16; d->pf.r = 0xf800; d->pf.g = 0x07e0; d->pf.b = 0x001f;
    return 0;
}
static HRESULT W32 dd_GetCaps(void *self, DWORD *drv, DWORD *hel)
{
    (void)self;
    if (drv) { DWORD n = drv[0]; memset(drv, 0, n); drv[0] = n; drv[1] = 0x00000001 | 0x00000040; drv[2] = 0x1; }
    if (hel) { DWORD n = hel[0]; memset(hel, 0, n); hel[0] = n; }
    return 0;
}
static HRESULT W32 dd_CreateClipper(void *self, DWORD f, void **out, void *outer)
{ (void)self; (void)f; (void)outer; the_clipper.vtbl = clip_vtbl; *out = &the_clipper; return 0; }
static HRESULT W32 dd_CreateSurface(void *self, struct ddsd *d, void **out, void *outer)
{
    (void)self; (void)outer;
    DWORD caps = (d->flags & DDSD_CAPS) ? d->caps : 0;
    DWORD w = (d->flags & DDSD_WIDTH) ? d->width : (caps & DDSCAPS_PRIMARYSURFACE) ? 640u : (DWORD)capture_width();
    DWORD h = (d->flags & DDSD_HEIGHT) ? d->height : (caps & DDSCAPS_PRIMARYSURFACE) ? 480u : (DWORD)capture_height();
    DWORD bpp = 16;
    const struct ddpixelformat *pf = NULL;
    if (d->flags & DDSD_PIXELFORMAT) { pf = &d->pf; if (d->pf.bits) bpp = d->pf.bits; }
    const char *role = "offscreen";
    if (caps & DDSCAPS_PRIMARYSURFACE) role = "primary";
    else if (caps & DDSCAPS_ZBUFFER) role = "zbuffer";
    else if (caps & DDSCAPS_TEXTURE) role = "texture";
    else if (caps & DDSCAPS_3DDEVICE) role = "back";
    if (caps & DDSCAPS_ZBUFFER) { bpp = (d->flags & DDSD_ZBUFFERBITDEPTH) ? d->zbits_or_refresh : 16; if (!bpp) bpp = 16; pf = NULL; }
    if (!(caps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_NONLOCALVIDMEM))) caps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    struct surface *s = new_surface(caps, w, h, bpp, role, pf);
    if (caps & DDSCAPS_ZBUFFER) s->zbits = bpp;
    if (caps & DDSCAPS_PRIMARYSURFACE) {
        primary = s;
        if ((d->flags & DDSD_BACKBUFFERCOUNT) && d->backbuffers) {
            s->attached = new_surface(DDSCAPS_BACKBUFFER | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_3DDEVICE | DDSCAPS_FLIP,
                                      w, h, bpp, "flipback", NULL);
        }
    }
    *out = s;
    return 0;
}

/* IDirectDrawSurface */
static HRESULT W32 dds_Lock(struct surface *s, void *rect, struct ddsd *d, DWORD f, void *ev)
{
    (void)ev;
    char n[128];
    snprintf(n, sizeof n, "Lock %s flags=%#x rect=%s", s->role, f, rect ? "yes" : "all");
    capture_note("ddraw", n);
    fill_desc(s, d);
    d->flags |= DDSD_LPSURFACE;
    d->surface = s->mem;
    s->locked++;
    return 0;
}
static HRESULT W32 dds_Unlock(struct surface *s, void *p) { (void)p; if (s->locked) s->locked--; return 0; }
static HRESULT W32 dds_GetSurfaceDesc(struct surface *s, struct ddsd *d) { fill_desc(s, d); return 0; }
static HRESULT W32 dds_GetCaps(struct surface *s, DWORD *caps) { *caps = s->caps; return 0; }
static HRESULT W32 dds_IsLost(struct surface *s) { (void)s; return 0; }
static HRESULT W32 dds_Restore(struct surface *s) { (void)s; return 0; }
static HRESULT W32 dds_GetPixelFormat(struct surface *s, struct ddpixelformat *pf) { *pf = s->gbl_s.pf; return 0; }
static HRESULT W32 dds_SetClipper(struct surface *s, void *c) { (void)s; (void)c; return 0; }
static HRESULT W32 dds_GetClipper(struct surface *s, void **c) { (void)s; *c = &the_clipper; return 0; }
static HRESULT W32 dds_AddAttachedSurface(struct surface *s, struct surface *a) { s->attached = a; return 0; }
static HRESULT W32 dds_DeleteAttachedSurface(struct surface *s, DWORD f, struct surface *a) { (void)f; if (s->attached == a) s->attached = NULL; return 0; }
static HRESULT W32 dds_GetAttachedSurface(struct surface *s, DWORD *caps, struct surface **out)
{
    (void)caps;
    if (!s->attached) return (HRESULT)0x887600ff;
    *out = s->attached;
    return 0;
}
static HRESULT W32 dds_Blt(struct surface *d, LONG *dr, struct surface *src, LONG *sr, DWORD f, void *fx)
{
    (void)fx;
    char n[160];
    snprintf(n, sizeof n, "Blt dst=%s src=%s flags=%#x dr=%d,%d,%d,%d", d->role, src ? src->role : "-", f,
             dr ? dr[0] : -1, dr ? dr[1] : -1, dr ? dr[2] : -1, dr ? dr[3] : -1);
    capture_note("ddraw", n);
    return 0;
}
static HRESULT W32 dds_Flip(struct surface *s, struct surface *o, DWORD f)
{ (void)o; char n[64]; snprintf(n, sizeof n, "Flip %s flags=%#x", s->role, f); capture_note("ddraw", n); return 0; }
static HRESULT W32 dds_GetFlipStatus(struct surface *s, DWORD f) { (void)s; (void)f; return 0; }
static HRESULT W32 dds_GetBltStatus(struct surface *s, DWORD f) { (void)s; (void)f; return 0; }
static HRESULT W32 dds_GetDDInterface(struct surface *s, void **out) { (void)s; *out = &the_dd; return 0; }

/* IDirectDrawClipper */
static HRESULT W32 clip_SetHWnd(void *c, DWORD f, void *h) { (void)c; (void)f; (void)h; return 0; }
static HRESULT W32 clip_IsClipListChanged(void *c, BOOL *ch) { (void)c; *ch = 0; return 0; }
static HRESULT W32 clip_GetClipList(void *c, LONG *rect, uint8_t *rgn, DWORD *size)
{
    (void)c; (void)rect;
    capture_note("ddraw", "Clipper GetClipList");
    DWORD need = 48;
    if (!rgn) { *size = need; return 0; }
    DWORD hdr[4] = { 32, 1, 1, 16 };
    LONG r[4] = { 0, 0, capture_width(), capture_height() };
    memcpy(rgn, hdr, 16); memcpy(rgn + 16, r, 16); memcpy(rgn + 32, r, 16);
    *size = need;
    return 0;
}

static HRESULT W32 DirectDrawCreate(void *guid, void **out, void *outer)
{
    (void)guid; (void)outer;
    capture_note("ddraw", "DirectDrawCreate");
    the_dd.vtbl = dd_vtbl;
    the_dd.ref = 1;
    *out = &the_dd;
    return 0;
}

static int vt_ready;
static void vt_init(void)
{
    if (vt_ready) return;
    vt_ready = 1;
    dd_vtbl[0] = (void *)com_QueryInterface; dd_vtbl[1] = (void *)com_AddRef; dd_vtbl[2] = (void *)com_Release;
    dd_vtbl[4] = (void *)dd_CreateClipper; dd_vtbl[6] = (void *)dd_CreateSurface; dd_vtbl[11] = (void *)dd_GetCaps;
    dd_vtbl[12] = (void *)dd_GetDisplayMode; dd_vtbl[20] = (void *)dd_SetCooperativeLevel; dd_vtbl[21] = (void *)dd_SetDisplayMode; dd_vtbl[23] = (void *)dd_GetAvailableVidMem;
    fill_vtbl(dd_vtbl, 24, "IDirectDraw2", dd_names);
    dds_vtbl[0] = (void *)com_QueryInterface; dds_vtbl[1] = (void *)com_AddRef; dds_vtbl[2] = (void *)com_Release;
    dds_vtbl[3] = (void *)dds_AddAttachedSurface; dds_vtbl[5] = (void *)dds_Blt; dds_vtbl[8] = (void *)dds_DeleteAttachedSurface;
    dds_vtbl[11] = (void *)dds_Flip; dds_vtbl[12] = (void *)dds_GetAttachedSurface; dds_vtbl[13] = (void *)dds_GetBltStatus;
    dds_vtbl[14] = (void *)dds_GetCaps; dds_vtbl[15] = (void *)dds_GetClipper; dds_vtbl[18] = (void *)dds_GetFlipStatus;
    dds_vtbl[21] = (void *)dds_GetPixelFormat; dds_vtbl[22] = (void *)dds_GetSurfaceDesc; dds_vtbl[24] = (void *)dds_IsLost;
    dds_vtbl[25] = (void *)dds_Lock; dds_vtbl[27] = (void *)dds_Restore; dds_vtbl[28] = (void *)dds_SetClipper;
    dds_vtbl[32] = (void *)dds_Unlock; dds_vtbl[36] = (void *)dds_GetDDInterface;
    fill_vtbl(dds_vtbl, 40, "IDirectDrawSurface3", dds_names);
    clip_vtbl[0] = (void *)com_QueryInterface; clip_vtbl[1] = (void *)com_AddRef; clip_vtbl[2] = (void *)com_Release;
    clip_vtbl[3] = (void *)clip_GetClipList; clip_vtbl[6] = (void *)clip_IsClipListChanged; clip_vtbl[8] = (void *)clip_SetHWnd;
    fill_vtbl(clip_vtbl, 9, "IDirectDrawClipper", clip_names);
}

void *ddraw_resolve(const char *dll, const char *name)
{
    if (strcasecmp(dll, "DDRAW.dll") != 0) return NULL;
    vt_init();
    if (strcmp(name, "DirectDrawCreate") == 0) return (void *)DirectDrawCreate;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* GFXDD32 replacement                                                */
/* ------------------------------------------------------------------ */
/* Records of the vendor display driver as its __glDrv* exports use them
 * (static analysis of gfxdd32.dll PV4.0, see the design document):
 *   process record: next, pid, contexts, -, -
 *   context record (20 bytes): next, process, buffer list, buffer count,
 *                   submit fence
 *   buffer record: next, linear address, bus address, fence, flags        */
struct dmabuf { struct dmabuf *next; uint32_t *lin; uint32_t phys; uint32_t fence; uint8_t flags; uint8_t pad[3]; };
struct drvctx { struct drvctx *next; void *proc; struct dmabuf *list; DWORD count; DWORD fence; };

static uint32_t *status_page;   /* hardware-written status (fence at +0x10) */
static uint32_t fence_counter;
static struct dmabuf *free_bufs;
static int dma_calls;

static void status_init(void)
{
    if (status_page) return;
    status_page = calloc(1, 4096);
}

static struct dmabuf *buf_get(void)
{
    struct dmabuf *b = free_bufs;
    if (b) { free_bufs = b->next; b->next = NULL; return b; }
    b = calloc(1, sizeof *b);
    b->lin = agp_alloc(0x2000);
    b->phys = fake_agp_phys(b->lin);
    return b;
}

static uint32_t gfxglDrvOutVal(void) { status_init(); return status_page[4]; }

static int gfxProcessAttach(DWORD pid, DWORD *out)
{
    status_init();
    char n[64]; snprintf(n, sizeof n, "__glDrvProcessAttach pid=%#x", pid); capture_note("gfxdd32", n);
    out[0] = 1;
    /* out[1]: linear address of the start of local video memory; the raster
     * layer subtracts it from DirectDraw fpVidMem to form the offsets it
     * writes into buffer-address fields (verified by capture). */
    out[1] = (uint32_t)(uintptr_t)fake_local_mem();
    return 1;
}
static int gfxProcessDetach(DWORD pid) { (void)pid; capture_note("gfxdd32", "__glDrvProcessDetach"); return 1; }
static struct drvctx *gfxCreateContext(DWORD pid)
{
    (void)pid;
    struct drvctx *c = calloc(1, sizeof *c);
    capture_note("gfxdd32", "__glDrvCreateContext");
    return c;
}
static int gfxDeleteContext(struct drvctx *c) { (void)c; capture_note("gfxdd32", "__glDrvDeleteContext"); return 1; }

/* __glDrvDmaBufs(ctx, flags, bufs[8] out, counts[] in):
 *   flags & 2: submit the buffers held by ctx with the dword counts in
 *              counts[] (zero-terminated);
 *   flags & 8: wait for ctx's last fence; flags & 4: kick the queue;
 *   flags & 1: hand out up to 8 empty buffers into bufs[] (linear addresses).
 * Returns the context's submit fence. */
static DWORD gfxDmaBufs(struct drvctx *c, DWORD flags, uint32_t **bufs, DWORD *counts)
{
    dma_calls++;
    status_init();
    if ((flags & 2) && counts && counts[0] && c->list) {
        fence_counter += 2;
        c->fence = fence_counter;
        struct dmabuf *b = c->list;
        int i = 0;
        while (b && counts[i]) {
            capture_record_buffer(b->phys, b->lin, counts[i]);
            struct dmabuf *n = b->next;
            b->next = free_bufs; free_bufs = b;
            b = n; i++;
        }
        c->list = b;
        if (!b) c->count = 0;
        status_page[4] = fence_counter; /* the chip completes at once */
    }
    if (flags & 1) {
        struct dmabuf **tail = &c->list;
        int have = 0;
        while (*tail) { have++; tail = &(*tail)->next; }
        for (int i = 0; i < 8; i++) {
            if (i >= have) { *tail = buf_get(); tail = &(*tail)->next; }
        }
        struct dmabuf *b = c->list;
        for (int i = 0; i < 8 && b; i++, b = b->next) { bufs[i] = b->lin; }
        c->count = 8;
    }
    return c->fence;
}
/* __glDrvAgpAlloc(ctx, size, &bus_address) -> linear address */
static struct { uint8_t *p; uint32_t size; } agp_blocks[64];
static int agp_block_count;
void ddraw_dump_agp_words(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < agp_block_count; i++) {
        fprintf(f, "block %08x %u\n", fake_agp_phys(agp_blocks[i].p), agp_blocks[i].size);
        for (uint32_t o = 0; o + 1 < agp_blocks[i].size; o += 2) fprintf(f, "%04x%c", agp_blocks[i].p[o] | agp_blocks[i].p[o + 1] << 8, (o / 2) % 32 == 31 ? '\n' : ' ');
    }
    fclose(f);
}
void ddraw_dump_agp_blocks(void)
{
    for (int i = 0; i < agp_block_count; i++) {
        char n[200];
        int k = snprintf(n, sizeof n, "agpblock %08x size=%#x first=", fake_agp_phys(agp_blocks[i].p), agp_blocks[i].size);
        for (int j = 0; j < 16 && k < 190; j++) k += snprintf(n + k, sizeof n - (size_t)k, "%02x", agp_blocks[i].p[j]);
        capture_note("texmem", n);
        /* row probe: the first two bytes at each 16-byte step of the first 512 bytes */
        char m[1200]; int q = snprintf(m, sizeof m, "agprows %08x", fake_agp_phys(agp_blocks[i].p));
        for (uint32_t off = 0; off < 512 && off < agp_blocks[i].size && q < 1180; off += 16) q += snprintf(m + q, sizeof m - (size_t)q, " %x:%02x%02x", off, agp_blocks[i].p[off + 1], agp_blocks[i].p[off]);
        capture_note("texmem", m);
    }
}
static void *gfxAgpAlloc(void *ctx, DWORD size, DWORD *phys_out)
{
    (void)ctx;
    void *p = agp_alloc(size);
    if (agp_block_count < 64) { agp_blocks[agp_block_count].p = p; agp_blocks[agp_block_count].size = size; agp_block_count++; }
    char n[96]; snprintf(n, sizeof n, "__glDrvAgpAlloc size=%#x -> %08x", size, fake_agp_phys(p));
    capture_note("gfxdd32", n);
    if (phys_out) *phys_out = fake_agp_phys(p);
    return p;
}
static int gfxAgpFree(void *p) { (void)p; capture_note("gfxdd32", "__glDrvAgpFree"); return 1; }

int ddraw_dma_calls(void) { return dma_calls; }

void *gfxdd32_resolve(const char *dll, const char *name)
{
    if (strcasecmp(dll, "GFXDD32.dll") != 0) return NULL;
    if (strcmp(name, "__glDrvProcessAttach") == 0) return (void *)gfxProcessAttach;
    if (strcmp(name, "__glDrvProcessDetach") == 0) return (void *)gfxProcessDetach;
    if (strcmp(name, "__glDrvCreateContext") == 0) return (void *)gfxCreateContext;
    if (strcmp(name, "__glDrvDeleteContext") == 0) return (void *)gfxDeleteContext;
    if (strcmp(name, "__glDrvDmaBufs") == 0) return (void *)gfxDmaBufs;
    if (strcmp(name, "glDrvOutVal") == 0) return (void *)gfxglDrvOutVal;
    if (strcmp(name, "__glDrvAgpAlloc") == 0) return (void *)gfxAgpAlloc;
    if (strcmp(name, "__glDrvAgpFree") == 0) return (void *)gfxAgpFree;
    return NULL;
}

void ddraw_reset_log(void) {}
