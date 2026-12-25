/* The display harness's hardware/service fakes call the actual registry and
 * BIOS broker through the composition boundary. Core display.c/fbdev.c and
 * the OpenChrome accel_ops stay production code.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "openchrome_dos_broker.h"
#define main chrome_display_regression_main
#include CHROME_DOS_DISPLAY_SOURCE
#undef main

static const struct fb_device *native_frame;
static void *native_map(void *p,uint32_t cap,uint32_t phys,uint32_t bytes)
{
    (void)p;(void)cap;
    assert(native_frame && phys==native_frame->phys && bytes<=8u<<20);
    return (void *)native_frame->mapped;
}
void chrome_display_bind(const struct fb_device *fb,const struct accel_ops *ops)
{
    assert(fb && fb->present && ops && ops->stop && !changing && !switching && !fullscreen_display);
    native_frame=fb;
    resources=chrome_bios_registry_entries();
    device=*fb;initialized=true;acceleration=ops;adapter=NULL;
    owner=true;g_ticks=100;current=&desktop;
    replace_hook=native_map;
    g_boot=(struct ciuki_boot_info){.version=3,.flags=CBI_F_VBE_CTRL_VALID,.vbe_mode=fb->mode_id,
        .fb_phys=fb->phys,.fb_width=fb->width,.fb_height=fb->height,.fb_pitch=fb->pitch,.fb_bpp=fb->bpp};
    g_boot.display=(struct ciuki_boot_display){.tag=CBI_DISPLAY_TAG,.size=sizeof(g_boot.display),
        .vbe_version=0x300,.vram_bytes=8u<<20,.mode_count=2,
        .modes={{fb->mode_id,fb->width,fb->height,fb->bpp,fb->pitch,1,0},
                {0x118,1024,768,32,4096,1,0}}};
}
int chrome_display_begin(void)
{
    int error=display_fullscreen_begin(0x13);
    if (error) fprintf(stderr,"DOS display entry error=%d failure=%s\n",error,mode_failure_record);
    assert(!switching);
    if(!error)assert(changing && fullscreen_display && !fullscreen_native && suspended && !fbdev_get()->present);
    else assert(!changing);
    return error;
}
int chrome_display_begin_vbe(void)
{
    /* Detected 1024x768x32 tuple, backed by the BIOS's actual 0x118 mode. */
    g_boot.display.vram_bytes=16u<<20; /* firmware estimate exceeds measured native storage */
    int error=display_fullscreen_begin(DOS_VBE_DETECTED_FIRST+7);
    g_boot.display.vram_bytes=8u<<20;
    assert(!switching);
    if (!error) assert(changing && fullscreen_display && !fullscreen_native && suspended &&
        !fbdev_get()->present && fullscreen_lfb.mapped && fullscreen_lfb.bytes==8u<<20 &&
        fullscreen_lfb.width==1024 && fullscreen_lfb.height==768 && fullscreen_lfb.bpp==32);
    return error;
}
int chrome_display_try_render(void)
{
    int e=fbdev_render3d_enter(device.generation);
    if(!e)fbdev_render3d_leave();
    assert(!accel_inflight && !drawing);
    return e;
}
int chrome_display_recover(void)
{
    gen_t generation=device.generation;
    int e=recover_mode(device.mode_id,false);
    assert(!switching && !changing);
    if (!e) assert(device.generation==generation && device.present);
    return e;
}
void chrome_display_repaint(void)
{
    assert(!changing && !fullscreen_display && device.present);
    display_frame_complete(device.generation,true);
}
void chrome_display_cpu_present(void)
{
    assert(!changing && device.present && fbdev_cpu_ready());
    assert(fbdev_console_begin());fbdev_console_end();
    uint32_t rgb=0x00123456;
    struct fb_surface surface={&rgb,1,1,4,4};struct fb_rect rect={32,32,1,1};
    assert(!fbdev_present(&surface,&rect));
}
int chrome_display_end(struct fb_device *fb)
{
    gen_t old=fb->generation;
    int error=display_fullscreen_end();
    if(error)fprintf(stderr,"DOS display return error=%d present=%u mode=%x old=%u new=%u failure=%s\n",
        error,(unsigned)fbdev_get()->present,fbdev_get()->mode_id,old,fbdev_get()->generation,mode_failure_record);
    assert(!switching);
    if(error)assert(changing && fullscreen_display && suspended);
    if(!error) {
        assert(!fullscreen_display && !suspended && fbdev_get()->present &&
               fbdev_get()->generation!=old);
        *fb=*fbdev_get();
        display_frame_complete(fb->generation,true);
    }
    return error;
}
/* fx-chromerec Part 7 (review r4 finding 4): the production watchdog and
 * the desktop's F5 (CIUKI_DISPLAY_RECOVERY_RETRY through display_syscall)
 * drive a held retained DOS session; the recovery record is read back. */
unsigned chrome_display_watchdog(unsigned polls,int *error)
{
    for (unsigned i=0;i<polls;i++) { g_ticks+=5000; display_watchdog_poll(); }
    if (error) *error=recovery.error;
    return recovery.state;
}
unsigned chrome_display_abandon_failures(void) { return fullscreen_abandon_failures; }
bool chrome_display_held(void) { return fullscreen_display && fbdev_session_retained(); }
/* fx-chromerec Part 8 (review r5 findings 1-2): the text step, the grant
 * suspension and the kernel console as the production display sees them. */
unsigned chrome_display_text_calls(void) { return text_calls; }
unsigned chrome_display_contract_records(void) { return contract_records; }   /* fx-chromerec Part 9 */
/* fx-chromerec Part 9 (review r6 finding 3): the common layer's verdict on a
 * failed return (fbdev_session_resume: parked again or not). */
bool chrome_display_session_parked(void) { return session_parked; }
const struct fb_device *chrome_display_front(void) { return fbdev_get(); }
bool chrome_display_suspended(void) { return suspended; }
bool chrome_display_console(void)
{
    if (!fbdev_console_begin()) return false;
    fbdev_console_end();return true;
}
int chrome_display_retry(struct fb_device *fb)
{
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    memcpy(user+16,&q,8);
    current=&desktop;
    struct trap_frame t={.ebx=CIUKI_DISPLAY_RECOVERY_RETRY,.ecx=16};
    int error=display_syscall(&t);
    assert(!switching);
    if (!error) {
        assert(!fullscreen_display && !suspended && fbdev_get()->present);
        *fb=*fbdev_get();
        display_frame_complete(fb->generation,true);
    }
    return error;
}
/* fx-chromerec Part 10 (review r7 finding 1): an entry whose park was
 * partial and whose rollback return failed keeps the session held. */
int chrome_display_begin_held(void)
{
    int error=display_fullscreen_begin(0x13);
    assert(!switching);
    if (error) fprintf(stderr,"DOS display entry error=%d (held rollback expected)\n",error);
    return error;
}
/* fx-chromerec Part 10 (review r7 finding 2): the CPU notice drawn into the
 * committed frame (display_test.c's console_frame_neutral model), and the
 * text calls the broker refused (review r7 finding 8). */
unsigned chrome_display_frame_notices(void) { return frame_notice_calls; }
const char *chrome_display_frame_notice(void) { return frame_notice_last; }
unsigned chrome_display_text_refusals(void) { return text_refusals; }
bool chrome_display_partial(void) { return session_partial; }
void chrome_display_finish(void)
{
    assert(!fullscreen_display && !switching && !changing);
    free(window);window=NULL;change_window=NULL;change_capacity=0;
}
