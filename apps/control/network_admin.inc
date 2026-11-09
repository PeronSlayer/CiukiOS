/* Windows 98 MPR component bindings and Change Other Passwords callback. */
static void np_clear(struct cp_app *a)
{volatile char *p=a->np_record.old_password;for(unsigned i=0;i<16;i++)p[i]=0;p=a->np_record.password;for(unsigned i=0;i<16;i++)p[i]=0;p=a->np_confirm;for(unsigned i=0;i<16;i++)p[i]=0;}
static void np_begin(struct cp_app *a,unsigned op)
{
    if(a->np_busy || !a->host.np_begin)return;
    a->np_record.version=1;a->np_record.size=sizeof(a->np_record);a->np_record.operation=op;
    int e=a->host.np_begin(a->host.ctx,&a->np_record);np_clear(a);
    if(e)text(a,C_STATUS,_("The network provider could not start."));else a->np_busy=1;
}
static int np_wins_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;struct cp_app *a=ctx;struct ciuki_network_admin next=a->np_record;
    next.wins_mode=ui->dialog.items[4].value ? 0u : ui->dialog.items[5].value ? 1u : 2u;
    if(!network_parse(ui->dialog.items[7].text,&next.wins[0]) || !network_parse(ui->dialog.items[8].text,&next.wins[1]) || strlen(ui->dialog.items[9].text)>=sizeof(next.scope)) {du_set_text(&ui->dialog.items[10],_("Enter valid WINS addresses and a scope of at most 63 characters."));return 1;}
    const char *scope=ui->dialog.items[9].text;unsigned label=0;
    for(unsigned i=0;scope[i];i++) {
        if(scope[i]=='.') {if(!label || !scope[i+1])return 1;label=0;}
        else if(!((scope[i]>='A' && scope[i]<='Z') || (scope[i]>='a' && scope[i]<='z') || (scope[i]>='0' && scope[i]<='9') || scope[i]=='-') || ++label>63)return 1;
    }
    strcpy(next.scope,scope);a->np_record=next;np_begin(a,CIUKI_NETWORK_ADMIN_SET);return 0;
}
static void np_wins_open(struct cp_app *a)
{
    static struct du_item pages[1];pages[0].text[0]=_("WINS Configuration");   /* the sheet keeps the pointer */
    du_property_sheet(a->ui,9190,_("TCP/IP Properties"),500,360,pages,1);a->ui->dialog.accept=np_wins_accept;a->ui->dialog.accept_ctx=a;
    const char *choices[]={_("Use DHCP for WINS resolution"),_("Enable WINS resolution"),_("Disable WINS resolution")};
    for(unsigned i=0;i<3;i++) {struct du_widget *w=du_property_control(a->ui,4+i,DU_RADIO,9191+(int)i,(struct du_rect){24,44+(int)i*30,450,24},choices[i]);w->total=98;w->value=a->np_record.wins_mode==i;}
    char value[16];network_ip(value,a->np_record.wins[0]);
    du_property_control(a->ui,11,DU_LABEL,9194,(struct du_rect){24,144,180,20},_("Primary WINS:"));du_property_control(a->ui,7,DU_EDIT,9195,(struct du_rect){210,140,260,24},value);
    network_ip(value,a->np_record.wins[1]);du_property_control(a->ui,12,DU_LABEL,9196,(struct du_rect){24,178,180,20},_("Secondary WINS:"));du_property_control(a->ui,8,DU_EDIT,9197,(struct du_rect){210,174,260,24},value);
    du_property_control(a->ui,13,DU_LABEL,9198,(struct du_rect){24,212,180,20},_("NetBIOS scope:"));du_property_control(a->ui,9,DU_EDIT,9199,(struct du_rect){210,208,260,24},a->np_record.scope);
    du_property_control(a->ui,10,DU_LABEL,9200,(struct du_rect){24,246,446,36},_("Blank scope uses DHCP option 47. WINS precedes broadcast lookup."));
}
static void np_poll(struct cp_app *a)
{
    if(!a->np_busy || !a->host.np_poll)return;struct cp_np_result out;
    if(a->host.np_poll(a->host.ctx,&out)<=0)return;
    a->np_busy=0;if(!out.error)a->np_record=out.record;np_clear(a);
    if(a->np_active)build(a);
    text(a,C_STATUS,out.error==-EBUSY ? _("Disconnect mapped and open network resources before changing bindings.") : out.error==-EACCES ? _("The provider refused the current password or account.") : out.error==-EAGAIN ? _("Provider settings changed. Refresh before applying.") : out.error ? _("The network provider refused this operation. Check the server and retry.") : a->np_password ? _("Provider response received. Passwords are not saved.") : a->machine_locked ? _("You must be an administrator to change clients, bindings or WINS.") : _("Provider configuration is current."));
}
static void np_build(struct cp_app *a)
{
    add(a,DU_BUTTON,CP_NP_BACK,24,44,120,24,_("Back"));add(a,DU_BUTTON,CP_NP_REFRESH,390,44,142,24,_("Refresh"));
    if(a->np_password) {
        add(a,DU_LABEL,9180,24,84,508,18,_("Microsoft Network password (remote account)"));
        add(a,DU_LABEL,9181,24,116,160,18,_("Server:"));add(a,DU_EDIT,CP_NP_SERVER,190,112,342,24,a->np_record.server);
        add(a,DU_LABEL,9182,24,152,160,18,_("User name:"));add(a,DU_EDIT,CP_NP_USER,190,148,342,24,a->np_record.user);
        const char *names[]={_("Current password:"),_("New password:"),_("Confirm password:")};
        for(unsigned i=0;i<3;i++) {add(a,DU_LABEL,9183+(int)i,24,196+(int)i*34,160,20,names[i]);add(a,DU_CANVAS,CP_NP_OLD+(int)i,190,192+(int)i*34,342,24,"");}
        add(a,DU_LABEL,9186,24,306,508,18,_("Use 1 to 14 ASCII characters for this network password."));
    } else {
        add(a,DU_LABEL,9180,24,88,508,18,_("Installed Microsoft Network client components"));
        add(a,DU_CHECKBOX,CP_NP_CLIENT,24,122,508,24,_("Client for Microsoft Networks"))->value=!!(a->np_record.installed&1);
        add(a,DU_CHECKBOX,CP_NP_TCPIP,24,156,508,24,_("TCP/IP transport for this client"))->value=!!(a->np_record.installed&2);
        add(a,DU_LABEL,9181,24,204,508,18,_("Bind this client to network adapters:"));
        for(unsigned i=0;i<2;i++) {
            char name[100];snprintf(name,sizeof(name),"en%u%s",i,i<a->network.count ? a->network_names[i] : _(" (not present)"));
            struct du_widget *w=add(a,DU_CHECKBOX,CP_NP_BIND0+(int)i,24,236+(int)i*30,508,24,name);w->value=!!(a->np_record.bindings&(1u<<i));
        }
        add(a,DU_BUTTON,CP_NP_WINS,24,300,180,24,_("WINS configuration..."));
    }
    add(a,DU_BUTTON,CP_NP_APPLY,344,338,188,24,a->np_password ? _("Change Password") : _("Apply"))->disabled=a->np_busy;
    if(a->machine_locked && !a->np_password)for(unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *w=&a->ui->widgets[i];if(w->id>=CP_NP_CLIENT && w->id<=CP_NP_BIND1)w->disabled=1;
        if(w->id==CP_NP_WINS || w->id==CP_NP_APPLY)w->disabled=1;
    }
    if(a->np_busy)for(unsigned i=0;i<a->ui->count;i++)if(a->ui->widgets[i].id>=CP_NP_BACK && a->ui->widgets[i].id<=CP_NP_WINS)a->ui->widgets[i].disabled=1;
}
static void np_paint(struct cp_app *a)
{
    if(!a->np_active || !a->np_password)return;
    const char *values[]={a->np_record.old_password,a->np_record.password,a->np_confirm};
    for(unsigned i=0;i<3;i++) {struct du_widget *w=du_get(a->ui,CP_NP_OLD+(int)i);if(!w)continue;char stars[16];size_t n=strlen(values[i]);memset(stars,'*',n);stars[n]=0;du_fill(&a->ui->canvas,w->box,DU_WINDOW);du_edge(&a->ui->canvas,w->box,DU_SUNKEN);du_text_fit(&a->ui->canvas,w->box.x+6,w->box.y+5,w->box.w-12,stars,DU_INK);}
}
static int np_event(struct cp_app *a,const struct du_event *e)
{
    if((e->id==CP_NP_OPEN || e->id==CP_NP_PASSWORDS) && e->type==DU_EV_ACTIVATE && a->host.np_begin) {a->np_active=1;a->np_password=e->id==CP_NP_PASSWORDS;np_clear(a);build(a);np_begin(a,CIUKI_NETWORK_ADMIN_GET);return 1;}
    if(!a->np_active)return 0;if(a->np_busy)return e->id>=CP_NP_BACK && e->id<=CP_NP_WINS;
    if(e->type==DU_EV_KEY && e->id>=CP_NP_OLD && e->id<=CP_NP_CONFIRM) {
        char *s=e->id==CP_NP_OLD ? a->np_record.old_password : e->id==CP_NP_NEW ? a->np_record.password : a->np_confirm;size_t n=strlen(s);
        if(e->key==DU_KEY_BACKSPACE && n)s[n-1]=0;else if(e->ch>=32 && e->ch<=126 && n<14) {s[n]=(char)e->ch;s[n+1]=0;}
        du_invalidate_widget(a->ui,e->id);return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==CP_NP_BACK) {np_clear(a);a->np_active=0;build(a);return 1;}
    if(e->id==CP_NP_WINS) {if(!a->machine_locked)np_wins_open(a);return 1;}
    if(e->id==CP_NP_REFRESH) {np_begin(a,CIUKI_NETWORK_ADMIN_GET);return 1;}
    if(e->id==CP_NP_APPLY) {
        if(!a->np_password && a->machine_locked) {text(a,C_STATUS,_("You must be an administrator to change these settings."));return 1;}
        if(a->np_password) {
            const char *server=du_get(a->ui,CP_NP_SERVER)->text,*user=du_get(a->ui,CP_NP_USER)->text;
            if(!*server || !*user || strlen(server)>=256 || strlen(user)>=128 || !a->np_record.password[0] || strcmp(a->np_record.password,a->np_confirm)) {text(a,C_STATUS,_("Enter server, user and matching new passwords."));return 1;}
            strcpy(a->np_record.server,server);strcpy(a->np_record.user,user);np_begin(a,CIUKI_NETWORK_ADMIN_PASSWORD);
        } else {
            a->np_record.installed=(du_get(a->ui,CP_NP_CLIENT)->value ? 1u : 0u)|(du_get(a->ui,CP_NP_TCPIP)->value ? 2u : 0u);
            a->np_record.bindings=(du_get(a->ui,CP_NP_BIND0)->value ? 1u : 0u)|(du_get(a->ui,CP_NP_BIND1)->value ? 2u : 0u);np_begin(a,CIUKI_NETWORK_ADMIN_SET);
        }
        return 1;
    }
    return 0;
}
