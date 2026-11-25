/* Shared upstream I2C bus services. See the single server PATCHES.md.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86i2c.h"
#include <string.h>
/* Existing ports were qualified with I2C refused. A port opts in only
 * after its real bus hooks and failure traces have their own model gate. */
__attribute__((weak)) bool xddx_driver_i2c(void) { return false; }
#include "gen/xf86i2c.c.inc"

/* The X server normally unregisters buses when its process/screen exits.
 * Our port process persists; unlink before the allocator frees an owner. */
void xddx_i2c_clear(int screen)
{
    I2CBusPtr bus = I2CBusList, next;
    while (bus) {
        next = bus->NextBus;
        if (screen < 0 || bus->scrnIndex == screen)
            xf86DestroyI2CBusRec(bus, FALSE, TRUE);
        bus = next;
    }
}
