/* SPDX-License-Identifier: MIT -- Send To service worker and Briefcase sheet. */
enum { D_OP_BRIEFCASE=246,OP_SERVICE_MAIL=1,OP_SERVICE_ADD,OP_SERVICE_STATUS,OP_SERVICE_UPDATE };
static void briefcase_dialog(struct files_app *);
static void send_service_clear(struct files_operations *o)
{
    fm_briefcase_free(&o->briefcase);free(o->briefcase_states);o->briefcase_states=NULL;
    free(o->briefcase_rows);o->briefcase_rows=NULL;
}
static int send_service_cancelled(void *ctx)
{
    struct files_app *a=ctx;pthread_mutex_lock(&a->transfer->lock);
    int cancelled=a->transfer->cancel || a->transfer->stopping;
    pthread_mutex_unlock(&a->transfer->lock);return cancelled;
}
static int send_service_prepare(void *ctx)
{
    struct files_app *a=ctx;struct files_operations *o=a->operations;const struct fm_vfs *fs=&a->model.fs;
    struct fm_send_callbacks cb={a,send_service_cancelled};int e=0;
    if(o->service==OP_SERVICE_MAIL) {
        int route=fm_mail_client(&o->mail_record,"/draft.eml");
        e=route<0?route:route?fm_shell_selection_write(fs,o->paths,o->count,o->draft):fm_mail_draft(fs,o->service_root,o->paths,o->count,o->draft,&cb);
        /* A creator cleans its own partial output. Only success gives this
         * worker a file to discard after cancellation/provider revalidation. */
        int created=!e;
        if(!e) {
            int current=fm_mail_client(&o->mail_record,o->draft);
            e=current<0?current:current!=route?-EAGAIN:0;
        }
        if(!e && send_service_cancelled(a))e=-ECANCELED;
        if(e && created) { fs->unlink(fs->ctx,o->draft);o->draft[0]=0; }
    } else {
        if(o->service==OP_SERVICE_ADD)e=fm_briefcase_add(fs,o->service_root,o->paths,o->count,&cb);
        else if(o->service==OP_SERVICE_UPDATE)e=fm_briefcase_update(fs,o->service_root,
            o->briefcase_all?NULL:&o->briefcase_selection,o->briefcase_action,&cb);
        send_service_clear(o);
        if(!e)e=fm_briefcase_open(fs,o->service_root,1,&o->briefcase);
        if(!e && o->briefcase.count) {
            o->briefcase_states=calloc(o->briefcase.count,sizeof(*o->briefcase_states));
            o->briefcase_rows=calloc(o->briefcase.count,sizeof(*o->briefcase_rows));
            if(!o->briefcase_states || !o->briefcase_rows)e=-ENOMEM;
        }
        for(unsigned i=0;!e && i<o->briefcase.count;i++) {
            e=fm_briefcase_status(fs,&o->briefcase,i,&o->briefcase_states[i],&cb);
            o->briefcase_rows[i].text[0]=o->briefcase.records[i].member;
            o->briefcase_rows[i].text[1]=fm_briefcase_state_name(o->briefcase_states[i]);
        }
    }
    a->job.state=e==-ECANCELED?FM_CANCELLED:e?FM_FAILED:FM_DONE;
    if(e)a->job.error=-e;return e==-ECANCELED?0:e;
}
static void briefcase_default(struct files_operations *o)
{ if(!o->service_root[0])profile_child(o->service_root,sizeof(o->service_root),"Desktop/My Briefcase"); }  /* l10n-ignore */
static int send_service_start(struct files_app *a,int service)
{
    struct files_operations *o=operations(a);if(!o)return -ENOMEM;
    int e=job_begin(a);if(e)return e;
    o->service=service;o->draft[0]=0;
    /* The ordinary transfer owns the completion/cancel mailbox. The prepare
     * callback completes this job before any generic copy step can run. */
    char *paths[]={o->service_root};e=fm_job_start(&a->job,&a->model.fs,FM_COPY,paths,1,"/");
    if(e) { o->service=0;return e; }
    a->transfer->prepare=send_service_prepare;a->transfer->ctx=a;job_launch(a);return 0;
}
static int operations_finished(struct files_app *a)
{
    struct files_operations *o=a->operations;if(!o || !o->service)return 0;
    int service=o->service;o->service=0;operations_paths_free(o);
    if(a->job.state==FM_FAILED) {
        if(service==OP_SERVICE_MAIL && a->job.error==ENOENT)
            du_message(a->ui,D_INFO,_("Mail Recipient"),_("No default mail client is registered. Install a mail application and register it under Software\\Clients\\Mail."),DU_DLG_ICON_INFO,NULL,0,0,0);
        else if(service==OP_SERVICE_MAIL && a->job.error==ENOTSUP)
            du_message(a->ui,D_INFO,_("Mail Recipient"),_("The default mail client has neither a native draft command nor a registered Simple MAPI DLLPath. Install or repair its mail integration."),DU_DLG_ICON_INFO,NULL,0,0,0);
        else error_box(a,service==OP_SERVICE_MAIL?_("Mail Recipient"):_("Briefcase"),_("Cannot complete the operation:"),-a->job.error);
    } else if(a->job.state==FM_DONE && service==OP_SERVICE_MAIL) {
        int e=operation_spawn_record(a,&o->mail_record);
        if(e<0) { a->model.fs.unlink(a->model.fs.ctx,o->draft);o->draft[0]=0;error_box(a,"Mail Recipient","Cannot open the mail draft:",e); }
    } else if(a->job.state==FM_DONE)briefcase_dialog(a);
    files_update(a);return 1;
}
static void briefcase_select(struct files_app *a)
{
    struct files_operations *o=a->operations;struct du_dialog *d=&a->ui->dialog;
    unsigned i=d->items[8].active;o->briefcase_index=i;
    if(i<o->briefcase.count) {
        du_set_text(&d->items[10],o->briefcase.records[i].source);
        snprintf(d->text,sizeof(d->text),_("%s. Updates copy changed files in either direction. When both changed, choose the original or Briefcase copy."),fm_briefcase_state_name(o->briefcase_states[i]));
    } else { du_set_text(&d->items[10],"");snprintf(d->text,sizeof(d->text),_("This Briefcase has no related files. Use Send To > Briefcase to add files or folders.")); }
    for(unsigned k=0;k<8;k++)if(k!=1 && k!=2 && k!=7)d->items[k].disabled=i>=o->briefcase.count;
    du_invalidate(a->ui,d->box);
}
static int briefcase_event(struct du_ui *u,const struct du_event *event)
{
    struct files_app *a=u->dialog.accept_ctx;
    if((event->type==DU_EV_SELECT || event->type==DU_EV_OPEN) && event->id==u->dialog.items[8].id) { briefcase_select(a);return 1; }
    return 0;
}
static int briefcase_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;struct files_operations *o=a->operations;
    if(button==1)return 0;
    char *native=malloc(FM_PATH);if(!native)return 1;
    int e=fm_posix_path(native,u->dialog.items[9].text);
    if(!e && !native[0])e=-EINVAL;
    if(e) { snprintf(u->dialog.text,sizeof(u->dialog.text),_("Choose an absolute Briefcase folder."));free(native);return 1; }
    /* A changed folder must publish its own list before any action uses a
     * row index. The old sheet's row must never modify another Briefcase. */
    o->briefcase_button=fm_same_path(native,o->briefcase.root)?button:-1;
    snprintf(o->service_root,sizeof(o->service_root),"%s",native);free(native);
    o->briefcase_index=u->dialog.items[8].active;
    return 0;
}
static void briefcase_dialog(struct files_app *a)
{
    struct files_operations *o=a->operations;
    static const char *const buttons[]={N_("&Update"),N_("Close"),N_("Update &All"),N_("Use &Original"),N_("Use &Briefcase"),N_("&Split"),N_("&Find Original"),N_("O&pen Briefcase")};
    const char *first_buttons[4]={_(buttons[0]),_(buttons[1]),_(buttons[2]),_(buttons[3])};
    du_message(a->ui,D_OP_BRIEFCASE,_("Briefcase - Update Status"),"",0,first_buttons,4,0,1);
    struct du_dialog *d=&a->ui->dialog;int w=a->width-12<690?a->width-12:690,h=a->height-12<410?a->height-12:410;
    du_dialog_place(a->ui,w,h);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    for(unsigned i=4;i<8;i++)bin_control(a,i,DU_BUTTON,_(buttons[i]),0,0,1,1)->id=d->items[0].id-(int)i;
    d->buttons=8;int bw=(w-24)/4;
    for(unsigned i=0;i<8;i++)d->items[i].box=(struct du_rect){d->box.x+12+(int)(i%4)*bw,d->box.y+h-60+(int)(i/4)*28,bw-4,23};
    bin_control(a,11,DU_LABEL,_("Briefcase &folder:"),12,82,115,22);
    bin_control(a,9,DU_EDIT,o->service_root,132,82,w-144,22);
    struct du_widget *list=bin_control(a,8,DU_LISTVIEW,"",12,112,w-24,h-224);
    list->view=DU_DETAILS;list->column_count=2;list->columns[0]=(struct du_column){_("Name"),(w-28)/2,0};list->columns[1]=(struct du_column){_("Update status"),(w-28)/2,0};
    list->items=o->briefcase_rows;list->count=o->briefcase.count;list->active=o->briefcase_index<o->briefcase.count?o->briefcase_index:0;list->selection_active=1;
    bin_control(a,12,DU_LABEL,_("Original:"),12,h-100,64,22);
    bin_control(a,10,DU_LABEL,"",80,h-100,w-92,34);
    d->focus=8;d->accept=briefcase_accept;d->accept_ctx=a;d->on_event=briefcase_event;
    briefcase_select(a);
}
static int briefcase_result(struct files_app *a,const struct du_event *event)
{
    struct files_operations *o=a->operations;int button=event->index;if(button==1)return 0;
    if(o->briefcase_button<0) { o->briefcase_index=0;return send_service_start(a,OP_SERVICE_STATUS); }
    if(button==7)return files_navigate(a,o->service_root);
    o->briefcase_all=button==2;
    if(!o->briefcase_all) {
        if(o->briefcase_index>=o->briefcase.count)return -ENOENT;
        /* Copy from the displayed manifest while it is still owned by the
         * UI. The worker must never reinterpret this row after a reload. */
        o->briefcase_selection=o->briefcase.records[o->briefcase_index];
    }
    if(button==6)return files_select_target(a,o->briefcase_selection.source);
    o->briefcase_action=button==3?FM_BC_KEEP_ORIGINAL:button==4?FM_BC_KEEP_COPY:button==5?FM_BC_SPLIT:FM_BC_UPDATE;
    return send_service_start(a,OP_SERVICE_UPDATE);
}
