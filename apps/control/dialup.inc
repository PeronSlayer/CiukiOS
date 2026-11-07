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
        for(unsigned i=0;i<4;i++) {const char *s=i==3 ? a->dun_password : du_get(a->ui,ids[i])->text;if(strlen(s)>=caps[i]) {text(a,C_STATUS,"A connection field is too long.");return;}strcpy(dest[i],s);}
        uint32_t values[3];int number[]={CP_DUN_PORT,CP_DUN_BAUD,CP_DUN_IDLE};
        for(unsigned i=0;i<3;i++) {const char *s=du_get(a->ui,number[i])->text;if(!system_uint(s,strlen(s),10,&values[i])) {text(a,C_STATUS,"Enter a COM number, baud and idle timeout.");return;}}
        if(values[0]<1 || values[0]>8 || !values[1] || values[1]>115200 || values[2]>86400) {text(a,C_STATUS,"COM: 1..8; baud: 1..115200; idle: 0..86400 seconds.");return;}
        q.entry.connection.port=values[0]-1;q.entry.connection.baud=values[1];q.entry.connection.idle_seconds=values[2];
        q.entry.connection.flags=(du_get(a->ui,CP_DUN_AUTH)->value ? 1u : 0u)|(du_get(a->ui,CP_DUN_ENCRYPT)->value ? 2u : 0u)|(du_get(a->ui,CP_DUN_ROUTE)->value ? 4u : 0u)|(du_get(a->ui,CP_DUN_DIRECT)->value ? 8u : 0u);
    }
    a->dun_operation=operation;a->dun_next=a->ui->now+1000000000ull;
    int e=a->host.dun_begin(a->host.ctx,&q);
    volatile char *p=q.entry.connection.password;for(unsigned i=0;i<sizeof(q.entry.connection.password);i++)p[i]=0;
    memset(a->dun_password,0,sizeof(a->dun_password));du_invalidate_widget(a->ui,CP_DUN_PASSWORD);
    if(!e)a->dun_busy=1;else text(a,C_STATUS,"The Dial-Up service could not start.");
}
static void dun_note(struct cp_app *a)
{
    static const char *const states[]={"Disconnected","Dialing","Verifying user name and password","Connected","Connection failed"};
    int e=a->dun.error ? a->dun.error : a->dun.live.error;char status[160];
    if(e)snprintf(status,sizeof(status),"%s (error %d). Refresh or retry.",states[a->dun.live.state<=4 ? a->dun.live.state : 4],e);
    else snprintf(status,sizeof(status),"%s. Passwords are never saved.",a->dun_busy ? "Working" : states[a->dun.live.state<=4 ? a->dun.live.state : 4]);
    text(a,C_STATUS,status);
}
static void dun_poll(struct cp_app *a)
{
    if(!a->dun_busy || !a->host.dun_poll)return;
    if(a->host.dun_poll(a->host.ctx,&a->dun)<=0)return;
    a->dun_busy=0;if(a->page==CP_INTERNET && a->internet_tab==7) {if(a->dun_operation!=CP_DUN_STATUS)build(a);else dun_note(a);}
}
static void dun_build(struct cp_app *a)
{
    struct cp_dun_entry *entry=&a->dun.entries[a->dun_selected];
    if(!entry->name[0] && !entry->connection.baud) {entry->connection.baud=57600;entry->connection.flags=CIUKI_DUN_DEFAULT_ROUTE;}
    add(a,DU_BUTTON,CP_DUN_BACK,24,40,120,24,"Connections");
    add(a,DU_BUTTON,CP_DUN_REFRESH,390,40,142,24,"Refresh status");
    for(unsigned i=0;i<CP_DUN_ENTRIES;i++)a->dun_items[i]=(struct du_item){.text={a->dun.entries[i].name[0] ? a->dun.entries[i].name : "(New connection)"}};
    struct du_widget *w=add(a,DU_COMBO,CP_DUN_LIST,24,76,508,24,"");w->items=a->dun_items;w->count=CP_DUN_ENTRIES;w->value=(int)a->dun_selected;
    const int ids[]={CP_DUN_NAME,CP_DUN_PHONE,CP_DUN_USER,CP_DUN_PASSWORD};
    const char *labels[]={"Name:","Phone number:","User name:","Password:"};
    const char *values[]={entry->name,entry->connection.phone,entry->connection.user,""};
    for(unsigned i=0;i<4;i++) {add(a,DU_LABEL,8950+(int)i,24,110+(int)i*30,116,20,labels[i]);w=add(a,i==3 ? DU_CANVAS : DU_EDIT,ids[i],148,106+(int)i*30,384,24,values[i]);}
    char value[20];const int nums[]={CP_DUN_PORT,CP_DUN_BAUD,CP_DUN_IDLE};
    unsigned ns[]={entry->connection.port+1,entry->connection.baud ? entry->connection.baud : 57600,entry->connection.idle_seconds};
    add(a,DU_LABEL,8954,24,230,508,18,"COM port                 Baud                          Idle timeout (seconds)");
    for(unsigned i=0;i<3;i++) {snprintf(value,sizeof(value),"%u",ns[i]);add(a,DU_EDIT,nums[i],24+(int)i*174,250,160,24,value);}
    const int bits[]={CP_DUN_AUTH,CP_DUN_ENCRYPT,CP_DUN_ROUTE,CP_DUN_DIRECT};
    const char *names[]={"Require encrypted password","Require data encryption","Use default gateway","Direct serial cable (no dial)"};
    for(unsigned i=0;i<4;i++)add(a,DU_CHECKBOX,bits[i],24+(int)(i%2)*260,282+(int)(i/2)*24,254,22,names[i])->value=!!(entry->connection.flags&(1u<<i));
    add(a,DU_BUTTON,CP_DUN_STORE,24,338,118,24,"Save");add(a,DU_BUTTON,CP_DUN_DELETE,150,338,118,24,"Remove");
    add(a,DU_BUTTON,CP_DUN_DIAL,276,338,122,24,"Connect");add(a,DU_BUTTON,CP_DUN_HANGUP,406,338,126,24,"Disconnect");
    dun_note(a);
    if(a->dun_busy)for(unsigned i=0;i<a->ui->count;i++)if(a->ui->widgets[i].id>=CP_DUN_BACK && a->ui->widgets[i].id<=CP_DUN_REFRESH)a->ui->widgets[i].disabled=1;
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
    if(e->id==CP_DUN_LIST && e->type==DU_EV_SELECT && e->index>=0 && e->index<CP_DUN_ENTRIES) {a->dun_selected=(unsigned)e->index;build(a);return 1;}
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
    char stars[128];size_t n=strlen(a->dun_password);memset(stars,'*',n);stars[n]=0;
    du_fill(&a->ui->canvas,w->box,DU_WINDOW);du_edge(&a->ui->canvas,w->box,DU_SUNKEN);
    du_text_fit(&a->ui->canvas,w->box.x+6,w->box.y+5,w->box.w-12,stars,DU_INK);
}

static void dun_tick(struct cp_app *a)
{
    if(a->page==CP_INTERNET && a->internet_tab==7 && !a->dun_busy && a->dun.live.state>=CIUKI_DUN_DIALING && a->dun.live.state<=CIUKI_DUN_CONNECTED && a->ui->now>=a->dun_next)dun_start(a,CP_DUN_STATUS);
}
