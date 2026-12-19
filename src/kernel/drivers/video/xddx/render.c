/* The Render picture layer of the shared server: xorg-server 1.7.7
 * render/picture.c, render/filter.c and render/mipict.c (generated views of
 * whole upstream functions, the gen/ .c.inc files; listed patches K1-K5), fb/fbpict.c
 * fbComposite (its pixman half is render_pixman.c), and exa/exa_render.c
 * exaComposite's driver dispatch. fx-r300 continuation 20,
 * docs/design/f7-family-radeon-r300.md 21.31.
 *
 * A port opts in with struct xddx_hooks driver_render (xddx_driver_render);
 * without it fbPictureInit stays the registration it was and
 * GetPictureScreen answers NULL, so the existing ports' Composite wrappers
 * keep their reviewed behaviour. There is no X client: pictures are
 * created by the server's own users (xf86Rotate.c, the native composite
 * service) on pixmaps; no protocol resource database, no windows (K1).
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_protocol.h"
#include "xddx_objects.h"
#include "exa.h"
#include "xddx_render_pixman.h"
#include "xddx_regions.h"
#include <string.h>

/* ---- the vocabulary the views use (pinned headers, cited) ---- */
/* X11/keysymdef.h, ISO Latin-1 (dixutils.c ISOLatin1ToLower). */
#define XK_A 0x041
#define XK_Z 0x05a
#define XK_a 0x061
#define XK_Agrave 0x0c0
#define XK_Odiaeresis 0x0d6
#define XK_Ooblique 0x0d8
#define XK_Thorn 0x0de
#define XK_agrave 0x0e0
#define XK_oslash 0x0f8
/* X11/extensions/render.h: picture attributes, filters, poly modes. */
#define CPRepeat (1 << 0)
#define CPAlphaMap (1 << 1)
#define CPAlphaXOrigin (1 << 2)
#define CPAlphaYOrigin (1 << 3)
#define CPClipXOrigin (1 << 4)
#define CPClipYOrigin (1 << 5)
#define CPClipMask (1 << 6)
#define CPGraphicsExposure (1 << 7)
#define CPSubwindowMode (1 << 8)
#define CPPolyEdge (1 << 9)
#define CPPolyMode (1 << 10)
#define CPDither (1 << 11)
#define CPComponentAlpha (1 << 12)
#define CPLastBit 12
#define PolyEdgeSharp 0
#define PolyEdgeSmooth 1
#define PolyModePrecise 0
#define PolyModeImprecise 1
#define FilterNearest "nearest"
#define FilterBilinear "bilinear"
#define FilterFast "fast"
#define FilterGood "good"
#define FilterBest "best"
#define FilterConvolution "convolution"
#define PICT_TYPE_OTHER 0
#define PICT_TYPE_COLOR 4
#define PICT_TYPE_GRAY 5
#define PICT_FORMAT_COLOR(f) (PICT_FORMAT_TYPE(f) == PICT_TYPE_ARGB || PICT_FORMAT_TYPE(f) == PICT_TYPE_ABGR || \
                              PICT_FORMAT_TYPE(f) == PICT_TYPE_BGRA)
#define PICT_x4r4g4b4_ PICT_x4r4g4b4
/* include/X.h, include/gc.h, include/pixmapstr.h. */
#ifndef ClipByChildren
#define ClipByChildren 0
#endif
#ifndef IncludeInferiors
#define IncludeInferiors 1
#endif
#ifndef BadPixmap
#define BadPixmap 4
#endif
#ifndef CT_NONE
#define CT_NONE 0
#endif
#ifndef CT_PIXMAP
#define CT_PIXMAP 1
#endif
#ifndef CT_REGION
#define CT_REGION 2
#endif
#define GC_CHANGE_SERIAL_BIT (((unsigned long)1) << 31)
#define DRAWABLE_SERIAL_BITS (~(GC_CHANGE_SERIAL_BIT))
#ifndef NullPixmap
#define NullPixmap ((PixmapPtr)0)
#endif
#ifndef BadName
#define BadName 15
#endif
#ifndef BadDrawable
#define BadDrawable 9
#endif
#ifndef xTrue
#define xTrue 1
#endif
#define DixReadAccess (1 << 0) /* include/xace.h access modes */
typedef XID Picture; /* X11/extensions/render.h */
/* PictSolidFill (picturestr.h 68-72): xddx_render.h. */
#ifndef RT_PIXMAP
#define RT_PIXMAP 0
#endif
#ifndef PictureType
#define PictureType 0
#endif
/* include/misc.h. */
#ifndef lowbit
#define lowbit(x) ((x) & (~(x) + 1))
#endif
typedef CARD32 BITS32;
/* render/picture.h. */
#define xFixedToInt(f) (int)((f) >> 16)
#define xFixedFrac(f) ((f) & 0xffff)
/* Xext/xace.h without XACE (configure: --disable-xace is the default of
 * this server): every hook answers Success. */
