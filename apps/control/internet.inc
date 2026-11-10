/* Internet Properties: General, History, Security, Connections and Programs. */
enum { I_HOME=1700,I_PROXY,I_PORT,I_CACHE,I_APPLY,I_DAYS,I_CLEAR,I_TRUSTED,I_RESTRICTED,
       I_SCRIPT0,I_SCRIPT1,I_SCRIPT2,I_SCRIPT3,I_USER,I_PASSWORD,I_BYPASS,I_DEFAULT,I_PROGRAMS,I_SEARCH,I_POLICY=1750,I_BLOCKED,I_ADVISOR,I_TAB0=1720 };
static int internet_capture(struct cp_app *a)
{
    struct cp_internet_options *o=&a->internet;char *end;
    if(a->internet_tab==0) {
        if(strlen(du_get(a->ui,I_HOME)->text)>=sizeof(o->home) || strlen(du_get(a->ui,I_PROXY)->text)>=sizeof(o->proxy))return -1;
        strcpy(o->home,du_get(a->ui,I_HOME)->text);strcpy(o->proxy,du_get(a->ui,I_PROXY)->text);
        if(strlen(du_get(a->ui,I_SEARCH)->text)>=sizeof(o->search))return -1;
        strcpy(o->search,du_get(a->ui,I_SEARCH)->text);
        const char *value=du_get(a->ui,I_PORT)->text;unsigned long n=strtoul(value,&end,10);
        if(!*value || *end || !n || n>65535)return -1;o->port=(unsigned)n;
        value=du_get(a->ui,I_CACHE)->text;n=strtoul(value,&end,10);if(!*value || *end || n>16)return -1;o->cache_mb=(unsigned)n;
    } else if(a->internet_tab==1) {
        const char *value=du_get(a->ui,I_DAYS)->text;unsigned long n=strtoul(value,&end,10);
        if(!*value || *end || n>999)return -1;o->history_days=(unsigned)n;
    } else if(a->internet_tab==2) {
        if(strlen(du_get(a->ui,I_TRUSTED)->text)>=sizeof(o->trusted) || strlen(du_get(a->ui,I_RESTRICTED)->text)>=sizeof(o->restricted))return -1;
        strcpy(o->trusted,du_get(a->ui,I_TRUSTED)->text);strcpy(o->restricted,du_get(a->ui,I_RESTRICTED)->text);
        for(unsigned i=0;i<4;i++)o->scripts[i]=!!du_get(a->ui,I_SCRIPT0+(int)i)->value;
    } else if(a->internet_tab==3) {
        if(strlen(du_get(a->ui,I_USER)->text)>=sizeof(o->proxy_user) || strlen(du_get(a->ui,I_PASSWORD)->text)>=sizeof(o->proxy_password))return -1;
        strcpy(o->proxy_user,du_get(a->ui,I_USER)->text);
        /* An unchanged placeholder keeps the saved password. */
        if(strcmp(du_get(a->ui,I_PASSWORD)->text,"********"))strcpy(o->proxy_password,du_get(a->ui,I_PASSWORD)->text);
        o->bypass_local=!!du_get(a->ui,I_BYPASS)->value;
    } else if(a->internet_tab==5) {
        const char *s=du_get(a->ui,I_BLOCKED)->text;
        if(strlen(s)>=sizeof(o->blocked))return -1;
        strcpy(o->blocked,s);
    }
    return internet_valid(o)?0:-1;
}
static int internet_policy_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;
    for(unsigned zone=0;zone<4;zone++) {
        a->internet.cookies[zone]=!!ui->dialog.items[4+zone*3].value;
        a->internet.forms[zone]=!!ui->dialog.items[5+zone*3].value;
        a->internet.downloads[zone]=!!ui->dialog.items[6+zone*3].value;
    }
    text(a,C_STATUS,_("Security changes are pending. Choose Apply to save."));
    return 0;
}
static void internet_policy_open(struct cp_app *a)
{
    static struct du_item pages[1];   /* the sheet keeps the pointer */
    pages[0].text[0]=_("Custom Level");
    const char *const zones[]={_("Internet"),_("Local intranet"),_("Trusted sites"),_("Restricted sites")};
    du_property_sheet(a->ui,I_POLICY,_("Security Settings"),516,300,pages,1);
    a->ui->dialog.accept=internet_policy_accept;a->ui->dialog.accept_ctx=a;
    snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),"%s",_("Enable an action for each zone. Restricted sites take precedence."));
    du_property_control(a->ui,16,DU_LABEL,1760,(struct du_rect){170,70,320,18},_("Cookies      Submit forms      Downloads"));
    for(unsigned zone=0;zone<4;zone++) {
        du_property_control(a->ui,17+zone,DU_LABEL,1761+(int)zone,(struct du_rect){20,96+(int)zone*28,144,22},zones[zone]);
        for(unsigned action=0;action<3;action++) {
            struct du_widget *w=du_property_control(a->ui,4+zone*3+action,DU_CHECKBOX,1770+(int)zone*3+(int)action,
                (struct du_rect){174+(int)action*106,96+(int)zone*28,100,22},_("Allow"));
            if(w)w->value=(int)(action==0?a->internet.cookies[zone]:action==1?a->internet.forms[zone]:a->internet.downloads[zone]);
        }
    }
}
static int internet_advisor_accept(struct du_ui *ui,int button,void *ctx)
{
    struct cp_app *a=ctx;if(button==1 || a->machine_locked)return 0;
    struct cp_internet_options *next=malloc(sizeof(*next));if(!next)return 1;*next=a->internet;
    next->advisor=!!ui->dialog.items[4].value;next->unrated=!!ui->dialog.items[5].value;
    for(unsigned i=0;i<4;i++)next->ratings[i]=(unsigned)ui->dialog.items[6+i].value;
    if(strlen(ui->dialog.items[10].text)>=sizeof(next->approved)) { free(next);return 1; }
    strcpy(next->approved,ui->dialog.items[10].text);
    if(!internet_valid(next)) { free(next);du_set_text(&ui->dialog.items[11],_("Enter exact approved host names separated by semicolons."));return 1; }
    a->internet=*next;free(next);text(a,C_STATUS,_("Content Advisor changes are pending. Choose Apply to save."));return 0;
}
static void internet_advisor_open(struct cp_app *a)
{
    static struct du_item pages[1];   /* the sheet keeps the pointer */
    pages[0].text[0]=_("Ratings");
    const char *const labels[]={_("Nudity"),_("Sex"),_("Violence"),_("Language")};
    du_property_sheet(a->ui,I_ADVISOR,_("Content Advisor"),516,388,pages,1);
    a->ui->dialog.accept=internet_advisor_accept;a->ui->dialog.accept_ctx=a;
    du_property_control(a->ui,4,DU_CHECKBOX,1790,(struct du_rect){20,42,470,22},_("Enable RSACi content ratings"))->value=(int)a->internet.advisor;
    du_property_control(a->ui,5,DU_CHECKBOX,1791,(struct du_rect){20,70,470,22},_("Users can see sites that have no rating"))->value=(int)a->internet.unrated;
    for(unsigned i=0;i<4;i++) {
        du_property_control(a->ui,12+i,DU_LABEL,1792+(int)i,(struct du_rect){20,108+(int)i*34,126,20},labels[i]);
        struct du_widget *w=du_property_control(a->ui,6+i,DU_TRACKBAR,1796+(int)i,(struct du_rect){150,100+(int)i*34,336,30},labels[i]);
        du_trackbar_set(w,0,4,(int)a->internet.ratings[i],1,1,1);
    }
    du_property_control(a->ui,16,DU_LABEL,1800,(struct du_rect){20,246,470,18},_("Always allow these exact hosts (separate with ;):"));
    du_property_control(a->ui,10,DU_EDIT,1801,(struct du_rect){20,268,470,24},a->internet.approved);
    du_property_control(a->ui,11,DU_LABEL,1802,(struct du_rect){20,292,470,18},a->machine_locked ? _("Only administrators can change Content Advisor.") : _("Maximum level: 0 (none) to 4 (unrestricted)."));
    if(a->machine_locked)for(unsigned i=4;i<=10;i++)a->ui->dialog.items[i].disabled=1;
}
static void internet_build(struct cp_app *a)
{
    if(!a->internet_loaded) {
        internet_defaults(&a->internet);if(a->host.internet_load)a->host.internet_load(a->host.ctx,&a->internet);
        a->internet_loaded=1;
    }
    if(a->internet_tab==8) {ratings_build(a);return;}
    if(a->internet_tab==7) {dun_build(a);return;}
    char number[16];
    const char *const pages[]={_("General"),_("History"),_("Security"),_("Connections"),_("Programs"),_("Content")};
    for(unsigned i=0;i<6;i++)add(a,DU_BUTTON,I_TAB0+(int)i,24+(int)i*85,40,82,24,pages[i])->value=(int)i==a->internet_tab;
    switch(a->internet_tab) {
    case 0:
        add(a,DU_LABEL,1740,24,78,508,18,_("Home page (http, https, file or about)"));
        add(a,DU_EDIT,I_HOME,24,98,508,24,a->internet.home);
        add(a,DU_LABEL,1741,24,136,508,18,_("Proxy host (blank connects directly), port"));
        add(a,DU_EDIT,I_PROXY,24,158,380,24,a->internet.proxy);
        snprintf(number,sizeof(number),"%u",a->internet.port);add(a,DU_EDIT,I_PORT,416,158,116,24,number);
        add(a,DU_LABEL,1742,24,196,508,18,_("Memory cache (0 to 16 MiB)"));
        snprintf(number,sizeof(number),"%u",a->internet.cache_mb);add(a,DU_EDIT,I_CACHE,24,218,116,24,number);
        add(a,DU_LABEL,1743,24,250,508,18,_("Default search page (http or https)"));
        add(a,DU_EDIT,I_SEARCH,24,272,508,24,a->internet.search);
        break;
    case 1:
        add(a,DU_LABEL,1740,24,92,508,18,_("Days to keep pages in history (0 to 999)"));
        snprintf(number,sizeof(number),"%u",a->internet.history_days);add(a,DU_EDIT,I_DAYS,24,118,100,24,number);
        add(a,DU_BUTTON,I_CLEAR,24,170,160,26,_("Clear History"));
        add(a,DU_LABEL,1741,24,212,508,18,_("Clearing applies to every open browser window."));
        break;
    case 2: {
        add(a,DU_LABEL,1740,24,82,508,18,_("Trusted sites (exact host names, separated by ;)"));
        add(a,DU_EDIT,I_TRUSTED,24,104,508,24,a->internet.trusted);
        add(a,DU_LABEL,1741,24,142,508,18,_("Restricted sites (take precedence over trusted sites)"));
        add(a,DU_EDIT,I_RESTRICTED,24,164,508,24,a->internet.restricted);
        const char *const zones[]={_("Internet: active scripting"),_("Local intranet: active scripting"),_("Trusted sites: active scripting"),_("Restricted sites: active scripting")};
        for(unsigned i=0;i<4;i++)add(a,DU_CHECKBOX,I_SCRIPT0+(int)i,24,190+(int)i*23,508,22,zones[i])->value=(int)a->internet.scripts[i];
        add(a,DU_BUTTON,I_POLICY,24,284,160,22,_("Custom Level..."));
        break;
    }
    case 3:
        add(a,DU_LABEL,1740,24,84,508,18,_("LAN connection uses the proxy configured on General."));
        add(a,DU_LABEL,1741,24,116,508,18,_("Proxy user name (Basic authentication)"));
        add(a,DU_EDIT,I_USER,24,138,508,24,a->internet.proxy_user);
        add(a,DU_LABEL,1742,24,176,508,18,_("Proxy password (leave the saved placeholder unchanged)"));
        add(a,DU_EDIT,I_PASSWORD,24,198,508,24,a->internet.proxy_password[0]?"********":"");
        add(a,DU_CHECKBOX,I_BYPASS,24,238,508,22,_("Bypass proxy for local intranet addresses"))->value=(int)a->internet.bypass_local;
        add(a,DU_BUTTON,CP_DUN_OPEN,24,270,220,24,_("Dial-Up Networking..."))->disabled=!a->host.dun_begin;
        break;
    case 4:
        add(a,DU_LABEL,1740,24,100,508,18,_("Web browser: NetSurf"));
        add(a,DU_BUTTON,I_DEFAULT,24,138,220,26,_("Make NetSurf the default"))->disabled=!a->host.internet_default;
        add(a,DU_LABEL,1741,24,186,508,18,a->host.internet_default?_("Web and HTML file associations are shared with Files."):_("Default program settings are not available."));
        add(a,DU_BUTTON,I_PROGRAMS,24,222,220,26,_("File Types / Open With..."))->disabled=!a->host.internet_programs;
        break;
    case 5:
        add(a,DU_LABEL,1740,24,90,508,36,_("Block these exact host names in every zone (separate with ;)."));
        add(a,DU_EDIT,I_BLOCKED,24,138,508,24,a->internet.blocked);
        add(a,DU_LABEL,1741,24,192,508,18,_("Blocked sites cannot load pages, images, scripts or downloads."));
        add(a,DU_LABEL,1742,24,216,508,18,_("Forms are blocked too. Trusted sites do not override this list."));
        add(a,DU_BUTTON,CP_CERT_OPEN,24,252,180,26,_("Certificates..."))->disabled=!a->host.cert_begin;
        add(a,DU_BUTTON,I_ADVISOR,220,252,180,26,_("Content Advisor..."));
        add(a,DU_BUTTON,CP_RATING_OPEN,24,282,376,24,_("Custom rating services (.rat)..."));
        break;
    case 6:
        certificates_build(a);return;
        break;
    }
    add(a,DU_LABEL,1749,24,306,508,18,_("Saved settings apply to new browser windows."));
    add(a,DU_BUTTON,I_APPLY,24,330,128,26,_("Apply"));
}
static int internet_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_INTERNET || e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id>=I_TAB0 && e->id<I_TAB0+6) {
        if(internet_capture(a))text(a,C_STATUS,_("Enter valid Internet settings before changing pages."));
        else { a->internet_tab=e->id-I_TAB0;build(a); }
        return 1;
    }
    if(e->id==I_POLICY) { if(!internet_capture(a))internet_policy_open(a);return 1; }
    if(e->id==I_ADVISOR) { if(!internet_capture(a))internet_advisor_open(a);return 1; }
    if(e->id==I_CLEAR) {
        if(!a->host.internet_clear_history || a->host.internet_clear_history(a->host.ctx))text(a,C_STATUS,_("History could not be cleared."));
        else text(a,C_STATUS,_("Browsing history cleared in all windows."));return 1;
    }
    if(e->id==I_DEFAULT) {
        text(a,C_STATUS,a->host.internet_default && !a->host.internet_default(a->host.ctx)?_("NetSurf is the default browser."):_("Default browser could not be changed."));return 1;
    }
    if(e->id==I_PROGRAMS) {
        text(a,C_STATUS,a->host.internet_programs && !a->host.internet_programs(a->host.ctx)?_("File Types opened in Files."):_("File Types could not be opened."));return 1;
    }
    if(e->id!=I_APPLY)return 0;
    if(internet_capture(a))text(a,C_STATUS,_("Enter valid home, search, proxy, history and security settings."));
    else if((errno=0,!a->host.internet_save || a->host.internet_save(a->host.ctx,&a->internet))) {
        /* fx-settings-save: Content Advisor is a machine setting (HKLM
         * Ratings); everything else is the user's own and saves for a
         * standard user. Say which case failed, and why. */
        int error=errno ? errno : EIO;
        if(error==EPERM) text(a,C_STATUS,_("Your Internet settings were saved, but only administrators can change Content Advisor: that change was not saved."));
        else { char body[200];snprintf(body,sizeof(body),_("Internet settings could not be saved: %s (%d)."),ciuki_strerror(error),error);text(a,C_STATUS,body); }
    }
    else text(a,C_STATUS,_("Saved. Open a new browser window to apply."));
    return 1;
}
