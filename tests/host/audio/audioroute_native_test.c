/* Execute the real registry/PMM provider against independent register, memory,
 * lease and pin models. Deliberate permanent quarantines run in child fixtures. */
#include "audioroute_model.inc"
#undef kmalloc
#undef kfree
struct ciuki_boot_info g_boot;
struct audio_state audio;
static struct audio_dma_device device;
static struct pci_func companion_function;
static u8 companion_config[256];
static bool companion_present;
static struct resource resources[128];
static unsigned resource_count,ticket,heap_live,page_live,cache_calls;
static unsigned fail_heap,heap_attempt,fail_pmm,pmm_attempt,fail_pin,pin_attempt,fail_cache;
static bool bad_route,bad_restore,ignore_bme;
static unsigned allocation_cursor=16;
static u8 memory[2*1024*1024] __attribute__((aligned(4096)));
static bool used[sizeof(memory)/4096],pinned[sizeof(memory)/4096],uncached[sizeof(memory)/4096];
void kmutex_lock(struct kmutex *p) {(void)p;}
/* fx-vmac97: the owner's channel_reset and probe-step records. */
static char klog_reset[256],klog_probe[256];
void klog(const char *fmt,...)
{
    char line[512];va_list ap;va_start(ap,fmt);int n=vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);
    CHECK(n>0 && n<255); /* one kernel klog line, never truncated */
    if(!strncmp(line,"[audio] audioroute channel_reset ",33))memcpy(klog_reset,line,(size_t)n+1);
    if(!strncmp(line,"[audio] audioroute probe failed ",32))memcpy(klog_probe,line,(size_t)n+1);
}
void kmutex_unlock(struct kmutex *p) {(void)p;}
void *kmalloc(size_t n)
{
    if(++heap_attempt==fail_heap)return 0;
    void *p=malloc(n);if(p)heap_live++;return p;
}
void kfree(void *p) {CHECK(heap_live);heap_live--;free(p);}
void *crystal_host_p2v(u32 phys) {CHECK(phys<sizeof(memory));return memory+phys;}
u32 pmm_alloc_dma_run(u32 pages,u32 align)
{
    CHECK(align==1);if(++pmm_attempt==fail_pmm)return 0;
    for(unsigned k=0;k<sizeof(used)-16;k++) {
        unsigned i=16+(allocation_cursor-16+k)%(sizeof(used)-16);
        if(i+pages>sizeof(used))continue;
        unsigned j=0;while(j<pages && !used[i+j])j++;
        if(j!=pages)continue;
        for(j=0;j<pages;j++)used[i+j]=true;
        page_live+=pages;allocation_cursor=i+pages;
        if(allocation_cursor>=sizeof(used))allocation_cursor=16;return i*4096;
    }
    return 0;
}
void pmm_free(u32 phys)
{
    CHECK(!(phys&4095) && used[phys/4096] && !pinned[phys/4096] && !uncached[phys/4096]);
    used[phys/4096]=false;CHECK(page_live);page_live--;
}
int mm_pin(struct mm_pin *p)
{
    if(++pin_attempt==fail_pin)return -ENOMEM;
    CHECK(!p->ticket);
    for(unsigned i=0;i<p->pages;i++) {CHECK(used[p->first_pfn+i] && !pinned[p->first_pfn+i]);pinned[p->first_pfn+i]=true;}
    p->ticket=++ticket;return 0;
}
bool mm_pin_valid(const struct mm_pin *p,u32 generation)
{
    if(!p->ticket || generation!=p->generation)return false;
    for(unsigned i=0;i<p->pages;i++)if(!pinned[p->first_pfn+i])return false;
    return true;
}
int mm_unpin(struct mm_pin *p,u32 generation)
{
    CHECK(mm_pin_valid(p,generation));
    for(unsigned i=0;i<p->pages;i++)pinned[p->first_pfn+i]=false;
    return 0;
}
int vmm_dma_uncached(u32 phys,u32 pages,bool value)
{
    if(++cache_calls==fail_cache)return -EIO;
    for(unsigned i=0;i<pages;i++) {CHECK(used[phys/4096+i]);uncached[phys/4096+i]=value;}
    return 0;
}
int registry_claim(enum res_type type,u32 start,u32 end,const char *owner,bool share)
{
    unsigned i;for(i=0;i<resource_count;i++) {
        const struct resource *r=&resources[i];
        CHECK(r->state==RS_RELEASED || r->type!=type || end<=r->start || start>=r->end || (share && r->shareable));
    }
    for(i=0;i<resource_count && resources[i].state!=RS_RELEASED;i++);
    CHECK(i<128);if(i==resource_count)resource_count++;
    resources[i]=(struct resource){type,start,end,owner,++ticket,RS_CLAIMED,share};return (int)i;
}
const struct resource *registry_get(unsigned h) {CHECK(h<resource_count);return &resources[h];}
bool registry_valid(int h,gen_t generation)
{return h>=0 && (unsigned)h<resource_count && resources[h].generation==generation && resources[h].state!=RS_RELEASED && resources[h].state!=RS_QUARANTINED;}
int registry_activate(int h,gen_t generation)
{CHECK(registry_valid(h,generation));CHECK(resources[h].state==RS_CLAIMED);resources[h].state=RS_ACTIVE;return 0;}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{CHECK(registry_valid(h,generation));CHECK(resources[h].state==RS_ACTIVE);CHECK(proof(h,generation));resources[h].state=RS_QUIESCING;return 0;}
int registry_release(int h,gen_t generation)
{CHECK(registry_valid(h,generation));CHECK(resources[h].state==RS_CLAIMED || resources[h].state==RS_QUIESCING);resources[h].state=RS_RELEASED;return 0;}
int registry_quarantine(int h,gen_t generation)
{CHECK(registry_valid(h,generation));resources[h].state=RS_QUARANTINED;return 0;}
unsigned pci_count(void) {return companion_present?2:1;}
const struct pci_func *pci_get(unsigned i) {CHECK(i<pci_count());return i?&companion_function:&device.pci;}
u32 audio_pci_read(const struct ac97_io *io,const struct pci_func *p,unsigned off)
{
    (void)io;CHECK(p->vendor==device.pci.vendor);u32 v;CHECK(!(off&3) && off<256);memcpy(&v,(p->device==0x3068?companion_config:m.config)+off,4);return v;
}
void audio_pci_write(const struct ac97_io *io,const struct pci_func *p,unsigned off,u32 value,unsigned width)
{
    (void)io;CHECK(p->vendor==device.pci.vendor);CHECK(off+width<=256);m.writes++;
    if(ignore_bme && off==4)value&=~4u;
    if(!bad_restore || value!=1 || off!=4)memcpy((p->device==0x3068?companion_config:m.config)+off,&value,width);
}
bool audio_pci_routed(const struct ac97_io *io,const struct pci_func *p)
{(void)io;(void)p;return !bad_route;}
bool via82xx_match(const struct pci_func *p,enum audio_backend_kind *kind)
{if(p->vendor!=0x1106 || (p->device!=0x3058 && p->device!=0x3059))return false;*kind=p->device==0x3058?AUDIO_VIA686:AUDIO_VIA8233;return true;}
int ac97_platform_resources(struct audio_dma_device *d) {(void)d;return 0;}
int ac97_platform_admit(struct audio_dma_device *d) {CHECK(d==&device);return bad_route?-ENODEV:0;}
u32 audio_hw_read(struct audio_dma_device *d,unsigned off,unsigned width) {return d->io.read(d->io.cookie,d->base+off,width);}
int audio_dma_codec_prepare(struct audio_dma_device *d,int (*read)(struct audio_dma_device *,u16,u16 *),int (*write)(struct audio_dma_device *,u16,u16))
{
    (void)write;u16 hi,lo;int e=read(d,0x7c,&hi);if(!e)e=read(d,0x7e,&lo);
    if(!e)d->state.codec_id=(u32)hi<<16|lo;return e;
}
int audio_dma_codec_mute(struct audio_dma_device *d,bool mute,int (*write)(struct audio_dma_device *,u16,u16))
{return write(d,2,mute?0x8000:0);}
static void claim_slot(unsigned slot,enum res_type type,u32 start,u32 bytes)
{
    int h=registry_claim(type,start,start+bytes,"audioroute-test",type==RES_IRQ);
    device.claims[slot]=h;device.generations[slot]=resources[h].generation;
    CHECK(!registry_activate(h,resources[h].generation));
}
static void setup_native(bool via,unsigned vendor,unsigned id,unsigned revision)
{
    CHECK(!heap_live && !page_live && !audioroute_active);
    setup(via,revision);memset(&device,0,sizeof(device));
    memset(resources,0,sizeof(resources));resource_count=0;
    fail_heap=heap_attempt=fail_pmm=pmm_attempt=fail_pin=pin_attempt=fail_cache=cache_calls=0;
    bad_route=bad_restore=ignore_bme=companion_present=false;
    m.ali=vendor==0x10b9;m.sis=vendor==0x1039;
    for(unsigned i=0;i<8;i++)device.claims[i]=-1;
    device.io=m.c.io;device.ops=&audioroute_native_ops;device.name="audioroute-test";
    device.kind=via?(id==0x3058?AUDIO_VIA686:AUDIO_VIA8233):AUDIO_ICH;
    device.state.irq=11;device.base=via||m.ali?0x1000:0x2000;
    device.bytes=256;device.command=1;
    device.audioroute_nam=0x1000;device.audioroute_nam_bytes=256;
    device.pci=(struct pci_func){.vendor=(u16)vendor,.device=(u16)id,.revision=(u8)revision,
        .class_code=4,.subclass=1,.command=1,.irq_line=11,.irq_pin=1,.bar={0x1001,via||m.ali?0:0x2001}};
    u32 val=(u32)id<<16|vendor;memcpy(m.config,&val,4);m.config[4]=1;
    memcpy(m.config+0x10,device.pci.bar,24);
    claim_slot(0,RES_PORT,device.base,device.bytes);claim_slot(1,RES_IRQ,11,1);
    if(!via && !m.ali)claim_slot(7,RES_PORT,0x1000,256);
    device.dma_pages=AUDIO_HW_BYTES/4096;device.phys=pmm_alloc_dma_run(device.dma_pages,1);
    device.pcm=P2V(device.phys);audio.commitment_pages=device.dma_pages;
    claim_slot(4,RES_MMIO,device.phys,AUDIO_HW_BYTES);
    device.playback_pins[0]=(struct mm_pin){.generation=device.generations[4],.first_pfn=device.phys/4096,.pages=device.dma_pages};
    CHECK(!mm_pin(&device.playback_pins[0]));
}
static void payload_release(void)
{
    CHECK(!device.audioroute);
    CHECK(!mm_unpin(&device.playback_pins[0],device.playback_pins[0].generation));
    for(unsigned i=0;i<device.dma_pages;i++)pmm_free(device.phys+i*4096);
    audio.commitment_pages-=device.dma_pages;
    CHECK(!heap_live && !page_live && !audio.commitment_pages && !audioroute_active);
}
static void capture_open(void)
{
    device.capture.pages=AUDIO_HW_BYTES/4096;device.capture.phys=pmm_alloc_dma_run(device.capture.pages,1);
    CHECK(device.capture.phys);device.capture.pcm=P2V(device.capture.phys);
    device.capture.pin=(struct mm_pin){.generation=123,.first_pfn=device.capture.phys/4096,.pages=device.capture.pages};
    CHECK(!mm_pin(&device.capture.pin));
}
static void capture_free(void)
{
    CHECK(!mm_unpin(&device.capture.pin,123));
    for(unsigned i=0;i<device.capture.pages;i++)pmm_free(device.capture.phys+i*4096);
    memset(&device.capture,0,sizeof(device.capture));
}
static void cycle(void)
{
    CHECK(!device.ops->prepare(&device));CHECK(device.audioroute && !audioroute_active);
    CHECK(!device.ops->start(&device,false));
    int stop_result=device.ops->halt(&device);
    if(stop_result)fprintf(stderr,"native STOP %04x:%04x rev=%u error=%d\n",device.pci.vendor,device.pci.device,device.pci.revision,stop_result);
    CHECK(!stop_result);
    /* Repeated capture opens prove descriptor slots are reused and closed
     * streams detach before the payload pin/pages are retired. */
    u32 previous_capture=0;
    for(unsigned i=0;i<140;i++) {
        capture_open();CHECK(device.capture.phys!=previous_capture);previous_capture=device.capture.phys;CHECK(!device.capture_ops->start(&device));
        CHECK(!device.capture_ops->halt(&device));capture_free();
    }
    CHECK(!device.ops->mute(&device,true));
    int release_result=audioroute_native_release(&device);
    if(release_result)fprintf(stderr,"native release %04x:%04x rev=%u error=%d reason=%s\n",device.pci.vendor,device.pci.device,device.pci.revision,release_result,device.reason?device.reason:"none");
    CHECK(!release_result);CHECK(m.config[4]==1);payload_release();
}
static void fault(unsigned which)
{
    setup_native(which==7,which==7?0x1106:0x8086,which==7?0x3059:which==5?0x7195:0x2415,0x30);
    unsigned writes=m.writes;
    if(which==0)bad_route=true;
    if(which==1)resources[device.claims[1]].generation++;
    if(which==2)m.config[0]=0xff;
    if(which==8)m.config[0x10]^=0x10;
    if(which==10 || which==11) {
        m.config[6]|=0x10;m.config[0x34]=0x60;m.config[0x60]=1;
        if(which==10)m.config[0x64]=3;else m.config[0x61]=0x60;
    }
    if(which==12) {
        /* fx-vmac97: engines that stay unhalted after the Linux CR=0/RR
         * sequence. BME is never set; the touched owner keeps its leases. */
        m.stop_stuck=true;klog_reset[0]=klog_probe[0]=0;
        CHECK(device.ops->prepare(&device)==-EBUSY);CHECK(!(m.config[4]&4));CHECK(m.bm[0x0b]==0);
        CHECK(!strcmp(device.reason,"audioroute_probe_failed"));
        CHECK(strstr(klog_reset,"controller=8086:2415 channels=3 unhalted=07 result=failed error=-16 port=00 cr=00 sr=0000"));
        CHECK(strstr(klog_probe,"step=channel_reset detail=engine_not_halted error=-16"));
        CHECK(strstr(klog_probe,"cnt=") && strstr(klog_probe,"sr=0000,0000,0000"));
        unsigned pages=page_live,objects=heap_live;
        CHECK(audioroute_native_release(&device)<0);CHECK(device.audioroute && device.state.quarantine);
        CHECK(page_live==pages && heap_live==objects);
        CHECK(!strcmp(device.reason,"audioroute_stop_unproved"));return;
    }
    if(which<3 || which==8 || which==10 || which==11) {
        CHECK(device.ops->prepare(&device)<0);CHECK(m.writes==writes);
        CHECK(!audioroute_native_release(&device));payload_release();return;
    }
    CHECK(!device.ops->prepare(&device));
    if(which==6) {
        capture_open();CHECK(!mm_unpin(&device.capture.pin,123));
        unsigned before=m.writes;CHECK(device.capture_ops->start(&device)==-EACCES);CHECK(m.writes==before);
        /* Fixture restores its CPU-only token before normal destruction. */
        device.capture.pin.ticket=0;CHECK(!mm_pin(&device.capture.pin));
        capture_free();CHECK(!audioroute_native_release(&device));payload_release();return;
    }
    if(which==9) {
        device.irq_attached=true;unsigned pages=page_live,objects=heap_live;
        CHECK(audioroute_native_release(&device)==-EBUSY);CHECK(page_live==pages && heap_live==objects);
        device.irq_attached=false;CHECK(!audioroute_native_release(&device));payload_release();return;
    }
    if(which==7) {
        CHECK(!device.ops->start(&device,false));
        /* VT8233 stuck ACTIVE cannot authorize reset or page release. */
        m.bm[0]=0x80;m.stop_stuck=true;unsigned before=m.writes;
        CHECK(device.ops->halt(&device)<0);CHECK(device.state.quarantine);
        CHECK(m.writes==before+1); /* TERMINATE only, never RESET */
    } else if(which==3) {
        CHECK(!device.ops->start(&device,false));m.stop_stuck=true;
        CHECK(device.ops->halt(&device)<0);CHECK(device.state.quarantine);
        CHECK(m.bm[0x1b]==0); /* no RESET after unproved halt */
    } else if(which==4)bad_restore=true;
    else if(which==5)fail_cache=cache_calls+1;
    unsigned pages=page_live,objects=heap_live;
    CHECK(audioroute_native_release(&device)<0);CHECK(device.audioroute && device.state.quarantine);
    CHECK(page_live==pages && heap_live==objects);
    for(unsigned i=0;i<resource_count;i++)if(resources[i].type==RES_MMIO &&
        resources[i].start!=device.phys && resources[i].state!=RS_RELEASED)CHECK(resources[i].state==RS_QUARANTINED);
    writes=m.writes;CHECK(audioroute_native_release(&device)<0);CHECK(m.writes==writes);
    /* All retained objects are reachable through the permanent owner. The
     * process exits with quarantine intact; this never unpins uncertain DMA. */
}
static void heap_failure(unsigned nth)
{
    setup_native(false,0x8086,0x2415,0x30);fail_heap=heap_attempt+nth;
    int e=device.ops->prepare(&device);
    CHECK(e<0);CHECK(!audioroute_native_release(&device));payload_release();
}
static void companion_ownership(void)
{
    setup_native(true,0x1106,0x3059,0x30);
    companion_function=(struct pci_func){.vendor=0x1106,.device=0x3068,.fn=1,.class_code=7,.subclass=3,.bar={0x3001}};
    memset(companion_config,0,sizeof(companion_config));u32 id=0x30681106;memcpy(companion_config,&id,4);id=0x3001;memcpy(companion_config+0x10,&id,4);
    companion_present=true;
    CHECK(!device.ops->prepare(&device));CHECK(companion_config[0x44]==0x40);
    bool claimed=false;for(unsigned i=0;i<resource_count;i++)if(resources[i].start==0x3000 && resources[i].state==RS_ACTIVE)claimed=true;
    CHECK(claimed);CHECK(!audioroute_native_release(&device));CHECK(!companion_config[0x44]);
    for(unsigned i=0;i<resource_count;i++)if(resources[i].start==0x3000)CHECK(resources[i].state==RS_RELEASED);
    payload_release();
    setup_native(true,0x1106,0x3059,0x30);companion_present=true;companion_function.command=5;
    unsigned writes=m.writes;CHECK(device.ops->prepare(&device)==-EBUSY);CHECK(m.writes==writes);
    CHECK(!audioroute_native_release(&device));payload_release();
}
static void cursor_and_irq_guards(void)
{
    for(unsigned via=0;via<2;via++) {
        setup_native(via,via?0x1106:0x8086,via?0x3059:0x2415,0x30);
        CHECK(!device.ops->prepare(&device) && !device.ops->start(&device,false));
        unsigned frame=0;
        if(via) {u32 count=2u<<24|768;memcpy(m.bm+12,&count,4);}
        else {m.bm[0x14]=3;u16 count=400;memcpy(m.bm+0x18,&count,2);}
        CHECK(!device.ops->cursor(&device,&frame));CHECK(frame==(via?576u:824u));
        unsigned off=via?12:0x14;u32 saved;memcpy(&saved,m.bm+off,4);
        if(via) {u32 bad=32u<<24|768;memcpy(m.bm+off,&bad,4);}else m.bm[off]=32;
        CHECK(device.ops->cursor(&device,&frame)==-EIO);memcpy(m.bm+off,&saved,4);
        audioroute_active=&m.c;(void)device.ops->ack(&device);CHECK(audioroute_active==&m.c);audioroute_active=0;
        m.gone=true;unsigned writes=m.writes;
        CHECK(device.ops->cursor(&device,&frame)==-EIO && !device.ops->ack(&device));CHECK(m.writes==writes);
        m.gone=false;CHECK(!device.ops->halt(&device));CHECK(!audioroute_native_release(&device));payload_release();
    }
}
static void board_quirks(void)
{
    static const struct {u16 vendor,device;} boards[]={
        {0x0e11,0x000e}, /* HP/master binding */
        {0x10cf,0x12f2}, /* swapped headphone master */
        {0x1014,0x0534}, /* inverted EAPD */
        {0x0e11,0x0860}, /* EAPD mute LED */
        {0x1028,0x0186}, /* bound HP and mute LED */
        {0x1043,0x80f3}, /* AD microphone sharing */
        {0x1014,0x1f00}, /* Realtek jack detect */
    };
    for(unsigned i=0;i<sizeof(boards)/sizeof(boards[0]);i++) {
        setup_native(false,0x8086,0x2415,0x30);
        device.pci.sub_vendor=boards[i].vendor;device.pci.sub_device=boards[i].device;
        m.codec[0]=0x10;
        if(i==6) {m.codec[0x7c/2]=0x414c;m.codec[0x7e/2]=0x4781;}
        u16 original[64];memcpy(original,m.codec,sizeof(original));
        CHECK(!device.ops->prepare(&device));
        if(i==5)CHECK(m.codec[0x74/2]&0x0200);
        if(i==6)CHECK((m.codec[0x7a/2]&0x21)==0x21 && (m.codec[0x74/2]&0x0800));
        CHECK(!device.voice_codec_write(&device,2,0x8101));
        if(i==0 || i==4)CHECK(m.codec[4/2]==0x8101);
        if(i==1)CHECK(m.codec[4/2]==0x8101 && m.codec[2/2]==original[2/2]);
        if(i==3 || i==4)CHECK(m.codec[0x26/2]&0x8000);
        CHECK(!device.voice_codec_write(&device,2,0));
        if(i==3 || i==4)CHECK(!(m.codec[0x26/2]&0x8000));
        if(i==2) {
            CHECK(!device.voice_codec_write(&device,0x26,0));
            CHECK(m.codec[0x26/2]&0x8000);
            u16 logical;CHECK(!device.voice_codec_read(&device,0x26,&logical));CHECK(!(logical&0x8000));
        }
        CHECK(!audioroute_native_release(&device));
        CHECK(!memcmp(original,m.codec,sizeof(original)));payload_release();
    }
}
int main(int argc,char **argv)
{
    if(argc==2) {fault((unsigned)strtoul(argv[1],0,10));printf("audioroute native fault %s PASS: %u checks\n",argv[1],checks);return 0;}
    companion_ownership();cursor_and_irq_guards();board_quirks();
    const struct pci_device_id *id;
    for(id=audioroute_driver_intel8x0_driver()->id_table;id->vendor;id++) {
        setup_native(false,id->vendor,id->device,0x30);cycle();
    }
    for(unsigned rev=0;rev<256;rev++) {setup_native(true,0x1106,0x3059,rev);cycle();}
    setup_native(true,0x1106,0x3058,0x30);cycle();
    setup_native(true,0x1106,0x3059,0x30);ignore_bme=true;cycle();
    for(unsigned which=0;which<2;which++) {
        setup_native(false,0x8086,0x2415,0x30);
        if(which)fail_pin=pin_attempt+1;else fail_pmm=pmm_attempt+1;
        CHECK(device.ops->prepare(&device)<0);CHECK(!audioroute_native_release(&device));payload_release();
    }
    for(unsigned i=0;i<3;i++)fault(i);
    setup_native(false,0x8086,0x2415,0x30);CHECK(!device.ops->prepare(&device));
    unsigned allocations=heap_attempt;CHECK(!audioroute_native_release(&device));payload_release();
    for(unsigned i=1;i<=allocations;i++)heap_failure(i);
    printf("audioroute native provider PASS: %u checks\n",checks);return 0;
}
