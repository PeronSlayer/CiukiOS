/* Independent numeric register model for the whole-source service boundary.
 * This is not evidence that the native backend selects these new objects. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "../../../src/kernel/drivers/audioroute/internal.h"
#undef snprintf
#undef strcmp
static unsigned checks;
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"audioroute port FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
struct model {
    struct audioroute_context c;
    u8 config[256],bm[256];
    u16 codec[64];
    u32 codec_result;u16 ali_address;
    uint64_t ticks;
    unsigned dma_type,reads,writes,allocations,frees,leases,releases,stops,restores,tunes;
    int enable_error,region_error,tune_error,master_error;
    unsigned allocation_failure;
    bool via,ali,sis,stop_stuck,restore_stuck,dma_free_stuck,bad_dma,gone;
};
static struct model m;
int (udelay)(u32 us) {CHECK(us<=50);m.ticks++;return 0;}
void kmutex_init(struct kmutex *p) {memset(p,0,sizeof(*p));}
int ksnprintf(char *b,size_t n,const char *fmt,...)
{va_list a;va_start(a,fmt);int r=vsnprintf(b,n,fmt,a);va_end(a);return r;}
static void *allocate(void *cookie,size_t n)
{
    struct model *h=cookie;
    if(h->allocation_failure && h->allocations+1==h->allocation_failure)return 0;
    void *p=malloc(n);if(p)h->allocations++;return p;
}
static void release(void *cookie,void *p) {struct model *h=cookie;h->frees++;free(p);}
static int enable(void *cookie) {return ((struct model *)cookie)->enable_error;}
static int regions(void *cookie) {return ((struct model *)cookie)->region_error;}
static int master(void *cookie) {struct model *h=cookie;h->writes++;return h->master_error;}
static u32 config_read(void *cookie,struct pci_dev *pci,unsigned off,unsigned width)
{struct model *h=cookie;u32 v=0;CHECK(pci==&h->c.pci);CHECK(off+width<=256);memcpy(&v,h->config+off,width);return v;}
static int config_write(void *cookie,struct pci_dev *pci,unsigned off,u32 value,unsigned width)
{struct model *h=cookie;CHECK(pci==&h->c.pci);CHECK(off+width<=256);h->writes++;memcpy(h->config+off,&value,width);return 0;}
static struct pci_dev *find_pci(void *cookie,unsigned vendor,unsigned device,struct pci_dev *from)
{
    struct model *h=cookie;
    return !from && vendor==h->c.pci.vendor && device==h->c.pci.device ? &h->c.pci : 0;
}
static int dma_alloc(void *cookie,int type,size_t n,struct snd_dma_buffer *b)
{
    struct model *h=cookie;CHECK(type==2 || type==5);CHECK(n<=4096);h->dma_type=(unsigned)type;
    b->area=aligned_alloc(4096,4096);if(!b->area)return -ENOMEM;
    b->addr=h->bad_dma ? 0 : 0x10000u+h->leases*4096;b->bytes=4096;h->leases++;return 0;
}
static int dma_free(void *cookie,struct snd_dma_buffer *b)
{
    struct model *h=cookie;if(h->dma_free_stuck)return -EIO;
    h->releases++;free(b->area);return 0;
}
static int stop(void *cookie) {struct model *h=cookie;h->stops++;return h->stop_stuck ? -EIO : 0;}
static int restore(void *cookie) {struct model *h=cookie;h->restores++;return h->restore_stuck ? -EIO : 0;}
static int tune(void *cookie,struct snd_ac97 *a,int type)
{struct model *h=cookie;CHECK(a && type>=0);h->tunes++;return h->tune_error;}
static uint64_t now(void *cookie) {return ((struct model *)cookie)->ticks;}
static void sleep_ms(void *cookie,u32 n) {((struct model *)cookie)->ticks+=n;}
static u32 io_read(void *cookie,u16 port,unsigned width)
{
    struct model *h=cookie;h->reads++;CHECK(width==1 || width==2 || width==4);
    if(h->gone)return width==1 ? 0xff : width==2 ? 0xffff : UINT32_MAX;
    if(!h->via && !h->ali && port>=0x1000 && port<0x1200) {
        CHECK(width==2);return h->codec[(port-0x1000)/2%64];
    }
    unsigned base=h->via || h->ali ? 0x1000 : 0x2000;CHECK(port>=base && port+width<=base+256);
    unsigned o=port-base;u32 v=0;
    if(h->via && o==0x80) {CHECK(width==4);return h->codec_result;}
    if(h->ali) {
        if(o==0x34)return 0x80; /* only primary codec on SDIN */
        if(o==0x38)return 0x0b; /* ready/read/write complete */
        if(o==0x24 && width==2)return h->codec[(h->ali_address&0x7f)/2];
    }
    if(!h->via && !h->ali && o==0x30)return 0x100; /* primary codec ready */
    if(!h->via && !h->ali && o<0x80 && (o&15)==(h->sis?8u:6u) && width<=2)return h->stop_stuck ? 0 : 1; /* halted */
    memcpy(&v,h->bm+o,width);return v;
}
static void io_write(void *cookie,u16 port,u32 v,unsigned width)
{
    struct model *h=cookie;h->writes++;
    if(!h->via && !h->ali && port>=0x1000 && port<0x1200) {CHECK(width==2);h->codec[(port-0x1000)/2%64]=(u16)v;return;}
    unsigned base=h->via || h->ali ? 0x1000 : 0x2000;CHECK(port>=base && port+width<=base+256);
    unsigned o=port-base;
    if(h->via && o<0x80 && (o&15)==0 && width==1) {h->bm[o]&=~(v&3);return;}
    if(h->via && o<0x80 && (o&15)==1 && width==1) {
        if((v&0x40) && !h->stop_stuck)h->bm[o-1]&=~0x80;
        else if(v&0x80)h->bm[o-1]|=0x80;
    }
    if(h->via && o==0x80) {
        CHECK(width==4);unsigned reg=(v>>16)&0x7f;
        if(v&0x800000)h->codec_result=0x2000000u | (u32)reg<<16 | h->codec[reg/2];
        else {h->codec[reg/2]=(u16)v;h->codec_result=0;}
        return;
    }
    if(h->ali && o==0x22 && width==2) {
        h->ali_address=(u16)v;
        if(!(v&0x80)) {u16 data;memcpy(&data,h->bm+0x20,2);h->codec[(v&0x7f)/2]=data;}
    }
    if(!h->via && !h->ali && o==0x2c)v&=~4u; /* self-clearing warm reset */
    if(!h->via && (o&15)==0xb && (v&2))v=0; /* self-clearing DMA reset */
    memcpy(h->bm+o,&v,width);
}
static void setup(bool via,unsigned revision)
{
    CHECK(!audioroute_active);memset(&m,0,sizeof(m));m.via=via;
    m.codec[0x7c/2]=0x4144;m.codec[0x7e/2]=0x5361;m.codec[0x26/2]=15;
    m.config[0x40]=1;m.config[0x41]=0xcc;
    m.codec[0x28/2]=4; /* SPDIF present; VIA8233A initializes its DXS3 dev. */
    m.c.io=(struct ac97_io){&m,io_read,io_write,now,sleep_ms};m.c.irq_owned=true;
    m.c.platform=(struct audioroute_platform){.cookie=&m,.alloc=allocate,.free=release,
        .enable=enable,.regions=regions,.master=master,.find_pci=find_pci,.config_read=config_read,.config_write=config_write,
        .dma_alloc=dma_alloc,.dma_free=dma_free,.quiesce=stop,.restore=restore,.tune=tune};
    m.c.pci=(struct pci_dev){.irq=11,.vendor=via?0x1106:0x8086,.device=via?0x3059:0x2415,
        .revision=(u8)revision,.class=0x040100};
    m.c.bar[0].address=0x1000;m.c.bar[0].bytes=via?256:512;
    if(!via) {m.c.bar[1].address=0x2000;m.c.bar[1].bytes=256;}
}
