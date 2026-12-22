/* Actual common display/fbdev lifecycle with only device/firmware boundaries
 * modeled. The separate canonical VIA composition supplies actual VT/BOs.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "boot_buffers_fixture.h"
#define main display_regression_main
#include "display_test.c"
#undef main

static unsigned session_leaves,session_returns;
static int session_leave_error,session_return_error;
static bool dos_owner;
/* fx-chromerec Part 8: the owner takes its VGA ports back before its EnterVT
 * refuses (unichrome's session_access precedes render_session and EnterVT)
 * and gives them up again only in its park. Part 9 (review r6 finding 3):
 * session_unwinds_vga, the owner honours the parked-again contract and its
 * failing return gives them back; without it the owner violates it. */
static bool session_takes_vga,session_unwinds_vga;
bool dosvm_fullscreen_owner_active(void) { return dos_owner; }
static int retained_stop(void *ctx)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner);
    accel_stops++;accel_ports_owned=false;return 0;
}
static int retained_accel(void *ctx,const struct fb_device *next)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner && !drawing);
    assert(!fbdev_console_begin() && !drawing); /* no new writer during a yielding park */
    if (!next) {
        session_leaves++;
        if (session_leave_error && session_leave_error!=-EINPROGRESS) return session_leave_error;
        if (session_takes_vga) vga_ports_held=false;
        assert(accel_ports_owned);accel_ports_owned=false;
        if (session_leave_error) return session_leave_error;
    } else {
        session_returns++;
        assert(next==fbdev_get() && next->present && next->mapped &&
               registry_valid(next->handle,next->generation) && !accel_ports_owned);
        assert(!fbdev_firmware_ready());
        if (session_takes_vga) vga_ports_held=true;
        if (session_return_error) {
            if (session_unwinds_vga) vga_ports_held=false;
            return session_return_error;
        }
        accel_ports_owned=true;
    }
    return 0;
}
static const struct accel_ops session_ops={.ctx=&accel_ports_owned,.stop=retained_stop,
    .capabilities=test_accel_caps,.sync=test_accel_sync,.cpu_ready=test_accel_ready,.session=retained_accel};