#define XaceHook(...) Success
/* picture.c 1062-1064 (outside the selected functions). */
#define NEXT_VAL(_type) (vlist ? (_type) *vlist++ : (_type) ulist++->val)
#define NEXT_PTR(_type) ((_type) ulist++->ptr)
/* mipict.c 267. */
#define BOUND(v) (INT16) ((v) < MINSHORT ? MINSHORT : (v) > MAXSHORT ? MAXSHORT : (v))
/* mi/miregion.c's pixman region16 entry points that mipict.c calls by their
 * pixman names (RegionRec is pixman_region16_t in 1.7.7 regionstr.h); the
 * server implements them once (xddx_regions.h, the pinned algorithm). */
typedef RegionRec pixman_region16_t;
typedef BoxRec pixman_box16_t;
#define pixman_region_init xddx_region16_init
#define pixman_region_fini xddx_region16_fini
#define pixman_region_translate xddx_region16_translate
#define pixman_region_intersect xddx_region16_intersect
#define pixman_region_not_empty xddx_region16_not_empty
static inline int pixman_region_n_rects(pixman_region16_t *r) { return (int)REGION_NUM_RECTS(r); }
static inline pixman_box16_t *pixman_region_rectangles(pixman_region16_t *r, int *n)
{ if (n) *n = (int)REGION_NUM_RECTS(r); return REGION_RECTS(r); }
#define pixman_transform_point(t, v) PictureTransformPoint((t), (v))
/* include/misc.h Ones: the population count. */
static int Ones(unsigned long mask)
{
    int n = 0;
    for (; mask; mask &= mask - 1) n++;
    return n;
}
/* dix/resource.c dixLookupResourceByType: the native server has no client
 * resource database (no X client creates an ID here), so every lookup is
 * the "no such resource" answer upstream gives an unknown ID. */
static int dixLookupResourceByType(pointer *result, XID id, int rtype, ClientPtr client, Mask mode)
{
    (void)id; (void)rtype; (void)client; (void)mode;
    *result = NULL;
    return BadValue;
}
/* dix/dispatch.c serverClient: the server's own requests. */
static ClientRec server_client;
ClientPtr serverClient = &server_client;
/* filter.c 42-43 (outside the selected functions). */
static char **filterNames;
static int nfilterNames;

static void render_composite(CARD8, PicturePtr, PicturePtr, PicturePtr, INT16, INT16, INT16, INT16, INT16, INT16,
                             CARD16, CARD16);

#include "gen/dixutils.c.inc"
#include "gen/filter.c.inc"
#include "gen/picture.c.inc"
#include "gen/mipict.c.inc"
#include "gen/exa_render.c.inc"

/* ---- the screen's Render private (picturestr.h SetPictureScreen) ---- */
static struct xddx_screen *screen_of(ScreenPtr pScreen)
{
    if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= MAXSCREENS) return NULL;
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    return s && &s->screen == pScreen ? s : NULL;
}
PictureScreenPtr xddx_picture_screen(ScreenPtr pScreen)
{
    struct xddx_screen *s = screen_of(pScreen);
    return s ? s->picture : NULL;
}
__attribute__((weak)) bool xddx_driver_render(void)
{ bool (*h)(void) = xddx_current && xddx_current->driver && xddx_current->driver->hooks ?
      xddx_current->driver->hooks->driver_render : NULL;
  return h ? h() : false; }

/* picture.c 145-428 PictureCreateDefaultFormats, for the native screen:
 * the visual is the root TrueColor/DirectColor visual whose channel layout
 * is the screen's weight and offsets (xf86SetWeight; the native VisualRec
 * carries no masks), and the depths are the server's pixmap depths
 * (xddx_bits_per_pixel). The table lives on the heap: upstream's 1024
 * entries on the stack would break the kernel's 4 KiB frame limit. */
/* picture.c Mask(n) as the CARD16 the direct-format fields store (every
 * channel of these formats is at most 8 bits wide). */
#define FORMAT_MASK(n) ((CARD16)((n) >= 16 ? 0xffffu : ((1u << (n)) - 1)))
struct format_init { CARD32 format; CARD8 depth; };
static int add_format(struct format_init *formats, int nformat, CARD32 format, CARD8 depth)
{
    for (int n = 0; n < nformat; n++)
        if (formats[n].format == format && formats[n].depth == depth) return nformat;
    formats[nformat].format = format;
    formats[nformat].depth = depth;
    return nformat + 1;
}
/* The root visual's format code (picture.c 212-262): 0 when the root
 * visual has no direct format. */
static CARD32 root_visual_format(ScreenPtr pScreen)
{
    ScrnInfoPtr scrn = xf86Screens[pScreen->myNum];
    int depth = pScreen->rootDepth, bpp = xddx_bits_per_pixel(depth);
    if (!scrn || !bpp || (scrn->defaultVisual != TrueColor && scrn->defaultVisual != DirectColor)) return 0;
    int r = Ones(scrn->mask.red), g = Ones(scrn->mask.green), b = Ones(scrn->mask.blue);
    int ored = (int)scrn->offset.red, ogreen = (int)scrn->offset.green, oblue = (int)scrn->offset.blue;
    int type = PICT_TYPE_OTHER;
    if (oblue == 0 && ogreen == b && ored == b + g) type = PICT_TYPE_ARGB;
    else if (ored == 0 && ogreen == r && oblue == r + g) type = PICT_TYPE_ABGR;
    else if (ored == ogreen - r && ogreen == oblue - g && oblue == bpp - b) type = PICT_TYPE_BGRA;
    return type == PICT_TYPE_OTHER ? 0 : PICT_FORMAT(bpp, type, 0, r, g, b);
}
/* PictureMatchVisual (picture.c 763-806) for the root visual, the format
 * xf86Rotate.c's compWindowFormat answers for the root window (X1). */
