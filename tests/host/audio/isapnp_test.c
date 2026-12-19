#include "../boot_buffers_fixture.h"
/* ISA PnP bus fixture: serial isolation, checksummed resource streams and
 * configuration registers, independent of the upstream parser and tables. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/audiomore/pnp.h"
#include <ciuki/isapnp_inventory.h>
int audiomore_pnp_inventory_restore_inactive(unsigned);
#define CHECK(x) do{if(!(x)){fprintf(stderr,"ISA PnP FAIL %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static struct {
 struct {u8 serial[9],stream[160],cfg[2][256];unsigned size,csn;} cards[2];
 unsigned address,selected,candidate,ldn,rdp,serial_bit,half,pos,keys,assignments,activations,accesses,memory_reads[2],memory_writes[2];
 uint64_t tick;
 bool bad_resource,bad_serial,swallow,zero_checksum,network515,network_ne,network_swallow,memory_case,memory32,resource_case;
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
#ifndef CIUKI_AWE_INTEGRATED /* its only caller, the network card, is outside the AWE build */
static void memory_resource(unsigned card,unsigned base,unsigned length,bool wide)
{
 add(card,wide?0x86:0x81);add(card,9);add(card,0);add(card,(wide?0x19:0x09)|(length==0x3000?4:0)); /* writable, 16/32-bit data width; second uses an upper limit */
 if(wide) {
  for(unsigned i=0;i<4;i++)add(card,base>>(8*i));
  for(unsigned i=0;i<4;i++)add(card,length>>(8*i));
 } else {
  add(card,base>>8);add(card,base>>16);add(card,base>>8);add(card,base>>16);
  add(card,0);add(card,0x10);add(card,length>>8);add(card,length>>16);
 }
}
#endif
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
 add(1,0x23);add(1,f.resource_case?4:0);add(1,f.resource_case?0:8);add(1,1);
 if(f.resource_case) {add(1,0x2a);add(1,0x22);add(1,1);} /* either width: channels 1 and 5 */
 if(f.memory_case) {memory_resource(1,f.memory32?0x12000000:0xc0000,0x2000,f.memory32);memory_resource(1,f.memory32?0x13000000:0xd0000,0x3000,f.memory32);}
 if(f.network515) {add(1,0x2a);add(1,0x40);add(1,2);} /* IRQ 11 high-edge */
