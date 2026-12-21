/* Shared X server vocabulary: xorg-server 1.7.7 render/glyphstr.h GlyphRec,
 * GlyphListRec and xGlyphInfo (renderproto), the records the Render
 * Glyphs request hands a DDX's acceleration (fx-intelops round 3:
 * xf86-video-intel 2.21.15 uxa-glyphs.c). SPDX-License-Identifier: MIT */
#ifndef XDDX_GLYPHSTR_H
#define XDDX_GLYPHSTR_H
#include "xddx_uxa.h"
typedef struct { CARD16 width, height; INT16 x, y; INT16 xOff, yOff; } xGlyphInfo;
struct _GlyphStub {
    CARD32 refcnt;
    PrivateRec *devPrivates;
    unsigned char sha1[20];
    CARD32 size; /* info + bitmap */
    xGlyphInfo info;
    /* GlyphPicture(): one PicturePtr per screen follows */
};
typedef struct _GlyphStub GlyphRec;
#define GlyphPicture(glyph) ((PicturePtr *)((glyph) + 1))
struct _GlyphListStub {
    INT16 xOff;
    INT16 yOff;
    CARD8 len;
    PictFormatPtr format;
};
typedef struct _GlyphListStub GlyphListRec;
#endif
