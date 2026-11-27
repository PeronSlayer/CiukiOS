#include "audioroute_model.inc"
static void close_clean(void)
{
    CHECK(audioroute_close(&m.c)==0);CHECK(!audioroute_active);
    CHECK(m.allocations==m.frees);CHECK(m.leases==m.releases);
}
static void pcm_cycle(unsigned stream)
{
    struct snd_pcm *p=m.c.pcm[0];CHECK(p);
    struct snd_pcm_substream *s=p->streams[stream].substream;CHECK(s && s->ops);
    CHECK(s->ops->open(s)==0);
    struct snd_pcm_runtime *r=s->runtime;
    r->format=2;r->channels=2;r->rate=48000;r->sample_bits=16;
    r->buffer_size=8192;r->period_size=256;r->periods=32;
    r->dma_bytes=32768;r->dma_addr=0x100000u+stream*0x10000u;r->dma_area=calloc(1,r->dma_bytes);CHECK(r->dma_area);
    struct snd_pcm_hw_params hp={48000,1024,32,32768,2};
    int e=s->ops->hw_params(s,&hp);if(e)fprintf(stderr,"hw_params via=%d stream=%u error=%d context=%d max=%zu bytes=%zu\n",m.via,stream,e,m.c.error,p->buffer_max,r->dma_bytes);
    CHECK(e==0);CHECK(s->ops->prepare(s)==0);
    const u32 *bd=0;
    for(unsigned j=0;j<m.c.dmas;j++)if(m.c.dma[j].buffer.area)bd=(const u32 *)m.c.dma[j].buffer.area;
    CHECK(bd);
    if(!m.via)bd+=stream ? 0 : 64; /* PI/PO lists are 256 bytes apart. */
    for(unsigned i=0;i<32;i++) {
        CHECK(bd[2*i]==r->dma_addr+i*1024);
        CHECK(bd[2*i+1]==(m.via ? 1024u|(i==31?0x80000000u:0x40000000u) :
            0x80000000u|(m.sis?1024u:512u)));
    }
    CHECK(s->ops->trigger(s,SNDRV_PCM_TRIGGER_START)==0);
    CHECK(s->ops->trigger(s,SNDRV_PCM_TRIGGER_SUSPEND)==0);
    CHECK(s->ops->trigger(s,SNDRV_PCM_TRIGGER_STOP)==0);
    void *payload=r->dma_area;
    CHECK(s->ops->hw_free(s)==0);CHECK(s->ops->close(s)==0);free(payload);
    CHECK(!m.c.error);
}
static void test_full_drivers(void)
{
    /* The full registered tables, not regex excerpts, have 23 and 2 rows. */
    const struct pci_device_id *id=audioroute_driver_intel8x0_driver()->id_table;
    unsigned ids=0;for(;id->vendor;id++)ids++;CHECK(ids==23);
    id=audioroute_driver_via82xx_driver()->id_table;ids=0;for(;id->vendor;id++)ids++;CHECK(ids==2);
    for(id=audioroute_driver_intel8x0_driver()->id_table;id->vendor;id++) {
        setup(false,0x30);m.c.pci.vendor=(u16)id->vendor;m.c.pci.device=(u16)id->device;
        m.ali=id->vendor==0x10b9;m.sis=id->vendor==0x1039;
        if(m.ali) {m.c.bar[0].bytes=256;m.c.bar[1].address=0;m.c.bar[1].bytes=0;}
        int e=audioroute_probe(&m.c,false);
        if(e)fprintf(stderr,"probe ID=%04x:%04x error=%d context=%d\n",id->vendor,id->device,e,m.c.error);
        CHECK(e==0);CHECK(m.dma_type==(id->device==0x7195 ? 5u : 2u));
        pcm_cycle(0);pcm_cycle(1);close_clean();
    }
    for(unsigned revision=0;revision<256;revision++) {
        setup(true,revision);CHECK(audioroute_probe(&m.c,true)==0);
        pcm_cycle(0);pcm_cycle(1);close_clean();
    }
    for(unsigned which=0;which<4;which++) {
        setup(which!=0,which==2?0x40:which==3?0x70:0x30);
        if(which==1)m.c.pci.device=0x3058;
        int e=audioroute_probe(&m.c,m.via);
        if(e)fprintf(stderr,"probe which=%u error=%d context=%d ticks=%llu\n",which,e,m.c.error,(unsigned long long)m.ticks);
        CHECK(e==0);CHECK(m.c.registered && m.c.interrupt);CHECK(m.ticks<7000);
        pcm_cycle(0);pcm_cycle(1);
        /* Capture reopen gets a fresh payload address and table binding. */
        pcm_cycle(1);close_clean();
    }
}
static void test_stuck_trigger(void)
{
    setup(false,0x30);CHECK(audioroute_probe(&m.c,false)==0);
    struct snd_pcm_substream *s=m.c.pcm[0]->streams[0].substream;
    CHECK(s->ops->open(s)==0);
    struct snd_pcm_runtime *r=s->runtime;
    r->format=2;r->channels=2;r->rate=48000;r->sample_bits=16;
    r->buffer_size=8192;r->period_size=256;r->periods=32;
    r->dma_addr=0x100000;r->dma_bytes=32768;r->dma_area=calloc(1,32768);CHECK(r->dma_area);
    struct snd_pcm_hw_params hp={48000,1024,32,32768,2};
    CHECK(s->ops->hw_params(s,&hp)==0);CHECK(s->ops->prepare(s)==0);
    CHECK(s->ops->trigger(s,SNDRV_PCM_TRIGGER_START)==0);
    m.stop_stuck=true;unsigned reads=m.reads;
    CHECK(s->ops->trigger(s,SNDRV_PCM_TRIGGER_STOP)==-EIO);
    CHECK(m.reads-reads==10000 && m.c.quarantine && !m.frees && !m.releases);
    CHECK(m.bm[0x1b]==0); /* no RESETREGS write after unproved STOP */
    CHECK(audioroute_close(&m.c)==-EIO);
    void *payload=r->dma_area;
    m.c.quarantine=false;m.stop_stuck=false;close_clean();free(payload);
}
static void test_services(void)
{
    setup(true,0x30);CHECK(audioroute_bind(&m.c)==0);
    CHECK(audioroute_enable(&m.c.pci)==0);CHECK(audioroute_regions(&m.c.pci,"test")==0);
    unsigned before=m.writes;
    CHECK(audioroute_port_read(0xfff,1)==UINT32_MAX);
    audioroute_port_write(0x1100,0,1);audioroute_port_write(0x1001,0,4);CHECK(m.writes==before);
    CHECK(audioroute_array(SIZE_MAX,2,true)==0);CHECK(audioroute_alloc(0,true)==0);
    close_clean();
    /* All-ones and stuck completion never spin indefinitely or reset DMA. */
    setup(false,0x30);CHECK(audioroute_bind(&m.c)==0);
    CHECK(audioroute_enable(&m.c.pci)==0);CHECK(audioroute_regions(&m.c.pci,"test")==0);
    m.stop_stuck=true;unsigned reads=m.reads;
    CHECK(audioroute_wait8((void *)0x2016,1,1)==-ETIMEDOUT);
    CHECK(m.reads-reads==10000 && m.c.quarantine);
    CHECK(audioroute_close(&m.c)==-EIO && !m.frees);
    m.c.quarantine=false;m.stop_stuck=false;close_clean();
    setup(false,0x30);CHECK(audioroute_bind(&m.c)==0);
    CHECK(audioroute_enable(&m.c.pci)==0);CHECK(audioroute_regions(&m.c.pci,"test")==0);
    m.gone=true;reads=m.reads;
    CHECK(audioroute_wait8((void *)0x2016,1,1)==-EIO);
    CHECK(m.reads-reads==1 && m.c.quarantine);m.c.quarantine=false;close_clean();
    setup(true,0x30);m.enable_error=-ENODEV;
    CHECK(audioroute_probe(&m.c,true)==-ENODEV);CHECK(!m.writes);close_clean();
    setup(true,0x30);m.c.pci.class=0x070300;
    CHECK(audioroute_probe(&m.c,true)==-ENODEV);CHECK(!audioroute_active && !m.writes);
    /* Allocation failure after partial object construction must unwind. */
    setup(true,0x30);CHECK(audioroute_probe(&m.c,true)==0);
    unsigned allocations=m.allocations;close_clean();
    for(unsigned n=1;n<=allocations;n++) {
        setup(true,0x30);m.allocation_failure=n;
        int e=audioroute_probe(&m.c,true);CHECK(e<0);close_clean();
    }
    /* A failed master readback can follow a posted write: teardown must
     * still prove stop and restore state. A second bind cannot reset it. */
    setup(true,0x30);CHECK(audioroute_bind(&m.c)==0);
    CHECK(audioroute_enable(&m.c.pci)==0);CHECK(audioroute_regions(&m.c.pci,"test")==0);
    m.master_error=-EIO;audioroute_master(&m.c.pci);
    CHECK(m.c.touched && m.c.error==-EIO && m.writes==1);
    CHECK(audioroute_bind(&m.c)==-EBUSY);close_clean();CHECK(m.stops==1 && m.restores==1);
    /* Malformed granted DMA leases are retained rather than lost on error. */
    setup(false,0x30);m.bad_dma=true;CHECK(audioroute_probe(&m.c,false)<0);
    CHECK(m.c.quarantine && m.leases==1 && !m.releases);
    unsigned freed=m.frees;
    CHECK(audioroute_close(&m.c)==-EIO && m.frees==freed);
    m.c.quarantine=false;close_clean();
    /* The exact upstream Intel board quirk must reach the platform hook;
     * its failure is fatal even though upstream ignores the return value. */
    setup(false,0x30);m.c.pci.subsystem_vendor=0x0e11;m.c.pci.subsystem_device=0x000e;
    m.tune_error=-ENOTSUP;CHECK(audioroute_probe(&m.c,false)==-ENOTSUP);
    CHECK(m.tunes==1 && !m.c.registered);close_clean();
    /* Uninstantiated VIA8233A SPDIF has no port; no port-zero reset. */
    setup(true,0x40);m.codec[0x28/2]=0;CHECK(audioroute_probe(&m.c,true)==0);
    pcm_cycle(0);pcm_cycle(1);close_clean();
    /* Restore and DMA-release failures retain every allocation and lease. */
    for(unsigned which=0;which<2;which++) {
        setup(false,0x30);CHECK(audioroute_probe(&m.c,false)==0);
        m.restore_stuck=which==0;m.dma_free_stuck=which==1;
        CHECK(audioroute_close(&m.c)==-EIO);
        CHECK(m.c.quarantine && !m.frees && !m.releases && audioroute_active==&m.c);
        CHECK(audioroute_close(&m.c)==-EIO);
        m.c.quarantine=false;m.restore_stuck=false;m.dma_free_stuck=false;close_clean();
    }
    setup(true,0x30);CHECK(audioroute_probe(&m.c,true)==0);
    unsigned allocated=m.allocations;m.stop_stuck=true;
    CHECK(audioroute_close(&m.c)==-EIO);CHECK(m.c.quarantine && audioroute_active==&m.c);
    CHECK(m.frees==0 && m.allocations==allocated && !m.restores);
    CHECK(audioroute_close(&m.c)==-EIO);CHECK(!m.frees);
    /* Fixture destruction only: production quarantines are permanent. */
    m.c.quarantine=false;m.stop_stuck=false;close_clean();
}
int main(void)
{
    test_full_drivers();test_stuck_trigger();test_services();printf("audioroute whole-source services PASS: %u checks\n",checks);return 0;
}