#endif
 finish(1);
 for(unsigned c=0;c<2;c++)for(unsigned l=0;l<2;l++)f.cards[c].cfg[l][0x74]=f.cards[c].cfg[l][0x75]=4;
 f.cards[1].cfg[0][0x30]=1;f.cards[1].cfg[0][0x60]=3;f.cards[1].cfg[0][0x61]=0xf8;
 if(f.memory_case) {
  f.cards[1].cfg[1][f.memory32?0x84:0x4a]=1; /* read-only upper-limit mode */
  unsigned unused=f.memory32?0x90:0x50,bytes=f.memory32?4u:2u;
  for(unsigned b=0;b<bytes;b++) {
   f.cards[1].cfg[1][unused+b]=0xaa;f.cards[1].cfg[1][unused+bytes+1+b]=0xbb;
  }
 }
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
 CHECK(f.ldn<2);
 if(f.address>=0x40 && f.address<=0x5c)f.memory_reads[0]++;
 if(f.address>=0x76 && f.address<=0xa8)f.memory_reads[1]++;
 return f.cards[f.selected].cfg[f.ldn][f.address];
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
 if(f.address>=0x40 && f.address<=0x5c)f.memory_writes[0]++;
 if(f.address>=0x76 && f.address<=0xa8)f.memory_writes[1]++;
 f.cards[f.selected].cfg[f.ldn][f.address]=v;
}
static uint64_t now(void *c){(void)c;return f.tick;}
static void sleep_ms(void *c,u32 ms){(void)c;f.tick+=ms;}
static void lease(struct audio_dma_device *d,unsigned slot,enum res_type t,unsigned b,unsigned n)
{int h=registry_claim(t,b,b+n,"sb16",false);CHECK(h>=0);d->claims[slot]=h;d->generations[slot]=registry_get(h)->generation;CHECK(!registry_activate(h,d->generations[slot]));}
#ifndef CIUKI_AWE_INTEGRATED
static bool multi_idle(int h,gen_t g) { return registry_valid(h,g); }
static void channel_widths(void)
{
 struct ciuki_isapnp_logical logical;CHECK(!audiomore_pnp_inventory_describe(3,&logical));
 for(unsigned channel=1;channel<=5;channel+=4) {
  struct ciuki_isapnp_assignment a={.index=3,.id_count=logical.id_count,.count=3};memcpy(a.ids,logical.ids,sizeof(a.ids));
  a.item[0]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_IO,.start=0x300,.length=16};
  a.item[1]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_IRQ,.start=9,.length=1};
  a.item[2]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_DMA,.flags=channel==5?1u:0u,.start=channel,.length=1};
  const enum res_type types[3]={RES_PORT,RES_IRQ,RES_DMA};
  for(unsigned i=0;i<3;i++) {
   int h=registry_claim(types[i],a.item[i].start,a.item[i].start+a.item[i].length,"ndis-dma",false);CHECK(h>=0);
   a.item[i].claim=h;a.item[i].generation=registry_get(h)->generation;CHECK(!registry_activate(h,a.item[i].generation));
  }
  u8 prior[256];memcpy(prior,f.cards[1].cfg[1],256);
  struct ciuki_isapnp_assignment bad=a;bad.item[2].flags^=1u;
  CHECK(audiomore_pnp_inventory_configure(&bad)==-EINVAL && !memcmp(prior,f.cards[1].cfg[1],256));
  CHECK(!audiomore_pnp_inventory_configure(&a));
  CHECK(f.cards[1].cfg[1][0x70]==2 && f.cards[1].cfg[1][0x74]==channel && f.cards[1].cfg[1][0x30]==1);
  CHECK(!audiomore_pnp_inventory_restore(3) && !memcmp(prior,f.cards[1].cfg[1],256));
  for(unsigned i=0;i<3;i++) {
   CHECK(!registry_quiesce(a.item[i].claim,a.item[i].generation,multi_idle));
   CHECK(!registry_release(a.item[i].claim,a.item[i].generation));
  }
 }
 puts("ISA PnP IRQ2/AT9 translation, both DMA widths and invalid-width refusal PASS");
}
static void multi_memory(void)
{
 struct ciuki_isapnp_logical logical;CHECK(!audiomore_pnp_inventory_describe(3,&logical));
 struct ciuki_isapnp_assignment a={.index=3,.id_count=logical.id_count,.count=4};memcpy(a.ids,logical.ids,sizeof(a.ids));
 a.item[0]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_IO,.start=0x300,.length=16};
 a.item[1]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_IRQ,.start=11,.length=1};
 a.item[2]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_MEM,.flags=f.memory32?0x20:0,.start=f.memory32?0x12000000:0xc0000,.length=0x2000};
 a.item[3]=(struct ciuki_isapnp_assigned){.type=CIUKI_ISAPNP_MEM,.flags=f.memory32?0x20:0,.start=f.memory32?0x13000000:0xd0000,.length=0x3000};
 for(unsigned i=0;i<a.count;i++) {
  enum res_type type=i==0?RES_PORT:i==1?RES_IRQ:RES_MMIO;
  int h=registry_claim(type,a.item[i].start,a.item[i].start+a.item[i].length,"ndis-memory",false);CHECK(h>=0);
  a.item[i].claim=h;a.item[i].generation=registry_get(h)->generation;CHECK(!registry_activate(h,a.item[i].generation));
 }
 u8 prior[256];memcpy(prior,f.cards[1].cfg[1],256);
 memset(f.memory_reads,0,sizeof(f.memory_reads));memset(f.memory_writes,0,sizeof(f.memory_writes));
 int e=audiomore_pnp_inventory_configure(&a);CHECK(f.network_swallow?e==-EIO:!e);
 if(!f.network_swallow) {
  u8 *cfg=f.cards[1].cfg[1];CHECK(cfg[0x30]==1 && cfg[0x70]==11 && cfg[0x60]==3);
  if(f.memory32)CHECK(cfg[0x76]==0x12 && cfg[0x80]==0x13 && cfg[0x87]==0x30 && cfg[0x85]==0x13 && cfg[0x7a]==6 && cfg[0x84]==7 && cfg[0x40]==prior[0x40] && cfg[0x7b]==0xff && cfg[0x7c]==0xff && cfg[0x7d]==0xe0 && !cfg[0x7e]);
  else CHECK(cfg[0x40]==0x0c && cfg[0x48]==0x0d && cfg[0x4b]==0x0d && cfg[0x4c]==0x30 && cfg[0x42]==2 && cfg[0x4a]==3 && cfg[0x76]==prior[0x76] && cfg[0x43]==0xff && cfg[0x44]==0xe0);
  unsigned unused=f.memory32?0x90:0x50,bytes=f.memory32?4u:2u;
  for(unsigned b=0;b<bytes;b++)CHECK(!cfg[unused+b] && !cfg[unused+bytes+1+b]);
 }
 CHECK(!audiomore_pnp_inventory_restore(a.index) && !memcmp(prior,f.cards[1].cfg[1],256));
 CHECK(!f.memory_reads[f.memory32?0:1] && !f.memory_writes[f.memory32?0:1]);
 puts("ISA PnP multi-memory descriptors, correct 24/32-bit bank, readback and restore PASS");
}
int main(int argc,char **argv)
{
 CHECK(argc==2);f.zero_checksum=!strcmp(argv[1],"zero-checksum");f.bad_resource=!strcmp(argv[1],"bad-resource");f.bad_serial=!strcmp(argv[1],"bad-serial");f.swallow=!strcmp(argv[1],"swallow");f.network515=!strcmp(argv[1],"net-3c515");f.network_ne=!strcmp(argv[1],"net-ne");f.network_swallow=!strcmp(argv[1],"net-swallow") || !strcmp(argv[1],"multimem-swallow");f.memory_case=!strncmp(argv[1],"multimem",8);f.memory32=f.memory_case && strcmp(argv[1],"multimem24");f.resource_case=!strcmp(argv[1],"resource-widths");setup();
 struct ac97_io io={0,io_read,io_write,now,sleep_ms};
 int scan=audiomore_pnp_scan(&io);
 CHECK(f.cards[1].cfg[0][0x30]==1 && f.cards[1].cfg[0][0x60]==3 && f.cards[1].cfg[0][0x61]==0xf8);
 if(f.bad_resource){CHECK(scan<0 && !f.activations);puts("ISA PnP resource checksum rejection PASS");return 0;}
 struct audiomore_pnp_assignment a;
 if(f.bad_serial){CHECK(!f.activations);CHECK(audiomore_pnp_assignment(&a)<0);puts("ISA PnP isolation checksum rejection PASS");return 0;}
 CHECK(!scan && f.assignments==2);
 if(f.resource_case) {channel_widths();return 0;}
 if(f.memory_case) {multi_memory();return 0;}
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
  /* The AWE logical device has three independent I/O descriptors. The
   * complete path must program and restore every descriptor, not fold
   * them into the first port window. */
  struct ciuki_isapnp_logical logical;CHECK(!audiomore_pnp_inventory_describe(1,&logical));
  struct ciuki_isapnp_assignment full={.index=1,.id_count=logical.id_count,.count=3};
  memcpy(full.ids,logical.ids,sizeof(full.ids));
  for(unsigned i=0;i<3;i++) {
   unsigned base=0x620+0x400*i;int h=registry_claim(RES_PORT,base,base+4,"ndis-multirange",false);CHECK(h>=0);
   gen_t g=registry_get(h)->generation;CHECK(!registry_activate(h,g));
   full.item[i]=(struct ciuki_isapnp_assigned){CIUKI_ISAPNP_IO,0,base,4,h,g};
  }
  u8 prior[256];memcpy(prior,f.cards[0].cfg[1],256);
  struct ciuki_isapnp_assignment bad=full;bad.item[1].generation++;
  CHECK(audiomore_pnp_inventory_configure(&bad)==-EBUSY && !memcmp(prior,f.cards[0].cfg[1],256));
  CHECK(!audiomore_pnp_inventory_configure(&full));
  CHECK(f.cards[0].cfg[1][0x60]==6 && f.cards[0].cfg[1][0x62]==10 && f.cards[0].cfg[1][0x64]==14);
  CHECK(audiomore_pnp_inventory_configure(&full)==-EBUSY);
  CHECK(!audiomore_pnp_inventory_restore(1) && !memcmp(prior,f.cards[0].cfg[1],256));
  for(unsigned i=0;i<full.count;i++) {
   CHECK(!registry_quiesce(full.item[i].claim,full.item[i].generation,multi_idle));
   CHECK(!registry_release(full.item[i].claim,full.item[i].generation));
  }
  puts("ISA PnP complete multi-range claim validation, activation and restore PASS");
 }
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
  if(!f.network_swallow) {
   /* A card active before the NDIS lease must not reactivate on orderly
    * Stop after the host has proved IRQ/DMA idle and detached its callback. */
   f.cards[1].cfg[1][0x30]=1;memcpy(saved,f.cards[1].cfg[1],256);
   CHECK(!audiomore_pnp_inventory_activate(&a,ph,pg,ih,ig,dh,dg));
   unsigned activations=f.activations;saved[0x30]=0;
   CHECK(!audiomore_pnp_inventory_restore_inactive(a.index));
   CHECK(f.activations==activations && !memcmp(saved,f.cards[1].cfg[1],256));
   struct ciuki_isapnp_logical stopped;
   CHECK(!audiomore_pnp_inventory_describe(a.index,&stopped) && !stopped.active && !stopped.leased);
   CHECK(f.cards[1].cfg[0][0x30]==1 && f.cards[1].cfg[0][0x61]==0xf8);
   puts("ISA PnP orderly inactive restoration preserves tuple without reactivation PASS");
  }
 }
 puts(f.swallow ? "ISA PnP configuration readback failure/rollback PASS" : "ISA PnP isolation, AWE card/logical IDs, claimed configuration, unrelated card preservation and rollback PASS");return 0;
}

#endif