static void session_fixture(void)
{
    assert(!fbdev_session_retained());
    fixture();dos_physical_fixture();
    contained_acceleration=NULL;accel_blocked=quarantine_block=false;dos_owner=false;
    acceleration=&session_ops;accel_ports_owned=true;
    session_leaves=session_returns=0;session_leave_error=session_return_error=0;
    session_takes_vga=session_unwinds_vga=false;
}
static void watchdog_return(void)
{
    session_fixture();assert(!display_fullscreen_begin(0x13));
    unsigned entering=session_returns;
    for(unsigned i=0;i<8;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && fbdev_session_retained() && session_returns==entering);
    assert(!display_fullscreen_end());
    session_fixture();assert(!display_fullscreen_begin(0x13));
    session_return_error=-ENOMEM;
    assert(display_fullscreen_end()==-ENOMEM);
    dos_owner=true;
    unsigned before=session_returns;
    for(unsigned i=0;i<5;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && session_returns==before); /* still the VM's display */
    dos_owner=false;session_return_error=0;
    g_ticks+=5000;display_watchdog_poll();
    assert(!fullscreen_display && !changing && !suspended && acceleration==&session_ops);
    assert(!fbdev_session_retained() && fbdev_get()->present);

    for(unsigned firmware=0;firmware<2;firmware++) {
        session_fixture();assert(!display_fullscreen_begin(0x13));
        session_return_error=-EIO;fs_end_failure=firmware!=0;
        assert(display_fullscreen_end()==-EIO);
        for(unsigned i=0;i<6 && fullscreen_display;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(!fullscreen_display && !changing && !suspended && !fbdev_session_retained());
        assert(fbdev_get()->present && !acceleration && accel_stops==1);
        assert(fbdev_console_begin());fbdev_console_end();
    }
    puts("r1 finding 1: production watchdog respects DOS ownership, retries retained return and abandons permanent native/firmware failures to a drawable desktop PASS");
}
static void partial_park(void)
{
    session_fixture();gen_t old=device.generation;
    session_leave_error=-EINPROGRESS;
    assert(display_fullscreen_begin(0x13)!=0);
    assert(!changing && !fullscreen_display && !suspended && !fbdev_session_retained());
    assert(acceleration==&session_ops && accel_ports_owned && session_returns==1 && device.generation==old && !switches);
    puts("r1 finding 2: partial LeaveVT is recorded, front withdrawn, EnterVT rolls back the unchanged generation without firmware PASS");
}
static void quiesce_before_park(void)
{
    session_fixture();drawing=CONSOLE_BUSY;
    assert(display_fullscreen_begin(0x13)==-EBUSY);
    assert(!session_leaves && !session_returns && !fbdev_session_retained() && acceleration==&session_ops);
    assert(device.present && device.mapped && !changing && !suspended && !fullscreen_display);
    drawing=0;
    assert(!display_fullscreen_begin(0x13) && !display_fullscreen_end());
    puts("r1 finding 4: busy console refuses before park; the front and presentation remain live and retry succeeds PASS");
}
static int refused_stop(void *ctx)
{ assert(ctx==&accel_ports_owned);accel_stops++;return -EIO; }
/* The desktop's F5 (apps/desktop/input.c) as the kernel receives it. */
static int f5_retry(struct ciuki_display_recovery *out)
{
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    memcpy(user+16,&q,8);
    current=&desktop;
    struct trap_frame t={.ebx=CIUKI_DISPLAY_RECOVERY_RETRY,.ecx=16};
    int e=display_syscall(&t);
    if (!e && out) memcpy(out,user+16,sizeof(*out));
    return e;
}
static void bounded_abandon(void)
{
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;
    assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;accel_safe=false;
    unsigned records=abandon_records,logs=log_requests;
    assert(display_fullscreen_end()==-EIO);
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && fbdev_session_retained() && changing && suspended);
    assert(accel_stops==FULLSCREEN_ABANDON_ATTEMPTS && abandon_records==records+1 && log_requests>logs);
    /* fx-chromerec Part 8 (review r5 finding 2): the terminal policy shows
     * the recovery text step (record TEXT with the abandon error). */
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && recovery.error==-EIO && text_calls==1);
    unsigned returns=session_returns;
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(accel_stops==FULLSCREEN_ABANDON_ATTEMPTS && session_returns==returns && abandon_records==records+1);
    assert(text_calls==1);
    accel_safe=true;session_return_error=0;
    dos_owner=true;assert(recover_mode(device.mode_id,false)==-EBUSY && fullscreen_display);
    /* fx-chromerec Part 7 (review r4 finding 3): the production request,
     * the desktop's F5 (CIUKI_DISPLAY_RECOVERY_RETRY), while the DOS
     * session's present lease is active. The VM still owning the display
     * keeps the ordinary refusal; once it does not, F5 returns and the
     * record is NORMAL again. */
    delegated_test=true;
    assert(f5_retry(NULL)==-EBUSY && fullscreen_display && recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT);
    dos_owner=false;
    struct ciuki_display_recovery q;
    assert(!f5_retry(&q) && !fullscreen_display && !fbdev_session_retained());
    assert(q.state==CIUKI_DISPLAY_RECOVERY_NORMAL && !q.error && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    delegated_test=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("r2 finding 4: abandon refusals capped, durable quarantine policy record shown as the recovery text step (chromerec r5 finding 2), explicit retry succeeds PASS");
    puts("chromerec r4 finding 3: the desktop's F5 through display_syscall returns the held DOS session and records NORMAL PASS");
}
/* fx-chromerec Part 7 (review r4 finding 3): an F5 that fails again re-arms
 * the bounded automatic retries. Part 9 (review r6 finding 4): with the text
 * step on screen those retries only abandon, so a cause that clears without
 * another F5 ends in a contained session (one firmware switch, a new frame,
 * NORMAL), not a retained return. */
