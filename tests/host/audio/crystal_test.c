/* Independent numeric register/DMA model, executing the upstream hardware
 * init, DSP loader/relocation, native copied transport and ownership seam. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "../../../src/kernel/drivers/crystal/internal.h"
#include "../../../third_party/linux-crystal/upstream/sound/pci/cs46xx/cs46xx.h"
#undef assert
#define CHECK(x) do {if(!(x)){fprintf(stderr,"Crystal FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
extern int crystal_host_backend_init(void);
extern void crystal_host_backend_shutdown(void);
extern bool crystal_host_irq(void);
extern void crystal_host_reset_resources(void);
extern void crystal_host_external_reset(void);
struct model {
    u32 ba0[4096/4],ba1[0x40000/4],config[64],address;
    u16 codec[64];
    uint64_t tick;
    unsigned frames[2],writes,uploads,maps,revokes,pins,unpins,acks,samples,map_attempts,map_fail_at;
    unsigned hisr_reads;
    bool intena;
    bool dsp,no_progress,stop_stuck,busy,codec_reject,clock_fail,map_fail,gone;
    bool power_stuck,reset_stuck,master_stuck;
};
static struct model m;
void *crystal_model_map(uint32_t phys,uint32_t bytes,bool uncached)
{
    CHECK(uncached);m.map_attempts++;
    if(m.map_fail || m.map_attempts==m.map_fail_at)return 0;
    m.maps++;
    if(phys==0xe1000000){CHECK(bytes==4096);return m.ba0;}
    CHECK(phys>=0xe2000000 && phys+bytes<=0xe2040000);
    return (u8 *)m.ba1+(phys-0xe2000000);
}
void crystal_model_revoke(void *p,uint32_t bytes)
{CHECK(p && bytes);m.revokes++;}
int crystal_model_pin(struct mm_pin *pin)
{
    CHECK(pin->generation && pin->pages && pin->address_mask==UINT32_MAX);
    pin->ticket=++m.pins;return 0;
}
int crystal_model_unpin(struct mm_pin *pin,uint32_t generation)
{CHECK(pin->ticket && pin->generation==generation);pin->ticket=0;m.unpins++;return 0;}
static u32 io_read(void *cookie,u16 port,unsigned width)
{
    (void)cookie;if(port==0x4d0 || port==0x4d1)return port==0x4d0 ? 0xf8 : 0xde;
    CHECK(port==0xcfc && width==4);return m.config[(m.address&255)/4];
}
static void io_write(void *cookie,u16 port,u32 v,unsigned width)
{
    (void)cookie;
    if(port==0xcf8){m.address=v;return;}
    CHECK(port>=0xcfc && port<=0xcff);
    unsigned off=(m.address&255)+port-0xcfc,shift=(off&3)*8;
    if(m.master_stuck && off==4 && !(v&4))return;
    u32 mask=width==4 ? UINT32_MAX : ((1u<<(width*8))-1)<<shift;
    m.config[off/4]=(m.config[off/4]&~mask)|((v<<shift)&mask);
}
static u32 reg_read(void *cookie,unsigned off,unsigned width)
{
    (void)cookie;CHECK(width==4 && !(off&3));
    if(m.gone)return UINT32_MAX;
    if(off>=0x10000){CHECK(off<0x50000);return m.ba1[(off-0x10000)/4];}
    CHECK(off<4096);
    if(m.dsp && off==0) {
        /* Crystal PCI Audio Design Guide 3.7.5: source snapshot consumed at
         * the end of the read, INTENA cleared only for a pending source. */
        u32 status=(m.ba0[0]&0x7fffffff)|(m.intena?0x80000000u:0);
        m.hisr_reads++;m.ba0[0]=0;
        if(status&0x7fffffff)m.intena=false;
        return status;
    }
    if(m.dsp && off==8)return m.intena?1:0;
    if(off==0x400 && !m.dsp && !m.clock_fail)return m.ba0[off/4]|0x1000000;
    if(off==0x464)return m.clock_fail?0:3;
    if(off==0x4e4)return 0; /* no secondary codec */
    if(off==0x474)return 3;
    if(off==0x460 && !m.busy)return m.ba0[off/4]&~8u;
    if(!m.dsp && off>=0xf0 && off<=0xfc) {
        unsigned s=(off-0xf0)/4;
        return s<2 && (m.ba0[(0x150+s*8)/4]&(1u<<29)) ? 1u<<15 : 0;
    }
    return m.ba0[off/4];
}
static void reg_write(void *cookie,unsigned off,u32 v,unsigned width)
{
    (void)cookie;CHECK(width==4 && !(off&3));m.writes++;
    if(off>=0x10000) {
        CHECK(off<0x50000);m.uploads++;
        if(m.reset_stuck && off==0x40000 && !(v&1))return;
        if(off==0x40000 && (v&4))v&=~4u; /* DSP RUNFR clears at frame */
        if(m.stop_stuck && crystal.pcm && (crystal.prepared&1)) {
            struct snd_cs46xx_pcm *p=crystal.pcm->streams[0].substream->runtime->private_data;
            if(p && p->pcm_channel && off==0x10000+(p->pcm_channel->src_scb->address+9)*4)return;
        }
        m.ba1[(off-0x10000)/4]=v;return;
    }
    CHECK(off<4096);
    if(m.power_stuck && off==0x400 && !v)return;
    if(off==8){
        m.acks++;
        if(m.dsp) {if(v&2)m.intena=(v&1)!=0;}
        else m.ba0[0]=0;
        return;
    }
    if(off==0x460 && (v&8)) {
        unsigned r=m.ba0[0x46c/4]/2;CHECK(r<64);
        bool secondary=(v&0x40)!=0;
        if(v&0x10)m.ba0[0x47c/4]=secondary ? 0xffff : m.codec[r];
        else if(!secondary && !m.codec_reject)m.codec[r]=m.ba0[0x470/4]|(r==0x26/2 ? 15 : 0);
    }
    if(!m.dsp) {
        if(off==0x118 || off==0x128)m.ba0[(off-8)/4]=v;
        if(off==0x11c || off==0x12c)m.ba0[(off-8)/4]=v;
        if(m.stop_stuck && (off==0x150 || off==0x158) && !(v&(1u<<29)))return;
    }
    m.ba0[off/4]=v;
}
static uint64_t now(void *cookie){(void)cookie;return m.tick;}
static void step(unsigned frames)
{
    if(m.no_progress || !crystal.pcm)return;
    for(unsigned s=0;s<2;s++) {
        bool active=false;unsigned bytes=AUDIO_HW_BYTES;u32 phys=0;
        struct snd_cs46xx *chip=crystal.card.private_data;
        if(!m.dsp) {
            active=(m.ba0[(0x150+s*8)/4]&(1u<<29))!=0;
            phys=m.ba0[(0x118+s*16)/4];
        } else if(s) {
            active=(m.ba1[0x64/4]&0xffff)!=0;phys=chip->capt.hw_buf.addr;bytes=4096;
        } else if(crystal.opened&1) {
            struct snd_cs46xx_pcm *p=crystal.pcm->streams[0].substream->runtime->private_data;
            if(p && p->pcm_channel){active=(m.ba1[p->pcm_channel->src_scb->address+9]>>16)==p->pcm_channel->pcm_reader_scb->address;phys=p->hw_buf.addr;bytes=4096;}
        }
        if(!active)continue;
        CHECK(phys && (m.config[1]&4));
        unsigned ring=bytes/4;
        struct audio_frame *pcm=P2V(phys);
        for(unsigned i=0;i<frames;i++) {
            unsigned at=(m.frames[s]+i)%ring;
            if(s)pcm[at]=(struct audio_frame){4321,-1234};
            else if(!audio_dma.proving && m.samples<1500) {
                CHECK(pcm[at].left==1234 && pcm[at].right==-2345);m.samples++;
            }
        }
        m.frames[s]=(m.frames[s]+frames)%ring;
        if(!m.dsp) {
            m.ba0[(0x114+s*16)/4]=ring-m.frames[s]-1;
            m.ba0[0]=0x80000000u|(1u<<(8+s))|(1u<<18);
        } else if(s)m.ba1[0x10c/4]=phys+m.frames[s]*4;
        else {
            struct snd_cs46xx_pcm *p=crystal.pcm->streams[0].substream->runtime->private_data;
            m.ba1[(p->pcm_channel->pcm_reader_scb->address+2)]=phys+m.frames[s]*4;
            m.ba0[0]=1;
        }
    }
}
static void sleep_ms(void *cookie,u32 ms){(void)cookie;m.tick+=ms;step(ms*48);}
static void setup(unsigned id)
{
    memset(&m,0,sizeof(m));m.dsp=id!=0x6005;
    memset(&audio_dma,0,sizeof(audio_dma));crystal_host_reset_resources();
    struct audio_dma_device *d=&audio_dma;
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    d->pci=(struct pci_func){.vendor=0x1013,.device=id,.class_code=4,.subclass=1,.irq_pin=1,.irq_line=11,.bar={0xe1000000,0xe2000000},.command=2};
    CHECK(crystal_match(&d->pci,&d->kind));
    d->name=m.dsp?"cs46xx":"cs4281";d->ops=&crystal_ops;d->bytes=4096;d->command=2;d->state.irq=11;
    d->io=(struct ac97_io){&m,io_read,io_write,now,sleep_ms};d->mmio_read=reg_read;d->mmio_write=reg_write;
    d->mmio_phys=d->pci.bar[0];m.config[1]=2;m.config[0x60/4]=0x0b0b0b0b;
    m.codec[0x7c/2]=0x4352;m.codec[0x7e/2]=0x5930;m.codec[0x26/2]=15;
    m.codec[2/2]=0x8000;m.codec[0x18/2]=0x8808;
    m.ba0[0x428/4]=m.ba0[0x42c/4]=3;m.ba0[0x3f0/4]=1;
}
void crystal_model_test(void)
{
    struct pci_func p={.vendor=0x1013,.class_code=4,.subclass=1};enum audio_backend_kind kind=0;
    unsigned ids[]={0x6001,0x6003,0x6004,0x6005};
    for(unsigned i=0;i<4;i++){p.device=ids[i];CHECK(crystal_match(&p,&kind));}
    p.device=0x4299;CHECK(!crystal_match(&p,&kind));p.device=0x6005;p.class_code=2;CHECK(!crystal_match(&p,&kind));
    for(unsigned family=0;family<2;family++) {
        setup(family?0x6003:0x6005);
        CHECK(!crystal_resources(&audio_dma));
        u32 bar=audio_dma.pci.bar[0];
        unsigned bad[]={0,1,4,8,0xfffff000,0xe2000000};
        for(unsigned j=0;j<ARRAY_SIZE(bad);j++){audio_dma.pci.bar[0]=bad[j];CHECK(crystal_resources(&audio_dma)==-ENODEV);}
        audio_dma.pci.bar[0]=bar;
        m.config[1]|=1u<<20;m.config[0x34/4]=0x40;m.config[0x40/4]=1;m.config[0x44/4]=3;
        CHECK(crystal_resources(&audio_dma)==-ENODEV);
        m.config[0x44/4]=0;CHECK(!crystal_resources(&audio_dma));
        m.config[0x40/4]=0x4002;CHECK(crystal_resources(&audio_dma)==-ENODEV); /* capability cycle */
        m.config[1]=2;CHECK(!m.writes);
        int e=crystal_host_backend_init();
        if(e)fprintf(stderr,"crystal init id=%04x e=%d adapter=%d reason=%s tick=%llu\n",audio_dma.pci.device,e,crystal.error,audio_dma.reason?audio_dma.reason:"none",(unsigned long long)m.tick);
        CHECK(!e && audio_dma.state.ready && !audio_dma.state.quarantine);
        const struct firmware *fw=0;
        CHECK(crystal_firmware(&fw,"cs46xx/unknown",&crystal.pci.dev)==-ENOENT);
        CHECK(crystal_firmware(0,"cs46xx/cwc4630",&crystal.pci.dev)==-EINVAL);
        CHECK(crystal_firmware(&fw,0,&crystal.pci.dev)==-EINVAL);
        unsigned maps=m.maps;
        CHECK(!crystal_map(&crystal.pci.dev,audio_dma.pci.bar[1],0x40004));
        CHECK(!crystal_map(&crystal.pci.dev,audio_dma.pci.bar[1]+0x3fffc,8));
        CHECK(m.maps==maps);
        CHECK(audio_dma.state.codec_id==0x43525930);
        CHECK(!m.dsp || m.uploads>1000);
        m.frames[0]=0;
        struct audio_frame pcm[AUDIO_QUANTUM];for(unsigned i=0;i<AUDIO_QUANTUM;i++)pcm[i]=(struct audio_frame){1234,-2345};
        for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,pcm));
        CHECK(!audio_dma_start(&audio_dma));
        /* One event, one snapshot: the pre-read used to consume this event
         * before upstream could claim it. Test simultaneous play/capture. */
        bool ready=audio_dma.state.ready;audio_dma.state.ready=false;
        m.ba0[0]=0x80000003u;unsigned reads=m.hisr_reads,ack=m.acks;
        CHECK(crystal_host_irq() && !(m.ba0[0]&3));
        if(m.dsp)CHECK(m.hisr_reads==reads+1 && m.acks==ack+1 && m.intena);
        ack=m.acks;reads=m.hisr_reads;
        CHECK(!crystal_host_irq() && m.acks==ack+(m.dsp?1u:0u));
        if(m.dsp)CHECK(m.hisr_reads==reads+1 && m.intena);
        audio_dma.state.ready=ready;
        for(unsigned i=0;i<20;i++) {sleep_ms(&m,1);CHECK(!audio_dma_progress(&audio_dma));if(i==2)CHECK(crystal_host_irq());}
        CHECK(m.samples>0);CHECK(!audio_dma_stop(&audio_dma));
        /* Capture uses the public copied helper and its own pinned pages. */
        m.frames[1]=0;u32 generation;CHECK(!audio_capture_open(&audio_dma,&generation));
        sleep_ms(&m,8);struct audio_frame input[64];int got=audio_capture_read(&audio_dma,generation,input,64);
        CHECK(got==64);for(unsigned i=0;i<64;i++)CHECK(input[i].left==4321 && input[i].right==-1234);
        CHECK(!audio_capture_close(&audio_dma,generation));
        CHECK(!audio_capture_open(&audio_dma,&generation)); /* fresh software buffer */
        sleep_ms(&m,8);CHECK(audio_capture_read(&audio_dma,generation,input,64)==64);
        CHECK(!audio_capture_close(&audio_dma,generation));
        audio.initialized=audio.ready=true;
        CHECK(!audio_backend_suspend());
        m.frames[0]=m.frames[1]=0;
        CHECK(!audio_backend_resume() && audio_dma.state.ready);
        audio.initialized=audio.ready=false;
        crystal_host_backend_shutdown();CHECK(!audio_dma.state.quarantine && m.pins==m.unpins && m.maps==m.revokes);
        CHECK(!crystal.owner);
    }
    /* Every BAR1 mapping failure must unwind partial upstream construction;
     * hardware-stop may only run once all required banks were mapped. */
    for(unsigned family=0;family<2;family++)for(unsigned at=2;at<=(family?5u:2u);at++) {
        setup(family?0x6003:0x6005);m.map_fail_at=at;
        CHECK(crystal_host_backend_init()<0);
        CHECK(!audio_dma.state.quarantine && !audio_dma.phys && !crystal.owner);
        CHECK(m.pins==m.unpins && m.maps==m.revokes && !(m.config[1]&4));
    }
    /* Refused power, DSP reset and PCI bus isolation must retain live private
     * callbacks as well as pins/mappings. Repeat shutdown before cold reset. */
    for(unsigned family=0;family<2;family++)for(unsigned fault=0;fault<(family?3u:2u);fault++) {
        setup(family?0x6003:0x6005);CHECK(!crystal_host_backend_init());
        struct snd_pcm_runtime *runtime=crystal.pcm->streams[0].substream->runtime;
        void *private_data=runtime->private_data;
        unsigned opened=crystal.opened,prepared=crystal.prepared;
        unsigned revokes=m.revokes,unpins=m.unpins;
        if(fault==0)m.power_stuck=true;
        else if(fault==1)m.master_stuck=true;
        else m.reset_stuck=true;
        crystal_host_backend_shutdown();
        CHECK(audio_dma.state.quarantine && crystal.owner==&audio_dma && audio_dma.phys);
        CHECK(m.revokes==revokes && m.unpins==unpins);
        CHECK(runtime->private_data==private_data && crystal.opened==opened && crystal.prepared==prepared);
        crystal_host_backend_shutdown();
        CHECK(m.revokes==revokes && m.unpins==unpins);
        m.power_stuck=m.master_stuck=m.reset_stuck=false;
        crystal_host_external_reset();crystal_host_backend_shutdown();
        CHECK(!audio_dma.phys && !crystal.owner && m.pins==m.unpins && m.maps==m.revokes);
    }
    setup(0x6003);CHECK(!crystal_host_backend_init());
    struct audio_frame queued[AUDIO_QUANTUM];
    for(unsigned i=0;i<AUDIO_QUANTUM;i++)queued[i]=(struct audio_frame){1234,-2345};
    for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,queued));
    m.frames[0]=0;CHECK(!audio_dma_start(&audio_dma));
    sleep_ms(&m,20);CHECK(!audio_dma_progress(&audio_dma));
    m.tick+=21;CHECK(audio_dma_progress(&audio_dma)==-EIO);
    CHECK(!strcmp(audio_dma.reason,"crystal_service_deadline"));
    crystal_host_backend_shutdown();
    CHECK(!audio_dma.phys && !crystal.owner && m.pins==m.unpins);
    for(unsigned family=0;family<2;family++)for(unsigned fault=0;fault<5;fault++) {
        setup(family?0x6003:0x6005);
        if(fault==0)m.map_fail=true;
        if(fault==1)m.clock_fail=true;
        if(fault==2)m.no_progress=true;
        if(fault==3)m.busy=true;
        if(fault==4)m.codec_reject=true;
        CHECK(crystal_host_backend_init()<0);
        if(audio_dma.state.quarantine) {
            CHECK(m.pins>m.unpins); /* conservative retention after codec rollback fails */
            m.busy=m.codec_reject=false;crystal_host_external_reset();
            crystal_host_backend_shutdown();
        }
        CHECK(!audio_dma.phys && !crystal.owner && m.pins==m.unpins);
    }
    for(unsigned family=0;family<2;family++) {
        setup(family?0x6003:0x6005);CHECK(!crystal_host_backend_init());
        struct audio_frame pcm[AUDIO_QUANTUM];for(unsigned i=0;i<AUDIO_QUANTUM;i++)pcm[i]=(struct audio_frame){1234,-2345};
        for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(&audio_dma,pcm));
        m.frames[0]=0;CHECK(!audio_dma_start(&audio_dma));
        m.stop_stuck=true;CHECK(audio_dma_stop(&audio_dma)==-EIO);
        unsigned revokes=m.revokes,unpins=m.unpins;
        crystal_host_backend_shutdown();
        CHECK(audio_dma.state.quarantine && m.revokes==revokes && m.unpins==unpins && audio_dma.phys);
        /* Fixture-only external reset: production has no quarantine recovery. */
        m.stop_stuck=false;
        if(m.dsp) {
            struct snd_cs46xx_pcm *p=crystal.pcm->streams[0].substream->runtime->private_data;
            struct dsp_scb_descriptor *src=p->pcm_channel->src_scb;
            m.ba1[src->address+9]=(src->sub_list_ptr->address<<16)|src->next_scb_ptr->address;
        }
        crystal_host_external_reset();
        crystal_host_backend_shutdown();
        CHECK(!audio_dma.phys && !crystal.owner && m.pins==m.unpins);
    }
    puts("Crystal register/DMA upstream models PASS: playback, copied capture/reopen, IRQ, power, BAR/PM, partial mappings, isolation, deadline, timeout, retained quarantine");
}
