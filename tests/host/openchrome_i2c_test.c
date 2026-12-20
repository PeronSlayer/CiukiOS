/* Actual OpenChrome 0.6.0 SR26/SR31/GPIO callbacks on xorg-server 1.7.7.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "via_driver.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include CHROME_I2C_SOURCE

static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static VIARec via;
static unsigned live, allocations, fail_at, reads, writes;
static unsigned fault_read;
static CARD8 seq[256], written[8192], indices[8192];
static int scl=1, sda;
static uint64_t elapsed;
static bool enabled=true, frozen;
bool xddx_driver_i2c(void) { return enabled; }
bool xddx_driver_ddc(void) { return true; }
static void *allocate(void *ctx, size_t n)
{ (void)ctx; if (++allocations==fail_at) return NULL; void *p=calloc(1,n); if(p)live++; return p; }
static void release(void *ctx, void *p, size_t n)
{ (void)ctx; (void)n; assert(live); live--; free(p); }
static void delay(void *ctx, unsigned us) { (void)ctx; elapsed+=us; }
static uint64_t now(void *ctx) { (void)ctx; return frozen?0:elapsed; }
static const struct xddx_services services={.alloc=allocate, .free=release, .delay_us=delay, .now_us=now};
static CARD8 read_seq(vgaHWPtr hwp, CARD8 index)
{
    (void)hwp; reads++;
    assert(index==0x26 || index==0x31 || index==0x2c);
    if (reads==fault_read) port.fault="test_pin_transport_fault";
    return (seq[index]&~0x0c) | (scl?0x08:0) | (sda?0x04:0);
}
static void write_seq(vgaHWPtr hwp, CARD8 index, CARD8 value)
{
    (void)hwp; assert(writes<sizeof(written));
    indices[writes]=index; written[writes++]=value; seq[index]=value;
}
static void cleanup_buses(void)
{
    if (via.pI2CBus1) xf86DestroyI2CBusRec(via.pI2CBus1,TRUE,TRUE);
    if (via.pI2CBus2) xf86DestroyI2CBusRec(via.pI2CBus2,TRUE,TRUE);
    if (via.pI2CBus3) xf86DestroyI2CBusRec(via.pI2CBus3,TRUE,TRUE);
    via.pI2CBus1=via.pI2CBus2=via.pI2CBus3=NULL;
    assert(!xf86I2CFindBus(0,"I2C Bus 1") && !xf86I2CFindBus(0,"I2C Bus 2") &&
           !xf86I2CFindBus(0,"I2C Bus 3"));
}
static I2CDevPtr device(I2CBusPtr b)
{
    I2CDevPtr d=xf86CreateI2CDevRec(); assert(d);
    d->SlaveAddr=0xa0; d->DevName="model EEPROM"; d->pI2CBus=b;
    assert(xf86I2CDevInit(d)); return d;
}
static Bool transaction(I2CDevPtr d, unsigned kind)
{
    I2CByte data[4]={0x10,0x55,0x20,0xaa}, input[2];
    switch(kind) {
    case 0: return xf86I2CWriteRead(d,data,2,input,2);
    case 1: return xf86I2CWriteBytes(d,0x10,data,4);
    default: return xf86I2CWriteVec(d,data,2);
    }
}
static void transaction_faults(I2CDevPtr d)
{
    for(unsigned kind=0;kind<3;kind++) {
        reads=writes=0; assert(transaction(d,kind)); unsigned count=reads;
        /* Any failing pin read, including the final STOP read, must make
         * the whole transaction fail. Synthetic pin bits look successful. */
        for(unsigned cut=1;cut<=count;cut++) {
            reads=writes=0; fault_read=cut;
            assert(!transaction(d,kind) && port.fault);
            port.fault=NULL; fault_read=0;
        }
        /* server.c calls the owner's EnterVT before publishing ACTIVE.
         * Its real pin provider retains lease authority during the call. */
        port.state=XDDX_AWAY; assert(transaction(d,kind));
        unsigned before=reads+writes;
        port.state=XDDX_BORROWED_3D; assert(!transaction(d,kind) && reads+writes==before);
        port.state=XDDX_ACTIVE;
        port.fault_hold="test_prior_fault";
        assert(!transaction(d,kind) && reads+writes==before);
        port.fault_hold=NULL;
    }
}
static void software_bus(I2CBusPtr b, CARD8 index, CARD8 enable)
{
    assert(b && b->I2CPutBits && b->I2CGetBits);
    seq[index]=0x82; reads=writes=0;
    b->I2CPutBits(b,1,1);
    assert(writes==1 && indices[0]==index && (written[0]&0xf1)==(enable|0x30|(index==0x2c?0:0x80)));
    int clock=-1, data=-1; scl=0; sda=1;
    b->I2CGetBits(b,&clock,&data); assert(clock==0 && data==1);
    scl=1; sda=0;
    I2CDevPtr d=device(b); reads=writes=0; elapsed=0;
    assert(b->I2CPutByte(d,0xa5) && writes==27);
    const unsigned bits[]={1,0,1,0,0,1,0,1};
    for (unsigned i=0;i<8;i++) {
        assert(indices[3*i]==index && indices[3*i+1]==index && indices[3*i+2]==index);
        assert((written[3*i]&0x30)==(bits[i]?0x10:0));
        assert((written[3*i+1]&0x30)==(0x20|(bits[i]?0x10:0)));
        assert((written[3*i+2]&0x30)==(bits[i]?0x10:0));
    }
    assert(elapsed>0);
    I2CByte value=255;
    writes=0; assert(b->I2CGetByte(d,&value,TRUE) && value==0);
    assert((written[writes-2]&0x30)==0x30); /* final NACK */
    writes=0; assert(b->I2CGetByte(d,&value,FALSE));
    assert((written[writes-2]&0x30)==0x20); /* continuing ACK */
    sda=1; writes=0; assert(!xf86I2CProbeAddress(b,0xa0)); sda=0;
    /* A stopped clock cannot defeat the upstream iteration-bound stretch timeout. */
    frozen=true; scl=0; reads=writes=0; elapsed=0;
    assert(!xf86I2CProbeAddress(b,0xa0) && reads<2000 && elapsed<10000);
    frozen=false; scl=1;
    /* The default shared transaction must reject a synthetic ACK after a
     * checked read fault, including the driver's custom GPIO callbacks. */
    reads=writes=0; fault_read=1;
    assert(!xf86I2CWriteByte(d,0x10,0x55) && port.fault);
    port.fault=NULL; fault_read=0;
    transaction_faults(d);
    xf86DestroyI2CDevRec(d,TRUE);
}
static void gpio_bus(I2CBusPtr b)
{
    assert(b && b->I2CStart==ViaI2C3Start && b->I2CPutByte==ViaI2C3PutByte);
    I2CDevPtr d=device(b); reads=writes=0;
    assert(b->I2CPutByte(d,0xa5) && writes==28);
    const unsigned bits[]={1,0,1,0,0,1,0,1};
    for(unsigned i=0;i<8;i++) {
        assert(indices[3*i]==0x2c);
        assert((written[3*i]&0x50)==(bits[i]?0x50:0x40));
        assert((written[3*i+1]&0xa0)==0xa0 && (written[3*i+2]&0xa0)==0x80);
    }
    sda=1; assert(!b->I2CPutByte(d,0xa5)); sda=0;
    I2CByte value=255; writes=0;
    assert(b->I2CGetByte(d,&value,TRUE) && value==0 && (written[writes-3]&0x50)==0x50);
    writes=0; assert(b->I2CGetByte(d,&value,FALSE) && (written[writes-3]&0x50)==0x40);
    reads=writes=0; fault_read=1;
    assert(!xf86I2CWriteByte(d,0x10,0x55) && port.fault);
    port.fault=NULL; fault_read=0;
    transaction_faults(d);
    xf86DestroyI2CDevRec(d,TRUE);
}
int main(void)
{
    xddx_current=&port; port.sv=&services; port.state=XDDX_ACTIVE; port.alloc_owner=1;
    scrn.privates=privates; scrn.driverPrivate=&via; xf86Screens[0]=&scrn;
    scrn.confScreen=&port.screens[0].conf;
    scrn.confScreen->device=&port.screens[0].device;
    scrn.numEntities=1; scrn.entityList=&port.screens[0].entity;
    assert(vgaHWGetHWRec(&scrn));
    vgaHWPtr hwp=VGAHWPTR(&scrn); hwp->readSeq=read_seq; hwp->writeSeq=write_seq;
    unsigned baseline=live;
    via.I2CDevices=VIA_I2C_BUS1|VIA_I2C_BUS2|VIA_I2C_BUS3; via.Chipset=VIA_CLE266;
    ViaI2CInit(&scrn);
    assert(via.pI2CBus1 && via.pI2CBus2 && via.pI2CBus3 && live==baseline+3);
    software_bus(via.pI2CBus1,0x26,0x01); software_bus(via.pI2CBus2,0x31,0x01);
    gpio_bus(via.pI2CBus3); cleanup_buses(); assert(live==baseline);
    via.Chipset=VIA_P4M800PRO; ViaI2CInit(&scrn);
    software_bus(via.pI2CBus3,0x2c,0xc0); cleanup_buses(); assert(live==baseline);
    for(unsigned cut=1;cut<=3;cut++) {
        fail_at=allocations+cut; ViaI2CInit(&scrn); fail_at=0;
        assert((cut==1?!via.pI2CBus1:cut==2?!via.pI2CBus2:!via.pI2CBus3));
        cleanup_buses(); assert(live==baseline);
    }
    enabled=false; ViaI2CInit(&scrn);
    assert(!via.pI2CBus1 && !via.pI2CBus2 && !via.pI2CBus3 && live==baseline); enabled=true;
    struct xddx_services missing_delay=services; missing_delay.delay_us=NULL; port.sv=&missing_delay;
    ViaI2CInit(&scrn); assert(!via.pI2CBus1 && !via.pI2CBus2 && !via.pI2CBus3 && live==baseline);
    port.sv=&services;
    ViaI2CInit(&scrn);
    port.state=XDDX_AWAY; assert(xf86I2CProbeAddress(via.pI2CBus1,0xa0));
    unsigned before=reads+writes;
    port.state=XDDX_BORROWED_3D; assert(!xf86I2CProbeAddress(via.pI2CBus3,0xa0) && reads+writes==before);
    port.state=XDDX_ACTIVE;
    assert(!xf86I2CWriteRead(NULL,NULL,0,NULL,0));
    I2CDevPtr d=device(via.pI2CBus1);
    assert(!xf86I2CWriteRead(d,NULL,-1,NULL,0) && !xf86I2CWriteRead(d,NULL,1,NULL,0) &&
           !xf86I2CWriteRead(d,NULL,0,NULL,-1) && !xf86I2CWriteRead(d,NULL,0,NULL,1));
    assert(!xf86I2CWriteBytes(NULL,0,NULL,0) && !xf86I2CWriteBytes(d,0,NULL,-1) &&
           !xf86I2CWriteBytes(d,0,NULL,1));
    assert(!xf86I2CWriteVec(NULL,NULL,0) && !xf86I2CWriteVec(d,NULL,-1) &&
           !xf86I2CWriteVec(d,NULL,1));
    xf86DestroyI2CDevRec(d,TRUE);
    xddx_free_owner(1); assert(!live && !xf86I2CFindBus(0,"I2C Bus 3"));
    puts("OpenChrome I2C: SR26/SR31/GPIO, bytes/ACK/NACK, bounded stretch, frozen clock, checked faults, OOM and generation cleanup PASS");
    return 0;
}
