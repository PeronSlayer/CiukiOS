/* Opt-in EDID entry for a driver that hands xf86InterpretEDID an ephemeral
 * buffer (xf86-video-sis SiSDoPrivateDDC passes a stack array, which the
 * pristine parser would retain as rawData). The shared layer compiles the
 * pinned X server 1.7.7 interpret_edid.c once and unchanged (build.py SHARED);
 * this helper only checks the base block and gives that parser an owned copy.
 * A driver selects it in its own config.h with
 *     #define xf86InterpretEDID xddx_interpret_edid_copy
 * every other caller keeps the upstream entry point and its ownership rules.
 * SPDX-License-Identifier: MIT */
#ifdef HAVE_XORG_CONFIG_H
#include <xorg-config.h>
#endif
#include "misc.h"
#include "xf86.h"
#include "xf86DDC.h"
#include <string.h>
#include "xddx_edid.h"
#undef xf86InterpretEDID
xf86MonPtr xddx_interpret_edid_copy(int screen, Uchar *bytes);
xf86MonPtr xddx_interpret_edid_copy(int screen, Uchar *bytes)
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
    xf86MonPtr monitor = xf86InterpretEDID(screen, copy);
    if (!monitor) xfree(copy);
    return monitor;
}

/* Borrowed EDID buffers from legacy/ATOM firmware callers become owned
 * snapshots. The pristine parser's rawData ownership stays unchanged. */
xf86MonPtr xddx_edid_copy(int index, const unsigned char *raw, unsigned bytes)
{
    if (!raw || bytes < 128 || bytes > 32768) return NULL;
    Uchar *copy = xalloc(bytes);
    if (!copy) return NULL;
    memcpy(copy, raw, bytes);
    xf86MonPtr mon = xf86InterpretEDID(index, copy);
    if (!mon) xfree(copy);
    return mon;
}
xf86MonPtr xddx_edid_clone(xf86MonPtr original)
{
    if (!original || !original->rawData) return NULL;
    unsigned bytes = 128;
    if (original->flags & EDID_COMPLETE_RAWDATA) {
        if (original->no_sections < 0 || original->no_sections > 255) return NULL;
        bytes *= 1 + (unsigned)original->no_sections;
    }
    xf86MonPtr copy = xalloc(sizeof(*copy));
    if (!copy) return NULL;
    *copy = *original;
    copy->rawData = xalloc(bytes);
    if (!copy->rawData) { xfree(copy); return NULL; }
    memcpy(copy->rawData, original->rawData, bytes);
    return copy;
}
