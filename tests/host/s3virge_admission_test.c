/* fx-integgfx: production ViRGE probe keeps raster differences diagnostic,
 * while command, idle and cursor failures still refuse admission.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../../src/kernel/drivers/video/native.h"
#include <ciuki/swdib.h>
#include "../../src/kernel/drivers/video/pixel_diagnostic.h"
#include "virge_admission_fixture.inc"
volatile uint64_t g_ticks;
static unsigned mismatches, faults, syncs, drains, operations;
static int command_error, cursor_error;
static unsigned fail_sync;
void display_pixel_mismatch(void) { mismatches++; }
int video_sync(void *ctx)
{ (void)ctx;return ++syncs==fail_sync ? -ETIMEDOUT : 0; }
int video_fault(struct video_native *s,const char *why,int e)
{ (void)why;faults++;s->quarantined=true;return e; }
int video_cursor_test(const struct accel_ops *ops,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{ (void)ops;(void)deadline;(void)cancel;(void)ctx;return cursor_error; }
static void drain(void *ctx) { (void)ctx;drains++; }
/* Complete without changing pixels: each reference difference must be a
 * diagnostic, rather than a fabricated transport/engine failure. */
static int fixture_fill(void *ctx,const struct fb_rect *r,uint32_t color)
{ (void)ctx;(void)r;(void)color;operations++;return command_error; }
static int fixture_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ (void)ctx;(void)r;(void)x;(void)y;operations++;return command_error; }
static int fixture_pattern(void *ctx,const struct fb_rect *r,const uint8_t bits[8],uint32_t fg,uint32_t bg)
{ (void)ctx;(void)r;(void)bits;(void)fg;(void)bg;operations++;return command_error; }
int main(void)
{
    uint8_t pixels[16*16*2],saved[sizeof(pixels)];
    memset(pixels,0xA5,sizeof(pixels));memcpy(saved,pixels,sizeof(saved));
    struct video_native s={.cpu_safe=true,.cursor_available=true,
        .fb={.width=16,.height=16,.pitch=32,.size=sizeof(pixels),.bpp=16,
             .red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,.mapped=pixels},
        .ops={.fill_rect=fixture_fill,.copy_rect=fixture_copy,.pattern_rect=fixture_pattern},.io={.drain=drain}};
    assert(!probe_pixels(&s) && mismatches==5 && !faults && operations==5 && drains==1);
    assert(!s.quarantined && !memcmp(saved,pixels,sizeof(saved)));
    command_error=-EIO;syncs=0;
    assert(probe_pixels(&s)==-EIO && faults==1);
    command_error=0;syncs=0;s.quarantined=false;fail_sync=2;
    assert(probe_pixels(&s)==-ETIMEDOUT && faults==2);
    fail_sync=0;syncs=0;s.quarantined=false;cursor_error=-EIO;
    assert(probe_pixels(&s)==-EIO && faults==3);
    puts("PASS ViRGE admission: raster differences are diagnostic; command, idle timeout and cursor failures refuse; saved pixels restored");
    return 0;
}
