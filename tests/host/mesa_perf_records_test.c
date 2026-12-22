/* Exact production record emitter, no GPU reads. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../src/kernel/drivers/video/s3savage/texture_stage.h"   /* fx-hllight: the client's ring */
#include "../../src/kernel/drivers/video/drm/frame_perf.h"
#include "../../src/kernel/drivers/video/xddx/include/dri1.h"
static uint64_t clock_us;
static unsigned records,upload_records,stage_records,stage_wait_records;
static char upload_line[256],stage_line[256],stage_wait_line[256];
static char lines[80][256];
static unsigned split_calls;
static uint64_t split_now;
/* fx-savage16: the engine's interval split lives in owner.c (savage_cob_test
 * checks it against a timed GPU model); here only its call is observed. */
void savage2d_gpu_split(struct savage2d *s,uint64_t now) { (void)s; split_calls++; split_now=now; }
static uint64_t clock_now(void *ctx) { (void)ctx;return clock_us; }
uint32_t drm_client_pid(const struct render3d_service *s) { (void)s;return 77; }
void klog_periodic(const char *format,...)
{
    if(strstr(format,"[3d] driver-upload ")) {
        va_list args;va_start(args,format);
        int n=vsnprintf(upload_line,sizeof(upload_line),format,args);va_end(args);
        assert(n>0 && n<255);upload_records++;return;
    }
    /* fx-hllight: the GPU-ordered part of the uploads, a second bounded
     * continuation of [3d] driver beside driver-upload. */
    if(strstr(format,"[3d] driver-stage ")) {
        va_list args;va_start(args,format);
        int n=vsnprintf(stage_line,sizeof(stage_line),format,args);va_end(args);
        assert(n>0 && n<255);stage_records++;return;
    }
    /* fx-hllight Part 2 (review r1 finding 3): the uploads that waited
     * instead, by cause, a third continuation. */
    if(strstr(format,"[3d] driver-stage-wait ")) {
        va_list args;va_start(args,format);
        int n=vsnprintf(stage_wait_line,sizeof(stage_wait_line),format,args);va_end(args);
        assert(n>0 && n<255);stage_wait_records++;return;
    }
    assert(records<80);va_list args;va_start(args,format);
    int n=vsnprintf(lines[records++],256,format,args);va_end(args);
    assert(n>0 && n<256);
}
/* fx-gtamenu round 2 (review r1 L1): the verifier's texture record of the
 * window (mesa_drm.c), here the worst case for the line lengths. */
