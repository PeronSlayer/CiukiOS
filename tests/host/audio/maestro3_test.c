/* Independent numeric register/DSP-memory/DMA model of the ESS Maestro3 and
 * Allegro, executing the unmodified Linux v6.12 maestro3.c through the native
 * glue and the production backend (claims, pins, prove, capture, shutdown).
 * Register numbers follow the ES1988/ES1998 port map used by Linux. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/maestro3/internal.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"Maestro3 FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
extern int crystal_host_backend_init(void);
extern void crystal_host_backend_shutdown(void);
extern bool crystal_host_irq(void);
extern void crystal_host_reset_resources(void);
extern void crystal_host_external_reset(void);
#define BASE 0xe800u
enum { CODE_WORDS=0x0c00, DATA_FIRST=0x1000, DATA_WORDS=0x1c00 };
struct model {
    u32 config[64],address;
    u16 code[CODE_WORDS],data[DATA_WORDS],codec[64];
    u16 index,type,codec_latch,codec_result,host_int_ctrl,ring[4],gpio[3];
    u8 regs8[256];
    uint64_t tick;
    unsigned pins,unpins,samples,captured,timer_irqs,acks,master_writes,writes,frames[3];
    bool gone,codec_busy,no_progress,stop_stuck,halt_stuck,config_stuck,d3,cursor_wild;
};
static struct model m;
int maestro3_model_pin(struct mm_pin *pin)
{
    CHECK(pin->generation && pin->pages && pin->address_mask==0x0fffffffu && pin->alignment==4);
    CHECK((uint64_t)pin->first_pfn*PAGE_SIZE+pin->pages*PAGE_SIZE-1<=pin->address_mask);
    pin->ticket=++m.pins;return 0;
}
int maestro3_model_unpin(struct mm_pin *pin,uint32_t generation)
{CHECK(pin->ticket && pin->generation==generation);pin->ticket=0;m.unpins++;return 0;}
static u16 *dsp_word(u16 type,u16 index)
{
    if(type==2){CHECK(index<CODE_WORDS);return &m.code[index];}
    CHECK(type==3 && index>=DATA_FIRST && index<DATA_FIRST+DATA_WORDS);
    return &m.data[index-DATA_FIRST];
}
static u16 kdata(unsigned address) {return m.data[address-DATA_FIRST];}
static u32 io_read(void *cookie,u16 port,unsigned width)
{
    (void)cookie;
    if(port==0x4d0 || port==0x4d1)return port==0x4d0 ? 0xf8 : 0xde;
    if(port==0xcfc){CHECK(width==4);return m.config[(m.address&255)/4];}
    CHECK(port>=BASE && port<BASE+256);
    unsigned off=port-BASE;
    if(m.gone)return width==1 ? 0xff : 0xffff;
    switch(off) {
    case 0x18: CHECK(width==2);return m.host_int_ctrl;
    case 0x30: CHECK(width==1);return m.codec_busy ? 1 : 0;
    case 0x32: CHECK(width==2);return m.codec_result;
    case 0x36: case 0x38: case 0x3a: case 0x3c: CHECK(width==2);return m.ring[(off-0x36)/2];
    case 0x60: case 0x64: case 0x68: CHECK(width==2);return m.gpio[(off-0x60)/4];
    case 0x84: CHECK(width==2);return *dsp_word(m.type,m.index);
    default: CHECK(width==1);return m.regs8[off];
    }
}
static void io_write(void *cookie,u16 port,u32 v,unsigned width)
{
    (void)cookie;
    if(port==0xcf8){m.address=v;return;}
    if(port>=0xcfc && port<=0xcff) {
        unsigned off=(m.address&255)+port-0xcfc,shift=(off&3)*8;
        if(m.config_stuck && (off&~3u)==0x40)return;
        u32 mask=width==4 ? UINT32_MAX : ((1u<<(width*8))-1)<<shift;
        m.config[off/4]=(m.config[off/4]&~mask)|((v<<shift)&mask);return;
    }
    CHECK(port>=BASE && port<BASE+256);
    unsigned off=port-BASE;m.writes++;
    switch(off) {
    case 0x18: CHECK(width==2);m.host_int_ctrl=v;return;
    case 0x1a: CHECK(width==1);m.regs8[0x1a]&=~v;m.acks++;return; /* write-one-to-clear */
    case 0x30:
        CHECK(width==1);
        if(v&0x80)m.codec_result=m.codec[(v&0x7f)/2];
        else {
            unsigned r=(v&0x7f)/2;
            if(r==2/2)m.master_writes++;
            m.codec[r]=m.codec_latch|(r==0x26/2 ? 15 : 0);
        }
        return;
    case 0x32: CHECK(width==2);m.codec_latch=v;return;
    case 0x36: case 0x38: case 0x3a: case 0x3c: CHECK(width==2);m.ring[(off-0x36)/2]=v;return;
    case 0x60: case 0x64: case 0x68: CHECK(width==2);m.gpio[(off-0x60)/4]=v;return;
    case 0x80: CHECK(width==2);m.index=v;return;
    case 0x82: CHECK(width==2);m.type=v;return;
    case 0x84: {
        CHECK(width==2);u16 *w=dsp_word(m.type,m.index);
        /* A wedged minisrc ignores INSTANCE_READY=0 for its own instance. */
        if(m.stop_stuck && m.type==3 && !v && m.index>=0x1100 && m.index<0x1c00 && !((m.index-0x1100)%0x180) && *w==1)return;
        *w=v;return;
    }
    case 0xa4: CHECK(width==1);if(m.halt_stuck && !(v&1))return;m.regs8[off]=v;return;
    case 0xac: CHECK(width==1);m.regs8[0xac]&=~v;return;
    default: CHECK(width==1);m.regs8[off]=v;return;
    }
}
static bool dsp_running(void) {return (m.regs8[0xa4]&1) && !(m.regs8[0xa4]&0x10);}
static void step(unsigned ms)
{
    if(m.no_progress || !dsp_running())return;
    /* The ASSP kernel walks KDATA_DMA_XFER0 (0x1029...) for active clients. */
    for(unsigned slot=0;slot<3;slot++) {
        u16 entry=kdata(0x1029+slot);if(!entry)break;
        unsigned base=(unsigned)entry<<7;
        CHECK(base>=0x1100 && base<0x1c00);
        if(kdata(base)!=1)continue;
        CHECK(m.config[1]&4); /* bus master granted before any transfer */
        u32 start=kdata(base+1)|(u32)kdata(base+2)<<16,end=kdata(base+3)|(u32)kdata(base+4)<<16;
        u32 cur=kdata(base+5)|(u32)kdata(base+6)<<16;
        CHECK(start && end>start && end-start==AUDIO_HW_BYTES && cur>=start && cur<end);
        CHECK(end-1<=0x0fffffffu);
        bool capture=(kdata(base+0x11)&0x100)!=0;
        CHECK(kdata(base+0x11)&0x1000); /* autorepeat ring */
        struct audio_frame *pcm=P2V(start);
        unsigned frames=ms*48,ring=AUDIO_HW_BYTES/4,at=(cur-start)/4;
        for(unsigned i=0;i<frames;i++) {
            unsigned f=(at+i)%ring;
            if(capture){pcm[f]=(struct audio_frame){4321,-1234};m.captured++;}
            else if(!audio_dma.proving && m.samples<1500) {
                CHECK(pcm[f].left==1234 && pcm[f].right==-2345);m.samples++;
            }
        }
        cur=start+((at+frames)%ring)*4;
        if(m.cursor_wild)cur=end+64;
        m.data[base+5-DATA_FIRST]=cur&0xffff;m.data[base+6-DATA_FIRST]=cur>>16;
    }
    if(kdata(0x1036) && (m.host_int_ctrl&0x10) && (m.regs8[0xa6]&1)) {
        m.regs8[0xac]|=4;m.regs8[0x1a]|=0x10;m.timer_irqs++;
    }
}
static uint64_t now(void *cookie){(void)cookie;return m.tick;}
static void sleep_ms(void *cookie,u32 ms){(void)cookie;m.tick+=ms;step(ms);}
static void setup(unsigned id)
{
    memset(&m,0,sizeof(m));
    memset(&audio_dma,0,sizeof(audio_dma));crystal_host_reset_resources();
    struct audio_dma_device *d=&audio_dma;
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    d->pci=(struct pci_func){.dev=9,.vendor=0x125d,.device=id,.sub_vendor=0x1028,.sub_device=0x00b0,.class_code=4,.subclass=1,
        .irq_pin=1,.irq_line=11,.bar={BASE|1},.command=1};
    CHECK(maestro3_match(&d->pci,&d->kind) && d->kind==AUDIO_MAESTRO3);
    d->name="maestro3";d->ops=&maestro3_ops;d->bytes=256;d->base=BASE;d->command=1;d->state.irq=11;
    d->io=(struct ac97_io){&m,io_read,io_write,now,sleep_ms};
    m.config[1]=1;m.config[0x40/4]=0x0000801fu;m.config[0x50/4]=0x00000040u;m.config[0x58/4]=0x00000000u;
    m.codec[0x7c/2]=0x4583;m.codec[0x7e/2]=0x8308; /* ESS ES1988 integrated codec */
    m.codec[0x26/2]=15;m.codec[2/2]=0x8000;m.codec[0x18/2]=0x8808;
    m.regs8[0xa4]=0x10; /* firmware: ASSP clock stopped */
}
static void check_restored(void)
{
    CHECK((m.config[0x40/4]&0xffff)==0x801f && m.config[0x50/4]==0x40 && m.config[0x58/4]==0);
    CHECK(!(m.config[1]&4) && !(m.regs8[0xa4]&1) && !m.host_int_ctrl);
}
static void play(void)
{
    struct audio_frame pcm[AUDIO_QUANTUM];
    for(unsigned i=0;i<AUDIO_QUANTUM;i++)pcm[i]=(struct audio_frame){1234,-2345};
    for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,pcm));
    CHECK(!audio_dma_start(&audio_dma));
}
void maestro3_model_test(void)
{
    struct pci_func p={.vendor=0x125d,.class_code=4,.subclass=1};enum audio_backend_kind kind=0;
    const unsigned ids[]={0x1988,0x1989,0x1990,0x1992,0x1998,0x1999,0x199a,0x199b};
    for(unsigned i=0;i<ARRAY_SIZE(ids);i++){p.device=ids[i];CHECK(maestro3_match(&p,&kind) && kind==AUDIO_MAESTRO3);}
    const unsigned others[]={0x1968,0x1978,0x1969,0x0100,0x199c};
    for(unsigned i=0;i<ARRAY_SIZE(others);i++){p.device=others[i];CHECK(!maestro3_match(&p,&kind));}
    p.device=0x1998;p.class_code=7;p.subclass=3;CHECK(!maestro3_match(&p,&kind)); /* modem function */
    p=(struct pci_func){.vendor=0x1285,.device=0x1998,.class_code=4,.subclass=1};CHECK(!maestro3_match(&p,&kind));

    for(unsigned family=0;family<2;family++) {
        bool allegro=family!=0;
        setup(allegro ? 0x1989 : 0x1998);
        int e=crystal_host_backend_init();
        if(e)fprintf(stderr,"maestro3 init e=%d adapter=%d reason=%s\n",e,maestro3.error,audio_dma.reason?audio_dma.reason:"none");
        CHECK(!e && audio_dma.state.ready && !audio_dma.state.quarantine);
        CHECK(maestro3_allegro(&maestro3)==allegro);
        CHECK(!strncmp(maestro3.card.driver,allegro ? "Allegro" : "Maestro3",16));
        /* Upstream loader: kernel at code 0, minisrc at 0x400, LPF + end mark. */
        const struct firmware *kernel=0,*minisrc=0;
        CHECK(!maestro3_firmware(&kernel,"ess/maestro3_assp_kernel.fw",0));
        CHECK(!maestro3_firmware(&minisrc,"ess/maestro3_assp_minisrc.fw",0));
        CHECK(kernel->size==1898 && minisrc->size==786);
        for(unsigned i=0;i<kernel->size/2;i++)CHECK(m.code[i]==(kernel->data[2*i]|kernel->data[2*i+1]<<8));
        /* snd_m3_assp_init then writes the 10 LPF words and 0x8000 at 0x175,
         * inside the 393-word minisrc image: those 11 words are replaced. */
        for(unsigned i=0;i<minisrc->size/2;i++)if(i<0x175 || i>0x175+10)
            CHECK(m.code[0x400+i]==(minisrc->data[2*i]|minisrc->data[2*i+1]<<8));
        CHECK(minisrc->size/2>0x175+10);
        CHECK(m.code[0x400+0x175]==0x0743 && m.code[0x400+0x175+10]==0x8000 && kdata(0x1000)==0x400);
        const struct firmware *none=0;
        CHECK(maestro3_firmware(&none,"ess/unknown.fw",0)==-ENOENT && !none);
        CHECK(maestro3_firmware(0,"ess/maestro3_assp_kernel.fw",0)==-EINVAL);
        /* chip init: legacy SB/FM/MPU decode off, PM/clock config, Allegro 12 MHz. */
        CHECK(!(m.config[0x40/4]&0x803b) && (m.config[0x50/4]&0x08400040u)==0x08400040u);
        CHECK(allegro ? (m.config[0x58/4]&0x100)!=0 : (m.config[0x50/4]&0x00100000u)!=0);
        CHECK((m.config[1]&5)==5 && (m.regs8[0xa4]&1) && (m.host_int_ctrl&0x10) && (m.regs8[0xa6]&1));
        CHECK(audio_dma.state.codec_id==0x45838308);
        CHECK(m.master_writes>=2 && !(m.master_writes&1)); /* ES1988 MASTER workaround */
        /* Ports outside the claimed BAR are refused, not forwarded. */
        unsigned writes=m.writes;CHECK(maestro3_inb(BASE+256)==0xff && maestro3.error==-EIO);
        maestro3_outw(1,BASE+0xff);CHECK(m.writes==writes);maestro3.error=0;
        CHECK(maestro3_dma_mask(&maestro3.pci.dev,UINT32_MAX)==-EIO);

        m.frames[0]=0;play();
        unsigned acks=m.acks;m.regs8[0x1a]=0;CHECK(!crystal_host_irq() && acks==m.acks);
        m.regs8[0x1a]=0xff;CHECK(!crystal_host_irq());m.regs8[0x1a]=0;
        for(unsigned i=0;i<20;i++) {
            sleep_ms(&m,1);CHECK(!audio_dma_progress(&audio_dma));
            if(i==3){CHECK(m.regs8[0x1a]&0x10);CHECK(crystal_host_irq());CHECK(!m.regs8[0x1a] && !(m.regs8[0xac]&4));}
        }
        CHECK(m.samples>0 && m.timer_irqs>0);
        CHECK(!audio_dma_stop(&audio_dma));
        CHECK(!kdata(0x1036) && !(m.host_int_ctrl&0x100)); /* timer released with the last user */
        u32 generation;CHECK(!audio_capture_open(&audio_dma,&generation));
        sleep_ms(&m,8);struct audio_frame input[64];
        CHECK(audio_capture_read(&audio_dma,generation,input,64)==64);
        for(unsigned i=0;i<64;i++)CHECK(input[i].left==4321 && input[i].right==-1234);
        CHECK(!audio_capture_close(&audio_dma,generation));
        CHECK(!audio_capture_open(&audio_dma,&generation)); /* fresh pages, rebound ring */
        sleep_ms(&m,8);CHECK(audio_capture_read(&audio_dma,generation,input,64)==64);
        CHECK(!audio_capture_close(&audio_dma,generation));
        CHECK(!kdata(0x1074));
        audio.initialized=audio.ready=true;
        CHECK(!audio_backend_suspend());
        CHECK(!audio_backend_resume() && audio_dma.state.ready);
        audio.initialized=audio.ready=false;
        crystal_host_backend_shutdown();
        CHECK(!audio_dma.state.quarantine && m.pins==m.unpins && !maestro3.owner);
        check_restored();
    }
    /* Refusals before upstream may write: absent function, D3 power state. */
    for(unsigned fault=0;fault<2;fault++) {
        setup(0x1998);
        if(fault==0)m.gone=true;
        else {m.config[1]|=1u<<20;m.config[0x34/4]=0xdc;m.config[0xdc/4]=0x0001;m.config[0xe0/4]=3;}
        CHECK(crystal_host_backend_init()==-ENODEV);
        CHECK(!audio_dma.state.quarantine && !maestro3.owner && m.pins==m.unpins && !m.writes);
        CHECK((m.config[0x40/4]&0xffff)==0x801f && !(m.config[1]&4));
    }
    /* Init faults unwind through the upstream free/halt and restore config. */
    for(unsigned fault=0;fault<3;fault++) {
        setup(0x1989);
        if(fault==0)m.codec_busy=true;
        if(fault==1)m.no_progress=true;
        if(fault==2)m.cursor_wild=true;
        CHECK(crystal_host_backend_init()<0);
        if(fault==2) {
            /* A cursor outside the programmed ring cannot prove a stop. */
            CHECK(audio_dma.state.quarantine && maestro3.owner==&audio_dma && m.pins>m.unpins);
            m.cursor_wild=false;
            for(unsigned i=0;i<3;i++) {
                u16 *w=&m.data[0x1100+i*0x180-DATA_FIRST];
                w[5]=w[1];w[6]=w[2];
            }
            crystal_host_external_reset();crystal_host_backend_shutdown();
        }
        CHECK(!audio_dma.state.quarantine && !maestro3.owner && m.pins==m.unpins && !audio_dma.phys);
        check_restored();
    }
    /* Unproved stop, DSP halt or config restore retain the whole context. */
    for(unsigned fault=0;fault<3;fault++) {
        setup(0x1998);CHECK(!crystal_host_backend_init());
        m.frames[0]=0;play();sleep_ms(&m,4);CHECK(!audio_dma_progress(&audio_dma));
        if(fault==0) {m.stop_stuck=true;CHECK(audio_dma_stop(&audio_dma)==-EIO);}
        else {CHECK(!audio_dma_stop(&audio_dma));if(fault==1)m.halt_stuck=true;else m.config_stuck=true;}
        unsigned unpins=m.unpins;
        crystal_host_backend_shutdown();
        CHECK(audio_dma.state.quarantine && maestro3.owner==&audio_dma && audio_dma.phys && m.unpins==unpins);
        crystal_host_backend_shutdown(); /* repeated shutdown changes nothing */
        CHECK(audio_dma.state.quarantine && maestro3.owner==&audio_dma && m.unpins==unpins);
        /* Fixture-only external cold reset; production has no recovery entry. */
        if(fault==0) {
            m.stop_stuck=false;
            for(unsigned i=0;i<3;i++)m.data[0x1100+i*0x180-DATA_FIRST]=0;
        }
        m.halt_stuck=m.config_stuck=false;
        crystal_host_external_reset();crystal_host_backend_shutdown();
        CHECK(!audio_dma.state.quarantine && !maestro3.owner && m.pins==m.unpins && !audio_dma.phys);
        check_restored();
    }
    puts("Maestro3/Allegro register/DSP/DMA upstream model PASS: 8 IDs, ASSP firmware load, chip/legacy/clock config, "
         "ES1988 codec workaround, playback+timer IRQ, copied capture/reopen, suspend/resume, D3/absent refusal, "
         "init unwind, retained quarantine (stop/halt/config)");
}
