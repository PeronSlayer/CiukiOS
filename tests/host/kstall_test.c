/* fx-kstall: production scheduler, mutexes, presenter wait boundary, Savage
 * delay adapters and fence loop. Fake hardware/time, real scheduling policy.
 * The old uncooperative control keeps the presenter hold and reproduces the
 * 89 ms release stall. No production audio policy is changed or substituted.
 * SPDX-License-Identifier: GPL-2.0-only */
#define Q3AUDIO_MAIN q3audio_fixture_main
#include "t23_q3audio_return_test.c"
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../src/kernel/drivers/video/s3savage/texture_stage.h"   /* fx-hllight: the client's ring */

static struct kmutex presenter;
static bool initializing, probing;
static struct hw_poll_budget owner_poll_budget, platform_poll_budget;
static volatile uint8_t *registers;
#define SAVAGE_BCI 0x10000u
static struct { uint64_t deadline_ms; } bios_lease;
static int resources[4];
static bool xddx_resource_valid(const int *r) { (void)r; return true; }
static uint32_t transaction_waited_us, transaction_points;
static void presenter_unlock(void) { kmutex_unlock(&presenter); }
static void framebuffer_write_drain(void) {}
void grants_display_yield(void) __attribute__((weak));
void grants_display_yield(void) { kpreempt_point(); }
#define SLICE_US 1000u
#define WAIT_US 20000u
#define POLL_US 5u
#define RENDER3D_WAIT_US 500000u
#define RENDER3D_POLLS (RENDER3D_WAIT_US / POLL_US + 1u)
#define EVENT_LATE_US 250000u
struct bci_budget { uint64_t start, last, max_gap, deadline, yield_after; unsigned reads; bool untimed; };
static bool feed_slept;
static uint64_t fake_now(void *ctx);
static uint64_t feed_slept_us;
static uint64_t fence_complete, fence_spin;
int savage2d_drm_poll(struct savage2d *s)
{
    cpu(1); /* register read; event is a fake hardware timestamp */
    if (cycles >= fence_complete) s->drm_done = s->drm_tail;
    return 0;
}
static int render3d_hang(struct savage2d *s) { (void)s; CHECK(false); return -EIO; }
static bool stream_notice(struct savage2d *s, unsigned ms, const char *fmt, ...)
{ (void)s; (void)ms; (void)fmt; return false; }
static void feed_observe(struct savage2d *s, uint32_t raw, uint64_t at)
{
    (void)s; (void)raw; (void)at;
    CHECK(!feed_slept || feed_slept_us>0);
    feed_slept=false; feed_slept_us=0;
} /* feed accounting has its own bus/GPU tests */
static bool fixed;
static volatile uint8_t *linear,*aperture;
static uint32_t heap_base;
static void quarantine(void *d) { (void)d;CHECK(false); }
#include "kstall_waits.inc"

/* Run the production close and refused-close requalification too. Hardware
 * has completed before close; only CPU-file/marker boundaries are modeled.
 * Their guard scans and UC callback are the production implementations. */
#include "../../src/kernel/drivers/video/xddx/include/dri1.h"
#include "../../src/kernel/drivers/video/drm/frame_perf.h"
#include <ciuki/agp.h>
#include "kstall_client.inc"
static struct savage3d_device *device;
static bool presenter_close,owed_family_end;
static struct {
    bool pending,agp,shadow,family,fault;
    uint32_t agp_handle;
    struct mesa_drm_config config;
} terminal_cleanup;
static unsigned close_frees;
static void close_free(void *ctx,void *m) { (void)ctx;close_frees++;free(m); }
static int close_idle(void *d) { CHECK(((struct savage3d_device *)d)->engine->cpu_safe);return 0; }
int savage3d_mesa_sync(struct savage3d_device *d)
{ CHECK(!d->mesa_active && d->engine->cpu_safe && !d->engine->event_pending);return 0; }
static void capture_discard(struct savage_mesa_client *m) { CHECK(!m->capture_data); }
/* fx-hllight Part 2: the close's flush of pending staged copies; this
 * client staged none. */
