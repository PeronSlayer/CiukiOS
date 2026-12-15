/* Real boot-selected backend and IRQ handler over the existing ICH model. */
#include "../audio/audio_test.c"
#include "device_fixture.h"
static void audio_raise(void) {hw.tick+=5;ichm_consume(&ich_model,1,480);ichm_complete(&ich_model,1);CHECK(ich_model.level);}
static bool audio_pending(void) {return ich_model.level;}
static void audio_context(bool irq) {host_flags=irq?0:0x200;}
static void audio_service_fixture(void)
{
    struct audio_frame frames[AUDIO_QUANTUM]={0};
    while(audio_dma.state.published-audio_dma.state.retired<8)CHECK(!audio_dma_publish(&audio_dma,frames));
}
static void audio_finish_fixture(void)
{
    if(audio_dma.state.ready)CHECK(!audio_dma_stop(&audio_dma));backend_dma_shutdown(&audio_dma);
    CHECK(!pages_used && !audioroute_backend_pins);ich_faithful=false;free(ram);ram=NULL;
}
static const struct iso_device audio_fixture={backend_irq,"ac97",audio_raise,audio_pending,audio_context,audio_service_fixture,audio_finish_fixture};
const struct iso_device *iso_audio_setup(unsigned fault)
{
    ram=aligned_alloc(16384,HOST_PAGES*PAGE_SIZE);CHECK(ram);memset(ram,0,HOST_PAGES*PAGE_SIZE);
    memset(&audio,0,sizeof(audio));controller.state=T_RUNNING;g_current=&controller;g_boot.flags=0;
    hardware_setup(&ac97);hw.any_pcm=true;hw.pci_command=1;
    ichm_reset(&ich_model,ich_p2v);ich_faithful=true;ich_sleep_irqs=false;
    memset(&audio_dma,0,sizeof(audio_dma));struct audio_dma_device *d=&audio_dma;
    d->kind=AUDIO_ICH;d->ops=&audioroute_native_ops;d->name="ac97";d->command=1;d->state.irq=11;
    d->pci=(struct pci_func){.vendor=0x8086,.device=0x2415,.dev=31,.fn=5,.class_code=4,.subclass=1,
        .command=1,.irq_line=11,.irq_pin=2,.bar={0x101,0x201}};
    d->io=(struct ac97_io){&hw,audioroute_ich_read,audioroute_ich_write,mock_now,ich_faithful_sleep};
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    second_claim_next=12;second_claim_failure=-1;dma_selected=true;
    second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x2410,.dev=31,.class_code=6,.subclass=1};
    CHECK(!audioroute_native_resources(d));
    audio.backend_pci=d->pci;audio.backend_name=d->name;audio.backend_touched=true;
    if(fault) {hw.ready_stuck=true;CHECK(backend_dma_init(d)<0);return &audio_fixture;}
    CHECK(!backend_dma_init(d));audio.ready=true;
    struct audio_frame frames[AUDIO_QUANTUM];isodevices_audio_mix(frames);
    for(unsigned i=0;i<8;i++)CHECK(!audio_dma_publish(d,frames));
    CHECK(!audio_dma_start(d));return &audio_fixture;
}
void iso_audio_state(struct audio_state *out) {if(ram)*out=audio;else memset(out,0,sizeof(*out));}

void iso_audio_end(void) {if(ram)audio_finish_fixture();}