PictFormatPtr xddx_root_picture_format(ScreenPtr pScreen)
{
    CARD32 format = pScreen && xddx_picture_screen(pScreen) ? root_visual_format(pScreen) : 0;
    return format ? PictureMatchFormat(pScreen, pScreen->rootDepth, format) : NULL;
}
static PictFormatPtr default_formats(ScreenPtr pScreen, int *nformatp)
{
    enum { MAX_FORMATS = 40 };
    struct format_init *formats = xcalloc(MAX_FORMATS, sizeof(*formats));
    if (!formats) return NULL;
    int nformats = 0;
    /* formats required by protocol (picture.c 182-209) */
    nformats = add_format(formats, nformats, PICT_a1, 1);
    nformats = add_format(formats, nformats, PICT_FORMAT(8, PICT_TYPE_A, 8, 0, 0, 0), 8);
    nformats = add_format(formats, nformats, PICT_FORMAT(8, PICT_TYPE_A, 4, 0, 0, 0), 4);
    nformats = add_format(formats, nformats, PICT_a8r8g8b8, 32);
    nformats = add_format(formats, nformats, PICT_x8r8g8b8, 32);
    nformats = add_format(formats, nformats, PICT_b8g8r8a8, 32);
    nformats = add_format(formats, nformats, PICT_b8g8r8x8, 32);
    /* the root visual (picture.c 212-262) */
    CARD32 root = root_visual_format(pScreen);
    if (root) nformats = add_format(formats, nformats, root, (CARD8)pScreen->rootDepth);
    /* the supported depths (picture.c 263-330) */
    static const CARD8 depths[] = {1, 4, 8, 15, 16, 24, 32};
    for (unsigned d = 0; d < sizeof(depths); d++) {
        int dd = depths[d];
        switch (xddx_bits_per_pixel(dd)) {
        case 16:
            if (dd >= 12) {
                nformats = add_format(formats, nformats, PICT_x4r4g4b4, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_x4b4g4r4, (CARD8)dd);
            }
            if (dd >= 15) {
                nformats = add_format(formats, nformats, PICT_x1r5g5b5, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_x1b5g5r5, (CARD8)dd);
            }
            if (dd >= 16) {
                nformats = add_format(formats, nformats, PICT_a1r5g5b5, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_a1b5g5r5, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_r5g6b5, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_b5g6r5, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_a4r4g4b4, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_a4b4g4r4, (CARD8)dd);
            }
            break;
        case 32:
            if (dd >= 24) {
                nformats = add_format(formats, nformats, PICT_x8r8g8b8, (CARD8)dd);
                nformats = add_format(formats, nformats, PICT_x8b8g8r8, (CARD8)dd);
            }
            break;
        }
    }
    /* picture.c 340-427 */
    PictFormatPtr pFormats = xcalloc(nformats, sizeof(PictFormatRec));
    if (!pFormats) { xfree(formats); return NULL; }
    for (int f = 0; f < nformats; f++) {
        CARD32 format = formats[f].format;
        pFormats[f].id = (CARD32)(f + 1); /* FakeClientID(0): no client IDs here */
        pFormats[f].depth = formats[f].depth;
        pFormats[f].format = format;
        pFormats[f].type = PictTypeDirect;
        switch (PICT_FORMAT_TYPE(format)) {
        case PICT_TYPE_ARGB:
            pFormats[f].direct.alphaMask = FORMAT_MASK(PICT_FORMAT_A(format));
            if (pFormats[f].direct.alphaMask)
                pFormats[f].direct.alpha = PICT_FORMAT_R(format) + PICT_FORMAT_G(format) + PICT_FORMAT_B(format);
            pFormats[f].direct.redMask = FORMAT_MASK(PICT_FORMAT_R(format));
            pFormats[f].direct.red = PICT_FORMAT_G(format) + PICT_FORMAT_B(format);
            pFormats[f].direct.greenMask = FORMAT_MASK(PICT_FORMAT_G(format));
            pFormats[f].direct.green = PICT_FORMAT_B(format);
            pFormats[f].direct.blueMask = FORMAT_MASK(PICT_FORMAT_B(format));
            pFormats[f].direct.blue = 0;
            break;
        case PICT_TYPE_ABGR:
            pFormats[f].direct.alphaMask = FORMAT_MASK(PICT_FORMAT_A(format));
            if (pFormats[f].direct.alphaMask)
                pFormats[f].direct.alpha = PICT_FORMAT_B(format) + PICT_FORMAT_G(format) + PICT_FORMAT_R(format);
            pFormats[f].direct.blueMask = FORMAT_MASK(PICT_FORMAT_B(format));
            pFormats[f].direct.blue = PICT_FORMAT_G(format) + PICT_FORMAT_R(format);
            pFormats[f].direct.greenMask = FORMAT_MASK(PICT_FORMAT_G(format));
            pFormats[f].direct.green = PICT_FORMAT_R(format);
            pFormats[f].direct.redMask = FORMAT_MASK(PICT_FORMAT_R(format));
            pFormats[f].direct.red = 0;
            break;
        case PICT_TYPE_BGRA:
            pFormats[f].direct.blueMask = FORMAT_MASK(PICT_FORMAT_B(format));
            pFormats[f].direct.blue = PICT_FORMAT_BPP(format) - PICT_FORMAT_B(format);
            pFormats[f].direct.greenMask = FORMAT_MASK(PICT_FORMAT_G(format));
            pFormats[f].direct.green = PICT_FORMAT_BPP(format) - PICT_FORMAT_B(format) - PICT_FORMAT_G(format);
            pFormats[f].direct.redMask = FORMAT_MASK(PICT_FORMAT_R(format));
            pFormats[f].direct.red = PICT_FORMAT_BPP(format) - PICT_FORMAT_B(format) - PICT_FORMAT_G(format) -
                                     PICT_FORMAT_R(format);
            pFormats[f].direct.alphaMask = FORMAT_MASK(PICT_FORMAT_A(format));
            pFormats[f].direct.alpha = 0;
            break;
        case PICT_TYPE_A:
            pFormats[f].direct.alpha = 0;
            pFormats[f].direct.alphaMask = FORMAT_MASK(PICT_FORMAT_A(format));
            break;
        }
    }
    xfree(formats);
    *nformatp = nformats;
    return pFormats;
}

