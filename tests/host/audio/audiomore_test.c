/* Independent port/MMIO fixtures for the pinned Linux v6.12 audio roots.
 * Numeric registers are intentionally independent from upstream headers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/audiomore/internal.h"
#include "../../../src/kernel/audio/midi_input.inc"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"audiomore FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
extern int crystal_host_backend_init(void);
extern void crystal_host_bridge(const struct pci_func *);
extern void crystal_host_backend_shutdown(void);
extern bool crystal_host_irq(void);
extern void crystal_host_reset_resources(void);
extern void crystal_host_external_reset(void);
static struct {
 u32 config[64],bridge_config[64],address,regs[0x40000/4];
 u8 mixer[256],ext[256],queue[16],index,command;
 unsigned head,count,reset,opl_index,opl_control;
 u16 codec[64];
 unsigned midi_off,valid_writes,last_read,id,frame,capture_frame,pins,unpins,maps,revokes,irqs,samples,acks;
 uint64_t tick;
 bool gone,stuck,no_progress,codec_stuck,bridge,bridge_swallow;
 bool rx_model,rx_ack;
 uint8_t rx[256];unsigned rx_head,rx_count,rx_empty;
} m;
static uint8_t rx_read(void) {
 if(m.rx_ack){m.rx_ack=false;return 0xfe;}
 if(!m.rx_count){m.rx_empty++;return 0xfe;} /* upstream trigger flushes 64 data reads */
 uint8_t byte=m.rx[m.rx_head++%sizeof(m.rx)];m.rx_count--;return byte;
}
static unsigned offset(unsigned old,unsigned recent){return m.id==1 ? old : recent;}
static unsigned fifo(void){return offset(0xf800,0x16100);}
static unsigned irq_source(void){return offset(0x12800,0x2a000);}
static unsigned stat(void){return offset(0x12808,0x2a008);}
static unsigned codec_ctrl(void){return offset(0x11984,0x29184);}
static unsigned codec_io(void){return offset(0x11988,0x29188);}
static unsigned midi_data(void){return offset(0x11000,0x28800);}
static unsigned dma_stat(void){return offset(0x105c0,0x27e00);}
static void queue(u8 v){CHECK(m.count<sizeof(m.queue));m.queue[(m.head+m.count++)%sizeof(m.queue)]=v;}
int audiomore_model_pin(struct mm_pin *p)
{
 CHECK(p->pages && p->generation && p->alignment==4);
 CHECK(p->address_mask==(m.id==0 ? 0xffffffu : UINT32_MAX));
 CHECK((uint64_t)p->first_pfn*PAGE_SIZE+p->pages*PAGE_SIZE-1<=p->address_mask);
 p->ticket=++m.pins;return 0;
}
int audiomore_model_unpin(struct mm_pin *p,u32 g)
{CHECK(p->ticket && p->generation==g);p->ticket=0;m.unpins++;return 0;}
void *audiomore_model_map(u32 phys,u32 bytes,bool uncached)
{CHECK(phys==0xe1000000 && bytes==4096 && uncached);m.maps++;return m.regs;}
void audiomore_model_revoke(void *ptr,u32 bytes)
{CHECK(ptr==m.regs && bytes==4096);m.revokes++;}
static u32 io_read(void *c,u16 p,unsigned w)
{
 (void)c;
 if(p==0x4d0 || p==0x4d1)return p==0x4d0 ? 0xf8 : 0xde;
 if(p==0xcfc){CHECK(w==4);if(m.bridge && ((m.address>>11)&31)==4)return m.bridge_config[(m.address&255)/4];if(((m.address>>11)&31)!=9)return (m.address&255)==0x60 ? 0x0b0b0b0b : 0;return m.config[(m.address&255)/4];}
 CHECK(!m.id && p>=0x1000 && p<0x1404);
 if(m.gone)return w==1 ? 255 : w==2 ? 65535 : UINT32_MAX;
 if(p==0x1300)return m.rx_model ? rx_read() : 0xfe;
 if(p==0x1301 && m.rx_model)return m.rx_count || m.rx_ack ? 0 : 0x80;
 if(p==0x1105)return m.mixer[m.index];
 if(p==0x110c)return 0;
 if(p==0x110e){m.regs[7]&=~0x10u;return m.count ? 0x80 : 0;}
 if(p==0x110a){CHECK(m.count);u8 v=m.queue[m.head++%sizeof(m.queue)];m.count--;return v;}
 if(p==0x1100)return m.opl_control==0x21 ? 0xc0 : 0;
 if(p==0x1004)return AUDIO_HW_BYTES-m.frame*4;
 if(p==0x1006)return m.regs[6];
 if(p==0x1007)return m.regs[7];
 if(p==0x1200)return audio_dma.capture.phys+m.capture_frame*4;
 if(p==0x1204)return AUDIO_HW_BYTES-m.capture_frame*4-1;
 if(p==0x120f)return m.regs[15];
 return 0;
}
static void io_write(void *c,u16 p,u32 v,unsigned w)
{
 (void)c;
 if(p==0xcf8){m.address=v;return;}
 if(p>=0xcfc && p<=0xcff) {
  unsigned at=(m.address&255)+p-0xcfc,shift=(at&3)*8;
  u32 mask=w==4 ? UINT32_MAX : ((1u<<(w*8))-1u)<<shift;
  bool bridge=m.bridge && ((m.address>>11)&31)==4;
  if(bridge && m.bridge_swallow && at==0x42)return;
  u32 *cfg=bridge ? m.bridge_config : m.config;
  cfg[at/4]=(cfg[at/4]&~mask)|((v<<shift)&mask);return;
 }
 CHECK(!m.id && p>=0x1000 && p<0x1404);
 if(p==0x1300){if(v==123)m.midi_off++;return;}
 if(p==0x1301 && m.rx_model && (v==0xff || v==0x3f)){m.rx_ack=true;return;}
 if(p==0x1104){m.index=v;return;}
 if(p==0x1105){m.mixer[m.index]=v;if(m.index==0x7a && !(v&0x80)){m.regs[7]&=~0x20u;m.acks++;}return;}
 if(p==0x1106){if(!v && m.reset==3)queue(0xaa);m.reset=v;return;}
 if(p==0x110c) {
  if(m.command==0xc0){queue(m.ext[v&255]);m.command=0;}
  else if(m.command){m.ext[m.command]=v;m.command=0;}
  else if(v==0xc0 || (v>=0xa0 && v<=0xbf))m.command=v;
  return;
 }
 if(p==0x1100){m.opl_index=v;return;}
 if(p==0x1101){if(m.opl_index==4)m.opl_control=v;return;}
 if(p==0x1000){CHECK(w==4);CHECK(v==audio_dma.phys);m.frame=0;return;}
 if(p==0x1006){if(!m.stuck || v)m.regs[6]=v;return;}
 if(p==0x1007){m.regs[7]=v;return;}
 if(p==0x1200){CHECK(v==audio_dma.capture.phys);m.capture_frame=0;return;}
 if(p==0x120f){m.regs[15]=v;return;}
}
static u32 mmio_read(void *c,unsigned o,unsigned w)
{
 (void)c;CHECK(o<0x40000 && (w==1 || w==4) && !(o&3));m.last_read=o;
 if(m.gone)return UINT32_MAX;
 if(o==codec_ctrl())return m.codec_stuck ? 0 : m.regs[o/4]|0x100;
 if(o==midi_data())return m.rx_model ? rx_read() : 0xfe;
 if(o==midi_data()+4 && m.rx_model)return m.rx_count || m.rx_ack ? 0 : 0x80;
 if(o==stat())return m.regs[irq_source()/4] ? 1 : 0;
 return m.regs[o/4];
}
static void mmio_write(void *c,unsigned o,u32 v,unsigned w)
{
 (void)c;CHECK(o<0x40000 && (w==1 || w==4) && !(o&3));
 if(o==midi_data() && w==1 && v==123)m.midi_off++;
 if(o==midi_data()+4 && m.rx_model && (v==0xff || v==0x3f)){m.rx_ack=true;return;}
 if(o==irq_source()){m.regs[o/4]&=~v;m.acks++;return;}
 if(o==codec_io()) {
  unsigned r=(v>>16)&0x7f;CHECK(!(r&1));
  if(v&0x800000)m.codec[r/2]=(r==0x26 ? (v&0xff00)|15 : v&65535);
  m.regs[o/4]=(v&0x7f0000)|m.codec[r/2];return;
 }
 if(o>=fifo() && o<fifo()+32*4 && m.stuck && !(v&0x10))return;
 if(o>=fifo() && o<fifo()+32*4 && (v&0x10))m.valid_writes++;
 m.regs[o/4]=v;
}
static uint64_t now(void *c){(void)c;return m.tick;}
static void sleep_ms(void *c,u32 ms)
{
 (void)c;m.tick+=ms;
 if(audio_dma.capture.running && audio_dma.capture.pcm) {
  for(unsigned n=0;n<8192;n++) {
   if(!m.id){unsigned at=(n*4+1)%AUDIO_HW_BYTES;u8 data[4]={0x34,0x12,0xcc,0xed};for(unsigned i=0;i<4;i++)((u8 *)audio_dma.capture.pcm)[(at+i)%AUDIO_HW_BYTES]=data[i];}
   else audio_dma.capture.pcm[n]=(struct audio_frame){0x1234,-0x1234};
  }
 }
 if(m.no_progress)return;
 if(!m.id) {
  if(m.regs[6]&0x0a) {m.frame=(m.frame+ms*48)%8192;m.regs[7]|=0x20;m.mixer[0x7a]|=0x80;m.samples+=ms*48;}
  if(m.ext[0xb8]&0xf) {
   m.capture_frame=(m.capture_frame+ms*48)%8192;
   if(audio_dma.capture.pcm) {
    unsigned at=(m.capture_frame*4+1)%AUDIO_HW_BYTES;
    u8 data[4]={0x34,0x12,0xcc,0xed};
    for(unsigned i=0;i<4;i++)((u8 *)audio_dma.capture.pcm)[(at+i)%AUDIO_HW_BYTES]=data[i];
   }
  }
 } else for(unsigned ch=0;ch<32;ch++)if(m.regs[(fifo()+ch*4)/4]&0x10) {
  unsigned pos=m.regs[(dma_stat()+ch*4)/4],bytes=((pos>>12)&3)*1024+(pos&1023);
  bytes=(bytes+ms*48*4)%4096;
  m.regs[(dma_stat()+ch*4)/4]=((bytes/1024)<<12)|(bytes&1023);
  m.regs[irq_source()/4]|=0x20;m.samples+=ms*48;
 }
}
static void setup(unsigned id)
{
 memset(&m,0,sizeof(m));m.id=id;
 memset(&audio_dma,0,sizeof(audio_dma));crystal_host_reset_resources();
 struct audio_dma_device *d=&audio_dma;
 for(unsigned i=0;i<8;i++)d->claims[i]=-1;
 d->pci=(struct pci_func){.dev=9,.vendor=id ? 0x12eb : 0x125d,.device=id ? id : 0x1969,.class_code=4,.subclass=1,.irq_pin=1,.irq_line=11,.revision=id==2?0xfe:0,.command=id?2:1,
  .bar={id?0xe1000000:0x1001,0x1101,0x1201,0x1301,0x1401}};
 CHECK(audiomore_match(&d->pci,&d->kind));
 d->name=id ? "vortex" : "solo1";d->ops=&audiomore_ops;d->command=d->pci.command;d->state.irq=11;
 d->io=(struct ac97_io){&m,io_read,io_write,now,sleep_ms};
 d->mmio_read=mmio_read;d->mmio_write=mmio_write;
 CHECK(!audiomore_resources(d));
 m.config[0]=(u32)d->pci.device<<16|d->pci.vendor;m.config[1]=d->command;
 m.codec[0x7c/2]=0x4144;m.codec[0x7e/2]=0x5348;m.codec[0x26/2]=15;m.codec[0x18/2]=0x8808;m.codec[2/2]=0x8000;
}
void audiomore_model_test(void)
{
 for(unsigned id=0;id<4;id++) {
  setup(id);
  int e=crystal_host_backend_init();
  if(e)fprintf(stderr,"audiomore id=%u init=%d error=%d reason=%s budget=%u\n",id,e,audiomore.error,audio_dma.reason?audio_dma.reason:"",audiomore.poll_budget);
  if(e)fprintf(stderr,"phys=%x pcm=%p mmio=%p maps=%u pins=%u touched=%u claims=%d,%d last=%x samples=%u tick=%llu validwrites=%u\n",audio_dma.phys,(void*)audio_dma.pcm,(void*)audio_dma.mmio,m.maps,m.pins,audio_dma.touched,audio_dma.claims[0],audio_dma.claims[1],m.last_read,m.samples,(unsigned long long)m.tick,m.valid_writes);
  CHECK(!e);CHECK(audio_dma.state.ready && m.samples);
  CHECK(!audio_dma.ops->mute(&audio_dma,false));
  CHECK(audiomore_midi_ready(&audio_dma));CHECK(!audiomore_midi_open(&audio_dma,&m));
  CHECK(!audiomore_midi_write(&audio_dma,&m,0x90));CHECK(!audiomore_midi_write(&audio_dma,&m,60));CHECK(!audiomore_midi_write(&audio_dma,&m,100));
  audiomore_midi_close(&audio_dma,&m);CHECK(m.midi_off==16);
  m.rx_model=true;
  struct ciuki_midi_input rx={.version=1,.size=sizeof(rx),.action=CIUKI_MIDI_INPUT_ENUM};
  CHECK(!midi_input_control(&m,&rx) && rx.device==1);
  rx.action=CIUKI_MIDI_INPUT_OPEN;CHECK(!midi_input_control(&m,&rx));
  CHECK(midi_input_control(&m,&rx)==-EBUSY);
  memset(m.rx,0x55,sizeof(m.rx));m.rx_count=sizeof(m.rx);m.rx_head=0;
  rx.action=CIUKI_MIDI_INPUT_START;CHECK(!midi_input_control(&m,&rx));
  CHECK(!m.rx_count); /* more than one copied batch is flushed at Start */
  const uint8_t input[]={0x90,60,0xf8,100,0xf7};memcpy(m.rx,input,sizeof(input));m.rx_count=sizeof(input);m.rx_head=0;
  unsigned empty_reads=m.rx_empty;
  rx.action=CIUKI_MIDI_INPUT_READ;CHECK(!midi_input_control(&m,&rx));
  CHECK(rx.count==sizeof(input) && !memcmp(rx.data,input,sizeof(input)) && !m.rx_count && m.rx_empty==empty_reads);
  rx=(struct ciuki_midi_input){.version=1,.size=sizeof(rx),.action=CIUKI_MIDI_INPUT_READ,.device=1};
  CHECK(!midi_input_control(&m,&rx) && !rx.count);
  CHECK(midi_input_control(&rx,&rx)==-EACCES);
  CHECK(!audio_backend_suspend() && audio_dma.midi_input_suspended && audio_dma.midi_input_owner==&m);
  CHECK(!audio_backend_resume() && !audio_dma.midi_input_suspended && audio_dma.midi_input_started);
  memcpy(m.rx,input,sizeof(input));m.rx_count=sizeof(input);m.rx_head=0;
  CHECK(!midi_input_control(&m,&rx) && rx.count==sizeof(input) && !memcmp(rx.data,input,sizeof(input)));
  rx=(struct ciuki_midi_input){.version=1,.size=sizeof(rx),.action=CIUKI_MIDI_INPUT_CLOSE,.device=1};
  CHECK(!audio_backend_suspend());CHECK(!midi_input_control(&m,&rx));
  CHECK(!audio_backend_resume() && !audio_dma.midi_input_owner && !audio_dma.midi_input_suspended);
  rx.action=CIUKI_MIDI_INPUT_OPEN;CHECK(!midi_input_control(&m,&rx));
  rx.action=CIUKI_MIDI_INPUT_CLOSE;CHECK(!midi_input_control(&m,&rx));
  CHECK(!audio_dma.midi_input_owner);m.rx_model=false;
  printf("PASS fx-w32gaps Round 2 MPU-401 input model %u: upstream RX_EMPTY, UART bytes, independent ownership, bounded empty read, suspend/resume and close during sleep\n",id);
  struct audio_frame period[AUDIO_QUANTUM];for(unsigned i=0;i<AUDIO_QUANTUM;i++)period[i]=(struct audio_frame){123,-456};
  for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,period));
  CHECK(!audio_dma_start(&audio_dma));sleep_ms(&m,6);
  CHECK(crystal_host_irq());CHECK(!audio_dma_progress(&audio_dma));CHECK(audio_dma.state.fetched>=AUDIO_QUANTUM);
  CHECK(!audio_dma_stop(&audio_dma));
  for(unsigned reopen=0;reopen<2;reopen++) {
   unsigned generation=0;int capture=audio_capture_open(&audio_dma,&generation);
   if(capture)fprintf(stderr,"capture id=%u result=%d error=%d\n",id,capture,audiomore.error);
   CHECK(!capture && generation);
   if(!id && !reopen)for(unsigned poll=0;poll<33000;poll++){unsigned position;CHECK(!audio_dma.capture_ops->cursor(&audio_dma,&position));}

   CHECK(!audio_capture_source(&audio_dma,generation,CIUKI_CAPTURE_MIC));
   CHECK(!audio_capture_source(&audio_dma,generation,CIUKI_CAPTURE_LINE));
   sleep_ms(&m,6);CHECK(crystal_host_irq());
   struct audio_frame input[16];CHECK(audio_capture_read(&audio_dma,generation,input,16)==16);
   CHECK(input[0].left==0x1234 && input[0].right==-0x1234);
   if(!id){struct audio_frame last=audio_dma.capture_ops->sample(&audio_dma,8191);CHECK(last.left==0x1234 && last.right==-0x1234);}
   CHECK(!audio_capture_close(&audio_dma,generation));
  }
  CHECK(!audiomore_power_save(&audio_dma));CHECK(!audio_dma.ops->prepare(&audio_dma));CHECK(!audio_dma_prove(&audio_dma));
  m.gone=true;CHECK(!audio_dma.ops->ack(&audio_dma));m.gone=false;
  for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,period));CHECK(!audio_dma_start(&audio_dma));
  unsigned unpins=m.unpins,revokes=m.revokes;m.stuck=true;crystal_host_backend_shutdown();
  CHECK(audio_dma.state.quarantine && audiomore.owner==&audio_dma && m.unpins==unpins && m.revokes==revokes);
  /* A test-owned cold reset is the only way past permanent quarantine. */
  m.stuck=false;m.regs[6]=m.ext[0xb8]=0;
  if(id)for(unsigned channel=0;channel<32;channel++)m.regs[(fifo()+channel*4)/4]&=~0x10u;
  crystal_host_external_reset();crystal_host_backend_shutdown();
  CHECK(!audio_dma.state.quarantine && !audiomore.owner && m.pins==m.unpins && m.maps==m.revokes);
  if(id) {
   for(unsigned chip=0;chip<3;chip++) {
    setup(id);m.bridge=true;
    static const unsigned vendor[]={0x1106,0x1106,0x1022},device[]={0x8305,0x8598,0x7007};
    struct pci_func bridge={.dev=4,.vendor=vendor[chip],.device=device[chip],.class_code=6,.subclass=4,.header_type=1};crystal_host_bridge(&bridge);
    m.bridge_config[0]=(u32)bridge.device<<16|bridge.vendor;m.bridge_config[0x40/4]=0x00a50000;
    CHECK(!crystal_host_backend_init());CHECK(((m.bridge_config[0x40/4]>>16)&255)==0xb5);
    m.bridge_config[0x40/4]|=1u<<17; /* unrelated bridge bit changes while live */
    crystal_host_backend_shutdown();CHECK(((m.bridge_config[0x40/4]>>16)&255)==0xa7);
    CHECK(!audiomore.owner && m.pins==m.unpins && m.maps==m.revokes);
   }
  }
  if(id) {
   setup(id);m.bridge=true;m.bridge_swallow=true;
   struct pci_func bridge={.dev=4,.vendor=0x1106,.device=0x8305,.class_code=6,.subclass=4,.header_type=1};crystal_host_bridge(&bridge);
   m.bridge_config[0]=0x83051106;m.bridge_config[0x40/4]=0x00a50000;
   CHECK(crystal_host_backend_init()<0);CHECK(!audio_dma.state.quarantine && !audiomore.owner && m.pins==m.unpins && m.maps==m.revokes);
   CHECK(m.bridge_config[0x40/4]==0x00a50000);
  }
  setup(id);m.no_progress=true;CHECK(crystal_host_backend_init()<0);
  CHECK(!audio_dma.state.quarantine && !audiomore.owner && m.pins==m.unpins && m.maps==m.revokes);
 }
 puts("audiomore PCI upstream models PASS: Solo-1 + AU8820/AU8830/AU8810 create, playback/capture/reopen, mixer, own/absent IRQ, MPU MIDI, PM/rebind, stop/quarantine, silent-proof rejection/release");
}
