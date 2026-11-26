#include "../boot_buffers_fixture.h"
/* ISA PnP bus fixture: serial isolation, checksummed resource streams and
 * configuration registers, independent of the upstream parser and tables. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/audiomore/pnp.h"
#include <ciuki/isapnp_inventory.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"ISA PnP FAIL %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static struct {
 struct {u8 serial[9],stream[160],cfg[2][256];unsigned size,csn;} cards[2];
 unsigned address,selected,candidate,ldn,rdp,serial_bit,half,pos,keys,assignments,activations,accesses;
 uint64_t tick;
 bool bad_resource,bad_serial,swallow,zero_checksum,network515,network_ne,network_swallow;
} f;
#ifndef CIUKI_AWE_INTEGRATED
static struct { enum res_type type;u32 start,end;const char *owner;gen_t generation;enum res_state state;bool shareable;} resources[64];
static unsigned nresources;
unsigned registry_count(void) {return nresources;}
void audiomore_log(const char *fmt,...){(void)fmt;}
void klog(const char *fmt,...){(void)fmt;}
void audiomore_error(const char *fmt,...){(void)fmt;}
void kmutex_init(struct kmutex *m){memset(m,0,sizeof(*m));}
void kmutex_lock(struct kmutex *m){(void)m;}
void kmutex_unlock(struct kmutex *m){(void)m;}
int registry_claim(enum res_type type,u32 base,u32 end,const char *owner,bool share)
{
 CHECK(base<end && nresources<64 && !share);
 for(unsigned i=0;i<nresources;i++)if(resources[i].state!=RS_RELEASED && resources[i].type==type && base<resources[i].end && end>resources[i].start)return -EBUSY;
 unsigned h=nresources++;
 resources[h].type=type;resources[h].start=base;resources[h].end=end;resources[h].owner=owner;resources[h].generation=h+1;resources[h].state=RS_CLAIMED;return h;
}
const void *audiomore_test_resource(unsigned h){CHECK(h<nresources);return &resources[h];}
/* The prototype's native return type precedes Linux's private resource macro. */
__typeof__(registry_get(0)) registry_get(unsigned h){return audiomore_test_resource(h);}
int registry_activate(int h,gen_t g){CHECK(h>=0 && (unsigned)h<nresources && resources[h].generation==g && resources[h].state==RS_CLAIMED);resources[h].state=RS_ACTIVE;return 0;}
bool registry_valid(int h,gen_t g){return h>=0 && (unsigned)h<nresources && resources[h].generation==g && resources[h].state==RS_ACTIVE;}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof){CHECK(registry_valid(h,g) && proof(h,g));resources[h].state=RS_QUIESCING;return 0;}
int registry_release(int h,gen_t g){CHECK(h>=0 && (unsigned)h<nresources && resources[h].generation==g && resources[h].state==RS_QUIESCING);resources[h].state=RS_RELEASED;return 0;}
int registry_quarantine(int h,gen_t g){CHECK(h>=0 && (unsigned)h<nresources && resources[h].generation==g);resources[h].state=RS_QUARANTINED;return 0;}
#endif
static void id(u8 out[4],const char vendor[3],unsigned product)
{unsigned a=vendor[0]-'@',b=vendor[1]-'@',c=vendor[2]-'@';out[0]=(a<<2)|(b>>3);out[1]=(b<<5)|c;out[2]=product>>8;out[3]=product;}
static void serial(unsigned card,const char vendor[3],unsigned product)
{
 u8 *s=f.cards[card].serial;id(s,vendor,product);s[4]=17+card;s[5]=34;s[6]=51;s[7]=68;
 unsigned crc=0x6a;
 for(unsigned byte=0;byte<8;byte++)for(unsigned bit=0;bit<8;bit++)crc=((((crc^(crc>>1))&1)^((s[byte]>>bit)&1))<<7)|(crc>>1);
 s[8]=crc;
}
static void add(unsigned card,u8 byte){CHECK(f.cards[card].size<sizeof(f.cards[card].stream));f.cards[card].stream[f.cards[card].size++]=byte;}
static void logical(unsigned card,const char vendor[3],unsigned product)
{u8 s[4];id(s,vendor,product);add(card,0x15);for(unsigned i=0;i<4;i++)add(card,s[i]);add(card,0);}
static void fixed_io(unsigned card,unsigned base,unsigned bytes)
{add(card,0x4b);add(card,base&255);add(card,base>>8);add(card,bytes);}
static void finish(unsigned card)
{
 add(card,0x79);unsigned sum=0;
 for(unsigned i=9;i<f.cards[card].size;i++)sum+=f.cards[card].stream[i];
 add(card,(u8)-sum);
}
static void setup(void)
{
 serial(0,"CTL",0x0035);serial(1,"PNP",0x0501);
 for(unsigned c=0;c<2;c++)for(unsigned i=0;i<9;i++)add(c,f.cards[c].serial[i]);
 add(0,0x0a);add(0,0x10);add(0,1);
 logical(0,"CTL",0x0031);fixed_io(0,0x220,16);
 add(0,0x23);add(0,0x20);add(0,0);add(0,1);
 add(0,0x2a);add(0,2);add(0,0);add(0,0x2a);add(0,0x20);add(0,2);
 logical(0,"CTL",0x0021);fixed_io(0,0x620,4);fixed_io(0,0xa20,4);fixed_io(0,0xe20,4);finish(0);
 logical(1,"PNP",0x0501);fixed_io(1,0x3f8,8);
#ifndef CIUKI_AWE_INTEGRATED
 logical(1,f.network_ne ? "PNP" : "TCM",f.network_ne ? 0x80d6 : f.network515 ? 0x5051 : 0x5090);
 fixed_io(1,0x300,f.network515 || f.network_ne ? 32 : 16);
 add(1,0x23);add(1,0);add(1,8);add(1,1);
 if(f.network515) {add(1,0x2a);add(1,0x40);add(1,2);} /* IRQ 11 high-edge */
#endif
 finish(1);
 for(unsigned c=0;c<2;c++)for(unsigned l=0;l<2;l++)f.cards[c].cfg[l][0x74]=f.cards[c].cfg[l][0x75]=4;
 f.cards[1].cfg[0][0x30]=1;f.cards[1].cfg[0][0x60]=3;f.cards[1].cfg[0][0x61]=0xf8;
 if(f.bad_resource)f.cards[0].stream[f.cards[0].size-1]^=1;
 if(f.zero_checksum)f.cards[0].stream[f.cards[0].size-1]=0;
 if(f.bad_serial)f.cards[0].serial[8]^=1;
 f.selected=f.candidate=2;
}
static u32 io_read(void *cookie,u16 port,unsigned width)
{
 (void)cookie;
#ifdef CIUKI_AWE_INTEGRATED
 if(port==0x224 || port==0x225 || (port>=0x620 && port<=0xe23))return awe_io_read(port,width);
#endif
 CHECK(width==1 && port==f.rdp);CHECK(++f.accesses<100000);
 if(f.address==1) {
  unsigned card=f.candidate;if(card>=2)return 255;
  unsigned bit=f.serial_bit<72 ? (f.cards[card].serial[f.serial_bit/8]>>(f.serial_bit%8))&1 : 0;
  unsigned answer=bit ? f.half ? 0xaa : 0x55 : 255;
  if(f.half)f.serial_bit++;f.half^=1;return answer;
 }
 CHECK(f.selected<2);
 if(f.address==5)return f.pos<f.cards[f.selected].size ? 1 : 0;
 if(f.address==4){CHECK(f.pos<f.cards[f.selected].size);return f.cards[f.selected].stream[f.pos++];}
 CHECK(f.ldn<2);return f.cards[f.selected].cfg[f.ldn][f.address];
}
static void io_write(void *cookie,u16 port,u32 value,unsigned width)
{
 (void)cookie;
#ifdef CIUKI_AWE_INTEGRATED
 if(port==0x224 || port==0x225 || (port>=0x620 && port<=0xe23 && port!=0xa79)){awe_io_write(port,value,width);return;}
#endif
 CHECK(width==1 && (port==0x279 || port==0xa79));CHECK(++f.accesses<100000);
 if(port==0x279){f.address=value;return;}
 unsigned v=value&255;
 switch(f.address) {
 case 0:f.rdp=(v<<2)|3;return;
 case 2:
  CHECK(v==2 || v==4); /* resetting CSNs must preserve activation */
  if(v==4)for(unsigned i=0;i<2;i++)f.cards[i].csn=0;
  return;
 case 3:
  f.selected=f.candidate=2;f.pos=f.serial_bit=f.half=0;
  for(unsigned i=0;i<2;i++)if((v && f.cards[i].csn==v) || (!v && !f.cards[i].csn)){if(v)f.selected=i;else f.candidate=i;break;}
  return;
 case 6:CHECK(f.candidate<2 && v);f.cards[f.candidate].csn=v;f.assignments++;return;
 case 7:CHECK(v<2);f.ldn=v;return;
 default:break;
 }
 CHECK(f.selected<2 && f.ldn<2);
 if(f.address==0x30 && v)f.activations++;
 if(f.swallow && f.address==0x60 && v==2)return;
 if(f.network_swallow && f.selected==1 && f.ldn==1 && f.address==0x70 && v==11)return;
 f.cards[f.selected].cfg[f.ldn][f.address]=v;
}
static uint64_t now(void *c){(void)c;return f.tick;}
static void sleep_ms(void *c,u32 ms){(void)c;f.tick+=ms;}
static void lease(struct audio_dma_device *d,unsigned slot,enum res_type t,unsigned b,unsigned n)
{int h=registry_claim(t,b,b+n,"sb16",false);CHECK(h>=0);d->claims[slot]=h;d->generations[slot]=registry_get(h)->generation;CHECK(!registry_activate(h,d->generations[slot]));}
#ifndef CIUKI_AWE_INTEGRATED
int main(int argc,char **argv)
{
 CHECK(argc==2);f.zero_checksum=!strcmp(argv[1],"zero-checksum");f.bad_resource=!strcmp(argv[1],"bad-resource");f.bad_serial=!strcmp(argv[1],"bad-serial");f.swallow=!strcmp(argv[1],"swallow");f.network515=!strcmp(argv[1],"net-3c515");f.network_ne=!strcmp(argv[1],"net-ne");f.network_swallow=!strcmp(argv[1],"net-swallow");setup();
 struct ac97_io io={0,io_read,io_write,now,sleep_ms};
 int scan=audiomore_pnp_scan(&io);
 CHECK(f.cards[1].cfg[0][0x30]==1 && f.cards[1].cfg[0][0x60]==3 && f.cards[1].cfg[0][0x61]==0xf8);
 if(f.bad_resource){CHECK(scan<0 && !f.activations);puts("ISA PnP resource checksum rejection PASS");return 0;}
 struct audiomore_pnp_assignment a;
 if(f.bad_serial){CHECK(!f.activations);CHECK(audiomore_pnp_assignment(&a)<0);puts("ISA PnP isolation checksum rejection PASS");return 0;}
 CHECK(!scan && f.assignments==2);
 CHECK(!audiomore_pnp_assignment(&a));CHECK(!strcmp(a.card_id,"CTL0035") && !strcmp(a.audio_id,"CTL0031") && !strcmp(a.awe_id,"CTL0021"));
 CHECK(a.csn==1 && !a.ldn && a.awe_ldn==1 && a.base==0x220 && a.irq==5 && a.dma8==1 && a.dma16==5);
 struct audio_dma_device d={0};for(unsigned i=0;i<8;i++)d.claims[i]=-1;
 CHECK(audiomore_pnp_configure(&d,&a)==-EBUSY && !f.activations);
 lease(&d,0,RES_PORT,0x220,16);lease(&d,1,RES_IRQ,5,1);lease(&d,2,RES_DMA,1,1);lease(&d,3,RES_DMA,5,1);
 u8 before[256];memcpy(before,f.cards[0].cfg[0],sizeof(before));
 int configured=audiomore_pnp_configure(&d,&a);
 CHECK(f.swallow ? configured==-EIO : configured==0);
 if(!f.swallow)CHECK(f.cards[0].cfg[0][0x30]==1 && f.cards[0].cfg[0][0x60]==2 && f.cards[0].cfg[0][0x61]==0x20 && f.cards[0].cfg[0][0x70]==5 && f.cards[0].cfg[0][0x74]==1 && f.cards[0].cfg[0][0x75]==5);
 if(!f.swallow) {
  int claims[3];gen_t generations[3];u8 old[256];memcpy(old,f.cards[0].cfg[1],256);
  for(unsigned i=0;i<3;i++){claims[i]=registry_claim(RES_PORT,0x620+i*0x400,0x624+i*0x400,"audiomore",false);CHECK(claims[i]>=0);generations[i]=registry_get(claims[i])->generation;CHECK(!registry_activate(claims[i],generations[i]));}
  CHECK(!audiomore_pnp_awe_activate(0x620,claims,generations));CHECK(f.cards[0].cfg[1][0x30]==1);
  CHECK(!audiomore_pnp_awe_restore() && !memcmp(old,f.cards[0].cfg[1],256));
 }
 CHECK(!audiomore_pnp_restore() && !memcmp(before,f.cards[0].cfg[0],sizeof(before)));
 CHECK(f.cards[1].cfg[0][0x30]==1 && f.cards[1].cfg[0][0x60]==3 && f.cards[1].cfg[0][0x61]==0xf8);
 if(!f.swallow) {
  struct ciuki_isapnp_device a;
  unsigned span=f.network515 || f.network_ne ? 32 : 16;
  CHECK(!audiomore_pnp_inventory_select(3,span,&a));CHECK(a.base==0x300 && a.irq==11);
  CHECK(!strcmp(a.ids[0],f.network515 ? "TCM5051" : f.network_ne ? "PNP80d6" : "TCM5090"));
  CHECK(a.dma==(f.network515 ? 6u : 0));
  CHECK(audiomore_pnp_inventory_activate(&a,-1,0,-1,0,-1,0)==-EBUSY);
  int ph=registry_claim(RES_PORT,a.base,a.base+span,"net-isa",false),ih=registry_claim(RES_IRQ,a.irq,a.irq+1,"net-isa",false);
  CHECK(ph>=0 && ih>=0);gen_t pg=registry_get(ph)->generation,ig=registry_get(ih)->generation;
  CHECK(!registry_activate(ph,pg) && !registry_activate(ih,ig));
  int dh=-1;gen_t dg=0;
  if(a.dma) {dh=registry_claim(RES_DMA,a.dma,a.dma+1,"net-isa",false);CHECK(dh>=0);dg=registry_get(dh)->generation;CHECK(!registry_activate(dh,dg));}
  u8 saved[256];memcpy(saved,f.cards[1].cfg[1],256);
  struct ciuki_isapnp_device bad=a;bad.base++;CHECK(audiomore_pnp_inventory_activate(&bad,ph,pg,ih,ig,dh,dg)==-EBUSY);
  int activated=audiomore_pnp_inventory_activate(&a,ph,pg,ih,ig,dh,dg);
  CHECK(f.network_swallow ? activated==-EIO : activated==0);
  if(!f.network_swallow)CHECK(f.cards[1].cfg[1][0x30]==1 && f.cards[1].cfg[1][0x70]==11 && f.cards[1].cfg[1][0x74]==(a.dma ? a.dma : 4));
  CHECK(audiomore_pnp_inventory_activate(&a,ph,pg,ih,ig,dh,dg)==-EBUSY);
  CHECK(!audiomore_pnp_inventory_restore(a.index));CHECK(!memcmp(saved,f.cards[1].cfg[1],256));
  CHECK(f.cards[1].cfg[0][0x30]==1 && f.cards[1].cfg[0][0x61]==0xf8);
 }
 puts(f.swallow ? "ISA PnP configuration readback failure/rollback PASS" : "ISA PnP isolation, AWE card/logical IDs, claimed configuration, unrelated card preservation and rollback PASS");return 0;
}

#endif