static void explicit_retry_watchdog(void)
{
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;
    assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;accel_safe=false;
    assert(display_fullscreen_end()==-EIO);
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && fullscreen_display && text_calls==1);
    delegated_test=true;
    unsigned stops=accel_stops;
    assert(f5_retry(NULL)==-EIO && fullscreen_display && accel_stops==stops+1);
    /* fx-chromerec Part 8: the refused F5 shows the text step again. */
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && fullscreen_abandon_failures==1 && text_calls==2);
    unsigned returns=session_returns,firmware_switches=switches;
    accel_safe=true;session_return_error=0;
    for(unsigned i=0;i<20 && fullscreen_display;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(!fullscreen_display && !fbdev_session_retained() && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    assert(session_returns==returns && switches==firmware_switches+1 && text_calls==2);
    assert(!acceleration && contained_acceleration==&unsafe && device.present);
    delegated_test=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("chromerec r4 finding 3 / r6 finding 4: a failed F5 re-arms the watchdog; with the text step shown its retries only abandon, and the contained session returns with one firmware switch, NORMAL PASS");
}
static int transient_stop_error;
static int transient_stop(void *ctx)
{ return transient_stop_error ? (accel_stops++,transient_stop_error) : retained_stop(ctx); }
/* r3 probe A, amended by fx-chromerec Part 9 (review r6 finding 4, probe
 * C P1): transient refusals never latch and keep the capped-backoff retries,
 * but after FULLSCREEN_ABANDON_ATTEMPTS of them the stalled session shows
 * the recovery text step (TEXT with the transient error) instead of a
 * frozen NORMAL picture. Its automatic retries only abandon: no firmware
 * switch while the cause lasts. When the stop succeeds the session is
 * contained: one switch, a new committed frame, the console drawable,
 * NORMAL. */
static void transient_abandon(void)
{
    const int errors[]={-EBUSY,-EAGAIN,-EINTR};
    for(unsigned k=0;k<ARRAY_SIZE(errors);k++) {
        session_fixture();struct accel_ops ops=session_ops;ops.stop=transient_stop;acceleration=&ops;
        assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;transient_stop_error=errors[k];
        unsigned records=abandon_records;
        assert(display_fullscreen_end()==-EIO);
        gen_t lease=device.generation;
        unsigned firmware_switches=switches;
        for(unsigned i=0;i<200 && accel_stops<FULLSCREEN_ABANDON_ATTEMPTS;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(accel_stops==FULLSCREEN_ABANDON_ATTEMPTS && text_calls==1);
        assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && recovery.error==errors[k] && recovery.current_mode==3);
        assert(text_neutral_calls==1 && strstr(text_neutral_last,"Press F5 to retry graphics"));
        assert(!device.present && device.generation==lease && switches==firmware_switches);
        unsigned returns=session_returns,stops=accel_stops;
        for(unsigned i=0;i<200;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(fullscreen_display && changing && suspended && fbdev_session_retained());
        assert(accel_stops>stops+100 && !fullscreen_abandon_failures && abandon_records==records);
        assert(switches==firmware_switches && session_returns==returns && text_calls==1);
        assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && !device.present);
        unsigned before=accel_stops;transient_stop_error=0;
        for(unsigned i=0;i<200 && fullscreen_display;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(accel_stops==before+1 && !fullscreen_display && !changing && !suspended && !fbdev_session_retained());
        assert(switches==firmware_switches+1 && session_returns==returns && device.present && device.generation!=lease);
        assert(resources[device.handle].state==RS_ACTIVE && !acceleration);
        assert(recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL && !recovery.error);
        assert(fbdev_console_begin());fbdev_console_end();
    }
    puts("r3 probe A / chromerec r6 finding 4: a stalled transient abandon shows the recovery text step after three refusals, keeps abandon-only retries beyond 200 polls with no firmware switch, and the successful stop returns a contained desktop with one switch and a new frame, NORMAL PASS");
}
/* fx-chromerec Part 9 (review r6 finding 4, probe C P2): the session
 * latched to TEXT (stop -EIO, cpu_ready false), F5 is refused and the stop
 * turns transient. Automatic retries never leave the text step: 20 polls,
 * no switch, no new text step. */
static void held_text_transient(void)
{
    session_fixture();struct accel_ops ops=session_ops;ops.stop=transient_stop;acceleration=&ops;
    assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;accel_safe=false;transient_stop_error=-EIO;
    assert(display_fullscreen_end()==-EIO);
    for(unsigned i=0;i<200;i++) {g_ticks+=5000;display_watchdog_poll();}
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && recovery.error==-EIO && text_calls==1);
    delegated_test=true;
    transient_stop_error=-EBUSY;
    unsigned firmware_switches=switches;
    assert(f5_retry(NULL)==-EBUSY && recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && text_calls==2);
    assert(switches==firmware_switches+1);
    unsigned returns=session_returns,stops=accel_stops;
    for(unsigned i=0;i<20;i++) {g_ticks+=5000;display_watchdog_poll();}
    assert(switches==firmware_switches+1 && text_calls==2 && session_returns==returns && accel_stops>stops);
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && fullscreen_display && fbdev_session_retained() && !device.present);
    transient_stop_error=0;accel_safe=true;
    for(unsigned i=0;i<20 && fullscreen_display;i++) {g_ticks+=5000;display_watchdog_poll();}
    assert(!fullscreen_display && !fbdev_session_retained() && switches==firmware_switches+2);
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL && device.present && !changing && !suspended);
    delegated_test=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("chromerec r6 finding 4: after a refused F5 and a transient stop, automatic retries keep the text step (no switch, no new text step); the successful stop returns the desktop once, NORMAL PASS");
}
static int failed_live(void *ctx) { assert(ctx==&accel_ports_owned);return -EIO; }
static void failed_recovery_cpu(void)
{
    session_fixture();struct accel_ops failed=session_ops;failed.recover_live=failed_live;acceleration=&failed;
    assert(!recover_mode(device.mode_id,false));
    assert(!acceleration && contained_acceleration==&failed && !changing && !switching && device.present);
    assert(fbdev_console_begin());fbdev_console_end();
    uint32_t rgb=0x00123456;struct fb_surface frame={&rgb,1,1,4,4};struct fb_rect rect={0,0,1,1};
    assert(!fbdev_present(&frame,&rect));
    assert(device.mapped[0]==0x56 && device.mapped[2]==0x12);
    assert(!display_fullscreen_begin(0x13) && !fbdev_session_retained());
    assert(!session_leaves && accel_stops==1 && !contained_acceleration);
    assert(!display_fullscreen_end() && device.present && !changing && !suspended);
    session_fixture();failed.stop=stop_accel;acceleration=&failed;
    adapter=&reset_driver;accel_safe=false;accel_stop_error=-EIO;suspended=true;
    assert(!recover_mode(device.mode_id,false));
    assert(hardware_reset_calls==1 && device.present && fbdev_cpu_ready() && !changing && !switching);
    suspended=false;
    puts("r1 finding 3: failed live certificate withdraws acceleration, keeps the contained lifetime, console and CPU desktop present succeed PASS");
}
/* fx-chromerec Part 8 (review r5 finding 2): a held DOS session whose
 * engine cannot be proven idle (stop -EIO, cpu_ready false). The terminal
 * abandon policy withdraws the committed frame and shows the recovery
 * ladder's VGA text console (record TEXT with the abandon error) instead of
 * a frozen picture. The retained owner, its lifetime, the change and the
 * grant suspension stay; the CPU never writes the frame. A refused F5 shows
 * the text again. The return after the text step sets the desktop mode with
 * the ordinary firmware switch: the BIOS's full-screen transaction ended
 * with the first return (biosvm.c refuses a second biosvm_video_fullscreen_end,
 * modeled by fs_end_failure), and the withdrawn lease is restored with its
 * generation, the one the retained owner was rebound to. */
