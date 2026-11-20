/* Production chrome cursor routing, toolkit hit testing and semantic mapping.
 * All unrelated browser sections are discarded by the host link.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
static unsigned selected, selections;
/* G26 downloads: ciuki_download_table keeps these sections (sanitizer global
 * metadata); the cursor paths never reach them. */
fbtk_widget_t *fbtk;
void fbtk_request_redraw(fbtk_widget_t *w) { (void)w;abort(); }
void du_dialog_close(struct du_ui *u) { (void)u;abort(); }
const char *download_context_get_filename(const download_context *c) { (void)c;abort(); }
struct nsurl *download_context_get_url(const download_context *c) { (void)c;abort(); }
lwc_string *nsurl_get_component(const nsurl *url,nsurl_component part) { (void)url;(void)part;abort(); }
void lwc_string_destroy(lwc_string *s) { (void)s;abort(); }
unsigned long long int download_context_get_total_length(const download_context *c) { (void)c;abort(); }
void download_context_destroy(download_context *c) { (void)c;abort(); }
int ciuki_download_begin(struct ciuki_download_store *s,const char *d,const char *n) { (void)s;(void)d;(void)n;abort(); }
int ciuki_download_write(struct ciuki_download_store *s,const void *b,size_t n) { (void)s;(void)b;(void)n;abort(); }
int ciuki_download_complete(struct ciuki_download_store *s) { (void)s;abort(); }
void ciuki_download_discard(struct ciuki_download_store *s) { (void)s;abort(); }
/* fx-browser2-ui: the Library refresh a download record can trigger (library.c is linked, the rest is not reached) */
const char *ciuki_chrome_ui_library_query(const struct du_ui *u) { (void)u;abort(); }
void ciuki_chrome_ui_library_fill(struct du_ui *u,struct ciuki_library *l,uint64_t n,int z,unsigned s) { (void)u;(void)l;(void)n;(void)z;(void)s;abort(); }
int ciuki_profile_history_reload(void) { abort(); }
unsigned ciuki_profile_history_count(void) { abort(); }
const char *ciuki_profile_history_at(unsigned i,uint64_t *v) { (void)i;(void)v;abort(); }
nserror nsurl_create(const char *s,nsurl **u) { (void)s;(void)u;abort(); }
void nsurl_unref(nsurl *u) { (void)u;abort(); }
const char *nsurl_access(const nsurl *u) { (void)u;abort(); }
const struct url_data *urldb_get_url_data(nsurl *u) { (void)u;abort(); }
nserror hotlist_iterate(void *c,hotlist_folder_enter_cb e,hotlist_address_cb a,hotlist_folder_leave_cb l) { (void)c;(void)e;(void)a;(void)l;abort(); }
int ciuki_profile_transaction_begin(struct internet_profile_lock *l) { (void)l;abort(); }
int ciuki_profile_replace(const char *n,int (*w)(const char *,void *),void *c) { (void)n;(void)w;(void)c;abort(); }
const char *ciuki_profile_path(const char *n) { (void)n;return NULL; }
void ciuki_chrome_ui_library_sync(struct du_ui *u,const struct ciuki_library *l) { (void)u;(void)l;abort(); }
nserror hotlist_nodes(void *c,hotlist_node_cb cb) { (void)c;(void)cb;abort(); }
void ciuki_download_task_abandon(struct ciuki_download_task *t) { (void)t;abort(); }
/* context_menu.c's rule, without its menu tables */
bool ciuki_context_menu_key(unsigned code,unsigned modifiers)
{ return !(modifiers&(DU_CTRL|DU_ALT)) && (code==DU_KEY_MENU || (code==DU_KEY_F10 && (modifiers&DU_SHIFT))); }
static struct desk_packet packet(unsigned opcode,unsigned type,int code,int value)
{
    struct desk_packet p={.opcode=opcode};p.event.type=type;p.event.code=code;p.event.value=value;return p;
}
/* Browser area round 3: what a yield turn may hand to the chrome. */
static void yield_classifier(void)
{
    struct ciuki_browser_surface s={0};
    ui.count=3;ui.focus=ui.capture=ui.menu=-1;ui.popup=NULL;ui.dialog.kind=0;ui.modifiers=0;toolbar_keys=false;
    ui.widgets[0]=(struct du_widget){.kind=DU_EDIT,.id=URL,.box={40,30,400,24}};
    ui.widgets[1]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=BACK,.box={4,30,30,24}};
    ui.widgets[2]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=FORWARD,.box={450,30,40,24},.dropdown=12};
    struct desk_packet motion=packet(DESK_MOTION,CIUKI_INPUT_MOTION,0,0);
    ui.mouse_x=10;ui.mouse_y=40;assert(ciuki_chrome_yield_safe(&s,&motion));          /* toolbar hover */
    ui.mouse_y=200;assert(ciuki_chrome_yield_safe(&s,&motion));                         /* page hover: queued */
    struct desk_packet wheel=packet(DESK_MOTION,CIUKI_INPUT_WHEEL,0,-1);
    assert(ciuki_chrome_yield_safe(&s,&wheel));                                          /* page wheel: queued */
    ui.mouse_y=40;assert(!ciuki_chrome_yield_safe(&s,&wheel));                          /* a wheel on the chrome */
    struct desk_packet press=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1),release=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0);
    ui.mouse_y=200;assert(ciuki_chrome_yield_safe(&s,&press) && ciuki_chrome_yield_safe(&s,&release));   /* page click: queued */
    ui.mouse_x=10;ui.mouse_y=40;assert(ciuki_chrome_yield_safe(&s,&press));             /* Back pressed: drawn, not run */
    assert(!ciuki_chrome_yield_safe(&s,&release));                                       /* its release runs Back: held */
    ui.widgets[1].disabled=1;assert(!ciuki_chrome_yield_safe(&s,&press));ui.widgets[1].disabled=0;
    ui.mouse_x=485;assert(!ciuki_chrome_yield_safe(&s,&press));                         /* a drop-down part opens a menu */
    ui.mouse_x=455;assert(ciuki_chrome_yield_safe(&s,&press));
    ui.mouse_x=100;assert(ciuki_chrome_yield_safe(&s,&press));                          /* into the address box */
    ui.capture=0;assert(ciuki_chrome_yield_safe(&s,&release) && ciuki_chrome_yield_safe(&s,&motion));
    ui.capture=1;assert(ciuki_chrome_yield_safe(&s,&motion) && !ciuki_chrome_yield_safe(&s,&release));
    ui.capture=-1;
    struct desk_packet middle=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,2,1);
    assert(!ciuki_chrome_yield_safe(&s,&middle));
    /* keys: the page's are queued, shortcuts and commands are held */
    struct desk_packet a=packet(DESK_KEY,CIUKI_INPUT_KEY,0x1e,1),esc=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ESC,1);
    struct desk_packet enter=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ENTER,1),back=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_BACKSPACE,1);
    struct desk_packet menu=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_MENU,1),ctrl=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_LCTRL,1);
    struct desk_packet text=packet(DESK_KEY,CIUKI_INPUT_TEXT,'a',0),up=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_UP,1);
    struct desk_packet tab=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_TAB,1),a_up=packet(DESK_KEY,CIUKI_INPUT_KEY,0x1e,0);
    assert(ciuki_chrome_yield_safe(&s,&a) && ciuki_chrome_yield_safe(&s,&text) && ciuki_chrome_yield_safe(&s,&enter));
    assert(!ciuki_chrome_yield_safe(&s,&esc) && !ciuki_chrome_yield_safe(&s,&menu) && ciuki_chrome_yield_safe(&s,&ctrl));
    ui.modifiers=DU_CTRL;assert(!ciuki_chrome_yield_safe(&s,&a) && ciuki_chrome_yield_safe(&s,&a_up));ui.modifiers=0;
    ui.modifiers=DU_ALT;assert(!ciuki_chrome_yield_safe(&s,&a));ui.modifiers=0;
    toolbar_keys=true;ui.focus=0;assert(du_focused(&ui)==URL);
    assert(ciuki_chrome_yield_safe(&s,&a) && ciuki_chrome_yield_safe(&s,&text) && ciuki_chrome_yield_safe(&s,&back) && ciuki_chrome_yield_safe(&s,&a_up));
    assert(!ciuki_chrome_yield_safe(&s,&enter) && !ciuki_chrome_yield_safe(&s,&tab) && !ciuki_chrome_yield_safe(&s,&up) && !ciuki_chrome_yield_safe(&s,&esc));
    ui.focus=1;assert(!ciuki_chrome_yield_safe(&s,&a) && !ciuki_chrome_yield_safe(&s,&a_up));
    ui.focus=-1;toolbar_keys=false;
    /* menus, popups and dialogs run commands: everything is held */
    static const struct du_menu_item item;
    ui.popup=&item;assert(!ciuki_chrome_yield_safe(&s,&motion));ui.popup=NULL;
    ui.dialog.kind=1;assert(!ciuki_chrome_yield_safe(&s,&motion));ui.dialog.kind=0;
    struct desk_packet resync=packet(DESK_KEY,CIUKI_INPUT_RESYNC,0,0);assert(!ciuki_chrome_yield_safe(&s,&resync));
    /* a page drag keeps its motion and release, routed to the page queue */
    s.buttons=1;ui.mouse_x=10;ui.mouse_y=40;assert(ciuki_chrome_yield_safe(&s,&motion) && ciuki_chrome_yield_safe(&s,&release));
    s.buttons=0;
    active=false;assert(ciuki_chrome_yield_safe(&s,&esc));active=true;                   /* no chrome: all of it is the page's */
    ui.count=0;
    puts("PASS browser area round 3 yield classifier: hover, toolbar press, address editing and page input taken; releases, shortcuts, Enter/Esc/Tab, menus, popups, dialogs held");
}
/* Browser area round 4: the held commands that cancel a running operation.
 * Round 5 (every command cancels): ALL when the command may cut the layout,
 * KEEP_LAYOUT when it reads it, NONE for no command; the scan state carries
 * the pointer, modifiers and a held press of the packets before. */
