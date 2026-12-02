/* Internet Properties: General, History, Security, Connections and Programs. */
enum { I_HOME=1700,I_PROXY,I_PORT,I_CACHE,I_APPLY,I_DAYS,I_CLEAR,I_TRUSTED,I_RESTRICTED,
       I_SCRIPT0,I_SCRIPT1,I_SCRIPT2,I_SCRIPT3,I_USER,I_PASSWORD,I_BYPASS,I_DEFAULT,I_PROGRAMS,I_SEARCH,I_POLICY=1750,I_BLOCKED,I_ADVISOR,I_TAB0=1720,
       /* fx-bc-nw5: the remaining IE 5 Internet Options. I_TAB0+6 is the
        * Advanced tab (internet_tab 9: 6..8 are the certificate, Dial-Up
        * and rating sub-pages). */
       I_USE_DEFAULT=1727,I_USE_BLANK,I_COLORS,I_FONTS,I_LANGUAGES,I_ACCESSIBILITY,I_LAN,
       I_PICTURES,I_ANIMATIONS,I_PRINT_BACK,I_ADDRESS_SEARCH,I_UNDERLINE,
       I_AUTOMATIC=1840,I_PAC,I_DIAL_ENTRY,I_AUTO_DIAL,I_WORK_OFFLINE,
       I_CACHE_SETTINGS,I_D_CACHE=18900,
       I_D_COLORS=1810,I_D_FONTS,I_D_LANGUAGES,I_D_ACCESSIBILITY,I_D_LAN,I_D_RESET=1820,I_D_RESET_ZONE,I_D_RESET_LEVEL,
       I_TABS=1769 /* upd13b: the page tab strip (the sheet's C_TABS) */ };
#define INTERNET_ADVANCED_TAB 9
/* fx-bc-acc1: a row of buttons right-aligned at the page edge (x 532). Each keeps its English width unless
 * the translated label needs more (the layout_audit.h margin, as fit()); gaps[i] is the space left of
 * button i. With add_buttons 0 it only returns the x where the row starts, so the edit field on its left
 * can be added first (focus order unchanged) and take the remaining width. */
struct internet_row_button { int id,width; const char *label; };
static int internet_button_row(struct cp_app *a,int y,const struct internet_row_button *b,int n,const int *gaps,int add_buttons)
{
    int x=532,xs[8],ws[8];
    if(n>8)n=8;
    for(int i=n-1;i>=0;i--) {
        ws[i]=du_label_width(_(b[i].label))+8; if(ws[i]<b[i].width)ws[i]=b[i].width;
        x-=ws[i];xs[i]=x;x-=gaps[i];
    }
    for(int i=0;add_buttons && i<n;i++)add(a,DU_BUTTON,b[i].id,xs[i],y,ws[i],24,_(b[i].label));   /* focus order left to right */
    return x;
}
static int internet_capture_to(struct cp_app *a,struct cp_internet_options *o)
{
    char *end;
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
        if(strlen(du_get(a->ui,I_PAC)->text)>=sizeof(o->pac_url) || strlen(du_get(a->ui,I_DIAL_ENTRY)->text)>=sizeof(o->dial_entry))return -1;
        strcpy(o->pac_url,du_get(a->ui,I_PAC)->text);strcpy(o->dial_entry,du_get(a->ui,I_DIAL_ENTRY)->text);
        o->auto_dial=!!du_get(a->ui,I_AUTO_DIAL)->value;o->work_offline=!!du_get(a->ui,I_WORK_OFFLINE)->value;
    } else if(a->internet_tab==5) {
        const char *s=du_get(a->ui,I_BLOCKED)->text;
        if(strlen(s)>=sizeof(o->blocked))return -1;
        strcpy(o->blocked,s);
    } else if(a->internet_tab==INTERNET_ADVANCED_TAB) {
        o->show_pictures=!!du_get(a->ui,I_PICTURES)->value;o->play_animations=!!du_get(a->ui,I_ANIMATIONS)->value;
        o->print_backgrounds=!!du_get(a->ui,I_PRINT_BACK)->value;o->address_search=!!du_get(a->ui,I_ADDRESS_SEARCH)->value;
        unsigned underline=du_get(a->ui,I_UNDERLINE)->value<0?3u:(unsigned)du_get(a->ui,I_UNDERLINE)->value;if(underline>2)return -1;o->underline_links=underline;
    }
    return internet_valid(o)?0:-1;
}
static int internet_capture(struct cp_app *a)
{
    static struct cp_internet_options next;
    next=a->internet;
    if(internet_capture_to(a,&next)) return -1;
    a->internet=next; return 0;
}
static int internet_dirty(struct cp_app *a)
{
    static struct cp_internet_options visible;
    visible=a->internet;
    return internet_capture_to(a,&visible) || memcmp(&visible,&a->internet_original,sizeof(visible));
}
static void internet_sync(struct cp_app *a)
{
    if(a->page!=CP_INTERNET || !a->internet_loaded) return;
    struct du_widget *w=du_get(a->ui,I_APPLY);
    if(w) { int disabled=!a->host.internet_save || !internet_dirty(a);
        if(w->disabled!=disabled) { w->disabled=disabled; du_invalidate_widget(a->ui,w->id); } }
}
/* fx-bc-nw5: "#rrggbb" for the Colors dialog. */
static int internet_color_parse(const char *s,unsigned *out)
{
    if(s[0]!='#' || strlen(s)!=7)return -1;
    unsigned v=0;
    for(unsigned i=1;i<7;i++) {
        unsigned c=(unsigned char)s[i],d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:16;
        if(d>15)return -1;v=v<<4|d;
    }
    *out=v;return 0;
}
static void internet_pending(struct cp_app *a) { text(a,C_STATUS,_("Changes are pending. Choose Apply to save.")); internet_sync(a); }
/* General > Colors (IE 5): Windows colors or text/background colors, link
 * colors and the hover color, here as #rrggbb values. */
