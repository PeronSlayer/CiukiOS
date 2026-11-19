/* Dial-Up Networking sheet. Password belongs only to the submitted job. */
static void dun_start(struct cp_app *a,unsigned operation)
{
    if(a->dun_busy || !a->host.dun_begin)return;
    struct cp_dun_request q={.operation=operation,.index=a->dun_selected,.generation=a->dun.generation,.live=a->dun.live};
    q.entry=a->dun.entries[a->dun_selected];
    if(operation==CP_DUN_CONNECT || operation==CP_DUN_SAVE) {
        int ids[]={CP_DUN_NAME,CP_DUN_PHONE,CP_DUN_USER,CP_DUN_PASSWORD};
        char *dest[]={q.entry.name,q.entry.connection.phone,q.entry.connection.user,q.entry.connection.password};
        size_t caps[]={sizeof(q.entry.name),sizeof(q.entry.connection.phone),sizeof(q.entry.connection.user),sizeof(q.entry.connection.password)};
        for(unsigned i=0;i<4;i++) {const char *s=i==3 ? a->dun_password : du_get(a->ui,ids[i])->text;if(strlen(s)>=caps[i]) {text(a,C_STATUS,_("A connection field is too long."));return;}strcpy(dest[i],s);}
        uint32_t values[3];int number[]={CP_DUN_PORT,CP_DUN_BAUD,CP_DUN_IDLE};
        for(unsigned i=0;i<3;i++) {const char *s=du_get(a->ui,number[i])->text;if(!system_uint(s,strlen(s),10,&values[i])) {text(a,C_STATUS,_("Enter a COM number, baud and idle timeout."));return;}}
        if(values[0]<1 || values[0]>8 || !values[1] || values[1]>115200 || values[2]>86400) {text(a,C_STATUS,_("COM: 1..8; baud: 1..115200; idle: 0..86400 seconds."));return;}
        if(du_get(a->ui,CP_DUN_VPN)->value==1 && !q.entry.connection.phone[0]) {text(a,C_STATUS,_("Type the host name or IP address of the VPN server."));return;}
        q.entry.connection.port=values[0]-1;q.entry.connection.baud=values[1];q.entry.connection.idle_seconds=values[2];
        int vpn=du_get(a->ui,CP_DUN_VPN)->value==1;
        q.entry.connection.flags=(du_get(a->ui,CP_DUN_AUTH)->value ? 1u : 0u)|(du_get(a->ui,CP_DUN_ENCRYPT)->value ? 2u : 0u)|(du_get(a->ui,CP_DUN_ROUTE)->value ? 4u : 0u)|
            (!vpn && du_get(a->ui,CP_DUN_DIRECT)->value ? 8u : 0u)|(vpn ? CIUKI_DUN_VPN : 0u)|(du_get(a->ui,CP_DUN_COMPRESS)->value ? CIUKI_DUN_COMPRESS : 0u);
    }
    a->dun_operation=operation;a->dun_next=a->ui->now+1000000000ull;
    int e=a->host.dun_begin(a->host.ctx,&q);
    volatile char *p=q.entry.connection.password;for(unsigned i=0;i<sizeof(q.entry.connection.password);i++)p[i]=0;
    memset(a->dun_password,0,sizeof(a->dun_password));du_invalidate_widget(a->ui,CP_DUN_PASSWORD);
    if(!e)a->dun_busy=1;else text(a,C_STATUS,_("The Dial-Up service could not start."));
}
static void dun_note(struct cp_app *a)
{
    const char *const states[]={_("Disconnected"),_("Dialing"),_("Verifying user name and password"),_("Connected"),_("Connection failed")};
    const char *const tunnel[]={_("Disconnected"),_("Connecting to the VPN server"),_("Verifying user name and password"),_("Connected through the VPN"),_("Connection failed")};
    const char *const *names=a->dun.live.flags&CIUKI_DUN_VPN ? tunnel : states;
    int e=a->dun.error ? a->dun.error : a->dun.live.error;char status[160];
    if(e)snprintf(status,sizeof(status),_("%s (error %d). Refresh or retry."),names[a->dun.live.state<=4 ? a->dun.live.state : 4],e);
    else snprintf(status,sizeof(status),_("%s. Passwords are never saved."),a->dun_busy ? _("Working") : names[a->dun.live.state<=4 ? a->dun.live.state : 4]);
    text(a,C_STATUS,status);
}
static void dun_poll(struct cp_app *a)
{
    if(!a->dun_busy || !a->host.dun_poll)return;
    if(a->host.dun_poll(a->host.ctx,&a->dun)<=0)return;
    /* fx-notify: "dial-up connected" when a dial this window started (or
     * watched dialing) reaches Connected; an existing connection is quiet. */
    static unsigned seen;
    unsigned state=a->dun.live.state;
    if(state==3 && seen!=3 && (seen==1 || seen==2 || a->dun_operation==CP_DUN_CONNECT) && !a->dun.error && !a->dun.live.error && a->host.notify) {
        const char *name=a->dun.entries[a->dun_selected<CP_DUN_ENTRIES ? a->dun_selected : 0].name;
        const char *how=a->dun.live.flags&CIUKI_DUN_VPN ? _("Connected through the VPN") : _("Connected");
        char body[160];
        if(name[0])snprintf(body,sizeof(body),"%s to %.100s.",how,name); else snprintf(body,sizeof(body),"%s.",how);
        a->host.notify(a->host.ctx,_("Dial-up connected"),body,"network-transmit-receive","network.connected",NULL,NULL);
    }
    seen=state;
    a->dun_busy=0;if(a->page==CP_INTERNET && a->internet_tab==7) {if(a->dun_operation!=CP_DUN_STATUS)build(a);else dun_note(a);}
}
static void dun_build(struct cp_app *a)
{
    struct cp_dun_entry *entry=&a->dun.entries[a->dun_selected];
    if(!entry->name[0] && !entry->connection.baud) {entry->connection.baud=57600;entry->connection.flags=CIUKI_DUN_DEFAULT_ROUTE|CIUKI_DUN_COMPRESS;}   /* Windows 98 defaults: default gateway, software compression */
    add(a,DU_BUTTON,CP_DUN_BACK,24,40,120,24,_("Connections"));
    add(a,DU_BUTTON,CP_DUN_REFRESH,390,40,142,24,_("Refresh status"));
    for(unsigned i=0;i<CP_DUN_ENTRIES;i++)a->dun_items[i]=(struct du_item){.text={a->dun.entries[i].name[0] ? a->dun.entries[i].name : _("(New connection)")}};
    struct du_widget *w=add(a,DU_COMBO,CP_DUN_LIST,24,76,508,24,"");w->items=a->dun_items;w->count=CP_DUN_ENTRIES;w->value=(int)a->dun_selected;
    const int ids[]={CP_DUN_NAME,CP_DUN_PHONE,CP_DUN_USER,CP_DUN_PASSWORD};
    /* Windows 98 "Make New Connection": a modem/cable device or the
     * Microsoft VPN Adapter, whose "phone number" is the server's host name
     * or IP address (Resource Kit wrkc19_8). */
    int vpn=!!(entry->connection.flags&CIUKI_DUN_VPN);
    const char *labels[]={_("Name:"),vpn ? _("VPN server:") : _("Phone number:"),_("User name:"),_("Password:")};
    const char *values[]={entry->name,entry->connection.phone,entry->connection.user,""};
    for(unsigned i=0;i<4;i++) {add(a,DU_LABEL,8950+(int)i,24,110+(int)i*30,116,20,labels[i]);w=add(a,i==3 ? DU_CANVAS : DU_EDIT,ids[i],148,106+(int)i*30,i ? 384 : 220,24,values[i]);}
    if(vpn)du_set_tip(du_get(a->ui,CP_DUN_PHONE),_("Host name or IP address of the VPN server"));
    a->dun_types[0]=(struct du_item){.text={_("Modem or cable")}};a->dun_types[1]=(struct du_item){.text={_("VPN adapter")}};
    w=add(a,DU_COMBO,CP_DUN_VPN,376,106,156,24,"");w->items=a->dun_types;w->count=2;w->value=vpn;
    char value[20];const int nums[]={CP_DUN_PORT,CP_DUN_BAUD,CP_DUN_IDLE};
    unsigned ns[]={entry->connection.port+1,entry->connection.baud ? entry->connection.baud : 57600,entry->connection.idle_seconds};
    add(a,DU_LABEL,8954,24,230,508,18,_("COM port                 Baud                          Idle timeout (seconds)"));
    for(unsigned i=0;i<3;i++) {snprintf(value,sizeof(value),"%u",ns[i]);add(a,DU_EDIT,nums[i],24+(int)i*174,250,160,24,value);}
    const int bits[]={CP_DUN_AUTH,CP_DUN_ENCRYPT,CP_DUN_ROUTE,CP_DUN_DIRECT};
    const char *names[]={_("Require encrypted password"),_("Require data encryption"),_("Use default gateway"),_("Direct serial cable (no dial)")};
    for(unsigned i=0;i<4;i++)add(a,DU_CHECKBOX,bits[i],24+(int)(i%2)*260,274+(int)(i/2)*22,254,22,names[i])->value=!!(entry->connection.flags&(1u<<i));
    /* Windows 98 Server Types > Enable software compression (MPPC, RFC 2118). */
    add(a,DU_CHECKBOX,CP_DUN_COMPRESS,24,318,254,22,_("Enable software compression"))->value=!!(entry->connection.flags&CIUKI_DUN_COMPRESS);
    if(vpn) {
        /* The tunnel has no serial line: port, speed and cable do not apply. */
        static const int serial[]={CP_DUN_PORT,CP_DUN_BAUD,CP_DUN_DIRECT};
        for(unsigned i=0;i<3;i++)du_get(a->ui,serial[i])->disabled=1;
        du_get(a->ui,CP_DUN_DIRECT)->value=0;
    }
    add(a,DU_BUTTON,CP_DUN_STORE,24,346,118,24,_("Save"));add(a,DU_BUTTON,CP_DUN_DELETE,150,346,118,24,_("Remove"));
    add(a,DU_BUTTON,CP_DUN_DIAL,276,346,122,24,_("Connect"));add(a,DU_BUTTON,CP_DUN_HANGUP,406,346,126,24,_("Disconnect"));
    dun_note(a);
    if(a->dun_busy)for(unsigned i=0;i<a->ui->count;i++)if(a->ui->widgets[i].id>=CP_DUN_BACK && a->ui->widgets[i].id<=CP_DUN_VPN)a->ui->widgets[i].disabled=1;
}
static int dun_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_INTERNET)return 0;
    if(e->id==CP_DUN_OPEN && e->type==DU_EV_ACTIVATE) {a->internet_tab=7;build(a);dun_start(a,CP_DUN_READ);return 1;}
    if(a->internet_tab!=7)return 0;
    if(e->id==CP_DUN_PASSWORD && e->type==DU_EV_KEY) {
        size_t n=strlen(a->dun_password);
        if(e->key==DU_KEY_BACKSPACE && n)a->dun_password[n-1]=0;
        else if(e->ch>=32 && e->ch<=126 && n+1<sizeof(a->dun_password)) {a->dun_password[n]=(char)e->ch;a->dun_password[n+1]=0;}
        du_invalidate_widget(a->ui,CP_DUN_PASSWORD);return 1;
    }
    if(e->id==CP_DUN_LIST && e->type==DU_EV_SELECT && e->index>=0 && e->index<CP_DUN_ENTRIES) {a->dun_selected=(unsigned)e->index;build(a);dun_start(a,CP_DUN_STATUS);return 1;}
    if(e->id==CP_DUN_VPN && e->type==DU_EV_SELECT && (e->index==0 || e->index==1)) {
        /* Keep what was typed while the form switches device type. */
        struct cp_dun_entry *entry=&a->dun.entries[a->dun_selected];
        int ids[]={CP_DUN_NAME,CP_DUN_PHONE,CP_DUN_USER};char *dest[]={entry->name,entry->connection.phone,entry->connection.user};
        size_t caps[]={sizeof(entry->name),sizeof(entry->connection.phone),sizeof(entry->connection.user)};
        for(unsigned i=0;i<3;i++)snprintf(dest[i],caps[i],"%s",du_get(a->ui,ids[i])->text);
        entry->connection.flags=(du_get(a->ui,CP_DUN_AUTH)->value ? CIUKI_DUN_ENCRYPTED_PASSWORD : 0u)|(du_get(a->ui,CP_DUN_ENCRYPT)->value ? CIUKI_DUN_ENCRYPT_DATA : 0u)|
            (du_get(a->ui,CP_DUN_ROUTE)->value ? CIUKI_DUN_DEFAULT_ROUTE : 0u)|(du_get(a->ui,CP_DUN_COMPRESS)->value ? CIUKI_DUN_COMPRESS : 0u)|(e->index ? CIUKI_DUN_VPN : du_get(a->ui,CP_DUN_DIRECT)->value ? CIUKI_DUN_DIRECT : 0u);
        if(!entry->connection.baud)entry->connection.baud=57600;
        build(a);return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==CP_DUN_BACK) {a->internet_tab=3;build(a);return 1;}
    unsigned op=e->id==CP_DUN_STORE ? CP_DUN_SAVE : e->id==CP_DUN_DELETE ? CP_DUN_REMOVE : e->id==CP_DUN_DIAL ? CP_DUN_CONNECT : e->id==CP_DUN_HANGUP ? CP_DUN_DISCONNECT : CP_DUN_READ;
    if(e->id>=CP_DUN_STORE && e->id<=CP_DUN_REFRESH) {dun_start(a,op);return 1;}
    return 0;
}

static void dun_paint(struct cp_app *a)
{
    if(a->page!=CP_INTERNET || a->internet_tab!=7)return;
    struct du_widget *w=du_get(a->ui,CP_DUN_PASSWORD);if(!w)return;
    char stars[128];size_t n=strlen(a->dun_password);memset(stars,'*',n);stars[n]=0;du_masked_field(w,stars,6);
    du_fill(&a->ui->canvas,w->box,DU_WINDOW);du_edge(&a->ui->canvas,w->box,DU_SUNKEN);
    du_text_fit(&a->ui->canvas,w->box.x+6,w->box.y+5,w->box.w-12,stars,DU_INK);
}

static void dun_tick(struct cp_app *a)
{
    if(a->page==CP_INTERNET && a->internet_tab==7 && !a->dun_busy && a->dun.live.state>=CIUKI_DUN_DIALING && a->dun.live.state<=CIUKI_DUN_CONNECTED && a->ui->now>=a->dun_next)dun_start(a,CP_DUN_STATUS);
}
