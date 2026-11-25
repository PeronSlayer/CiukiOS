/* Native server registrations needed by MGA. No chip programming.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86i2c.h"
#include "xf86DDC.h"
#include "fbdevhw.h"
#include "mizerarc.h"
static int entity_indexes;
static Bool primary_done;
DevPrivateKey xf86ScreenKey;
void *dixLookupPrivate(void *slot, const void *key)
{
    (void)key;
    ScreenPtr s = (ScreenPtr)((unsigned char *)slot - offsetof(ScreenRec,devPrivates));
    return xf86Screens[s->myNum];
}
int xf86AllocateEntityPrivateIndex(void) { return entity_indexes < 16 ? entity_indexes++ : -1; }
DevUnion *xf86GetEntityPrivate(int entity, int index)
{ (void)entity; struct xddx *p=xddx_current;
  return p && p->alloc_owner && index>=0 && index<16 ? &p->screens[p->alloc_owner-1].entity_private[index] : NULL; }
Bool xf86IsEntityShared(int index) { (void)index; return FALSE; }
void xf86SetEntitySharable(int index) { (void)index; }
Bool xf86IsPrimInitDone(int index) { (void)index; return primary_done; }
void xf86SetPrimInitDone(int index) { (void)index; primary_done=TRUE; }
void xf86ClearPrimInitDone(int index) { (void)index; primary_done=FALSE; }
void xf86SetLastScrnFlag(int index,int entity) { (void)index; (void)entity; }
void xf86SetEntityInstanceForScreen(ScrnInfoPtr s,int entity,int instance)
{ (void)entity; if(!s) return;
  if(!s->entityInstanceList) s->entityInstanceList=xddx_calloc(1,sizeof(int));
  if(s->entityInstanceList) s->entityInstanceList[0]=instance; }
GDevPtr xf86GetDevFromEntity(int entity,int instance)
{ (void)entity; (void)instance; struct xddx *p=xddx_current;
  return p ? &p->screens[p->alloc_owner ? p->alloc_owner-1 : 0].device : NULL; }
pointer xf86ReplaceBoolOption(pointer options,const char *name,const Bool value)
{ (void)name; (void)value; return options; }
void XAAMoveDWORDS(CARD32 *dst,const CARD32 *src,int count)
{ volatile CARD32 *d=dst; while(count-->0) *d++=*src++; }
static XAACacheInfoPtr no_cache(ScrnInfoPtr s,PixmapPtr p) { (void)s;(void)p;return NULL; }
XAACachePlanarMonoStippleProc XAAGetCachePlanarMonoStipple(void) { return no_cache; }
/* X protocol GC dispatch is absent in the native server. These registrations
 * cannot be called through xddx_port; unsupported native requests punt before
 * submission. Catch a server integration error instead of fabricating pixels. */
static void absent_gc(void) { if(xddx_current && !xddx_current->fault) xddx_current->fault="x_gc_dispatch_absent"; }
void miPolyArc(DrawablePtr d,GCPtr gc,int n,xArc *a) { (void)d;(void)gc;(void)n;(void)a;absent_gc(); }
void miZeroPolyArc(DrawablePtr d,GCPtr gc,int n,xArc *a) { miPolyArc(d,gc,n,a); }
Bool miZeroArcSetup(xArc *arc,miZeroArcRec *info,Bool ok360)
{ (void)arc;(void)ok360; unsigned char *p=(unsigned char *)info;
  for(size_t i=0;i<sizeof(*info);i++) p[i]=0; absent_gc(); return FALSE; }
static void absent_point(DrawablePtr d,GCPtr gc,int mode,int n,xPoint *a)
{ (void)d;(void)gc;(void)mode;(void)n;(void)a;absent_gc(); }
GCOps *XAAGetFallbackOps(void) { static GCOps ops={miPolyArc,absent_point};return &ops; }
int xddx_rect_in_region(RegionPtr r,BoxPtr b)
{ if(!r||!b) return rgnOUT;
  if(b->x1>=r->extents.x1 && b->y1>=r->extents.y1 && b->x2<=r->extents.x2 && b->y2<=r->extents.y2) return rgnIN;
  return b->x2<=r->extents.x1 || b->y2<=r->extents.y1 || b->x1>=r->extents.x2 || b->y1>=r->extents.y2 ? rgnOUT : rgnPART; }