static int internet_colors_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;struct cp_internet_options *o=&a->internet;unsigned v[5];
    for(unsigned i=0;i<5;i++)if(internet_color_parse(ui->dialog.items[6+i].text,&v[i])) {
        ui->dialog.focus=6+(int)i;return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Enter colors as #rrggbb, for example #0000ff."));
    }
    o->windows_colors=!!ui->dialog.items[4].value;o->use_hover=!!ui->dialog.items[5].value;
    o->text_color=v[0];o->background_color=v[1];o->visited_color=v[2];o->link_color=v[3];o->hover_color=v[4];
    internet_pending(a);return 0;
}
static void internet_colors_open(struct cp_app *a)
{
    static const char *buttons[2];buttons[0]="OK";buttons[1]=_("Cancel");
    du_form_dialog(a->ui,I_D_COLORS,_("Colors"),_("Colors used for pages that do not specify their own."),420,330,buttons,2,1);
    a->ui->dialog.accept=internet_colors_accept;a->ui->dialog.accept_ctx=a;
    const struct cp_internet_options *o=&a->internet;
    du_property_control(a->ui,4,DU_CHECKBOX,1840,(struct du_rect){16,40,380,22},_("Use &Windows colors"))->value=(int)o->windows_colors;
    du_property_control(a->ui,5,DU_CHECKBOX,1841,(struct du_rect){16,194,380,22},_("Use &hover color"))->value=(int)o->use_hover;
    const char *labels[]={_("&Text:"),_("&Background:"),_("&Visited links:"),_("&Unvisited links:"),_("Hover:")};
    unsigned values[]={o->text_color,o->background_color,o->visited_color,o->link_color,o->hover_color};
    static const int ys[]={70,98,136,164,222};
    for(unsigned i=0;i<5;i++) {
        char hex[8];snprintf(hex,sizeof(hex),"#%06x",values[i]);
        du_property_control(a->ui,11+i,DU_LABEL,1842+(int)i,(struct du_rect){36,ys[i]+2,150,20},labels[i]);
        du_property_control(a->ui,6+i,DU_EDIT,1847+(int)i,(struct du_rect){190,ys[i],110,22},hex);
    }
    du_property_control(a->ui,16,DU_LABEL,1852,(struct du_rect){16,252,388,20},"");
}
/* General > Fonts: the proportional font and the text size step. */
static struct du_item internet_family_items[2],internet_size_items[5],internet_underline_items[3],internet_zone_items[4],internet_level_items[4];
static int internet_fonts_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;unsigned family=(unsigned)ui->dialog.items[5].value,size=(unsigned)ui->dialog.items[7].value;
    if(family>1 || size>4)return 1;
    a->internet.font_family=family;a->internet.font_size=size;internet_pending(a);return 0;
}
static void internet_fonts_open(struct cp_app *a)
{
    static const char *buttons[2];buttons[0]="OK";buttons[1]=_("Cancel");
    internet_family_items[0]=(struct du_item){.text={_("Sans-serif")}};internet_family_items[1]=(struct du_item){.text={_("Serif")}};
    const char *sizes[]={_("Smallest"),_("Smaller"),_("Medium"),_("Larger"),_("Largest")};
    for(unsigned i=0;i<5;i++)internet_size_items[i]=(struct du_item){.text={sizes[i]}};
    du_form_dialog(a->ui,I_D_FONTS,_("Fonts"),_("Fonts used for pages that do not specify their own."),400,210,buttons,2,1);
    a->ui->dialog.accept=internet_fonts_accept;a->ui->dialog.accept_ctx=a;
    du_property_control(a->ui,4,DU_LABEL,1853,(struct du_rect){16,46,150,20},_("&Web page font:"));
    struct du_widget *w=du_property_control(a->ui,5,DU_COMBO,1854,(struct du_rect){170,42,210,24},"");
    w->items=internet_family_items;w->count=2;w->value=(int)a->internet.font_family<2?a->internet.font_family:0;
    du_property_control(a->ui,6,DU_LABEL,1855,(struct du_rect){16,82,150,20},_("Text &size:"));
    w=du_property_control(a->ui,7,DU_COMBO,1856,(struct du_rect){170,78,210,24},"");
    w->items=internet_size_items;w->count=5;w->value=(int)a->internet.font_size<5?a->internet.font_size:2;
}
/* General > Languages: the ordered Accept-Language list. */
static int internet_languages_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;const char *list=ui->dialog.items[5].text;
    char clean[sizeof(a->internet.languages)];size_t n=0;
    for(const char *p=list;*p;p++)if(*p!=' ') { if(n+1>=sizeof(clean)) { n=sizeof(clean);break; }clean[n++]=*p; }
    if(n>=sizeof(clean)) return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("The language list is too long."));
    clean[n]=0;
    if(!internet_language_valid(clean)) return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Use language tags such as it-IT, en-US or fr, separated by commas."));
    strcpy(a->internet.languages,clean);internet_pending(a);return 0;
}
static void internet_languages_open(struct cp_app *a)
{
    static const char *buttons[2];buttons[0]="OK";buttons[1]=_("Cancel");
    du_form_dialog(a->ui,I_D_LANGUAGES,_("Language Preference"),
        _("Some Web sites offer content in several languages. List the languages you prefer, most preferred first."),460,220,buttons,2,1);
    a->ui->dialog.accept=internet_languages_accept;a->ui->dialog.accept_ctx=a;
    du_property_control(a->ui,4,DU_LABEL,1857,(struct du_rect){16,62,428,20},_("&Languages (for example it-IT, en-US):"));
    du_property_control(a->ui,5,DU_EDIT,1858,(struct du_rect){16,86,428,24},a->internet.languages);
    du_property_control(a->ui,6,DU_LABEL,1859,(struct du_rect){16,118,428,20},"");
}
/* General > Accessibility. */
static int internet_accessibility_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    /* The options record is ~7 KiB: never a stack copy (4 KiB frames). */
    struct cp_app *a=ctx;struct cp_internet_options *next=malloc(sizeof(*next));if(!next)return 1;*next=a->internet;
    next->ignore_colors=!!ui->dialog.items[4].value;next->ignore_font_styles=!!ui->dialog.items[5].value;next->ignore_font_sizes=!!ui->dialog.items[6].value;
    const char *path=ui->dialog.items[7].value?ui->dialog.items[8].text:"";
    if(strlen(path)>=sizeof(next->user_css)) { free(next);return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("The style sheet path is too long.")); }
    strcpy(next->user_css,path);
    if((ui->dialog.items[7].value && !path[0]) || !internet_valid(next)) {
        free(next);return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Type the style sheet's full path."));
    }
    a->internet=*next;free(next);internet_pending(a);return 0;
}
static void internet_accessibility_open(struct cp_app *a)
{
    static const char *buttons[2];buttons[0]="OK";buttons[1]=_("Cancel");
    du_form_dialog(a->ui,I_D_ACCESSIBILITY,_("Accessibility"),_("Formatting"),460,300,buttons,2,1);
    a->ui->dialog.accept=internet_accessibility_accept;a->ui->dialog.accept_ctx=a;
    const struct cp_internet_options *o=&a->internet;
    du_property_control(a->ui,4,DU_CHECKBOX,1860,(struct du_rect){16,40,428,22},_("Ignore &colors specified on Web pages"))->value=(int)o->ignore_colors;
    du_property_control(a->ui,5,DU_CHECKBOX,1861,(struct du_rect){16,66,428,22},_("Ignore &font styles specified on Web pages"))->value=(int)o->ignore_font_styles;
    du_property_control(a->ui,6,DU_CHECKBOX,1862,(struct du_rect){16,92,428,22},_("Ignore font si&zes specified on Web pages"))->value=(int)o->ignore_font_sizes;
    du_property_control(a->ui,7,DU_CHECKBOX,1863,(struct du_rect){16,128,428,22},_("Format documents using my &style sheet"))->value=o->user_css[0]!=0;
    du_property_control(a->ui,8,DU_EDIT,1864,(struct du_rect){36,156,408,24},o->user_css);
    du_property_control(a->ui,9,DU_LABEL,1865,(struct du_rect){16,190,428,20},"");
}
/* Connections > LAN Settings > Advanced: proxy per protocol and Exceptions. */
static int internet_lan_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;struct cp_internet_options *next=malloc(sizeof(*next));char *end=NULL;if(!next)return 1;*next=a->internet;
    next->same_proxy=!!ui->dialog.items[4].value;
    const char *host=ui->dialog.items[5].text,*port=ui->dialog.items[6].text,*exceptions=ui->dialog.items[7].text;
    if(strlen(host)>=sizeof(next->secure_proxy) || strlen(exceptions)>=sizeof(next->proxy_exceptions)) { free(next);return 1; }
    strcpy(next->secure_proxy,host);strcpy(next->proxy_exceptions,exceptions);
    unsigned long n=*port?strtoul(port,&end,10):0;
    if((*port && (*end || !n || n>65535)) || !internet_valid(next)) {
        free(next);return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Check the Secure proxy address, its port and the exceptions."));
    }
    next->secure_port=(unsigned)n;a->internet=*next;free(next);internet_pending(a);return 0;
}
static void internet_lan_open(struct cp_app *a)
{
    static const char *buttons[2];buttons[0]="OK";buttons[1]=_("Cancel");
    du_form_dialog(a->ui,I_D_LAN,_("Proxy Settings"),_("Servers: HTTP uses the proxy on the General page."),480,320,buttons,2,1);
    a->ui->dialog.accept=internet_lan_accept;a->ui->dialog.accept_ctx=a;
    const struct cp_internet_options *o=&a->internet;char port[16]="";if(o->secure_port)snprintf(port,sizeof(port),"%u",o->secure_port);
    du_property_control(a->ui,4,DU_CHECKBOX,1866,(struct du_rect){16,40,448,22},_("&Use the same proxy server for all protocols"))->value=(int)o->same_proxy;
    du_property_control(a->ui,8,DU_LABEL,1867,(struct du_rect){16,76,90,20},_("&Secure:"));
    du_property_control(a->ui,5,DU_EDIT,1868,(struct du_rect){110,72,250,24},o->secure_proxy);
    du_property_control(a->ui,6,DU_EDIT,1869,(struct du_rect){370,72,94,24},port);
    du_property_control(a->ui,9,DU_LABEL,1870,(struct du_rect){16,112,448,20},_("Do not use proxy server for addresses beginning with:"));
    du_property_control(a->ui,7,DU_EDIT,1871,(struct du_rect){16,136,448,24},o->proxy_exceptions);
    du_property_control(a->ui,10,DU_LABEL,1872,(struct du_rect){16,166,448,20},_("Use semicolons ( ; ) to separate entries; * matches any text."));
    du_property_control(a->ui,12,DU_LABEL,1874,(struct du_rect){16,188,448,20},_("<local> bypasses the proxy for names without a dot."));
    du_property_control(a->ui,11,DU_LABEL,1873,(struct du_rect){16,216,448,20},"");
}
static int internet_cache_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;const char *folder=ui->dialog.items[6].text;char *end;
    unsigned long mb=strtoul(ui->dialog.items[8].text,&end,10);
    if(strlen(folder)>=sizeof(a->internet.cache_folder) || !*ui->dialog.items[8].text || *end || mb>16 || ui->dialog.items[4].value<0 || ui->dialog.items[4].value>3)
        return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Enter a cache folder and a disk allowance from 0 to 16 MB."));
    struct cp_internet_options *next=malloc(sizeof(*next));if(!next)return 1;*next=a->internet;
    strcpy(next->cache_folder,folder);next->cache_check=(unsigned)ui->dialog.items[4].value;next->cache_mb=(unsigned)mb;
    if(!internet_valid(next)) {free(next);return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Choose an absolute local folder path."));}
    a->internet=*next;free(next);char text[16];snprintf(text,sizeof(text),"%u",a->internet.cache_mb);du_set_text(du_get(a->ui,I_CACHE),text);internet_pending(a);return 0;
}
static void internet_cache_open(struct cp_app *a)
{
    static const char *buttons[2];buttons[0]="OK";buttons[1]=_("Cancel");
    static struct du_item checks[4];const char *names[]={_("Every visit to the page"),_("Every time the browser starts"),_("Automatically"),_("Never")};
    for(unsigned i=0;i<4;i++)checks[i]=(struct du_item){.text={names[i]}};
    du_form_dialog(a->ui,I_D_CACHE,_("Temporary Internet Files"),_("Check for newer versions of stored pages:"),480,290,buttons,2,1);
    a->ui->dialog.accept=internet_cache_accept;a->ui->dialog.accept_ctx=a;
    struct du_widget *w=du_property_control(a->ui,4,DU_COMBO,18901,(struct du_rect){16,58,448,24},"");w->items=checks;w->count=4;w->value=(int)a->internet.cache_check;
    du_property_control(a->ui,5,DU_LABEL,18902,(struct du_rect){16,96,448,20},_("Folder (blank uses your browser profile):"));
    du_property_control(a->ui,6,DU_EDIT,18903,(struct du_rect){16,120,448,24},a->internet.cache_folder);
    du_property_control(a->ui,7,DU_LABEL,18904,(struct du_rect){16,162,300,20},_("Disk space to use (0 to 16 MB):"));
    char mb[16];snprintf(mb,sizeof(mb),"%u",a->internet.cache_mb);
    du_property_control(a->ui,8,DU_EDIT,18905,(struct du_rect){340,158,124,24},mb);
}
static int internet_policy_accept(struct du_ui *ui,int button,void *ctx)
{
    if(button==1)return 0;
    struct cp_app *a=ctx;
    for(unsigned zone=0;zone<4;zone++) {
        a->internet.cookies[zone]=!!ui->dialog.items[4+zone*3].value;
        a->internet.forms[zone]=!!ui->dialog.items[5+zone*3].value;
        a->internet.downloads[zone]=!!ui->dialog.items[6+zone*3].value;
        a->internet.logon[zone]=!!ui->dialog.items[21+zone].value;
        a->internet.scripts[zone]=a->policy_scripts[zone];
    }
    build(a); /* the page's active scripting boxes follow a Reset */
    text(a,C_STATUS,_("Security changes are pending. Choose Apply to save."));
    return 0;
}
/* fx-bc-nw5: Reset to the zone's level (IE 5 Security: High, Medium,
 * Medium-low, Low; RK chapter 20 table 20.1). */
