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
/* Browser area round 4: the held commands that cancel a running operation. */
static void cancel_classifier(void)
{
    struct ciuki_browser_surface s={0};
    ui.count=4;ui.focus=ui.capture=ui.menu=-1;ui.popup=NULL;ui.dialog.kind=0;ui.modifiers=0;toolbar_keys=false;
    memset(ui.keys,0,sizeof(ui.keys));
    ui.widgets[0]=(struct du_widget){.kind=DU_EDIT,.id=URL,.box={40,30,400,24}};
    ui.widgets[1]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=BACK,.box={4,30,30,24}};
    ui.widgets[2]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=STOP,.box={450,30,30,24}};
    ui.widgets[3]=(struct du_widget){.kind=DU_TOOLBUTTON,.id=BOOKMARK,.box={490,30,30,24}};
    struct desk_packet esc=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ESC,1),esc_up=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ESC,0);
    struct desk_packet left=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_LEFT,1),enter=packet(DESK_KEY,CIUKI_INPUT_KEY,DU_KEY_ENTER,1);
    struct desk_packet r=packet(DESK_KEY,CIUKI_INPUT_KEY,0x13,1),w=packet(DESK_KEY,CIUKI_INPUT_KEY,0x11,1),a=packet(DESK_KEY,CIUKI_INPUT_KEY,0x1e,1);
    struct desk_packet release=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0),press=packet(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1);
    struct desk_packet close=packet(DESK_CLOSE_REQUEST,0,0,0);
    assert(ciuki_chrome_yield_cancels(&s,&esc) && !ciuki_chrome_yield_cancels(&s,&esc_up));      /* Stop */
    assert(!ciuki_chrome_yield_cancels(&s,&left));ui.modifiers=DU_ALT;
    assert(ciuki_chrome_yield_cancels(&s,&left));                                                 /* Back */
    ui.keys[DU_KEY_RALT]=1;assert(!ciuki_chrome_yield_cancels(&s,&left));ui.keys[DU_KEY_RALT]=0;  /* AltGr types */
    ui.modifiers=DU_CTRL;assert(ciuki_chrome_yield_cancels(&s,&r) && ciuki_chrome_yield_cancels(&s,&w));   /* Reload, close tab */
    assert(!ciuki_chrome_yield_cancels(&s,&a));ui.modifiers=0;
    assert(!ciuki_chrome_yield_cancels(&s,&r) && !ciuki_chrome_yield_cancels(&s,&enter));         /* the page's keys */
    toolbar_keys=true;ui.focus=0;assert(ciuki_chrome_yield_cancels(&s,&enter));                  /* navigate */
    ui.modifiers=DU_CTRL;assert(!ciuki_chrome_yield_cancels(&s,&enter));ui.modifiers=0;
    toolbar_keys=false;ui.focus=-1;
    /* a pressed Back or Stop released over it runs; elsewhere, or another button, does not */
    assert(!ciuki_chrome_yield_cancels(&s,&release) && !ciuki_chrome_yield_cancels(&s,&press));
    ui.capture=1;ui.mouse_x=10;ui.mouse_y=40;assert(ciuki_chrome_yield_cancels(&s,&release));
    ui.mouse_x=300;assert(!ciuki_chrome_yield_cancels(&s,&release));
    ui.capture=2;ui.mouse_x=460;assert(ciuki_chrome_yield_cancels(&s,&release));
    ui.widgets[2].disabled=1;assert(!ciuki_chrome_yield_cancels(&s,&release));ui.widgets[2].disabled=0;
    ui.capture=3;ui.mouse_x=500;assert(!ciuki_chrome_yield_cancels(&s,&release));                 /* Bookmark */
    ui.capture=-1;
    /* menus, popups and dialogs run their own commands; the close request is the surface's */
    static const struct du_menu_item item;
    ui.popup=&item;assert(!ciuki_chrome_yield_cancels(&s,&esc));ui.popup=NULL;
    ui.dialog.kind=1;assert(!ciuki_chrome_yield_cancels(&s,&esc));ui.dialog.kind=0;
    assert(!ciuki_chrome_yield_cancels(&s,&close));
    active=false;assert(!ciuki_chrome_yield_cancels(&s,&esc));active=true;
    ui.count=0;
    puts("PASS browser area round 4 cancel classifier: Esc, Alt+Left/Right, Ctrl+R/W, Enter in the address box and a released Back/Forward/Reload/Stop/Home cancel; page keys, other buttons, menus, popups and dialogs do not");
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
