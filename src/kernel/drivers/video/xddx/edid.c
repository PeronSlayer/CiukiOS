/* Shared native EDID parsing: preserve the pinned X server parser, copy
 * ephemeral DDC input and check the base block before interpreting it.
 * SPDX-License-Identifier: MIT */
#include <math.h>
#define xf86InterpretEDID xddx_interpret_edid_raw
#include "../../../../../third_party/xorg-server-headers/src/interpret_edid.c"
#undef xf86InterpretEDID
xf86MonPtr xf86InterpretEDID(int screen, Uchar *bytes)
{
    static const Uchar header[8] = {0,255,255,255,255,255,255,0};
    if (!bytes) return NULL;
    unsigned sum = 0;
    for (unsigned i=0; i<8; i++) if (bytes[i] != header[i]) return NULL;
    for (unsigned i=0; i<128; i++) sum += bytes[i];
    if ((sum & 255) || bytes[18] != 1) return NULL;
    Uchar *copy = xalloc(128);
    if (!copy) return NULL;
    memcpy(copy, bytes, 128);
    xf86MonPtr monitor = xddx_interpret_edid_raw(screen, copy);
    if (!monitor) xfree(copy);
    return monitor;
}
