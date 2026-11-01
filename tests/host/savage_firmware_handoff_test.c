/* fx-q3vbe: production fbdev + Savage 2D driver + register model, replaying
 * T23 712f000a. Quake III's lease returned the desktop's 1024x768x32 mode;
 * the video BIOS's 4F02 spun at C000:01BF for its whole 2 s budget right
 * after an activation in 640x480x32. The ROM is not available: the BIOS
 * below is a model of the hypothesis under test, not its code. It polls, one
 * millisecond per read, for the engine idle and empty with the BCI off and
 * the registers it left (BCI status controls, VGA keys, SR08/SR26, CR31/
 * CR50, VGA enable and address select). An active engine keeps it spinning;
 * the production stop (fbdev_change_begin's accelerator half) satisfies it,
 * also after an fx-accellost recovery re-ran the activation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "savage_fullscreen_fixture.inc"
int savage3d_owner_stop(struct savage2d *s)
{
    CHECK(s==&engine);
    return !s->cpu_safe || s->event_pending ? -EIO : 0;
}
static struct model fw; /* the chip as the video BIOS left it */
static void firmware_state(void)
{
    m.vga_enable=0x01; m.misc=0x2f; m.cr[0x38]=0x00; m.cr[0x39]=0x5a; m.cr[0x31]=0x05;
    m.cr[0x50]=0x30; m.cr[0x40]=0x00; m.seq[0x08]=0x00; m.seq[0x26]=0x4f;
    m.reg[0x48c10/4]=0x0f000f00u; m.reg[0x48c0c/4]=0x00010000u;
    m.reg[0x8168/4]=0; m.reg[0x816c/4]=0x10200001u;
    fw=m;
}
static int bios_4f02(unsigned budget_ms, unsigned *spent)
{
    for (unsigned ms=0;ms<budget_ms;ms++) {
        uint32_t status=m.status_value ? m.status_value : 0x00e00000u;
        bool idle=!m.busy && !m.stuck && !m.deferred_count && (status&0x00e1ffffu)==0x00e00000u;
        bool handed=!(m.reg[BCI_CONTROL/4]&0x0fu) && m.reg[0x48c10/4]==fw.reg[0x48c10/4] &&
            m.reg[0x48c0c/4]==fw.reg[0x48c0c/4] && m.cr[0x38]==fw.cr[0x38] && m.cr[0x39]==fw.cr[0x39] &&
            m.seq[0x08]==fw.seq[0x08] && m.seq[0x26]==fw.seq[0x26] && m.cr[0x31]==fw.cr[0x31] &&
            m.cr[0x50]==fw.cr[0x50] && m.vga_enable==fw.vga_enable && m.misc==fw.misc &&
            (m.cr[0x40]&1u)==(fw.cr[0x40]&1u) && !(m.cr[0x45]&1u);
        if (idle && handed) { *spent=ms; return 0; }
        m.us+=1000;
    }
    *spent=budget_ms; return -ETIMEDOUT;
}
static void start(void)
{
    boot_fixture_accel(false);
    recoveries=0; recover_pending=false; quarantine_block=false;
    m.async_parser=m.exact_clock=true; m.status_value=0x07e00000;
    firmware_state();
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.cpu_safe && !engine.event_pending);
    CHECK((m.reg[BCI_CONTROL/4]&0x0fu)==8u && m.seq[0x26]==0x40 && m.cr[0x38]==0x48);
}
static void software_frame(void)
{
    struct fb_rect r={16,16,4,4};
    CHECK(!fbdev_fill(&r,0x123456));
}
static void handed_back(const char *what)
{
    unsigned spent=0;
    CHECK(!acceleration->stop(acceleration->ctx));
    acceleration=NULL; changing=true; /* fbdev_change_begin's accelerator half */
    CHECK(fbdev_firmware_ready());
    CHECK(!bios_4f02(2000,&spent) && spent==0);
    CHECK(m.reg[0x8168/4]==fw.reg[0x8168/4] && (m.reg[0x816c/4]&GBD_READ_MASK)==(fw.reg[0x816c/4]&GBD_READ_MASK));
    CHECK(port_claim<0 && reg_claim<0 && binding_resources[1].state==RS_RELEASED);
    /* The BIOS kept display memory (D15): the transaction blacks the mode,
     * visible bytes only (finish() checks the pitch padding). */
    uint32_t row=device.width*(device.bpp/8);
    for (uint32_t y=0;y<device.height;y++) memset(device.mapped+y*device.pitch,0x5a,row);
    fbdev_change_clear();
    for (uint32_t y=0;y<device.height;y++) for (uint32_t x=0;x<row;x++) CHECK(!device.mapped[y*device.pitch+x]);
    changing=false;
    printf("fx-q3vbe %s: modelled 4F02 completed after the stop (%u ms) PASS\n",what,spent);
}
int main(void)
{
    /* 1. The trial order without a stop: the activation's programming keeps
     * the modelled BIOS spinning for the whole 2 s budget (C000:01BF). */
    start();
    unsigned spent=0; uint64_t began=m.us;
    CHECK(!fbdev_firmware_ready()); /* biosvm refuses here (video_refused) */
    CHECK(bios_4f02(2000,&spent)==-ETIMEDOUT && spent==2000 && m.us-began==2000000u);
    /* 2. The production stop hands everything back; the call completes. */
    software_frame();
    handed_back("stop after a desktop draw");
    finish();
    /* 3. Mode change, then a new activation reads firmware's values again. */
    start();
    software_frame();
    engine.cpu_safe=false; m.busy=3; /* work outstanding: the stop proves idle before handing back */
    unsigned reads=m.status_reads;
    handed_back("stop with queued work");
    CHECK(m.status_reads>reads && !m.busy);
    finish();
    /* 4. fx-accellost recovery: a 3D fault quarantines a proven-idle engine;
     * the re-run activation reads its own SR26/keys/thresholds, so the
     * carried firmware values must still be what the stop restores. */
    start();
    savage2d_render3d_fault(&engine,true);
    CHECK(engine.quarantined && !fbdev_accel_recover("refused_stop"));
    CHECK(accel_marker_request==ACCEL_MARKER_BEGIN && accel_queued);
    marker_commits=0;
    marker_thread_step(); marker_thread_step(); marker_thread_step();
    CHECK(acceleration==&engine.ops && engine.active && !engine.quarantined);
    CHECK(engine.saved_sr26==fw.seq[0x26] && engine.saved39==fw.cr[0x39] && engine.saved_c10==fw.reg[0x48c10/4]);
    handed_back("stop after an fx-accellost recovery");
    finish();
    /* 5. A quarantined engine whose leases were released is never written:
     * its stop only re-observes idle (fx-accellost), so a BIOS that needs the
     * handback keeps waiting. Recorded as the remaining gap. */
    start();
    engine.reason="idle_timeout"; (void)fault(&engine);
    unsigned writes=m.port_writes;
    CHECK(!acceleration->stop(acceleration->ctx) && m.port_writes==writes);
    acceleration=NULL;
    CHECK(bios_4f02(10,&spent)==-ETIMEDOUT);
    finish();
    printf("fx-q3vbe Savage firmware handoff: active engine spins the modelled BIOS, every stop hands back BCI/status/keys/pipe, recovery carry, quarantined gap %s\n",
        failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
