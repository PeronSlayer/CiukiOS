/* Actual xorg-server I2C/DDC implementation with electrical/EEPROM models.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86DDC.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool i2c_enabled=true;
bool xddx_driver_i2c(void) { return i2c_enabled; }
/* fx-xddxinteg: the shared DDC module is opted in per port (xddx_driver_ddc). */
bool xddx_driver_ddc(void) { return true; }
static struct xddx port;
static ScrnInfoRec scrn;
static unsigned live, attempts, fail_at;
static uint64_t elapsed;
static void *allocate(void *ctx, size_t n)
{
    (void)ctx;
    if (++attempts == fail_at) return NULL;
    size_t *mem = malloc(n + sizeof(size_t));
    assert(mem); *mem = n; live++;
    return mem + 1;
}
static void release(void *ctx, void *ptr, size_t n)
{ (void)ctx; size_t *mem = (size_t *)ptr - 1; assert(*mem == n && live); live--; free(mem); }
static void delay(void *ctx, unsigned us) { (void)ctx; elapsed += us; }
static uint64_t now(void *ctx) { (void)ctx; return elapsed; }
static const struct xddx_services services = {.alloc=allocate,.free=release,.delay_us=delay,.now_us=now};

/* Bit-level tests use the upstream software master. A slave holds SDA low
 * for ACK/zero data, or high for NACK. The waveform is checked literally. */
static struct {int scl,sda;} bits[4096];
static unsigned nbits, samples;
static int stuck, nack, stretch;
static void put_bits(I2CBusPtr bus, int scl, int sda)
{ (void)bus; assert(nbits < 4096); bits[nbits].scl=scl; bits[nbits++].sda=sda; }
static void get_bits(I2CBusPtr bus, int *scl, int *sda)
{ (void)bus; samples++; *scl=stuck ? 0 : stretch-- > 0 ? 0 : 1; *sda=nack; }
static I2CBusPtr bit_bus(void)
{
    I2CBusPtr b=xf86CreateI2CBusRec(); assert(b);
    b->BusName="electrical"; b->scrnIndex=0;
    b->I2CPutBits=put_bits; b->I2CGetBits=get_bits;
    assert(xf86I2CBusInit(b)); return b;
}
static void electrical(void)
{
    i2c_enabled=false;
    I2CBusPtr refused=xf86CreateI2CBusRec();assert(refused);
    refused->BusName="refused";refused->scrnIndex=0;
    refused->I2CPutBits=put_bits;refused->I2CGetBits=get_bits;
    assert(!xf86I2CBusInit(refused) && !nbits);
    xf86DestroyI2CBusRec(refused,TRUE,TRUE);assert(live==0);
    i2c_enabled=true;
    I2CBusPtr b=bit_bus();
    I2CBusRec dup=*b; assert(!xf86I2CBusInit(&dup));
    I2CDevPtr d=xf86CreateI2CDevRec(); assert(d);
    d->SlaveAddr=0xa0; d->DevName="EEPROM"; d->pI2CBus=b;
    assert(xf86I2CDevInit(d));
    I2CDevRec odd={.pI2CBus=b,.SlaveAddr=0xa1}; assert(!xf86I2CDevInit(&odd));
    I2CDevRec repeated={.pI2CBus=b,.SlaveAddr=0xa0}; assert(!xf86I2CDevInit(&repeated));
    assert(xf86I2CFindDev(b,0xa0)==d && xf86I2CFindBus(0,"electrical")==b);
    nbits=samples=0; elapsed=0;
    assert(b->I2CPutByte(d,0xa5));
    const int expected[]={1,0,1,0,0,1,0,1};
    assert(nbits==27);
    for (unsigned i=0;i<8;i++) {
        assert(bits[i*3].scl==0 && bits[i*3].sda==expected[i]);
        assert(bits[i*3+1].scl==1 && bits[i*3+1].sda==expected[i]);
        assert(bits[i*3+2].scl==0 && bits[i*3+2].sda==expected[i]);
    }
    assert(elapsed>0 && samples>0);
    unsigned char value=255;
    nbits=0; assert(b->I2CGetByte(d,&value,TRUE) && value==0);
    assert(bits[nbits-2].scl==1 && bits[nbits-2].sda==1); /* final NACK */
    nbits=0; assert(b->I2CGetByte(d,&value,FALSE));
    assert(bits[nbits-2].scl==1 && bits[nbits-2].sda==0); /* continuing ACK */
    nack=1; nbits=0; assert(!xf86I2CProbeAddress(b,0xa0));
    assert(bits[nbits-1].scl==1 && bits[nbits-1].sda==1); /* STOP */
    nack=0; stuck=1; uint64_t start=elapsed;
    assert(!xf86I2CProbeAddress(b,0xa0) && elapsed-start<1000);
    stuck=0; stretch=1; assert(xf86I2CProbeAddress(b,0xa0));
    I2CBusPtr *list=NULL; assert(xf86I2CGetScreenBuses(0,&list)==1 && list[0]==b); xfree(list);
    xf86DestroyI2CBusRec(b,TRUE,TRUE);
    assert(!xf86I2CFindBus(0,"electrical") && live==0);
}