static void mesa_stage_close(struct savage_mesa_client *m) { CHECK(!m->stage.pending); }
static void mesa_totals(const struct savage_mesa_client *m,const char *state,int e)
{ CHECK(m && !strcmp(state,"close") && !e); }
static int close_dri(struct xddx_dri1 *d) { (void)d;return 0; }
static int savage_agp_release(struct savage_mesa_client *m) { (void)m;CHECK(false);return -EIO; }
static int savage_agp_marker(struct savage2d *e,bool end,bool *p) { (void)e;(void)end;(void)p;CHECK(false);return -EIO; }
static int savage_shadow_marker(struct savage2d *e,bool end,bool *p) { (void)e;(void)end;(void)p;CHECK(false);return -EIO; }
static int savage_family_marker(struct savage2d *e,bool end,bool *p) { (void)e;(void)end;(void)p;CHECK(false);return -EIO; }
static void attempt_end_owe(bool agp,bool shadow) { CHECK(!agp && !shadow); }
void render3d_device_lost(struct render3d_service *s) { (void)s;CHECK(false); }
int ciuki_agp_drm_free(uint32_t handle) { (void)handle;CHECK(false);return -EIO; }
#define xddx_dri1_close_screen close_dri
#include "kstall_close.inc"
#undef xddx_dri1_close_screen

