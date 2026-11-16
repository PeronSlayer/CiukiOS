static void certificates_secret_clear(struct cp_app *a)
{ volatile char *p=a->cert_request.password;for(unsigned i=0;i<sizeof(a->cert_request.password);i++)p[i]=0; }
/* SPDX-License-Identifier: MIT */
static void certificates_start(struct cp_app *a,unsigned operation)
{
    if(a->cert_busy || !a->host.cert_begin)return;
    a->cert_request.operation=operation;
    struct du_widget *host=du_get(a->ui,CP_CERT_HOST);
    if(host)snprintf(a->cert_request.host,sizeof(a->cert_request.host),"%s",host->text);
    int e=a->host.cert_begin(a->host.ctx,&a->cert_request);
    if(e) { certificates_secret_clear(a);text(a,C_STATUS,_("The certificate operation could not start.")); }
    else { a->cert_busy=1;text(a,C_STATUS,_("Reading the certificate store...")); }
}
static void certificates_poll(struct cp_app *a)
{
    if(!a->cert_busy || !a->host.cert_poll)return;
    struct cp_cert_view v;if(a->host.cert_poll(a->host.ctx,&v)<=0)return;
    a->cert_busy=0;
    if(v.count>CP_CERT_MAX) { memset(&v,0,sizeof(v));v.error=-EIO; }
    if(v.error || v.operation==CP_CERT_IMPORT)certificates_secret_clear(a);
    a->certificates=v;
    if(a->cert_selected>=v.count)a->cert_selected=0;
    if(a->page!=CP_INTERNET || a->internet_tab!=6)return;
    build(a);
    text(a,C_STATUS,v.error==-EOVERFLOW ? _("This encrypted file exceeds the import work or nesting limit.") : v.error==-EEXIST ? _("This certificate or export file already exists.") : v.error==-EAGAIN ?
        _("The certificate changed. Select the file again before importing.") : v.error ?
        _("Certificate operation failed. Check the file, password, site and profile.") :
        v.operation==CP_CERT_IMPORT ? _("Certificate imported. New connections use the updated collection.") :
        v.operation==CP_CERT_REMOVE ? _("Certificate removed.") :
        v.operation==CP_CERT_EXPORT ? _("Certificate exported.") : _("Certificate collection is current."));
    if(!v.error && v.operation==CP_CERT_PREVIEW) {
        strcpy(a->cert_request.id,v.candidate.id);
        char message[640];snprintf(message,sizeof(message),"%s\n%s\nSHA-256:\n%.32s\n%s\n%s",
            a->cert_request.store==CP_CERT_PERSONAL ? _("Import this client identity and private key?") :
            a->cert_request.store==CP_CERT_ROOTS ? _("Trust this certification authority?") : _("Import this certificate?"),
            v.candidate.name,v.candidate.id,v.candidate.id+32,
            a->cert_request.store==CP_CERT_PERSONAL ? a->cert_request.host :
            a->cert_request.store==CP_CERT_ROOTS ? _("It can authenticate secure websites for your account.") : _("This collection does not add website root trust."));
        const char *const buttons[]={_("Import"),_("Cancel")};
        du_message(a->ui,CP_CERT_CONFIRM,_("Import Certificate"),message,DU_DLG_ICON_WARNING,buttons,2,1,1);
    }
}
static void certificates_build(struct cp_app *a)
{
    const char *const names[]={_("Trusted Root Certification Authorities"),_("Personal (client identities)"),_("Other People"),_("Intermediate Certification Authorities"),_("Publishers")};
    for(unsigned i=0;i<CP_CERT_STORES;i++)a->cert_stores[i]=(struct du_item){.text={names[i]}};
    struct du_widget *store=add(a,DU_COMBO,CP_CERT_STORE,24,82,508,24,"");
    du_combo_set(store,a->cert_stores,CP_CERT_STORES,a->cert_request.store);store->disabled=a->cert_busy;
    for(unsigned i=0;i<a->certificates.count;i++)a->cert_items[i]=(struct du_item){.text={a->certificates.rows[i].name,a->certificates.rows[i].id}};
    struct du_widget *w=add(a,DU_LISTVIEW,CP_CERT_LIST,24,114,508,142,"");
    w->items=a->cert_items;w->count=a->certificates.count;w->active=a->cert_selected;list_style(w,_("Certification authority"));
    w->column_count=2;w->columns[0]=(struct du_column){_("Name"),240,0};w->columns[1]=(struct du_column){_("SHA-256 fingerprint"),240,0};
    add(a,DU_BUTTON,CP_CERT_BROWSE,24,274,116,24,_("Import..."));
    add(a,DU_BUTTON,CP_CERT_DELETE,152,274,116,24,_("Remove"))->disabled=!a->certificates.count;
    add(a,DU_BUTTON,CP_CERT_SAVE,280,274,116,24,_("Export..."))->disabled=!a->certificates.count;
    add(a,DU_BUTTON,CP_CERT_REFRESH,408,274,124,24,_("Refresh"));
    if(a->cert_request.store==CP_CERT_PERSONAL) {
        add(a,DU_LABEL,8891,24,304,248,16,_("Client site (lowercase DNS name):"));
        add(a,DU_EDIT,CP_CERT_HOST,24,322,248,22,a->cert_request.host)->disabled=a->cert_busy;
        add(a,DU_LABEL,8892,284,304,248,16,_("Import password (PEM / PFX):"));
        char mask[128];size_t n=strlen(a->cert_request.password);memset(mask,'*',n);mask[n]=0;
        add(a,DU_CANVAS,CP_CERT_PASSWORD,284,322,248,22,mask)->disabled=a->cert_busy;
    } else add(a,DU_LABEL,8891,24,310,508,18,a->cert_request.store==CP_CERT_ROOTS ?
        _("The system root set remains available alongside your added roots.") : _("Certificates here do not grant website root trust."));
    add(a,DU_BUTTON,CP_CERT_BACK,24,350,116,24,_("Back"));
    if(a->cert_busy)for(unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *control=&a->ui->widgets[i];if(control->id>=CP_CERT_LIST && control->id<=CP_CERT_REFRESH)control->disabled=1;
    }
}
static void certificates_paint(struct cp_app *a)
{
    if(a->page!=CP_INTERNET || a->internet_tab!=6)return;
    struct du_widget *w=du_get(a->ui,CP_CERT_PASSWORD);if(!w)return;
    char mask[128];size_t n=strlen(a->cert_request.password);memset(mask,'*',n);mask[n]=0;du_masked_field(w,mask,6);
    du_fill(&a->ui->canvas,w->box,DU_WINDOW);du_edge(&a->ui->canvas,w->box,DU_SUNKEN);
    if(du_focused(a->ui)==w->id)du_outline(&a->ui->canvas,(struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4,w->box.h-4},DU_SELECT);
    du_text_fit(&a->ui->canvas,w->box.x+6,w->box.y+5,w->box.w-12,mask,DU_INK);
}
static int certificates_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_INTERNET)return 0;
    if(e->id==CP_CERT_OPEN && e->type==DU_EV_ACTIVATE && a->host.cert_begin) {
        a->internet_tab=6;certificates_start(a,CP_CERT_READ);build(a);return 1;
    }
    if(a->internet_tab!=6)return 0;
    if(e->id==CP_CERT_PASSWORD && e->type==DU_EV_KEY) {
        if(a->cert_busy)return 1;
        char *p=a->cert_request.password;size_t n=strlen(p);
        if(e->key==DU_KEY_BACKSPACE && n)p[--n]=0;
        else if(e->ch>=32 && e->ch<=126 && n+1<sizeof(a->cert_request.password)) {p[n++]=(char)e->ch;p[n]=0;}
        else if(e->key==DU_KEY_ESC)certificates_secret_clear(a);
        char mask[128];n=strlen(p);memset(mask,'*',n);mask[n]=0;du_set_text(du_get(a->ui,CP_CERT_PASSWORD),mask);return 1;
    }
    if(e->id==CP_CERT_STORE && e->type==DU_EV_SELECT && !a->cert_busy && e->index>=0 && e->index<CP_CERT_STORES) {
        certificates_secret_clear(a);a->cert_request.store=(unsigned)e->index;a->cert_selected=0;
        memset(&a->certificates,0,sizeof(a->certificates));certificates_start(a,CP_CERT_READ);build(a);return 1;
    }
    if(e->id==CP_CERT_LIST && e->type==DU_EV_SELECT && !a->cert_busy && e->index>=0 && (unsigned)e->index<a->certificates.count) {
        a->cert_selected=(unsigned)e->index;return 1;
    }
    if(e->id==CP_CERT_CONFIRM && e->type==DU_EV_DIALOG) {
        if(e->index==0)certificates_start(a,CP_CERT_IMPORT);else certificates_secret_clear(a);return 1;
    }
    if((e->id==CP_CERT_FILE || e->id==CP_CERT_EXPORT_FILE) && e->type==DU_EV_DIALOG) {
        if(e->index==0 && e->text && e->text[0]) {
            snprintf(a->cert_request.path,sizeof(a->cert_request.path),"%s",e->text);
            certificates_start(a,e->id==CP_CERT_FILE ? CP_CERT_PREVIEW : CP_CERT_EXPORT);build(a);
        } else certificates_secret_clear(a);
        return 1;
    }
    if(e->type!=DU_EV_ACTIVATE || a->cert_busy)return 0;
    if(e->id==CP_CERT_BACK) { certificates_secret_clear(a);a->internet_tab=5;build(a);return 1; }
    if(e->id==CP_CERT_REFRESH) { certificates_start(a,CP_CERT_READ);build(a);return 1; }
    if(e->id==CP_CERT_BROWSE) {
        du_file_dialog(a->ui,CP_CERT_FILE,0,a->cert_request.store==CP_CERT_PERSONAL ? _("Import client identity (PEM or PKCS#12 PFX)") : _("Import certificate (DER or PEM)"),"C:\\Documents","",NULL,NULL);return 1;
    }
    if(e->id!=CP_CERT_SAVE && e->id!=CP_CERT_DELETE)return 0;
    if(a->cert_selected>=a->certificates.count)return 1;
    strcpy(a->cert_request.id,a->certificates.rows[a->cert_selected].id);
    if(e->id==CP_CERT_DELETE) { certificates_start(a,CP_CERT_REMOVE);build(a); }
    else du_file_dialog(a->ui,CP_CERT_EXPORT_FILE,1,_("Export certificate"),"C:\\Documents","certificate.cer",NULL,NULL);
    return 1;
}
