/* Native server registrations needed by MGA. No chip programming.
 * Entity privates, xf86GetDevFromEntity and the DDC/I2C modules are the shared
 * xserver.c/ddc.c/i2c.c ones (fx-xddxinteg).
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86i2c.h"
#include "xf86DDC.h"
#include "fbdevhw.h"
#include "mizerarc.h"
/* xf86ScreenKey and dixLookupPrivate: shared xserver.c / native_privates.c. */
Bool xf86IsPrimInitDone(int index)
{ return xddx_current && index>=0 && index<(int)XDDX_MAX_SCREENS && (xddx_current->primary_init_done & (1u<<index)); }
void xf86SetPrimInitDone(int index)
{ if(xddx_current && index>=0 && index<(int)XDDX_MAX_SCREENS)xddx_current->primary_init_done|=1u<<index; }
void xf86ClearPrimInitDone(int index)
{ if(xddx_current && index>=0 && index<(int)XDDX_MAX_SCREENS)xddx_current->primary_init_done&=~(1u<<index); }
void xf86SetLastScrnFlag(int index,int entity) { (void)index; (void)entity; }
pointer xf86ReplaceBoolOption(pointer options,const char *name,const Bool value)
{ (void)name; (void)value; return options; }
void XAAMoveDWORDS(CARD32 *dst,const CARD32 *src,int count)
{ for(int i=0;i<count;i++)MMIO_OUT32(dst,(unsigned)i*4,src[i]); }
static XAACacheInfoPtr no_cache(ScrnInfoPtr s,PixmapPtr p) { (void)s;(void)p;return NULL; }
XAACachePlanarMonoStippleProc XAAGetCachePlanarMonoStipple(void) { return no_cache; }
/* X protocol GC dispatch is absent in the native server. These registrations
 * cannot be called through xddx_port; unsupported native requests punt before
 * submission. Catch a server integration error instead of fabricating pixels. */
static void absent_gc(void) { if(xddx_current && !xddx_current->fault) xddx_current->fault="x_gc_dispatch_absent"; }
/* miPolyArc, miZeroPolyArc, miPolyPoint, XAAGetFallbackOps: shared xserver.c. */
Bool miZeroArcSetup(xArc *arc,miZeroArcRec *info,Bool ok360)
{ (void)arc;(void)ok360; unsigned char *p=(unsigned char *)info;
  for(size_t i=0;i<sizeof(*info);i++) p[i]=0; absent_gc(); return FALSE; }
/* RECT_IN_REGION: the pinned miRectIn (native_regions.c, fx-ddxintel). */
/* fbdevhw: the shared refusal set in xddx/crtc.c (fx-xddxinteg). */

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


/* X server xaa/bitrev.c bitmap order lookup. */
const unsigned char byte_reversed[256] = {
0,128,64,192,32,160,96,224,16,144,80,208,48,176,112,240,8,136,72,200,40,168,104,232,24,152,88,216,56,184,120,248,4,132,68,196,36,164,100,228,20,148,84,212,52,180,116,244,12,140,76,204,44,172,108,236,28,156,92,220,60,188,124,252,2,130,66,194,34,162,98,226,18,146,82,210,50,178,114,242,10,138,74,202,42,170,106,234,26,154,90,218,58,186,122,250,6,134,70,198,38,166,102,230,22,150,86,214,54,182,118,246,14,142,78,206,46,174,110,238,30,158,94,222,62,190,126,254,1,129,65,193,33,161,97,225,17,145,81,209,49,177,113,241,9,137,73,201,41,169,105,233,25,153,89,217,57,185,121,249,5,133,69,197,37,165,101,229,21,149,85,213,53,181,117,245,13,141,77,205,45,173,109,237,29,157,93,221,61,189,125,253,3,131,67,195,35,163,99,227,19,147,83,211,51,179,115,243,11,139,75,203,43,171,107,235,27,155,91,219,59,187,123,251,7,135,71,199,39,167,103,231,23,151,87,215,55,183,119,247,15,143,79,207,47,175,111,239,31,159,95,223,63,191,127,255
};
