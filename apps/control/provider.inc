/* Network services and Change Other Passwords. Actual nw2 operations are
 * performed on a joined worker; the UI never holds service hashes.
 * SPDX-License-Identifier: MIT */
static void provider_note(struct cp_app *a,const char *s)
{ snprintf(a->provider_note,sizeof(a->provider_note),"%s",s);text(a,C_STATUS,s); }
static void provider_secrets_clear(struct cp_app *a)
{
    /* Same volatile wipe as the account client; do not link the service
     * adapter into toolkit-only fixtures. */
    volatile char *p=a->provider_request.old_password;
    for(unsigned i=0;i<sizeof(a->provider_request.old_password);i++)p[i]=0;
    p=a->provider_request.password;for(unsigned i=0;i<sizeof(a->provider_request.password);i++)p[i]=0;
    p=a->provider_request.confirm;for(unsigned i=0;i<sizeof(a->provider_request.confirm);i++)p[i]=0;
}
static void provider_begin(struct cp_app *a,unsigned operation)
{
    if(a->provider_busy || !a->host.provider_begin)return;
    a->provider_request.operation=operation;
    int e=a->host.provider_begin(a->host.ctx,&a->provider_request);provider_secrets_clear(a);
    if(e)provider_note(a,_("The network service could not start. Refresh and try again."));
    else { a->provider_busy=1;provider_note(a,_("Contacting the network service...")); }
}
static void provider_poll(struct cp_app *a)
{
    if(!a->provider_busy || !a->host.provider_poll)return;
    struct cp_provider_view v;
    if(a->host.provider_poll(a->host.ctx,&v)<=0)return;
    a->provider_busy=0;
    if(v.count>CP_PROVIDER_ROWS) { memset(&v,0,sizeof(v));v.error=-EIO; }
    a->provider=v;a->provider_request.view=v;
    if(a->provider_selected>=v.count)a->provider_selected=0;
    provider_note(a,v.error==-EAGAIN ? _("Settings changed elsewhere. Refresh and try again.") :
        v.error==-EACCES ? _("Access denied: check the password and signed-in user.") :
        v.error ? _("The provider operation failed. Refresh before retrying.") :
        a->provider_request.operation==CP_PROVIDER_READ ? _("Network provider settings are current.") :
        a->provider_request.operation==CP_PROVIDER_PASSWORD ? _("The network resource password was changed.") :
        a->provider_request.operation==CP_PROVIDER_REMOTE_ADMIN ? (v.remote_admin ? _("Remote administration is on: ADMIN$ and C$ accept the remote administration password.") : _("Remote administration is off.")) :
        _("Network services saved."));
    if(v.error==-ENOTCONN)provider_note(a,_("Turn on file sharing first (Network, File and Print Sharing)."));
    else if(v.error==-ENOSPC)provider_note(a,_("Remove a shared folder first: the remote administration shares need two free share slots."));
    else if(v.error==-EINVAL && a->provider_request.operation==CP_PROVIDER_REMOTE_ADMIN)provider_note(a,_("Type the same password in both boxes (1 to 14 characters)."));
    if(a->provider_active && (a->page==CP_NETWORK || a->page==CP_PASSWORDS || a->page==CP_USERS))build(a);
}
static void provider_build(struct cp_app *a)
{
    struct cp_provider_view *v=&a->provider_request.view;
    int passwords=a->page!=CP_NETWORK;
    /* fx-areafix-life2: Remote Administration is a page of Passwords Properties: no Back. */
    if(!(passwords && a->provider_remote && a->page==CP_PASSWORDS))add(a,DU_BUTTON,CP_PROVIDER_BACK,24,40,128,24,_("Back"));
    add(a,DU_BUTTON,CP_PROVIDER_REFRESH,408,40,124,24,_("Refresh"))->disabled=a->provider_busy;
    if(passwords && a->provider_remote) {
        /* fx-gap61 (SS-2): Windows 98 Passwords > Remote Administration with share-level access control. */
        add(a,DU_LABEL,8780,24,90,508,18,_("Remote Administration"));
        add(a,DU_CHECKBOX,CP_PROVIDER_REMOTE_ENABLE,24,116,508,22,_("&Enable Remote Administration of this server"))->value=(int)v->remote_admin;
        add(a,DU_LABEL,8781,24,146,508,36,_("Administrators on other computers connect to the hidden ADMIN$ and C$ shares with this password and manage this computer's files."));
        const char *const labels[]={_("Password:"),_("Confirm password:")};
        for(unsigned i=0;i<2;i++) {
            add(a,DU_LABEL,8782+(int)i,24,198+(int)i*32,170,18,labels[i]);
            add(a,DU_CANVAS,CP_PROVIDER_NEW+(int)i,200,192+(int)i*32,332,24,"")->disabled=a->provider_busy;
        }
        add(a,DU_LABEL,8785,24,262,508,36,_("Use 1 to 14 characters. Network passwords ignore letter case. File sharing must be on."));
        add(a,DU_BUTTON,CP_PROVIDER_APPLY,344,338,188,24,_("Apply"))->disabled=a->provider_busy || !a->provider.generation;
        text(a,C_STATUS,a->provider_note);
        if(a->provider_busy)for(unsigned i=0;i<a->ui->count;i++) {
            struct du_widget *w=&a->ui->widgets[i];if((w->id>=CP_PROVIDER_LIST && w->id<=CP_PROVIDER_REFRESH) || w->id==CP_PROVIDER_REMOTE_ENABLE)w->disabled=1;
        }
        return;
    }
    if(passwords) {
        add(a,DU_LABEL,8780,24,90,508,18,_("Change Other Passwords - File and Printer Sharing"));
        for(unsigned i=0;i<a->provider.count;i++)a->provider_items[i]=(struct du_item){.text={a->provider.resources[i].label}};
        struct du_widget *w=add(a,DU_LISTVIEW,CP_PROVIDER_LIST,24,116,508,76,"");
        w->items=a->provider_items;w->count=a->provider.count;w->active=a->provider_selected;
        list_style(w,_("Network resource"));w->disabled=a->provider_busy;
        if(!a->provider.count)du_set_text(w,_("No changeable resource passwords in your password list."));
        const char *const labels[]={_("Current password:"),_("New password:"),_("Confirm password:")};
        for(unsigned i=0;i<3;i++) {
            add(a,DU_LABEL,8782+(int)i,24,208+(int)i*32,170,18,labels[i]);
            add(a,DU_CANVAS,CP_PROVIDER_OLD+(int)i,200,202+(int)i*32,332,24,"")->disabled=a->provider_busy || !a->provider.count;
        }
        add(a,DU_LABEL,8785,24,300,508,18,_("Use 1 to 14 characters. Network passwords ignore letter case."));
    } else {
        add(a,DU_CHECKBOX,CP_PROVIDER_FILES,24,80,508,22,_("File sharing over TCP/IP"))->value=(int)v->files;
        add(a,DU_CHECKBOX,CP_PROVIDER_PRINTERS,24,108,508,22,_("Printer sharing over TCP/IP"))->value=(int)v->printers;
        add(a,DU_CHECKBOX,CP_PROVIDER_BROWSE,24,136,508,22,_("Network Neighborhood browser service"))->value=(int)v->browse;
        add(a,DU_LABEL,8780,24,170,160,18,_("Computer name:"));add(a,DU_EDIT,CP_PROVIDER_COMPUTER,192,166,340,24,v->computer);
        add(a,DU_LABEL,8781,24,204,160,18,_("Workgroup:"));add(a,DU_EDIT,CP_PROVIDER_GROUP,192,200,340,24,v->workgroup);
        char ip[16];network_ip(ip,v->wins[0]);
        add(a,DU_LABEL,8782,24,238,160,18,_("Primary WINS:"));add(a,DU_EDIT,CP_PROVIDER_WINS1,192,234,340,24,ip);
        network_ip(ip,v->wins[1]);
        add(a,DU_LABEL,8783,24,272,160,18,_("Secondary WINS:"));add(a,DU_EDIT,CP_PROVIDER_WINS2,192,268,340,24,ip);
        add(a,DU_LABEL,8784,24,306,508,18,_("0.0.0.0 uses broadcast name lookup. Existing shares are kept."));
    }
    add(a,DU_BUTTON,CP_PROVIDER_APPLY,344,338,188,24,passwords ? _("Change Password") : _("Apply"))->disabled=a->provider_busy || !a->provider.generation || (passwords && !a->provider.count);
    text(a,C_STATUS,a->provider_note);
    if(a->provider_busy)for(unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *w=&a->ui->widgets[i];if(w->id>=CP_PROVIDER_LIST && w->id<=CP_PROVIDER_REFRESH)w->disabled=1;
    }
}
static void provider_paint(struct cp_app *a)
{
    if(!a->provider_active)return;
    for(unsigned i=0;i<3;i++) {
        struct du_widget *w=du_get(a->ui,CP_PROVIDER_OLD+(int)i);if(!w)continue;
        const char *s=i==0 ? a->provider_request.old_password : i==1 ? a->provider_request.password : a->provider_request.confirm;
        char mask[15];size_t n=strlen(s);memset(mask,'*',n);mask[n]=0;du_masked_field(w,mask,6);
        du_fill(&a->ui->canvas,w->box,DU_WINDOW);du_edge(&a->ui->canvas,w->box,DU_SUNKEN);
        if(du_focused(a->ui)==w->id)du_outline(&a->ui->canvas,(struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4,w->box.h-4},DU_SELECT);
        du_text_fit(&a->ui->canvas,w->box.x+6,w->box.y+5,w->box.w-12,mask,DU_INK);
    }
}
static int provider_event(struct cp_app *a,const struct du_event *e)
{
    if((e->id==CP_PROVIDER_OPEN || e->id==CP_PROVIDER_REMOTE_OPEN) && e->type==DU_EV_ACTIVATE && a->host.provider_begin &&
       (a->page==CP_NETWORK || a->page==CP_PASSWORDS || a->page==CP_USERS)) {
        a->provider_active=1;a->provider_remote=e->id==CP_PROVIDER_REMOTE_OPEN;provider_secrets_clear(a);provider_begin(a,CP_PROVIDER_READ);build(a);return 1;
    }
    if(!a->provider_active)return 0;
    if(e->type==DU_EV_KEY && e->id>=CP_PROVIDER_OLD && e->id<=CP_PROVIDER_CONFIRM) {
        if(a->provider_busy)return 1;
        char *s=e->id==CP_PROVIDER_OLD ? a->provider_request.old_password : e->id==CP_PROVIDER_NEW ? a->provider_request.password : a->provider_request.confirm;
        size_t n=strlen(s);
        if(e->key==DU_KEY_BACKSPACE && n)s[n-1]=0;
        else if(e->ch>=32 && e->ch<=126 && n<14) { s[n]=(char)e->ch;s[n+1]=0; }
        else if(e->key==DU_KEY_ESC) { provider_secrets_clear(a);a->provider_active=0;a->provider_remote=0;build(a);return 1; }
        du_invalidate_widget(a->ui,e->id);return 1;
    }
    if(e->id==CP_PROVIDER_LIST && e->type==DU_EV_SELECT && !a->provider_busy && e->index>=0 && (unsigned)e->index<a->provider.count) {
        a->provider_selected=(unsigned)e->index;provider_secrets_clear(a);build(a);return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==CP_PROVIDER_BACK) { provider_secrets_clear(a);a->provider_active=0;a->provider_remote=0;build(a);return 1; }
    if(a->provider_busy)return 0;
    if(e->id==CP_PROVIDER_REFRESH) { provider_secrets_clear(a);provider_begin(a,CP_PROVIDER_READ);build(a);return 1; }
    if(e->id!=CP_PROVIDER_APPLY)return 0;
    if(a->provider_remote && a->page!=CP_NETWORK) {
        struct du_widget *w=du_get(a->ui,CP_PROVIDER_REMOTE_ENABLE);
        a->provider_request.view.remote_admin=w && w->value;
        if(a->provider_request.view.remote_admin && (!a->provider_request.password[0] || strcmp(a->provider_request.password,a->provider_request.confirm))) {
            provider_secrets_clear(a);provider_note(a,_("Type the same password in both boxes (1 to 14 characters)."));build(a);return 1;
        }
        provider_begin(a,CP_PROVIDER_REMOTE_ADMIN);build(a);return 1;
    }
    if(a->page==CP_NETWORK) {
        struct cp_provider_view *v=&a->provider_request.view;
        const char *computer=du_get(a->ui,CP_PROVIDER_COMPUTER)->text,*group=du_get(a->ui,CP_PROVIDER_GROUP)->text;
        if(strlen(computer)>=16 || strlen(group)>=16 || !network_parse(du_get(a->ui,CP_PROVIDER_WINS1)->text,&v->wins[0]) ||
           !network_parse(du_get(a->ui,CP_PROVIDER_WINS2)->text,&v->wins[1])) { provider_note(a,_("Use names up to 15 characters and valid WINS IPv4 addresses."));return 1; }
        strcpy(v->computer,computer);strcpy(v->workgroup,group);
        v->files=!!du_get(a->ui,CP_PROVIDER_FILES)->value;v->printers=!!du_get(a->ui,CP_PROVIDER_PRINTERS)->value;v->browse=!!du_get(a->ui,CP_PROVIDER_BROWSE)->value;
        provider_begin(a,CP_PROVIDER_CONFIGURE);
    } else if(a->provider_selected<a->provider.count) {
        if(!a->provider_request.password[0] || strcmp(a->provider_request.password,a->provider_request.confirm)) {
            provider_secrets_clear(a);provider_note(a,_("Type the same new password in both boxes (1 to 14 characters)."));build(a);return 1;
        }
        const struct cp_provider_resource *r=&a->provider.resources[a->provider_selected];
        memcpy(a->provider_request.share,r->share,sizeof(r->share));a->provider_request.full=r->full;
        provider_begin(a,CP_PROVIDER_PASSWORD);
    }
    build(a);return 1;
}
