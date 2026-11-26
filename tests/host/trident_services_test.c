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
/* Upstream DDC2Init probes the E-EDID segment/EEPROM/control addresses with
 * xf86I2CProbeAddress, which needs the bus's I2CAddress/I2CStop: only the
 * EDID EEPROM (0xA0) answers on this monitor. */
static Bool address(I2CDevPtr dev,I2CSlaveAddr addr) { (void)dev; return addr==0xa0; }
static void stop(I2CDevPtr dev) { (void)dev; }
static I2CBusPtr edid_bus(const char *name)
{
    I2CBusPtr bus=xf86CreateI2CBusRec(); assert(bus);
    bus->BusName=(char *)name; bus->I2CWriteRead=read_edid; bus->I2CAddress=address; bus->I2CStop=stop;
    return bus;
}
int main(void)
{
    chip_init(&chip,0x9880); struct xddx_services sv=chip_services(&chip);
    struct xddx_pci pci={.vendor=0x1023,.device=0x9880,.bar0=CHIP_BAR0};
    struct xddx *port=NULL; assert(!trident_port_open(&pci,&sv,NULL,0,&port));
    /* The shared DDC module is the pristine 1.7.7 ddc.c: xf86DoEEDID reads the
     * calling screen's options, so DDC2 runs for a registered screen. */
    ScrnInfoRec scrn={.scrnIndex=0}; xf86Screens[0]=&scrn;
    I2CBusPtr bus=edid_bus("test");
    assert(xf86I2CBusInit(bus));
    const uint8_t magic[]={0,255,255,255,255,255,255,0}; memcpy(edid,magic,8);
    edid[8]=0x4c; edid[9]=0x2d; edid[18]=1; edid[19]=3; edid[20]=0x80;
    edid[21]=32; edid[22]=24;
    for(unsigned i=38;i<54;i++)edid[i]=1;
    unsigned sum=0; for(unsigned i=0;i<127;i++)sum+=edid[i]; edid[127]=(uint8_t)-sum;
    xf86MonPtr mon=xf86DoEDID_DDC2(0,bus);
    assert(mon && mon->features.hsize==32 && mon->features.vsize==24 && mon->features.input_type==1);
    /* DDC2MakeDevice keeps the EEPROM device registered for the next read. */
    assert(bus->FirstDev && bus->FirstDev->SlaveAddr==0xa0 && !bus->FirstDev->NextDev);
    edid[127]++; assert(!xf86DoEDID_DDC2(0,bus) && bus->FirstDev && !bus->FirstDev->NextDev);
    xf86DestroyI2CBusRec(bus,TRUE,TRUE);
    xf86Screens[0]=NULL;
    double gamma=0; int bright=0;
    assert(xddx_scan_gamma("1.8 25",&gamma,&bright)==2 && gamma>1.79 && gamma<1.81 && bright==25);
    assert(!xddx_scan_gamma("invalid",&gamma,&bright));
    bus=edid_bus("left to server teardown");
    assert(xf86I2CBusInit(bus));
    trident_port_destroy(port); assert(!chip.live_allocs);
    /* The private upstream list must be empty before a new arena/server lives. */
    port=NULL; assert(!trident_port_open(&pci,&sv,NULL,0,&port));
    bus=edid_bus("left to server teardown");
    assert(xf86I2CBusInit(bus));
    trident_port_destroy(port); assert(!chip.live_allocs); chip_free_all(&chip);
    puts("Trident shared DDC/EDID: valid, corrupt, cleanup PASS");
}
