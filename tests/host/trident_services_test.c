/* Shared native I2C/EDID service, including bad checksum and device cleanup. SPDX-License-Identifier: MIT */
#include <assert.h>
#include "xddx.h"
#include "trident_ddx_model.h"
#include "xf86DDC.h"
static struct chip chip;
static uint8_t edid[128];
static Bool read_edid(I2CDevPtr dev,I2CByte *write,int nw,I2CByte *read,int nr)
{
    assert(dev->SlaveAddr==0xa0 && nw==1 && *write==0 && nr==128);
    memcpy(read,edid,128); return TRUE;
}
int main(void)
{
    chip_init(&chip,0x9880); struct xddx_services sv=chip_services(&chip);
    struct xddx_pci pci={.vendor=0x1023,.device=0x9880,.bar0=CHIP_BAR0};
    struct xddx *port=NULL; assert(!trident_port_open(&pci,&sv,NULL,0,&port));
    I2CBusPtr bus=xf86CreateI2CBusRec(); assert(bus);
    bus->BusName="test"; bus->I2CWriteRead=read_edid;
    assert(xf86I2CBusInit(bus));
    const uint8_t magic[]={0,255,255,255,255,255,255,0}; memcpy(edid,magic,8);
    edid[8]=0x4c; edid[9]=0x2d; edid[18]=1; edid[19]=3; edid[20]=0x80;
    edid[21]=32; edid[22]=24;
    for(unsigned i=38;i<54;i++)edid[i]=1;
    unsigned sum=0; for(unsigned i=0;i<127;i++)sum+=edid[i]; edid[127]=(uint8_t)-sum;
    xf86MonPtr mon=xf86DoEDID_DDC2(0,bus);
    assert(mon && mon->features.hsize==32 && mon->features.vsize==24 && mon->features.input_type==1);
    assert(!bus->FirstDev);
    edid[127]++; assert(!xf86DoEDID_DDC2(0,bus) && !bus->FirstDev);
    xf86DestroyI2CBusRec(bus,TRUE,TRUE);
    double gamma=0; int bright=0;
    assert(xddx_scan_gamma("1.8 25",&gamma,&bright)==2 && gamma>1.79 && gamma<1.81 && bright==25);
    assert(!xddx_scan_gamma("invalid",&gamma,&bright));
    bus=xf86CreateI2CBusRec(); assert(bus);
    bus->BusName="left to server teardown"; bus->I2CWriteRead=read_edid;
    assert(xf86I2CBusInit(bus));
    trident_port_destroy(port); assert(!chip.live_allocs);
    /* The private upstream list must be empty before a new arena/server lives. */
    port=NULL; assert(!trident_port_open(&pci,&sv,NULL,0,&port));
    bus=xf86CreateI2CBusRec(); assert(bus);
    bus->BusName="left to server teardown"; bus->I2CWriteRead=read_edid;
    assert(xf86I2CBusInit(bus));
    trident_port_destroy(port); assert(!chip.live_allocs); chip_free_all(&chip);
    puts("Trident shared DDC/EDID: valid, corrupt, cleanup PASS");
}
