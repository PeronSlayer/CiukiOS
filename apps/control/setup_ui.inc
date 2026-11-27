/* CiukiOS Setup UI; all storage work runs behind the job boundary.
 * SPDX-License-Identifier: MIT */
static int setup_admin(struct cp_app *a)
{ return a->host.self_admin && a->host.self_admin(a->host.ctx); }
static void setup_issue(struct cp_app *a,int action,const char *id)
{
    int e=a->host.setup_begin ? a->host.setup_begin(a->host.ctx,action,id) : -ENOSYS;
    if (e) { a->setup_todo=0; text(a,C_STATUS,e==-EPERM ? _("You must be an administrator to change this setting.") : _("Component operation could not start. Refresh and try again.")); return; }
    a->setup_busy=1; a->setup.progress=0;
    for (unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *w=&a->ui->widgets[i];
        if (w->id==CP_SETUP_TABS || w->id==CP_SETUP_CREATE || w->id==CP_SETUP_APPLY || w->id==CP_SETUP_REFRESH || w->id==CP_SETUP_PREV || w->id==CP_SETUP_NEXT ||
            (w->id>=CP_SETUP_CHECK && w->id<CP_SETUP_CHECK+(int)CP_COMPONENT_MAX) ||
            (w->id>=CP_SETUP_DETAILS && w->id<CP_SETUP_DETAILS+(int)CP_COMPONENT_MAX)) {
            w->disabled=1; du_invalidate(a->ui,w->box);
        }
    }
    text(a,C_STATUS,action<0 ? _("Reading installed components...") : action==2 ? _("Creating startup disk...") : _("Updating components..."));
}
static void setup_next(struct cp_app *a)
{
    if (!a->setup_todo) return;
    unsigned i=0;
    for (; i<(unsigned)a->setup.count; i++) if (a->setup_todo&(1u<<i)) {
        unsigned blocked=0;
        if (a->setup_wanted&(1u<<i)) blocked=a->setup.rows[i].requires&a->setup_todo;
        else for (unsigned j=0;j<(unsigned)a->setup.count;j++)
            if ((a->setup_todo&(1u<<j)) && !(a->setup_wanted&(1u<<j)) && (a->setup.rows[j].requires&(1u<<i))) blocked=1;
        if (!blocked) break;
    }
    if (i==(unsigned)a->setup.count) { a->setup_todo=0; text(a,C_STATUS,_("Invalid component dependencies. Refresh and try again.")); return; }
    a->setup_current=i;
    setup_issue(a,!!(a->setup_wanted&(1u<<i)),a->setup.rows[i].id);
}
static void setup_poll(struct cp_app *a)
{
    if (!a->setup_busy || !a->host.setup_poll) return;
    if (!a->host.setup_poll(a->host.ctx,&a->setup)) {
        struct du_widget *p=du_get(a->ui,CP_SETUP_PROGRESS);
        if (p && p->value!=(int)a->setup.progress) { p->value=(int)a->setup.progress; du_invalidate(a->ui,p->box); }
        return;
    }
    a->setup_busy=0; a->setup_loaded=1;
    if (a->setup.count<0 || a->setup.count>(int)CP_COMPONENT_MAX) a->setup.count=0;
    if(a->sf_component) {
        int error=a->setup.error;
        if(a->page==CP_MULTIMEDIA)build(a);
        if(error==CP_COMPONENT_NO_CD || error==CP_COMPONENT_WRONG_CD) {
            const char *const buttons[]={_("Retry"),_("Cancel")};
            du_message(a->ui,CP_SF_FULL_CD,_("CiukiOS Setup"),error==CP_COMPONENT_WRONG_CD ? _("This CD belongs to another build. Insert the matching CiukiOS Setup CD, then choose Retry.") : _("Insert the CiukiOS Setup CD, then choose Retry."),DU_DLG_ICON_INFO,buttons,2,0,1);
        }else {
            a->sf_component=0;
            text(a,C_STATUS,error ? sf_error(error) : _("Full General MIDI bank installed. Select it and click Set as default to use it."));
            sf_submit(a,CP_SF_CATALOG,NULL);
        }
        if(a->close_pending && !a->setup_busy)cp_close(a);
        return;
    }
    if (a->setup.action<0) {
        a->setup_wanted=0;
        for (int i=0;i<a->setup.count;i++) {
            struct cp_component *r=&a->setup.rows[i];
            if (r->retry_action ? r->retry_action==2 : r->present!=0) a->setup_wanted|=1u<<i;
        }
    }
    if(a->setup.action==2) {
        a->setup_loaded=0;
        if(a->page==CP_UNINSTALL)build(a);
        text(a,C_STATUS,a->setup.error ? _("Startup disk could not be created. Check the disk and retry.") : _("Startup disk created and verified."));
        if(a->setup.error) {
            char message[256];snprintf(message,sizeof(message),_("Cannot create the startup disk (%s). Insert a writable floppy in drive A: and choose Create Disk to retry."),ciuki_strerror(-a->setup.error));
            du_message(a->ui,CP_SETUP_CREATE,_("Startup Disk"),message,DU_DLG_ICON_WARNING,NULL,0,0,0);
        }
        if(a->close_pending)cp_close(a);return;
    }
    int error=a->setup.error;
    if (!error) {
        a->setup_todo&=~(1u<<a->setup_current);
        if (a->host.programs_changed && a->setup.action>=0) a->host.programs_changed(a->host.ctx);
    }
    if (a->page==CP_UNINSTALL) build(a);
    if (error==CP_COMPONENT_NO_CD || error==CP_COMPONENT_WRONG_CD) {
        const char *const buttons[]={_("Retry"),_("Cancel")};
        du_message(a->ui,CP_SETUP_CD,_("CiukiOS Setup"),error==CP_COMPONENT_WRONG_CD ? _("This CD belongs to another build. Insert the matching CiukiOS Setup CD, then choose Retry.") : _("Insert the CiukiOS Setup CD, then choose Retry."),DU_DLG_ICON_INFO,buttons,2,0,1);
    } else if (error) {
        a->setup_todo=0;
        char message[160]; snprintf(message,sizeof(message),_("Component operation incomplete: %s. Refresh to inspect installed files."),ciuki_strerror(-error));
        text(a,C_STATUS,message);
    } else if (a->setup_todo) setup_next(a);
    else text(a,C_STATUS,a->setup.action<0 ? _("Select the components to install or remove.") : _("Components updated."));
    if (a->close_pending && !a->setup_busy) cp_close(a);
}
static int setup_event(struct cp_app *a,const struct du_event *e)
{
    if (a->page!=CP_UNINSTALL) return 0;
    if (a->setup_busy && e->type!=DU_EV_TICK) {
        if (e->id==C_CLOSE || (e->type==DU_EV_KEY && e->key==DU_KEY_ESC)) cp_close(a);
        return 1;
    }
    if (e->id==CP_SETUP_TABS && e->type==DU_EV_SELECT && e->index>=0 && e->index<3) {
        a->setup_tab=(unsigned)e->index; build(a); return 1;
    }
    if (e->id==CP_SETUP_CD && e->type==DU_EV_DIALOG) {
        if (!e->index) setup_next(a);
        else { a->setup_todo=0; text(a,C_STATUS,_("Component changes cancelled. Choose Apply to try again.")); }
        return 1;
    }
    if (e->id==CP_SETUP_CONFIRM && e->type==DU_EV_DIALOG) {
        if (!e->index && setup_admin(a)) a->setup_wanted=a->setup_pending;
        build(a); return 1;
    }
    if(e->id==CP_SETUP_CREATE && e->type==DU_EV_ACTIVATE && a->setup_tab==2) {
        if(!setup_admin(a)) { text(a,C_STATUS,_("You must be an administrator to create a startup disk."));return 1; }
        const char *const buttons[]={_("Create Disk"),_("Cancel")};
        du_message(a->ui,CP_SETUP_CREATE,_("Startup Disk"),_("Insert a floppy disk in drive A:. All files on that disk will be erased. Continue?"),DU_DLG_ICON_WARNING,buttons,2,1,1);
        return 1;
    }
    if(e->id==CP_SETUP_CREATE && e->type==DU_EV_DIALOG) {
        if(!e->index && setup_admin(a))setup_issue(a,2,"");return 1;
    }
    if (a->setup_tab!=1) return 0;
    if (e->id>=CP_SETUP_CHECK && e->id<CP_SETUP_CHECK+(int)CP_COMPONENT_MAX && e->type==DU_EV_CHANGE) {
        unsigned i=(unsigned)(e->id-CP_SETUP_CHECK);
        if (i<(unsigned)a->setup.count && a->setup.rows[i].required) {   /* fx-sshchk decision 1 */
            du_get(a->ui,CP_SETUP_CHECK+(int)i)->value=1;
            text(a,C_STATUS,_("Protected components cannot be removed."));
            return 1;
        }
        if (i<(unsigned)a->setup.count && setup_admin(a)) {
            unsigned next=e->index ? a->setup_wanted|(1u<<i) : a->setup_wanted&~(1u<<i);
            for (unsigned pass=0;pass<(unsigned)a->setup.count;pass++)
                for (unsigned j=0;j<(unsigned)a->setup.count;j++) {
                    if (e->index && (next&(1u<<j))) next|=a->setup.rows[j].requires;
                    else if (!e->index && (next&(1u<<j)) && (a->setup.rows[j].requires&~next)) next&=~(1u<<j);
                }
            unsigned others=(next^a->setup_wanted)&~(1u<<i);
            if (others || (!e->index && *a->setup.rows[i].warning)) {
                char message[1024]; size_t at=0;
                int n=snprintf(message,sizeof(message),"%s%s",!e->index ? a->setup.rows[i].warning : "",others ? (e->index ? _(" Required components will also be selected: ") : _(" Dependent components will also be removed: ")) : "");
                if (n>0) at=(size_t)n;
                for (unsigned j=0;j<(unsigned)a->setup.count && at<sizeof(message)-1;j++) if (others&(1u<<j)) {
                    n=snprintf(message+at,sizeof(message)-at,"%s; ",a->setup.rows[j].title);
                    if (n>0) at+=(size_t)n<sizeof(message)-at ? (size_t)n : sizeof(message)-at-1;
                }
                a->setup_pending=next;
                const char *const buttons[]={_("Continue"),_("Cancel")};
                du_message(a->ui,CP_SETUP_CONFIRM,_("CiukiOS Setup"),message,DU_DLG_ICON_INFO,buttons,2,1,1);
                du_get(a->ui,CP_SETUP_CHECK+(int)i)->value=!!(a->setup_wanted&(1u<<i));
            } else a->setup_wanted=next;
            text(a,C_STATUS,a->setup.rows[i].description);
        }
        return 1;
    }
    if (e->id>=CP_SETUP_DETAILS && e->id<CP_SETUP_DETAILS+(int)CP_COMPONENT_MAX && e->type==DU_EV_ACTIVATE) {
        unsigned i=(unsigned)(e->id-CP_SETUP_DETAILS);
        if (i<(unsigned)a->setup.count) {
            struct cp_component *r=&a->setup.rows[i]; char message[512];
            snprintf(message,sizeof(message),_("%s\n\n%u of %u files installed; %llu KB.\n\n%s"),r->title,r->present,r->files,(unsigned long long)((r->bytes+1023)/1024),r->description);
            du_message(a->ui,CP_SETUP_DETAILS,r->title,message,DU_DLG_ICON_INFO,NULL,0,0,0);
        }
        return 1;
    }
    if (e->type!=DU_EV_ACTIVATE) return 0;
    if (e->id==CP_SETUP_APPLY) {
        if (!setup_admin(a)) { text(a,C_STATUS,_("You must be an administrator to change this setting.")); return 1; }
        a->setup_todo=0;
        for (int i=0;i<a->setup.count;i++) {
            struct cp_component *r=&a->setup.rows[i]; int wanted=!!(a->setup_wanted&(1u<<i));
            if (r->pending || (wanted ? r->present!=r->files : r->present!=0)) a->setup_todo|=1u<<i;
        }
        setup_next(a); return 1;
    }
    if (e->id==CP_SETUP_REFRESH) { setup_issue(a,-1,""); return 1; }
    if (e->id==CP_SETUP_PREV || e->id==CP_SETUP_NEXT) {
        if (e->id==CP_SETUP_PREV && a->setup_page) a->setup_page--;
        if (e->id==CP_SETUP_NEXT && (a->setup_page+1)*6<(unsigned)a->setup.count) a->setup_page++;
        build(a); return 1;
    }
    return 0;
}
static void setup_tabs(struct cp_app *a)
{
    const char *const names[]={_("Install/Uninstall"),_("CiukiOS Setup"),_("Startup Disk")};
    for (unsigned i=0;i<3;i++) a->setup_tabs[i]=(struct du_item){.text={names[i]},.selected=a->setup_tab==i};
    struct du_widget *tabs=du_get(a->ui,C_TABS);
    tabs->id=CP_SETUP_TABS; tabs->items=a->setup_tabs; tabs->count=3; tabs->active=a->setup_tab; tabs->disabled=a->setup_busy;
}
static void setup_sync(struct cp_app *a)
{
    if(a->page!=CP_UNINSTALL || a->setup_tab!=1) return;
    int pending=0;
    for(int i=0;i<a->setup.count;i++) {
        const struct cp_component *r=&a->setup.rows[i]; int wanted=!!(a->setup_wanted&(1u<<i));
        pending|=r->pending || (wanted ? r->present!=r->files : r->present!=0);
    }
    struct du_widget *w=du_get(a->ui,CP_SETUP_APPLY);
    if(w) { int disabled=!setup_admin(a) || a->setup_busy || !pending;
        if(w->disabled!=disabled) { w->disabled=disabled; du_invalidate_widget(a->ui,w->id); } }
}
static void setup_build(struct cp_app *a)
{
    int admin=setup_admin(a);
    if (a->setup_tab==2) {
        add(a,DU_LABEL,8400,24,52,500,18,_("Create a rescue disk in drive A: to start the computer when"));
        add(a,DU_LABEL,8403,24,76,500,18,_("the installed system cannot start."));
        add(a,DU_BUTTON,CP_SETUP_CREATE,24,124,128,26,_("Create Disk..."))->disabled=!admin || !a->host.setup_begin || a->setup_busy;
        add(a,DU_LABEL,8401,24,170,500,18,admin ?
            _("CiukiDOS file and log recovery commands are included.") :
            _("Administrator rights are required to create a startup disk."));
        add(a,DU_LABEL,8404,24,194,500,18,_("Use Setup CD Rescue for account repair and hardware reports."));
        struct du_widget *progress=add(a,DU_PROGRESS,CP_SETUP_PROGRESS,24,280,508,18,"");
        progress->value=(int)a->setup.progress;progress->total=100;
        return;
    }
    add(a,DU_LABEL,8402,24,46,500,22,_("Components (clear a check box to remove its installed files):"));
    for (unsigned i=a->setup_page*6;i<(unsigned)a->setup.count && i<(a->setup_page+1)*6;i++) {
        struct cp_component *r=&a->setup.rows[i]; int y=76+(int)(i%6)*36;
        struct du_widget *w=add(a,DU_CHECKBOX,CP_SETUP_CHECK+(int)i,24,y,300,26,r->title);
        w->value=!!(a->setup_wanted&(1u<<i)); w->disabled=!admin || a->setup_busy || r->required;
        char size[64]; snprintf(size,sizeof(size),"%llu KB%s",(unsigned long long)((r->bytes+1023)/1024),r->present && r->present<r->files ? _(" (partial)") : "");
        add(a,DU_LABEL,8450+(int)i,316,y+4,126,22,size);
        add(a,DU_BUTTON,CP_SETUP_DETAILS+(int)i,446,y,86,26,_("Details..."))->disabled=a->setup_busy;
    }
    add(a,DU_BUTTON,CP_SETUP_APPLY,24,300,96,26,_("Apply"))->disabled=!admin || a->setup_busy || !a->setup.count;
    add(a,DU_BUTTON,CP_SETUP_REFRESH,132,300,96,26,_("Refresh"))->disabled=a->setup_busy;
    if (a->setup.count>6) {
        add(a,DU_BUTTON,CP_SETUP_PREV,342,300,90,26,_("Previous"))->disabled=!a->setup_page || a->setup_busy;
        add(a,DU_BUTTON,CP_SETUP_NEXT,442,300,90,26,_("Next"))->disabled=(a->setup_page+1)*6>=(unsigned)a->setup.count || a->setup_busy;
    }
    struct du_widget *p=add(a,DU_PROGRESS,CP_SETUP_PROGRESS,24,338,508,18,""); p->value=(int)a->setup.progress; p->total=100;
    if (!admin) text(a,C_STATUS,_("You must be an administrator to change this setting."));
    if (!a->setup_loaded && !a->setup_busy) setup_issue(a,-1,"");
    setup_sync(a);
}