/* picture.c 613-713 PictureInit, then mipict.c 608-643 miPictureInit and
 * fbpict.c 486-501 fbPictureInit. No resource types (no client), no window
 * or colormap wrappers (no windows; TrueColor only); the glyph, trapezoid,
 * triangle and indexed slots stay NULL (no glyph cache or rasteriser is
 * linked: listed in 21.31). */
static Bool picture_init(ScreenPtr pScreen, PictFormatPtr formats, int nformats)
{
    struct xddx_screen *s = screen_of(pScreen);
    if (!s || s->picture) return FALSE;
    if (!formats) {
        formats = default_formats(pScreen, &nformats);
        if (!formats) return FALSE;
    }
    for (int n = 0; n < nformats; n++) {
        CARD32 type;
        if (formats[n].type == PictTypeIndexed) { xfree(formats); return FALSE; } /* no indexed visual */
        if ((formats[n].direct.redMask | formats[n].direct.blueMask | formats[n].direct.greenMask) == 0)
            type = PICT_TYPE_A;
        else if (formats[n].direct.red > formats[n].direct.blue)
            type = PICT_TYPE_ARGB;
        else if (formats[n].direct.red == 0)
            type = PICT_TYPE_ABGR;
        else
            type = PICT_TYPE_BGRA;
        CARD32 a = Ones(formats[n].direct.alphaMask), r = Ones(formats[n].direct.redMask);
        CARD32 g = Ones(formats[n].direct.greenMask), b = Ones(formats[n].direct.blueMask);
        formats[n].format = PICT_FORMAT(0, type, a, r, g, b);
    }
    PictureScreenPtr ps = xcalloc(1, sizeof(PictureScreenRec));
    if (!ps) { xfree(formats); return FALSE; }
    s->picture = ps;
    ps->formats = formats;
    ps->fallback = formats;
    ps->nformats = nformats;
    ps->subpixel = pScreen->subpixel_order; /* PictureSetSubpixelOrder's record (crtc.c) */
    if (!PictureSetDefaultFilters(pScreen)) {
        PictureResetFilters(pScreen);
        s->picture = NULL;
        xfree(formats);
        xfree(ps);
        return FALSE;
    }
    /* miPictureInit */
    ps->CreatePicture = miCreatePicture;
    ps->DestroyPicture = miDestroyPicture;
    ps->ChangePictureClip = miChangePictureClip;
    ps->DestroyPictureClip = miDestroyPictureClip;
    ps->ChangePicture = miChangePicture;
    ps->ValidatePicture = miValidatePicture;
    ps->ChangePictureTransform = miChangePictureTransform;
    ps->ChangePictureFilter = miChangePictureFilter;
    /* fbPictureInit */
    ps->Composite = render_composite;
    return TRUE;
}
Bool fbPictureInit(ScreenPtr pScreen, PictFormatPtr formats, int nformats)
{
    /* Without the port's opt-in this stays the registration it was. */
    if (!xddx_driver_render()) return TRUE;
    return picture_init(pScreen, formats, nformats);
}
/* PictureCloseScreen (picture.c 79-97): filters and formats go with the
 * screen. Called by the screen's teardown (objects.c). */
