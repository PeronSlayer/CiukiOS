/* Native Multimedia Advanced codec inventory and operations.
 * SPDX-License-Identifier: MIT */
enum { C_CODEC_LIST=9400,C_CODEC_PROPERTIES,C_CODEC_CONFIGURE,C_CODEC_INSTALL,
       C_CODEC_REMOVE,C_CODEC_REFRESH,C_CODEC_BACK,D_CODEC_KIND,D_CODEC_HANDLER,
       D_CODEC_FILE,D_CODEC_REMOVE,D_CODEC_PROPERTIES };
static const char *codec_error(unsigned e){
    switch(e){case CPC_RESTORE_FAILED:return _("The codec change failed and its registration could not be restored.");
    case 13:return _("Some multimedia registrations are malformed.");
    case 5:return _("Access to the Windows codec registration was denied.");
    case 2:return _("This codec registration no longer exists. Refresh the list.");
    case 50:return _("This codec does not provide a configuration dialog.");
    case 87:return _("The codec name, handler or request is invalid.");
    case 183:return _("A codec with this video handler is already installed.");
    case 193:return _("The selected module is not a compatible multimedia codec.");
    case 234:return _("The installed-codec list exceeds its 48-entry capacity.");
    case 1223:return _("The codec driver cancelled the change.");
    default:return _("The codec operation could not finish.");}
}
static void codec_submit(struct cp_app *a,unsigned operation){
    if(a->codec_busy)return;
    struct cpc_request q={.version=1,.operation=operation,.serial=++a->codec_serial};
    if(operation==CPC_CONFIGURE || operation==CPC_REMOVE){
        if(a->codec_selected>=a->codec_catalog.count)return;
        const struct cpc_row *v=&a->codec_catalog.rows[a->codec_selected];q.kind=v->kind;q.handler=v->handler;q.identity=v->identity;q.flags=v->flags;
    }
    int e=a->host.codec_begin?a->host.codec_begin(a->host.ctx,&q):-ENOSYS;
    a->codec_busy=!e;a->codec_action=operation;
    snprintf(a->codec_note,sizeof(a->codec_note),"%s",e?_("The multimedia codec service is unavailable."):operation==CPC_LIST?_("Reading installed codecs..."):operation==CPC_CONFIGURE?_("Use the codec's configuration window to continue."):_("Updating the Windows codec registration..."));
    if(a->page==CP_MULTIMEDIA && a->codec_open)build(a);
}
static void codec_poll(struct cp_app *a){
    /* build() calls cp_tick; result adoption and deferred refresh belong to
     * the outer UI turn, after the widget replacement has completed. */
    if(a->building)return;
    if(!a->codec_busy){if(a->codec_refresh_needed){a->codec_refresh_needed=0;codec_submit(a,CPC_LIST);}return;}
    if(!a->host.codec_poll)return;
    struct cpc_result *r=&a->codec_next;if(!a->host.codec_poll(a->host.ctx,r))return;
    unsigned action=a->codec_action;a->codec_busy=0;
    if(r->count>CPC_MAX){r->count=0;r->error=87;}
    if(action==CPC_LIST){
        a->codec_catalog=*r;if(a->codec_selected>=r->count)a->codec_selected=0;
        for(unsigned i=0;i<r->count;i++){
            struct cpc_row *v=&a->codec_catalog.rows[i];
            v->alias[sizeof(v->alias)-1]=0;v->name[sizeof(v->name)-1]=0;v->path[sizeof(v->path)-1]=0;
            snprintf(a->codec_labels[i],sizeof(a->codec_labels[i]),"%s%s",v->name[0]?v->name:v->alias,(v->flags&CPC_BROKEN)?_(" (unavailable)"):"");
            a->codec_items[i]=(struct du_item){.text={a->codec_labels[i],v->kind==CPC_AUDIO?_("Audio"):_("Video"),(v->flags&CPC_BUILTIN)?_("System"):v->alias}};
        }
        if(r->error)snprintf(a->codec_note,sizeof(a->codec_note),"%s",codec_error(r->error));
        else snprintf(a->codec_note,sizeof(a->codec_note),P_("%u installed codecs. Select a codec to view its properties.","%u installed codecs. Select a codec to view its properties.",r->count),r->count);
    }else{
        if(r->error)snprintf(a->codec_note,sizeof(a->codec_note),"%s",codec_error(r->error));
        else snprintf(a->codec_note,sizeof(a->codec_note),"%s",(r->flags&CPC_RESTART)?_("The codec driver requests a restart to finish the change."):action==CPC_CONFIGURE?_("Codec configuration finished."):_("Codec registration updated. Applications opened next use the new registration."));
        a->codec_refresh_needed=!r->error;
        if(a->page==CP_MULTIMEDIA && a->codec_open){
            build(a);
            du_message(a->ui,D_CODEC_PROPERTIES,_("Multimedia Codecs"),a->codec_note,r->error?DU_DLG_ICON_ERROR:DU_DLG_ICON_INFO,NULL,0,0,0);
        }
        return;
    }
    if(a->page==CP_MULTIMEDIA && a->codec_open)build(a);
}
static void codec_build(struct cp_app *a){
    for(unsigned i=0;i<a->codec_catalog.count;i++)a->codec_items[i].selected=i==a->codec_selected;
    add(a,DU_LABEL,1800,24,44,500,20,_("Installed multimedia codecs"));
    struct du_widget *w=add(a,DU_LISTVIEW,C_CODEC_LIST,24,70,500,208,"");
    w->items=a->codec_items;w->count=a->codec_catalog.count;w->active=a->codec_selected;w->disabled=a->codec_busy;
    list_style(w,_("Codec"));w->column_count=3;w->columns[0]=(struct du_column){_("Codec"),260,0};w->columns[1]=(struct du_column){_("Type"),60,0};w->columns[2]=(struct du_column){_("Registration"),158,0};du_list_ensure(w,w->active);
    int selected=a->codec_selected<a->codec_catalog.count;
    unsigned flags=selected?a->codec_catalog.rows[a->codec_selected].flags:0;
    add(a,DU_BUTTON,C_CODEC_PROPERTIES,24,290,96,26,_("Properties"))->disabled=a->codec_busy || !selected;
    add(a,DU_BUTTON,C_CODEC_CONFIGURE,126,290,96,26,_("Configure..."))->disabled=a->codec_busy || !selected || !(flags&CPC_CONFIGURABLE);
    add(a,DU_BUTTON,C_CODEC_INSTALL,228,290,96,26,_("Install..."))->disabled=a->codec_busy;
    add(a,DU_BUTTON,C_CODEC_REMOVE,330,290,96,26,_("Remove..."))->disabled=a->codec_busy || !selected || (flags&CPC_BUILTIN);
    add(a,DU_BUTTON,C_CODEC_REFRESH,432,290,92,26,_("Refresh"))->disabled=a->codec_busy;
    add(a,DU_LABEL,1810,24,326,500,32,a->codec_note);
    add(a,DU_BUTTON,C_CODEC_BACK,412,42,112,26,_("Back"));
}
static void codec_properties(struct cp_app *a){
    if(a->codec_selected>=a->codec_catalog.count)return;
    struct cpc_row *v=&a->codec_catalog.rows[a->codec_selected];char message[512];
    snprintf(message,sizeof(message),_("%s\nType: %s compression\nRegistration: %s\nModule%s: %s\n%s"),v->name,v->kind==CPC_AUDIO?_("Audio"):_("Video"),(v->flags&CPC_BUILTIN)?_("System codec"):v->alias,(v->flags&CPC_TRUNCATED)?_(" (display shortened)"):"",v->path,(v->flags&CPC_BROKEN)?_("The registered module could not be opened."):(v->flags&CPC_BUILTIN)?_("This codec is included with the system."):(v->flags&CPC_CONFIGURABLE)?_("Choose Configure to open the driver's own settings."):_("This driver does not provide a configuration dialog."));
    du_message(a->ui,D_CODEC_PROPERTIES,_("Codec properties"),message,DU_DLG_ICON_INFO,NULL,0,0,0);
}
static int codec_event(struct cp_app *a,const struct du_event *e){
    struct du_ui *u=a->ui;
    if(e->id<C_CODEC_LIST || e->id>D_CODEC_PROPERTIES)return 0;
    if(a->page!=CP_MULTIMEDIA || !a->codec_open)return 1;
    switch(e->id){
    case C_CODEC_BACK:if(e->type==DU_EV_ACTIVATE){a->codec_open=0;build(a);}break;
    case C_CODEC_LIST:
        if(e->type==DU_EV_SELECT || e->type==DU_EV_ACTIVATE || e->type==DU_EV_OPEN){if(e->index>=0 && (unsigned)e->index<a->codec_catalog.count)a->codec_selected=(unsigned)e->index;if(e->type==DU_EV_ACTIVATE || e->type==DU_EV_OPEN)codec_properties(a);else build(a);}break;
    case C_CODEC_PROPERTIES:if(e->type==DU_EV_ACTIVATE)codec_properties(a);break;
    case C_CODEC_CONFIGURE:if(e->type==DU_EV_ACTIVATE)codec_submit(a,CPC_CONFIGURE);break;
    case C_CODEC_REFRESH:if(e->type==DU_EV_ACTIVATE)codec_submit(a,CPC_LIST);break;
    case C_CODEC_INSTALL:
        if(e->type==DU_EV_ACTIVATE && !a->codec_busy){const char *const buttons[]={_("Audio"),_("Video"),_("Cancel")};du_message(u,D_CODEC_KIND,_("Install multimedia codec"),_("Choose the codec type. Select its 32-bit Windows codec module next. The module stays at the selected location."),DU_DLG_ICON_INFO,buttons,3,2,2);}break;
    case D_CODEC_KIND:
        if(e->type==DU_EV_DIALOG && e->index>=0 && e->index<2){a->codec_install_kind=e->index==0?CPC_AUDIO:CPC_VIDEO;a->codec_install_handler=0;if(e->index==1)du_input_box(u,D_CODEC_HANDLER,_("Video codec handler"),_("Type the four-character video handler (FourCC):"),"");else du_file_dialog(u,D_CODEC_FILE,0,_("Choose an audio codec (.acm, .drv or .dll)"),"/System/Win32","",NULL,NULL);}break;
    case D_CODEC_HANDLER:
        if(e->type==DU_EV_DIALOG && !e->index){
            uint32_t h=0;int valid=e->text && strlen(e->text)==4;
            if(valid)for(unsigned i=0;i<4;i++){unsigned c=(unsigned char)e->text[i];if(c<33 || c>126 || c=='/' || c=='\\')valid=0;h|=c<<(8*i);}
            if(valid){a->codec_install_handler=h;du_file_dialog(u,D_CODEC_FILE,0,_("Choose a video codec (.dll or .drv)"),"/System/Win32","",NULL,NULL);}
            else{snprintf(a->codec_note,sizeof(a->codec_note),_("A video handler contains exactly four printable characters."));build(a);}
        }break;
    case D_CODEC_FILE:
        if(e->type==DU_EV_DIALOG && !e->index && e->text && e->text[0] && !a->codec_busy){
            struct cpc_request q={.version=1,.operation=CPC_INSTALL,.serial=++a->codec_serial,.kind=a->codec_install_kind,.handler=a->codec_install_handler};
            if(strlen(e->text)>=sizeof(q.text)){snprintf(a->codec_note,sizeof(a->codec_note),_("The module path is too long (maximum 259 characters)."));build(a);break;}
            snprintf(q.text,sizeof(q.text),"%s",e->text);int error=a->host.codec_begin?a->host.codec_begin(a->host.ctx,&q):-ENOSYS;
            a->codec_action=CPC_INSTALL;a->codec_busy=!error;snprintf(a->codec_note,sizeof(a->codec_note),"%s",error?_("The multimedia codec service is unavailable."):_("Installing the selected codec..."));build(a);
        }break;
    case C_CODEC_REMOVE:
        if(e->type==DU_EV_ACTIVATE && !a->codec_busy && a->codec_selected<a->codec_catalog.count && !(a->codec_catalog.rows[a->codec_selected].flags&CPC_BUILTIN)){const char *const buttons[]={_("Remove"),_("Cancel")};du_message(u,D_CODEC_REMOVE,_("Remove codec"),_("Remove this codec's Windows registration? Its module file will be kept. Applications already using it must be restarted."),DU_DLG_ICON_QUESTION,buttons,2,1,1);}break;
    case D_CODEC_REMOVE:if(e->type==DU_EV_DIALOG && !e->index)codec_submit(a,CPC_REMOVE);break;
    default:break;
    }return 1;
}