static struct mesa_drm_textures textures;
static unsigned texture_takes;
void mesa_drm_take_textures(struct mesa_drm *d,struct mesa_drm_textures *out)
{
    assert(d); texture_takes++; *out=textures; memset(&textures,0,sizeof(textures));
}
int savage3d_mesa_wait(struct savage3d_device *d,uint64_t ticket)
{
    assert(ticket<=d->engine->drm_tail);
    clock_us+=17;
    if(ticket>d->engine->drm_done) d->engine->drm_done=ticket;
    return 0;
}
#include "mesa_perf_production.inc"
int main(void)
{
    setbuf(stdout,NULL);
    struct savage2d engine={.poll_us=250,.fifo_wait_us=120,.fifo_waits=9,
        .drm_count=2,.drm_high_water=8,.fifo_samples=4,.fifo_used_sum=48,
        .fifo_used_max=32,.fifo_used_last=24,.cob_entries=32768,.io.now_us=clock_now,
        .fifo_sleeps=40,.fence_sleeps=7,.idle_sleeps=1,.sleep_us=48500,
        /* fx-savageagp: status-word feed counters. */
        .feed_busy=900,.feed_queued=20,.feed_idle=80,.fed_sleeps=35,.starved_sleeps=0,.starve_sleep_us=0,
        .drain_peak_wpms=2100,.drain_prev_wpms=1800,.sleep_tick_us=1030,.frozen_stops=0,
        /* fx-q3cpu round 5: shadow status page and MMIO status reads. */
        .shadow_on=true,.shadow_reads=540,.mmio_reads=75,.shadow_waits=4};
    /* fx-agpport Part B: the last presentation's copy (ticket 5) is still
     * in the ring at the first record and proven complete at the second. */
    struct savage3d_device device={.engine=&engine,.present_ticket=5};
    engine.drm_tail=6; engine.drm_done=4;
    struct savage_mesa_client m={.device=&device,.perf.start=100,
        .submit_us=5000,.transfer_us=2000,.present_us=3000,.control_us=10000,
        .poll_base=50,.fifo_base=20,.upload_bytes=65536,
        .controls=22,.control_submit_us=4000,.event_wait_us=3500,.busy_base=1000,.pending_base=2000,
        .fifo_sleep_base=10,.fence_sleep_base=2,.idle_sleep_base=1,.sleep_us_base=8500,
        .feed_busy_base=100,.feed_queued_base=10,.feed_idle_base=30,.fed_base=5,
        .shadow_reads_base=40,.mmio_reads_base=15,.shadow_waits_base=1};
    assert(!mesa_upload_wait(&m,0) && !m.upload_waits && !m.upload_wait_us);
    assert(!mesa_upload_wait(&m,5) && m.upload_waits==1 && !m.upload_tail_waits && m.upload_wait_us==17);
    assert(!mesa_upload_wait(&m,6) && m.upload_waits==2 && m.upload_tail_waits==1 && m.upload_wait_us==34);
    engine.drm_done=4;
    m.texture_upload_bytes=65536;m.texture_uploads=19;
    /* fx-hllight: 3 staged copies of 12 KiB (Part 2: 2 folded in front of
     * a control, 1 flushed alone), uploads that waited instead: 1 ring
     * full, 2 skipped, 3 unaligned; a 512 KiB ring with two live copies
     * (texture_stage.h). */
    m.upload_staged=3;m.upload_staged_bytes=12288;m.upload_stage_full=1;
    m.upload_folded=2;m.upload_flushed=1;m.upload_stage_skip=2;m.upload_stage_unaligned=3;
    m.stage.bytes=524288;m.stage.count=2;
    engine.gpu_busy_us=851000; engine.gpu_pending_us=932000;
    clock_us=100;mesa_perf_emit(&m);assert(!records && !split_calls);
    drm_frame_perf_present(&m.perf,1000);drm_frame_perf_present(&m.perf,21000);drm_frame_perf_present(&m.perf,51000);
    clock_us=1000100;mesa_perf_emit(&m);assert(records==8 && split_calls==1 && split_now==1000100);
    assert(upload_records==1 && strstr(upload_line,"upload_waits=2 upload_tail_waits=1 upload_wait_us=34 texture_upload_bytes=65536 texture_uploads=19"));
    assert(!m.upload_waits && !m.upload_tail_waits && !m.upload_wait_us && !m.texture_upload_bytes && !m.texture_uploads);
    assert(stage_records==1 && !strcmp(stage_line,"[3d] driver-stage pid=77 staged=3 staged_bytes=12288 folded=2 flushed=1 ring_bytes=524288 ring_live=2"));
    assert(stage_wait_records==1 && !strcmp(stage_wait_line,"[3d] driver-stage-wait pid=77 stage_full=1 stage_skip=2 stage_unaligned=3"));
    assert(!m.upload_staged && !m.upload_staged_bytes && !m.upload_stage_full && m.stage.bytes==524288 && m.stage.count==2);
    assert(!m.upload_folded && !m.upload_flushed && !m.upload_stage_skip && !m.upload_stage_unaligned);
    assert(strstr(lines[0],"frames=3 intervals=2 avg_us=25000 max_us=30000 gap_us=949100"));
    assert(strstr(lines[1],"control_us=10000 submit_us=5000 transfer_us=2000 present_us=3000 fence_poll_us=200 fifo_wait_us=100"));
    /* fx-savage16: control_us = PIO submission + EVENT_WAIT + verifier. */
    assert(strstr(lines[2],"[3d] control pid=77 controls=22 control_us=10000 submit_us=4000 event_wait_us=3500 verify_us=2500"));
    assert(strstr(lines[3],"transport=fake-dma ring=2 ring_max=8 fifo_last=24 fifo_avg=12 fifo_max=32 fifo_samples=4 stalls=9 dma=0 upload_bytes=65536 read_bytes=0 cob_entries=32768"));
    /* GPU proven busy 850 ms of 1 s: the GPU bounds the frame rate. */
    assert(strstr(lines[4],"[3d] gpu busy_us=850000 pending_us=930000 window_us=1000000 wait_us=300 frames=3 pid=77 bound=gpu inflight=1"));
    /* fx-q3disp: the GPU-backpressure sleeps of the window. */
    assert(strstr(lines[5],"[3d] sleep pid=77 fifo_sleeps=30 fence_sleeps=5 idle_sleeps=0 sleep_us=40000"));
    assert(m.fifo_sleep_base==40 && m.fence_sleep_base==7 && m.idle_sleep_base==1 && m.sleep_us_base==48500);
    /* fx-savageagp: the window's status-word reads (800 engine busy, 10
     * queued with idle engines, 50 idle), 30 sleeps proven fed, none
     * starved: the GPU bounds this second (busy 85 %, sleeps harmless). */
    /* fx-q3cpu round 5: 500 page reads, 60 register reads and 3 FIFO
     * credit waits answered by the shadow status page in the window. */
    assert(!strcmp(lines[6],"[3d] feed pid=77 busy=800 queued=10 idle=50 fed_sleeps=30 starved_sleeps=0 starve_us=0 drain_wpms=2100 tick_us=1030 frozen=0 side=gpu shadow=1 shadow_reads=500 mmio_reads=60 shadow_waits=3"));
    /* fx-q3cpu3: the store record follows the feed, every second (no BCI stores timed here). */
    assert(!strncmp(lines[7],"[3d] store pid=77 direct_words=0 direct_us=0 ",45));
    assert(m.feed_busy_base==900 && m.fed_base==35 && m.starved_base==0);
    assert(m.shadow_reads_base==540 && m.mmio_reads_base==75 && m.shadow_waits_base==4);
    engine.shadow_on=false;
    engine.drm_done=5;
    assert(engine.poll_us==250 && m.submit_us==5000 && !m.control_us && !m.upload_bytes);
    assert(!m.controls && !m.control_submit_us && !m.event_wait_us && m.busy_base==851000 && m.pending_base==932000);
    assert(!engine.fifo_samples && !engine.fifo_used_sum && engine.drm_high_water==2);
    clock_us=2000100;mesa_perf_emit(&m);assert(records==16 && split_calls==2);
    assert(upload_records==2 && strstr(upload_line,"upload_waits=0 upload_tail_waits=0 upload_wait_us=0 texture_upload_bytes=0 texture_uploads=0"));
    assert(stage_records==2 && strstr(stage_line,"staged=0 staged_bytes=0 folded=0 flushed=0 ring_bytes=524288 ring_live=2"));
    assert(stage_wait_records==2 && strstr(stage_wait_line,"stage_full=0 stage_skip=0 stage_unaligned=0"));
    assert(strstr(lines[8],"frames=0 intervals=0 avg_us=0 max_us=0 gap_us=1949100"));
    assert(strstr(lines[9],"control_us=0 submit_us=0 transfer_us=0 present_us=0 fence_poll_us=0 fifo_wait_us=0"));
    assert(strstr(lines[10],"controls=0 control_us=0 submit_us=0 event_wait_us=0 verify_us=0"));
    assert(strstr(lines[11],"fifo_samples=0 stalls=0 dma=0 upload_bytes=0 read_bytes=0"));
    /* An idle second: the GPU waits for the CPU. */
    assert(strstr(lines[13],"[3d] sleep pid=77 fifo_sleeps=0 fence_sleeps=0 idle_sleeps=0 sleep_us=0"));
    assert(strstr(lines[12],"[3d] gpu busy_us=0 pending_us=0 window_us=1000000 wait_us=0 frames=0 pid=77 bound=cpu inflight=0"));
    assert(strstr(lines[14],"[3d] feed pid=77 busy=0 queued=0 idle=0 fed_sleeps=0 starved_sleeps=0 starve_us=0 ") && strstr(lines[14]," side=cpu"));
    /* Busy below 80% but the CPU waited 30% of the second for the GPU. */
    engine.gpu_busy_us+=500000; engine.gpu_pending_us+=700000; engine.poll_us+=300000;
    m.upload_waits=m.upload_tail_waits=m.upload_wait_us=m.texture_upload_bytes=m.texture_uploads=UINT64_MAX;
    m.upload_staged=m.upload_staged_bytes=m.upload_stage_full=UINT64_MAX;   /* fx-hllight: worst-case length */
    m.upload_folded=m.upload_flushed=m.upload_stage_skip=m.upload_stage_unaligned=UINT64_MAX;
    m.stage.bytes=UINT32_MAX;m.stage.count=UINT32_MAX;
    clock_us=3000100;mesa_perf_emit(&m);assert(records==24 && stage_records==3 && stage_wait_records==3);
    m.stage.bytes=524288;m.stage.count=2;
    assert(strstr(lines[20],"[3d] gpu busy_us=500000 pending_us=700000 window_us=1000000") && strstr(lines[20],"bound=mixed"));
    /* fx-savageagp: sleeps that left the engine idle and empty for 60 ms
     * of the second (>= 5 %) name the transport, whatever the busy share. */
    engine.starved_sleeps+=12; engine.starve_sleep_us+=60000; engine.fed_sleeps+=3; engine.feed_idle+=12; engine.feed_busy+=40;
    clock_us=4000100;mesa_perf_emit(&m);assert(records==32);
    assert(!strcmp(lines[30],"[3d] feed pid=77 busy=40 queued=0 idle=12 fed_sleeps=3 starved_sleeps=12 starve_us=60000 drain_wpms=2100 tick_us=1030 frozen=0 side=sleep shadow=0 shadow_reads=0 mmio_reads=0 shadow_waits=0"));
    /* Most reads saw words queued with every engine idle: a stalled engine. */
    engine.feed_queued+=30; engine.feed_busy+=5; engine.feed_idle+=5;
    clock_us=5000100;mesa_perf_emit(&m);assert(records==40);
    assert(strstr(lines[38]," busy=5 queued=30 idle=5 ") && strstr(lines[38]," side=stall"));
    /* fx-bciwc: on a machine whose write-combining BCI path qualified, the
     * second's words by path follow the store record; no such record before. */
    for (unsigned i=0;i<40;i++) assert(!strstr(lines[i],"[3d] store-path"));
    engine.bciwc.state=1; engine.bciwc.mapped=true; engine.bciwc.method=1; engine.bciwc.line_words=8;
    engine.bciwc.wc_words=1040000; engine.bciwc.uc_words=15000; engine.bciwc.sfence=true;   /* fx-q3fps4: an SSE CPU */
    clock_us=6000100;mesa_perf_emit(&m);assert(records==49);   /* the second's eight records and the path */
    {
        unsigned store=0,path=0;
        for (unsigned i=40;i<49;i++) { if (!strncmp(lines[i],"[3d] store pid=77 ",18)) store=i; if (!strncmp(lines[i],"[3d] store-path ",16)) path=i; }
        assert(store && path==store+1);
        /* fx-bciwc round 2 (review F4): the boot's NMIs inside a write-combined line */
        assert(!strcmp(lines[path],"[3d] store-path pid=77 path=wc method=pat line=8 wc_words=1040000 uc_words=15000 nmi_in_line=0 fence=sfence"));
        assert(!engine.bciwc.wc_words && !engine.bciwc.uc_words);   /* per second */
    }
    /* Round 2 (review F3): a machine contained after a runtime fault keeps
     * the record for the boot, path=uc, with the NMIs counted so far. */
    engine.bciwc.state=-1; engine.bciwc.mapped=false; engine.bciwc.fault="runtime_hang"; engine.bciwc.nmi_in_line=3;
    engine.bciwc.uc_words=2000; engine.bciwc.sfence=false;   /* fx-q3fps4: a CPU without SSE */
    clock_us=7000100;mesa_perf_emit(&m);assert(records==58);
    {
        unsigned path=0;
        for (unsigned i=49;i<58;i++) if (!strncmp(lines[i],"[3d] store-path ",16)) path=i;
        assert(path && !strcmp(lines[path],"[3d] store-path pid=77 path=uc method=pat line=8 wc_words=0 uc_words=2000 nmi_in_line=3 fence=lock"));
    }
    /* fx-gtamenu round 2 (review r1 L1, M2): with a verifier, the texture
     * records follow the queue record; eight kinds with ten-digit counts
     * still fit the 256-byte periodic line (klog_periodic above asserts
     * n<256), and every value is a number. An empty window prints no
     * kinds line. */
    {
        static char fake_drm;
        m.drm=(struct mesa_drm *)(void *)&fake_drm;
        textures=(struct mesa_drm_textures){.checks=4294967295u,.none=4294967295u,.unit={4294967295u,4294967295u},
            .refused=4294967295u,.other=4294967295u};
        for (unsigned i=0;i<MESA_DRM_TEX_KINDS;i++)
            textures.kinds[i]=(struct mesa_drm_tex_kind){.unit=1,.format=15,.wlog=11,.hlog=11,.levels=16,.heap=1,.count=4294967295u};
        textures.kinds[0]=(struct mesa_drm_tex_kind){.unit=0,.format=6,.wlog=8,.hlog=3,.levels=1,.heap=0,.count=203};
        clock_us=8000100;unsigned first=records;mesa_perf_emit(&m);assert(texture_takes==1 && records==first+11);
        unsigned tex=0,kinds=0;
        for (unsigned i=first;i<records;i++) {
            if (!strncmp(lines[i],"[3d] tex pid=",13)) tex=i;
            if (!strncmp(lines[i],"[3d] tex-kinds ",15)) kinds=i;
        }
        assert(tex && kinds==tex+1);
        assert(!strcmp(lines[tex],"[3d] tex pid=77 checks=4294967295 none=4294967295 unit0=4294967295 unit1=4294967295 refused=4294967295 other=4294967295 kinds=8"));
        assert(!strcmp(lines[kinds],"[3d] tex-kinds pid=77 slots=068300:203:1fbbf1:4294967295:1fbbf1:4294967295:1fbbf1:4294967295:1fbbf1:4294967295:1fbbf1:4294967295:1fbbf1:4294967295:1fbbf1:4294967295"));
        textures=(struct mesa_drm_textures){.checks=3,.none=3};
        clock_us=9000100;first=records;mesa_perf_emit(&m);assert(texture_takes==2 && records==first+10);
        tex=0;
        for (unsigned i=first;i<records;i++) {
            assert(strncmp(lines[i],"[3d] tex-kinds ",15));
            if (!strncmp(lines[i],"[3d] tex pid=",13)) tex=i;
        }
        assert(tex && !strncmp(lines[tex-1],"[3d] queue pid=77 ",18));
        assert(!strcmp(lines[tex],"[3d] tex pid=77 checks=3 none=3 unit0=0 unit1=0 refused=0 other=0 kinds=0"));
        m.drm=NULL;
    }
    puts("Mesa second records: bounded actual-window/frame/driver/control/FIFO/GPU deltas, zero-frame gap, retained totals, fake-DMA identity, gpu/cpu/mixed bound, status-word feed (fed/starved sleeps, sleep/stall side); no MMIO observations added PASS");
}
