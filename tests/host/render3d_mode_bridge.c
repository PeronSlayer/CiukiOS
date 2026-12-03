/* Join the production Savage owner fixture to the production framebuffer,
 * display and lease transactions. This fixture's hardware/registry namespace
 * is localized when linked, as in the existing USER/kernel host bridges.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MODE_TEST_MAIN mode_fixture_main
#include "display_present_modes_test.c"
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include <w32/display_lease.h>
extern void owner_mode_resume(void);
extern void owner_mode_cds(void);
static struct savage2d *probe_engine;
static int stop_probe_engine(void *ctx)
{
    assert(ctx==&accel_ports_owned && !render3d_preparing);
    int e=savage3d_owner_stop(probe_engine);
    assert(!e && !probe_engine->quarantined && probe_engine->cpu_safe);
    return stop_accel(ctx);
}
static struct accel_ops probe_acceleration;
void owner_mode_setup(struct savage2d *engine)
{
    fixture(); is_supersavage=native_supported=prepare_failure=true;
    g_boot.display.modes[1].pitch=1280;
    device.generation=resources[device.handle].generation=42;
    probe_engine=engine;
    probe_acceleration=test_acceleration; probe_acceleration.stop=stop_probe_engine;
    acceleration=&probe_acceleration; accel_ports_owned=true;
}
int owner_mode_prepare(uint32_t generation) { return fbdev_render3d_prepare(generation); }
bool owner_mode_interrupted(void) { return fbdev_render3d_interrupted(); }
void owner_mode_prepared(void) { fbdev_render3d_prepared(); }
int owner_mode_prepare_cancel(uint32_t generation,void (*cancel)(void))
{ return fbdev_render3d_prepare_cancel(generation,cancel); }
/* A synchronous admission call here would run on the desktop's lease
 * stack, after suspending its grant, and can wait for another long probe. */
int render3d_native_prepare(void) { assert(!"qualification inside CDS transition"); return -ENODEV; }
static struct ciuki_w32_display_args cds_lease;
int owner_mode_request(unsigned acquire,struct dd_lease *tuple)
{
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread t={.process=&desktop};
    if (acquire) cds_lease=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,
        .mode=0x111,.scale=1,.surface={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565}};
    else cds_lease.action=W32_DISPLAY_REVOKE;
    w32_display_call(&t,&cds_lease);
    if (cds_lease.error || !cds_lease.result) return -EIO;
    if (acquire) {
        assert(display_present_active() && suspended && fbdev_get()->width==640 && fbdev_get()->height==480);
        *tuple=(struct dd_lease){.active=1,.token=cds_lease.token,.generation=cds_lease.generation,
            .width=640,.height=480,.bpp=16,.pitch=1280,.format=CIUKI_PRESENT_RGB565};
    }
    return 0;
}
void owner_mode_fullscreen(void)
{
    assert(render3d_preparing && !presenter.owner);
    /* CPU qualification owns no presenter: ordinary desktop pixels can
     * still be submitted before the mode request cancels its pin. */
    uint32_t pixel=0x123456;
    assert(!fbdev_present_native(fbdev_get()->generation,0,0,&pixel,1));
    uint64_t before=g_ticks;
    probe_sleep=owner_mode_resume;
    owner_mode_cds();
    probe_sleep=0;
    assert(g_ticks-before==1); /* one checkpoint, never the five-second wait */
    assert(!render3d_preparing && !changing && !display_present_active() && !suspended && owner &&
        fbdev_get()->mode_id==0x118 && native_begins==1 && native_ends==1 && native_recovered);
    free(aperture); aperture=0; free(window); window=0;
    puts("production boot probe + ChangeDisplaySettingsA(CDS_FULLSCREEN): marker cleanup, 640x480 entry and desktop restoration PASS");
}

/* sdk/win32/user32/desktop.c compares window class names with USER's own
 * case-insensitive compare (defined in classic.c, which this bridge does not
 * link): the same ASCII rule here. */
int u32_stricmp(const char *a, const char *b);
int u32_stricmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y || !x) return x - y;
    }
}
