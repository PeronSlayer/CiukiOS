/* SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <sys/time.h>
#define X_GETTIMEOFDAY(tv) gettimeofday(tv,NULL)
static int i2c_strcmp(const char *a,const char *b)
{ while(*a && *a==*b){a++;b++;} return (unsigned char)*a-(unsigned char)*b; }
#define strcmp i2c_strcmp
#define xf86I2CBusInit xddx_i2c_bus_init
#include "../../../../../third_party/xorg-server-headers/src/xf86i2c.c"
void xddx_i2c_forget(int screen)
{
    I2CBusPtr b=I2CBusList, next;
    while(b){next=b->NextBus; if(screen<0 || b->scrnIndex==screen) xf86DestroyI2CBusRec(b,TRUE,TRUE); b=next;}
}

#undef xf86I2CBusInit
__attribute__((weak)) bool xddx_driver_i2c(void) { return false; }
Bool xf86I2CBusInit(I2CBusPtr bus) { return xddx_driver_i2c() ? xddx_i2c_bus_init(bus) : FALSE; }
