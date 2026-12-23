/* The real fbdev batch executor/recovery and mode admission. Only kernel
 * services are supplied by the existing registry/presenter model.
 * SPDX-License-Identifier: MIT */
#include CHROME_COMMAND_SOURCE
#include "openchrome_recovery.h"
static struct task recovery_task,foreign_task;
static struct accel_ops recovery_ops;
static struct display_driver recovery_driver;
static void (*recovery_quarantine)(const char *);
static bool defer_stop;
static int (*recovery_stop)(void *);
static void quarantine_engine(const char *reason)
{ CHECK(locks==1);recovery_quarantine(reason); }
static int deferred_stop(void *ctx)
{ return defer_stop ? -EBUSY : recovery_stop(ctx); }
static int broken_command(void *ctx,const struct swdib_command *c)
{ (void)ctx;(void)c;return -EIO; } /* accepted batch loses completion */
void chrome_recovery_init(const struct fb_device *fb,const struct accel_ops *ops,void (*quarantine)(const char *))
{
    setup();g_current=&recovery_task;
    device=*fb;device.windowed=true; /* CPU-backed scanout model */
    windowed_fixture=true;window_phys=fb->phys;window_bytes=fb->size;window_base=(void *)fb->mapped;
    reservation=(struct resource){.type=RES_MMIO,.start=fb->phys,.end=fb->phys+fb->size,
        .owner="fbdev",.state=RS_ACTIVE,.generation=fb->generation};
    recovery_ops=*ops;recovery_stop=ops->stop;recovery_ops.stop=deferred_stop;
    recovery_driver=s3savage_driver;recovery_driver.quarantine=quarantine_engine;
    recovery_quarantine=quarantine;adapter=&recovery_driver;acceleration=&recovery_ops;
    accel_marker_request=ACCEL_MARKER_IDLE;defer_stop=false;
}
void chrome_recovery_begin(void)
{
    const struct accel_ops *ops=acceleration;
    make_job(1);acceleration=ops;
    job.header.generation=device.generation;
    job.targets[0].device=device;
    recovery_ops.command=broken_command;recovery_ops.command_bits=command_bits;
    defer_stop=true;
    CHECK(fbdev_batch_execute(&job)==-EIO && job.reply.state==CIUKI_FENCE_RECOVERING);
    CHECK(job.reply.flags&CIUKI_FENCE_PARTIAL_DIRTY);
    CHECK(batch_owner==&job && drawing==PRESENT_BUSY && accel_inflight && !locks);
    defer_stop=false;
}
void chrome_recovery_finish(void)
{
    CHECK(fbdev_batch_recover(&job));
    CHECK(job.reply.state==CIUKI_FENCE_STOPPED && (job.reply.flags&CIUKI_FENCE_CPU_SAFE));
    CHECK(!batch_owner && !drawing && !accel_inflight && !locks && !changing && !mode_stop_task);
    CHECK(fbdev_cpu_ready());
    struct fb_rect r={0,0,1,1};
    CHECK(!fbdev_fill(&r,0x123456)); /* software presents resume after stop */
    CHECK(!failures);
}
int chrome_recovery_enter(uint32_t generation) { return fbdev_render3d_enter(generation); }
void chrome_recovery_leave(void) { fbdev_render3d_leave(); }
bool chrome_recovery_stop_task(void) { return fbdev_stop_task(); }
void chrome_recovery_foreign(bool foreign) { g_current=foreign?&foreign_task:&recovery_task; }
void chrome_recovery_stop_probe(int (*probe)(void *),void *ctx)
{
    /* A negative test of authority inside the same stop bracket. */
    bool saved=changing;changing=true;mode_stop_task=g_current;
    CHECK(probe(ctx)<0);
    mode_stop_task=NULL;changing=saved;
}
static bool recoverable_fixture(const char *trigger,const char **why)
{ (void)trigger;*why="fixture-recovery";return true; }
static int recovered_fixture(const char **why)
{ *why="fixture-next-activation";return 0; }
void chrome_recovery_quarantine(void)
{
    recovery_driver.recoverable=recoverable_fixture;recovery_driver.recover=recovered_fixture;
    accel_vfs=(void *)1;quarantine_block=accel_blocked=true;
    CHECK(!fbdev_accel_recover("fixture") && !changing && !locks);
    CHECK(!failures);
}
/* fx-recland (owner rule: no frozen screen in any failure case): after a
 * failed recovery and its stop, software presents still reach the frame. */
void chrome_recovery_cpu_present(void)
{
    CHECK(fbdev_cpu_ready() && !changing && !locks);
    struct fb_rect r={0,0,1,1};
    CHECK(!fbdev_fill(&r,0x654321));
    /* fx-recland Part 2 (review r1 finding 4): the owner rule's proof is
     * fatal here, not left to later unrelated asserts. */
    if(failures) {
        printf("FAIL %s:%d chrome_recovery_cpu_present: no CPU present after the failed recovery's stop\n",__FILE__,__LINE__);
        fflush(stdout);abort();
    }
}
void chrome_recovery_mode(void)
{
    CHECK(!fbdev_change_begin() && changing && !locks);
    fbdev_change_end();
    CHECK(!changing && !locks && !failures);
}
