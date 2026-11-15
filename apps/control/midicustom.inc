/* Windows 98 MIDI schemes and the external-instrument wizard.
 * All persistence runs on the existing SoundFont worker. SPDX-License-Identifier: MIT */
enum {CP_MC_SINGLE=9500,CP_MC_CUSTOM,CP_MC_OUTPUT,CP_MC_SCHEME,CP_MC_CONFIGURE,CP_MC_NEW,
      CP_MC_DELETE,CP_MC_ADD,CP_MC_LIST,CP_MC_DIALOG,CP_MC_NAME,CP_MC_WIZARD,
      CP_MC_PORT,CP_MC_DEFINITION,CP_MC_BROWSE,CP_MC_FILE,CP_MC_SHOW,CP_MC_CHANNEL=9540};
static void sf_submit(struct cp_app *,unsigned,const char *);
static void mc_prepare(struct cp_app *a)
{
    if(!a->sf.mapper.present) {
        a->sf.mapper.single=(unsigned)a->cfg.audio_preferred[2];
        for(unsigned i=0;i<12;i++) {
            struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=CIUKI_ENDPOINT_MIDI,.index=i};
            if(!a->host.audio_endpoint || a->host.audio_endpoint(a->host.ctx,&ep))break;
            if(ep.identity==a->sf.mapper.single && !ep.source)a->sf.mapper.single=CIUKI_MIDI_SYNTH;
        }
    }
    if(!a->sf.mapper.count){a->sf.mapper.count=1;strcpy(a->sf.mapper.schemes[0].name,"Default");}
}
static void mc_choices(struct cp_app *a)
{
    a->mc_outputs=2;a->mc_detected=0;
    a->mc_ids[0]=CIUKI_MIDI_SYNTH;a->mc_ids[1]=CIUKI_MIDI_FM;
    snprintf(a->mc_labels[0],96,"%s","CiukiOS Wavetable Synth");   /* l10n-ignore: device name, the same in every language (fx-midisf) */
    snprintf(a->mc_labels[1],96,"%s",_("FM synthesizer"));
    for(unsigned i=0;i<12;i++) {
        struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=CIUKI_ENDPOINT_MIDI,.index=i};
        if(!a->host.audio_endpoint || a->host.audio_endpoint(a->host.ctx,&ep))break;
        if(!ep.source)continue;
        a->mc_detected++;unsigned n=a->mc_outputs++;a->mc_ids[n]=ep.identity;ep.name[63]=0;
        snprintf(a->mc_labels[n],96,"%s",ep.name);
    }
    for(unsigned i=0;i<a->sf.mapper.instruments && a->mc_outputs<48;i++) {
        unsigned n=a->mc_outputs++;a->mc_ids[n]=a->sf.mapper.instrument[i].endpoint;
        snprintf(a->mc_labels[n],96,"%s",a->sf.mapper.instrument[i].name);
    }
    /* A missing port stays visible and keeps its identity when editing. */
    for(unsigned i=0;i<17 && a->mc_outputs<48;i++) {
        unsigned id=i==16 ? a->sf.mapper.single : a->sf.mapper.schemes[a->sf.mapper.selected].channel[i],found=0;
        for(unsigned j=0;j<a->mc_outputs;j++)if(a->mc_ids[j]==id)found=1;
        if(!found){unsigned n=a->mc_outputs++;a->mc_ids[n]=id;snprintf(a->mc_labels[n],96,_("Unavailable device (%u)"),id);}
    }
    for(unsigned i=0;i<a->mc_outputs;i++)a->mc_devices[i]=(struct du_item){.text={a->mc_labels[i]}};
}
static unsigned mc_choice(struct cp_app *a,unsigned id)
{unsigned n=0;for(unsigned i=0;i<a->mc_outputs;i++)if(a->mc_ids[i]==id)n=i;return n;}
static void mc_submit(struct cp_app *a)
{
    preferences_midi_baseline(a);
    a->mc_edit.present=1; a->sf.mapper=a->mc_edit;
    preferences_changed(a); if(!a->ui->dialog.kind) build(a);
}
static void mc_build(struct cp_app *a)
{
    mc_prepare(a);mc_choices(a);struct mc_config *c=&a->sf.mapper;
    struct du_widget *w=add(a,DU_RADIO,CP_MC_SINGLE,24,44,508,22,_("Single instrument"));w->value=!c->custom;
    w=add(a,DU_COMBO,CP_MC_OUTPUT,44,74,488,24,"");du_combo_set(w,a->mc_devices,a->mc_outputs,mc_choice(a,c->single));w->disabled=c->custom || a->sf_busy;
    w=add(a,DU_RADIO,CP_MC_CUSTOM,24,116,508,22,_("Custom configuration"));w->value=c->custom;
    for(unsigned i=0;i<c->count;i++)a->mc_schemes[i]=(struct du_item){.text={c->schemes[i].name}};
    w=add(a,DU_COMBO,CP_MC_SCHEME,44,146,488,24,"");du_combo_set(w,a->mc_schemes,c->count,c->selected);w->disabled=!c->custom || a->sf_busy;
    const unsigned ids[]={CP_MC_CONFIGURE,CP_MC_NEW,CP_MC_DELETE};
    const char *labels[]={_("Configure..."),_("New..."),_("Delete")};int x=44;
    for(unsigned i=0;i<3;i++) {
        int width=du_label_width(labels[i])+24;if(width<100)width=100;
        w=add(a,DU_BUTTON,ids[i],x,182,width,24,labels[i]);x+=width+8;
        w->disabled=a->sf_busy || !c->custom || (i==1 && c->count==MC_SCHEMES) || (i==2 && c->count==1);
    }
    w=add(a,DU_BUTTON,CP_MC_ADD,24,232,du_label_width(_("Add New Instrument..."))+24,24,_("Add New Instrument..."));
    w->disabled=a->sf_busy || c->instruments==MC_INSTRUMENTS || !a->mc_detected;
    add(a,DU_LABEL,9518,24,274,508,18,_("External instruments (detected MIDI ports):"));
    for(unsigned i=0;i<c->instruments;i++)a->mc_instruments[i]=(struct du_item){.text={c->instrument[i].name}};
    w=add(a,DU_LISTVIEW,CP_MC_LIST,24,298,508,54,"");w->items=a->mc_instruments;w->count=c->instruments;list_style(w,_("Instrument"));
}
static int mc_accept(struct du_ui *u,int button,void *ctx)
{
    struct cp_app *a=ctx;if(button)return 0;
    struct mc_config *c=&a->mc_edit;
    char name[64];const char *text=u->dialog.items[5].text;
    if(!text[0] || strlen(text)>=sizeof(name))return 1;
    for(const unsigned char *p=(const unsigned char *)text;*p;p++)if(*p<32 || *p==127)return 1;
    snprintf(name,sizeof(name),"%s",text);
    unsigned at=c->selected;
    for(unsigned i=0;i<c->count;i++)if(i!=at && !strcasecmp(c->schemes[i].name,name))return 1;
    snprintf(c->schemes[at].name,64,"%s",name);
    mc_submit(a);return 0;
}
static void mc_config_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct cp_app *a=ctx;struct mc_scheme *scheme=&a->mc_edit.schemes[a->mc_edit.selected];
    if(e->id==CP_MC_CHANNEL && e->type==DU_EV_SELECT && e->index>=0 && e->index<16) {
        a->mc_channel=(unsigned)e->index;
        du_combo_set(&u->dialog.items[8],a->mc_devices,a->mc_outputs,mc_choice(a,scheme->channel[a->mc_channel]));
    }else if(e->id==CP_MC_OUTPUT && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->mc_outputs) {
        scheme->channel[a->mc_channel]=a->mc_ids[e->index];
        snprintf(a->mc_route_labels[a->mc_channel],96,"%s",a->mc_labels[e->index]);
    }
    u->dirty=1;
}
static void mc_configure(struct cp_app *a,int fresh)
{
    mc_prepare(a);mc_choices(a);a->mc_edit=a->sf.mapper;a->mc_new=(unsigned)fresh;
    if(fresh) {
        if(a->mc_edit.count==MC_SCHEMES)return;
        unsigned at=a->mc_edit.count++;
        a->mc_edit.schemes[at]=a->mc_edit.schemes[a->mc_edit.selected];
        a->mc_edit.selected=at;
    }
    const char *buttons[]={_("OK"),_("Cancel")};
    du_form_dialog(a->ui,CP_MC_DIALOG,_("Configure MIDI scheme"),"",552,414,buttons,2,1);
    a->ui->dialog.accept=mc_accept;a->ui->dialog.accept_ctx=a;
    du_property_control(a->ui,4,DU_LABEL,9519,(struct du_rect){18,14,80,20},_("Name:"));
    du_property_control(a->ui,5,DU_EDIT,CP_MC_NAME,(struct du_rect){104,12,426,24},fresh ? "" : a->mc_edit.schemes[a->mc_edit.selected].name);
    for(unsigned i=0;i<16;i++) {
        snprintf(a->mc_channels[i],12,"%u",i+1);
        snprintf(a->mc_route_labels[i],96,"%s",a->mc_labels[mc_choice(a,a->mc_edit.schemes[a->mc_edit.selected].channel[i])]);
        a->mc_rows[i]=(struct du_item){.text={a->mc_channels[i],a->mc_route_labels[i]}};
    }
    struct du_widget *w=du_property_control(a->ui,6,DU_LISTVIEW,CP_MC_CHANNEL,(struct du_rect){18,50,512,218},"");
    w->items=a->mc_rows;w->count=16;list_style(w,_("Channel"));w->column_count=2;
    w->columns[0]=(struct du_column){_("Channel"),80,0};w->columns[1]=(struct du_column){_("Instrument"),422,0};
    du_property_control(a->ui,7,DU_LABEL,9524,(struct du_rect){18,282,512,20},_("Instrument for the selected channel:"));
    w=du_property_control(a->ui,8,DU_COMBO,CP_MC_OUTPUT,(struct du_rect){18,308,512,24},"");
    du_combo_set(w,a->mc_devices,a->mc_outputs,mc_choice(a,a->mc_edit.schemes[a->mc_edit.selected].channel[0]));
    a->mc_channel=0;a->ui->dialog.changed=mc_config_changed;a->ui->dialog.sheet_ctx=a;
    a->ui->dialog.focus=5;
}
static void mc_wizard(struct cp_app *a);
static int mc_wizard_accept(struct du_ui *u,int button,void *ctx)
{
    struct cp_app *a=ctx;if(button) {
        if(button==1 && a->mc_wizard_step)snprintf(a->mc_definition,260,"%s",u->dialog.items[5].text);
        return 0;
    }
    if(!a->mc_wizard_step) {
        const char *name=u->dialog.items[5].text;unsigned port=2u+(unsigned)u->dialog.items[7].value;
        if(!name[0] || strlen(name)>=64 || port<2 || port>=2+a->mc_detected)return 1;
        int detected=0;
        for(unsigned i=0;i<12;i++) {
            struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=CIUKI_ENDPOINT_MIDI,.index=i};
            if(!a->host.audio_endpoint || a->host.audio_endpoint(a->host.ctx,&ep))break;
            if(ep.source && ep.identity==a->mc_ids[port])detected=1;
        }
        if(!detected)return 1;
        for(unsigned i=0;i<a->sf.mapper.instruments;i++)if(!strcasecmp(name,a->sf.mapper.instrument[i].name))return 1;
        snprintf(a->mc_wizard_name,64,"%s",name);a->mc_wizard_port=a->mc_ids[port];
    }else {
        const char *path=u->dialog.items[5].text;if(strlen(path)>=260)return 1;
        a->mc_edit=a->sf.mapper;if(a->mc_edit.instruments==MC_INSTRUMENTS)return 1;
        struct mc_instrument *in=&a->mc_edit.instrument[a->mc_edit.instruments++];
        snprintf(in->name,64,"%s",a->mc_wizard_name);in->endpoint=a->mc_wizard_port;snprintf(in->definition,260,"%s",path);
        mc_submit(a);
    }
    return 0;
}
static void mc_wizard_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct cp_app *a=ctx;
    if(e->id!=CP_MC_BROWSE || e->type!=DU_EV_ACTIVATE)return;
    const struct du_file_options o={.flags=DU_FILE_FILE_MUST_EXIST|DU_FILE_PATH_MUST_EXIST,.title=_("Instrument definition"),.folder="/"};
    snprintf(a->mc_definition,260,"%s",u->dialog.items[5].text);du_file_open(u,CP_MC_FILE,&o);
}
static void mc_wizard(struct cp_app *a)
{
    const char *buttons[]={a->mc_wizard_step ? _("Finish") : _("Next >"),a->mc_wizard_step ? _("< Back") : _("Cancel"),_("Cancel")};
    du_form_dialog(a->ui,CP_MC_WIZARD,_("Add New Instrument"),"",536,238,buttons,a->mc_wizard_step ? 3 : 2,a->mc_wizard_step ? 2 : 1);
    struct du_ui *u=a->ui;u->dialog.accept=mc_wizard_accept;u->dialog.accept_ctx=a;
    u->dialog.changed=mc_wizard_changed;u->dialog.sheet_ctx=a;
    if(!a->mc_wizard_step) {
        du_property_control(u,4,DU_LABEL,9520,(struct du_rect){18,14,496,20},_("Instrument name:"));
        du_property_control(u,5,DU_EDIT,CP_MC_NAME,(struct du_rect){18,40,496,24},a->mc_wizard_name);
        du_property_control(u,6,DU_LABEL,9521,(struct du_rect){18,82,496,20},_("Connected to MIDI port:"));
        struct du_widget *w=du_property_control(u,7,DU_COMBO,CP_MC_PORT,(struct du_rect){18,108,496,24},"");
        unsigned choice=0;for(unsigned i=0;i<a->mc_detected;i++)if(a->mc_ids[i+2]==a->mc_wizard_port)choice=i;
        du_combo_set(w,a->mc_devices+2,a->mc_detected,(int)choice);
    }else {
        du_property_control(u,4,DU_LABEL,9522,(struct du_rect){18,14,496,20},_("Instrument definition file (optional):"));
        du_property_control(u,5,DU_EDIT,CP_MC_DEFINITION,(struct du_rect){18,40,496,24},a->mc_definition);
        du_property_control(u,6,DU_BUTTON,CP_MC_BROWSE,(struct du_rect){18,80,180,24},_("Browse..."));
        du_property_control(u,7,DU_LABEL,9523,(struct du_rect){18,120,496,20},_("Leave empty for a General MIDI instrument."));
    }
    u->dialog.focus=5;
}
static int mc_event(struct cp_app *a,const struct du_event *e)
{
    if(e->id==CP_MC_FILE && e->type==DU_EV_DIALOG) {
        if(!e->index)snprintf(a->mc_definition,260,"%s",e->text);
        du_set_text(&a->ui->dialog.items[5],a->mc_definition);a->ui->dirty=1;return 1;
    }
    if(e->id==CP_MC_WIZARD && e->type==DU_EV_DIALOG) {
        if(!e->index && !a->mc_wizard_step){a->mc_wizard_step=1;mc_wizard(a);}
        else if(e->index==1 && a->mc_wizard_step){a->mc_wizard_step=0;mc_wizard(a);}
        else if(!e->index && a->mc_wizard_step)build(a);return 1;
    }
    if(e->id==CP_MC_DIALOG && e->type==DU_EV_DIALOG){build(a);return 1;}
    if(e->id<CP_MC_SINGLE || e->id>CP_MC_LIST)return 0;
    if(a->sf_busy)return 1;
    mc_prepare(a);a->mc_edit=a->sf.mapper;
    if((e->id==CP_MC_SINGLE || e->id==CP_MC_CUSTOM) && (e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE)) {
        a->mc_edit.custom=e->id==CP_MC_CUSTOM;mc_submit(a);return 1;
    }
    if(e->type==DU_EV_SELECT && e->index>=0) {
        if(e->id==CP_MC_OUTPUT && (unsigned)e->index<a->mc_outputs) {a->mc_edit.single=a->mc_ids[e->index];mc_submit(a);}
        if(e->id==CP_MC_SCHEME && (unsigned)e->index<a->mc_edit.count){a->mc_edit.selected=(unsigned)e->index;mc_submit(a);}
        return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 1;
    if(e->id==CP_MC_CONFIGURE || e->id==CP_MC_NEW)mc_configure(a,e->id==CP_MC_NEW);
    if(e->id==CP_MC_DELETE && a->mc_edit.count>1) {
        unsigned n=a->mc_edit.selected;
        for(unsigned i=n+1;i<a->mc_edit.count;i++)a->mc_edit.schemes[i-1]=a->mc_edit.schemes[i];
        a->mc_edit.count--;a->mc_edit.selected=0;mc_submit(a);
    }
    if(e->id==CP_MC_ADD && a->mc_detected){a->mc_wizard_step=0;a->mc_definition[0]=a->mc_wizard_name[0]=0;a->mc_wizard_port=0;mc_wizard(a);}
    return 1;
}