static void held_text_step(void)
{
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;
    assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;accel_safe=false;
    unsigned records=abandon_records;
    assert(display_fullscreen_end()==-EIO && fbdev_session_committed() && device.present);
    gen_t lease=device.generation;
    size_t frame=(size_t)device.pitch*device.height;
    memset(device.mapped,0x5a,frame);   /* the owner's picture: never written by the CPU from here */
    uint8_t *backing=device.mapped;
    unsigned leaves=session_leaves,writes=console_writes,firmware_switches=switches;
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && recovery.error==-EIO && recovery.current_mode==3);
    assert(text_calls==1 && console_writes==writes+1 && abandon_records==records+1);
    /* fx-chromerec Part 9 (review r6 finding 2): the notice is written to the
     * text buffer and read back (the desktop still holds its grant). */
    assert(text_neutral_calls==1 && strstr(text_neutral_last,"Press F5 to retry graphics"));
    assert(fullscreen_display && fbdev_session_retained() && changing && suspended && switching==false);
    assert(fullscreen_abandon_failures==FULLSCREEN_ABANDON_ATTEMPTS && accel_stops==FULLSCREEN_ABANDON_ATTEMPTS);
    assert(!device.present && !device.mapped && !fbdev_session_committed() && device.generation==lease);
    assert(resources[device.handle].state==RS_QUIESCING && resources[device.handle].generation==lease);
    assert(session_leaves==leaves && !accel_ports_owned && acceleration==NULL && !contained_acceleration);
    assert(switches==firmware_switches && !fbdev_console_begin());
    for(size_t i=0;i<frame;i++) assert(backing[i]==0x5a);
    unsigned returns=session_returns;
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(text_calls==1 && session_returns==returns && accel_stops==FULLSCREEN_ABANDON_ATTEMPTS);
    /* The desktop's F5 while the cause stays: refused, text again. */
    fs_end_failure=true;
    delegated_test=true;
    assert(f5_retry(NULL)==-EIO && fullscreen_display && fbdev_session_retained());
    assert(switches==firmware_switches+1 && session_returns==returns+1 && device.generation==lease);
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && text_calls==2 && !device.present);
    assert(text_neutral_calls==2 && strstr(text_neutral_last,"Press F5 to retry graphics"));
    assert(fullscreen_abandon_failures==1);
    /* The bounded automatic retries it re-armed keep the text step: Part 9
     * (review r6 finding 4) they only abandon, with no firmware switch and no
     * return, until they latch again. */
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && fullscreen_abandon_failures==FULLSCREEN_ABANDON_ATTEMPTS);
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && text_calls==2 && switches==firmware_switches+1);
    assert(session_returns==returns+1 && accel_stops==2*FULLSCREEN_ABANDON_ATTEMPTS);
    for(size_t i=0;i<frame;i++) assert(backing[i]==0x5a);
    /* The cause clears: F5 returns the same lease and records NORMAL. */
    accel_safe=true;session_return_error=0;
    struct ciuki_display_recovery q;
    assert(!f5_retry(&q) && !fullscreen_display && !fbdev_session_retained());
    assert(q.state==CIUKI_DISPLAY_RECOVERY_NORMAL && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    assert(acceleration==&unsafe && accel_ports_owned && device.present && device.generation==lease);
    assert(resources[device.handle].state==RS_ACTIVE && !changing && !suspended && text_calls==2);
    assert(switches==firmware_switches+2);
    delegated_test=false;fs_end_failure=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("chromerec r5 finding 2: a held session whose engine cannot be proven idle shows the recovery text console (TEXT, notice, frame withdrawn and never CPU-written, owner and suspension kept), a refused F5 shows it again, the return uses the ordinary firmware switch and restores the same lease, NORMAL PASS");
}
/* fx-chromerec Part 9 (review r6 finding 3), the parked-again contract.
 * The owner takes its VGA ports back before its EnterVT refuses.
 * An owner that honours the contract gives them back on the failed return:
 * fbdev_session_resume verifies it (session_parked), and the latch shows the
 * text step. An owner that violates it keeps them: the common layer records
 * one session_contract defect per failed return and keeps firmware away
 * (session_parked false, BLOCKED, the frame committed; a video BIOS call
 * would quarantine the BIOS video family, biosvm.c claim_video). Once the
 * ports are free a refused F5 shows the text step; an attempt whose owner
 * takes them again after the switch records BLOCKED (the screen is no longer
 * the text step's); the return then completes on the same lease. */
