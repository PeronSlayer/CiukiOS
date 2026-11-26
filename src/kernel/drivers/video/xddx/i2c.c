/* Native X server I2C service. SPDX-License-Identifier: MIT
 * The complete pinned protocol implementation lives in the generated view;
 * pin access remains in each upstream DDX's callbacks. */
#include "xddx.h"
#include "xf86i2c.h"
#include <string.h>

/* Like the module-presence hook, a port opts in through its descriptor's
 * hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5). Existing ports
 * have not qualified the probes a successful registration enables (e.g.
 * Mach64 TV add-ons). New ports explicitly enable it. */
__attribute__((weak)) bool xddx_driver_i2c(void)
{ bool (*h)(void) = XDDX_HOOK(driver_i2c); return h ? h() : false; }

#include "gen/xf86i2c.c.inc"

/* An X server process would discard this registry on exit. Here screen
 * arenas can be evicted independently. Unlink before freeing their blocks,
 * without freeing static records a DDX may have registered. Negative index
 * means every bus (including server-wide buses with scrnIndex == -1). */
void xddx_i2c_forget(int index)
{
    for (I2CBusPtr b = I2CBusList, next; b; b = next) {
        next = b->NextBus;
        if (index < 0 || b->scrnIndex == index || xddx_allocation_owned_by(b, (unsigned long)index + 1))
            xf86DestroyI2CBusRec(b, FALSE, TRUE);
        else for (I2CDevPtr d = b->FirstDev, next_dev; d; d = next_dev) {
            next_dev = d->NextDev;
            if (xddx_allocation_owned_by(d, (unsigned long)index + 1))
                xf86DestroyI2CDevRec(d, FALSE);
        }
    }
}
