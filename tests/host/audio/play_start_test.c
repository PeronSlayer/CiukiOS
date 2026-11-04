/* Production AC97 stop, service accounting and play boundary, with the
 * existing RAM/scheduler/register adapters. SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_AUDIO_FIXTURE_MAIN audio_fixture_main
#include "audio_test.c"
#include <ciuki/w32_objects.h>
#include <ciuki/fbdev.h>
#include "../../../src/kernel/probes/play_observer.c"

static struct process *title;
static struct task stop_worker;
static unsigned stop_observations;

uint32_t as_lookup(const struct aspace *as,uint32_t va,uint32_t *entry)
{
    CHECK(!(host_flags&0x200u));
    CHECK(title && title->memory && as==&title->memory->as);
    uint32_t *p=pte(title->memory,va,false);
    *entry=p ? *p : 0;
    return (*entry&PTE_P) ? (*entry&~4095u)|(va&4095u) : 0;
}
const struct fb_device *fbdev_get(void)
{ static const struct fb_device fb={.width=640,.height=480,.bpp=32};return &fb; }

static void arm_observation(void)
{
    struct ciuki_mmap_args args=map_args(PAGE_SIZE,PROT_READ|PROT_WRITE);
    int32_t mapped=ua_mmap(title->memory,&args);CHECK(mapped>0);
    uint32_t value=1;CHECK(!ua_write(title->memory,(uint32_t)mapped,&value,4));
    struct play_config config={.duration_ms=180000,.progress_address=(uint32_t)mapped,
        .progress_start=1,.renderer=PLAY_GL,.input_count=1};
    strcpy(config.exe,"C:\\Fixture\\APP.EXE");strcpy(config.checkpoint,"score");
    config.inputs[0]=(struct play_input){.id=1,.message=0x100,.key=13};
    play_arm(&play_runtime,&config);play_bind(&play_runtime,title->pid,g_ticks);
    play_runtime.loader=15;
}
static void transport_setup(void)
{
    static struct ac97_bd bdl[32];static struct audio_frame buffers[32][256];
    memset(&audio,0,sizeof(audio));audio_locks_init();
    hardware_setup(&ac97);dma_selected=false;hw.any_pcm=true;
    ac97.bdl=bdl;for(unsigned i=0;i<32;i++)ac97.pcm[i]=buffers[i];
    ac97.ready=audio.ready=true;audio.master.left=audio.master.right=100;
    idle_since=non_silent_end=0;quantum_pending=false;
    vm_attached_hook=vm_active_hook=true;
    audio_service();CHECK(audio.running && ac97.running && !audio.error);
}
static void observe_during_stop(void *cookie,uint32_t ms)
{
    CHECK(g_current==&stop_worker && audio_lock.service.owner==&stop_worker);
    CHECK(ac97.running && ac97.stopping && !hw.cr);
    mock_sleep(cookie,ms);
    /* DMA halts while the normal pause proof sleeps; logical RUN remains
     * set until the worker resumes and observes the stable halted cursor. */
    hw.sr|=AC97_DCH;
    g_current=&controller;
    play_runtime_sample();
    CHECK(!play_runtime.playing && !play_runtime.failed);
    CHECK(!audio.underruns && !ac97.dma_halts && !ac97.quarantine);
    stop_observations++;
    g_current=&stop_worker;
}
static void normal_stop(void)
{
    transport_setup();arm_observation();
    hw.stop_after=hw.tick+1;ac97.io.sleep=observe_during_stop;
    stop_worker.state=T_RUNNING;g_current=&stop_worker;
    kmutex_lock(&audio_lock.service);
    CHECK(!audio_backend_stop());audio.running=false;
    kmutex_unlock(&audio_lock.service);g_current=&controller;
    CHECK(stop_observations==1 && !ac97.running && !ac97.stopping);
    CHECK(!play_runtime.failed && !audio.error && !audio.underruns);
    play_runtime_sample();
    CHECK(play_runtime.playing && !play_runtime.failed);
    CHECK(!audio_lock.service.owner && (host_flags&0x200u));
    puts("PASS fx-playobs normal stop: play start defers during sleeping service turn, then starts without failure");
}
static void fifo_baseline(void)
{
    transport_setup();arm_observation();
    uint32_t bits[8];memset(bits,255,sizeof(bits));
    play_runtime_pcm(0,256,bits,bits,0);
    /* The pre-play hardware error has neither reached the backend counter
     * nor the service cache. A second case starts after IRQ accounting. */
    hw.sr|=AC97_FIFOE;
    CHECK(!audio.underruns && !audio.fifo && !ac97.fifo_errors);
    play_runtime_sample();
    CHECK(play_runtime.playing && !play_runtime.failed && ac97.fifo_errors==1);
    CHECK(!audio.underruns && !audio.fifo && !(hw.sr&AC97_FIFOE));
    audio_service();
    CHECK(audio.underruns==1 && audio.fifo==1 && play_runtime.pcm_count==1);
    CHECK(!play_runtime.underruns && !play_runtime.consumed && !play_runtime.failed);
    /* An actual post-boundary FIFO error still belongs to play. */
    hw.sr|=AC97_FIFOE;audio_service();
    CHECK(audio.underruns==2 && play_runtime.underruns==1 && !play_runtime.failed);

    arm_observation();play_runtime_pcm(0,256,bits,bits,0);
    ac97.fifo_errors++; /* the IRQ latched an additional pre-play cause */
    play_runtime_sample();audio_service();
    CHECK(play_runtime.playing && audio.underruns==3 && audio.fifo==3);
    CHECK(!play_runtime.underruns && !play_runtime.consumed && !play_runtime.failed);
    puts("PASS fx-playobs FIFO baseline: pending hardware/IRQ errors retire with zero play underruns, new errors count");
}
int main(int argc,char **argv)
{
    CHECK(argc==2);setbuf(stdout,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    controller.state=T_RUNNING;g_current=&controller;proc_init();
    make_process(proc_supervisor(),&title);g_ticks=200;
    if(!strcmp(argv[1],"stop"))normal_stop();
    else { CHECK(!strcmp(argv[1],"fifo"));fifo_baseline(); }
    /* Transport data are static and the fake RAM arena owns all mappings. */
    play_runtime.armed=false;stop_collect(title);
    CHECK(!pages_used && !g_user_mappings && heap_blocks==1);
    free(ram);return 0;
}
