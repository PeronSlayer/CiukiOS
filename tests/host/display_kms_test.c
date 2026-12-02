/* Round 12: real display core and fbdev console publication, fake provider.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main original_display_test_main
#include "display_test.c"
#undef main

static unsigned provider_sets,provider_begins,provider_ends,provider_polls;
static int provider_error;
static bool provider_master,provider_return_failure;
static uint8_t *kms_pixels;
/* A KMS scanout record (fx-r300) for the one-owner refusal; never run. */
static int scanout_handover(void *ctx,const struct fb_device *f,bool *owed) { (void)ctx;(void)f;(void)owed;abort(); }
static int scanout_handback(void *ctx) { (void)ctx;abort(); }
static int scanout_restore(void *ctx,const struct fb_device *f) { (void)ctx;(void)f;abort(); }
static int provider_query(struct ciuki_display_info *out)
{
    out->mode_count=2;
    out->modes[0]=(struct ciuki_display_mode){.id=0x8000,.width=800,.height=600,.bpp=32,.pitch=3200,.linear=1};
    out->modes[1]=(struct ciuki_display_mode){.id=0x8001,.width=1280,.height=1024,.bpp=32,.pitch=5120,.linear=1};
    return 0;
}
static int provider_refresh(struct ciuki_display_refresh *out)
{
    out->width=out->mode_id==0x8000 ? 800 : 1280;
    out->height=out->mode_id==0x8000 ? 600 : 1024;
    out->current_millihz=60000;
    out->supported_count=1; out->rates_millihz[0]=60000;
    return 0;
}
static int provider_set(uint16_t id,uint32_t refresh)
{
    if (provider_master) return -EBUSY;
    if (provider_error) return provider_error;
    if ((id!=0x8000 && id!=0x8001) || (refresh && refresh!=60000)) return -EINVAL;
    int e=fbdev_kms_begin();
    if (e) return e;
    struct fb_device next=device;
    next.width=id==0x8000 ? 800 : 1280; next.height=id==0x8000 ? 600 : 1024;
    next.pitch=next.width*4; next.size=next.pitch*next.height;
    next.phys=0xe1000000; next.mapped=kms_pixels; next.mode_id=id;
    e=fbdev_kms_publish(&next);
    fbdev_kms_end(!e,false);
    provider_sets++;
    return e;
}
static int provider_blank(bool off) { (void)off;return provider_master ? -EBUSY : 0; }
static int provider_begin(void)
{
    if (provider_master) return -EBUSY;
    int e=fbdev_kms_begin();
    if (e) return e;
    provider_begins++;
    accel_ports_owned=false;
    assert(!fbdev_kms_withdraw());
    fbdev_kms_end(false,true);
    return 0;
}
static int provider_end(bool broker_released)
{
    provider_ends++;
    assert(broker_released && !accel_ports_owned && kms_firmware);
    int e=fbdev_kms_begin();
    assert(!e);
    if (!provider_return_failure) { struct fb_device next=device; assert(!fbdev_kms_publish(&next)); accel_ports_owned=true; }
    fbdev_kms_end(!provider_return_failure,false);
    return provider_return_failure ? -EIO : 0;
}
static void provider_poll(void) { provider_polls++; }
int main(int argc,char **argv)
{
    assert(!fbdev_buffers_reserve());
    fixture();
    acceleration=&test_acceleration; accel_ports_owned=true;
    kms_pixels=calloc(1,1280u*1024u*4u); assert(kms_pixels);
    struct display_kms_provider provider={provider_query,provider_refresh,provider_set,provider_blank,
        provider_begin,provider_end,provider_poll,0x118,0xe0000000,.id="test-kms"};
    struct display_kms_provider invalid=provider;
    invalid.handover=scanout_handover; /* incomplete/mixed operations never retain an owner */
    assert(display_kms_register(&invalid)==-EINVAL && !kms);
    invalid=provider;invalid.id=NULL;
    assert(display_kms_register(&invalid)==-EINVAL && !kms);
    if (argc>1 && !strcmp(argv[1],"worker-failure")) {
        /* fx-nvvieux round 11 merge: one native scanout owner. An adopted
         * v3.3 render console refuses the KMS registration (no worker), a
         * registered KMS provider refuses the adoption. */
        static const struct display_mode_provider console_owner;
        render_console_provider=&console_owner;
        assert(display_kms_register(&provider)==-EBUSY && !kms && !watchdog && !workers_started);
        render_console_provider=NULL;
        worker_create_failure=true;
        assert(display_kms_register(&provider)==-ENOMEM && !kms && !watchdog && !workers_started);
        worker_create_failure=false;
        assert(!display_kms_register(&provider) && kms==&provider && watchdog && workers_started==1);
        assert(fbdev_get()->present && display_render3d_adopt(fbdev_get()->generation)==-EBUSY && !render_console_provider);
        /* fx-gpumerge round 3: one KMS display owner. A registered console
         * provider refuses a KMS scanout hand-over (fx-r300's registration)
         * and the hand-over, while registered, refuses the console provider. */
        static const struct display_kms_provider scanout={.id="other-kms",.handover=scanout_handover,
            .handback=scanout_handback,.restore=scanout_restore};
        assert(display_kms_register(&scanout)==-EBUSY && kms==&provider);
        display_kms_unregister(&provider); assert(!kms);
        assert(!display_kms_register(&scanout) && kms==&scanout);
        assert(display_kms_unregister(&provider)==-EINVAL && kms==&scanout);
        switching=true;
        assert(display_kms_unregister(&scanout)==-EBUSY && kms==&scanout);
        switching=false;
        assert(display_kms_register(&provider)==-EBUSY && kms==&scanout);
        assert(!display_kms_unregister(&scanout) && !kms);
        free(kms_pixels);free(aperture);free(window);free(firmware_window);
        puts("PASS KMS worker allocation: registration refuses failure, retry starts service; one scanout owner with the v3.3 render console and the KMS scanout hand-over");return 0;
    }
    assert(!display_kms_register(&provider));
    uint32_t callback=(uint32_t)(uintptr_t)provider_query;
    assert(display_kms_references(callback,callback+1)>=1);
    if (argc>1 && !strcmp(argv[1],"worker")) {
        assert(watchdog && workers_created==1 && workers_started==1);
        assert(!display_kms_register(&provider) && workers_created==1 && workers_started==1);
    }
    display_watchdog_poll(); assert(provider_polls==1);
    struct ciuki_display_info info={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(info)};
    assert(!display_query(&info) && info.mode_count==2 && info.modes[0].id==0x8000);
    struct ciuki_display_refresh refresh={.version=CIUKI_MONITOR_VERSION,.size=sizeof(refresh),.mode_id=0x8001};
    assert(!display_refresh_query(&refresh) && refresh.width==1280 && refresh.current_millihz==60000);
    unsigned stops=accel_stops, bios=switches;
    assert(!display_set(&desktop,0x8000) && device.mode_id==0x8000 && device.width==800 && device.mapped==kms_pixels);
    assert(accel_stops==stops && switches==bios && !kms_blocked && !changing);
    if (argc>1 && !strcmp(argv[1],"worker")) {
        g_boot.flags|=CBI_F_HW_CHECK;check_boot=true;
        assert(!display_check_begin(0x8001) && check_display && watchdog);
        g_ticks=check_deadline;display_watchdog_poll();
        assert(!check_display && check_result==-ETIMEDOUT && device.mode_id==0x8000);
        display_kms_unregister(&provider);
        free(kms_pixels);free(aperture);free(window);free(firmware_window);
        puts("PASS KMS worker: activation is idempotent, idle service and mode-check timeout restoration");return 0;
    }
    if (argc>1 && !strcmp(argv[1],"handback")) {
        assert(!display_handback_admit());
        assert(!display_kms_unregister(&provider) && !kms);
        struct display_handback result;
        display_handback_run(&result);
        assert(!result.result && result.state==CIUKI_DISPLAY_RECOVERY_NORMAL && result.mode==provider.firmware_mode);
        assert(switches==bios+1 && called[bios]==provider.firmware_mode);
        display_handback_end();
        free(kms_pixels);free(aperture);free(window);free(firmware_window);
        puts("PASS KMS hand-back: snapshot firmware ID before provider unregister, normal VBE recovery");return 0;
    }
    gen_t gen=device.generation;
    provider_error=-ENOMEM;
    assert(display_set(&desktop,0x8001)==-ENOMEM && device.generation==gen && device.mapped==kms_pixels);
    provider_error=0; provider_master=true;
    assert(display_set(&desktop,0x8001)==-EBUSY && device.generation==gen);
    provider_master=false;
    /* Hotplug/lastclose use the same publication without restarting 2D. */
    assert(!provider_set(0x8001,60000) && device.generation!=gen && accel_stops==stops);
    assert(!fbdev_kms_begin()); fbdev_kms_end(false,false);
    assert(!fbdev_console_begin() && kms_blocked);
    assert(!fbdev_kms_begin()); fbdev_kms_end(true,false);
    assert(fbdev_console_begin()); fbdev_console_end();
    assert(!monitor_power_run(1) && monitor_asleep);
    assert(!monitor_power_run(-1) && !monitor_asleep && switches==bios);
    assert(!display_power_suspend() && power_kms && kms_firmware && !fbdev_console_begin());
    assert(!display_power_resume() && !power_kms && !kms_blocked && device.mode_id==0x8001);
    dos_physical_fixture();
    assert(!display_fullscreen_begin(0x101) && kms_fullscreen && fullscreen_lfb.physical==provider.firmware_base &&
        fullscreen_lfb.physical!=previous.phys);
    assert(!display_fullscreen_end() && !kms_blocked && device.mode_id==0x8001);
    awaiting_frame=false;
    provider_master=true;
    assert(display_fullscreen_begin(0x13)==-EBUSY && !suspended && !kms_firmware);
    provider_master=false;
    assert(!display_fullscreen_begin(0x13) && kms_fullscreen && kms_firmware && !fbdev_console_begin());
    assert(!display_fullscreen_end() && !kms_fullscreen && !kms_blocked && device.mode_id==0x8001);
    awaiting_frame=false;
    fs_begin_failure=true;
    assert(display_fullscreen_begin(0x13)==DISPLAY_FULLSCREEN_WINDOWED && !kms_fullscreen && !kms_blocked);
    fs_begin_failure=false; awaiting_frame=false;
    assert(!display_fullscreen_begin(0x13)); provider_return_failure=true;
    assert(display_fullscreen_end()==-EIO && kms_blocked && switches==bios && !fbdev_console_begin());
    assert(provider_begins==5 && provider_ends==5 && provider_sets==2 && accel_stops==stops);
    display_kms_unregister(&provider);
    free(kms_pixels); free(aperture); free(window); free(firmware_window);
    puts("PASS KMS core: provider IDs/refresh, growth publication, allocation/master refusal, hotplug/lastclose exclusion, DDX console blocking, DPMS, DOS claim return/abort, failed resume containment without VBE takeover");
    return 0;
}
