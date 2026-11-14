/* Real power coordinator and fullscreen owner. Device callbacks and the
 * firmware wait try API/hotkey entry at each yielding transition boundary. */
static struct dosvm_key dosvga_power_key;
static unsigned dosvga_power_steps, dosvga_power_probes;
static int dosvga_power_fail, dosvga_power_resume_fail;
static bool dosvga_power_probe_enabled;
static void dosvga_power_probe(void)
{
    unsigned begins=fs_begins;
    CHECK(dosvm_fullscreen_enter(dosvga_power_key)==-EBUSY);
    struct ciuki_dosvm_command c=command_for(dosvga_power_key.id,dosvga_power_key.generation);
    c.focused=1;
    CHECK(dosvm_call(CIUKI_DOSVM_FULLSCREEN,&c,sizeof(c))==-EBUSY);
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,0));
    CHECK(!fullscreen_request.id);
    dosvm_fullscreen_poll();
    CHECK(!fullscreen_owner && !fs_display && fs_begins==begins);
    dosvm_fullscreen_switch(dosvm_lookup(dosvga_power_key)->task); dosvga_denied();
    dosvga_power_probes++;
}
static int dosvga_power_step(int stage)
{
    dosvga_power_steps++;
    if (dosvga_power_probe_enabled) dosvga_power_probe();
    return dosvga_power_fail==stage ? -EIO : 0;
}
static int dosvga_power_resume_step(int stage)
{
    dosvga_power_steps++;
    if (dosvga_power_probe_enabled) dosvga_power_probe();
    return dosvga_power_resume_fail==stage ? -EIO : 0;
}
bool net_power_resume_ready(void) { return true; }
bool audio_power_resume_ready(void) { return true; }
bool usb_power_resume_ready(void) { return true; }
bool ata_power_resume_ready(void) { return true; }
int net_power_suspend(void) { return dosvga_power_step(1); }
int audio_power_suspend(void) { return dosvga_power_step(2); }
int usb_power_suspend(void) { return dosvga_power_step(3); }
int ata_power_suspend(void) { return dosvga_power_step(4); }
int net_power_resume(void) { return dosvga_power_resume_step(1); }
int audio_power_resume(void) { return dosvga_power_resume_step(2); }
int usb_power_resume(void) { return dosvga_power_resume_step(3); }
int ata_power_resume(void) { return dosvga_power_resume_step(4); }
int net_power_quiesce(void) { return dosvga_power_step(1); }
int audio_power_quiesce(void) { return dosvga_power_step(2); }
int usb_power_quiesce(void) { return dosvga_power_step(3); }
int ata_power_quiesce(void) { return dosvga_power_step(4); }
int net_power_quiesce_blocked(void) { return 0; }
int audio_power_quiesce_blocked(void) { return 0; }
int usb_power_quiesce_blocked(void) { return 0; }
int ata_power_quiesce_blocked(uint32_t *channel) { (void)channel; return 0; }
uint32_t ata_power_refused_channel(const char **cause) { (void)cause; return 0; }
static void dosvga_power_reenter(struct dosvm *v)
{
    v->fullscreen_parked=true;
    CHECK(!dosvm_fullscreen_enter(dosvga_power_key)); hardware=card_bus;
}
static void dosvga_power_failure(struct dosvm *v,unsigned path)
{
    dosvga_power_reenter(v);
    fs_end_result=-EIO; dosvga_power_steps=0;
    if (path==0) CHECK(power_devices_suspend()==-EIO);
    else if (path==1) {
        war2_alt_enter(); dosvm_fullscreen_poll(); /* asynchronous hotkey return */
        CHECK(v->fullscreen_error==-EIO);
    } else {
        CHECK(dosvm_fullscreen_leave(dosvga_power_key,false)==-EIO);
    }
    CHECK(!fullscreen_owner && !v->fullscreen && !fs_display);
    fs_end_result=0;
    /* No owner, no-op leave, successful power rollback and a safe entry
     * refusal must not erase the previous failed desktop restoration. */
    for (unsigned retry=0;retry<2;retry++) CHECK(power_devices_suspend()==-EIO);
    CHECK(!dosvga_power_steps);
    CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    CHECK(dosvm_fullscreen_prepare_power()==-EIO);
    dosvm_fullscreen_finish_power();
    fs_refuse=true;
    CHECK(dosvm_fullscreen_enter(dosvga_power_key)==DISPLAY_FULLSCREEN_WINDOWED);
    fs_refuse=false;
    CHECK(power_devices_suspend()==-EIO && !dosvga_power_steps);
    /* Successful entry alone is not recovery of the desktop. A real end
     * verifies restoration and permits the next device transaction. */
    dosvga_power_reenter(v);
    CHECK(fullscreen_restore_error==-EIO);
    CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    CHECK(!fullscreen_restore_error);
    CHECK(!power_devices_suspend() && dosvga_power_steps==4);
    CHECK(!power_devices_resume() && dosvga_power_steps==8);
}
static const char *dosvga_power_checkpoint;
static void dosvga_power_during_entry(const char *step)
{
    if (strcmp(step,dosvga_power_checkpoint)) return;
    /* A terminal request racing an already admitted entry cannot grant the
     * adapter after preparation found the entry busy. */
    CHECK(power_devices_quiesce_terminal()==-EBUSY);
}
static void test_dosvga_power(void)
{
    window_fixtures();
    struct ciuki_dosvm_command w; CHECK(!create_window(0,"VGA power",&w));
    dosvga_power_key=(struct dosvm_key){w.id,w.generation};
    struct dosvm *v=dosvm_lookup(dosvga_power_key);
    CHECK(dosvm_input_focus(dosvga_power_key,true)); int10(v,0x13,0,0,0);
    w=command_for(dosvga_power_key.id,dosvga_power_key.generation); w.focused=1;
    CHECK(!dosvm_call(CIUKI_DOSVM_FOCUS,&w,sizeof(w)));
    /* Probe each suspend and resume callback, and the firmware wait between
     * them, both with a current owner and with no initial owner. */
    dosvga_power_probe_enabled=true;
    for (unsigned owner=0;owner<2;owner++) {
        if (owner) dosvga_power_reenter(v);
        CHECK(!power_devices_suspend());
        sleep_hook=dosvga_power_probe; task_sleep_ms(10); sleep_hook=0;
        CHECK(!power_devices_resume());
        dosvga_power_reenter(v); CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    }
    CHECK(dosvga_power_probes==18);
    /* Every rollback boundary keeps inhibition until earlier devices finish
     * resuming, and then permits a new fullscreen request. */
    for (dosvga_power_fail=1;dosvga_power_fail<=4;dosvga_power_fail++) {
        CHECK(power_devices_suspend()==-EIO);
        dosvga_power_reenter(v); CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    }
    dosvga_power_fail=0;
    dosvga_power_probe_enabled=false;
    for (unsigned path=0;path<3;path++) dosvga_power_failure(v,path);
    /* Failed entry rollback is also a failed restoration without an owner. */
    fs_fail_checkpoint="guest-grant"; fs_end_result=-EIO;
    CHECK(dosvm_fullscreen_enter(dosvga_power_key)==-EIO);
    fs_fail_checkpoint=0; fs_end_result=0; dosvga_power_steps=0;
    CHECK(power_devices_suspend()==-EIO && !dosvga_power_steps);
    dosvga_power_reenter(v); CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    /* A failed preparation releases its reversible inhibition, but still
     * leaves the pending return revoked until the worker completes it. */
    dosvga_power_reenter(v); fullscreen_busy=true;
    CHECK(power_devices_suspend()==-EBUSY); fullscreen_busy=false;
    dosvm_fullscreen_switch(v->task); dosvga_denied();
    CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    dosvga_power_reenter(v); CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    /* Both quiesce paths stop devices until reboot. Neither success, a
     * refusal nor a stray resume may release their inhibition. */
    dosvga_power_probe_enabled=true;
    for (unsigned terminal=0;terminal<2;terminal++) for (unsigned failure=0;failure<2;failure++) {
        dosvga_power_fail=failure ? 2 : 0;
        int e=terminal ? power_devices_quiesce_terminal() : power_devices_quiesce();
        CHECK(e==(failure ? -EIO : 0));
        dosvga_power_probe(); CHECK(!power_devices_resume()); dosvga_power_probe();
        /* Simulate a new boot between independent terminal test cases. */
        display_terminal=false; dosvm_fullscreen_finish_power();
    }
    dosvga_power_fail=0; dosvga_power_probe_enabled=false;
    const char *checkpoints[]={"guest-grant","watchdog-armed"};
    for (unsigned i=0;i<ARRAY_SIZE(checkpoints);i++) {
        dosvga_power_checkpoint=checkpoints[i]; fs_checkpoint_hook=dosvga_power_during_entry;
        v->fullscreen_parked=true;
        /* fx-dosfsmode preserves a transient admission race as EBUSY,
         * rather than classifying it as an unsupported/windowed mode. */
        CHECK(dosvm_fullscreen_enter(dosvga_power_key)==-EBUSY);
        CHECK(!fullscreen_owner && !fs_display && !v->fullscreen && !v->fullscreen_hold);
        fs_checkpoint_hook=0;
        display_terminal=false; dosvm_fullscreen_finish_power();
    }
    dosvga_power_probe_enabled=true;
    CHECK(!power_devices_suspend()); dosvga_power_resume_fail=3;
    CHECK(power_devices_resume()==-EIO && !power_devices_resume_ready());
    dosvga_power_probe_enabled=false; dosvga_power_resume_fail=0;
    dosvga_power_reenter(v); CHECK(!dosvm_fullscreen_leave(dosvga_power_key,false));
    sleep_failed=false; /* independent simulated boot for later harness tests */
    w=command_for(v->info.key.id,v->info.key.generation);
    CHECK(!finish_test_vm(&w,sizeof(w))); empty();
    puts("PASS fx-dosvga P1: API/hotkeys denied throughout suspend callbacks, firmware wait, reverse rollback/resume and terminal quiesce, with/without owner");
    puts("PASS fx-dosvga P2: failed power/hotkey/API/entry restoration survives owner clear, retries and safe refusals until verified lease restoration; no device transition");
}
