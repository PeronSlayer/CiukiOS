/* Exercise the production activation function, including its restoration.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include "../../src/kernel/drivers/video/mach64/engine.h"
#include "../../src/kernel/drivers/video/pixel_diagnostic.h"
volatile uint64_t g_ticks;
static uint64_t ktime_ticks(void) { return g_ticks; }
static unsigned mismatches, syncs, fail_sync, drains, cursor_calls;
static int command_error, cursor_error;
static int op_sync(void *ctx)
{
    struct m64_engine *s=ctx;
    if (++syncs==fail_sync) { s->cpu_safe=false; return -ETIMEDOUT; }
    s->cpu_safe=true;
    return 0;
}
static unsigned op_caps(void *ctx) { (void)ctx; return 3; }
static int cursor_test(const struct accel_ops *ops,uint64_t until,bool (*cancel)(void *),void *ctx)
{ (void)ops;(void)until;(void)cancel;(void)ctx;cursor_calls++;return cursor_error; }
void display_pixel_mismatch(void) { mismatches++; }
void framebuffer_write_drain(void) { drains++; }
void m64_quarantine(struct m64_engine *s,const char *reason)
{ s->quarantined=true;s->reason=reason; }
static int fill(void *ctx,const struct fb_rect *r,uint32_t c)
{ (void)ctx;(void)r;(void)c;return command_error; }
static int copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ (void)ctx;(void)r;(void)x;(void)y;return command_error; }
#include "mach64_activation.inc"
int main(void)
{
    uint8_t pixels[8*4*4], saved[sizeof(pixels)];
    memset(pixels,0xa5,sizeof(pixels));memcpy(saved,pixels,sizeof(saved));
    struct m64_engine s={.active=true,.cpu_safe=true,
        .fb={.mapped=pixels,.pitch=32,.bpp=32},.ops={.fill_rect=fill,.copy_rect=copy}};
    assert(!activation(&s) && mismatches==32 && cursor_calls==1 && drains==1 && !s.quarantined);
    assert(!memcmp(pixels,saved,sizeof(pixels)));
    command_error=-EIO;syncs=0;
    assert(activation(&s)==-EIO && s.quarantined && !memcmp(pixels,saved,sizeof(pixels)));
    command_error=0;syncs=0;s.quarantined=false;fail_sync=2;
    assert(activation(&s)==-ETIMEDOUT && s.quarantined);
    fail_sync=0;syncs=0;s.quarantined=false;cursor_error=-EIO;
    assert(activation(&s)==-EIO && s.quarantined);
    cursor_error=0;syncs=0;s.quarantined=false;fail_sync=3;
    unsigned restored=drains;
    assert(activation(&s)==-EIO && s.quarantined && !s.cpu_safe && drains==restored);
    puts("PASS Mach64 admission: differing raster admitted; command/cursor failures and hangs contained; restoration requires idle");
    return 0;
}
