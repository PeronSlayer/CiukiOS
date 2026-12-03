/* SPDX-License-Identifier: MIT
 * Exercise the production wrappers with a deterministic 100 ns clock.
 * Even a zero-cost recorder must not become part of a driver's duration. */
#include "../../../apps/desktop/compositor.c"
#include <assert.h>
uint64_t ticks;
extern uint64_t detailed_ns, generic_ns;
static uint64_t clock_read(void) { return ticks+=100; }
static int immediate_present(int fd, int surface, const struct ciuki_rect *r)
{ (void)fd; (void)surface; (void)r; errno=EINTR; return 0; }
static int immediate_accel(int fd, const struct ciuki_accel_request *q)
{ (void)fd; (void)q; errno=EINTR; return 0; }
static int immediate_batch(int fd, const void *p, uint32_t n, struct ciuki_batch_reply *r)
{ (void)fd; (void)p; (void)n; memset(r,0,sizeof(*r)); r->fence=1; r->flags=CIUKI_FENCE_CPU_SAFE; errno=EINTR; return 0; }
static int immediate_query(int fd, uint32_t generation, struct ciuki_command_info *info)
{ (void)fd; (void)generation; memset(info,0,sizeof(*info)); errno=EINTR; return 0; }
static int immediate_fence(int fd, uint64_t f, uint16_t op, uint32_t ms, struct ciuki_batch_reply *r)
{ (void)fd; (void)f; (void)op; (void)ms; (void)r; errno=EINTR; return 0; }
int main(void)
{
    static struct desktop d;
    d.time_ns=clock_read; d.animation.active=1;
    d.ops.present=immediate_present; d.accel=immediate_accel;
    d.batch=immediate_batch; d.fence=immediate_fence; d.commands=immediate_query;
    /* The strong test recorder adds 400 ns per serialization. */
    d.workload_trace=(void *)1;
    struct ciuki_rect r={.width=1,.height=1};
    assert(!present_one(&d,0,&r) && errno==EINTR);
    assert(d.animation.stats.call_max_ns==100 && d.animation.stats.frame_call_ns==100);
    assert(detailed_ns==100 && generic_ns==detailed_ns);
    command_query(&d); assert(generic_ns==100 && d.animation.stats.call_max_ns==100);
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_FILL};
    assert(!accel_call(&d,&q) && errno==EINTR);
    assert(d.animation.stats.call_max_ns==100);
    struct ciuki_batch_record b={.opcode=CIUKI_CMD_SYNC};
    assert(!command_submit_targets(&d,&b,1,NULL,0,0) && errno==EINTR);
    assert(d.animation.stats.call_max_ns==100 && generic_ns==100);
    puts("PASS immediate calls: 100 ns duration, recorder excluded, errno preserved");
    return 0;
}
