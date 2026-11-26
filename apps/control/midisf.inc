/* SoundFonts tab: bank catalogue, installation, default, effects and test.
 * MIDI schemes and external instruments live in midicustom.inc. File and
 * synth operations run on main.c's SoundFont/settings worker. */
static void sf_submit(struct cp_app *a,unsigned action,const char *path)
{
    if(a->sf_busy || a->setup_busy || !a->host.sf_begin)return;
    memset(&a->sf_request,0,sizeof(a->sf_request));
    a->sf_request.action=action;a->sf_request.system=a->sf_system;a->sf_request.options=a->sf.options;
    if(action==CP_MC_SAVE)a->sf_request.mapper=a->mc_edit;
    if(path)snprintf(a->sf_request.path,sizeof(a->sf_request.path),"%s",path);
    int e=a->host.sf_begin(a->host.ctx,&a->sf_request);
    if(!e){a->sf_busy=1;a->sf_action=action;}
    else text(a,C_STATUS,_("The SoundFont operation could not start."));
}
static void sf_confirmed_install(struct cp_app *a)
{
    if(!a->sf_confirmed || a->sf_busy)return;
    a->sf_confirmed=0; /* one attempt; a start error is reported by sf_submit */
    sf_submit(a,CP_SF_INSTALL,a->sf_pending);
    if(a->sf_busy)a->sf_pending[0]=0;
}
static const char *sf_error(int error)
{
    switch(error) {
    case -EACCES: return _("Only an administrator can change SoundFonts installed for all users.");
    case -EPERM: return _("The SoundFonts supplied with CiukiOS are system files and cannot be removed.");
    case -EEXIST: return _("A SoundFont with this file name is already installed.");
    case -ENOMEM: return _("Not enough free memory to load this SoundFont.");
    case -EFBIG: return _("This SoundFont is larger than the synthesizer accepts (192 MB).");
    case -EINVAL: return _("This file is not a valid SoundFont 2 or 3 bank.");
    case -ENOSPC: return _("Not enough disk space to install this SoundFont.");
    default: return _("SoundFont operation failed. Check access, file format and free memory.");
    }
}
static void sf_poll(struct cp_app *a)
{
    /* Rebuilding closes toolkit dialogs. Leave the result with the worker
     * until confirmation (or any other modal interaction) has finished. */
    if(a->building || a->ui->dialog.kind)return;
    sf_confirmed_install(a);
    static struct cp_sf_view result;
    if(!a->sf_busy || !a->host.sf_poll)return;
    result=a->sf;
    if(a->host.sf_poll(a->host.ctx,&result)<=0)return;
    preferences_sf_adopt(a,&result);
    a->sf_busy=0;if(a->sf.count>SF_MAX_FONTS){a->sf.count=0;a->sf.error=-EIO;}
    if(preferences_sf_finished(a)) { if(a->sf_active && a->page==CP_MULTIMEDIA) build(a); return; }
    if(a->sf_selected>=a->sf.count)a->sf_selected=0;
    if(a->sf_active && a->page==CP_MULTIMEDIA)build(a);
    if(a->sf.error)text(a,C_STATUS,a->sf_action==CP_MC_SAVE ? _("MIDI configuration could not be saved. Check names and file access.") : sf_error(a->sf.error));
    else if(a->sf_action==CP_MC_SAVE)text(a,C_STATUS,_("MIDI configuration saved. Reopen MIDI outputs to apply it."));
    else if(a->sf_action==CP_SF_INSTALL)text(a,C_STATUS,_("SoundFont installed. Select it and click Set as default to use it."));
    else if(a->sf_action==CP_SF_PLAY)text(a,C_STATUS,_("Test melody played through the CiukiOS Wavetable Synth."));
    else if(a->sf_action!=CP_SF_CATALOG)text(a,C_STATUS,_("MIDI settings saved. Changes apply without restarting."));
    sf_confirmed_install(a);
}
/* The preferred MIDI output, shared with the Audio tab (cfg.audio_preferred[2]). */
static void sf_outputs(struct cp_app *a)
{
    a->endpoint_count[2]=0;a->endpoint_selected[2]=0;
    for(unsigned i=0;i<12;i++) {
        struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=2,.index=i};
        if(!a->host.audio_endpoint || a->host.audio_endpoint(a->host.ctx,&ep))break;
        ep.name[sizeof(ep.name)-1]=0;a->endpoints[2][i]=ep;
        a->endpoint_items[2][i]=(struct du_item){.text={a->endpoints[2][i].name}};
        if(ep.selected)a->endpoint_selected[2]=i;
        a->endpoint_count[2]++;
    }
    for(unsigned i=0;i<a->endpoint_count[2];i++)
        if(a->endpoints[2][i].identity==(unsigned)a->cfg.audio_preferred[2])a->endpoint_selected[2]=i;
}
static void sf_build(struct cp_app *a)
{
    struct du_widget *w;
    if(a->sf_active==1){mc_build(a);return;}
    sf_outputs(a);
    add(a,DU_LABEL,9461,24,98,508,18,_("SoundFonts for the CiukiOS Wavetable Synth:"));
    static const char *const places[3]={N_("Current user"),N_("All users"),N_("Windows folder")};
    for(unsigned i=0;i<a->sf.count;i++) {
        const struct sf_entry *f=&a->sf.fonts[i];
        unsigned tenths=(unsigned)(((uint64_t)f->info.bytes*10u+524288u)/1048576u);
        snprintf(a->sf_details[i],sizeof(a->sf_details[i]),_("%u.%u MB"),tenths/10,tenths%10);
        snprintf(a->sf_presets[i],sizeof(a->sf_presets[i]),"%u",f->info.presets);
        a->sf_items[i]=(struct du_item){.text={f->info.name,a->sf_details[i],a->sf_presets[i],_(places[f->location<3 ? f->location : 0]),
            a->sf.active[0] && !strcmp(f->path,a->sf.active) ? _("Default") : ""}};
    }
    w=add(a,DU_LISTVIEW,CP_SF_LIST,24,118,508,76,"");w->items=a->sf_items;w->count=a->sf.count;w->active=a->sf_selected;
    list_style(w,_("SoundFont"));w->column_count=5;
    w->columns[0]=(struct du_column){_("SoundFont"),150,0};w->columns[1]=(struct du_column){_("Size"),86,0};
    w->columns[2]=(struct du_column){_("Presets"),62,0};w->columns[3]=(struct du_column){_("Installed for"),114,0};
    w->columns[4]=(struct du_column){_("Default"),82,0};
    const struct sf_entry *chosen=a->sf_selected<a->sf.count ? &a->sf.fonts[a->sf_selected] : NULL;
    int removable=chosen && !chosen->builtin && (chosen->location==SF_USER || (chosen->location==SF_SYSTEM && a->sf.admin));
    static const unsigned ids[]={CP_SF_ADD,CP_SF_REMOVE,CP_SF_DEFAULT,CP_SF_TEST};
    const char *const labels[]={_("Add SoundFont..."),_("Remove"),_("Set as default"),_("Play test")};
    int x=24;
    for(unsigned i=0;i<4;i++) {
        if(i==2)x=24;
        int width=du_label_width(labels[i])+24;if(width<100)width=100;
        w=add(a,DU_BUTTON,ids[i],x,202+(int)(i/2)*30,width,24,labels[i]);x+=width+8;
        w->disabled=a->sf_busy || a->setup_busy || !a->host.sf_begin || (i==1 && !removable) || (i==2 && !chosen);
    }
    w=add(a,DU_BUTTON,CP_SF_FULL,24,262,508,24,_("Install the full General MIDI bank from CD"));
    w->disabled=a->sf_busy || a->setup_busy || !a->sf.admin || !a->host.setup_begin;
    w=add(a,DU_CHECKBOX,CP_SF_SYSTEM,24,290,508,22,_("Install for all users (administrators only)"));
    w->value=a->sf_system;w->disabled=!a->sf.admin || a->sf_busy || a->setup_busy;
    w=add(a,DU_CHECKBOX,CP_SF_REVERB,24,314,200,22,_("Reverb"));w->value=(int)a->sf.options.reverb;w->disabled=a->sf_busy || a->setup_busy;
    w=add(a,DU_CHECKBOX,CP_SF_CHORUS,232,314,200,22,_("Chorus"));w->value=(int)a->sf.options.chorus;w->disabled=a->sf_busy || a->setup_busy;
    add(a,DU_LABEL,9462,24,346,150,20,_("Master gain:"));
    w=slider(a,CP_SF_GAIN,180,340,352,100,0);du_trackbar_set(w,0,100,0,1,10,0);w->value=(int)a->sf.options.gain;w->disabled=a->sf_busy || a->setup_busy;
}
static void sf_open(struct cp_app *a)
{a->sf_active=2;a->mm_active=a->codec_open=0;sf_submit(a,CP_SF_CATALOG,NULL);build(a);}
static int sf_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id==CP_SF_FULL_CD && e->type==DU_EV_DIALOG) {
        if(!a->sf_component)return 1;
        if(!e->index){setup_issue(a,CP_COMPONENT_ADD,"soundfont");a->sf_component=a->setup_busy;}
        else a->sf_component=0;
        return 1;
    }
    if(a->page!=CP_MULTIMEDIA)return 0;
    if(e->id==CP_SF_TABS && e->type==DU_EV_SELECT && e->index>=0 && e->index<3) {
        if(e->index){sf_open(a);a->sf_active=(unsigned)e->index;build(a);}else{a->sf_active=0;build(a);}
        return 1;
    }
    if(e->id==CP_MC_SHOW && e->type==DU_EV_ACTIVATE){sf_open(a);a->sf_active=1;build(a);return 1;}
    if(e->id==CP_SF_OPEN && e->type==DU_EV_ACTIVATE){sf_open(a);return 1;}
    if(e->id==CP_SF_CONFIRM && e->type==DU_EV_DIALOG) {
        if(!e->index && a->sf_pending[0]){a->sf_system=0;a->sf_confirmed=1;sf_poll(a);}
        else {a->sf_confirmed=0;a->sf_pending[0]=0;}
        return 1;
    }
    if(!a->sf_active)return 0;
    if(a->sf_active==1 && mc_event(a,e))return 1;
    if(e->id==CP_SF_FILE && e->type==DU_EV_DIALOG){if(!e->index && e->text[0])sf_submit(a,CP_SF_INSTALL,e->text);return 1;}
    if(e->id==CP_SF_LIST && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->sf.count){a->sf_selected=(unsigned)e->index;build(a);return 1;}
    if(e->id<CP_SF_OPEN || e->id>CP_SF_FULL)return 0;
    if(a->sf_busy || a->setup_busy)return 1;
    if(e->id==CP_SF_SYSTEM && e->type==DU_EV_CHANGE){a->sf_system=a->sf.admin && du_get(a->ui,CP_SF_SYSTEM)->value;return 1;}
    if((e->id==CP_SF_REVERB || e->id==CP_SF_CHORUS || e->id==CP_SF_GAIN) && e->type==DU_EV_CHANGE) {
        preferences_midi_baseline(a);
        a->sf.options.reverb=du_get(a->ui,CP_SF_REVERB)->value!=0;a->sf.options.chorus=du_get(a->ui,CP_SF_CHORUS)->value!=0;
        int gain=du_get(a->ui,CP_SF_GAIN)->value;a->sf.options.gain=gain<0 ? 0 : gain>100 ? 100 : (unsigned)gain;
        preferences_changed(a);return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==CP_SF_FULL) {
        if(!a->sf.admin)return 1;
        setup_issue(a,CP_COMPONENT_ADD,"soundfont");a->sf_component=a->setup_busy;
        build(a);return 1;
    }
    if(e->id==CP_SF_ADD) {
        static struct du_file_filter filter; /* the asynchronous dialog retains it */
        filter=(struct du_file_filter){_("SoundFont banks (*.sf2;*.sf3)"),"*.sf2;*.sf3"};
        const struct du_file_options o={.flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST,.title=_("Add SoundFont"),
            .folder="/",.filters=&filter,.filter_count=1,.default_ext="sf2"};
        du_file_open(a->ui,CP_SF_FILE,&o);return 1;
    }
    if(e->id==CP_SF_TEST){sf_submit(a,CP_SF_PLAY,NULL);return 1;}
    if(a->sf_selected<a->sf.count) {
        if(e->id==CP_SF_DEFAULT){sf_submit(a,CP_SF_SET,a->sf.fonts[a->sf_selected].path);return 1;}
        if(e->id==CP_SF_REMOVE){sf_submit(a,CP_SF_DELETE,a->sf.fonts[a->sf_selected].path);return 1;}
    }
    return 0;
}
/* Files' "Install SoundFont" (and opening a .sf2/.sf3): the MIDI tab, then a
 * confirmation naming the file; the bank goes to the user's own folder. */
static void sf_install_prompt(struct cp_app *a,const char *path)
{
    if(!path || !path[0] || strlen(path)>=sizeof(a->sf_pending))return;
    snprintf(a->sf_pending,sizeof(a->sf_pending),"%s",path);
    const char *leaf=strrchr(path,'/');leaf=leaf ? leaf+1 : path;
    char detail[400];
    snprintf(detail,sizeof(detail),_("Install the SoundFont \"%s\" for your user account?\nIt can then be chosen as the default bank of the CiukiOS Wavetable Synth."),leaf);
    const char *const buttons[]={_("Install"),_("Cancel")};
    du_message(a->ui,CP_SF_CONFIRM,_("Install SoundFont"),detail,DU_DLG_ICON_QUESTION,buttons,2,0,1);
}
