/* Exact production record emitter, no GPU reads. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../src/kernel/drivers/video/drm/frame_perf.h"
#include "../../src/kernel/drivers/video/xddx/include/dri1.h"
static uint64_t clock_us;
static unsigned records;
static char lines[24][256];
static unsigned split_calls;
static uint64_t split_now;
/* fx-savage16: the engine's interval split lives in owner.c (savage_cob_test
 * checks it against a timed GPU model); here only its call is observed. */
void savage2d_gpu_split(struct savage2d *s,uint64_t now) { (void)s; split_calls++; split_now=now; }
static uint64_t clock_now(void *ctx) { (void)ctx;return clock_us; }
uint32_t drm_client_pid(const struct render3d_service *s) { (void)s;return 77; }
void klog_periodic(const char *format,...)
{
    assert(records<24);va_list args;va_start(args,format);
    int n=vsnprintf(lines[records++],256,format,args);va_end(args);
    assert(n>0 && n<256);
}
#include "mesa_perf_production.inc"
int main(void)
{
    setbuf(stdout,NULL);
    struct savage2d engine={.poll_us=250,.fifo_wait_us=120,.fifo_waits=9,
        .drm_count=2,.drm_high_water=8,.fifo_samples=4,.fifo_used_sum=48,
        .fifo_used_max=32,.fifo_used_last=24,.cob_entries=32768,.io.now_us=clock_now,
        .fifo_sleeps=40,.fence_sleeps=7,.idle_sleeps=1,.sleep_us=48500};
    /* fx-agpport Part B: the last presentation's copy (ticket 5) is still
     * in the ring at the first record and proven complete at the second. */
    struct savage3d_device device={.engine=&engine,.present_ticket=5};
    engine.drm_tail=6; engine.drm_done=4;
    struct savage_mesa_client m={.device=&device,.perf.start=100,
        .submit_us=5000,.transfer_us=2000,.present_us=3000,.control_us=10000,
        .poll_base=50,.fifo_base=20,.upload_bytes=65536,
        .controls=22,.control_submit_us=4000,.event_wait_us=3500,.busy_base=1000,.pending_base=2000,
        .fifo_sleep_base=10,.fence_sleep_base=2,.idle_sleep_base=1,.sleep_us_base=8500};
    engine.gpu_busy_us=851000; engine.gpu_pending_us=932000;
    clock_us=100;mesa_perf_emit(&m);assert(!records && !split_calls);
    drm_frame_perf_present(&m.perf,1000);drm_frame_perf_present(&m.perf,21000);drm_frame_perf_present(&m.perf,51000);
    clock_us=1000100;mesa_perf_emit(&m);assert(records==6 && split_calls==1 && split_now==1000100);
    assert(strstr(lines[0],"frames=3 intervals=2 avg_us=25000 max_us=30000 gap_us=949100"));
    assert(strstr(lines[1],"control_us=10000 submit_us=5000 transfer_us=2000 present_us=3000 fence_poll_us=200 fifo_wait_us=100"));
    /* fx-savage16: control_us = PIO submission + EVENT_WAIT + verifier. */
    assert(strstr(lines[2],"[3d] control pid=77 controls=22 control_us=10000 submit_us=4000 event_wait_us=3500 verify_us=2500"));
    assert(strstr(lines[3],"transport=pio ring=2 ring_max=8 fifo_last=24 fifo_avg=12 fifo_max=32 fifo_samples=4 stalls=9 dma=0 upload_bytes=65536 read_bytes=0 cob_entries=32768"));
    /* GPU proven busy 850 ms of 1 s: the GPU bounds the frame rate. */
    assert(strstr(lines[4],"[3d] gpu busy_us=850000 pending_us=930000 window_us=1000000 wait_us=300 frames=3 pid=77 bound=gpu inflight=1"));
    /* fx-q3disp: the GPU-backpressure sleeps of the window. */
    assert(strstr(lines[5],"[3d] sleep pid=77 fifo_sleeps=30 fence_sleeps=5 idle_sleeps=0 sleep_us=40000"));
    assert(m.fifo_sleep_base==40 && m.fence_sleep_base==7 && m.idle_sleep_base==1 && m.sleep_us_base==48500);
    engine.drm_done=5;
    assert(engine.poll_us==250 && m.submit_us==5000 && !m.control_us && !m.upload_bytes);
    assert(!m.controls && !m.control_submit_us && !m.event_wait_us && m.busy_base==851000 && m.pending_base==932000);
    assert(!engine.fifo_samples && !engine.fifo_used_sum && engine.drm_high_water==2);
    clock_us=2000100;mesa_perf_emit(&m);assert(records==12 && split_calls==2);
    assert(strstr(lines[6],"frames=0 intervals=0 avg_us=0 max_us=0 gap_us=1949100"));
    assert(strstr(lines[7],"control_us=0 submit_us=0 transfer_us=0 present_us=0 fence_poll_us=0 fifo_wait_us=0"));
    assert(strstr(lines[8],"controls=0 control_us=0 submit_us=0 event_wait_us=0 verify_us=0"));
    assert(strstr(lines[9],"fifo_samples=0 stalls=0 dma=0 upload_bytes=0 read_bytes=0"));
    /* An idle second: the GPU waits for the CPU. */
    assert(strstr(lines[11],"[3d] sleep pid=77 fifo_sleeps=0 fence_sleeps=0 idle_sleeps=0 sleep_us=0"));
    assert(strstr(lines[10],"[3d] gpu busy_us=0 pending_us=0 window_us=1000000 wait_us=0 frames=0 pid=77 bound=cpu inflight=0"));
    /* Busy below 80% but the CPU waited 30% of the second for the GPU. */
    engine.gpu_busy_us+=500000; engine.gpu_pending_us+=700000; engine.poll_us+=300000;
    clock_us=3000100;mesa_perf_emit(&m);assert(records==18);
    assert(strstr(lines[16],"[3d] gpu busy_us=500000 pending_us=700000 window_us=1000000") && strstr(lines[16],"bound=mixed"));
    puts("Mesa second records: bounded actual-window/frame/driver/control/FIFO/GPU deltas, zero-frame gap, retained totals, PIO/DMA identity, gpu/cpu/mixed bound; no MMIO observations added PASS");
}
