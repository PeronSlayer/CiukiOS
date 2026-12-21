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
    assert(native_frame && phys==native_frame->phys && bytes==native_frame->size);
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
        .vbe_version=0x300,.vram_bytes=8u<<20,.mode_count=1,
        .modes={{fb->mode_id,fb->width,fb->height,fb->bpp,fb->pitch,1,0}}};
}
int chrome_display_begin(void)
{
    int error=display_fullscreen_begin(0x13);
    assert(!switching);
    if(!error)assert(changing && fullscreen_display && !fullscreen_native && suspended && !fbdev_get()->present);
    else assert(!changing);
    return error;
}
int chrome_display_try_render(void)
{
    int e=fbdev_render3d_enter(device.generation);
    if(!e)fbdev_render3d_leave();
    assert(!accel_inflight && !drawing);
    return e;
}
int chrome_display_end(struct fb_device *fb)
{
    gen_t old=fb->generation;
    int error=display_fullscreen_end();
    if(error)fprintf(stderr,"DOS display return error=%d present=%u mode=%x old=%u new=%u failure=%s\n",
        error,(unsigned)fbdev_get()->present,fbdev_get()->mode_id,old,fbdev_get()->generation,mode_failure_record);
    assert(!switching && !changing);
    if(!error) {
        assert(!fullscreen_display && !suspended && fbdev_get()->present &&
               fbdev_get()->generation!=old);
        *fb=*fbdev_get();
        display_frame_complete(fb->generation,true);
    }
    return error;
}
void chrome_display_finish(void)
{
    assert(!fullscreen_display && !switching && !changing);
    free(window);window=NULL;change_window=NULL;change_capacity=0;
}
