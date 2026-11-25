/* fx-displaycp: production Settings/Advanced states in both catalog runs.
 * Included by control_dialogs_l10n.c; no hardware or filesystem writes.
 * SPDX-License-Identifier: MIT */
static struct ciuki_display_engine_info display_engine;
static struct ciuki_monitor_info display_monitor;
static int display_inventory, display_engine_error, display_monitor_error, display_3d_error, display_3d_ready;
static unsigned display_retry_calls;
static int display_retry_error, display_refresh_error;
static uint32_t display_active_rate;
static int state_engine(void *ctx,struct ciuki_display_engine_info *out)
{ (void)ctx;*out=display_engine;return display_engine_error; }
static int state_devices(void *ctx,struct ciuki_devices_info *out)
{
    (void)ctx;
    *out=(struct ciuki_devices_info){.version=CIUKI_DEVICES_VERSION,.size=sizeof(*out)};
    if (!display_inventory) return -EAGAIN;
    out->count=1;
    struct ciuki_device_record *r=&out->devices[0];
    r->id=CIUKI_DEVICE_ACCELERATOR_ID;r->class_id=CIUKI_DEVICE_DISPLAY;
    r->state=display_engine.quarantined ? CIUKI_DEVICE_QUARANTINED : CIUKI_DEVICE_READY;
    r->accel_ready=display_engine.ready;r->native_used=display_engine.native_used;
    snprintf(r->driver,sizeof(r->driver),"%s",display_engine.driver_id);
    snprintf(r->driver_display_name,sizeof(r->driver_display_name),"%s",display_engine.display_name);
    snprintf(r->reason,sizeof(r->reason),"%s",display_engine.reason);
    return 0;
}
static int state_monitor(void *ctx,struct ciuki_monitor_info *out)
{ (void)ctx;*out=display_monitor;return display_monitor_error; }
static int state_refresh(void *ctx,struct ciuki_display_refresh *out)
{
    (void)ctx;out->current_millihz=display_active_rate;
    out->supported_count=1;out->rates_millihz[0]=60000;return display_refresh_error;
}
static int state_3d(void *ctx,unsigned w,unsigned h,unsigned bpp,struct ciuki_r3d_caps *out)
{
    (void)ctx;assert(w==1024 && h==768 && bpp==32);
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.features=display_3d_ready ? 1u : 0u};
    return display_3d_error;
}
static int state_retry(void *ctx) { (void)ctx;display_retry_calls++;return display_retry_error; }
static void display_capture(const char *folder,const char *name,unsigned page)
{
    advanced_open(&fixture);
    ui.dialog.focus=7;
    struct du_event e={.type=DU_EV_SELECT,.id=ui.dialog.items[3].id,.index=(int)page};
    advanced_change(&ui,&e,&fixture);
    assert(ui.dialog.items[3].active==page);
    if(page) assert(ui.dialog.focus==3);
    assert(ui.dialog.items[11].hidden==(page!=3));
    assert(ui.dialog.items[14].hidden==(page!=2));
    assert(ui.dialog.items[23].hidden==(page!=1));
    capture(folder,name);
}
static void display_states(const char *folder)
{
    cp_open(&fixture,CP_DISPLAY);
    fixture.host.engine_info=state_engine;fixture.host.devices=state_devices;
    fixture.host.monitor=state_monitor;fixture.host.refresh_rates=state_refresh;
    fixture.host.render3d_info=state_3d;fixture.host.accel_retry=state_retry;
    display_engine=(struct ciuki_display_engine_info){.version=CIUKI_DISPLAY_ENGINE_VERSION,
        .size=sizeof(display_engine),.ready=1,.native_used=1,.driver_id="s3savage",.display_name="S3 Savage",.reason="accelerated",
        .native={29556},.software={12}};
    display_monitor=(struct ciuki_monitor_info){.version=CIUKI_MONITOR_VERSION,.size=sizeof(display_monitor),
        .flags=CIUKI_MONITOR_PANEL|CIUKI_MONITOR_PANEL_ACTIVE,.native_width=1024,.native_height=768};
    display_inventory=display_3d_ready=1;
    assert(!cp_display_refresh(&fixture));
    assert(fixture.engine_bound && !fixture.retry_available && !strcmp(fixture.adapter_name,"S3 Savage"));
    char panel[80];snprintf(panel,sizeof(panel),_("LCD panel %u x %u"),1024u,768u);
    assert(strstr(fixture.display_line,panel) && strstr(fixture.display_line,"S3 Savage"));
    assert(!strstr(fixture.engine_line,"29556") && !strstr(fixture.engine_line,"accelerated"));
    assert(!strcmp(fixture.refresh_line,_("Refresh rate: firmware default (not reported)")));
    assert(!strcmp(fixture.render3d_line,_("3D / OpenGL: hardware acceleration available")));
    fixture.display_tab=CP_SCREEN_SETTINGS;build(&fixture);
    assert(du_get(&ui,CP_AREA)->kind==DU_TRACKBAR && du_get(&ui,CP_DEPTH)->kind==DU_COMBO);
#ifdef CIUKI_CPUI
    if (!getenv("CIUKI_CPUI_BASELINE")) {
        assert(strstr(du_get(&ui,CP_SETTINGS_DRIVER)->text,"s3savage"));
        assert(!strcmp(du_get(&ui,CP_SETTINGS_MONITOR)->text,fixture.monitor_line));
        assert(!strcmp(du_get(&ui,CP_SETTINGS_REFRESH)->text,fixture.refresh_line));
        assert(!strcmp(du_get(&ui,CP_SETTINGS_2D)->text,fixture.engine_line));
    }
#endif
    la_prepare();ui.dirty=1;du_render(&ui);la_save(folder,"control-display-bound-panel",pixels,CP_WIDTH,CP_HEIGHT);
    assert(!la_audit(&ui,"control-display-bound-panel",CP_WIDTH));
    display_capture(folder,"control-display-adapter-on",1);
    advanced_open(&fixture);advanced_page(&fixture,1);display_3d_ready=0;
    cp_engine_refresh(&fixture);
    assert(!strcmp(ui.dialog.items[24].text,fixture.render3d_line));
#ifdef CIUKI_CPUI
    if (!getenv("CIUKI_CPUI_BASELINE")) assert(!strcmp(du_get(&ui,CP_SETTINGS_3D)->text,fixture.render3d_line));
#endif
    capture(folder,"control-display-live-status");display_3d_ready=1;
    display_capture(folder,"control-display-monitor-panel",2);
    display_capture(folder,"control-display-performance",3);
    /* Each policy reason and the quarantine/failure classes has translated
     * prose, including retained attempts (the owner's img46 report). */
    const struct { const char *token,*expected; int quarantine; } reasons[]={
        {"attempt_retained",N_("the previous startup test did not finish"),0},
        {"attempt_blocked",N_("the previous startup test did not finish"),0},
        {"performance_setting",N_("disabled in Performance settings"),0},
        {"hardware_profile",N_("disabled in this hardware profile"),0},
        {"safe_mode",N_("CiukiOS is running in Safe Mode"),0},
        {"startup_choice",N_("disabled at startup"),0},{"boot_disabled",N_("disabled at startup"),0},
        {"pending",N_("the startup test has not completed"),0},
        {"cursor_only",N_("the hardware draws only the pointer"),0},
        {"no_driver",N_("no compatible hardware driver"),0},{"unsupported",N_("no compatible hardware driver"),0},
        {"config_unqualified",N_("this configuration has not passed the hardware test"),0},
        {"idle_timeout",N_("the driver stopped after a hardware error"),1},
        {"unrecognized_failure",N_("the driver could not enable hardware acceleration"),0}};
    display_engine.ready=0;display_3d_ready=0;
    for(unsigned i=0;i<sizeof(reasons)/sizeof(*reasons);i++) {
        snprintf(display_engine.reason,sizeof(display_engine.reason),"%s",reasons[i].token);
        display_engine.quarantined=(unsigned)reasons[i].quarantine;
        assert(!cp_display_refresh(&fixture));
        assert(fixture.engine_bound && fixture.retry_available && strstr(fixture.engine_line,_(reasons[i].expected)));
        char name[80];snprintf(name,sizeof(name),"control-display-off-%s",reasons[i].token);
        display_capture(folder,name,1);
    }
    assert(!strcmp(fixture.render3d_line,_("3D / OpenGL: software rendering; hardware has not passed qualification")));
    display_3d_ready=1;assert(!cp_display_refresh(&fixture));
    assert(!strcmp(fixture.render3d_line,_("3D / OpenGL: hardware acceleration available")) && !display_engine.ready);
    display_capture(folder,"control-display-3d-independent",1);
    display_3d_ready=0;
    /* Retry uses the authorized service and retains a helpful error. */
    advanced_open(&fixture);advanced_page(&fixture,1);assert(!ui.dialog.items[30].disabled);
    struct du_event retry={.type=DU_EV_ACTIVATE,.id=976};
    display_retry_error=-EPERM;advanced_change(&ui,&retry,&fixture);
    assert(display_retry_calls==1 && !strcmp(ui.dialog.items[9].text,_("Only administrators can retry acceleration.")));
    display_retry_error=-EIO;advanced_change(&ui,&retry,&fixture);
    assert(display_retry_calls==2 && !strcmp(ui.dialog.items[9].text,_("Could not re-arm acceleration; the marker was retained.")));
    display_retry_error=0;advanced_change(&ui,&retry,&fixture);
    assert(display_retry_calls==3 && !strcmp(ui.dialog.items[9].text,_("Acceleration will be retried after you restart CiukiOS.")));
    capture(folder,"control-display-retry-restart");
    /* Bound identity survives a missing negotiated engine response. */
    display_engine_error=-EAGAIN;assert(!cp_display_refresh(&fixture) && fixture.engine_bound);
    assert(!strcmp(fixture.adapter_name,"S3 Savage"));display_engine_error=0;
    display_inventory=0;assert(!cp_display_refresh(&fixture) && fixture.engine_bound);
    /* EDID identity and native dimensions are independent of 2D/3D. */
    display_monitor.flags=CIUKI_MONITOR_EDID_VALID;strcpy(display_monitor.name,"ThinkPad LCD");
    strcpy(display_monitor.manufacturer,"IBM");display_monitor.minimum_hz=50;display_monitor.maximum_hz=75;
    display_monitor.product=0x1234;display_monitor.serial=123456;display_monitor.manufacture_week=12;display_monitor.manufacture_year=2001;
    assert(!cp_display_refresh(&fixture) && !strcmp(fixture.monitor_name,"ThinkPad LCD"));
    display_active_rate=59940;assert(!cp_display_refresh(&fixture));
    char refresh[96];snprintf(refresh,sizeof(refresh),_("Refresh rate: %u.%03u Hz"),59u,940u);
    assert(!strcmp(fixture.refresh_line,refresh));
    display_capture(folder,"control-display-monitor-edid",2);
    display_refresh_error=-EIO;assert(!cp_display_refresh(&fixture));
    assert(!fixture.host.refresh_info.current_millihz);
    display_refresh_error=0;display_active_rate=0;
    display_monitor.name[0]=0;assert(!cp_display_refresh(&fixture) && !strcmp(fixture.monitor_name,"IBM"));
    display_monitor.manufacturer[0]=0;assert(!cp_display_refresh(&fixture));
    assert(!strcmp(fixture.monitor_name,_("Plug and Play Monitor")));
    display_monitor=(struct ciuki_monitor_info){.version=CIUKI_MONITOR_VERSION,.size=sizeof(display_monitor)};
    assert(!cp_display_refresh(&fixture));
    assert(!strcmp(fixture.monitor_name,_("Monitor not detected")));
    display_capture(folder,"control-display-monitor-none",2);
    display_monitor.flags=CIUKI_MONITOR_PANEL;display_monitor_error=-EIO;
    assert(!cp_display_refresh(&fixture) && !fixture.host.monitor_info.flags);display_monitor_error=0;
    display_monitor.version=0;assert(!cp_display_refresh(&fixture) && !fixture.host.monitor_info.flags);
    display_3d_error=-EAGAIN;assert(!cp_display_refresh(&fixture));
    assert(!strcmp(fixture.render3d_line,_("3D / OpenGL: hardware status unavailable")));
    strcpy(display_engine.driver_id,"swdib");strcpy(display_engine.display_name,"Software renderer");
    display_engine.quarantined=0;
    assert(!cp_display_refresh(&fixture) && !fixture.engine_bound && !fixture.retry_available);
    display_capture(folder,"control-display-adapter-unbound",1);
    display_engine_error=-EIO;assert(!cp_display_refresh(&fixture));
    assert(!strcmp(fixture.engine_line,_("2D acceleration: status unavailable")));
    /* Render the production confirmation at 15 and 1 seconds in each language.
     * The mode transaction itself is exercised through Apply in control_modes_test. */
    fixture.mode_state=CP_MODE_WAIT;fixture.pending_mode=0x118;fixture.pending_refresh=0;
    cp_display_result(&fixture,0);assert(fixture.mode_state==CP_MODE_CONFIRM && du_dialog_id(&ui)==CP_CONFIRM);
    ui.dirty=1;du_render(&ui);la_save(folder,"control-display-countdown-15",pixels,CP_WIDTH,CP_HEIGHT);
    ui.now=fixture.mode_deadline-1000000000ull;
    struct du_event tick={.type=DU_EV_TICK,.id=CP_MODE_TIMER};cp_display_event(&fixture,&tick);
    char countdown_text[160];snprintf(countdown_text,sizeof(countdown_text),P_("Keep these settings?\nReverting in %u second.","Keep these settings?\nReverting in %u seconds.",1),1u);
    assert(!strcmp(ui.dialog.text,countdown_text));capture(folder,"control-display-countdown-1");
    fixture.mode_state=CP_MODE_IDLE;
    puts("PASS display states: bound/unbound, all policy reasons, quarantine/failure, retry, independent 3D, EDID/panel/none and failed queries");
}
