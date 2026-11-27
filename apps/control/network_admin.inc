/* Windows 98 MPR component bindings and Change Other Passwords callback. */
static void np_clear(struct cp_app *a)
{volatile char *p=a->np_record.head.old_password;for(unsigned i=0;i<16;i++)p[i]=0;p=a->np_record.head.password;for(unsigned i=0;i<16;i++)p[i]=0;p=a->np_confirm;for(unsigned i=0;i<16;i++)p[i]=0;}
static void np_begin(struct cp_app *a,unsigned op)
{
    if(a->np_busy || !a->host.np_begin)return;
    a->np_record.head.version=CIUKI_NETWORK_ADMIN_VERSION2;a->np_record.head.size=sizeof(a->np_record);a->np_record.head.operation=op;
    int e=a->host.np_begin(a->host.ctx,&a->np_record);np_clear(a);
    if(e)text(a,C_STATUS,_("The network provider could not start."));else a->np_busy=1;
}
static int np_wins_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;struct cp_app *a=ctx;struct ciuki_network_admin2 next=a->np_record;
    next.head.wins_mode=ui->dialog.items[4].value ? 0u : ui->dialog.items[5].value ? 1u : 2u;
    if(!network_parse(ui->dialog.items[7].text,&next.head.wins[0]) || !network_parse(ui->dialog.items[8].text,&next.head.wins[1]) || strlen(ui->dialog.items[9].text)>=sizeof(next.head.scope)) return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Enter valid WINS addresses and a scope of at most 63 characters."));
    const char *scope=ui->dialog.items[9].text;unsigned label=0;
    for(unsigned i=0;scope[i];i++) {
        if(scope[i]=='.') {if(!label || !scope[i+1])return 1;label=0;}
        else if(!((scope[i]>='A' && scope[i]<='Z') || (scope[i]>='a' && scope[i]<='z') || (scope[i]>='0' && scope[i]<='9') || scope[i]=='-') || ++label>63)return 1;
    }
    strcpy(next.head.scope,scope);a->np_record=next;np_begin(a,CIUKI_NETWORK_ADMIN_SET);return 0;
}
static void np_wins_open(struct cp_app *a)
{
    static struct du_item pages[1];pages[0].text[0]=_("WINS Configuration");   /* the sheet keeps the pointer */
    du_property_sheet(a->ui,9190,_("TCP/IP Properties"),500,360,pages,1);a->ui->dialog.accept=np_wins_accept;a->ui->dialog.accept_ctx=a;
    const char *choices[]={_("Use DHCP for WINS resolution"),_("Enable WINS resolution"),_("Disable WINS resolution")};
    for(unsigned i=0;i<3;i++) {struct du_widget *w=du_property_control(a->ui,4+i,DU_RADIO,9191+(int)i,(struct du_rect){24,44+(int)i*30,450,24},choices[i]);w->total=98;w->value=a->np_record.head.wins_mode==i;}
    char value[16];network_ip(value,a->np_record.head.wins[0]);
    du_property_control(a->ui,11,DU_LABEL,9194,(struct du_rect){24,144,180,20},_("Primary WINS:"));du_property_control(a->ui,7,DU_EDIT,9195,(struct du_rect){210,140,260,24},value);
    network_ip(value,a->np_record.head.wins[1]);du_property_control(a->ui,12,DU_LABEL,9196,(struct du_rect){24,178,180,20},_("Secondary WINS:"));du_property_control(a->ui,8,DU_EDIT,9197,(struct du_rect){210,174,260,24},value);
    du_property_control(a->ui,13,DU_LABEL,9198,(struct du_rect){24,212,180,20},_("NetBIOS scope:"));du_property_control(a->ui,9,DU_EDIT,9199,(struct du_rect){210,208,260,24},a->np_record.head.scope);
    du_property_control(a->ui,10,DU_LABEL,9200,(struct du_rect){24,246,446,36},_("Blank scope uses DHCP option 47. The node type orders the lookup."));
}
static void np_poll(struct cp_app *a)
{
    if(!a->np_busy || !a->host.np_poll)return;struct cp_np_result out;
    if(a->host.np_poll(a->host.ctx,&out)<=0)return;
    a->np_busy=0;if(!out.error)a->np_record=out.record;np_clear(a);
    if(a->np_active)build(a);
    text(a,C_STATUS,out.error==-EBUSY ? _("Disconnect mapped and open network resources before changing bindings.") : out.error==-EACCES ? _("The provider refused the current password or account.") : out.error==-EAGAIN ? _("Provider settings changed. Refresh before applying.") : out.error ? _("The network provider refused this operation. Check the server and retry.") : a->np_password ? _("Provider response received. Passwords are not saved.") : a->machine_locked ? _("You must be an administrator to change clients, bindings or WINS.") : _("Provider configuration is current."));
}
/* fx-bc-nw6: Windows 98 Network > Configuration (Resource Kit chapter 14
 * "Configuring Networks", chapter 16 "Configuring Client for Microsoft
 * Networks"): installed clients, adapters, protocol -> adapter bindings,
 * services, the Primary Network Logon and per-component Properties. Every
 * enabled adapter carries TCP/IP and IPX/SPX in CiukiOS; the configurable
 * bindings are the Microsoft networking ones of each TCP/IP -> adapter. */
