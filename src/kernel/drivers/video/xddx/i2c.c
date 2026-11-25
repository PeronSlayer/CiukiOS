/* The shared X server I2C module: the 1.7.7 xf86i2c.c protocol, compiled once
 * per port from its native view (generate.py N2: the default bit delay uses
 * the platform delay service instead of a time-of-day spin), behind the
 * family capability hook and with bus unregistration at owner release.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <sys/time.h>
static int i2c_strcmp(const char *a,const char *b)
{ while(*a && *a==*b){a++;b++;} return (unsigned char)*a-(unsigned char)*b; }
#define strcmp i2c_strcmp
#define xf86I2CBusInit xddx_i2c_bus_init
#include "../../../../../third_party/xorg-server-headers/ciuki/gen/xf86i2c.c"
void xddx_i2c_forget(int screen)
{
    I2CBusPtr b=I2CBusList, next;
    while(b){next=b->NextBus; if(screen<0 || b->scrnIndex==screen) xf86DestroyI2CBusRec(b,TRUE,TRUE); b=next;}
}

#undef xf86I2CBusInit
__attribute__((weak)) bool xddx_driver_i2c(void) { return false; }
Bool xf86I2CBusInit(I2CBusPtr bus) { return xddx_driver_i2c() ? xddx_i2c_bus_init(bus) : FALSE; }
