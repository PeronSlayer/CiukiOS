/* SPDX-License-Identifier: MIT
 * Production applet events, durable-write completions and reopen persistence.
 * Memory-backed services stand in for disks; this is strictly host evidence. */
#include "control.h"
#include "acc_test.h"
#include <errno.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char saved[CFG_TEXT_MAX],pending[CFG_TEXT_MAX],sounds[SOUND_TEXT_MAX];
static size_t saved_n,pending_n,sounds_n;
static unsigned writes,reloads,sound_writes,master_writes;
static int fail_save,async_save,volume=70,muted,missing_cfg;
static struct cp_internet_options browser_saved;
static unsigned browser_writes;
static struct cp_network_result network_saved;
static struct ciuki_net_control network_request;
static unsigned network_op, network_config_writes, network_frame_writes;
static int network_pending;
static unsigned levels[5]={100,100,100,100,75}, line_writes;
static struct cp_sf_view synth_saved;
static struct cp_sf_request synth_request;
static unsigned synth_pending, mapper_writes, options_writes;
static unsigned menu_operation;
static int menu_pending;
static int menu_begin(void *ctx,const struct sh_edit_request *r,const char *args)
{ (void)ctx; (void)args; assert(!menu_pending); menu_pending=1; menu_operation=r->operation; return 0; }
static int menu_poll(void *ctx,struct cp_menu_result *r)
{ (void)ctx; if(!menu_pending) return 0; menu_pending=0; *r=(struct cp_menu_result){.operation=menu_operation}; return 1; }
static int sf_begin(void *ctx,const struct cp_sf_request *q)
{ (void)ctx; assert(!synth_pending); synth_request=*q; synth_pending=1; return 0; }
static int sf_poll(void *ctx,struct cp_sf_view *r)
{
    (void)ctx; if(!synth_pending) return 0; synth_pending=0;
    *r=synth_saved;
    if(fail_save && synth_request.action!=CP_SF_CATALOG) { r->error=-EIO; return 1; }
    if(synth_request.action==CP_MC_SAVE) { synth_saved.mapper=synth_request.mapper; mapper_writes++; }
    if(synth_request.action==CP_SF_OPTIONS) { synth_saved.options=synth_request.options; options_writes++; }
    *r=synth_saved; return 1;
}
static int endpoint(void *ctx,struct ciuki_audio_endpoint *e)
{
    (void)ctx; if(e->role>=2 || e->index>=2) return -ENODEV;
    e->identity=100+e->role*10+e->index; e->source=e->index;
    e->selected=e->index==0; e->flags=CIUKI_ENDPOINT_GAIN;
    snprintf(e->name,sizeof(e->name),"Audio device %u",e->identity); return 0;
}
static int audio_line(void *ctx,struct ciuki_mixer_line *line,int set)
{
    (void)ctx; unsigned slot=4;
    if(line->recording) {
        const unsigned ids[]={CIUKI_MIXER_MIC,CIUKI_MIXER_LINE,CIUKI_MIXER_CD,CIUKI_MIXER_WAVE};
        for(slot=0;slot<4 && line->line!=ids[slot];slot++) {}
        assert(slot<4);
    }
    if(set) { if(fail_save) return -1; assert(line->selected==1); levels[slot]=line->left; line_writes++; }
    else { line->left=line->right=levels[slot]; line->available=1; line->selected=1; }
    return 0;
}
static int network_begin(void *ctx,unsigned op,const struct ciuki_net_control *r,const char *name)
{ (void)ctx; (void)name; assert(!network_pending); network_request=*r; network_op=op; network_pending=1; return 0; }
static int network_poll(void *ctx,struct cp_network_result *r)
{
    (void)ctx; if(!network_pending) return 0; network_pending=0;
    *r=network_saved;
    if(fail_save && network_op!=CIUKI_NETCTL_GET) { r->error=-EIO; return 1; }
    if(network_op==CIUKI_NETCTL_SET) { network_saved.adapters[network_request.index].config=network_request.config; network_config_writes++; }
    if(network_op==CP_NET_IPX) { for(unsigned k=0;k<2;k++) network_saved.adapters[k].ipx_frame_type=network_request.ipx_frame_type; network_frame_writes++; }
    *r=network_saved; return 1;
}
static int read_browser(void *ctx,struct cp_internet_options *out) { (void)ctx; *out=browser_saved; return 0; }
static int write_browser(void *ctx,const struct cp_internet_options *s)
{ (void)ctx; if(fail_save) return -1; browser_saved=*s; browser_writes++; return 0; }
static int read_cfg(void *ctx,char *out,size_t cap,size_t *n)
{ (void)ctx; if(missing_cfg) { errno=ENOENT; return -1; } assert(saved_n<cap); memcpy(out,saved,saved_n); *n=saved_n; return 0; }
static int write_cfg(void *ctx,const char *s,size_t n)
{
    (void)ctx; if(fail_save) { errno=EACCES; return -1; }
    assert(n<sizeof(saved)); writes++;
    if(async_save) { memcpy(pending,s,n); pending_n=n; }
    else { memcpy(saved,s,n); saved_n=n; missing_cfg=0; } return 0;
}
static int read_sounds(void *ctx,char *out,size_t cap,size_t *n)
{ (void)ctx; assert(sounds_n<cap); memcpy(out,sounds,sounds_n); *n=sounds_n; return 0; }
static int write_sounds(void *ctx,const char *s,size_t n)
{ (void)ctx; if(fail_save) return -1; assert(n<sizeof(sounds)); memcpy(sounds,s,n); sounds_n=n; sound_writes++; return 0; }
static int mixer(void *ctx,int *v,int *m) { (void)ctx; *v=volume; *m=muted; return 0; }
static int apply(void *ctx,unsigned request,int v,int m)
{
    (void)ctx;
    if(request==DESK_SETTINGS_MASTER) { volume=v; muted=m; master_writes++; }
    else { assert(request==DESK_SETTINGS_RELOAD || request==DESK_SETTINGS_SOUND_RELOAD); reloads++; }
    return 0;
}
static void emit(int type,int id,int index)
{
    struct du_widget *w=du_get(&ui,id);
    if(w && (type==DU_EV_CHANGE || type==DU_EV_SELECT)) w->value=index;
    struct du_event e={.type=type,.id=id,.index=index};
    ui.event(&ui,&e,ui.user);
}
static void open_page(int page)
{
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);
    app.host=(struct cp_host){.load=read_cfg,.save=write_cfg,.save_async=async_save,
        .load_sounds=read_sounds,.save_sounds=write_sounds,.mixer=mixer,.apply=apply,
        .internet_load=read_browser,.internet_save=write_browser,
        .audio_endpoint=endpoint,.audio_line=audio_line,.network_begin=network_begin,.network_poll=network_poll,
        .sf_begin=sf_begin,.sf_poll=sf_poll,.menu_begin=menu_begin,.menu_poll=menu_poll};
    assert(!cp_attach(&app,&ui,page)); assert(app.page==page);
    int apply_id=page==CP_NETWORK ? 1414 : page==CP_REGIONAL ? 1802 : page==CP_DATETIME ? 1610 : page==CP_INTERNET ? 1704 : CP_APPLY;
    if(page==CP_ACCESS && app.ac_view) { assert(!du_get(&ui,apply_id)); return; }   /* upd13b: the wizard has no sheet Apply */
    assert(du_get(&ui,apply_id) && du_get(&ui,apply_id)->disabled);
}
static void defaults(void)
{
    static struct ciuki_settings s; cfg_defaults(&s); saved_n=cfg_format(&s,saved,sizeof(saved)); assert(saved_n);
    struct sound_scheme scheme; sound_defaults(&scheme); sounds_n=sound_format(&scheme,sounds,sizeof(sounds));
    writes=reloads=sound_writes=master_writes=0; fail_save=async_save=missing_cfg=0; volume=70; muted=0;
    internet_defaults(&browser_saved); browser_writes=0;
    network_saved=(struct cp_network_result){.count=2}; network_pending=0; network_config_writes=network_frame_writes=0;
    for(unsigned k=0;k<2;k++) {
        struct ciuki_net_control *n=&network_saved.adapters[k];
        n->config.enabled=n->config.dhcp=1; n->ipx_frame_type=4;
        n->media_caps=CIUKI_NET_MEDIA_10|CIUKI_NET_MEDIA_100;
        strcpy(n->name,"Network adapter"); strcpy(n->config.hostname,"ciuki");
    }
    for(unsigned k=0;k<5;k++) levels[k]=k==4 ? 75 : 100;
    line_writes=0;
    synth_pending=mapper_writes=options_writes=0;
    synth_saved=(struct cp_sf_view){.options={.gain=70,.reverb=1},.mapper={.present=1,.single=CIUKI_MIDI_SYNTH,.count=1}};
    strcpy(synth_saved.mapper.schemes[0].name,"Default");
    menu_pending=0;
}
static int field(struct ciuki_settings *s,int page)
{
    if(page==CP_MOUSE) return s->mouse_swap;
    if(page==CP_KEYBOARD) return s->repeat_delay;
    if(page==CP_ACCESS) return !!(s->access.sticky&ACC_ON);
    if(page==CP_TASKBAR) return s->taskbar_clock;
    if(page==CP_NOTIFICATIONS) return s->notify_off;
    return s->audio_preferred[0];
}
static void ordinary_pages(void)
{
    const int pages[]={CP_MOUSE,CP_KEYBOARD,CP_ACCESS,CP_TASKBAR,CP_NOTIFICATIONS};
    const int ids[]={1503,1500,2003,1960,8960};
    for(unsigned k=0;k<sizeof(pages)/sizeof(*pages);k++) {
        defaults(); open_page(pages[k]);
        int before=field(&app.cfg,pages[k]);
        int next=pages[k]==CP_KEYBOARD ? (before+1)%4 : !before;
        emit(DU_EV_CHANGE,ids[k],next);
        assert(field(&app.cfg,pages[k])==next && !writes && !reloads);
        assert(!du_get(&ui,CP_APPLY)->disabled);
        assert(cp_close(&app)); cp_detach(&app);
        open_page(pages[k]); assert(field(&app.cfg,pages[k])==before);
        emit(DU_EV_CHANGE,ids[k],next); emit(DU_EV_ACTIVATE,CP_APPLY,0);
        assert(writes==1 && reloads==1 && !app.quit && du_get(&ui,CP_APPLY)->disabled);
        emit(DU_EV_CHANGE,ids[k],before); assert(cp_close(&app)); cp_detach(&app);
        open_page(pages[k]); assert(field(&app.cfg,pages[k])==next);
        emit(DU_EV_CHANGE,ids[k],before); emit(DU_EV_ACTIVATE,CP_OK,0);
        assert(app.quit && writes==2); cp_detach(&app);
        open_page(pages[k]); assert(field(&app.cfg,pages[k])==before); cp_detach(&app);
        printf("PASS applet %d: staged edit, Cancel, Apply, Cancel after Apply, OK, reopen\n",pages[k]);
    }
}
static void failure_and_async(void)
{
    defaults(); open_page(CP_MOUSE); emit(DU_EV_CHANGE,1503,1);
    fail_save=1; emit(DU_EV_ACTIVATE,CP_OK,0);
    assert(!app.quit && !writes && !du_get(&ui,CP_APPLY)->disabled);
    fail_save=0; async_save=app.host.save_async=1;
    emit(DU_EV_ACTIVATE,CP_OK,0); assert(writes==1 && !app.quit && du_get(&ui,CP_APPLY)->disabled);
    cp_open(&app,CP_HOME); assert(app.page==CP_MOUSE);
    emit(DU_EV_CHANGE,1503,0); assert(app.cfg.mouse_swap==1);
    cp_settings_saved(&app,EIO); assert(!app.quit && !du_get(&ui,CP_APPLY)->disabled);
    du_dialog_close(&ui); emit(DU_EV_ACTIVATE,CP_OK,0); assert(writes==2 && !app.quit);
    memcpy(saved,pending,pending_n); saved_n=pending_n;
    cp_settings_saved(&app,0); assert(app.quit); cp_detach(&app);
    async_save=0; open_page(CP_MOUSE); assert(app.cfg.mouse_swap==1); cp_detach(&app);
    puts("PASS failed Apply/OK retains edits; asynchronous failure/retry, navigation and close ordering");
}
static void mouse_ballistics_preferences(void)
{
    defaults(); open_page(CP_MOUSE);
    assert(app.cfg.mouse_threshold1==6 && app.cfg.mouse_threshold2==10 && app.cfg.mouse_acceleration==1);
    assert(du_get(&ui,1527) && du_get(&ui,1527)->kind==DU_COMBO);
    emit(DU_EV_CHANGE,1527,2); emit(DU_EV_CHANGE,23,10); /* C_SPEED */
    assert(app.cfg.mouse_acceleration==2 && app.cfg.mouse_spi_speed==11 && !writes);
    assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_MOUSE); assert(app.cfg.mouse_acceleration==1 && app.cfg.mouse_spi_speed==10);
    emit(DU_EV_CHANGE,1527,0); emit(DU_EV_ACTIVATE,CP_APPLY,0); cp_detach(&app);
    open_page(CP_MOUSE); assert(app.cfg.mouse_acceleration==0 && app.cfg.mouse_threshold1==6 && app.cfg.mouse_threshold2==10);
    cp_detach(&app);
    puts("PASS fx-mouseaccel Control Panel: staged acceleration/speed, Cancel, Apply and reopen");
}
static void concurrent_merge(void)
{
    defaults(); open_page(CP_MOUSE); emit(DU_EV_CHANGE,1503,1);
    static struct ciuki_settings other; cfg_parse(&other,saved,saved_n);
    other.wheel_lines=12; other.repeat_delay=3; strcpy(other.extra,"external=kept\n");
    saved_n=cfg_format(&other,saved,sizeof(saved));
    emit(DU_EV_ACTIVATE,CP_APPLY,0); cfg_parse(&other,saved,saved_n);
    assert(other.mouse_swap && other.wheel_lines==12 && other.repeat_delay==3 && strstr(other.extra,"external=kept"));
    cp_detach(&app); puts("PASS two-window field merge keeps unedited mouse fields and unrelated preferences");
}
static char machine_power[PP_MACHINE_MAX+1];
static size_t machine_power_n;
static int read_machine_power(void *ctx,char *out,size_t size,size_t *n)
{ (void)ctx; assert(machine_power_n<size); memcpy(out,machine_power,machine_power_n); *n=machine_power_n; return 0; }
static int write_machine_power(void *ctx,const char *s,size_t n)
{ (void)ctx; assert(n<sizeof(machine_power)); memcpy(machine_power,s,n); machine_power_n=n; return 0; }
static void review_power_merge(void)
{
    defaults(); open_page(CP_POWER);
    static struct ciuki_settings current; cfg_defaults(&current); cfg_parse(&current,saved,saved_n);
    struct pp_config power; pp_load(&power,current.extra);
    power.schemes[0].timer[PP_AC][PP_DISKS]=1200;
    power.low.level=19; power.low.sound=1;
    assert(!pp_store(&power,current.extra,sizeof(current.extra)));
    saved_n=cfg_format(&current,saved,sizeof(saved));
    app.pw_cfg.show_meter=!app.pw_cfg.show_meter;
    emit(DU_EV_ACTIVATE,CP_APPLY,0);
    cfg_parse(&current,saved,saved_n); pp_load(&power,current.extra);
    assert(power.schemes[0].timer[PP_AC][PP_DISKS]==1200);
    assert(power.low.level==19 && power.low.sound && app.pw_cfg.low.level==19);
    app.host.power_machine_load=read_machine_power; app.host.power_machine_save=write_machine_power;
    struct pp_machine m={.power_button=PP_BUTTON_SHUTDOWN,.lid=PP_LID_SHUTDOWN};
    machine_power_n=pp_machine_format(&m,machine_power,sizeof(machine_power));
    app.pw_cfg.power_button=PP_BUTTON_STANDBY;
    emit(DU_EV_ACTIVATE,CP_APPLY,0);
    pp_machine_defaults(&m); assert(!pp_machine_parse(&m,machine_power,machine_power_n));
    assert(m.power_button==PP_BUTTON_STANDBY && m.lid==PP_LID_SHUTDOWN && app.pw_cfg.lid==PP_LID_SHUTDOWN);
    cp_detach(&app);
    puts("PASS review Power: latest personal timers/alarms and machine lid survive independent edits and are adopted");
}
static void review_display_merge(void)
{
    defaults(); open_page(CP_DISPLAY);
    static struct ciuki_settings current; cfg_defaults(&current); cfg_parse(&current,saved,saved_n);
    current.appearance_set=1; current.appearance.dpi=144; current.appearance.item[AP_MENU].style|=2;
    current.appearance.effects^=AP_SMOOTH;
    strcpy(current.pointer_file[1],"/other-window.cur");
    saved_n=cfg_format(&current,saved,sizeof(saved));
    app.cfg.appearance.item[AP_MENU].style^=1;
    app.cfg.appearance.effects^=AP_FULL_DRAG;
    strcpy(app.cfg.pointer_file[0],"/my-window.cur"); app.display_dirty=1;
    emit(DU_EV_ACTIVATE,CP_APPLY,0); cfg_parse(&current,saved,saved_n);
    assert(current.appearance.dpi==144);
    assert((current.appearance.item[AP_MENU].style&3)==3);
    assert(!(current.appearance.effects&AP_SMOOTH) && !(current.appearance.effects&AP_FULL_DRAG));
    assert(!strcmp(current.pointer_file[0],"/my-window.cur") && !strcmp(current.pointer_file[1],"/other-window.cur"));
    assert(app.cfg.appearance.dpi==144); cp_detach(&app);
    puts("PASS review Display: DPI, style/effect bits and cursor roles merge independently");
}
static void review_commands(int geometry)
{
    const int pages[]={CP_DATETIME,CP_INTERNET,CP_NETWORK};
    const int apply_ids[]={1610,1704,1414};
    for(unsigned k=0;k<3;k++) {
        defaults(); open_page(pages[k]); if(pages[k]==CP_NETWORK) cp_jobs_poll(&app);
        struct du_widget *ok=du_get(&ui,CP_OK),*cancel=du_get(&ui,CP_CANCEL),*apply=du_get(&ui,apply_ids[k]);
        assert(ok && cancel && apply);
        if(geometry) assert(ok->box.x+ok->box.w<=cancel->box.x && cancel->box.x+cancel->box.w<=apply->box.x);
        else {
            assert(ok->def);
            if(pages[k]==CP_INTERNET) {
                du_set_text(du_get(&ui,1700),"https://keyboard.example/"); emit(DU_EV_CHANGE,1700,0);
                du_focus(&ui,1700);
                struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=DU_KEY_ENTER,.value=1};
                du_input(&ui,&key); key.value=0; du_input(&ui,&key);
                assert(app.quit && browser_writes==1);
            }
        }
        cp_detach(&app);
    }
    puts(geometry ? "PASS review command geometry: OK, Cancel, Apply" : "PASS review keyboard default: Enter applies Internet and closes; all three sheets default OK");
}
static void sound_and_power(void)
{
    defaults(); open_page(CP_SOUNDS);
    /* Find the real master slider rather than relying on its private ID. */
    int master=0;
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_TRACKBAR) { master=ui.widgets[k].id; break; }
    assert(master); emit(DU_EV_CHANGE,master,25); cp_tick(&app);
    assert(app.volume==25 && volume==70 && !master_writes);
    assert(cp_close(&app)); cp_detach(&app); open_page(CP_SOUNDS); assert(app.volume==70);
    emit(DU_EV_CHANGE,master,25); emit(DU_EV_ACTIVATE,CP_APPLY,0);
    assert(master_writes==1 && volume==25 && du_get(&ui,CP_APPLY)->disabled); cp_detach(&app);
    open_page(CP_SOUNDS); assert(app.volume==25); cp_detach(&app);
    defaults(); open_page(CP_POWER); int before=app.pw_cfg.show_meter;
    emit(DU_EV_CHANGE,1905,!before); assert(!writes && app.pw_cfg.show_meter==!before);
    assert(cp_close(&app)); cp_detach(&app); open_page(CP_POWER); assert(app.pw_cfg.show_meter==before);
    emit(DU_EV_CHANGE,1905,!before); emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==1); cp_detach(&app);
    open_page(CP_POWER); assert(app.pw_cfg.show_meter==!before); cp_detach(&app);
    puts("PASS Sounds master and Power: staged edits, tick preservation, Cancel, Apply, reopen");
}
static int button(const char *label)
{
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_BUTTON && strstr(ui.widgets[k].text,label)) return ui.widgets[k].id;
    assert(0); return 0;
}
/* fx-cpfunc: on/off settings are check boxes (design language); Space or a click toggles the mark
 * and the toolkit posts DU_EV_CHANGE with the new value. */
