/* Common fbdev/registry failure matrix; hardware and loader seams only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "isofallback_kmod_fixture.inc"

static unsigned runtime_begins, runtime_clears;
static int runtime_error;
static bool runtime_lock_refused;
static int runtime_stop_error;
static struct accel_ops fault_ops;
static int fault_stop(void *ctx) { (void)fake_stop(ctx); return runtime_stop_error; }
static const struct accel_ops *fault_start(const struct fb_device *d,struct vfs *v)
{
    const struct accel_ops *ops=fake_start(d,v);
    if (!ops) return NULL;
    fault_ops=*ops; fault_ops.stop=fault_stop;
    return &fault_ops;
}
bool kmutex_lock_until(struct kmutex *m,uint64_t deadline)
{
    CHECK(deadline>=g_ticks);
    if (runtime_lock_refused) return false;
    kmutex_lock(m); return true;
}
int display_attempt_runtime(struct vfs *v, const char *id, const struct pci_func *p, bool clear)
{
    (void)v;
    CHECK(!locks && !strcmp(id,"cirrus") && p->vendor==gpu.vendor && p->device==gpu.device);
    if (clear) runtime_clears++;
    else {
        /* Module probe is read-only. No activation before durable BEGIN. */
        if (!runtime_begins) CHECK(!starts);
        runtime_begins++;
    }
    return runtime_error;
}
static void fresh(void)
{
    kb_setup(1);
    memset(&runtime_marker,0,sizeof(runtime_marker));
    runtime_begins=runtime_clears=0; runtime_error=0;
    runtime_restart=false; accel_vfs=NULL;
    runtime_lock_refused=false;
    runtime_stop_error=0;
    change_window=(uint8_t *)pixels; change_capacity=sizeof(pixels);
    windowed_fixture=true; /* registry seam admits quiesce; device is linear */
    quarantine_block=false; unbind_blocked=false;
}
static void draw(void)
{
    const struct fb_rect r={0,0,4,4};
    CHECK(!fbdev_fill(&r,0x123456));
    CHECK(pixels[0]==0x56 && pixels[1]==0x34 && pixels[2]==0x12);
}
static void return_to_desktop(void)
{
    /* Production stop/revoke, then a modelled firmware mode commit. The
     * firmware/MMIO seams are tested separately by display_test.c. */
    CHECK(!fbdev_change_begin() && changing && !device.present);
    changing=false; device.present=true; device.mapped=pixels;
    device.generation=42;
    reservation.state=RS_ACTIVE; reservation.generation=42;
    run_worker();
    draw();
}
static int quarantine_after_block(void)
{
    fresh(); fbdev_accel_schedule(NULL); run_worker();
    /* Production partial-dirty recovery blocks first, then quarantines and
     * successfully stops. That earlier block must not hide the failure. */
    struct display_batch b={0};
    b.reply.flags=CIUKI_FENCE_PARTIAL_DIRTY;
    kmutex_lock(&presenter);
    CHECK(batch_recovery(&b));
    presenter_unlock();
    CHECK(quarantined && accel_blocked && !acceleration && stops==1);
    CHECK(runtime_marker.failed && runtime_marker.owned && !runtime_clears);
    accel_vfs=(struct vfs *)(uintptr_t)1;
    fbdev_attempts_settle(true,100);
    CHECK(runtime_marker.failed && runtime_marker.owned && !runtime_clears && stops==1);
    draw(); return_to_desktop();
    CHECK(runtime_marker.owned && !runtime_clears);
    puts("PASS blocked batch quarantine: successful stop, shutdown and mode return preserve failure marker");
    return failures ? 1 : 0;
}
static const struct accel_ops *marked_start(const struct fb_device *d,struct vfs *v)
{
    CHECK(runtime_begins==1 && runtime_marker.owned && !runtime_marker.stopped && !runtime_clears);
    return fault_start(d,v);
}
static int hardware_check_runtime_marker(void)
{
    for (unsigned kind=0;kind<4;kind++) {
        fresh(); g_boot.flags=CBI_F_HW_CHECK;
        module_driver.start=marked_start;
        if (kind==1) refuse=-EIO;
        if (kind==2) runtime_stop_error=-EIO;
        if (kind==3) runtime_error=-EIO;
        uint32_t tested=0;
        int e=fbdev_accel_diagnostic(NULL,100,NULL,NULL,&tested);
        CHECK(e==(kind ? -EIO : 0));
        if (kind==3) {
            CHECK(runtime_begins==1 && !starts && !acceleration && accel_blocked && clears==1);
        } else {
            CHECK(starts==1 && runtime_begins==1 && stops==1);
            if (!kind) CHECK(tested && !runtime_marker.owned && runtime_clears==1 && !acceleration);
            else CHECK(runtime_marker.failed && runtime_marker.owned && !runtime_clears);
        }
    }
    puts("PASS hardware check: runtime BEGIN before start, healthy stop CLEAR, validation/stop faults retained, failed BEGIN refuses hardware");
    return failures ? 1 : 0;
}
int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"quarantine")) return quarantine_after_block();
    if (argc==2 && !strcmp(argv[1],"diagnostic")) return hardware_check_runtime_marker();
    fresh(); manifest_absent=true; table_built=false;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(!binds && !starts && !runtime_begins);
    CHECK(!strcmp(display_driver_mode_owner(&device),DISPLAY_DRIVER_GENERIC_ID));
    draw(); return_to_desktop();
    puts("PASS missing adapter module: VESA owner, software pixels, full-screen return");

    for (unsigned kind=0; kind<3; kind++) {
        fresh();
        if (!kind) { bind_error=-ENOENT; bind_reason=KMOD_R_FILE_OPEN; }
        if (kind==1) module_probe_refuse=true;
        if (kind==2) module_eligible_refuse=true;
        fbdev_accel_schedule(NULL); run_worker();
        CHECK(!starts && !acceleration && !runtime_begins && !keyed_open);
        CHECK(!strcmp(display_driver_mode_owner(&device),DISPLAY_DRIVER_GENERIC_ID));
        draw(); return_to_desktop();
    }
    puts("PASS missing file/refused probe/refused eligibility: software desktop and mode return");

    fresh(); runtime_error=-EIO;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(runtime_begins==1 && !starts && !acceleration && accel_blocked);
    draw();
    puts("PASS runtime marker storage failure: activation never touches hardware");

    fresh(); fbdev_accel_schedule(NULL); run_worker();
    CHECK(starts==1 && runtime_begins==1 && runtime_marker.owned && !runtime_clears);
    draw(); return_to_desktop();
    CHECK(runtime_clears==1 && !runtime_marker.owned);
    puts("PASS healthy acceleration: runtime BEGIN before start, retired after stopped mode return");

    fresh(); fbdev_accel_schedule(NULL); run_worker();
    accel_vfs=(struct vfs *)(uintptr_t)1; /* storage operations use the fake above */
    fbdev_attempts_settle(true,100);
    CHECK(stops==1 && !acceleration && runtime_clears==1 && runtime_restart);
    fbdev_attempts_settle(false,100);
    accel_vfs=NULL; /* the existing activation fixture's VFS seam */
    run_worker();
    CHECK(starts==2 && acceleration && runtime_begins==2 && !runtime_restart);
    puts("PASS shutdown: stop before marker CLEAR and storage teardown; refused shutdown rearms before activation");

    fresh(); fbdev_accel_schedule(NULL); run_worker();
    accel_vfs=(struct vfs *)(uintptr_t)1; runtime_lock_refused=true;
    fbdev_attempts_settle(true,0);
    CHECK(!stops && !runtime_clears && runtime_marker.owned && acceleration && !locks);
    puts("PASS stuck presenter at shutdown: bounded admission, marker retained without hardware access");

    /* Each failure preserves the marker even if software access is safe;
     * unsafe DMA additionally blocks both CPU access and firmware revoke. */
    for (unsigned kind=0; kind<5; kind++) {
        fresh();
        if (kind==0 || kind==4) start_fail=true;
        if (kind==4) unsafe=stop_fail=true;
        if (kind==2 || kind==3) {
            runtime_stop_error=kind==2 ? -ETIMEDOUT : -EIO;
            module_driver.start=fault_start;
        }
        fbdev_accel_schedule(NULL); run_worker();
        CHECK(runtime_marker.owned && !runtime_clears);
        if (kind && kind!=4) {
            quarantined=true;
            unsafe=kind>=2; stop_fail=kind>=2;
            kmutex_lock(&presenter); presenter_unlock();
        }
        CHECK(runtime_marker.failed);
        if (kind<2) { draw(); return_to_desktop(); }
        else {
            uint8_t saved[sizeof(pixels)]; memcpy(saved,pixels,sizeof(saved));
            const struct fb_rect r={0,0,4,4};
            CHECK(fbdev_fill(&r,0xabcdef)<0 && !memcmp(saved,pixels,sizeof(saved)));
            CHECK(!fbdev_console_begin());
            CHECK(fbdev_change_begin()==(kind==2 ? -ETIMEDOUT : -EIO) && !changing && device.present);
            CHECK(acceleration && !acceleration->cpu_ready(acceleration->ctx) && !runtime_clears);
        }
        CHECK(!runtime_clears && runtime_marker.owned);
    }
    puts("PASS owned start failure/runtime quarantine/timeout/DMA containment: marker retained, unsafe pixels and firmware refused");

    fresh(); g_boot.flags=CBI_F_SAFE_MODE;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(!binds && !starts && !runtime_begins);
    draw(); return_to_desktop();
    puts("PASS Safe mode: no module activation, basic desktop pixels and mode return");
    printf("isofallback common display: %u failures\n",failures);
    return failures ? 1 : 0;
}