static struct task device_peer;
static unsigned kind;
static uint64_t device_last, device_gap, audio_due, audio_late;
static unsigned audio_misses;
static uint64_t fake_now(void *ctx) {
    struct savage2d *s=ctx;
    if (s && s->ddx_status) {
        cpu(20);
        if (kind==5 && cycles>=fence_complete) {
            s->ddx_status[0]=0;s->ddx_status[1]=savage_ddx_shadow_counter(s->ddx);
        }
    }
    return cycles;
}
static uint32_t fake_read(void *ctx, uint32_t reg) { (void)ctx; (void)reg; cpu(1); return 0; }
static int fake_delay(void *ctx, uint32_t us) { (void)ctx; fence_spin+=us; return udelay(us); }
static int fake_sleep(void *ctx) { (void)ctx; return fbdev_render3d_sleep(); }
static int refuse_sleep(void *ctx) { (void)ctx; return -EBUSY; }
static void fake_yield(void *ctx) { (void)ctx; fbdev_render3d_yield(); }
static bool transaction_active;
static unsigned competitor_attempts;
static uint32_t drawing_claim,generation_claim,lease_claim;
static void peer_main(void *arg)
{
    (void)arg;
    for (;;) {
        if (device_last && cycles-device_last>device_gap) device_gap=cycles-device_last;
        device_last=cycles;
        if (transaction_active && (kind<=1 || kind>=5)) {
            competitor_attempts++;
            CHECK(presenter.owner==&desktop && drawing_claim==1 && generation_claim==42 && lease_claim==11);
            CHECK(!kmutex_lock_until(&presenter,deadline_after_ms(0)));
        }
        cpu(20);
        task_sleep_ms(4);
    }
}
static void cadence_main(void *arg)
{
    (void)arg;
    audio_due=g_ticks;
    for (;;) {
        uint64_t now=cycles, done=retired();
        if (last_refill && now-last_refill>res.max_gap_us) res.max_gap_us=(unsigned)(now-last_refill);
        uint64_t late=g_ticks-audio_due;
        if (late>audio_late) audio_late=late;
        if (late>=4) audio_misses++;
        if (published && done>=published) res.underruns++;
        published=done+sc.lead; last_refill=now; res.refill_runs++;
        cpu(REFILL_US);
        audio_due+=4;
        /* Absolute 4 ms cadence. A late control skips the lost slots. */
        if (audio_due<=g_ticks) audio_due=g_ticks+4;
        task_sleep_ms((uint32_t)(audio_due-g_ticks));
    }
}
static int ddx_map(void *ctx,uint64_t p,uint32_t bytes,bool fb,void **out)
{ (void)ctx;(void)p;(void)bytes;(void)fb;*out=(void *)(uintptr_t)0x10000000;return 0; }
static int ddx_unmap(void *ctx,void *p,uint32_t n) { (void)ctx;(void)p;(void)n;return 0; }
static int ddx_read(void *ctx,uint32_t at,unsigned width,uint32_t *out)
{ (void)ctx;(void)width;*out=at==0x48c60 ? 0x07e00000 : 0;return 0; }
static int ddx_write(void *ctx,uint32_t at,unsigned width,uint32_t value)
{ (void)ctx;(void)at;(void)width;(void)value;return 0; }
static int ddx_delay(void *ctx,unsigned us) { (void)ctx;return hw_delay(0,us); }
static int ddx_vga_init(void *ctx,const struct xddx_crtc_mode *mode,struct xddx_vga *v)
{ (void)ctx;(void)mode;memset(v,0,sizeof(*v));return 0; }
static int ddx_vga_save(void *ctx,struct xddx_vga *v,unsigned flags)
{ (void)ctx;(void)flags;memset(v,0,sizeof(*v));return 0; }
static int ddx_vga_restore(void *ctx,const struct xddx_vga *v,unsigned flags)
{ (void)ctx;(void)v;(void)flags;return 0; }
static int ddx_vga_protect(void *ctx,bool on) { (void)ctx;(void)on;return 0; }
static void shadow_waits(void)
{
    uint32_t shadow[1024]={0};
    struct savage2d *s=calloc(1,sizeof(*s)); CHECK(s);
    s->io.now_us=fake_now;s->io.ctx=s;
    struct savage_ddx_config config={.vendor=0x5333,.device=0x8c2e,
        .bar={0xd0000000,0xe0000000,0xf0000000},.bar_bytes={32u<<20,32u<<20,32u<<20},
        .vram_bytes=16u<<20,.usable_fb_bytes=15u<<20,.disable_cob=true,.disable_tile=true,
        .shadow_status=true,.shadow_physical=0x321000,.bci_threshold_hi=2560};
    struct savage_ddx_services services={.ctx=s,.checked_map=ddx_map,.checked_unmap=ddx_unmap,
        .read=ddx_read,.write=ddx_write,.checked_delay_us=ddx_delay,.status_read=status_read,
        .vga_init=ddx_vga_init,.vga_save=ddx_vga_save,.vga_restore=ddx_vga_restore,.vga_protect=ddx_vga_protect};
    CHECK(!savage_ddx_open(s->ddx_storage,sizeof(s->ddx_storage),&config,&services,&s->ddx));
    struct xddx_crtc_mode mode={.HDisplay=640,.VDisplay=480};
    CHECK(!savage_ddx_attach(s->ddx,&mode,32,2560));
    CHECK(!savage_ddx_shadow_waits(s->ddx,true,1));
    s->ddx_status=shadow;s->ddx_deadline=cycles+100000;
    shadow[0]=0xfffffu;fence_complete=cycles+89000;
    int e=savage_ddx_fill(s->ddx,0,0,1,1,1,false); /* ShadowWaitQueue */
    if (!e) e=savage_ddx_sync(s->ddx);             /* ShadowWait */
    CHECK(kind==5 ? !e : e==-ETIMEDOUT);
    CHECK(cycles<s->ddx_deadline+3000 && s->ddx_shadow_reads>100);
    s->ddx_status=NULL;free(s);
}
static void release_main(void *arg)
{
    (void)arg;
    task_sleep_ms(RETURN_AT_MS);
    coro_of(&desktop)->preemptible=false;
    kmutex_init(&presenter); kmutex_lock(&presenter);
    transaction_active=true;drawing_claim=1;generation_claim=42;lease_claim=11;
    uint64_t start=cycles;
    bios_lease.deadline_ms=deadline_after_ms(1000);
    if (kind==0) {
        /* Cache/lease idle proof and VT reset: production owner and
         * platform delay adapters, including many separate small polls. */
        if (fixed) {
            CHECK(!hw_delay(0,20000));
            for (unsigned i=0;i<5800;i++) CHECK(!hw_delay(0,5));
            CHECK(!platform_delay(0,40000));
            CHECK(transaction_waited_us==40000 && transaction_points==40);
        } else {
            /* The fx-q3audio safe point under this hold was a no-op. */
            for (unsigned i=0;i<89;i++) { CHECK(!udelay(1000)); kpreempt_point(); }
        }
    } else if (kind==1) {
        /* DDX WaitIdle/WaitQueue/retrace loops without a delay. Checked
         * platform access, 20 us per modeled legacy port transaction. */
        for (unsigned i=0;i<4450;i++) {
            if (fixed) CHECK(!platform_checkpoint());
            cpu(20);
        }
    } else if (kind==5 || kind==6) {
        shadow_waits();
    } else if (kind==7) {
        uint32_t words[1024]={0};
        registers=calloc(1,SAVAGE_BCI+sizeof(words));CHECK(registers);
        /* Model the UC bus at each store inside the production bulk loop.
         * Continuously available credit, five full 1024-word windows. */
        for (unsigned i=0;i<5;i++) {
            if (fixed) hw_write_bci(NULL,words,1024);
            else cpu(20*1024);
        }
        free((void *)registers);registers=NULL;
    } else if (kind==8) {
        linear=calloc(1,0x10000);CHECK(linear);heap_base=0x100000;
        for (unsigned i=0;i<0x10000;i+=4) *(uint32_t *)(linear+i)=0xa55ac33cu;
        struct savage2d engine={.active=true,.cpu_safe=true};
        struct savage3d_device d={.engine=&engine,.heap={heap_base,0x10000},.memory={.read=owner_memory_read}};
        struct mesa_drm_config c={.front=heap_base+0x1000,.back=heap_base+0x4000,.depth=heap_base+0x7000,
            .texture=heap_base+0xa000,.color_pitch=128,.depth_pitch=128,.height=16,.texture_bytes=4096};
        static const struct render3d_backend backend={.idle=close_idle,.quarantine=quarantine};
        struct render3d_service *s=calloc(1,sizeof(*s));CHECK(s);
        s->backend=&backend;s->host.free=close_free;d.consumer=s;device=&d;presenter_close=true;
        struct savage_mesa_client *m=calloc(1,sizeof(*m));CHECK(m);
        m->service=s;m->device=&d;m->config=c;
        CHECK(!mesa_close(m) && close_frees==1); /* actual close, all eight guard pages */
        s->quarantined=s->close_refused=true;
        terminal_cleanup.config=c;terminal_cleanup.pending=true;
        CHECK(!mesa_terminal_retire(&engine) && !terminal_cleanup.pending); /* fresh guard proof */
        free(s);device=NULL;free((void *)linear);linear=NULL;
    } else {
        /* Empty FIFO, no drain sample: the trial's fence_sleeps=0 case.
         * Both MMIO and shadow-status completion paths are exercised. */
        uint32_t shadow[1024]={0};
        struct savage2d s={.active=true,.drm_tail=1,.drm_count=1,
            .io={.now_us=fake_now,.read32=fake_read,.delay_us=fake_delay},
            .stream_sleep=fixed ? (kind==4 ? refuse_sleep : fake_sleep) : 0,
            .stream_yield=fixed ? fake_yield : 0,
            .shadow_on=kind==3,.shadow=shadow};
        s.drm_ring[0].deadline=cycles+RENDER3D_WAIT_US;
        fence_complete=cycles+89000;
        CHECK(!savage2d_drm_wait(&s,1));
        CHECK(s.drm_done==1);
        if (fixed && kind!=4) CHECK(s.fence_sleeps && fence_spin<=1000);
        if (fixed && kind==4) CHECK(!s.fence_sleeps && s.stream.yields>0);
    }
    CHECK(presenter.owner==&desktop && desktop.preempt_holds==1);
    if (fixed && (kind<=1 || kind>=5)) CHECK(competitor_attempts);transaction_active=false;
    kmutex_unlock(&presenter);
    res.leave_ms=(unsigned)((cycles-start)/1000);
    res.completed=true;
    coro_of(&desktop)->preemptible=true;
    for (;;) task_sleep_ms(100);
}
static void exclusion_test(void)
{
    struct task t={0}; g_current=&t; presenter.owner=&t;
    t.preempt_holds=2; g_need_resched=true;
    fbdev_hw_wait_point(); CHECK(t.preempt_holds==2 && g_need_resched);
    flags=0; t.preempt_holds=1;
    fbdev_hw_wait_point(); CHECK(t.preempt_holds==1 && g_need_resched && !flags);
    presenter.owner=0; flags=0x200; g_current=0; g_need_resched=false;
}
static void replay(void)
{
    reset(); normal.state=hog.state=ui.state=T_BLOCKED; idle.all_next=0;
    waiters=0; held=0; owned_queues=0; propagating=false; dependents=0;
    sc=(struct scenario){.name="kstall",.lead=8};
    coro_count=0; latency_switch_hook=replay_switch;
    coro_add(&idle,idle_main,false); on_cpu=&idle;
    add_task(&game,"quake3.exe",99,P_NORMAL,true); coro_add(&game,game_main,true);
    add_task(&desktop,"desktop",53,P_NORMAL,true); coro_add(&desktop,release_main,true);
    add_task(&device_peer,"device",21,P_DEVICE,false); coro_add(&device_peer,peer_main,false);
    add_task(&refill,"audio-refill",20,P_DEVICE,false); coro_add(&refill,cadence_main,false);
    task_set_audio_class(&refill);
    task_start(&device_peer); task_start(&refill); task_start(&game); task_start(&desktop);
    CHECK(!swapcontext(&main_ctx,&coro_of(&idle)->ctx));
    CHECK(res.completed);
    printf("FX-KSTALL path=%s fixed=%u release_ms=%u stretch_us=%llu device_gap_us=%llu audio_gap_us=%u audio_late_ms=%llu missed=%u underruns=%u fence_spin_us=%llu\n",
        (const char *[]){"release","ddx-poll","fence-mmio","fence-shadow","fence-yield","ddx-shadow-delayed","ddx-shadow-frozen","bulk-ready","mesa-close-requalify"}[kind],fixed,res.leave_ms,
        (unsigned long long)desktop.max_stretch,(unsigned long long)device_gap,res.max_gap_us,
        (unsigned long long)audio_late,audio_misses,res.underruns,(unsigned long long)fence_spin);
    if (fixed) {
        CHECK(desktop.max_stretch<=2000 && device_gap<=6000);
        CHECK(res.max_gap_us<=5000 && audio_late<=1 && !audio_misses && !res.underruns);
    } else CHECK(desktop.max_stretch>=89000 && res.max_gap_us>=89000 && audio_misses && res.underruns);
}
int main(void)
{
    stretch_peak_test(); /* caller survives later delay samples and quiet windows */
    exclusion_test();
    g_tsc_per_ms=1000;
    for (kind=0;kind<9;kind++) for (unsigned policy=0;policy<2;policy++) {
        if ((kind==5 || kind==6) && !policy) continue;
        fflush(stdout);
        pid_t pid=fork(); CHECK(pid>=0);
        if (!pid) { fixed=policy; replay(); fflush(stdout); _exit(0); }
        int status=0; CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    puts("FX-KSTALL: presenter hold, raw DDX polls, empty-FIFO MMIO/shadow fences, 4 ms audio cadence and device service PASS");
    return 0;
}