/* The Linux framebuffer module cannot be loaded in CiukiOS; all entry points
 * are unreachable after xf86LoadSubModule("fbdevhw") refused it. */
Bool fbdevHWInit(ScrnInfoPtr s,struct pci_device *p,char *name) { (void)s;(void)p;(void)name;return FALSE; }
int fbdevHWGetVidmem(ScrnInfoPtr s) { (void)s;return 0; }
void *fbdevHWMapVidmem(ScrnInfoPtr s) { (void)s;return NULL; }
void *fbdevHWMapMMIO(ScrnInfoPtr s) { (void)s;return NULL; }
Bool fbdevHWUnmapVidmem(ScrnInfoPtr s) { (void)s;return TRUE; }
Bool fbdevHWUnmapMMIO(ScrnInfoPtr s) { (void)s;return TRUE; }
Bool fbdevHWModeInit(ScrnInfoPtr s,DisplayModePtr m) { (void)s;(void)m;return FALSE; }
void fbdevHWSave(ScrnInfoPtr s) { (void)s; }
void fbdevHWRestore(ScrnInfoPtr s) { (void)s; }
void fbdevHWUseBuildinMode(ScrnInfoPtr s) { (void)s; }
Bool fbdevHWEnterVT(int index,int flags) { (void)index;(void)flags;return FALSE; }
xf86SwitchModeProc *fbdevHWSwitchModeWeak(void) { return NULL; }
xf86AdjustFrameProc *fbdevHWAdjustFrameWeak(void) { return NULL; }
xf86LeaveVTProc *fbdevHWLeaveVTWeak(void) { return NULL; }
xf86ValidModeProc *fbdevHWValidModeWeak(void) { return NULL; }
xf86LoadPaletteProc *fbdevHWLoadPaletteWeak(void) { return NULL; }

/* The positive decimal frequency grammar used by MGA StrToRanges. Parsing
 * in double avoids printf/scanf or a second C library in the kernel. */
int xddx_scan_float(const char *s,float *out)
{
    double n=0,scale=1; int digits=0;
    while (*s>='0' && *s<='9') { n=n*10+(*s++-'0'); digits++; }
    if (*s=='.') { s++; while(*s>='0' && *s<='9') { scale*=10; n+=(*s++-'0')/scale; digits++; } }
    if (digits) *out=(float)n;
    return digits ? 1 : 0;
}

/* The display manager serializes this native server; there is no SIGIO. */
int xf86BlockSIGIO(void) { return 0; }
void xf86UnblockSIGIO(int blocked) { (void)blocked; }
Bool xf86SetDDCproperties(ScrnInfoPtr s,xf86MonPtr monitor)
{ if(!s || !s->monitor) return FALSE; s->monitor->DDC=monitor; return monitor!=NULL; }

/* X server xaa/bitrev.c bitmap order lookup. */
const unsigned char byte_reversed[256] = {
0,128,64,192,32,160,96,224,16,144,80,208,48,176,112,240,8,136,72,200,40,168,104,232,24,152,88,216,56,184,120,248,4,132,68,196,36,164,100,228,20,148,84,212,52,180,116,244,12,140,76,204,44,172,108,236,28,156,92,220,60,188,124,252,2,130,66,194,34,162,98,226,18,146,82,210,50,178,114,242,10,138,74,202,42,170,106,234,26,154,90,218,58,186,122,250,6,134,70,198,38,166,102,230,22,150,86,214,54,182,118,246,14,142,78,206,46,174,110,238,30,158,94,222,62,190,126,254,1,129,65,193,33,161,97,225,17,145,81,209,49,177,113,241,9,137,73,201,41,169,105,233,25,153,89,217,57,185,121,249,5,133,69,197,37,165,101,229,21,149,85,213,53,181,117,245,13,141,77,205,45,173,109,237,29,157,93,221,61,189,125,253,3,131,67,195,35,163,99,227,19,147,83,211,51,179,115,243,11,139,75,203,43,171,107,235,27,155,91,219,59,187,123,251,7,135,71,199,39,167,103,231,23,151,87,215,55,183,119,247,15,143,79,207,47,175,111,239,31,159,95,223,63,191,127,255
};
