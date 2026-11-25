#include "boot_buffers_fixture.h"
/* Actual mixer, stream enqueue, process-clock accounting and observer bridge.
 * Only RAM, scheduling, process lookup and the record sink are adapted.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CIUKI_CPU_H
static uint32_t host_progress;
#define P2V(p) ((p)==0x1000u ? (void *)&host_progress : (void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
static unsigned irq_depth;
static uint32_t irq_save(void);
static void irq_restore(uint32_t);
#include <ciuki/w32_objects.h>
#include <ciuki/audio.h>
#include <ciuki/files.h>
#include <ciuki/audio_backend.h>
#include <ciuki/fbdev.h>
static uint32_t irq_save(void) { return irq_depth++; }
static void irq_restore(uint32_t f) { assert(irq_depth==f+1); irq_depth=f; }
static uint8_t inb(uint16_t p) { (void)p; assert(0); return 0; }
static uint32_t inl(uint16_t p) { (void)p; assert(0); return 0; }
static void outb(uint16_t p,uint8_t v) { (void)p; (void)v; assert(0); }
static void outl(uint16_t p,uint32_t v) { (void)p; (void)v; assert(0); }
volatile uint64_t g_ticks;
struct task *g_current;
static struct process process,desktop;
static struct proc_thread thread;
static struct task task;
static bool progress_resident=true;
static unsigned progress_reads;
struct ac97_device ac97;
int ac97_progress(struct ac97_device *d) { (void)d; assert(0); return -EIO; }
static unsigned hardware_frame,cursor_reads;
static int cursor_error;
static uint64_t hardware_now(void *cookie) { (void)cookie; return g_ticks; }
static int hardware_cursor(struct audio_dma_device *d,unsigned *frame)
{ (void)d; assert(irq_depth); cursor_reads++; *frame=hardware_frame; return cursor_error; }
static const struct audio_dma_ops hardware_ops={.cursor=hardware_cursor};
uint32_t as_lookup(const struct aspace *as,uint32_t addr,uint32_t *entry)
{
    assert(irq_depth && as==&process.memory->as && addr==0x401000);
    progress_reads++;
    *entry=progress_resident ? PTE_P|PTE_U : 0;
    return progress_resident ? 0x1000 : 0;
}
const struct fb_device *fbdev_get(void) { static const struct fb_device fb={.width=640,.height=480,.bpp=32}; return &fb; }
struct process *proc_find(uint32_t pid) { return pid==desktop.pid ? &desktop : pid==process.pid ? &process : NULL; }
bool security_same(const struct process *a,const struct process *b) { return a->pgid==b->pgid; } /* fake session boundary */
struct proc_thread *proc_thread_for(const struct task *t) { return t==&task ? &thread : NULL; }
void audio_wake(void) {}
void audio_play_sample(void (*sample)(void)) { assert(!irq_depth); sample(); }
void kwait_wake_io(struct kwait *w) { (void)w; }
#include "../../src/kernel/probes/play_observer.c"
#include "../../src/kernel/audio/mixer.c"
#include "../../src/kernel/audio/stream.c"
#include "../../src/kernel/audio/backend.c"
#include "../../src/kernel/proc/clock.c"
static unsigned seq, emitted;
static bool silent_output;
static void emit(const char *name, const char *event, const char *fmt, ...)
{
    assert(!irq_depth);
    char extra[241],line[512];
    va_list ap; va_start(ap,fmt); vsnprintf(extra,sizeof(extra),fmt?fmt:"",ap); va_end(ap);
    int n=snprintf(line,sizeof(line),"CIUKI_TEST v=1 run=1234abcd seq=%06u probe=%s event=%s%s%s",++seq,name,event,fmt?" ":"",extra);
    assert(n>0 && n<=240);
    emitted++;
    if (!silent_output) puts(line);
}
static void segment(const char *name, const char *op, unsigned ms)
{ emit("win32-fixture","DATA","case=segment segment=%s op=%s guest_ms=%u icount=0",name,op,ms); }
static struct play_config config(void)
{
    struct play_config c={.duration_ms=180000,.progress_address=0x401000,.progress_start=1,
        .paths=(1u<<PLAY_PATHS)-1,.renderer=PLAY_GL,.input_count=1};
    strcpy(c.exe,"C:\\Fixture\\APP.EXE"); strcpy(c.checkpoint,"workload-counter");
    c.inputs[0]=(struct play_input){.id=1,.message=0x100,.key=13};
    return c;
}
static void event(const char *text)
{ uint32_t enabled=0; assert(play_runtime_diagnostic(&process,text,&enabled)); }
static void setup(void)
{
    memset(&process,0,sizeof(process)); memset(&task,0,sizeof(task));
    static struct w32_process win;
    static struct uaddr memory;
    memset(&memory,0,sizeof(memory)); memory.peak_backing=30; memory.as.pd_phys=0x2000;
    progress_resident=true; progress_reads=0;
    memset(&audio_dma,0,sizeof(audio_dma)); dma_selected=true;
    audio_dma.state.ready=true; audio_dma.ops=&hardware_ops; audio_dma.io.now=hardware_now;
    hardware_frame=cursor_reads=0; cursor_error=0; audio_dma.cursor_retrying=false;
    desktop=(struct process){.pid=99,.state=PROC_LIVE,.pgid=1};
    process.pgid=1;
    process.pid=7; process.personality=PROC_WIN32; process.state=PROC_LIVE;
    strcpy(process.w32_source_name,"C:\\Fixture\\APP.EXE"); process.w32=&win; process.memory=&memory;
    thread.process=&process; thread.task=&task; task.state=T_RUNNING; g_current=&task;
    memset(&audio,0,sizeof(audio)); audio.ready=true; audio.master.left=audio.master.right=100;
    g_ticks=100; host_progress=1;
}
static void bind(void)
{
    struct play_config c=config(); play_arm(&play_runtime,&c);
    uint32_t enabled=0;
    assert(play_runtime_diagnostic(&process,"play-query check=v1 module=ntdll.dll",&enabled) && enabled==7);
    event("play check=map module=loader"); event("play check=imports module=loader");
    event("play check=tls module=loader"); event("play check=entry module=loader");
}
static struct audio_frame ring0[1024],ring1[1024];
static struct audio_stream stream;
static void mix(unsigned value, unsigned gain)
{
    memset(&stream,0,sizeof(stream));
    stream.ring[0]=ring0; stream.ring[1]=ring1; stream.sound_pid=7;
    stream.generation=1; stream.rate=48000; stream.format=CIUKI_AUDIO_S16LE; stream.channels=2;
    stream.gain[0]=stream.gain[1]=gain; audio.streams[0]=&stream;
    int16_t samples[512];
    for (unsigned i=0; i<512; i++) samples[i]=(int16_t)value;
    assert(audio_stream_enqueue(&stream,samples,sizeof(samples))==(int)sizeof(samples));
    uint64_t consumed=play_runtime.consumed;
    struct audio_frame out[256]; audio_mix(out,256);
    assert(play_runtime.consumed==consumed); /* submission/mixing is not playback */
    assert(stream.consumed==256);
}
static void ledger(const char *segment_name, const char *when, unsigned ms)
{
    static const char *kinds[]={"process","handle","section","stream","channel","commit"};
    for (unsigned i=0; i<6; i++) emit("win32-fixture","DATA","case=ledger segment=%s when=%s kind=%s count=1 guest_ms=%u",segment_name,when,kinds[i],ms);
}
static void negative_audio(void)
{
    setup(); bind();
    mix(1000,100); play_runtime_retired(128,0,true);
    assert(!play_runtime.consumed && !play_runtime.non_silent);
    play_begin(&play_runtime,200,0,1); play_runtime_retired(256,0,true);
    assert(play_runtime.consumed==128 && play_runtime.non_silent==128);
    setup(); bind(); play_begin(&play_runtime,200,0,1);
    mix(1000,100); play_runtime_retired(128,0,true);
    assert(play_runtime.consumed==128 && play_runtime.non_silent==128);
    play_runtime_retired(128,0,true); assert(play_runtime.consumed==128);
    play_runtime_retired(256,0,true); assert(play_runtime.non_silent==256);
    mix(0,100); play_runtime_retired(512,0,true); assert(play_runtime.non_silent==256);
    mix(1000,0); play_runtime_retired(768,0,true); assert(play_runtime.non_silent==256);
    audio.master.mute=1; mix(1000,100); play_runtime_retired(1024,0,true); assert(play_runtime.non_silent==256);
    audio.master.mute=0; stream.sound_pid=8; /* unrelated queued source */
    int16_t data[512]={1}; assert(audio_stream_enqueue(&stream,data,sizeof(data))==(int)sizeof(data));
    struct audio_frame out[256]; audio_mix(out,256); play_runtime_retired(1280,0,true);
    assert(play_runtime.consumed==1024 && play_runtime.non_silent==256);
    mix(1000,100); play_runtime_audio_discard(); play_runtime_retired(5000,0,true);
    assert(play_runtime.consumed==1024 && play_runtime.failed);

}
static void audio_start_frontier(void)
{
    /* Advance only the register boundary. Both production backend accounting
     * and the service cache remain stale until the observer refreshes DMA. */
    setup(); bind(); mix(1000,100);
    g_ticks=200; hardware_frame=256;
    audio_dma.state.running=true; audio_dma.state.published=4;
    audio_dma.last_observation=audio_dma.last_progress=199;
    assert(!audio.played_output && !audio_dma.state.generation_fetched && play_runtime.pcm_count==1);
    play_runtime_sample();
    assert(play_runtime.playing && play_runtime.pcm_begin==256 && cursor_reads==1);
    assert(!audio_backend_progress());
    struct audio_transport backend; audio_backend_snapshot(&backend);
    play_runtime_retired(backend.frame_base+backend.generation_fetched,0,true);
    assert(!play_runtime.consumed && !play_runtime.non_silent && !(play_runtime.paths&(1u<<PLAY_AUDIO)));
    mix(1000,100); hardware_frame=512; assert(!audio_backend_progress());
    audio_backend_snapshot(&backend);
    play_runtime_retired(backend.frame_base+backend.generation_fetched,0,true);
    assert(play_runtime.consumed==256 && play_runtime.non_silent==256);

    setup(); bind(); mix(1000,100); g_ticks=200; hardware_frame=256;
    audio_dma.state.running=true; audio_dma.state.published=4;
    audio_dma.last_observation=audio_dma.last_progress=199;
    cursor_error=-EAGAIN; play_runtime_sample();
    assert(!play_runtime.playing && !play_runtime.failed && !audio_dma.state.generation_fetched);
    cursor_error=0; play_runtime_sample();
    assert(play_runtime.playing && play_runtime.pcm_begin==256);
    play_runtime_retired(256,0,true);
    assert(!play_runtime.consumed && !play_runtime.non_silent && !(play_runtime.paths&(1u<<PLAY_AUDIO)));

    setup(); bind(); g_ticks=200; audio_dma.state.running=true;
    audio_dma.last_observation=audio_dma.last_progress=199;
    cursor_error=-EIO; play_runtime_sample();
    assert(!play_runtime.playing && play_runtime.failed);
}
static void input_receipts(void)
{
    setup(); bind();
    play_runtime.config.inputs[0].message=PLAY_DI_KEYBOARD+1;
    play_runtime.config.inputs[0].key=30;
    play_begin(&play_runtime,200,0,1);
    g_ticks=210; event("play check=queue-65537-30-210-1 module=dinput.dll");
    play_frame(&play_runtime,PLAY_GL,220);
    g_ticks=240; event("play check=state-65538-0-0-1 module=dinput.dll");
    assert(!play_runtime.config.inputs[0].delivered);
    event("play check=state-65536-0-0-1 module=dinput.dll");
    assert(play_runtime.config.inputs[0].delivered && play_runtime.config.inputs[0].latency_ms==30 &&
        play_runtime.config.inputs[0].latency_frames==1);
    setup(); bind();
    play_runtime.config.inputs[0].message=PLAY_DI_KEYBOARD+1; play_runtime.config.inputs[0].key=30;
    play_begin(&play_runtime,200,0,1);
    event("play check=queue-65537-30-210-1 module=dinput.dll");
    event("play check=queue-65536-30-220-1 module=dinput.dll");
    g_ticks=240; event("play check=state-65536-0-0-1 module=dinput.dll");
    assert(!play_runtime.config.inputs[0].delivered); /* superseded state is not an acknowledgement */
    event("play check=input-65537-30-210-1 module=dinput.dll");
    assert(play_runtime.config.inputs[0].delivered); /* actual buffered read can still deliver that edge */

    setup(); bind();
    play_runtime.config.inputs[0].message=PLAY_DI_KEYBOARD+1; play_runtime.config.inputs[0].key=30;
    play_begin(&play_runtime,200,0,1); g_ticks=240;
    /* Missing, zero and overflowing device identities cannot create receipts. */
    event("play check=queue-65537-30-210 module=dinput.dll");
    event("play check=queue-65537-30-210-0 module=dinput.dll");
    event("play check=queue-65537-30-210-4294967296 module=dinput.dll");
    event("play check=state-65536-0-0-1 module=dinput.dll");
    assert(!play_runtime.config.inputs[0].delivered && !play_runtime.pending[0].queued);
    event("play check=queue-65537-30-210-1 module=dinput.dll");
    event("play check=input-65537-30-210-2 module=dinput.dll");
    assert(!play_runtime.config.inputs[0].delivered);
    event("play check=clear-65536-0-0-2 module=dinput.dll");
    assert(play_pending(&play_runtime,0,1));
    event("play check=state-65536-0-0-1 module=dinput.dll");
    assert(play_runtime.config.inputs[0].delivered);

    setup(); bind();
    play_runtime.config.inputs[0].message=PLAY_DI_KEYBOARD+1; play_runtime.config.inputs[0].key=30;
    play_begin(&play_runtime,200,0,1);
    for (unsigned i=1; i<=PLAY_PENDING_INPUTS; i++)
        play_input_queued(&play_runtime,i,PLAY_DI_KEYBOARD+1,30,210);
    assert(!play_runtime.failed);
    play_input_queued(&play_runtime,PLAY_PENDING_INPUTS+1,PLAY_DI_KEYBOARD+1,30,210);
    assert(play_runtime.failed);
    play_input_clear(&play_runtime,1,PLAY_DI_KEYBOARD);
    play_input_queued(&play_runtime,PLAY_PENDING_INPUTS+1,PLAY_DI_KEYBOARD+1,30,210);
    assert(play_pending(&play_runtime,0,PLAY_PENDING_INPUTS+1)); /* released capacity is reused */
}
static void window_frames(void)
{
    setup(); bind(); play_runtime.config.renderer=PLAY_GDI;
    play_begin(&play_runtime,200,0,1); g_ticks=220;
    play_runtime_window(8,1); assert(!play_runtime.frames);
    play_runtime_window(7,2); assert(!play_runtime.frames);
    play_runtime_window(7,1); assert(play_runtime.frames==1 && (play_runtime.paths&(1u<<PLAY_2D)));
}
static void identity_scope(void)
{
    setup(); struct play_config c=config(); play_arm(&play_runtime,&c);
    play_runtime.desktop_pid=99; process.ppid=55; /* launcher descendant, same session */
    uint32_t enabled=0;
    play_runtime_diagnostic(&process,"play-query check=v1 module=ntdll.dll",&enabled);
    assert(enabled==7 && play_runtime.pid==7);
    struct process foreign=process; foreign.pid=8; foreign.pgid=2;
    enabled=0; play_runtime_diagnostic(&foreign,"play-query check=v1 module=ntdll.dll",&enabled);
    assert(!enabled && play_runtime.pid==7);
}
static void stop_boundary(void)
{
    setup(); bind(); play_begin(&play_runtime,200,0,1);
    host_progress=2; process.cpu_ticks=70000; g_ticks=170200;
    play_runtime_stopping(&process);
    assert(play_runtime.ending && play_runtime.end_ms==170200 && play_runtime.cpu_end==70000);
    g_ticks=180300; /* delayed teardown cannot turn 170 seconds into 180 */
    play_runtime_exit(&process);
    assert(play_runtime.stopped && !play_runtime.ending && play_runtime.end_ms-play_runtime.begin_ms==170000);
    assert(play_runtime.exit_ms==170200 && play_runtime.last_progress==2);
}
static void resident_sampling(void)
{
    setup(); bind(); g_ticks=200; play_runtime_sample();
    assert(play_runtime.playing && progress_reads==1 && !process.memory->pins);
    progress_resident=false;
    g_ticks=210; play_runtime_sample();
    assert(progress_reads==2 && !process.memory->pins && !play_runtime.failed);
    /* The controller can yield here with no foreign lifetime or pin. */
    process.state=PROC_STOPPING; play_runtime_stopping(&process);
    assert(play_runtime.measured && play_runtime.failed);
    unsigned reads=progress_reads;
    play_runtime_exit(&process); process.memory=NULL; process.state=PROC_ZOMBIE;
    play_runtime_sample(); assert(progress_reads==reads);

    setup(); bind(); g_ticks=200; play_runtime_sample();
    host_progress=2; g_ticks=180200; process.cpu_ticks=90000;
    play_runtime_sample(); assert(play_runtime.measured && !play_runtime.failed);
    reads=progress_reads; progress_resident=false;
    play_runtime_sample(); play_runtime_stopping(&process); play_runtime_exit(&process);
    assert(progress_reads==reads); /* no sampling after the measurement ends */
}
static void frame_timing(void)
{
    setup(); bind(); play_begin(&play_runtime,200,0,1);
    play_frame(&play_runtime,PLAY_GL,500); /* initial edge gap */
    play_frame(&play_runtime,PLAY_GL,520);
    play_frame(&play_runtime,PLAY_GL,770); /* exactly 250 is allowed */
    play_frame(&play_runtime,PLAY_GL,1021);
    assert(quantile(&play_runtime,10)==20);
    play_end(&play_runtime,1400,100,2); /* terminal edge gap */
    assert(play_runtime.gap_count==3 && !play_runtime.gap_dropped);
    assert(play_runtime.gaps[0].start_ms==200 && play_runtime.gaps[0].end_ms==500);
    assert(play_runtime.gaps[1].start_ms==770 && play_runtime.gaps[1].end_ms==1021);
    assert(play_runtime.gaps[2].start_ms==1021 && play_runtime.gaps[2].end_ms==1400);
    setup(); bind(); play_begin(&play_runtime,200,0,1);
    for (unsigned i=0; i<PLAY_GAPS+2; i++) play_frame(&play_runtime,PLAY_GL,500+300*i);
    assert(play_runtime.gap_count==PLAY_GAPS && play_runtime.gap_dropped==2);
    setup(); bind(); play_begin(&play_runtime,200,0,1); play_end(&play_runtime,1000,100,2);
    assert(play_runtime.gap_count==1 && play_runtime.gaps[0].start_ms==200 && play_runtime.gaps[0].end_ms==1000);
}
int main(int argc,char **argv)
{
    frame_timing();
    setup();
    const char *mode=argc>1?argv[1]:"trace";
    if (!strcmp(mode,"parse") || !strcmp(mode,"parse-invalid")) {
        assert(argc==3);
        FILE *f=fopen(argv[2],"rb"); assert(f);
        char text[4096]; size_t n=fread(text,1,sizeof(text)-1,f); text[n]=0; assert(!ferror(f)); fclose(f);
        struct play_config c;
        bool valid=play_parse_config(text,&c);
        if (!strcmp(mode,"parse-invalid")) assert(!valid);
        else {
            assert(valid && c.progress_address==0x401000 && c.renderer==PLAY_GL && c.duration_ms==180000);
            assert(c.inputs[0].id==1 && c.inputs[0].message==0x100 && c.inputs[0].key==13);
        }
        return 0;
    }
    if (!strcmp(mode,"audio")) { negative_audio(); return 0; }
    if (!strcmp(mode,"audio-frontier")) { audio_start_frontier(); return 0; }
    if (!strcmp(mode,"input")) { input_receipts(); return 0; }
    if (!strcmp(mode,"stop")) { stop_boundary(); return 0; }
    if (!strcmp(mode,"identity")) { identity_scope(); return 0; }
    if (!strcmp(mode,"window")) { window_frames(); return 0; }
    if (!strcmp(mode,"resident")) { resident_sampling(); return 0; }
    if (!strcmp(mode,"off")) {
        memset(&play_runtime,0,sizeof(play_runtime));
        event("play check=frame module=opengl32.dll");
        play_publish_start(&play_runtime,"win32-fixture",emit);
        play_publish_summary(&play_runtime,"win32-fixture",emit);
        assert(!emitted && !play_runtime.pid); return 0;
    }
    bind();
    if (!strcmp(mode,"budget")) {
        silent_output=true; play_publish_start(&play_runtime,"win32-fixture",emit);
        for (unsigned i=0; i<10000; i++) play_publish_start(&play_runtime,"win32-fixture",emit);
        assert(emitted==5);
        play_begin(&play_runtime,200,0,1);
        uint32_t bits[8]; memset(bits,255,sizeof(bits));
        for (unsigned i=0; i<10000; i++) play_pcm_mixed(&play_runtime,i*256,256,bits,bits);
        assert(play_runtime.pcm_count==PLAY_PCM_BLOCKS && play_runtime.failed);
        play_end(&play_runtime,180200,90000,2); play_runtime.records=PLAY_RECORDS;
        unsigned before=emitted; play_publish_summary(&play_runtime,"win32-fixture",emit);
        assert(emitted==before); return 0;
    }
    emit("win32-fixture","BEGIN","image_sha256=0000000000000000000000000000000000000000000000000000000000000000");
    emit("win32-fixture","DATA","case=identity payload_sha256=0000000000000000000000000000000000000000000000000000000000000000 scene=sample");
    segment("start","begin",100); ledger("start","pre",100);
    play_publish_start(&play_runtime,"win32-fixture",emit);
    emit("win32-fixture","DATA","case=launch segment=start pid=7 kind=command id=1");
    emit("win32-fixture","DATA","case=name segment=start id=1 field=path offset=0 bytes=7 hex=4150502e455845");
    if (strcmp(mode,"no-intro")) event("play check=intro module=msvfw32.dll");
    play_publish_start(&play_runtime,"win32-fixture",emit);
    segment("start","end",200); segment("play","begin",200);
    play_begin(&play_runtime,200,process.cpu_ticks,host_progress);
    play_runtime.width=640; play_runtime.height=480; play_runtime.bpp=32;
    play_runtime.audio_seen=true; play_runtime.stream_id=1; play_runtime.rate=48000; play_runtime.channels=2;
    for (g_ticks=201;g_ticks<=180200;g_ticks++) {
        /* Production scheduler's per-process PIT accounting, including a
         * sleeping task and execution by an unrelated task on other ticks. */
        task.state=(g_ticks&1)?T_READY:T_RUNNING;
        file_clock_tick();
        if (g_ticks%20==0) {
            event("play check=frame module=opengl32.dll");
            mix(1000,100); play_runtime_retired(audio.output,0,true);
        }
        if (g_ticks==220) play_runtime_input_queued(&process,0x100,13,220);
        if (g_ticks==241) play_runtime_input(&process,0x100,13,220);
        if (g_ticks==300) play_runtime_network(&process,64);
    }
    assert(process.cpu_ticks==90000 && play_runtime.frames==9000);
    assert(play_runtime.config.inputs[0].latency_frames==1);
    host_progress=2;
    g_ticks=180200;
    play_end(&play_runtime,g_ticks,process.cpu_ticks,host_progress);
    play_runtime.peak_bytes=process.memory->peak_backing*PAGE_SIZE;
    play_publish_summary(&play_runtime,"win32-fixture",emit);
    unsigned before=emitted; play_publish_summary(&play_runtime,"win32-fixture",emit); assert(before==emitted);
    segment("play","end",180200); segment("exit","begin",180200);
    process.w32->exit_reason=!strcmp(mode,"forced")?W32_EXIT_KILLED:W32_EXIT_NORMAL;
    process.memory->peak_backing=35; /* the lifetime high-water can grow during Quit */
    g_ticks=180300; play_runtime_exit(&process);
    play_publish_exit(&play_runtime,"win32-fixture",emit,g_ticks);
    ledger("exit","post",180300); segment("exit","end",180300);
    emit("win32-fixture","END","status=PASS");
    assert(emitted<PLAY_RECORDS && !irq_depth);
    return 0;
}
