static const struct ciuki_audio_endpoint *mm_endpoint(struct cp_app *a,unsigned index)
{
    for(unsigned role=0;role<3;role++) {if(index<a->endpoint_count[role])return &a->endpoints[role][index];index-=a->endpoint_count[role];}return NULL;
}
static void mm_controllers(struct cp_app *a)
{
    const char *const roles[]={_("Playback"),_("Recording"),"MIDI"};unsigned count=0;
    add(a,DU_BUTTON,CP_MM_BACK,24,44,du_label_width(_("Sounds and Audio Devices"))+24,24,_("Sounds and Audio Devices"));
    add(a,DU_LABEL,9380,24,84,508,18,_("Available multimedia controllers and devices"));
    for(unsigned role=0;role<3;role++) {
        a->endpoint_count[role]=0;
        for(unsigned i=0;i<4;i++) {struct ciuki_audio_endpoint ep={.version=1,.size=sizeof(ep),.role=role,.index=i};
            if(!a->host.audio_endpoint || a->host.audio_endpoint(a->host.ctx,&ep))break;
            ep.name[sizeof(ep.name)-1]=0;a->endpoints[role][i]=ep;a->endpoint_count[role]++;
            a->mm_items[count++]=(struct du_item){.text={a->endpoints[role][i].name,roles[role]}};
        }
    }
    if(a->mm_selected>=count)a->mm_selected=0;
    struct du_widget *list=add(a,DU_LISTVIEW,CP_MM_LIST,24,112,508,168,"");list->items=a->mm_items;list->count=count;list->active=a->mm_selected;
    list_style(list,_("Device"));list->column_count=2;list->columns[0]=(struct du_column){_("Device"),348,0};list->columns[1]=(struct du_column){_("Function"),136,0};
    add(a,DU_BUTTON,CP_MM_PROPERTIES,24,298,152,24,_("Properties..."))->disabled=!count;
    add(a,DU_BUTTON,C_MM_HARDWARE,188,298,164,24,_("Device Manager..."));
    add(a,DU_BUTTON,CP_MM_REFRESH,364,298,168,24,_("Refresh"));
    add(a,DU_BUTTON,CP_MM_OPEN,24,338,180,24,_("Audio / video codecs..."));
}
/* Multimedia Advanced: actual installed codec modules and driver properties. */
static void mm_begin(struct cp_app *a,const char *path)
{
    if(a->mm_busy || !a->host.mm_begin)return;
    int e=a->host.mm_begin(a->host.ctx,path);if(!e)a->mm_busy=1;else text(a,C_STATUS,_("The multimedia driver service could not start."));
}
static void mm_poll(struct cp_app *a)
{
    if(!a->mm_busy || !a->host.mm_poll || a->host.mm_poll(a->host.ctx,&a->mm)<=0)return;
    a->mm_busy=0;if(a->mm.count>CP_MM_CODECS) {memset(&a->mm,0,sizeof(a->mm));a->mm.error=-EIO;}
    if(a->mm_selected>=a->mm.count)a->mm_selected=0;if(a->mm_active)build(a);
    if(a->mm.error)text(a,C_STATUS,_("Multimedia driver operation failed. Refresh or check the selected driver."));
}
static void mm_build(struct cp_app *a)
{
    if(a->mm_active==2) {mm_controllers(a);return;}
    add(a,DU_BUTTON,CP_MM_BACK,24,44,du_label_width(_("Sounds and Audio Devices"))+24,24,_("Sounds and Audio Devices"));
    add(a,DU_LABEL,9380,24,84,508,18,_("Installed multimedia codec and driver modules"));
    for(unsigned i=0;i<a->mm.count;i++)a->mm_items[i]=(struct du_item){.text={a->mm.codecs[i].name,a->mm.codecs[i].builtin ? _("System driver") : _("Installed driver")}};
    struct du_widget *list=add(a,DU_LISTVIEW,CP_MM_LIST,24,112,508,168,"");list->items=a->mm_items;list->count=a->mm.count;list->active=a->mm_selected;
    list_style(list,_("Codec / driver"));list->column_count=2;list->columns[0]=(struct du_column){_("Codec / driver"),300,0};list->columns[1]=(struct du_column){_("Provider"),184,0};
    add(a,DU_BUTTON,CP_MM_PROPERTIES,24,298,152,24,_("Properties..."))->disabled=!a->mm.count;
    add(a,DU_BUTTON,CP_MM_CONFIGURE,188,298,164,24,_("Configure..."))->disabled=!a->mm.count || !a->host.mm_begin;
    add(a,DU_BUTTON,CP_MM_REFRESH,364,298,168,24,_("Refresh"))->disabled=!a->host.mm_begin;
    add(a,DU_BUTTON,CP_MM_INSTALL,24,338,180,24,_("Install codec..."))->disabled=!a->host.program_install;
    add(a,DU_BUTTON,CP_MM_CONTROLLERS,364,338,168,24,_("Controllers..."));
    if(a->mm_busy)for(unsigned i=0;i<a->ui->count;i++)if(a->ui->widgets[i].id>=CP_MM_BACK && a->ui->widgets[i].id<=CP_MM_REFRESH)a->ui->widgets[i].disabled=1;
}
static int mm_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_MULTIMEDIA)return 0;
    if(e->id==CP_MM_CONTROLLERS && e->type==DU_EV_ACTIVATE && !a->mm_busy) {a->mm_active=2;a->mm_selected=0;build(a);return 1;}
    if(e->id==CP_MM_OPEN && e->type==DU_EV_ACTIVATE) {a->mm_active=1;build(a);mm_begin(a,NULL);return 1;}
    if(e->id==CP_MM_INSTALL_PATH && e->type==DU_EV_DIALOG) {
        if(e->index==0 && e->text[0]) {int error=a->host.program_install ? a->host.program_install(a->host.ctx,e->text) : -ENOSYS;text(a,C_STATUS,error && error!=-EINPROGRESS ? _("The codec installer could not be started.") : _("Installer started. Refresh codecs after it finishes."));}return 1;
    }
    if(!a->mm_active)return 0;
    if(e->id==CP_MM_LIST && e->type==DU_EV_SELECT && e->index>=0 && (a->mm_active==2 ? mm_endpoint(a,(unsigned)e->index)!=NULL : (unsigned)e->index<a->mm.count)) {a->mm_selected=(unsigned)e->index;return 1;}
    if(e->type!=DU_EV_ACTIVATE)return 0;if(a->mm_busy)return e->id>=CP_MM_BACK && e->id<=CP_MM_INSTALL_PATH;
    if(e->id==CP_MM_BACK) {a->mm_active=0;build(a);return 1;}
    if(e->id==CP_MM_REFRESH) {if(a->mm_active==2)build(a);else mm_begin(a,NULL);return 1;}
    if(e->id==CP_MM_PROPERTIES && a->mm_active==2) {
        const struct ciuki_audio_endpoint *ep=mm_endpoint(a,a->mm_selected);if(!ep)return 1;char detail[280];
        snprintf(detail,sizeof(detail),_("%s\nDevice identity: %u\n%s\n%s\nUse Device Manager for driver and resource properties."),ep->name,ep->identity,ep->selected ? _("Preferred device for its function") : _("Available device"),ep->flags&CIUKI_ENDPOINT_GAIN ? _("Hardware gain control available") : _("No hardware gain control"));
        du_message(a->ui,9382,_("Multimedia device properties"),detail,DU_DLG_ICON_INFO,NULL,0,0,0);return 1;
    }
    if(e->id==CP_MM_INSTALL) {du_file_dialog(a->ui,CP_MM_INSTALL_PATH,0,_("Install multimedia driver"),"/","",NULL,NULL);return 1;}
    if(e->id==CP_MM_CONFIGURE && a->mm.count) {mm_begin(a,a->mm.codecs[a->mm_selected].path);return 1;}
    if(e->id==CP_MM_PROPERTIES && a->mm.count) {
        const struct cp_mm_codec *c=&a->mm.codecs[a->mm_selected];char detail[512];
        snprintf(detail,sizeof(detail),_("%s\n%s\nFile size: %u bytes\nMapped image: %u bytes\nFormat: Intel i386 PE32; DriverProc export verified.\nConfigure opens this driver's own property dialog.\nRemove a third-party package with Add/Remove Programs."),c->name,c->path,c->bytes,c->image_bytes);
        du_message(a->ui,9382,_("Multimedia driver properties"),detail,DU_DLG_ICON_INFO,NULL,0,0,0);return 1;
    }
    return 0;
}