void xddx_render_screen_fini(ScreenPtr pScreen)
{
    struct xddx_screen *s = screen_of(pScreen);
    PictureScreenPtr ps = s ? s->picture : NULL;
    if (!ps) return;
    PictureResetFilters(pScreen);
    xfree(ps->formats);
    s->picture = NULL;
    xfree(ps);
}
/* xddx_free_all releases the heap wholesale: the filter names (filter.c's
 * process globals) go with it. */
void xddx_render_release(void)
{
    filterNames = NULL;
    nfilterNames = 0;
}

/* ---- fbComposite, the X half (fbpict.c 146-185, 236-363) ---- */
static void describe_bits(PicturePtr pict, Bool has_clip, struct xddx_render_image *out,
                          struct xddx_render_box *boxes)
{
    PixmapPtr pixmap = (PixmapPtr)pict->pDrawable; /* fbGetDrawablePixmap: pixmaps only (K1) */
    out->kind = XDDX_RENDER_BITS;
    out->format = pict->format;
    out->width = pixmap->drawable.width;
    out->height = pixmap->drawable.height;
    out->bits = pixmap->devPrivate.ptr;
    out->stride = pixmap->devKind;
    if (has_clip) {
        out->has_clip = 1;
        out->has_client_clip = pict->clientClipType != CT_NONE;
        out->clip = boxes;
    }
    out->xoff = pict->pDrawable->x;
    out->yoff = pict->pDrawable->y;
}
static Bool describe(PicturePtr pict, Bool has_clip, struct xddx_render_image *out, struct xddx_render_image *alpha,
                     struct xddx_render_box **clip)
{
    memset(out, 0, sizeof(*out));
    if (pict->pDrawable) {
        if (pict->pDrawable->type != DRAWABLE_PIXMAP || !((PixmapPtr)pict->pDrawable)->devPrivate.ptr) return FALSE;
        if (has_clip) {
            /* pixman_image_set_clip_region(image, pict->pCompositeClip) */
            RegionPtr r = pict->pCompositeClip;
            int n = r ? (int)REGION_NUM_RECTS(r) : 0;
            *clip = n ? xalloc((unsigned long)n * sizeof(**clip)) : NULL;
            if (n && !*clip) return FALSE;
            BoxPtr b = n ? REGION_RECTS(r) : NULL;
            for (int i = 0; i < n; i++) (*clip)[i] = (struct xddx_render_box){b[i].x1, b[i].y1, b[i].x2, b[i].y2};
            describe_bits(pict, TRUE, out, *clip);
            out->clip_count = n;
        } else
            describe_bits(pict, FALSE, out, NULL);
    } else if (pict->pSourcePict && pict->pSourcePict->type == SourcePictTypeSolidFill) {
        out->kind = XDDX_RENDER_SOLID;
        out->color = pict->pSourcePict->solidFill.color;
    } else
        return FALSE; /* gradients: no creation path is selected (21.31) */
    out->transform = pict->transform ? &pict->transform->matrix[0][0] : NULL;
    out->repeat_type = pict->repeatType;
    out->filter = pict->filter;
    out->filter_params = pict->filter_params;
    out->filter_nparams = pict->filter_nparams;
    out->component_alpha = pict->componentAlpha;
    if (pict->alphaMap) {
        struct xddx_render_box *none = NULL;
        if (!alpha || !describe(pict->alphaMap, FALSE, alpha, NULL, &none)) return FALSE;
        out->alpha_map = alpha;
        out->alpha_x = pict->alphaOrigin.x;
        out->alpha_y = pict->alphaOrigin.y;
    }
    return TRUE;
}
int xddx_pixman_composite(int, const struct xddx_render_image *, const struct xddx_render_image *,
                          const struct xddx_render_image *, int, int, int, int, int, int, int, int)
    __attribute__((weak));
static unsigned long software_composites;
unsigned long xddx_render_software_composites(void) { return software_composites; }
static void fb_composite(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                         INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height)
{
    struct xddx_render_image src, mask, dst, src_alpha, mask_alpha, dst_alpha;
    struct xddx_render_box *clip = NULL, *none = NULL;
    miCompositeSourceValidate(pSrc, xSrc - xDst, ySrc - yDst, width, height);
    if (pMask) miCompositeSourceValidate(pMask, xMask - xDst, yMask - yDst, width, height);
    Bool ok = xddx_pixman_composite && describe(pSrc, FALSE, &src, &src_alpha, &none) &&
              (!pMask || describe(pMask, FALSE, &mask, &mask_alpha, &none)) &&
              describe(pDst, TRUE, &dst, &dst_alpha, &clip);
    if (ok && !xddx_pixman_composite(op, &src, pMask ? &mask : NULL, &dst, xSrc, ySrc, xMask, yMask, xDst, yDst,
                                     width, height))
        software_composites++;
    xfree(clip);
}
/* fb/fbpict.c 146 fbComposite under its upstream name: xf86-video-intel
 * 2.21.15's UXA calls it directly (uxa-unaccel.c uxa_check_composite). */
void fbComposite(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                 INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height)
{
    fb_composite(op, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height);
}
/* fb/fbtrap.c 36-52 fbAddTraps, split like fbComposite: the X half reads the
 * picture (image_from_pict_18 (pPicture, FALSE, ...): describe), the pixman
 * half is render_pixman.c xddx_pixman_add_traps (pixman_add_traps, then
 * free_pixman_pict). Called by UXA's uxa_check_add_traps. */
