/* Laguna private records have a separate enum namespace in upstream.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "cir.h"
#define _LG_PRIVATE_
#include "lg.h"
#include "cirrus_port.h"
void ciuki_cirrus_laguna_info(ScrnInfoPtr s, struct cirrus_info *out)
{
    CirPtr c = CIRPTR(s); LgPtr l = LGPTR(c);
    if (!l) return;
    out->pitch_bytes = (unsigned)LgLineData[l->lineDataIndex].pitch;
    out->cursor_offset = l->HWCursorAddr;
    out->cursor_width = out->cursor_height = 64;
}
int ciuki_cirrus_laguna_keep(ScrnInfoPtr s)
{
    CirPtr c = CIRPTR(s); LgPtr l = LGPTR(c);
    vgaHWPtr h = VGAHWPTR(s);
    if (!l || !(h->readSeq(h, 7) & 1)) return -1;
    /* The linear alias must have exactly the pitch selected by LgPreInit.
     * Tiles remain upstream's; the platform never reinterprets a mismatch. */
    unsigned pitch = ((unsigned)h->readCrtc(h, 0x13) |
        (unsigned)(h->readCrtc(h, 0x1b) & 0x10) << 4 |
        (unsigned)(h->readCrtc(h, 0x1d) & 1) << 9) * 8;
    unsigned overflow=h->readCrtc(h,7),ext=h->readCrtc(h,0x1e);
    unsigned width=(((unsigned)h->readCrtc(h,1)+1) | (ext&0x40)<<2)*8;
    unsigned height=((unsigned)h->readCrtc(h,0x12) | (overflow&2)<<7 | (overflow&0x40)<<3 | (ext&4)<<8)+1;
    if(h->readCrtc(h,0x17)&4)height*=2;
    unsigned format=MMIO_IN16(c->IOBase,0xc0)&0x3400;
    unsigned expected=s->bitsPerPixel==8?0:s->bitsPerPixel==16?0x1400:s->bitsPerPixel==24?0x2400:0x3400;
    if (pitch != (unsigned)LgLineData[l->lineDataIndex].pitch ||
        pitch != (unsigned)s->displayWidth * (unsigned)s->bitsPerPixel / 8 ||
        width!=(unsigned)s->currentMode->HDisplay || height!=(unsigned)s->currentMode->VDisplay || format!=expected ||
        !(MMIO_IN32(c->IOBase,0x3fc)&0x10000000) ||
        h->readCrtc(h, 0x0c) || h->readCrtc(h, 0x0d) || (h->readCrtc(h,0x1b)&0x0d) ||
        (h->readCrtc(h,0x1d)&0x18)) return -1;
    s->vtSema = TRUE;
    return 1;
}