static unsigned char edid[256];
static unsigned pos, reads, writes, starts, stops, last_nacks;
static int fail_read, fail_write, bad_address;
static Bool start(I2CBusPtr b,int timeout) { (void)b; (void)timeout; starts++; return TRUE; }
static Bool address(I2CDevPtr d,I2CSlaveAddr addr)
{ starts++; if (bad_address || (addr & ~1u)!=0xa0) return FALSE; (void)d; return TRUE; }
static void stop(I2CDevPtr d) { (void)d; stops++; }
static Bool put(I2CDevPtr d,I2CByte v) { (void)d; writes++; pos=v; return !fail_write; }
static Bool get(I2CDevPtr d,I2CByte *v,Bool last)
{ (void)d; reads++; last_nacks+=!!last; *v=edid[pos++ & 255]; return !fail_read; }
static I2CBusPtr eeprom_bus(void)
{
    I2CBusPtr b=xf86CreateI2CBusRec(); assert(b);
    b->BusName="DDC"; b->scrnIndex=0;
    b->I2CStart=start; b->I2CAddress=address; b->I2CStop=stop;
    b->I2CPutByte=put; b->I2CGetByte=get;
    assert(xf86I2CBusInit(b)); return b;
}
static void checksum(unsigned char *p)
{ unsigned sum=0; p[127]=0; for(unsigned i=0;i<127;i++)sum+=p[i]; p[127]=(unsigned char)(0u-sum); }
static void make_edid(void)
{
    memset(edid,0,sizeof(edid)); memset(edid+1,255,6);
    edid[8]=0x4c; edid[9]=0x2d; /* SAM */
    edid[10]=0x34; edid[11]=0x12; edid[16]=10; edid[17]=30;
    edid[18]=1; edid[19]=3; edid[20]=0x80; edid[21]=40; edid[22]=30; edid[23]=120;
    for(unsigned i=38;i<54;i++)edid[i]=1; /* unused standard timing entries */
    checksum(edid);
}
static void dispose(xf86MonPtr m)
{ assert(m); xfree(m->rawData); xfree(m); }
static void ddc(void)
{
    I2CBusPtr b=eeprom_bus(); make_edid();
    reads=writes=starts=stops=last_nacks=0;
    xf86MonPtr m=xf86DoEDID_DDC2(0,b); assert(m);
    assert(!strcmp(m->vendor.name,"SAM") && m->vendor.prod_id==0x1234 && m->ver.version==1 && m->ver.revision==3);
    assert(m->features.hsize==40 && m->features.vsize==30 && !memcmp(m->rawData,edid,128));
    assert(reads==128 && writes==1 && last_nacks==1 && starts>=2 && stops>=1);
    dispose(m);
    unsigned baseline=live;
    edid[127]++; reads=0;
    assert(!xf86DoEDID_DDC2(0,b) && reads==4*128 && live==baseline);
    edid[127]--; fail_read=1; reads=0;
    assert(!xf86DoEDID_DDC2(0,b) && reads==4 && live==baseline); fail_read=0;
    fail_write=1; assert(!xf86DoEDID_DDC2(0,b) && live==baseline); fail_write=0;
    bad_address=1; assert(!xf86DoEDID_DDC2(0,b) && live==baseline); bad_address=0;
    edid[0]=1; checksum(edid); assert(!xf86DoEDID_DDC2(0,b) && live==baseline); make_edid();
    edid[18]=2; checksum(edid); assert(!xf86DoEDID_DDC2(0,b) && live==baseline); make_edid();
    assert(!xf86DoEDID_DDC2(-1,b) && !xf86DoEDID_DDC2(MAXSCREENS,b) && !xf86DoEDID_DDC2(0,NULL));
    edid[126]=1; checksum(edid); edid[128]=2; checksum(edid+128);
    m=xf86DoEEDID(0,b,TRUE); assert(m && (m->flags & MONITOR_EDID_COMPLETE_RAWDATA));
    assert(!memcmp(m->rawData,edid,256)); dispose(m);
    edid[255]++; assert(!xf86DoEEDID(0,b,TRUE) && live==baseline); edid[255]--;
    for(unsigned offset=1;offset<=5;offset++) {
        fail_at=attempts+offset; m=xf86DoEEDID(0,b,TRUE);
        if(m)dispose(m);
        fail_at=0; assert(live==baseline);
    }
    xf86DestroyI2CBusRec(b,TRUE,TRUE); assert(live==0);
    /* Failed PreInit cleanup must unlink before freeing generation blocks. */
    port.alloc_owner=1; b=eeprom_bus(); (void)b;
    xddx_free_owner(1); assert(live==0 && !xf86I2CFindBus(0,"DDC"));
    port.alloc_owner=0; b=eeprom_bus(); (void)b;
    xddx_free_all(); assert(live==0 && !xf86I2CFindBus(0,"DDC"));
}
int main(void)
{
    xddx_current=&port; port.sv=&services;
    xf86Screens[0]=&scrn; scrn.scrnIndex=0;
    electrical(); ddc();
    puts("xddx upstream I2C/DDC: waveforms, stretch/NACK, EDID/retries/extensions, allocation rollback PASS");
    return 0;
}