int xddx_pixman_add_traps(const struct xddx_render_image *, int, int, int, const void *) __attribute__((weak));
void fbAddTraps(PicturePtr pPicture, INT16 x_off, INT16 y_off, int ntrap, xTrap *traps)
{
    struct xddx_render_image image, alpha;
    struct xddx_render_box *none = NULL;
    if (xddx_pixman_add_traps && describe(pPicture, FALSE, &image, &alpha, &none))
        (void)xddx_pixman_add_traps(&image, x_off, y_off, ntrap, traps);
}

/* ---- exaComposite (exa_render.c 887-1083) on the native EXA ---- */
static PixmapPtr exa_pixmap(PicturePtr p) { return p && p->pDrawable ? (PixmapPtr)p->pDrawable : NULL; }
/* ExaPixmapPriv accel_blocked: the native EXA's "the accelerator cannot use
 * this pixmap" (exa.c xddx_exa_pixmap_valid: limits, storage, offscreen). */
static Bool accel_blocked(PixmapPtr p)
{
    if (!p) return FALSE;
    /* A mixed pixmap still in system memory (fx-r300 c21, design 21.33):
     * exa_mixed.c 86-88 sets accel_blocked from exaSetAccelBlock (exa.c
     * 183-204) only, the driver's pitch/width/height limits on the pitch
     * exaSetFbPitch gives (exa.c 206-213, without EXA_OFFSCREEN_ALIGN_POT);
     * the pixmap then migrates (do_migration) and the offscreen check after
     * it decides. */
    struct xddx_screen *s = screen_of(p->drawable.pScreen);
    ExaDriverPtr e = s ? s->exa : NULL;
    if (e && (e->flags & EXA_HANDLES_PIXMAPS) && (e->flags & EXA_MIXED_PIXMAPS) && xddx_exa_managed_pixmap(p) &&
        !exaPixmapIsOffscreen(p)) {
        int bpp = p->drawable.bitsPerPixel;
        if (bpp < 8 || bpp > 32 || !p->drawable.width || !p->drawable.height) return TRUE;
        uint64_t fb_pitch = ((uint64_t)p->drawable.width * (unsigned)bpp + 7) / 8;
        return (e->maxPitchPixels && fb_pitch > (uint64_t)e->maxPitchPixels * (((unsigned)bpp + 7) / 8)) ||
            (e->maxPitchBytes && fb_pitch > (uint64_t)(unsigned)e->maxPitchBytes) ||
            p->drawable.width > e->maxX || p->drawable.height > e->maxY;
    }
    return !xddx_exa_pixmap_valid(p);
}
static unsigned long driver_composites, driver_solids;
unsigned long xddx_render_driver_composites(void) { return driver_composites; }
unsigned long xddx_render_driver_solids(void) { return driver_solids; }
/* exa.c exaGetPixmapFirstPixel for the 1x1 repeat source. */
static Bool first_pixel(PixmapPtr p, CARD32 *pixel)
{
    if (!p || p->drawable.type != DRAWABLE_PIXMAP) return FALSE;
    Bool managed = xddx_exa_managed_pixmap(p);
    if (managed && !xddx_exa_prepare_access(p, EXA_PREPARE_SRC)) return FALSE;
    if (!managed) exaWaitSync(p->drawable.pScreen);
    const void *bits = p->devPrivate.ptr;
    Bool ok = bits != NULL;
    if (ok) {
        switch (p->drawable.bitsPerPixel) {
        case 32: *pixel = *(const CARD32 *)bits; break;
        case 16: *pixel = *(const CARD16 *)bits; break;
        case 8: *pixel = *(const CARD8 *)bits; break;
        default: ok = FALSE;
        }
    }
    if (managed) exaFinishAccess(&p->drawable, EXA_PREPARE_SRC);
    return ok && !xddx_current->fault;
}
/* exaDoMigration(pixmaps, n, TRUE) for the native EXA (fx-r300 c21, design
 * 21.33). 1.7.7 sets do_migration for classic and mixed drivers (exa.c);
 * a driver-pixmap (EXA_HANDLES_PIXMAPS without EXA_MIXED_PIXMAPS) screen
 * keeps every pixmap resident and migrates nothing. Mixed
 * (exa_migration_mixed.c 74-108 exaDoMigration_mixed): when no pixmap is
 * pinned in system memory, each one without a driver pixmap gets one
 * (exaCreateDriverPixmap_mixed) and its system copy is uploaded
 * (exaCopyDirtyToFb); the native exaMoveInPixmap is that step (it keeps the
 * whole system copy authoritative instead of a damage record, and leaves a
 * pixmap under CPU access or exported unmoved). ATI 6.14.6's KMS EXA is
 * mixed (radeon_exa_funcs.c: EXA_HANDLES_PIXMAPS | EXA_MIXED_PIXMAPS), so
 * a pixmap created in system memory reaches R300PrepareComposite only
 * through this step, as with upstream. */