static int check_box(const char *label)
{
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_CHECKBOX && strstr(ui.widgets[k].text,label)) return ui.widgets[k].id;
    assert(0); return 0;
}
static void existing_sheets(void)
{
    defaults(); open_page(CP_DISPLAY);
    emit(DU_EV_ACTIVATE,button("Center"),0); assert(!writes && !du_get(&ui,CP_APPLY)->disabled);
    assert(cp_close(&app)); cp_detach(&app); open_page(CP_DISPLAY); assert(app.cfg.wallpaper_mode==CFG_WALL_FILL);
    emit(DU_EV_ACTIVATE,button("Center"),0); emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==1);
    emit(DU_EV_ACTIVATE,button("Tile"),0); assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_DISPLAY); assert(app.cfg.wallpaper_mode==CFG_WALL_CENTER && writes==1); cp_detach(&app);
    puts("PASS Display: Cancel discards edits after the last successful Apply without another write");
    defaults(); open_page(CP_REGIONAL); emit(DU_EV_SELECT,1801,1);
    assert(!writes && !du_get(&ui,1802)->disabled); assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_REGIONAL); assert(!app.regional_edit.italian); emit(DU_EV_SELECT,1801,1); emit(DU_EV_ACTIVATE,1802,0);
    assert(writes==1 && du_get(&ui,1802)->disabled); cp_detach(&app);
    open_page(CP_REGIONAL); assert(app.regional_edit.italian); cp_detach(&app);
    defaults(); async_save=1; open_page(CP_REGIONAL); emit(DU_EV_SELECT,1805,1); emit(DU_EV_ACTIVATE,1802,0);
    assert(app.regional_language_saved==0); cp_settings_saved(&app,EIO); assert(app.regional_language_saved==0);
    du_dialog_close(&ui); emit(DU_EV_ACTIVATE,1802,0); assert(strstr(pending,"ui_language=it\n"));
    memcpy(saved,pending,pending_n); saved_n=pending_n; cp_settings_saved(&app,0); assert(app.regional_language_saved==1); cp_detach(&app);
    puts("PASS Regional Settings: Apply/Cancel/reopen and language survives failed asynchronous save and retry");
    defaults(); open_page(CP_DATETIME); int h24=check_box("24-hour clock"); int before=app.cfg.clock_24h;
    assert(du_get(&ui,h24)->value==before); (void)check_box("seconds");
    emit(DU_EV_CHANGE,h24,!before); assert(!writes && !du_get(&ui,1610)->disabled); assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_DATETIME); assert(app.cfg.clock_24h==before); emit(DU_EV_CHANGE,h24,!before); emit(DU_EV_ACTIVATE,1610,0);
    assert(writes==1 && du_get(&ui,1610)->disabled); cp_detach(&app);
    open_page(CP_DATETIME); assert(app.cfg.clock_24h!=before); cp_detach(&app);
    puts("PASS Date/Time: user clock format stages separately from permission to change the machine clock");
    /* fx-cpfunc: the pointer-scheme button is an action with a fixed caption; the current scheme is
     * a label beside it (the button used to read "Pointers: <scheme>"). */
    defaults(); open_page(CP_MOUSE);
    { int pointers=button("Pointers..."); assert(!strchr(du_get(&ui,pointers)->text,':') && strstr(du_get(&ui,1526)->text,"Scheme: ")); }
    cp_detach(&app);
    puts("PASS Mouse: Pointers... is an action button, the scheme is a label");
    /* fx-cpfunc: Keyboard > Properties replaces the selected layout. After Add + Apply (+ Set as
     * Default), a replace + Apply must uninstall the old layout even when the file's active layout is
     * the replaced one; without Apply nothing is written. */
    for(int with_default=0;with_default<2;with_default++) {
        defaults(); open_page(CP_KEYBOARD);
        emit(DU_EV_SELECT,1540,CFG_KEYS_DE); emit(DU_EV_ACTIVATE,1541,0); emit(DU_EV_ACTIVATE,CP_APPLY,0);
        assert(app.cfg.keyboard_mask&(1u<<CFG_KEYS_DE));
        if(with_default) { emit(DU_EV_ACTIVATE,1544,0); emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(app.cfg.keyboard==CFG_KEYS_DE); }
        unsigned before=writes;
        emit(DU_EV_SELECT,1540,CFG_KEYS_US_INTL); emit(DU_EV_ACTIVATE,1543,0);
        assert(writes==before && !(app.cfg.keyboard_mask&(1u<<CFG_KEYS_DE)));   /* staged, not written */
        emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==before+1);
        assert(!(app.cfg.keyboard_mask&(1u<<CFG_KEYS_DE)) && (app.cfg.keyboard_mask&(1u<<CFG_KEYS_US_INTL)));
        if(with_default) assert(app.cfg.keyboard==CFG_KEYS_US_INTL && app.cfg.keyboard_default==CFG_KEYS_US_INTL);
        cp_detach(&app); open_page(CP_KEYBOARD);
        assert(!(app.cfg.keyboard_mask&(1u<<CFG_KEYS_DE)) && (app.cfg.keyboard_mask&(1u<<CFG_KEYS_US_INTL)));
        cp_detach(&app);
        if(!with_default) {   /* Properties without Apply, then Cancel: the replaced layout stays installed. */
            defaults(); open_page(CP_KEYBOARD);
            emit(DU_EV_SELECT,1540,CFG_KEYS_DE); emit(DU_EV_ACTIVATE,1541,0); emit(DU_EV_ACTIVATE,1544,0); emit(DU_EV_ACTIVATE,CP_APPLY,0);
            unsigned w=writes; emit(DU_EV_SELECT,1540,CFG_KEYS_US_INTL); emit(DU_EV_ACTIVATE,1543,0);
            assert(writes==w && cp_close(&app)); cp_detach(&app); open_page(CP_KEYBOARD);
            assert((app.cfg.keyboard_mask&(1u<<CFG_KEYS_DE)) && !(app.cfg.keyboard_mask&(1u<<CFG_KEYS_US_INTL)) && app.cfg.keyboard==CFG_KEYS_DE);
            cp_detach(&app);
        }
    }
    puts("PASS Keyboard: Properties replace + Apply uninstalls the old layout (with and without Set as Default); without Apply nothing is written");
    defaults(); open_page(CP_INTERNET); du_set_text(du_get(&ui,1700),"https://example.com/"); emit(DU_EV_CHANGE,1700,0);
    assert(!browser_writes && !du_get(&ui,1704)->disabled); assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_INTERNET); assert(strcmp(app.internet.home,"https://example.com/"));
    du_set_text(du_get(&ui,1700),"https://example.com/"); emit(DU_EV_CHANGE,1700,0);
    fail_save=1; emit(DU_EV_ACTIVATE,CP_OK,0); assert(!app.quit && !browser_writes);
    fail_save=0; emit(DU_EV_ACTIVATE,1704,0); assert(browser_writes==1 && du_get(&ui,1704)->disabled);
    du_set_text(du_get(&ui,1700),"about:blank"); emit(DU_EV_CHANGE,1700,0); assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_INTERNET); assert(!strcmp(app.internet.home,"https://example.com/")); cp_detach(&app);
    puts("PASS Internet: validation, failed OK, Apply, Cancel after Apply, reopened browser preferences");
}
static void network_and_multimedia(void)
{
    defaults(); open_page(CP_NETWORK); cp_jobs_poll(&app); assert(app.network_loaded && app.network.count==2);
    emit(DU_EV_CHANGE,1412,0); assert(!network_config_writes && !du_get(&ui,1414)->disabled);
    /* fx-cpfunc: the link mode is a five-entry drop-down list, staged like the other adapter fields. */
    { struct du_widget *m=du_get(&ui,1413); assert(m && m->kind==DU_COMBO && m->count==5); }
    emit(DU_EV_SELECT,1413,4); assert(app.network_edit.speed==100 && app.network_edit.duplex==2 && du_get(&ui,1413)->value==4 && !network_config_writes);
    emit(DU_EV_SELECT,1400,1); assert(app.network_selected==0 && du_get(&ui,1400)->active==0);
    assert(cp_close(&app)); cp_detach(&app); open_page(CP_NETWORK); cp_jobs_poll(&app); assert(app.network_edit.enabled);
    emit(DU_EV_CHANGE,1412,0); emit(DU_EV_SELECT,1401,3); emit(DU_EV_SELECT,1420,3);
    emit(DU_EV_ACTIVATE,CP_OK,0); assert(app.network_saving && !app.quit);
    cp_jobs_poll(&app); assert(network_config_writes==1 && !network_frame_writes && !app.quit);
    cp_jobs_poll(&app); assert(network_frame_writes==1 && app.quit); cp_detach(&app);
    open_page(CP_NETWORK); cp_jobs_poll(&app); assert(!app.network_edit.enabled && app.network_frame_type==2);
    emit(DU_EV_CHANGE,1412,1); fail_save=1; emit(DU_EV_ACTIVATE,1414,0); cp_jobs_poll(&app);
    assert(!app.network_saving && app.network_edit.enabled && !du_get(&ui,1414)->disabled && network_config_writes==1);
    fail_save=0; emit(DU_EV_ACTIVATE,1414,0); cp_jobs_poll(&app); assert(network_config_writes==2);
    emit(DU_EV_SELECT,1401,1); emit(DU_EV_CHANGE,1403,1);
    du_set_text(du_get(&ui,1404),"192.168.1.10"); du_set_text(du_get(&ui,1405),"bad mask");
    emit(DU_EV_CHANGE,1405,0); emit(DU_EV_ACTIVATE,1414,0);
    assert(!app.network_saving && !app.network_edit.address && network_config_writes==2); cp_detach(&app);
    puts("PASS Network: staged edits, adapter guard, Apply across TCP/IP and IPX tabs, failed save/retry, atomic validation");
    defaults(); open_page(CP_MULTIMEDIA);
    int capture=0,gain=0;
    for(unsigned k=0;k<ui.count;k++) {
        struct du_widget *w=&ui.widgets[k];
        if(w->items==app.endpoint_items[1]) capture=w->id;
        if(w->kind==DU_TRACKBAR && !gain) gain=w->id;
    }
    assert(capture && gain); emit(DU_EV_SELECT,capture,1); emit(DU_EV_CHANGE,gain,30);
    cp_tick(&app); cp_device_refresh(&app); assert(du_get(&ui,gain)->value==30 && !writes && !line_writes);
    emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==1 && line_writes==1 && levels[1]==30);
    emit(DU_EV_SELECT,capture,0); assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_MULTIMEDIA); assert(app.cfg.audio_preferred[1]==111 && du_get(&ui,gain)->value==30); cp_detach(&app);
    puts("PASS Multimedia: endpoint preference and recording level stage, survive refresh, Apply/reopen and preserve recording selection");
    defaults(); open_page(CP_MULTIMEDIA); emit(DU_EV_SELECT,CP_SF_TABS,1); cp_jobs_poll(&app);
    assert(app.sf.mapper.count==1 && !mapper_writes);
    emit(DU_EV_ACTIVATE,9501,0); assert(app.sf.mapper.custom && !synth_pending && !mapper_writes);
    assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_MULTIMEDIA); emit(DU_EV_SELECT,CP_SF_TABS,1); cp_jobs_poll(&app); assert(!app.sf.mapper.custom);
    emit(DU_EV_ACTIVATE,9501,0); emit(DU_EV_SELECT,CP_SF_TABS,2); cp_jobs_poll(&app); assert(app.sf.mapper.custom);
    emit(DU_EV_CHANGE,CP_SF_GAIN,35); emit(DU_EV_CHANGE,CP_SF_CHORUS,1);
    assert(!mapper_writes && !options_writes && !du_get(&ui,CP_APPLY)->disabled);
    fail_save=1; emit(DU_EV_ACTIVATE,CP_OK,0); cp_jobs_poll(&app);
    assert(!app.quit && app.sf.mapper.custom && app.sf.options.gain==35 && !mapper_writes);
    fail_save=0; emit(DU_EV_ACTIVATE,CP_OK,0); cp_jobs_poll(&app); cp_jobs_poll(&app);
    assert(mapper_writes==1 && options_writes==1 && app.quit && synth_saved.options.chorus); cp_detach(&app);
    open_page(CP_MULTIMEDIA); emit(DU_EV_SELECT,CP_SF_TABS,1); cp_jobs_poll(&app);
    assert(app.sf.mapper.custom && app.sf.options.gain==35 && app.sf.options.chorus); cp_detach(&app);
    puts("PASS MIDI/SoundFonts: mapper, effects and gain share Apply/Cancel; catalogue refresh preserves drafts; failed worker keeps edits; queued writes precede OK");
}
static void audio_acknowledgements(void)
{
    defaults(); open_page(CP_SOUNDS); app.host.mixer_async=1;
    int master=0;
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_TRACKBAR) { master=ui.widgets[k].id; break; }
    emit(DU_EV_CHANGE,master,25); emit(DU_EV_ACTIVATE,CP_OK,0);
    assert(!app.quit && du_get(&ui,CP_APPLY)->disabled);
    cp_audio_saved(&app,-EIO); assert(!app.quit && !du_get(&ui,CP_APPLY)->disabled && app.volume==25);
    emit(DU_EV_ACTIVATE,CP_OK,0); assert(!app.quit); cp_audio_saved(&app,0); assert(app.quit);
    cp_audio_saved(&app,-EIO); assert(app.quit); cp_detach(&app);
    defaults(); open_page(CP_MULTIMEDIA); app.host.mixer_async=1;
    int gain=0;
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_TRACKBAR) { gain=ui.widgets[k].id; break; }
    emit(DU_EV_CHANGE,gain,30); emit(DU_EV_ACTIVATE,CP_OK,0);
    assert(!app.quit && du_get(&ui,CP_APPLY)->disabled);
    cp_audio_saved(&app,-EROFS); assert(!app.quit && !du_get(&ui,CP_APPLY)->disabled);
    emit(DU_EV_ACTIVATE,CP_OK,0); cp_audio_saved(&app,0); assert(app.quit); cp_detach(&app);
    puts("PASS master/line request acknowledgements: OK waits, rejection keeps retryable edits, stale acknowledgements are ignored (desktop durable completion is a separate gate)");
}
static void taskbar_clear_completion(void)
{
    defaults(); static struct ciuki_settings seed; cfg_defaults(&seed);
    seed.recent_count=1; strcpy(seed.recent[0],"/Documents/example.txt"); saved_n=cfg_format(&seed,saved,sizeof(saved));
    open_page(CP_TASKBAR); emit(DU_EV_SELECT,CP_TASKBAR_TABS,1); assert(menu_pending); cp_menu_poll(&app);
    emit(DU_EV_SELECT,CP_TASKBAR_TABS,0); emit(DU_EV_CHANGE,1960,0);
    emit(DU_EV_SELECT,CP_TASKBAR_TABS,1); cp_menu_poll(&app);
    emit(DU_EV_ACTIVATE,CP_START_CLEAR,0); assert(!menu_pending && !writes);
    emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==1);
    emit(DU_EV_ACTIVATE,CP_START_CLEAR,0); assert(menu_pending);
    assert(!cp_close(&app) && !app.quit); cp_menu_poll(&app);
    assert(app.quit && writes==2); cfg_defaults(&seed); assert(!cfg_parse(&seed,saved,saved_n));
    assert(!seed.recent_count && !seed.taskbar_clock); cp_detach(&app);
    puts("PASS Taskbar Clear: pending edits require Apply; accepted menu operation completes and saves before Cancel closes");
}
static void missing_preferences_file(void)
{
    defaults(); missing_cfg=async_save=1; open_page(CP_MOUSE); assert(!app.cfg_loaded);
    emit(DU_EV_CHANGE,1503,1); emit(DU_EV_ACTIVATE,CP_APPLY,0); cp_settings_saved(&app,EROFS);
    assert(!app.cfg_loaded && !du_get(&ui,CP_APPLY)->disabled); du_dialog_close(&ui);
    emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==2 && pending_n);
    memcpy(saved,pending,pending_n); saved_n=pending_n; missing_cfg=0; cp_settings_saved(&app,0); cp_detach(&app);
    async_save=0; open_page(CP_MOUSE); assert(app.cfg.mouse_swap); cp_detach(&app);
    defaults(); missing_cfg=1; open_page(CP_MULTIMEDIA);
    int gain=0,capture=0;
    for(unsigned k=0;k<ui.count;k++) {
        if(ui.widgets[k].kind==DU_TRACKBAR && !gain) gain=ui.widgets[k].id;
        if(ui.widgets[k].items==app.endpoint_items[1]) capture=ui.widgets[k].id;
    }
    emit(DU_EV_CHANGE,gain,30); emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(!app.cfg_loaded && !writes);
    emit(DU_EV_SELECT,capture,1); emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(app.cfg_loaded && writes==1); cp_detach(&app);
    puts("PASS missing desktop.cfg: first asynchronous creation can fail/retry; mixer-only Apply does not invent a settings file");
    defaults(); assert(cp_page_index("accwiz")==CP_ACCESS); open_page(CP_ACCESS);
    /* upd13b: the wizard shows only its own Back/Next/Cancel and applies each page at once (access.inc ac_save). */
    assert(app.preferences && app.ac_view && !du_get(&ui,CP_APPLY)); cp_detach(&app);
    puts("PASS cold Accessibility Wizard entry creates the same staged preference transaction, applied page by page");
}
static void settings_broadcast(void)
{
    static struct ciuki_settings other;
    defaults();open_page(CP_MOUSE);
    cfg_defaults(&other);other.mouse_swap=1;saved_n=cfg_format(&other,saved,sizeof(saved));
    cp_settings_changed(&app);cp_jobs_poll(&app);
    assert(app.cfg.mouse_swap && !app.settings_refresh_pending && !writes && du_get(&ui,CP_APPLY)->disabled);
    emit(DU_EV_CHANGE,1503,0);
    other.mouse_speed=9;saved_n=cfg_format(&other,saved,sizeof(saved));
    cp_settings_changed(&app);cp_jobs_poll(&app);
    assert(!app.cfg.mouse_swap && app.cfg.mouse_speed!=9 && app.settings_refresh_pending);
    emit(DU_EV_ACTIVATE,CP_APPLY,0);cp_jobs_poll(&app);
    assert(!app.cfg.mouse_swap && app.cfg.mouse_speed==9 && !app.settings_refresh_pending && writes==1);
    du_message(&ui,999,"Test","Pending dialog",DU_DLG_ICON_INFO,NULL,0,0,0);
    other.mouse_swap=1;saved_n=cfg_format(&other,saved,sizeof(saved));
    cp_settings_changed(&app);cp_jobs_poll(&app);assert(app.settings_refresh_pending && !app.cfg.mouse_swap);
    du_dialog_close(&ui);cp_jobs_poll(&app);assert(!app.settings_refresh_pending && app.cfg.mouse_swap);
    cp_detach(&app);
    defaults();open_page(CP_REGIONAL);emit(DU_EV_SELECT,1800,3);
    cfg_defaults(&other);reg_defaults(&other.regional,1);saved_n=cfg_format(&other,saved,sizeof(saved));
    cp_settings_changed(&app);cp_jobs_poll(&app);
    assert(app.regional_tab==3 && app.regional_edit.italian && !app.settings_refresh_pending && !writes);
    assert(du_get(&ui,1820+REG_TIME)->kind==DU_COMBO && du_get(&ui,1802)->disabled);
    cp_detach(&app);
    defaults();open_page(CP_INTERNET);strcpy(browser_saved.home,"https://example.org/new");
    cp_settings_changed(&app);cp_jobs_poll(&app);assert(!strcmp(app.internet.home,browser_saved.home) && !app.settings_refresh_pending && !writes);cp_detach(&app);
    defaults();open_page(CP_NETWORK);cp_jobs_poll(&app);
    strcpy(network_saved.adapters[0].config.hostname,"changed elsewhere");
    cp_settings_changed(&app);cp_jobs_poll(&app);assert(!app.settings_refresh_pending);
    cp_jobs_poll(&app);assert(!strcmp(app.network_edit.hostname,"changed elsewhere"));cp_detach(&app);
    defaults();open_page(CP_MULTIMEDIA);emit(DU_EV_SELECT,CP_SF_TABS,2);cp_jobs_poll(&app);
    synth_saved.options.gain=45;cp_settings_changed(&app);cp_jobs_poll(&app);
    assert(app.sf.options.gain==45 && !app.settings_refresh_pending && du_get(&ui,CP_APPLY)->disabled);cp_detach(&app);
    puts("PASS settings broadcast: clean sheets refresh, dirty drafts and modal dialogs defer, Apply merges, tabs and clean baseline survive");
}
static void choice_lists(void)
{
    defaults();open_page(CP_POWER);
    assert(du_get(&ui,1852)->kind==DU_COMBO && du_get(&ui,1852)->count==PP_BUILTIN);
    assert(du_get(&ui,1871)->kind==DU_COMBO && du_get(&ui,1871)->count==pp_choice_count);
    emit(DU_EV_SELECT,1852,PP_ALWAYS_ON);emit(DU_EV_SELECT,1871,4);
    assert(!writes && app.pw_cfg.active==PP_ALWAYS_ON && app.pw_cfg.schemes[PP_ALWAYS_ON].timer[PP_AC][PP_MONITOR]==300);
    emit(DU_EV_ACTIVATE,CP_APPLY,0);assert(writes==1);cp_detach(&app);
    open_page(CP_POWER);assert(app.pw_cfg.active==PP_ALWAYS_ON && du_get(&ui,1871)->value==4);
    emit(DU_EV_SELECT,1871,0);assert(cp_close(&app));cp_detach(&app);
    open_page(CP_POWER);assert(du_get(&ui,1871)->value==4);cp_detach(&app);
    defaults();open_page(CP_REGIONAL);emit(DU_EV_SELECT,1800,1);
    assert(du_get(&ui,1820+REG_DIGITS)->kind==DU_COMBO && du_get(&ui,1820+REG_GROUPING)->count==10);
    emit(DU_EV_SELECT,1820+REG_DIGITS,9);emit(DU_EV_SELECT,1820+REG_GROUPING,0);
    emit(DU_EV_SELECT,1800,3);assert(du_get(&ui,1820+REG_TIME)->kind==DU_COMBO);
    emit(DU_EV_SELECT,1820+REG_TIME,3);emit(DU_EV_SELECT,1800,4);
    assert(du_get(&ui,1820+REG_DATE)->kind==DU_COMBO && du_get(&ui,1820+REG_LONG_DATE)->kind==DU_COMBO);
    emit(DU_EV_SELECT,1820+REG_DATE,4);emit(DU_EV_ACTIVATE,1802,0);assert(writes==1);cp_detach(&app);
    open_page(CP_REGIONAL);assert(!strcmp(app.regional_edit.value[REG_DIGITS],"9") && !strcmp(app.regional_edit.value[REG_GROUPING],"0") &&
        !strcmp(app.regional_edit.value[REG_TIME],"HH:mm") && !strcmp(app.regional_edit.value[REG_DATE],"yyyy-MM-dd"));cp_detach(&app);
    static struct ciuki_settings custom;defaults();cfg_defaults(&custom);
    strcpy(custom.regional.value[REG_TIME],"HH:mm 'hours'");saved_n=cfg_format(&custom,saved,sizeof(saved));
    open_page(CP_REGIONAL);emit(DU_EV_SELECT,1800,3);
    struct du_widget *time=du_get(&ui,1820+REG_TIME);assert(time->value==(int)time->count-1 && strstr(time->items[time->value].text[0],"hours"));
    emit(DU_EV_SELECT,1820+REG_TIME,3);emit(DU_EV_SELECT,1820+REG_TIME,(int)time->count-1);
    assert(!strcmp(app.regional_edit.value[REG_TIME],"HH:mm 'hours'"));cp_detach(&app);
    puts("PASS Power/Regional lists: choices stage, Apply/reopen persists, Cancel discards, examples map to private pictures");
}
static int regional_guard_held;
static unsigned regional_guard_begins,regional_guard_ends;
static int regional_guard_begin(void *ctx,int machine)
{
    (void)ctx; assert(!machine);
    if(regional_guard_held) { errno=EBUSY; return -1; }
    regional_guard_held=1; regional_guard_begins++; return 0;
}
static void regional_guard_end(void *ctx)
{ (void)ctx; assert(regional_guard_held); regional_guard_held=0; regional_guard_ends++; }
static void regional_merge_guard(void)
{
    static struct ciuki_settings other;
    defaults(); cfg_defaults(&other); reg_copy(other.regional.value[REG_THOUSAND]," ");
    saved_n=cfg_format(&other,saved,sizeof(saved));
    open_page(CP_REGIONAL); emit(DU_EV_SELECT,1800,1);
    regional_guard_held=0; regional_guard_begins=regional_guard_ends=0;
    app.host.settings_begin=regional_guard_begin; app.host.settings_end=regional_guard_end;
    du_set_text(du_get(&ui,1820+REG_DECIMAL),",");
    cfg_defaults(&other);
    reg_copy(other.regional.value[REG_TIME],"HH:mm"); saved_n=cfg_format(&other,saved,sizeof(saved));
    emit(DU_EV_ACTIVATE,1802,0);
    assert(!writes && !app.quit && !du_get(&ui,1802)->disabled);
    assert(regional_guard_begins==1 && regional_guard_ends==1 && !regional_guard_held);
    assert(!strcmp(app.regional_edit.value[REG_DECIMAL],","));
    assert(!strcmp(app.cfg.regional.value[REG_DECIMAL],"."));
    reg_copy(other.regional.value[REG_THOUSAND]," "); saved_n=cfg_format(&other,saved,sizeof(saved));
    emit(DU_EV_ACTIVATE,1803,0);
    assert(writes==1 && app.quit && regional_guard_begins==2 && regional_guard_ends==2 && !regional_guard_held);
    assert(!strcmp(app.cfg.regional.value[REG_DECIMAL],",") && !strcmp(app.cfg.regional.value[REG_THOUSAND]," "));
    assert(!strcmp(app.cfg.regional.value[REG_TIME],"HH:mm"));
    cp_detach(&app); open_page(CP_REGIONAL);
    assert(!strcmp(app.cfg.regional.value[REG_DECIMAL],",") && !strcmp(app.cfg.regional.value[REG_THOUSAND]," "));
    assert(!strcmp(app.cfg.regional.value[REG_TIME],"HH:mm")); cp_detach(&app);
    puts("PASS Regional merge guard: conflicting symbols release exclusion, draft retries, independent fields and merged baseline persist");
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    const char *review=getenv("CIUKI_REVFIX_CASE");
    if(review) {
        if(!strcmp(review,"power")) review_power_merge();
        else if(!strcmp(review,"display")) review_display_merge();
        else if(!strcmp(review,"default")) review_commands(0);
        else if(!strcmp(review,"order")) review_commands(1);
        else assert(0);
        return 0;
    }
    review_power_merge(); review_display_merge(); review_commands(0); review_commands(1);
    regional_merge_guard(); choice_lists(); settings_broadcast(); ordinary_pages(); failure_and_async(); mouse_ballistics_preferences(); concurrent_merge(); sound_and_power(); existing_sheets(); network_and_multimedia(); audio_acknowledgements(); taskbar_clear_completion(); missing_preferences_file();
    puts("PASS fx-cpfunc preferences"); return 0;
}