enum { NPK_CLIENT=1,NPK_ADAPTER,NPK_IPX,NPK_TCPIP,NPK_SHARING };
static unsigned np_adapters(const struct cp_app *a) { return a->network.count>2 ? 2 : a->network.count; }
static const char *np_adapter_name(const struct cp_app *a,unsigned i)
{ return i<a->network.count && a->network.adapters[i].driver[0] ? a->network.adapters[i].driver : i ? "en1" : "en0"; }
static void np_components(struct cp_app *a)
{
    unsigned n=0,adapters=np_adapters(a);
#define NP_ITEM(kind,index,...) do {a->np_kinds[n]=(kind)|((index)<<8);snprintf(a->np_names[n],sizeof(a->np_names[n]),__VA_ARGS__);a->np_items[n]=(struct du_item){.text={a->np_names[n]}};n++;} while(0)
    if(a->np_record.head.installed&CIUKI_NETWORK_CLIENT)NP_ITEM(NPK_CLIENT,0u,"%s",_("Client for Microsoft Networks"));
    for(unsigned i=0;i<adapters;i++)NP_ITEM(NPK_ADAPTER,i,"%s",np_adapter_name(a,i));
    for(unsigned i=0;i<adapters;i++)NP_ITEM(NPK_IPX,i,_("IPX/SPX-compatible Protocol -> %s"),np_adapter_name(a,i));
    for(unsigned i=0;i<adapters;i++)NP_ITEM(NPK_TCPIP,i,_("TCP/IP -> %s"),np_adapter_name(a,i));
    if(a->host.sharing_open)NP_ITEM(NPK_SHARING,0u,"%s",_("File and printer sharing for Microsoft Networks"));
#undef NP_ITEM
    a->np_count=n;if(a->np_selected>=n)a->np_selected=0;
}
static const char *np_description(const struct cp_app *a)
{
    if(!a->np_count)return _("No network components are installed.");
    switch(a->np_kinds[a->np_selected]&255) {
    case NPK_CLIENT:return _("Client for Microsoft Networks lets you connect to other Windows and CiukiOS computers and servers and use their files and printers.");
    case NPK_ADAPTER:return _("A network adapter is a hardware device that physically connects your computer to a network.");
    case NPK_IPX:return _("IPX/SPX-compatible Protocol is used by NetWare networks and by many network games.");
    case NPK_TCPIP:return _("TCP/IP is the protocol you use to connect to the Internet and wide-area networks.");
    default:return _("File and printer sharing for Microsoft Networks gives you the ability to share your files or printers with other computers.");
    }
}
static void np_configuration(struct cp_app *a)
{
    np_components(a);
    add(a,DU_LABEL,9180,24,76,508,18,_("The following network components are installed:"));
    struct du_widget *w=add(a,DU_LISTVIEW,CP_NP_LIST,24,96,508,118,"");
    w->items=a->np_items;w->count=a->np_count;w->active=(int)a->np_selected;w->view=DU_DETAILS;w->column_count=1;
    w->columns[0]=(struct du_column){_("Network components"),484,0};
    add(a,DU_BUTTON,CP_NP_ADD,24,220,100,24,_("Add..."));
    add(a,DU_BUTTON,CP_NP_REMOVE,132,220,100,24,_("Remove"))->disabled=!a->np_count || (a->np_kinds[a->np_selected]&255)!=NPK_CLIENT;
    add(a,DU_BUTTON,CP_NP_PROPERTIES,240,220,110,24,_("Properties"))->disabled=!a->np_count;
    add(a,DU_LABEL,9181,24,256,180,18,_("Primary Network Logon:"));
    unsigned client=(a->np_record.head.installed&CIUKI_NETWORK_CLIENT)!=0;
    a->np_logons[0]=(struct du_item){.text={client ? _("Client for Microsoft Networks") : _("Windows Logon")}};
    a->np_logons[1]=(struct du_item){.text={_("Windows Logon")}};
    w=add(a,DU_COMBO,CP_NP_PRIMARY,210,252,322,26,"");
    du_combo_set(w,a->np_logons,client ? 2 : 1,client && a->np_record.primary_logon==CIUKI_NETWORK_LOGON_WINDOWS ? 1 : 0);
    if(a->host.sharing_open)add(a,DU_BUTTON,CP_NP_SHARING,24,286,180,24,_("File and Print Sharing..."));
    add(a,DU_BUTTON,CP_NP_WINS,212,286,180,24,_("WINS Configuration..."));
    add(a,DU_CANVAS,CP_NP_DESCRIPTION,24,318,312,44,"")->no_tabstop=1; /* wrapped by np_paint */
    static const char *const node[]={"","b-node","p-node","","m-node","","","","h-node"};
    char line[64];snprintf(line,sizeof(line),_("Node type: %s"),a->np_record.node_type<9 && node[a->np_record.node_type][0] ? node[a->np_record.node_type] : C_("node","unknown"));
    add(a,DU_LABEL,9182,400,290,132,18,line);
}
/* Client for Microsoft Networks Properties: logon validation and options. */
static int np_client_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;struct cp_app *a=ctx;const char *domain=ui->dialog.items[6].text;
    unsigned flags=(a->np_record.logon_flags&(CIUKI_NETWORK_LOGON_REQUIRE|CIUKI_NETWORK_LOGON_SYNC))|(ui->dialog.items[4].value ? CIUKI_NETWORK_LOGON_DOMAIN : 0)|(ui->dialog.items[9].value ? CIUKI_NETWORK_LOGON_RESTORE : 0);
    size_t n=strlen(domain);int bad=n>15 || ((flags&CIUKI_NETWORK_LOGON_DOMAIN) && !n);
    for(size_t i=0;i<n;i++)if((unsigned char)domain[i]<=' ' || strchr("\\/:*?\"<>|,;=+[]",domain[i]))bad=1;
    if(bad) return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Type a Windows NT domain of 1 to 15 characters without spaces."));
    a->np_record.logon_flags=flags;snprintf(a->np_record.logon_domain,sizeof(a->np_record.logon_domain),"%s",domain);
    text(a,C_STATUS,_("Click Apply to save the network configuration."));return 0;
}
static void np_client_open(struct cp_app *a)
{
    static struct du_item pages[1];pages[0].text[0]=_("General");
    du_property_sheet(a->ui,9201,_("Client for Microsoft Networks Properties"),500,370,pages,1);a->ui->dialog.accept=np_client_accept;a->ui->dialog.accept_ctx=a;
    du_property_control(a->ui,11,DU_LABEL,9202,(struct du_rect){24,44,450,20},_("Logon validation"));
    du_property_control(a->ui,4,DU_CHECKBOX,9203,(struct du_rect){24,68,450,24},_("Log on to Windows NT domain"))->value=!!(a->np_record.logon_flags&CIUKI_NETWORK_LOGON_DOMAIN);
    du_property_control(a->ui,5,DU_LABEL,9204,(struct du_rect){44,102,180,20},_("Windows NT domain:"));
    du_property_control(a->ui,6,DU_EDIT,9205,(struct du_rect){230,98,240,24},a->np_record.logon_domain);
    du_property_control(a->ui,7,DU_LABEL,9206,(struct du_rect){24,144,450,20},_("Network logon options"));
    struct du_widget *w=du_property_control(a->ui,8,DU_RADIO,9207,(struct du_rect){24,168,450,24},_("Quick logon"));w->total=97;w->value=!(a->np_record.logon_flags&CIUKI_NETWORK_LOGON_RESTORE);
    w=du_property_control(a->ui,9,DU_RADIO,9208,(struct du_rect){24,198,450,24},_("Logon and restore network connections"));w->total=97;w->value=!!(a->np_record.logon_flags&CIUKI_NETWORK_LOGON_RESTORE);
    du_property_control(a->ui,10,DU_LABEL,9209,(struct du_rect){24,232,450,40},_("Quick logon connects network drives when you first use them."));
}
/* TCP/IP -> adapter Properties, Bindings tab: the components that use it. */
static unsigned np_binding_index;
static int np_bindings_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;struct cp_app *a=ctx;uint32_t bit=1u<<np_binding_index;
    if(ui->dialog.items[4].value)a->np_record.head.bindings|=bit;else a->np_record.head.bindings&=~bit;
    if(ui->dialog.items[5].value)a->np_record.sharing_bindings|=bit;else a->np_record.sharing_bindings&=~bit;
    text(a,C_STATUS,_("Click Apply to save the network configuration."));return 0;
}
static void np_bindings_open(struct cp_app *a,unsigned kind,unsigned index)
{
    static struct du_item pages[1];static char title[96];pages[0].text[0]=_("Bindings");
    snprintf(title,sizeof(title),kind==NPK_TCPIP ? _("TCP/IP Properties (%s)") : kind==NPK_IPX ? _("IPX/SPX-compatible Protocol Properties (%s)") : _("%s Properties"),np_adapter_name(a,index));
    du_property_sheet(a->ui,9210,title,500,330,pages,1);a->ui->dialog.accept_ctx=a;
    if(kind==NPK_ADAPTER) {
        du_property_control(a->ui,6,DU_LABEL,9211,(struct du_rect){24,44,450,40},_("Click the protocols that this adapter will use:"));
        du_property_control(a->ui,4,DU_CHECKBOX,9212,(struct du_rect){24,90,450,24},_("TCP/IP"))->value=1;
        du_property_control(a->ui,5,DU_CHECKBOX,9213,(struct du_rect){24,120,450,24},_("IPX/SPX-compatible Protocol"))->value=1;
        a->ui->dialog.items[4].disabled=a->ui->dialog.items[5].disabled=1;
        du_property_control(a->ui,7,DU_LABEL,9214,(struct du_rect){24,160,450,60},_("Every adapter carries both protocols in CiukiOS."));
        return;
    }
    du_property_control(a->ui,6,DU_LABEL,9211,(struct du_rect){24,44,450,40},_("Click the network components that will communicate using this protocol."));
    struct du_widget *client=du_property_control(a->ui,4,DU_CHECKBOX,9212,(struct du_rect){24,90,450,24},_("Client for Microsoft Networks"));
    struct du_widget *share=du_property_control(a->ui,5,DU_CHECKBOX,9213,(struct du_rect){24,120,450,24},_("File and printer sharing for Microsoft Networks"));
    if(kind==NPK_IPX) {
        client->disabled=share->disabled=1;
        du_property_control(a->ui,7,DU_LABEL,9214,(struct du_rect){24,160,450,60},_("NetBIOS over IPX is not available in CiukiOS."));
        return;
    }
    np_binding_index=index;a->ui->dialog.accept=np_bindings_accept;
    client->value=!!(a->np_record.head.bindings&(1u<<index));client->disabled=!(a->np_record.head.installed&CIUKI_NETWORK_CLIENT);
    share->value=!!(a->np_record.sharing_bindings&(1u<<index));share->disabled=!a->host.sharing_open;
    if(a->machine_locked)client->disabled=share->disabled=1;
}
static int np_configuration_event(struct cp_app *a,const struct du_event *e)
{
    if(a->np_password)return 0;
    if(e->id==CP_NP_LIST && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->np_count) {
        a->np_selected=(unsigned)e->index;build(a);return 1;
    }
    if(e->id==CP_NP_PRIMARY && e->type==DU_EV_SELECT && e->index>=0) {
        unsigned client=(a->np_record.head.installed&CIUKI_NETWORK_CLIENT)!=0;
        a->np_record.primary_logon=client && e->index==0 ? CIUKI_NETWORK_LOGON_CLIENT : CIUKI_NETWORK_LOGON_WINDOWS;return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==CP_NP_SHARING && a->host.sharing_open) {if(a->host.sharing_open(a->host.ctx))text(a,C_STATUS,_("File and Printer Sharing could not be opened."));return 1;}
    if(e->id==CP_NP_ADD) {
        if(a->machine_locked)return 1;
        if(a->np_record.head.installed&CIUKI_NETWORK_CLIENT) {text(a,C_STATUS,_("All available network components are already installed."));return 1;}
        /* Windows 98 Setup makes the added client the Primary Network Logon. */
        a->np_record.head.installed|=CIUKI_NETWORK_CLIENT|CIUKI_NETWORK_TCPIP;a->np_record.primary_logon=CIUKI_NETWORK_LOGON_CLIENT;
        if(!a->np_record.head.bindings)a->np_record.head.bindings=3;
        a->np_selected=0;build(a);text(a,C_STATUS,_("Client for Microsoft Networks added. Click Apply to save."));return 1;
    }
    if(e->id==CP_NP_REMOVE) {
        if(a->machine_locked || !a->np_count || (a->np_kinds[a->np_selected]&255)!=NPK_CLIENT)return 1;
        a->np_record.head.installed&=~CIUKI_NETWORK_CLIENT;a->np_record.primary_logon=CIUKI_NETWORK_LOGON_WINDOWS;
        a->np_selected=0;build(a);text(a,C_STATUS,_("Client for Microsoft Networks removed. Click Apply to save."));return 1;
    }
    if(e->id==CP_NP_PROPERTIES && a->np_count) {
        unsigned kind=a->np_kinds[a->np_selected]&255,index=a->np_kinds[a->np_selected]>>8;
        if(kind==NPK_CLIENT) {if(!a->machine_locked)np_client_open(a);}
        else if(kind==NPK_SHARING) {if(a->host.sharing_open && a->host.sharing_open(a->host.ctx))text(a,C_STATUS,_("File and Printer Sharing could not be opened."));}
        else np_bindings_open(a,kind,index);
        return 1;
    }
    return 0;
}
static void np_build(struct cp_app *a)
{
    add(a,DU_BUTTON,CP_NP_BACK,24,44,120,24,_("Back"));add(a,DU_BUTTON,CP_NP_REFRESH,390,44,142,24,_("Refresh"));
    if(a->np_password) {
        add(a,DU_LABEL,9180,24,84,508,18,_("Microsoft Network password (remote account)"));
        add(a,DU_LABEL,9181,24,116,160,18,_("Server:"));add(a,DU_EDIT,CP_NP_SERVER,190,112,342,24,a->np_record.head.server);
        add(a,DU_LABEL,9182,24,152,160,18,_("User name:"));add(a,DU_EDIT,CP_NP_USER,190,148,342,24,a->np_record.head.user);
        const char *names[]={_("Current password:"),_("New password:"),_("Confirm password:")};
        for(unsigned i=0;i<3;i++) {add(a,DU_LABEL,9183+(int)i,24,196+(int)i*34,160,20,names[i]);add(a,DU_CANVAS,CP_NP_OLD+(int)i,190,192+(int)i*34,342,24,"");}
        add(a,DU_LABEL,9186,24,306,508,18,_("Use 1 to 14 ASCII characters for this network password."));
    } else np_configuration(a);
    add(a,DU_BUTTON,CP_NP_APPLY,344,338,188,24,a->np_password ? _("Change Password") : _("Apply"))->disabled=a->np_busy;
    if(a->machine_locked && !a->np_password)for(unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *w=&a->ui->widgets[i];
        if(w->id==CP_NP_WINS || w->id==CP_NP_APPLY || w->id==CP_NP_ADD || w->id==CP_NP_REMOVE || w->id==CP_NP_PRIMARY)w->disabled=1;
    }
    if(a->np_busy)for(unsigned i=0;i<a->ui->count;i++)if(a->ui->widgets[i].id>=CP_NP_BACK && a->ui->widgets[i].id<=CP_NP_LAST)a->ui->widgets[i].disabled=1;
}
static void np_paint(struct cp_app *a)
{
    if(!a->np_active)return;
    if(!a->np_password) {
        struct du_widget *w=du_get(a->ui,CP_NP_DESCRIPTION);
        if(w) {du_fill(&a->ui->canvas,w->box,DU_FACE);du_text_wrap(&a->ui->canvas,w->box,np_description(a),DU_INK);}
        return;
    }
    const char *values[]={a->np_record.head.old_password,a->np_record.head.password,a->np_confirm};
    for(unsigned i=0;i<3;i++) {struct du_widget *w=du_get(a->ui,CP_NP_OLD+(int)i);if(!w)continue;char stars[16];size_t n=strlen(values[i]);memset(stars,'*',n);stars[n]=0;du_masked_field(w,stars,6);du_fill(&a->ui->canvas,w->box,DU_WINDOW);du_edge(&a->ui->canvas,w->box,DU_SUNKEN);du_text_fit(&a->ui->canvas,w->box.x+6,w->box.y+5,w->box.w-12,stars,DU_INK);}
}
static int np_event(struct cp_app *a,const struct du_event *e)
{
    if((e->id==CP_NP_OPEN || e->id==CP_NP_PASSWORDS) && e->type==DU_EV_ACTIVATE && a->host.np_begin) {a->np_active=1;a->np_password=e->id==CP_NP_PASSWORDS;np_clear(a);build(a);np_begin(a,CIUKI_NETWORK_ADMIN_GET);return 1;}
    if(!a->np_active)return 0;if(a->np_busy)return e->id>=CP_NP_BACK && e->id<=CP_NP_LAST;
    if(np_configuration_event(a,e))return 1;
    if(e->type==DU_EV_KEY && e->id>=CP_NP_OLD && e->id<=CP_NP_CONFIRM) {
        char *s=e->id==CP_NP_OLD ? a->np_record.head.old_password : e->id==CP_NP_NEW ? a->np_record.head.password : a->np_confirm;size_t n=strlen(s);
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
            if(!*server || !*user || strlen(server)>=256 || strlen(user)>=128 || !a->np_record.head.password[0] || strcmp(a->np_record.head.password,a->np_confirm)) {text(a,C_STATUS,_("Enter server, user and matching new passwords."));return 1;}
            strcpy(a->np_record.head.server,server);strcpy(a->np_record.head.user,user);np_begin(a,CIUKI_NETWORK_ADMIN_PASSWORD);
        } else np_begin(a,CIUKI_NETWORK_ADMIN_SET); /* the Configuration page edits np_record in place */
        return 1;
    }
    return 0;
}
