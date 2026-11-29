/* SPDX-License-Identifier: GPL-2.0-only
 * Independent PCI/port/page-table/voice/P16V model. Numeric register values
 * are deliberate: the production upstream register macros are not the oracle. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/emu10k1/internal.h"
#include <ciuki/emu10k1.h>
#include <sound/emu10k1_synth.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"EMU10K1 FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
extern int crystal_host_backend_init(void);
extern void crystal_host_backend_shutdown(void);
extern bool crystal_host_irq(void);
extern void crystal_host_reset_resources(void);
extern void crystal_host_external_reset(void);
extern void emu10k1_host_cold_reset(void);
extern void emu10k1_host_firmware_setup(void);
#define BASE 0xe800u
static struct {
    u32 config[64],address,ptr,ptr20,regs[0x1000][64],p16[0x100][4],direct[16];
    u16 codec[64];
    u8 acaddr;
    uint64_t tick;
    unsigned pins,unpins,writes,code_writes,samples,captured,acks,wc;
    int16_t left,right;
    bool gone,codec_missing,no_progress,stop_stuck,dsp_stuck,master_stuck,restore_stuck,irq_stuck,code_drop;
} m;
static unsigned work_calls;
static void mock_work(struct work_struct *w) {(void)w;work_calls++;}
static unsigned checks;
/* fx-irqchain: emu_linux_work_submit raises the context's latch (work.h).
 * The model is core/work.c's (raised bit, cleared before the callback); the
 * work ring of this model is full and refuses every entry, as it refused
 * the submit when that was a ring entry (-EIO on the context). */
static struct kwork_latch *raised_latch;
static unsigned ring_requests,latch_raises;
static void run_work(void) {struct kwork_latch *l=raised_latch;CHECK(l);raised_latch=NULL;l->raised=false;l->fn(l->arg);}
int kwork_init(void) {return 0;}
bool kwork_queue(kwork_fn fn,void *arg) {(void)fn;(void)arg;ring_requests++;return false;}
void kwork_latch_raise(struct kwork_latch *l) {CHECK(l->fn && !l->raised && !raised_latch);l->raised=true;raised_latch=l;latch_raises++;}
/* fx-irqchain round 2: the cancel and the cancel-and-wait of work.h. The
 * model withdraws a raised latch; latch_shutdowns counts the releases'
 * kwork_latch_cancel_sync and shutdown_locked those made with the platform
 * mutex held (the callback takes it: the wait would never end). */
static unsigned latch_cancels,latch_shutdowns,shutdown_locked,shutdown_raised;
bool kwork_latch_cancel(struct kwork_latch *l)
{bool was=l->raised;if(was){CHECK(raised_latch==l);raised_latch=NULL;l->raised=false;latch_cancels++;}return was;}
bool kwork_latch_cancel_sync(struct kwork_latch *l)
{latch_shutdowns++;if(emu_linux_active)shutdown_locked++;if(l->raised)shutdown_raised++;(void)kwork_latch_cancel(l);return true;}