static void do_migration(ExaDriverPtr info, PixmapPtr a, PixmapPtr b, PixmapPtr c)
{
    if (!(info->flags & EXA_HANDLES_PIXMAPS) || !(info->flags & EXA_MIXED_PIXMAPS)) return;
    PixmapPtr all[3] = {a, b, c};
    /* "If anything is pinned in system memory, we won't be able to
     * accelerate": a pixmap under CPU access cannot move (exaMoveInPixmap
     * refuses it); upstream then migrates none. */
    for (int i = 0; i < 3; i++)
        if (all[i] && !exaPixmapIsOffscreen(all[i]) && xddx_exa_access_pinned(all[i])) return;
    for (int i = 0; i < 3; i++)
        if (all[i] && !xddx_current->fault && !exaPixmapIsOffscreen(all[i])) exaMoveInPixmap(all[i]);
}
/* exa_render.c 253-349 exaTryDriverSolidFill, with do_migration (313-321). */
static int try_driver_solid_fill(ExaDriverPtr info, PicturePtr pSrc, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                                 INT16 xDst, INT16 yDst, CARD16 width, CARD16 height)
{
    RegionRec region;
    CARD32 pixel;
    CARD16 red, green, blue, alpha;
    PixmapPtr pDstPix = exa_pixmap(pDst);
    if (accel_blocked(pDstPix)) return -1;
    xDst += pDst->pDrawable->x;
    yDst += pDst->pDrawable->y;
    if (pSrc->pDrawable) {
        xSrc += pSrc->pDrawable->x;
        ySrc += pSrc->pDrawable->y;
    }
    if (!miComputeCompositeRegion(&region, pSrc, NULL, pDst, xSrc, ySrc, 0, 0, xDst, yDst, width, height))
        return 1;
    if (pSrc->pDrawable) {
        if (!first_pixel(exa_pixmap(pSrc), &pixel)) { REGION_UNINIT(pScreen, &region); return -1; }
    } else
        pixel = pSrc->pSourcePict->solidFill.color;
    if (!exaGetRGBAFromPixel(pixel, &red, &green, &blue, &alpha, pSrc->pFormat, pSrc->format) ||
        !exaGetPixelFromRGBA(&pixel, red, green, blue, alpha, pDst->pFormat)) {
        REGION_UNINIT(pScreen, &region);
        return -1;
    }
    do_migration(info, pDstPix, NULL, NULL);
    if (!exaPixmapIsOffscreen(pDstPix)) { REGION_UNINIT(pScreen, &region); return 0; }
    if (!info->PrepareSolid(pDstPix, GXcopy, 0xffffffff, pixel)) { REGION_UNINIT(pScreen, &region); return -1; }
    int nbox = REGION_NUM_RECTS(&region);
    BoxPtr pbox = REGION_RECTS(&region);
    while (nbox--) {
        info->Solid(pDstPix, pbox->x1, pbox->y1, pbox->x2, pbox->y2);
        pbox++;
    }
    info->DoneSolid(pDstPix);
    exaMarkSync(pDst->pDrawable->pScreen);
    driver_solids++;
    REGION_UNINIT(pScreen, &region);
    return 1;
}
/* exa_render.c 636-783 exaTryDriverComposite, with do_migration (717-736). */
static int try_driver_composite(ExaDriverPtr info, CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst,
                                INT16 xSrc, INT16 ySrc, INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst,
                                CARD16 width, CARD16 height)
{
    RegionRec region;
    PixmapPtr pSrcPix = exa_pixmap(pSrc), pMaskPix = exa_pixmap(pMask), pDstPix = exa_pixmap(pDst);
    if (accel_blocked(pDstPix) || accel_blocked(pSrcPix) || accel_blocked(pMaskPix)) return -1;
    xDst += pDst->pDrawable->x;
    yDst += pDst->pDrawable->y;
    if (pMaskPix) {
        xMask += pMask->pDrawable->x;
        yMask += pMask->pDrawable->y;
    }
    if (pSrcPix) {
        xSrc += pSrc->pDrawable->x;
        ySrc += pSrc->pDrawable->y;
    }
    if (info->CheckComposite && !info->CheckComposite(op, pSrc, pMask, pDst)) return -1;
    if (!miComputeCompositeRegion(&region, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height))
        return 1;
    do_migration(info, pDstPix, pSrcPix, pMaskPix);
    /* exaGetOffscreenPixmap: a pixmap drawable at offset 0. */
    if ((pSrcPix && !exaPixmapIsOffscreen(pSrcPix)) || (pMaskPix && !exaPixmapIsOffscreen(pMaskPix)) ||
        !exaPixmapIsOffscreen(pDstPix)) {
        REGION_UNINIT(pScreen, &region);
        return 0;
    }
    if (!info->PrepareComposite(op, pSrc, pMask, pDst, pSrcPix, pMaskPix, pDstPix)) {
        REGION_UNINIT(pScreen, &region);
        return -1;
    }
    int nbox = REGION_NUM_RECTS(&region);
    BoxPtr pbox = REGION_RECTS(&region);
    xMask = xMask - xDst;
    yMask = yMask - yDst;
    xSrc = xSrc - xDst;
    ySrc = ySrc - yDst;
    while (nbox--) {
        info->Composite(pDstPix, pbox->x1 + xSrc, pbox->y1 + ySrc, pbox->x1 + xMask, pbox->y1 + yMask, pbox->x1,
                        pbox->y1, pbox->x2 - pbox->x1, pbox->y2 - pbox->y1);
        pbox++;
    }
    info->DoneComposite(pDstPix);
    exaMarkSync(pDst->pDrawable->pScreen);
    driver_composites++;
    REGION_UNINIT(pScreen, &region);
    return 1;
}
/* exa_unaccel.c ExaCheckComposite: CPU access to every pixmap, then the fb
 * compositor. An access the native EXA refuses draws nothing (bounded
 * failure; upstream would fault the server). */
