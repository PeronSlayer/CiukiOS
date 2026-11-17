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
static char lines[9][256];
static uint64_t clock_now(void *ctx) { (void)ctx;return clock_us; }
uint32_t drm_client_pid(const struct render3d_service *s) { (void)s;return 77; }
void klog_periodic(const char *format,...)
{
    assert(records<9);va_list args;va_start(args,format);
    int n=vsnprintf(lines[records++],256,format,args);va_end(args);
    assert(n>0 && n<256);
}
#include "mesa_perf_production.inc"
int main(void)
{
    setbuf(stdout,NULL);
    struct savage2d engine={.poll_us=250,.fifo_wait_us=120,.fifo_waits=9,
        .drm_count=2,.drm_high_water=8,.fifo_samples=4,.fifo_used_sum=48,
        .fifo_used_max=32,.fifo_used_last=24,.cob_entries=32768,.io.now_us=clock_now};
    struct savage3d_device device={.engine=&engine};
    struct savage_mesa_client m={.device=&device,.perf.start=100,
        .submit_us=5000,.transfer_us=2000,.present_us=3000,.control_us=10000,
        .poll_base=50,.fifo_base=20,.upload_bytes=65536};
    clock_us=100;mesa_perf_emit(&m);assert(!records);
    drm_frame_perf_present(&m.perf,1000);drm_frame_perf_present(&m.perf,21000);drm_frame_perf_present(&m.perf,51000);
    clock_us=1000100;mesa_perf_emit(&m);assert(records==3);
    assert(strstr(lines[0],"frames=3 intervals=2 avg_us=25000 max_us=30000 gap_us=949100"));
    assert(strstr(lines[1],"control_us=10000 submit_us=5000 transfer_us=2000 present_us=3000 fence_poll_us=200 fifo_wait_us=100"));
    assert(strstr(lines[2],"transport=pio ring=2 ring_max=8 fifo_last=24 fifo_avg=12 fifo_max=32 fifo_samples=4 stalls=9 dma=0 upload_bytes=65536 read_bytes=0 cob_entries=32768"));
    assert(engine.poll_us==250 && m.submit_us==5000 && !m.control_us && !m.upload_bytes);
    assert(!engine.fifo_samples && !engine.fifo_used_sum && engine.drm_high_water==2);
    clock_us=2000100;mesa_perf_emit(&m);assert(records==6);
    assert(strstr(lines[3],"frames=0 intervals=0 avg_us=0 max_us=0 gap_us=1949100"));
    assert(strstr(lines[4],"control_us=0 submit_us=0 transfer_us=0 present_us=0 fence_poll_us=0 fifo_wait_us=0"));
    assert(strstr(lines[5],"fifo_samples=0 stalls=0 dma=0 upload_bytes=0 read_bytes=0"));
    puts("Mesa second records: bounded actual-window/frame/driver/FIFO deltas, zero-frame gap, retained totals, PIO/DMA identity; no MMIO observations added PASS");
}