static void held_text_vga_owner(void)
{
    /* Honoured: TEXT at the latch. */
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;session_takes_vga=session_unwinds_vga=true;
    assert(!display_fullscreen_begin(0x13) && !vga_ports_held);
    session_return_error=-EIO;accel_safe=false;
    unsigned contracts=contract_records;
    assert(display_fullscreen_end()==-EIO && !vga_ports_held && session_parked && fbdev_session_committed());
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && recovery.error==-EIO && text_calls==1);
    assert(contract_records==contracts && !device.present && fbdev_firmware_ready());
    accel_safe=true;session_return_error=0;session_takes_vga=session_unwinds_vga=false;
    delegated_test=true;
    assert(!f5_retry(NULL) && !fullscreen_display && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    delegated_test=false;

    /* Violated: BLOCKED, one contract record per failed return. */
    session_fixture();acceleration=&unsafe;session_takes_vga=true;
    assert(!display_fullscreen_begin(0x13) && !vga_ports_held);
    session_return_error=-EIO;accel_safe=false;
    contracts=contract_records;
    unsigned returns=session_returns;
    assert(display_fullscreen_end()==-EIO && vga_ports_held && fbdev_session_committed() && device.present);
    assert(!session_parked && contract_records==contracts+1);
    gen_t lease=device.generation;
    unsigned firmware_switches=switches,writes=console_writes;
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && recovery.error==-EIO);
    assert(fullscreen_abandon_failures==FULLSCREEN_ABANDON_ATTEMPTS && fullscreen_display && fbdev_session_retained());
    assert(!text_calls && console_writes==writes && switches==firmware_switches && !session_parked);
    assert(contract_records==contracts+(session_returns-returns));
    assert(fbdev_session_committed() && device.present && device.generation==lease);
    assert(resources[device.handle].state==RS_ACTIVE);
    delegated_test=true;
    assert(f5_retry(NULL)==-EIO && recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED);
    assert(!text_calls && switches==firmware_switches && device.present);
    /* The ports are free (the owner gives them back): the next refused F5
     * shows the text step. */
    vga_ports_held=false;session_unwinds_vga=true;
    contracts=contract_records;
    assert(f5_retry(NULL)==-EIO && recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && recovery.error==-EIO);
    assert(text_calls==1 && console_writes==writes+1 && !device.present && device.generation==lease);
    assert(contract_records==contracts && session_parked);
    /* The switch sets the desktop mode, the restored lease's owner takes its
     * ports back and refuses again keeping them: no text step, BLOCKED. */
    session_unwinds_vga=false;
    assert(f5_retry(NULL)==-EIO && recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && vga_ports_held);
    assert(text_calls==1 && switches==firmware_switches+1 && device.present && fbdev_session_committed());
    assert(device.generation==lease && resources[device.handle].state==RS_ACTIVE);
    assert(contract_records==contracts+1 && !session_parked);
    /* The cause clears: the committed lease returns without firmware. */
    accel_safe=true;session_return_error=0;
    struct ciuki_display_recovery q;
    assert(!f5_retry(&q) && !fullscreen_display && !fbdev_session_retained());
    assert(q.state==CIUKI_DISPLAY_RECOVERY_NORMAL && device.present && device.generation==lease);
    assert(switches==firmware_switches+1 && text_calls==1 && !changing && !suspended);
    delegated_test=false;session_takes_vga=vga_ports_held=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("chromerec r6 finding 3: an owner honouring the parked-again contract reaches the text step at the latch; a violating owner gets one session_contract record per failed return, no video BIOS call (BLOCKED, frame kept); free ports show the text step; ports kept after the switch record BLOCKED; the return completes on the same lease PASS");
}
/* fx-chromerec Part 8 (review r5 finding 3): the session end reports a
 * retired lease holder and the trailing kernel revoke returns -EAGAIN after
 * a completed retained return; the record is NORMAL from the restore's own
 * result. */