static Bool cpu_access(PicturePtr p, int index, Bool *taken)
{
    PixmapPtr pix = exa_pixmap(p);
    *taken = FALSE;
    if (!pix) return TRUE;
    if (!xddx_exa_managed_pixmap(pix)) {
        exaWaitSync(pix->drawable.pScreen);
        return pix->devPrivate.ptr != NULL && !xddx_current->fault;
    }
    *taken = xddx_exa_prepare_access(pix, index);
    return *taken;
}
static void check_composite(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                            INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height)
{
    Bool d = FALSE, s = FALSE, m = FALSE;
    if (cpu_access(pDst, EXA_PREPARE_DEST, &d) && cpu_access(pSrc, EXA_PREPARE_SRC, &s) &&
        cpu_access(pMask, EXA_PREPARE_MASK, &m))
        fb_composite(op, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height);
    if (m) exaFinishAccess(pMask->pDrawable, EXA_PREPARE_MASK);
    if (s) exaFinishAccess(pSrc->pDrawable, EXA_PREPARE_SRC);
    if (d) exaFinishAccess(pDst->pDrawable, EXA_PREPARE_DEST);
}
/* The screen's Composite: exaComposite when the EXA driver has Composite
 * hooks (exa.c exaScreenInit wraps ps->Composite), fbComposite otherwise.
 * The copy (exaCopyNtoN), tiled-fill (exaFillRegionTiled) and two-pass
 * component-alpha shortcuts of exaComposite are not taken: each falls
 * through, as upstream does when it fails, to exaTryDriverComposite or the
 * fallback, which draw the same pixels (21.31). */
static void render_composite(CARD8 op, PicturePtr pSrc, PicturePtr pMask, PicturePtr pDst, INT16 xSrc, INT16 ySrc,
                             INT16 xMask, INT16 yMask, INT16 xDst, INT16 yDst, CARD16 width, CARD16 height)
{
    struct xddx_screen *scr = screen_of(pDst->pDrawable->pScreen);
    ExaDriverPtr info = scr && xddx_exa_usable(pDst->pDrawable->pScreen) ? scr->exa : NULL;
    if (!info) { /* no EXA: fbPictureInit's fbComposite */
        fb_composite(op, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height);
        return;
    }
    if (!info->PrepareComposite || !info->Composite || !info->DoneComposite) {
        check_composite(op, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height);
        return;
    }
    int ret = -1;
    Bool saveSrcRepeat = pSrc->repeat, saveMaskRepeat = pMask ? pMask->repeat : 0;
    /* Remove repeat in source if useless */
    if (pSrc->pDrawable && pSrc->repeat && !pSrc->transform && xSrc >= 0 &&
        (xSrc + width) <= pSrc->pDrawable->width && ySrc >= 0 && (ySrc + height) <= pSrc->pDrawable->height)
        pSrc->repeat = 0;
    if (!pMask && !pSrc->alphaMap && !pDst->alphaMap &&
        (op == PictOpSrc || (op == PictOpOver && !PICT_FORMAT_A(pSrc->format)))) {
        if (pSrc->pDrawable ? (pSrc->pDrawable->width == 1 && pSrc->pDrawable->height == 1 && pSrc->repeat)
                            : (pSrc->pSourcePict->type == SourcePictTypeSolidFill)) {
            ret = try_driver_solid_fill(info, pSrc, pDst, xSrc, ySrc, xDst, yDst, width, height);
            if (ret == 1) goto done;
        }
    }
    /* Remove repeat in mask if useless */
    if (pMask && pMask->pDrawable && pMask->repeat && !pMask->transform && xMask >= 0 &&
        (xMask + width) <= pMask->pDrawable->width && yMask >= 0 && (yMask + height) <= pMask->pDrawable->height)
        pMask->repeat = 0;
    if (!pSrc->alphaMap && !pDst->alphaMap && (!pMask || !pMask->alphaMap)) {
        ret = try_driver_composite(info, op, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height);
        if (ret == 1) goto done;
    }
    if (!xddx_current->fault)
        check_composite(op, pSrc, pMask, pDst, xSrc, ySrc, xMask, yMask, xDst, yDst, width, height);
done:
    pSrc->repeat = saveSrcRepeat;
    if (pMask) pMask->repeat = saveMaskRepeat;
}
