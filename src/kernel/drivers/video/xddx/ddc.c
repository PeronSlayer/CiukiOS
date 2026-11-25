/* Shared upstream DDC transfers; all bus I/O goes through the driver hooks.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86DDC.h"
#include <string.h>
/* The native service has no SIGIO handler or asynchronous X clients. */
static int xf86BlockSIGIO(void) { return 0; }
static void xf86UnblockSIGIO(int previous) { (void)previous; }
/* DDC2 base blocks must carry the EDID header; a checksum alone also
 * accepts corrupt input. Extension blocks intentionally have other headers. */
static Bool xddx_edid_header(const unsigned char *block)
{
    static const unsigned char header[8] = {0,255,255,255,255,255,255,0};
    return !memcmp(block, header, sizeof(header));
}
#include "gen/ddc.c.inc"