int emu10k1_model_pin(struct mm_pin *p)
{
    CHECK(p->generation && p->pages && p->alignment && p->first_pfn);
    CHECK((uint64_t)p->first_pfn*PAGE_SIZE+p->pages*PAGE_SIZE-1<=p->address_mask);
    p->ticket=++m.pins;checks++;return 0;
}
int emu10k1_model_unpin(struct mm_pin *p,uint32_t gen)
{
    CHECK(p->ticket && p->generation==gen && !audio_dma.state.quarantine);
    if(p!=&audio_dma.capture.pin)CHECK(!(m.config[1]&4));
    p->ticket=0;m.unpins++;checks++;return 0;
}
static u32 *word(u32 ptr,bool p16)
{
    unsigned reg=ptr>>16,ch=ptr&63;
    if(p16){CHECK(reg<0x100 && ch<4);return &m.p16[reg][ch];}
    CHECK(reg<0x1000 && ch<64);return &m.regs[reg][ch];
}
static u32 io_read(void *cookie,u16 port,unsigned width)
{
    (void)cookie;
    if(port==0x4d0 || port==0x4d1)return 255;
    if(port==0xcfc){CHECK(width==4);return m.config[(m.address&255)/4];}
    CHECK(port>=BASE && port<BASE+64);
    unsigned off=port-BASE;
    if(m.gone)return width==1?255:width==2?65535:UINT32_MAX;
    if(off==4)return *word(m.ptr,false);
    if(off==0x24) {
        u32 *w=word(m.ptr20,true);
        if((m.ptr20>>16)==0x3c)*w&=~0x10000u;
        if((m.ptr20>>16)==0x3d)*w&=~0x300u;
        return *w;
    }
    if(off==0x1c)return m.codec_missing?0xffff:m.codec[m.acaddr/2];
    if(off==0x1e)return m.acaddr|0x80;
    if(off==0x18)return m.direct[6]&0xffff;
    if(off==0x10){m.wc=(m.wc+8)&0xfffff;return m.wc;}
    CHECK(width==4 || off==0x1a);return m.direct[off/4];
}
static void io_write(void *cookie,u16 port,u32 value,unsigned width)
{
    (void)cookie;
    if(port==0xcf8){m.address=value;return;}
    if(port>=0xcfc && port<=0xcff) {
        unsigned off=(m.address&255)+port-0xcfc,shift=(off&3)*8;
        if(m.master_stuck && off==4 && !(value&4))return;
        u32 mask=width==4?UINT32_MAX:((1u<<(width*8))-1)<<shift;
        m.config[off/4]=(m.config[off/4]&~mask)|((value<<shift)&mask);return;
    }
    CHECK(port>=BASE && port<BASE+64);m.writes++;
    unsigned off=port-BASE;
    if(off==0){m.ptr=value;return;}
    if(off==0x20){m.ptr20=value;return;}
    if(off==4 || off==0x24) {
        u32 ptr=off==4?m.ptr:m.ptr20;unsigned reg=ptr>>16;
        u32 *w=word(ptr,off==0x24);
        if(m.stop_stuck && ((off==4 && (reg==0 || reg==1) && !(value&0xffff0000u) && (*w&0xffff0000u)) ||
            (off==0x24 && reg==0x40 && !value && *w)))return;
        if(m.dsp_stuck && off==4 && (reg==0x52 || reg==0x53) && value)return;
        unsigned codebase=audio_dma.kind==AUDIO_EMU10K1?0x400:0x600;
        if(off==4 && !audio_dma.irq_attached && (reg==0x58 || reg==0x59 || reg==0x66 || reg==0x67))CHECK(!value);
        if(off==4 && reg>=codebase){m.code_writes++;if(m.code_drop && reg==codebase+10)return;}
        if(off==4 && (reg==0x5a || reg==0x5b || reg==0x66 || reg==0x67))*w&=~value;
        else *w=value;
        return;
    }
    if(off==8 || off==0x28){if(!m.irq_stuck)m.direct[off/4]&=~value;m.acks++;return;}
    if(off==0x1e){m.acaddr=value&0x7e;return;}
    if(off==0x1c){m.codec[m.acaddr/2]=value|(m.acaddr==0x26?15:0);return;}
    if(off==0x18) {
        if(width==4){m.direct[6]=value;return;}
        if(m.restore_stuck && value==0)return;
        m.direct[6]=(m.direct[6]&0xffff0000)|(value&0xffff);return;
    }
    if((off==0x0c || off==0x2c) && value)CHECK(audio_dma.irq_attached);
    m.direct[off/4]=value;
}
static uint64_t now(void *cookie) {(void)cookie;return m.tick;}
static void advance(unsigned frames)
{
    if(!(m.config[1]&4) || m.no_progress)return;
    if(audio_dma.kind==AUDIO_EMU10K1X) {
        if(m.regs[0x40][0]&1) {
            u32 at=m.regs[6][0],period=m.regs[2][0]/8;
            u32 *descs=crystal_host_p2v(m.regs[0][0]);CHECK(descs);
            unsigned bytes=descs[period*2+1]>>16;CHECK(bytes);
            struct audio_frame *sample=crystal_host_p2v(descs[period*2]+at);CHECK(sample);
            if(sample->left || sample->right)m.samples++;
            at+=frames*4;
            while(at>=bytes){at-=bytes;period=(period+1)%2;m.direct[2]|=0x800;}
            m.regs[6][0]=at;m.regs[2][0]=period*8;
        }
        if(m.regs[0x40][0]&0x100) {
            unsigned at=m.regs[0x12][0]/4;
            struct audio_frame *p=crystal_host_p2v(m.regs[0x10][0]);CHECK(p);
            for(unsigned i=0;i<frames;i++){p[at]=(struct audio_frame){(int16_t)(m.captured+1),(int16_t)-(int)(m.captured+1)};m.captured++;at=(at+1)%8192;}
            m.regs[0x12][0]=at*4;m.direct[2]|=0x80000;
        }
        return;
    }
    bool live=audio_dma.kind==AUDIO_EMU10K1;
    unsigned shift=live?1:0;
    for(unsigned voice=0;voice<64;voice++)if((m.regs[0][voice]&0xffff0000u) && !(m.direct[5]&8)) {
        u32 current=m.regs[8][voice]&0xffffff,start=m.regs[6][voice]&0xffffff,end=m.regs[7][voice]&0xffffff;
        if(end<=start)continue;
        if(voice==0 && frames) {
            u32 address=start+(current-start+end-start-61)%(end-start);
            u32 byte=address*4,ptb=m.regs[0x40][0];
            u32 *pt=crystal_host_p2v(ptb);CHECK(pt);
            u32 pte=pt[byte/PAGE_SIZE];
            u32 physical=((pte&~((1u<<(live?13:12))-1))>>shift)+(byte%PAGE_SIZE);
            struct audio_frame *sample=crystal_host_p2v(physical);CHECK(sample);
            m.left=sample->left;m.right=sample->right;if(audio_dma.proving)CHECK(!m.left && !m.right);if(m.left || m.right)m.samples++;
        }
        u32 delta=(current-start+frames)%(end-start);
        m.regs[8][voice]=(m.regs[8][voice]&0xff000000)|(start+delta);
        if(voice<32 && (m.regs[0x58][0]&(1u<<voice))) {
            m.regs[0x5a][0]|=1u<<voice;m.direct[2]|=0x40|voice;
        }
    }
    if(m.p16[0x40][0]&1) {
        u32 table=m.p16[0][0],period=m.p16[2][0]/8;
        u32 *descs=crystal_host_p2v(table);CHECK(descs);
        unsigned periodbytes=descs[period*2+1]>>16;CHECK(periodbytes);
        u32 at=m.p16[6][0],address=descs[period*2]+at;
        s32 *samples=crystal_host_p2v(address);CHECK(samples);
        m.left=(int16_t)(samples[0]/65536);m.right=(int16_t)(samples[1]/65536);
        if(audio_dma.proving)CHECK(!m.left && !m.right);
        if(m.left || m.right)m.samples++;
        at+=frames*32;
        while(at>=periodbytes){at-=periodbytes;period=(period+1)%8;m.direct[0x28/4]|=0x1000;m.direct[2]|=0x80000000u;}
        m.p16[6][0]=at;m.p16[2][0]=period*8;
    }
    if(m.regs[0x4a][0] && m.regs[0x42][0]) {
        unsigned reg=live?0x64:0x63;
        unsigned at=m.regs[reg][0]/4;
        struct audio_frame *p=crystal_host_p2v(m.regs[0x46][0]);CHECK(p);
        for(unsigned i=0;i<frames;i++){p[at]=(struct audio_frame){(int16_t)(m.captured+1),(int16_t)-(int)(m.captured+1)};m.captured++;at=(at+1)%8192;}
        m.regs[reg][0]=at*4;if(frames)m.direct[2]|=0x8000;
    }
}
static void sleep_ms(void *cookie,u32 ms)
{(void)cookie;advance(ms*48);m.tick+=ms;}
static void setup(unsigned device,unsigned subsystem,unsigned rev)
{
    crystal_host_reset_resources();memset(&audio_dma,0,sizeof(audio_dma));memset(&m,0,sizeof(m));
    struct audio_dma_device *d=&audio_dma;
    d->pci=(struct pci_func){.vendor=0x1102,.device=(u16)device,.sub_vendor=0x1102,.sub_device=(u16)subsystem,
        .class_code=4,.subclass=1,.revision=(u8)rev,.command=1,.irq_line=11,.irq_pin=1,.bar={BASE|1}};
    CHECK(emu10k1_match(&d->pci,&d->kind));d->name="emu10k1";d->ops=&emu10k1_ops;
    d->base=BASE;d->bytes=emu10k1_io_bytes(&d->pci);d->command=1;d->state.irq=11;
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    d->io=(struct ac97_io){&m,io_read,io_write,now,sleep_ms};
    m.config[1]=1;m.config[0x2c/4]=(u32)subsystem<<16|0x1102;
    m.codec[0]=0x10;m.codec[0x26/2]=15;m.codec[0x7c/2]=0x8384;m.codec[0x7e/2]=0x7600;
}
static void capability_test(void)
{
    size_t n;const struct snd_emu_chip_details *table=emu_linux_capabilities(&n);CHECK(n>40);
    for(size_t i=0;i<n;i++)for(unsigned rev=0;rev<8;rev++) {
        struct pci_func p={.vendor=(u16)table[i].vendor,.device=(u16)table[i].device,
            .sub_vendor=(u16)table[i].subsystem,.sub_device=(u16)(table[i].subsystem>>16),.revision=(u8)rev};
        const struct snd_emu_chip_details *expected=NULL;
        for(size_t j=0;j<n;j++)if(table[j].vendor==p.vendor && table[j].device==p.device &&
            (!table[j].subsystem || table[j].subsystem==table[i].subsystem) && (!table[j].revision || table[j].revision==rev)){expected=&table[j];break;}
        CHECK(emu_linux_capability(&p)==expected);checks++;
    }
    struct pci_func bad={.vendor=0x1102,.device=7,.class_code=4,.subclass=1};enum audio_backend_kind k;
    CHECK(!emu10k1_match(&bad,&k));bad.device=4;bad.class_code=2;CHECK(!emu10k1_match(&bad,&k));bad.class_code=4;bad.vendor=0x8086;CHECK(!emu10k1_match(&bad,&k));checks+=3;
}
static void optional_test(struct emu_linux_context *c)
{
    emu_linux_scope_enter(c);
    struct snd_emux *emu=c->chip->synth;
    CHECK(emu && c->synth_device && emu->max_voices==64 && emu->num_ports==4);
    CHECK(c->chip->get_synth_voice && emu->voices && !emu->num_voices);
    unsigned entries=0;
    bool text_seen=false,code_seen=false,disasm_seen=false;
    for(struct snd_info_entry *e=c->proc_entries;e;e=e->next) {
        CHECK(++entries<=16);
        if(!strcmp(e->name,"emu10k1")) {
            char text[8192];struct snd_info_buffer b={.buffer=text,.size=sizeof(text)};
            CHECK(e->read);e->read(e,&b);
            CHECK(b.len>0 && b.len<sizeof(text) && strstr(text,"EMU10K1"));
            struct {char text[8];char guard;} tiny={.guard=0x5a};
            b=(struct snd_info_buffer){.buffer=tiny.text,.size=sizeof(tiny.text)};
            e->read(e,&b);CHECK(b.error==-ENOSPC && !tiny.text[7] && tiny.guard==0x5a);
            text_seen=true;
        }
        if(!strcmp(e->name,"fx8010_code")) {
            u32 words[2]={0,0};CHECK(e->c.ops && e->c.ops->read);
            CHECK(e->c.ops->read(e,NULL,NULL,(char *)words,sizeof(words),0)==sizeof(words));
            CHECK(words[0]==c->dsp_expected[0] && words[1]==c->dsp_expected[1]);
            code_seen=true;
        }
        if(!strcmp(e->name,"fx8010_acode")) {
            char text[4096];struct snd_info_buffer b={.buffer=text,.size=sizeof(text)};
            CHECK(e->read);e->read(e,&b);
            CHECK(b.error==-ENOSPC && strstr(text,"FX8010 Instruction List"));
            disasm_seen=true;
        }
    }
    CHECK(text_seen && code_seen && disasm_seen);
    struct snd_info_entry *entry=NULL;
    CHECK(emu_linux_proc_new(&c->card,"emu10k1",&entry)==-EEXIST);
    /* Actual upstream sample conversion and mapped voice callbacks. */
    for(unsigned bits=0;bits<2;bits++) {
        struct snd_sf_sample sample={.v={.size=128,.end=128,.loopstart=64,.loopend=128,
            .mode_flags=SNDRV_SFNT_SAMPLE_NO_BLANK|(bits?SNDRV_SFNT_SAMPLE_8BITS|SNDRV_SFNT_SAMPLE_UNSIGNED:0)}};
        u16 data[128];for(unsigned i=0;i<128;i++)data[i]=(u16)(0x1234+i);
        CHECK(!emu->ops.sample_new(emu,&sample,emu->memhdr,data,sizeof(data)) && sample.block);
        struct snd_emu10k1_memblk *block=(void *)sample.block;
        u8 *mapped=c->chip->page_ptr_table[block->first_page];CHECK(mapped);
        CHECK(!memcmp(mapped+(sample.block->offset%PAGE_SIZE)+(bits?3:6),data,bits?128:256));
        struct snd_emux_voice *v=emu->ops.get_voice(emu,NULL);
        CHECK(v && v->ch>=0 && emu->num_voices==1);
        struct snd_midi_channel channel={0};
        v->chan=&channel;v->block=sample.block;v->apitch=0xe000;v->vtarget=0x7fff;v->ftarget=0xffff;
        v->reg=(struct soundfont_voice_info){.start=sample.v.start,.end=sample.v.end,
            .loopstart=sample.v.loopstart,.loopend=sample.v.loopend,.sample_mode=sample.v.mode_flags,
            .parm={.voldcysus=0x7f7f,.volrelease=0x7f,.modrelease=0x7f}};
        CHECK(!emu->ops.prepare(v));CHECK(block->map_locked==1);
        emu->ops.trigger(v);v->state=SNDRV_EMUX_ST_ON;
        CHECK(m.regs[0][v->ch]!=0 && (m.regs[0x12][v->ch]&0x80));
        v->avol=42;emu->ops.update(v,SNDRV_EMUX_UPDATE_VOLUME);
        CHECK((m.regs[0x19][v->ch]&255)==42);
        emu->ops.release(v);CHECK((m.regs[0x12][v->ch]&0x7f)==0x7f);
        if(bits) {
            emu_linux_synth_suspend(c);CHECK(v->ch==-1 && v->state==SNDRV_EMUX_ST_OFF);
        } else {
            emu->ops.terminate(v);emu->ops.free_voice(v);v->state=SNDRV_EMUX_ST_OFF;
        }
        CHECK(!emu->num_voices && block->map_locked==0);
        unsigned pins=m.pins,unpins=m.unpins;
        CHECK(!emu->ops.sample_free(emu,&sample,emu->memhdr) && !sample.block);
        CHECK(m.pins==pins && m.unpins==unpins && !c->error);
        v->block=NULL;v->chan=NULL;
        checks+=15;
    }
    /* Original remove detaches the PCM voice-stealing hook before free. */
    emu_linux_synth_remove(c);
    CHECK(!c->chip->synth && !c->chip->get_synth_voice && !c->synth_device);
    unsigned allocations=c->allocation_count;
    c->allocation_count=1024;
    CHECK(emu_linux_synth_create(c)==-ENOMEM && !c->synth_device);
    c->allocation_count=allocations;
    CHECK(!emu_linux_synth_create(c) && c->chip->synth && c->synth_device);
    CHECK(!c->error);checks+=13;
    emu_linux_scope_leave();
}
static void irq_not_ready(struct emu_linux_context *c)
{
    bool ready=audio_dma.state.ready;audio_dma.state.ready=false;
    CHECK(audio_dma.irq_attached && !audio_dma.proving);
    u32 cause=c->is_x?0x800:IPR_INTERVALTIMER;
    m.direct[2]=cause;
    CHECK(crystal_host_irq() && !m.direct[2]);
    CHECK(!crystal_host_irq());
    audio_dma.irq_attached=false;
    unsigned writes=m.writes;m.direct[2]=cause;
    CHECK(!crystal_host_irq() && m.direct[2]==cause && m.writes==writes);
    audio_dma.irq_attached=true;
    CHECK(crystal_host_irq() && !m.direct[2]);
    audio_dma.state.ready=ready;
}
void emu10k1_model_test(void)
{
    capability_test();
    static const unsigned classes[][3]={{2,0x8027,6},{4,0x0051,1},{4,0x2002,4},{8,0x1001,0},{8,0x2001,0},{6,0x1001,0},{2,0x4001,1}};
    for(unsigned cls=0;cls<ARRAY_SIZE(classes);cls++) {
        setup(classes[cls][0],classes[cls][1],classes[cls][2]);
        int e=crystal_host_backend_init();
        if(e)fprintf(stderr,"bring-up class %u: %d reason=%s\n",cls,e,audio_dma.reason?audio_dma.reason:"none");
        CHECK(!e && audio_dma.state.ready);
        struct emu_linux_context *c=emu_linux_context(&audio_dma);CHECK(c && (cls==5 || (c->chip && c->chip->card_capabilities)));
        irq_not_ready(c);
        if(cls!=5) {
            CHECK(m.code_writes>=(audio_dma.kind==AUDIO_EMU10K1?1024u:2048u));
            CHECK(c->chip->card_capabilities->ca0151_chip==(cls==2));
            CHECK(c->chip->card_capabilities->ca0108_chip==(cls==3 || cls==4));
        }
        if(cls==4 || cls==6)CHECK(!c->codec);
        if(cls!=5)optional_test(c);
        if(cls==0) {
            emu10k1_host_firmware_setup();emu_linux_active=c;
            const struct firmware *fw=NULL;
            CHECK(!emu_linux_firmware(&fw,"emu/hana.fw",&c->pci.dev));
            CHECK(fw && fw->size==5 && fw->data[0]==0x45 && fw->data[4]==0x42);
            CHECK(emu_linux_firmware(&fw,"../hana.fw",&c->pci.dev)==-EINVAL);
            CHECK(emu_linux_firmware(&fw,"emu/emu0404.fw",&c->pci.dev)<0);
            emu_linux_active=NULL;
            struct work_struct w={.func=mock_work,.context=c};
            /* The ring refuses every entry: the submit is the context's
             * latch and the context takes no error. */
            unsigned raises=latch_raises;
            CHECK(emu_linux_work_submit(&w));CHECK(raised_latch && raised_latch->arg==c && latch_raises==raises+1 && !c->error);
            CHECK(!emu_linux_work_submit(&w));CHECK(latch_raises==raises+1 && !c->error);run_work();CHECK(work_calls==1);
            CHECK(!raised_latch && !w.pending && !c->queued_work);
            /* Round 2: upstream's cancel_work_sync withdraws the raised latch
             * (no turn is owed for cancelled work); a turn the worker had
             * already begun, waiting for the platform mutex, finds an empty
             * context. A cancel of work that is not queued leaves the latch. */
            unsigned cancels=latch_cancels;
            CHECK(emu_linux_work_submit(&w));struct kwork_latch *owed=raised_latch;
            emu_linux_scope_enter(c);emu_linux_work_cancel(&w);emu_linux_scope_leave();
            CHECK(!raised_latch && !owed->raised && latch_cancels==cancels+1 && !w.pending && !c->queued_work);
            owed->fn(owed->arg);CHECK(work_calls==1);
            emu_linux_work_cancel(&w);CHECK(latch_cancels==cancels+1);
            CHECK(emu_linux_work_submit(&w));run_work();CHECK(work_calls==2 && !c->error && !ring_requests);
        }
        (void)crystal_host_irq();CHECK(!crystal_host_irq());
        struct audio_frame quantum[AUDIO_QUANTUM];for(unsigned i=0;i<AUDIO_QUANTUM;i++)quantum[i]=(struct audio_frame){1234,-2345};
        for(unsigned i=0;i<(cls==5?24u:12u);i++)CHECK(!audio_dma_publish(&audio_dma,quantum));
        CHECK(!audio_dma_start(&audio_dma));
        for(unsigned i=0;i<(cls==5?16u:9u);i++){sleep_ms(NULL,6);CHECK(!audio_dma_progress(&audio_dma));}
        CHECK(m.samples>0);CHECK(crystal_host_irq() && !crystal_host_irq());CHECK(c->periods[0]>0);
        CHECK(!audio_dma_stop(&audio_dma));
        if(cls==2) {
            const u32 *wide=(const u32 *)c->p16v_pcm.area;
            for(size_t i=0;i<c->p16v_pcm.bytes/4;i++)CHECK(!wide[i]);
        }
        uint32_t gen;e=audio_capture_open(&audio_dma,&gen);if(e)fprintf(stderr,"capture error=%d adapter=%d reason=%s\n",e,c->error,audio_dma.reason?audio_dma.reason:"none");CHECK(!e);sleep_ms(NULL,12);
        struct audio_frame capture[128];CHECK(audio_capture_read(&audio_dma,gen,capture,128)==128);
        CHECK(capture[0].left>0 && capture[0].right==-capture[0].left);
        CHECK(!audio_backend_suspend());CHECK(c->asleep && !(m.config[1]&4) && !audio_dma.capture.running);
        irq_not_ready(c);
        CHECK(!audio_backend_resume());CHECK((cls==5 || !c->asleep) && audio_dma.state.ready);
        irq_not_ready(c);
        CHECK(audio_dma.capture.running && audio_dma.capture.generation==gen);
        sleep_ms(NULL,12);
        CHECK(audio_capture_read(&audio_dma,gen,capture,128)==128);
        CHECK(capture[0].left>0 && capture[0].right==-capture[0].left);
        CHECK(!audio_capture_close(&audio_dma,gen));
        /* Round 2: the release with the context's latch raised (the state an
         * unload of EMU10K1.CKM must survive). The release withdraws it with
         * kwork_latch_cancel_sync after the platform mutex is dropped; the
         * work never runs and nothing stays raised. */
        static struct work_struct held;held=(struct work_struct){.func=mock_work,.context=c};
        unsigned shutdowns=latch_shutdowns,found=shutdown_raised,ran=work_calls;
        CHECK(emu_linux_work_submit(&held) && raised_latch && raised_latch->arg==c);
        crystal_host_backend_shutdown();
        CHECK(latch_shutdowns==shutdowns+1 && shutdown_raised==found+1 && !shutdown_locked && !raised_latch && work_calls==ran);
        CHECK(!audio_dma.state.quarantine && !emu_linux_context(&audio_dma) && !audio_dma.touched);CHECK(m.pins==m.unpins);
        unsigned writes=m.writes;crystal_host_backend_shutdown();CHECK(m.writes==writes);
        checks+=28;
    }
    for(unsigned fault=0;fault<6;fault++) {
        setup(4,0x2002,4);
        if(fault==0)m.gone=true;
        if(fault==1)m.no_progress=true;
        if(fault==2)m.codec_missing=true;
        if(fault==3)m.code_drop=true;
        if(fault==4){m.config[1]|=1u<<20;m.config[0x34/4]=0x50;m.config[0x50/4]=1;m.config[0x54/4]=3;}
        if(fault==5)m.regs[0][0]=0x40000000;
        CHECK(crystal_host_backend_init()<0);
        CHECK(!audio_dma.state.quarantine && !emu_linux_context(&audio_dma));
        CHECK(m.pins==m.unpins);if(fault==4)CHECK(!m.writes);checks+=3;
    }
    for(unsigned fault=0;fault<4;fault++) {
        setup(4,0x2002,4);CHECK(!crystal_host_backend_init());
        struct emu_linux_context *c=emu_linux_context(&audio_dma);
        unsigned pins=m.pins;
        if(fault==0)m.dsp_stuck=true;
        if(fault==1)m.master_stuck=true;
        if(fault==2)m.restore_stuck=true;
        if(fault==3){CHECK(!audio_dma.ops->start(&audio_dma,true));m.stop_stuck=true;}
        crystal_host_backend_shutdown();
        CHECK(audio_dma.state.quarantine && emu_linux_context(&audio_dma)==c);
        CHECK(c->allocations && m.pins==pins && m.unpins==0);
        m.dsp_stuck=m.master_stuck=m.restore_stuck=m.stop_stuck=false;
        crystal_host_external_reset();
        emu10k1_host_cold_reset();
        crystal_host_backend_shutdown();
        CHECK(!audio_dma.state.quarantine && !emu_linux_context(&audio_dma));
        CHECK(m.pins==m.unpins);checks+=6;
    }
    setup(4,0x2002,4);CHECK(!crystal_host_backend_init());
    m.irq_stuck=true;m.direct[2]=0x80000000u;m.direct[0x28/4]=0x1000;
    CHECK(crystal_host_irq());CHECK(emu_linux_context(&audio_dma)->irq_reads<=66 && audio_dma.inhibited);
    m.irq_stuck=false;crystal_host_backend_shutdown();CHECK(!audio_dma.state.quarantine);
    puts("EMU10K1 model PASS: capability table, seven chip classes, DSP load, PCM/P16V playback, capture, IRQ, PM, faults/quarantine");
    printf("EMU10K1 checks: %u\n",checks);
}
