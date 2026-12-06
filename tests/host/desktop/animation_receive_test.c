/* SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
#include <stdio.h>
static uint64_t ticks, recorded;
static uint64_t clock_read(void) { return ticks+=100; }
static uint64_t client_clock(struct desktop *d) { return d->time_ns(); }
void desk_flush(struct desktop *d, int i) { (void)d; (void)i; }
void desk_drop_client(struct desktop *d, int i) { (void)d; (void)i; assert(0); }
void desk_receive(struct desktop *d, int i, const struct ciuki_message *m) { (void)d; (void)i; (void)m; }
void desk_trace_words(struct desktop *d, unsigned type, const uint64_t *v, unsigned n)
{
    (void)d; assert(type==DT_CALL && n==6);
    recorded=v[2]-v[1]; ticks+=400; errno=EIO;
}
static int empty(int fd, struct ciuki_message *m, uint32_t flags)
{ (void)fd; (void)m; (void)flags; errno=EAGAIN; return -1; }
#include "receive.inc"
int main(void)
{
    static struct desktop d;
    d.time_ns=clock_read; d.animation.active=1; d.next_frame_ns=1000000000;
    d.clients[0].channel=1; d.workload_trace=(void *)1;
    desk_receive_turn(&d,0,empty);
    assert(recorded==100 && d.animation.stats.receive_max_ns==recorded);
    assert(errno==EAGAIN && d.clients[0].rx_empty_ns);
    puts("PASS receive endpoint: CALL=receive_max=100 ns, 400 ns recorder excluded, errno preserved");
    return 0;
}
