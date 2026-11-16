/* Production Savage reset, marker/activation and fbdev, existing engine bus.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "savage_fullscreen_fixture.inc"
static unsigned owner_calls;
int savage3d_owner_stop(struct savage2d *s)
{ CHECK(s==&engine); owner_calls++; return s->cpu_safe && !s->event_pending ? 0 : -EIO; }
static void start(void)
{
    boot_fixture_accel(false);
    display_resets=0; display_reset_rearm=false; recoveries=0; recover_pending=false;
    quarantine_block=false; render3d_preparing=false; batch_owner=NULL;
    m.async_parser=m.exact_clock=true; m.status_value=0x07e00000;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(engine.active && engine.cpu_safe && !engine.event_pending);
    owner_calls=0;
}
static void hang(void)
{
    engine.cpu_safe=false; engine.event_pending=true; engine.submitted=true;
    m.stuck=true;
    savage2d_quarantine("reset-model-hang");
    CHECK(engine.quarantined && !engine.cpu_safe && port_claim<0 && reg_claim>=0);
    CHECK(binding_resources[2].state==RS_QUARANTINED);
}
static void reinit(void)
{
    /* Firmware mode programming occurs only after this strict idle and
     * all driver leases are released. The BIOS itself is a boundary here. */
    CHECK(engine.cpu_safe && !engine.event_pending && port_claim<0 && reg_claim<0);
    CHECK(binding_resources[1].state==RS_RELEASED && binding_resources[2].state==RS_RELEASED);
    m.reg[BCI_CONTROL/4]=0; m.cr[0x67]=0; m.cr[0x31]=0x05;
    acceleration=NULL; changing=true;
    fbdev_change_end();
    CHECK(!engine.quarantined && !display_reset_rearm && accel_queued);
    marker_commits=0;
    run_accel_init();
    CHECK(engine.active && !engine.quarantined && engine.cpu_safe && !engine.event_pending);
    CHECK(log_matches("bci_test result=ok")==2 && owner_calls==1);
}
int main(void)
{
    start(); hang();
    gen_t old=reg_generation;
    unsigned packets=m.packets; uint64_t began=m.us;
    m.clear_on_reset=true;
    CHECK(!savage2d_display_reset(&device));
    CHECK(engine.cpu_safe && display_reset_rearm && m.packets==packets && reg_generation!=old);
    CHECK(m.us-began>=40000 && m.us-began<=60000);
    CHECK(!(m.reg[BCI_CONTROL/4]&15u) && !m.reg[0x48c0c/4] && !(m.cr[0x67]&14u));
    reinit(); finish();
    puts("PASS Savage hung writer: fresh reset lease, both engine pulses, strict idle, VBE boundary, production 2D marker/self-test");

    start(); hang(); m.clear_on_reset=false;
    began=m.us;
    CHECK(savage2d_display_reset(&device)==-ETIMEDOUT && !engine.cpu_safe && !display_reset_rearm);
    CHECK(m.us-began<=61000 && !owner_calls);
    unsigned reads=m.status_reads;
    CHECK(savage2d_fallback_ops()==&engine.ops && !engine.ops.cpu_ready(&engine));
    CHECK(m.status_reads==reads); /* guard cannot touch a revoked alias */
    unsigned port_reads=m.port_reads;
    CHECK(engine.ops.stop(&engine)==-EIO && m.status_reads==reads && m.port_reads==port_reads);
    CHECK(binding_resources[1].state==RS_RELEASED && binding_resources[2].state==RS_RELEASED);
    CHECK(savage2d_display_reset(&device)==-ETIMEDOUT && display_resets==2);
    reads=m.port_reads;
    CHECK(savage2d_display_reset(&device)==-EAGAIN && m.port_reads==reads);
    finish();
    puts("PASS Savage failed reset: finite polls/budget, unsafe cached guard, no new pixels/firmware authority");

    start(); m.reset_fault=1; /* pulse does not assert, engine already idle */
    CHECK(savage2d_display_reset(&device)==-EIO && engine.cpu_safe && !display_reset_rearm);
    CHECK(!savage2d_fallback_ops());
    finish();
    puts("PASS Savage reset readback failure: independently proven idle permits safe text fallback, no 2D rearm");

    start(); CHECK(!acceleration->stop(acceleration->ctx));
    m.seq[0x26]=0x4f; /* firmware may leave the secondary pipe selected */
    CHECK(!savage2d_display_reset(&device) && engine.cpu_safe && m.seq[0x26]==0x4f);
    CHECK(display_reset_rearm && !(m.cr[0x40]&1u));
    finish();
    start(); hang();m.frozen=true;
    unsigned polls=m.status_reads;
    CHECK(savage2d_display_reset(&device)==-ETIMEDOUT && !engine.cpu_safe);
    CHECK(m.status_reads-polls<=INITIAL_POLLS+1);
    finish();
    start();m.status_value=0x07c00000; /* GE idle alone is insufficient */
    CHECK(savage2d_display_reset(&device)==-ETIMEDOUT && !engine.cpu_safe);
    finish();
    start();m.dead=true;
    CHECK(savage2d_display_reset(&device)<0 && !engine.cpu_safe && !display_reset_rearm);
    finish();
    puts("PASS stopped engine/pipe restore, frozen clock, partial idle and dead MMIO containment");

    start(); binding_port_conflict=true;
    CHECK(!acceleration->stop(acceleration->ctx));
    CHECK(savage2d_display_reset(&device)==-EBUSY);
    finish();
    start(); binding_resources[2].generation++;
    unsigned writes=m.port_writes;
    CHECK(savage2d_display_reset(&device)==-EIO && m.port_writes==writes);
    finish();
    printf("Savage display reset: %u failures\n",failures);
    return failures ? 1 : 0;
}