static struct ciuki_browser_surface cancel_surface;
static int cancels(const struct desk_packet *p,struct ciuki_cancel_scan *st)
{ return ciuki_chrome_yield_cancels(&cancel_surface,p,st); }
static int cancels_at(const struct desk_packet *p,int x,int y)
{
    struct ciuki_cancel_scan st;ciuki_chrome_cancel_scan_begin(&cancel_surface,&st);st.x=x;st.y=y;
    return cancels(p,&st);
}
static int item_y(const struct du_menu_item *items,unsigned n,struct du_rect box,int index)
{
    for(int y=box.y;y<box.y+box.h;y++)if(du_menu_item_at(items,n,box,y)==index)return y;
    abort();
}
enum { NONE=CIUKI_CHROME_CANCEL_NONE, KEEP=CIUKI_CHROME_CANCEL_KEEP_LAYOUT, ALL=CIUKI_CHROME_CANCEL_ALL };
static void cancel_classifier(void)
{
    ui.count=4;ui.focus=ui.capture=ui.menu=-1;ui.popup=NULL;ui.dialog.kind=0;ui.modifiers=0;ui.cascades=0;toolbar_keys=false;
    ui.combo_open=NULL;
    memset(ui.keys,0,sizeof(ui.keys));
    ui.widgets[0]=(struct du_widget){.kind=DU_EDIT,.id=URL,.box={40,30,400,24}};
    ui.widgets[1]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=BACK,.box={4,30,30,24}};
    ui.widgets[2]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=STOP,.box={450,30,30,24}};
    ui.widgets[3]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=BOOKMARK,.box={490,30,40,24},.dropdown=12};
    struct desk_packet esc=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ESC,1),esc_up=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ESC,0);
    struct desk_packet left=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_LEFT,1),enter=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ENTER,1);
    struct desk_packet r=packet(DESK_KEY,CIUKI_INPUT_KEY,0x13,1),w=packet(DESK_KEY,CIUKI_INPUT_KEY,0x11,1),a=packet(DESK_KEY,CIUKI_INPUT_KEY,0x1e,1);
    struct desk_packet l=packet(DESK_KEY,CIUKI_INPUT_KEY,0x26,1),t=packet(DESK_KEY,CIUKI_INPUT_KEY,0x14,1),pk=packet(DESK_KEY,CIUKI_INPUT_KEY,0x19,1);
    struct desk_packet tab=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_TAB,1),menu_key=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_MENU,1);
    struct desk_packet down=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_DOWN,1),c=packet(DESK_KEY,CIUKI_INPUT_KEY,0x2e,1);
    struct desk_packet ctrl_down=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_LCTRL,1),ctrl_up=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_LCTRL,0);
    struct desk_packet release=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0),press=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1);
    struct desk_packet middle=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,CIUKI_BUTTON_MIDDLE,1),right_up=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,3,0);
    struct desk_packet close=packet(DESK_CLOSE_REQUEST,0,0,0);
    /* keys: Stop, Back, the browser's Ctrl shortcuts cut; page chords and Ctrl+P keep the layout */
    assert(cancels_at(&esc,0,0)==ALL && cancels_at(&esc_up,0,0)==NONE);
    assert(cancels_at(&left,0,0)==NONE);ui.modifiers=DU_ALT;
    assert(cancels_at(&left,0,0)==ALL);
    ui.keys[DU_KEY_RALT]=1;assert(cancels_at(&left,0,0)==NONE);ui.keys[DU_KEY_RALT]=0;    /* AltGr types */
    assert(cancels_at(&a,0,0)==KEEP);                                                    /* an Alt chord */
    ui.modifiers=DU_CTRL;
    assert(cancels_at(&r,0,0)==ALL && cancels_at(&w,0,0)==ALL && cancels_at(&l,0,0)==ALL && cancels_at(&t,0,0)==ALL && cancels_at(&tab,0,0)==ALL);
    assert(cancels_at(&a,0,0)==KEEP && cancels_at(&pk,0,0)==KEEP && cancels_at(&c,0,0)==KEEP);   /* Select All, Print, Copy */
    assert(cancels_at(&ctrl_down,0,0)==NONE);
    ui.modifiers=0;
    assert(cancels_at(&r,0,0)==NONE && cancels_at(&enter,0,0)==NONE && cancels_at(&a,0,0)==NONE);   /* the page's keys */
    assert(cancels_at(&menu_key,0,0)==KEEP);                                             /* the page menu hit-tests */
    toolbar_keys=true;ui.focus=0;assert(cancels_at(&enter,0,0)==ALL);                    /* navigate */
    ui.modifiers=DU_CTRL;assert(cancels_at(&enter,0,0)==KEEP);ui.modifiers=0;
    assert(cancels_at(&menu_key,0,0)==NONE);
    toolbar_keys=false;ui.focus=-1;
    /* modifiers held behind: a Ctrl press, then R, cuts; after its release R is the page's */
    {
        struct ciuki_cancel_scan st;ciuki_chrome_cancel_scan_begin(&cancel_surface,&st);
        assert(cancels(&ctrl_down,&st)==NONE && cancels(&r,&st)==ALL);
        assert(cancels(&ctrl_up,&st)==NONE && cancels(&r,&st)==NONE);
    }
    /* toolbar buttons released over themselves: every one is a command */
    assert(cancels_at(&release,10,40)==NONE && cancels_at(&press,10,40)==NONE);
    ui.capture=1;assert(cancels_at(&release,10,40)==ALL && cancels_at(&release,300,40)==NONE);
    ui.capture=2;assert(cancels_at(&release,460,40)==ALL);
    ui.widgets[2].disabled=1;assert(cancels_at(&release,460,40)==NONE);ui.widgets[2].disabled=0;
    ui.capture=3;assert(cancels_at(&release,495,40)==ALL && cancels_at(&release,525,40)==NONE);   /* Bookmark; its drop-down part */
    ui.capture=-1;
    /* a press held behind (not handed over), then its release */
    {
        struct ciuki_cancel_scan st;ciuki_chrome_cancel_scan_begin(&cancel_surface,&st);st.x=10;st.y=40;
        assert(cancels(&press,&st)==NONE && cancels(&release,&st)==ALL);
        struct desk_packet move=packet(DESK_MOTION,CIUKI_INPUT_MOTION,0,0);move.event.value=300;move.event.value2=40;
        assert(cancels(&press,&st)==NONE && cancels(&move,&st)==NONE && cancels(&release,&st)==NONE);  /* left the button */
    }
    /* the tab strip: another tab or a close box, a middle press on a tab */
    static struct du_item tab_items[3]={{.text={"One"}},{.text={"Two"}},{.text={"Three"}}};
    ui.widgets[ui.count]=(struct du_widget){.kind=DU_TABS,.id=TABS,.box={0,0,640,DU_TAB_H},.items=tab_items,.count=3,.active=0,.closable_tab_width=150};
    ui.count++;
    int tab1=du_tabs_hit(&ui.widgets[4],160,8)==1?160:-1;assert(tab1>0);
    assert(cancels_at(&press,tab1,8)==ALL);
    assert(cancels_at(&press,20,8)==NONE);                                               /* the tab shown */
    int box0=-1;for(int x=2;x<200;x++)if(du_tabs_close_hit(&ui.widgets[4],x,8)==0) { box0=x;break; }
    assert(box0>0 && cancels_at(&press,box0,8)==ALL);
    assert(cancels_at(&middle,tab1,8)==ALL && cancels_at(&middle,300,300)==NONE);
    ui.count--;
    /* an address suggestion: its release navigates */
    static struct du_item suggestion[3]={{.text={"a"}},{.text={"b"}},{.text={"c"}}};
    ui.widgets[0].items=suggestion;ui.widgets[0].count=3;ui.widgets[0].suggestions=2;ui.combo_open=&ui.widgets[0];
    int sy=-1;for(int y=54;y<200;y++)if(du_combo_item_at(&ui,100,y)==1) { sy=y;break; }
    assert(sy>0 && cancels_at(&release,100,sy)==ALL && cancels_at(&release,600,300)==NONE);
    ui.combo_open=NULL;ui.widgets[0].items=NULL;ui.widgets[0].count=0;ui.widgets[0].suggestions=0;
    /* the right-click menu: its items, by what they read */
    static const struct du_menu_item items[]={{.label="&Back",.id=CTX_BACK},{.flags=DU_ITEM_SEPARATOR},{.label="&Copy",.id=CTX_COPY},
        {.label="Select &All",.id=CTX_SELECT_ALL,.flags=DU_ITEM_DISABLED},{.label="Open Link in New &Tab",.id=CTX_LINK_TAB}};
    ui.popup=items;ui.popup_count=5;ui.popup_x=100;ui.popup_y=100;ui.menu_item=-1;
    struct du_rect box=du_menu_level_box(&ui,0);assert(box.w>0 && box.h>0);
    int mx=box.x+20;
    assert(cancels_at(&release,mx,item_y(items,5,box,0))==ALL);                          /* Back */
    assert(cancels_at(&release,mx,item_y(items,5,box,2))==KEEP);                         /* Copy reads the selection */
    assert(cancels_at(&right_up,mx,item_y(items,5,box,4))==ALL);                         /* any button's release runs it */
    assert(cancels_at(&release,mx,item_y(items,5,box,3))==NONE);                         /* disabled */
    for(int y=box.y+3;y<box.y+box.h-3;y++)                                                /* the separator */
        if(du_menu_item_at(items,5,box,y)<0) { assert(cancels_at(&release,mx,y)==NONE);break; }
    assert(cancels_at(&release,box.x+box.w+50,box.y)==NONE);                             /* outside: the menu closes */
    ui.menu_item=4;assert(cancels_at(&enter,0,0)==ALL);
    ui.menu_item=2;assert(cancels_at(&enter,0,0)==KEEP);
    ui.menu_item=-1;assert(cancels_at(&enter,0,0)==NONE);
    assert(cancels_at(&down,0,0)==NONE && cancels_at(&esc,0,0)==NONE && cancels_at(&c,0,0)==KEEP);   /* an access key */
    {
        /* motion held behind moves the pointer the release is classified at */
        struct ciuki_cancel_scan st;ciuki_chrome_cancel_scan_begin(&cancel_surface,&st);st.x=0;st.y=0;
        struct desk_packet move=packet(DESK_MOTION,CIUKI_INPUT_MOTION,0,0);move.event.value=mx;move.event.value2=item_y(items,5,box,0);
        assert(cancels(&move,&st)==NONE && cancels(&release,&st)==ALL);
    }
    ui.popup=NULL;ui.popup_count=0;
    /* dialogs run their own commands; the close request is the surface's */
    ui.dialog.kind=1;assert(cancels_at(&esc,0,0)==NONE);ui.dialog.kind=0;
    assert(cancels_at(&close,0,0)==NONE);
    active=false;assert(cancels_at(&esc,0,0)==NONE);active=true;
    ui.count=0;
    puts("PASS browser area round 5 cancel classifier: Esc, Alt+arrows, the browser's Ctrl shortcuts, Enter in the address box, every toolbar button, an address suggestion, another tab, a close box, a middle press on a tab and the right-click menu's items cancel (Copy, Select All, Print, page chords and access keys keep the layout); held motion, modifiers and presses are followed; hover, disabled items, separators, dialogs do not");
}
int ciuki_browser_cursor(struct ciuki_browser_surface *s,unsigned shape)
{ assert(s==surface);selected=shape;selections++;return 0; }
int main(void)
{
    struct ciuki_browser_surface browser_surface={0};surface=&browser_surface;
    surface->current.info.width=640;surface->current.info.height=480;
    active=true;ui.canvas.width=640;ui.canvas.height=480;ui.capture=ui.menu=-1;
    ui.mouse_x=100;ui.mouse_y=100;
    ciuki_chrome_pointer(GUI_POINTER_POINT);assert(selected==DESK_CURSOR_HAND);
    ciuki_chrome_pointer(GUI_POINTER_CARET);assert(selected==DESK_CURSOR_TEXT);
    ui.count=1;ui.widgets[0]=(struct du_widget){.kind=DU_EDIT,.box={40,4,400,26}};
    ui.mouse_y=20;chrome_cursor();assert(selected==DESK_CURSOR_TEXT);
    ciuki_chrome_pointer(GUI_POINTER_HELP);assert(selected==DESK_CURSOR_TEXT);
    ui.mouse_y=100;chrome_cursor();assert(selected==DESK_CURSOR_HELP);
    loading=true;ciuki_chrome_pointer(GUI_POINTER_DEFAULT);assert(selected==DESK_CURSOR_ARROW_BUSY);
    ciuki_chrome_pointer(GUI_POINTER_POINT);assert(selected==DESK_CURSOR_HAND);
    loading=false;ciuki_chrome_pointer(GUI_POINTER_DEFAULT);assert(selected==DESK_CURSOR_ARROW);
    ui.dialog.kind=1;ui.dialog.box=(struct du_rect){0,0,500,200};
    ui.dialog.count=1;ui.dialog.items[0]=(struct du_widget){.kind=DU_EDIT,.box={80,80,200,30}};
    ciuki_chrome_pointer(GUI_POINTER_POINT);assert(selected==DESK_CURSOR_TEXT);
    ui.dialog.kind=0;ui.mouse_y=470;chrome_cursor();assert(selected==DESK_CURSOR_ARROW);
    unsigned before=selections;active=false;ciuki_chrome_pointer(GUI_POINTER_POINT);assert(selections==before);
    active=true;yield_classifier();cancel_classifier();active=false;
    puts("PASS f2-99 browser chrome: content hand/caret/help, URL and dialog I-beams, status arrow, loading feedback and viewport return");
    fflush(stdout);return 0;
}
