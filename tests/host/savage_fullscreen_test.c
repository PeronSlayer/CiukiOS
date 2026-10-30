/* fx-war2fs: real Savage stop, completion bus and resource lifecycle. Only
 * the shared 3D owner's admission boundary is modeled here; its production
 * close/release behavior is covered by savage3d_owner_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "savage_fullscreen_fixture.inc"
static unsigned owner_calls;
static int owner_error;
int savage3d_owner_stop(struct savage2d *s)
{
    CHECK(s==&engine);
    owner_calls++;
    if (owner_error) return owner_error;
    /* fx-accellost: the production owner accepts a quarantined engine once
     * its idle is proven (savage3d_owner_test.c variant 23). */
    return !s->cpu_safe || s->event_pending ? -EIO : 0;
}
static void start(void)
{
    boot_fixture_accel(false);
    m.async_parser=m.exact_clock=true; m.status_value=0x07e00000;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.cpu_safe && !engine.event_pending);
    CHECK(port_claim>=0 && reg_claim>=0);
    owner_calls=0; owner_error=0; accel_count=0;
}
int main(void)
{
    /* A previous fullscreen return reactivates this same production owner.
     * Repeat the entry stop, including after a desktop draw, in each cycle. */
    for (unsigned cycle=0;cycle<3;cycle++) {
        start();
        struct fb_rect r={16,16,1,1};
        CHECK(!fbdev_fill(&r,0x123456));
        /* Completion is visible on the bus, but has not been observed by
         * the cached shared-owner proof. The old ordering refuses here. */
        engine.cpu_safe=false; engine.event_pending=true;
        CHECK(savage3d_owner_stop(&engine)==-EIO);
        owner_calls=0; m.busy=3;
        unsigned reads=m.status_reads;
        CHECK(!acceleration->stop(acceleration->ctx));
        CHECK(owner_calls==1 && m.status_reads>reads && engine.cpu_safe && !engine.event_pending);
        CHECK(!engine.active && !engine.mmio_saved && port_claim<0 && reg_claim<0);
        CHECK(binding_resources[1].state==RS_RELEASED && binding_resources[2].state==RS_RELEASED);
        CHECK(!log_matches("stop_step="));
        acceleration=NULL; finish();
    }
    /* A stale parser tag is never enough, even with all idle bits set.
     * fx-accellost: the bounded CR66 reset (X.Org SavagePreInit) retires it
     * and one fresh idle observation proves the stop; no mode set is
     * blocked by it any more (T23 74f361b1). */
    start(); engine.cpu_safe=false; engine.event_pending=true; m.event_wrong=true;
    uint64_t began=m.us;
    CHECK(!acceleration->stop(acceleration->ctx) && owner_calls==1 && engine.cpu_safe && engine.quarantined);
    CHECK(m.us-began<=3u*WAIT_US+100u && log_matches("stop_reset error=0")==1 && !log_matches("stop_step="));
    CHECK(binding_resources[1].state==RS_RELEASED && binding_resources[2].state==RS_RELEASED);
    finish();
    /* A stuck engine the reset clears: proven and released as well. */
    start(); m.stuck=true; m.clear_on_reset=true; engine.cpu_safe=false; /* work outstanding */
    CHECK(!acceleration->stop(acceleration->ctx) && engine.cpu_safe && log_matches("stop_reset error=0")==1);
    finish();
    /* A wedged engine the reset does not clear stays a recorded refusal. */
    start(); m.stuck=true; engine.cpu_safe=false; engine.event_pending=true;
    began=m.us;
    CHECK(acceleration->stop(acceleration->ctx)==-EIO && !owner_calls && !engine.cpu_safe && engine.quarantined);
    CHECK(m.us-began<=3u*WAIT_US+100u && log_matches("stop_reset error=-5")==1);
    CHECK(log_matches("stop_step=engine-idle error=-5")==1);
    CHECK(binding_resources[2].state==RS_QUARANTINED && !binding_successor[2]);
    finish();
    /* A consumer refusal is still a refusal, with its original errno and
     * no register restoration or lease release after the owner rejected it. */
    start(); owner_error=-EBUSY;
    unsigned writes=m.engine_writes;
    CHECK(acceleration->stop(acceleration->ctx)==-EBUSY && owner_calls==1);
    CHECK(m.engine_writes==writes && engine.active && engine.cpu_safe);
    CHECK(binding_resources[1].state==RS_ACTIVE && binding_resources[2].state==RS_ACTIVE);
    CHECK(log_matches("stop_step=render3d-owner error=-16")==1);
    owner_error=0; CHECK(!acceleration->stop(acceleration->ctx)); finish();
    /* Actual BCI disable readback failure: retain its named hardware cause. */
    start(); m.bci_locked=true;
    CHECK(acceleration->stop(acceleration->ctx)==-EIO && owner_calls==1 && engine.quarantined);
    CHECK(log_matches("stop_step=engine-restore error=-5 reason=bci_disable_failed")==1);
    CHECK(engine.cpu_safe && binding_available(1) && binding_available(2));
    finish();
    for (unsigned handle=1;handle<=2;handle++) {
        start(); binding_fail_release=handle;
        CHECK(acceleration->stop(acceleration->ctx)==-EIO && engine.quarantined);
        CHECK(log_matches(handle==1 ? "stop_step=port-release" : "stop_step=register-release")==1);
        CHECK(binding_successor[handle] && binding_resources[handle].state==RS_QUARANTINED);
        finish();
    }
    printf("Savage fullscreen stop: repeated entry, idle/event-before-owner, stale tag and stuck engine reset, wedged-engine and consumer/BCI/lease refusal reasons %s\n",
        failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