static bool present_lease_test;
static int present_end_error;
int display_present_session_begin(void) { return present_lease_test ? 2 : 0; }
int display_present_session_end(bool restored) { return restored ? present_end_error : 0; }
static void stale_blocked_record(void)
{
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;present_lease_test=true;
    assert(!display_fullscreen_begin(0x13) && fullscreen_present_session && !fullscreen_present_reserved);
    session_return_error=-EIO;accel_safe=false;
    assert(display_fullscreen_end()==-EIO);
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && recovery.state!=CIUKI_DISPLAY_RECOVERY_NORMAL);
    accel_safe=true;session_return_error=0;
    present_end_error=-EAGAIN;revoke_kernel_error=-EAGAIN;
    assert(f5_retry(NULL)==-EAGAIN && !fullscreen_display && !fbdev_session_retained());
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL && !recovery.error && device.present && !changing);
    present_lease_test=false;present_end_error=revoke_kernel_error=0;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("chromerec r5 finding 3: a completed retained return records NORMAL before a failing trailing revoke PASS");
}
int main(int argc,char **argv)
{
    assert(!fbdev_buffers_reserve());
    if(argc==2) {
        if(!strcmp(argv[1],"retry"))watchdog_return();
        else if(!strcmp(argv[1],"partial"))partial_park();
        else if(!strcmp(argv[1],"quiesce"))quiesce_before_park();
        else if(!strcmp(argv[1],"cpu"))failed_recovery_cpu();
        else if(!strcmp(argv[1],"bounded"))bounded_abandon();
        else if(!strcmp(argv[1],"transient"))transient_abandon();
        else if(!strcmp(argv[1],"explicit"))explicit_retry_watchdog();
        else if(!strcmp(argv[1],"held-text"))held_text_step();
        else if(!strcmp(argv[1],"held-vga"))held_text_vga_owner();
        else if(!strcmp(argv[1],"held-transient"))held_text_transient();
        else if(!strcmp(argv[1],"stale-record"))stale_blocked_record();
        else assert(0);
        free(aperture);free(window);free(firmware_window);return 0;
    }
    bounded_abandon();transient_abandon();explicit_retry_watchdog();held_text_step();held_text_vga_owner();held_text_transient();
    stale_blocked_record();
    session_fixture();session_leave_error=-ENOMEM;
    assert(display_fullscreen_begin(0x13)!=0 && !changing && !fullscreen_display && !suspended);
    assert(session_leaves==1 && !session_returns && !accel_stops && accel_ports_owned && !switches);
    assert(acceleration==&session_ops && !fbdev_session_retained() && fbdev_get()->present);
    session_fixture();fail_window=true;
    assert(display_fullscreen_begin(0x13)!=0 && !changing && !fullscreen_display && !suspended);
    assert(!session_leaves && !accel_stops && accel_ports_owned && !switches);

    for (unsigned cycle=0;cycle<3;cycle++) {
        session_fixture();
        gen_t old=fbdev_get()->generation;
        assert(!display_fullscreen_begin(0x13) && changing && suspended && fullscreen_display);
        assert(fbdev_session_retained() && !fbdev_session_committed() && fbdev_firmware_ready());
        assert(!acceleration && !fbdev_get()->present && session_leaves==1 && !accel_stops);
        assert(fbdev_render3d_enter(old)==-EAGAIN);
        fs_end_failure=true;
        assert(display_fullscreen_end()==-EIO && changing && suspended && fullscreen_display);
        assert(!switches && !session_returns && !fbdev_get()->present);
        fs_end_failure=false;
        session_return_error=-ENOMEM;
        unsigned publications=changes;
        assert(display_fullscreen_end()==-ENOMEM && changing && suspended && fullscreen_display);
        assert(fbdev_session_committed() && !acceleration && !switches && changes==publications);
        gen_t next=fbdev_get()->generation;
        assert(next!=old && session_returns==1 && !fbdev_firmware_ready());
        fbdev_change_end();assert(changing); /* cannot discard a retained failure */
        session_return_error=0;
        assert(!display_fullscreen_end() && !changing && !suspended && !fullscreen_display);
        assert(!fbdev_session_retained() && acceleration==&session_ops && accel_ports_owned);
        assert(fbdev_get()->generation==next && session_returns==2 && !accel_stops && !switches);
        display_frame_complete(next,true);
    }
    watchdog_return();partial_park();quiesce_before_park();failed_recovery_cpu();
    free(aperture);free(window);free(firmware_window);
    puts("Common retained DOS session: reserve/park refusal, VGA handback, firmware failure without fallback, new lease, failed remap retention, retry without new firmware/generation and repeated restore PASS");
    return 0;
}