static void internet_policy_changed(struct du_ui *ui,const struct du_event *e,void *ctx)
{
    struct cp_app *a=ctx;
    if(e->type!=DU_EV_ACTIVATE || e->id!=I_D_RESET)return;
    unsigned zone=(unsigned)ui->dialog.items[26].value,level=(unsigned)ui->dialog.items[27].value;if(zone>3 || level>3)return;
    /* internet_zone_level() on a heap copy: the record never goes on the stack. */
    struct cp_internet_options *preset=malloc(sizeof(*preset));if(!preset)return;
    *preset=a->internet;internet_zone_level(preset,zone,level);
    ui->dialog.items[4+zone*3].value=(int)preset->cookies[zone];ui->dialog.items[5+zone*3].value=(int)preset->forms[zone];
    ui->dialog.items[6+zone*3].value=(int)preset->downloads[zone];ui->dialog.items[21+zone].value=(int)preset->logon[zone];
    a->policy_scripts[zone]=preset->scripts[zone];free(preset);
    ui->dirty=1;
}
static void internet_policy_open(struct cp_app *a)
{
    static struct du_item pages[1];   /* the sheet keeps the pointer */
    pages[0].text[0]=_("Custom Level");
    const char *const zones[]={_("Internet"),_("Local intranet"),_("Trusted sites"),_("Restricted sites")};
    du_property_sheet(a->ui,I_POLICY,_("Security Settings"),560,340,pages,1);
    a->ui->dialog.accept=internet_policy_accept;a->ui->dialog.accept_ctx=a;
    a->ui->dialog.changed=internet_policy_changed;a->ui->dialog.sheet_ctx=a;
    for(unsigned zone=0;zone<4;zone++)a->policy_scripts[zone]=a->internet.scripts[zone];
    snprintf(a->ui->dialog.text,sizeof(a->ui->dialog.text),"%s",_("Enable an action for each zone. Restricted sites take precedence."));
    static const char *const columns[]={N_("Cookies"),N_("Submit forms"),N_("Downloads"),N_("Logon")};
    for(unsigned c=0;c<4;c++)du_property_control(a->ui,c?31+c:16,DU_LABEL,c?1764+(int)c:1760,(struct du_rect){164+(int)c*94,70,90,18},_(columns[c]));
    for(unsigned zone=0;zone<4;zone++) {
        du_property_control(a->ui,17+zone,DU_LABEL,1761+(int)zone,(struct du_rect){20,96+(int)zone*28,140,22},zones[zone]);
        for(unsigned action=0;action<3;action++) {
            struct du_widget *w=du_property_control(a->ui,4+zone*3+action,DU_CHECKBOX,1770+(int)zone*3+(int)action,
                (struct du_rect){164+(int)action*94,96+(int)zone*28,90,22},_("Allow"));
            if(w)w->value=(int)(action==0?a->internet.cookies[zone]:action==1?a->internet.forms[zone]:a->internet.downloads[zone]);
        }
        /* User Authentication > Logon: prompt, or Anonymous logon. */
        du_property_control(a->ui,21+zone,DU_CHECKBOX,1782+(int)zone,(struct du_rect){164+3*94,96+(int)zone*28,90,22},_("Prompt"))->value=(int)a->internet.logon[zone];
    }
    const char *levels[]={_("High"),_("Medium"),_("Medium-low"),_("Low")};
    for(unsigned i=0;i<4;i++) { internet_zone_items[i]=(struct du_item){.text={zones[i]}};internet_level_items[i]=(struct du_item){.text={levels[i]}}; }
    du_property_control(a->ui,25,DU_LABEL,1786,(struct du_rect){20,222,120,20},_("Reset zone:"));
    struct du_widget *w=du_property_control(a->ui,26,DU_COMBO,I_D_RESET_ZONE,(struct du_rect){140,218,160,24},"");
    w->items=internet_zone_items;w->count=4;w->value=0;
    w=du_property_control(a->ui,27,DU_COMBO,I_D_RESET_LEVEL,(struct du_rect){308,218,120,24},"");
    w->items=internet_level_items;w->count=4;w->value=1;
    du_property_control(a->ui,31,DU_BUTTON,I_D_RESET,(struct du_rect){436,218,96,24},_("&Reset"));
}
static int internet_advisor_accept(struct du_ui *ui,int button,void *ctx)
{
    struct cp_app *a=ctx;if(button==1 || a->machine_locked)return 0;
    struct cp_internet_options *next=malloc(sizeof(*next));if(!next)return 1;*next=a->internet;
    next->advisor=!!ui->dialog.items[4].value;next->unrated=!!ui->dialog.items[5].value;
    for(unsigned i=0;i<4;i++)next->ratings[i]=(unsigned)ui->dialog.items[6+i].value;
    if(strlen(ui->dialog.items[10].text)>=sizeof(next->approved)) { free(next);return 1; }
    strcpy(next->approved,ui->dialog.items[10].text);
    if(!internet_valid(next)) { free(next);return du_dialog_problem(ui,DU_DLG_ICON_WARNING,"%s",_("Enter exact approved host names separated by semicolons.")); }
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
        a->internet_original=a->internet;
        a->internet_loaded=1;
    }
    if(a->internet_tab==8) {ratings_build(a);return;}
    if(a->internet_tab==7) {dun_build(a);return;}
    char number[16];
    const char *const pages[]={_("General"),_("History"),_("Security"),_("Connections"),_("Programs"),_("Content"),_("Advanced")};
    /* upd13b: the seven IE 5 pages are the sheet's own tab strip, as the other multi-page applets (they were a row of
     * push buttons above the page, upd13 self-test). The page content, laid out below that row, moves up 32 px. */
    struct du_widget *strip=du_get(a->ui,C_TABS);
    for(unsigned i=0;i<7;i++) a->internet_tabs[i]=(struct du_item){.text={pages[i]}};
    if(strip) { strip->id=I_TABS; strip->items=a->internet_tabs; strip->count=7;
                /* the sub-pages keep their tab selected: Certificates (6) and Ratings (8) are Content's, Dial-Up (7) Connections' */
                strip->active=(unsigned)(a->internet_tab==INTERNET_ADVANCED_TAB ? 6 : a->internet_tab==6 || a->internet_tab==8 ? 5 :
                                         a->internet_tab==7 ? 3 : a->internet_tab); }
    unsigned first=a->ui->count;
    switch(a->internet_tab) {
    case 0:
        add(a,DU_LABEL,1740,24,78,508,18,_("Home page (http, https, file or about)"));
        {   /* fx-bc-acc1: the buttons keep their English boxes and grow to a longer translation; the
             * edit field gives up the width (Italian "Pagina predefinita" needs 111 pixels) */
            static const struct internet_row_button home[]={{I_USE_DEFAULT,98,N_("Use &Default")},{I_USE_BLANK,96,N_("Use &Blank")}};
            static const int gaps[]={8,6};
            add(a,DU_EDIT,I_HOME,24,98,internet_button_row(a,98,home,2,gaps,0)-24,24,a->internet.home);
            internet_button_row(a,98,home,2,gaps,1);
        }
        add(a,DU_LABEL,1741,24,136,508,18,_("Proxy host (blank connects directly), port"));
        add(a,DU_EDIT,I_PROXY,24,158,380,24,a->internet.proxy);
        snprintf(number,sizeof(number),"%u",a->internet.port);add(a,DU_EDIT,I_PORT,416,158,116,24,number);
        add(a,DU_LABEL,1742,24,196,508,18,_("Temporary Internet Files (0 to 16 MB)"));
        {   /* the same rule for the four appearance buttons ("Accesso facilitato..." needs 117 pixels) */
            static const struct internet_row_button looks[]={{I_COLORS,92,N_("C&olors...")},{I_FONTS,88,N_("Fo&nts...")},
                {I_LANGUAGES,96,N_("&Languages...")},{I_ACCESSIBILITY,94,N_("Acc&essibility...")}};
            static const int gaps[]={10,4,4,4};
            snprintf(number,sizeof(number),"%u",a->internet.cache_mb);
            add(a,DU_EDIT,I_CACHE,24,218,internet_button_row(a,218,looks,4,gaps,0)-24,24,number);
            internet_button_row(a,218,looks,4,gaps,1);
        }
        add(a,DU_LABEL,1743,24,250,508,18,_("Default search page (http or https)"));
        add(a,DU_EDIT,I_SEARCH,24,272,508,24,a->internet.search);
        add(a,DU_BUTTON,CP_INTERNET_WEB,24,306,240,24,_("Desktop Web..."));
        add(a,DU_BUTTON,I_CACHE_SETTINGS,280,306,252,24,_("Cache Settings..."));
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
        add(a,DU_LABEL,1740,24,74,508,18,_("Automatic proxy configuration URL:"));
        add(a,DU_EDIT,I_PAC,24,94,508,22,a->internet.pac_url);
        add(a,DU_LABEL,1741,24,120,244,18,_("Proxy user name"));
        add(a,DU_LABEL,1742,284,120,248,18,_("Proxy password"));
        add(a,DU_EDIT,I_USER,24,140,244,22,a->internet.proxy_user);
        add(a,DU_EDIT,I_PASSWORD,284,140,248,22,a->internet.proxy_password[0]?"********":"");
        add(a,DU_CHECKBOX,I_BYPASS,24,166,508,22,_("Bypass proxy for local intranet addresses"))->value=(int)a->internet.bypass_local;
        add(a,DU_CHECKBOX,I_AUTO_DIAL,24,192,508,22,_("Dial when a network connection is not present"))->value=(int)a->internet.auto_dial;
        add(a,DU_LABEL,1743,24,218,180,20,_("Dial-Up connection name:"));
        add(a,DU_EDIT,I_DIAL_ENTRY,210,216,322,22,a->internet.dial_entry);
        add(a,DU_CHECKBOX,I_WORK_OFFLINE,24,244,508,22,_("Work Offline"))->value=(int)a->internet.work_offline;
        add(a,DU_BUTTON,CP_DUN_OPEN,24,274,220,24,_("Dial-Up Networking..."))->disabled=!a->host.dun_begin;
        add(a,DU_BUTTON,I_LAN,256,274,220,24,_("LAN &Settings..."));
        break;
    case 4:
        /* cpaudit: the default browser, e-mail program and music player are
         * chosen in Default Programs, whose worker writes the associations
         * (this button used to write about twenty registry values on the UI
         * thread). */
        add(a,DU_LABEL,1740,24,100,508,36,_("Choose the Web browser, e-mail program and music player CiukiOS uses by default."));
        add(a,DU_BUTTON,I_DEFAULT,24,146,220,26,_("&Default Programs..."));
        add(a,DU_LABEL,1741,24,186,508,18,_("Web and HTML file associations are shared with Files."));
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
        certificates_build(a);
        for(unsigned i=first;i<a->ui->count;i++) a->ui->widgets[i].box.y-=32;
        return;
    case INTERNET_ADVANCED_TAB: {
        /* IE 5 Advanced: Multimedia, Browsing, Printing and Search. */
        add(a,DU_LABEL,1740,24,78,508,18,_("Multimedia"));
        add(a,DU_CHECKBOX,I_PICTURES,40,98,492,22,_("Show &pictures"))->value=(int)a->internet.show_pictures;
        add(a,DU_CHECKBOX,I_ANIMATIONS,40,122,492,22,_("Play &animations"))->value=(int)a->internet.play_animations;
        add(a,DU_LABEL,1741,24,152,508,18,_("Browsing"));
        add(a,DU_LABEL,1742,40,176,160,20,_("&Underline links:"));
        internet_underline_items[0]=(struct du_item){.text={_("Always")}};internet_underline_items[1]=(struct du_item){.text={_("Never")}};
        internet_underline_items[2]=(struct du_item){.text={_("Hover")}};
        struct du_widget *w=add(a,DU_COMBO,I_UNDERLINE,204,172,160,24,"");w->items=internet_underline_items;w->count=3;w->value=(int)(a->internet.underline_links<3?a->internet.underline_links:0);
        add(a,DU_CHECKBOX,I_ADDRESS_SEARCH,40,202,492,22,_("Search from the Address &bar"))->value=(int)a->internet.address_search;
        add(a,DU_LABEL,1743,24,232,508,18,_("Printing"));
        add(a,DU_CHECKBOX,I_PRINT_BACK,40,252,492,22,_("Print background colors and &images"))->value=(int)a->internet.print_backgrounds;
        break;
    }
    }
    for(unsigned i=first;i<a->ui->count;i++) a->ui->widgets[i].box.y-=32;
    add(a,DU_LABEL,1749,24,334,508,18,_("Saved settings apply to new browser windows."));
    property_commands(a,I_APPLY);
    internet_sync(a);
}
static int internet_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page==CP_INTERNET && e->type==DU_EV_SELECT && e->id==I_TABS && e->index>=0 && e->index<7) {
        if(internet_capture(a))text(a,C_STATUS,_("Enter valid Internet settings before changing pages."));
        else { a->internet_tab=e->index==6?INTERNET_ADVANCED_TAB:e->index;build(a); }
        return 1;
    }
    if(a->page!=CP_INTERNET || e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id>=I_TAB0 && e->id<I_TAB0+7) {
        if(internet_capture(a))text(a,C_STATUS,_("Enter valid Internet settings before changing pages."));
        else { a->internet_tab=e->id-I_TAB0==6?INTERNET_ADVANCED_TAB:e->id-I_TAB0;build(a); }
        return 1;
    }
    if(e->id==CP_INTERNET_WEB) {
        if(a->host.open_applet) {
            if(a->host.open_applet(a->host.ctx,CP_DESKTOP_WEB)) text(a,C_STATUS,_("Desktop Web could not be opened."));
        } else if(internet_dirty(a)) text(a,C_STATUS,_("Apply or cancel your Internet changes before opening Desktop Web."));
        else cp_open(a,CP_DESKTOP_WEB);
        return 1;
    }
    if(e->id==I_USE_DEFAULT || e->id==I_USE_BLANK) {
        du_set_text(du_get(a->ui,I_HOME),e->id==I_USE_DEFAULT?"about:welcome":"about:blank");a->ui->dirty=1;return 1;
    }
    if(e->id==I_COLORS || e->id==I_FONTS || e->id==I_LANGUAGES || e->id==I_ACCESSIBILITY || e->id==I_LAN || e->id==I_CACHE_SETTINGS) {
        if(internet_capture(a)) { text(a,C_STATUS,_("Enter valid Internet settings first."));return 1; }
        if(e->id==I_COLORS)internet_colors_open(a);else if(e->id==I_FONTS)internet_fonts_open(a);
        else if(e->id==I_LANGUAGES)internet_languages_open(a);else if(e->id==I_ACCESSIBILITY)internet_accessibility_open(a);
        else if(e->id==I_CACHE_SETTINGS)internet_cache_open(a);else internet_lan_open(a);
        return 1;
    }
    if(e->id==I_POLICY) { if(!internet_capture(a))internet_policy_open(a);return 1; }
    if(e->id==I_ADVISOR) { if(!internet_capture(a))internet_advisor_open(a);return 1; }
    if(e->id==I_CLEAR) {
        if(!a->host.internet_clear_history || a->host.internet_clear_history(a->host.ctx))text(a,C_STATUS,_("History could not be cleared."));
        else text(a,C_STATUS,_("Browsing history cleared in all windows."));return 1;
    }
    if(e->id==I_DEFAULT) {
        if(internet_dirty(a)) text(a,C_STATUS,_("Apply or cancel your Internet changes before opening Default Programs."));
        else cp_open(a,CP_DEFAULT_PROGRAMS);
        return 1;
    }
    if(e->id==I_PROGRAMS) {
        text(a,C_STATUS,a->host.internet_programs && !a->host.internet_programs(a->host.ctx)?_("File Types opened in Files."):_("File Types could not be opened."));return 1;
    }
    if(e->id!=I_APPLY && e->id!=CP_OK)return 0;
    if(!internet_dirty(a)) { if(e->id==CP_OK) a->quit=1; return 1; }
    if(internet_capture(a))text(a,C_STATUS,_("Enter valid home, search, proxy, history and security settings."));
    else if((errno=0,!a->host.internet_save || a->host.internet_save(a->host.ctx,&a->internet))) {
        /* fx-settings-save: Content Advisor is a machine setting (HKLM
         * Ratings); everything else is the user's own and saves for a
         * standard user. Say which case failed, and why. */
        int error=errno ? errno : EIO;
        if(error==EPERM) text(a,C_STATUS,_("Your Internet settings were saved, but only administrators can change Content Advisor: that change was not saved."));
        else { char body[200];snprintf(body,sizeof(body),_("Internet settings could not be saved: %s (%d)."),ciuki_strerror(error),error);text(a,C_STATUS,body); }
    }
    else { a->internet_original=a->internet; if(a->host.apply) (void)a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0); text(a,C_STATUS,_("Saved. Open a new browser window to apply.")); if(e->id==CP_OK) a->quit=1; }
    internet_sync(a);
    return 1;
}
