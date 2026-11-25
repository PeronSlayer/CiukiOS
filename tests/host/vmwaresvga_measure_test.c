/* fx-svga round 3, decision S11.3 "the DDX everywhere, measured": the device
 * work of the native engine's (engine.c) 2D operations, to set beside the
 * DDX owner's (tests/host/vmware_owner_test.c --measure). Register accesses
 * (each a port I/O, a VM exit on a hypervisor), FIFO words, BUSY polls and
 * CPU bytes written into the frame, per operation, on the fixture's model.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vmwaresvga_fixture.h"
static struct vmsvga_engine engine;
static unsigned reads;
static uint32_t counted_read(void *ctx,unsigned reg) { reads++; return fake_read(ctx,reg); }
struct work { unsigned wr, rd, busy, words, packets; };
static struct work mark;
static void begin(void) { mark=(struct work){fake.writes,reads,fake.busy_reads,fake.fifo_writes,fake.packets}; }
static void end(const char *what,unsigned cpu_bytes)
{
    printf("MEASURE engine %-28s reg_writes=%u reg_reads=%u busy_reads=%u fifo_stores=%u packets=%u cpu_bytes=%u\n",
           what,fake.writes-mark.wr,reads-mark.rd,fake.busy_reads-mark.busy,fake.fifo_writes-mark.words,
           fake.packets-mark.packets,cpu_bytes);
}
int main(void)
{
    fake_setup(32,false);
    struct vmsvga_io io=fake_io(); io.read=counted_read; fake.engine=&engine;
    CHECK(!vmsvga_engine_init(&engine,&io,&fake.fb,0xe8000000,sizeof(fake.fifo)));
    struct fb_rect r={0,0,32,32};
    begin(); CHECK(!engine.ops.fill_rect(&engine,&r,0x123456)); end("fill (RECT_FILL, any size)",0);
    r=(struct fb_rect){0,0,16,16};
    begin(); CHECK(!engine.ops.copy_rect(&engine,&r,8,8)); end("copy (RECT_COPY, any size)",0);
    struct accel_cursor c={0};
    for (unsigned y=0;y<32;y++) { c.mask[y]=0xffff0000u>>(y%16); c.image[y]=0xf0f0f0f0u; }
    c.foreground=0xffffff;
    begin(); CHECK(!engine.ops.cursor_set(&engine,&c)); end("cursor image (DEFINE_CURSOR 32x32)",0);
    begin(); CHECK(!engine.ops.cursor_move(&engine,5,6)); end("cursor move (registers)",0);
    begin(); CHECK(!engine.ops.cursor_show(&engine,true)); end("cursor show (registers)",0);
    /* a full-frame present is CPU writes for both owners: the frame bytes */
    begin(); end("full frame 1024x768x32 (CPU)",1024u*768u*4u);
    CHECK(engine.cpu_safe && !engine.pending);
    puts("vmwaresvga engine measurement: PASS");
    return 0;
}
