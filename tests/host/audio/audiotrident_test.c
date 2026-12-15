/* Independent numeric PCI/port/DMA model. The production backend invokes the
 * complete upstream drivers; no hardware helper is mocked or reimplemented. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/audiotrident/internal.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"AudioTrident FAIL %s:%d: %s (chip=%04x:%04x reason=%s)\n",__FILE__,__LINE__,#x,audio_dma.pci.vendor,audio_dma.pci.device,audio_dma.reason?audio_dma.reason:"none");exit(1);}}while(0)
extern int crystal_host_backend_init(void);
extern void crystal_host_backend_shutdown(void);
extern bool crystal_host_irq(void);
extern void isodevices_audio_mix(struct audio_frame *);
extern void crystal_host_reset_resources(void);
extern void crystal_host_external_reset(void);
#define BASE 0xe000u
struct at_model {
    u32 cfg[64],address,reg[64],voices[64][8],active[2],pending[2],page[16][4];
    u16 codec[2][64],src[128];
    u32 src_state,codec_result;
    unsigned selected,mempage,window_reads,pins,unpins,samples,captured,acks,writes,src_writes,magic,reset_writes,uart_count;
    u8 uart[512];
    u8 uart_rx[128];unsigned uart_rx_head,uart_rx_count,uart_rx_reads;
    bool uart_rx_stuck;
    unsigned capture_frame;
    uint64_t tick;
    bool ens,nx,sis,window,gone,d3,codec_busy,no_progress,stop_stuck,master_stuck,tlb_stuck,restore_stuck;
};
static struct at_model m;
int audiotrident_model_pin(struct mm_pin *p)
{
    CHECK(p->pages && p->generation && p->alignment && !p->boundary);
    CHECK(p->address_mask==0x3fffffff || p->address_mask==UINT32_MAX);
    CHECK((uint64_t)p->first_pfn*PAGE_SIZE+p->pages*PAGE_SIZE-1<=p->address_mask);
    p->ticket=++m.pins;return 0;
}
int audiotrident_model_unpin(struct mm_pin *p,u32 g)
{CHECK(p->ticket && p->generation==g);m.unpins++;p->ticket=0;return 0;}
static u32 mask(unsigned w) {return w==4 ? UINT32_MAX : (1u<<(w*8))-1;}
static u32 read_io(void *cookie,u16 port,unsigned w)
{
    (void)cookie;if(port==0x4d0 || port==0x4d1)return 255;
    if(port==0xcfc)return m.cfg[(m.address&255)/4];
    CHECK(port>=BASE && port+w<=BASE+audio_dma.bytes);unsigned o=port-BASE;
    if(m.gone)return mask(w);
    if(m.ens) {
        if(o==4 && (m.uart_rx_count || m.uart_rx_stuck))return m.reg[1]|0x80000008u;
        if(o==8 && m.uart_rx_stuck){m.uart_rx_reads++;return 0x55;}
        if(o==8 && m.uart_rx_count){u8 byte=m.uart_rx[m.uart_rx_head++%sizeof(m.uart_rx)];m.uart_rx_count--;return byte;}
        if(o==4 && m.codec_busy && audio_dma.kind==AUDIO_ES1370)return m.reg[1]|0x400;
        if(o==9)return 2|(m.uart_rx_count || m.uart_rx_stuck ? 1 : 0);
        if(o>=0x30)return m.page[m.mempage][(o-0x30)/4];
        if(o==0x10 && audio_dma.kind==AUDIO_ES1371) {
            if(m.codec_busy)return 1u<<23;
            return m.src_state | (m.window && m.window_reads++ ? 0x10000 : 0);
        }
        if(o==0x14)return m.codec_busy ? 1u<<30 : m.codec_result;
    }else {
        if(o==0x80 || o==0xb4)return m.active[o==0xb4];
        if(o==0x98 || o==0xd8)return m.pending[o==0xd8];
        if(o==0xb0)return m.reg[o/4]|((m.pending[0] || m.pending[1]) ? 0x20 : 0);
        if(o==0xc8)return (u32)(m.tick*48);
        if(o==0xc0 && w==2)return 16383-m.capture_frame*2;
        if(o>=0xe0)return (m.voices[m.selected][(o-0xe0)/4]>>((o&3)*8))&mask(w);
        if(m.codec_busy && (o==0x40 || o==0x44 || o==0x48))return m.nx ? 0xc00 : 0x8000;
    }
    return (m.reg[o/4]>>((o&3)*8))&mask(w);
}
static void write_io(void *cookie,u16 port,u32 v,unsigned w)
{
    (void)cookie;if(port==0xcf8){m.address=v;return;}
    if(port>=0xcfc && port<=0xcff) {
        unsigned o=(m.address&255)+port-0xcfc,sh=(o&3)*8;
        if(m.master_stuck && o==4 && !(v&4))return;
        if(m.restore_stuck && o==0x40 && v==0x100)return;
        m.cfg[o/4]=(m.cfg[o/4]&~(mask(w)<<sh))|((v&mask(w))<<sh);
        if(o==0x46 && v)m.reset_writes++;
        return;
    }
    CHECK(port>=BASE && port+w<=BASE+audio_dma.bytes);unsigned o=port-BASE;m.writes++;
    if(m.ens) {
        if(o==0x0c){m.mempage=v&15;return;}
        if(o>=0x30){m.page[m.mempage][(o-0x30)/4]=v;return;}
        if(o==0x10) {
            if(audio_dma.kind==AUDIO_ES1370){m.codec[0][(v>>8)&63]=v&255;return;}
            if(v&(1u<<24)){m.src[(v>>25)&127]=v&0xffff;m.src_writes++;}
            m.src_state=v&0xfff8ffffu;m.window=(v&0x10000)!=0;m.window_reads=0;
            if(m.window)m.src_state=(v&0xfffeffffu)|m.src[(v>>25)&127];
            return;
        }
        if(o==0x14) {
            unsigned r=(v>>16)&0x7f;
            if(audio_dma.pci.vendor==0x1102 && v&(1u<<26))m.magic++;
            if(v&(1u<<23))m.codec_result=0x80000000u|r<<16|m.codec[0][r/2];
            else {if(r)m.codec[0][r/2]=(u16)v|(r==0x26 ? 15 : 0);m.codec_result=0;}
            return;
        }
        if(o==0 && m.stop_stuck)v|=m.reg[0]&0x70;
        if(o==0x20) {if(!(v&0x200)){m.reg[1]&=~2u;m.acks++;}if(!(v&0x400))m.reg[1]&=~1u;if(!(m.reg[1]&15))m.reg[1]&=~0x80000000u;}
        if(o==8){CHECK(m.uart_count<sizeof(m.uart));m.uart[m.uart_count++]=(u8)v;return;}
        if(o==9 || o==0xa)return;
    }else {
        unsigned rp=m.sis ? 0x44 : m.nx ? 0x48 : 0x44,wp=m.sis ? 0x40 : m.nx ? 0x44 : 0x40;
        if(o==rp || o==wp || (m.nx && o==0x4c)) {
            unsigned r=v&0x7e,num=m.sis ? !!(v&0x80) : m.nx ? !!(v&0x100) : 0;
            if(o==wp)m.codec[num][r/2]=(u16)(v>>16)|(r==0x26 ? 15 : 0);
            m.reg[o/4]=o==wp ? r : (u32)m.codec[num][r/2]<<16|r;
            return;
        }
        if(o==0xa0 && w==1){m.selected=v&63;return;}
        if(o>=0xe0){unsigned sh=(o&3)*8;u32 *a=&m.voices[m.selected][(o-0xe0)/4];*a=(*a&~(mask(w)<<sh))|(v<<sh);return;}
        if(o==0x80 || o==0xb4){m.active[o==0xb4]|=v;return;}
        if(o==0x84 || o==0xb8){if(!m.stop_stuck)m.active[o==0xb8]&=~v;return;}
        if(o==0x98 || o==0xd8){m.pending[o==0xd8]&=~v;m.acks++;return;}
        if(o==0x6c && !v && m.tlb_stuck)return;
        if(o==0xc4 && !v && m.stop_stuck)return;
        if(o==0xc0)m.capture_frame=0;
    }
    unsigned sh=(o&3)*8;m.reg[o/4]=(m.reg[o/4]&~(mask(w)<<sh))|((v&mask(w))<<sh);
    if(!m.ens) {
        if((!m.nx && !m.sis && o==0x48) || (m.nx && o==0x40))m.reg[o/4]|=m.nx ? 8 : 0x10;
        if(m.sis && o==0x48)m.reg[o/4]|=0x03000000;
    }
}
static void transfer(u32 phys,unsigned old,unsigned frames,unsigned ring,bool capture,bool extra)
{
    CHECK(m.cfg[1]&4);CHECK(phys && phys<=0x3fffffff-ring*4+1);
    struct audio_frame *pcm=P2V(phys);
    for(unsigned i=0;i<frames;i++) {
        unsigned at=(old+i)%ring;
        if(capture){pcm[at]=(struct audio_frame){4321,-1234};m.captured++;}
        else if(!extra && !audio_dma.proving && m.samples<768) {
            CHECK(pcm[at].left==1234 && pcm[at].right==-2345);m.samples++;
        }
    }
}
static void step(unsigned ms)
{
    m.tick+=ms;if(m.no_progress)return;unsigned frames=audio_dma.kind==AUDIO_ES1370 ? ms*441/10 : ms*48;
    if(m.ens) {
        const unsigned pages[2]={12,13},adr[2]={2,0},sz[2]={3,1},bits[2]={32,16},ien[2]={512,1024};
        for(unsigned s=0;s<2;s++)if(m.reg[0]&bits[s]) {
            u32 *size=&m.page[pages[s]][sz[s]];unsigned ring=(*size&65535)+1,old=*size>>16;
            CHECK(ring==8192);transfer(m.page[pages[s]][adr[s]],old,frames,ring,s,false);
            *size=(*size&65535)|((old+frames)%ring)<<16;
            if(m.reg[0x20/4]&ien[s])m.reg[1]|=0x80000000u|(s ? 1 : 2);
        }
    }else {
        for(unsigned ch=32;ch<64;ch++)if(m.active[1]&(1u<<(ch&31))) {
            u32 *v=m.voices[ch];unsigned ring=m.nx ? (v[2]&0xffffff)+1 : (v[2]>>16)+1;
            unsigned old=m.nx ? v[0]&0xffffff : v[0]>>16;
            u32 phys=v[1];bool extra=m.sis ? (v[4]&0x3ff)==0x3ff : (v[4]>>16&255)==255;
            if(m.nx && (m.reg[0x6c/4]&1)) {
                u32 *tlb=P2V(m.reg[0x6c/4]&~0x3fffu);phys=tlb[phys/PAGE_SIZE]+(phys&(PAGE_SIZE-1));
            }
            bool capture=m.sis && !(v[3]&0xc000);
            transfer(phys,old,frames,ring,capture,extra);
            unsigned pos=(old+frames)%ring;
            v[0]=m.nx ? (v[0]&0xff000000)|pos : (v[0]&65535)|pos<<16;
            if(m.reg[0xdc/4]&(1u<<(ch&31)))m.pending[1]|=1u<<(ch&31);
        }
        if(m.reg[0xc4/4]&255) {
            transfer(m.reg[0],m.capture_frame,frames,8192,true,false);m.capture_frame=(m.capture_frame+frames)%8192;
        }
    }
}
static uint64_t now(void *c) {(void)c;return m.tick;}
static void sleep_ms(void *c,u32 ms) {(void)c;step(ms);}
static void setup(u16 vendor,u16 device,u8 rev)
{
    memset(&m,0,sizeof(m));memset(&audio_dma,0,sizeof(audio_dma));crystal_host_reset_resources();
    struct audio_dma_device *d=&audio_dma;
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    d->pci=(struct pci_func){.dev=9,.vendor=vendor,.device=device,.revision=rev,.class_code=4,.subclass=1,
        .irq_pin=1,.irq_line=11,.bar={BASE|1},.command=1};
    m.ens=vendor==0x1274 || vendor==0x1102;m.nx=device==0x2001;m.sis=vendor==0x1039;
    CHECK(m.ens ? es137x_match(&d->pci,&d->kind) : trident_match(&d->pci,&d->kind));
    d->ops=m.ens ? &es137x_ops : &trident_ops;d->name=m.ens ? "es137x" : "trident";
    d->bytes=m.ens ? 64 : 256;d->base=BASE;d->command=1;d->state.irq=11;
    d->io=(struct ac97_io){&m,read_io,write_io,now,sleep_ms};
    m.cfg[1]=1;m.cfg[0x40/4]=0x100;m.cfg[0x44/4]=0;
    for(unsigned n=0;n<2;n++) {
        m.codec[n][0x7c/2]=0x4144;m.codec[n][0x7e/2]=0x5348;m.codec[n][0x26/2]=15;
        m.codec[n][2/2]=0x8000;m.codec[n][0x18/2]=0x8808;m.codec[n][0x1a/2]=0x0303;m.codec[n][0x1c/2]=0x8000;
    }
    if(!m.ens)m.reg[(m.nx ? 0x40 : 0x48)/4]=m.nx ? 8 : m.sis ? 0x03000000 : 0x10;
}
static void play(void)
{
    struct audio_frame pcm[AUDIO_QUANTUM];isodevices_audio_mix(pcm);
    for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,pcm));
    CHECK(!audio_dma_start(&audio_dma));
}
void audiotrident_model_test(void)
{
    extern int at_buffers_reserve(void);
    CHECK(!at_buffers_reserve());
    const struct {u16 vendor,device;u8 rev;} chips[]={
        {0x1023,0x2000,0},{0x1023,0x2001,0},{0x1039,0x7018,0},{0x1274,0x5000,0},
        {0x1274,0x1371,0},{0x1274,0x1371,4},{0x1274,0x1371,6},{0x1274,0x1371,7},
        {0x1274,0x1371,8},{0x1274,0x1371,9},{0x1274,0x5880,2},{0x1274,0x5880,3},
        {0x1274,0x5880,4},{0x1102,0x8938,0}};
    const unsigned vendors[]={0x1023,0x1039,0x1274,0x1102,0xffff};
    for(unsigned v=0;v<ARRAY_SIZE(vendors);v++)for(unsigned dev=0;dev<65536;dev++) {
        struct pci_func p={.vendor=vendors[v],.device=dev,.class_code=4,.subclass=1};
        enum audio_backend_kind k=0;
        bool tr=(p.vendor==0x1023 && (dev==0x2000 || dev==0x2001)) || (p.vendor==0x1039 && dev==0x7018);
        bool es=(p.vendor==0x1274 && (dev==0x5000 || dev==0x1371 || dev==0x5880)) || (p.vendor==0x1102 && dev==0x8938);
        CHECK(trident_match(&p,&k)==tr);CHECK(es137x_match(&p,&k)==es);
    }
    for(unsigned chip=0;chip<ARRAY_SIZE(chips);chip++) {
        for(unsigned rev=0;rev<256;rev++) {
            struct pci_func p={.vendor=chips[chip].vendor,.device=chips[chip].device,.revision=rev,.class_code=4,.subclass=1};
            enum audio_backend_kind k=0;CHECK(trident_match(&p,&k) || es137x_match(&p,&k));
        }
        setup(chips[chip].vendor,chips[chip].device,chips[chip].rev);
        int e=crystal_host_backend_init();
        if(e)fprintf(stderr,"init error=%d adapter=%d tick=%llu\n",e,at_context(&audio_dma)?at_context(&audio_dma)->error:0,(unsigned long long)m.tick);
        if(e)fprintf(stderr,"ctrl=%x serial=%x DAC2=%x:%x page=%u\n",m.reg[0],m.reg[8],m.page[12][2],m.page[12][3],m.mempage);
        CHECK(!e && audio_dma.state.ready && !audio_dma.state.quarantine);
        struct at_context *c=at_context(&audio_dma);CHECK(c && c->stream[0] && c->stream[1]);
        m.pending[0]=m.pending[1]=0;m.reg[1]&=~0x80000007u;
        CHECK(!audio_dma.ops->ack(&audio_dma));play();step(6);
        CHECK(!audio_dma_progress(&audio_dma) && audio_dma.state.retired>=1 && m.samples>=256);
        unsigned acks=m.acks;CHECK(crystal_host_irq() && m.acks>acks && c->stream[0]->runtime->elapsed);
        CHECK(!audio_dma.ops->ack(&audio_dma));
        if(m.nx)CHECK(m.reg[0x6c/4]&1);
        if(!m.ens)CHECK(m.reset_writes);
        if(audio_dma.kind==AUDIO_ES1371)CHECK(m.src_writes>=138);
        if(audio_dma.kind==AUDIO_ES1370)CHECK((m.reg[0]>>16&8191)==30 && audio_dma.state.rate==44100);
        if(chips[chip].vendor==0x1102)CHECK(m.magic);
        if(chips[chip].device==0x5880 || chips[chip].rev==7 || chips[chip].rev==8)CHECK(m.reg[1]&(1u<<29));
        u32 token=0;CHECK(!audio_capture_open(&audio_dma,&token));step(10);
        struct audio_frame captured[256];int got=audio_capture_read(&audio_dma,token,captured,256);
        CHECK(got>0 && m.captured);for(int i=0;i<got;i++)CHECK(captured[i].left==4321 && captured[i].right==-1234);
        CHECK(!audio_capture_close(&audio_dma,token));
        CHECK(!audio_capture_open(&audio_dma,&token));step(6);CHECK(!audio_capture_close(&audio_dma,token));
        if(m.ens) {
            unsigned owner=0;CHECK(!es137x_midi_open(&audio_dma,&owner));CHECK(!es137x_midi_write(&audio_dma,&owner,0x90));
            CHECK(es137x_midi_input_ready(&audio_dma) && !es137x_midi_input_open(&audio_dma,&m));
            CHECK(m.uart_count==1 && m.uart[0]==0x90);es137x_midi_close(&audio_dma,&owner);CHECK(m.uart_count==97);
            const uint8_t note[]={0x90,60,100};memcpy(m.uart_rx,note,sizeof(note));m.uart_rx_count=sizeof(note);m.uart_rx_head=0;
            uint8_t input[8];CHECK(es137x_midi_input_read(&audio_dma,&m,input,sizeof(input))==3 && !memcmp(input,note,3));
            CHECK(!es137x_midi_input_read(&audio_dma,&m,input,sizeof(input)));
            m.uart_rx_stuck=true;unsigned reads=m.uart_rx_reads;uint8_t flood[128];
            CHECK(es137x_midi_input_read(&audio_dma,&m,flood,sizeof(flood))==128 && m.uart_rx_reads-reads==128);
            m.uart_rx_stuck=false;m.gone=true;
            CHECK(es137x_midi_input_read(&audio_dma,&m,input,sizeof(input))==-ENODEV);m.gone=false;
            puts("PASS fx-w32gaps Round 2 AudioPCI UART input: IRQ/RX-ready, full duplex, copied bytes and close");
        }
        CHECK(!audio_capture_open(&audio_dma,&token));
        CHECK(!audio_backend_suspend() && !audio_backend_resume() && audio_dma.state.ready && audio_dma.capture.running);
        if(m.ens) {
            const uint8_t note[]={0x90,62,99};uint8_t input[8];
            CHECK(audio_dma.midi_input_owner==&m && !audio_dma.midi_input_suspended);
            memcpy(m.uart_rx,note,sizeof(note));m.uart_rx_count=sizeof(note);m.uart_rx_head=0;
            CHECK(es137x_midi_input_read(&audio_dma,&m,input,sizeof(input))==3 && !memcmp(input,note,3));
            CHECK(!audio_backend_suspend() && audio_dma.midi_input_suspended);
            es137x_midi_input_close(&audio_dma,&m);
            CHECK(!audio_backend_resume() && !audio_dma.midi_input_owner && !audio_dma.midi_input_suspended);
            CHECK(!es137x_midi_input_open(&audio_dma,&m)); /* shutdown must close a live input */
        }
        step(6);CHECK(audio_capture_read(&audio_dma,token,captured,256)>0);CHECK(!audio_capture_close(&audio_dma,token));
        crystal_host_backend_shutdown();CHECK(!audio_dma.phys && !audio_dma.state.quarantine && !at_context(&audio_dma));
        CHECK(!audio_dma.midi_input_owner && !audio_dma.midi_input_suspended);
        CHECK(m.pins==m.unpins && !(m.cfg[1]&4));
    }
    /* Failure never writes a non-D0 or absent function, or frees uncertain DMA. */
    for(unsigned chip=0;chip<5;chip++) {
        setup(chips[chip].vendor,chips[chip].device,0);m.gone=true;
        CHECK(crystal_host_backend_init()<0 && !m.writes && !audio_dma.phys);
        setup(chips[chip].vendor,chips[chip].device,0);m.cfg[1]|=1u<<20;m.cfg[0x34/4]=0x50;m.cfg[0x50/4]=1;m.cfg[0x54/4]=3;
        CHECK(crystal_host_backend_init()<0 && !m.writes && !audio_dma.phys);
        setup(chips[chip].vendor,chips[chip].device,0);m.codec_busy=true;
        CHECK(crystal_host_backend_init()<0 && !audio_dma.state.ready && !audio_dma.phys);
        setup(chips[chip].vendor,chips[chip].device,0);m.no_progress=true;
        CHECK(crystal_host_backend_init()<0 && !audio_dma.state.ready && !audio_dma.phys);
        setup(chips[chip].vendor,chips[chip].device,0);CHECK(!crystal_host_backend_init());play();m.stop_stuck=true;
        unsigned pins=m.unpins;crystal_host_backend_shutdown();
        CHECK(audio_dma.state.quarantine && audio_dma.phys && at_context(&audio_dma) && m.unpins==pins);
        crystal_host_backend_shutdown();CHECK(m.unpins==pins);
        m.stop_stuck=false;crystal_host_external_reset();crystal_host_backend_shutdown();
        CHECK(!audio_dma.phys && !at_context(&audio_dma) && m.pins==m.unpins);
    }
    for(unsigned fault=0;fault<3;fault++) {
        setup(0x1023,0x2001,0);CHECK(!crystal_host_backend_init());
        if(fault==0)m.tlb_stuck=true;
        if(fault==1)m.master_stuck=true;
        if(fault==2)m.restore_stuck=true;
        unsigned unpins=m.unpins;crystal_host_backend_shutdown();
        CHECK(audio_dma.state.quarantine && audio_dma.phys && at_context(&audio_dma));
        if(fault<2)CHECK(m.unpins==unpins);
        m.tlb_stuck=m.master_stuck=m.restore_stuck=false;
        crystal_host_external_reset();crystal_host_backend_shutdown();
        CHECK(!audio_dma.phys && !at_context(&audio_dma) && m.pins==m.unpins);
    }
    setup(0x1039,0x7018,0);memset(m.codec[1],0,sizeof(m.codec[1]));
    CHECK(!crystal_host_backend_init());crystal_host_backend_shutdown();CHECK(!audio_dma.phys);
    puts("Trident/SiS7018/ES1370/ES1371/CT5880/EV1938 upstream register/DMA model PASS");
}
