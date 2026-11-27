/* SPDX-License-Identifier: MIT
 * Real framebuffer frontend/chrome/fbtk on RAM, with only desktop transport
 * and the event source replaced. Include sources to inspect press/grab state. */
#include <assert.h>
#include "allocation_fail.h"
#include "utils/talloc.h"
#include "html/box.h"
#include "sdk/netsurf/port/image_memory.h"
#include <time.h>
unsigned test_clock_reads,test_expire_read;
static uint64_t test_clock_offset;
int __real_clock_gettime(clockid_t,struct timespec *);
int __wrap_clock_gettime(clockid_t clock,struct timespec *out)
{
    int result=__real_clock_gettime(clock,out);
    if(!result && clock==CLOCK_MONOTONIC) {
        if(++test_clock_reads==test_expire_read)test_clock_offset+=76000000u;
        uint64_t n=(uint64_t)out->tv_sec*1000000000u+out->tv_nsec+test_clock_offset;
        out->tv_sec=n/1000000000u;out->tv_nsec=n%1000000000u;
    }
    return result;
}
void amendment_layout_checks(struct content *);
#include "netsurf/browser_window.h"
#define NETSURF_HOMEPAGE "about:welcome"
#define main netsurf_entry
#include "framebuffer/gui.c"
#include "framebuffer/ciuki/scrollbar.h"
#undef main
#include "html/box_manipulate.h"
#include "html/box_inspect.h"
#include "html/private.h"
#include "html/form_internal.h"
#include "netsurf/bitmap.h"
#include "framebuffer/ciuki/chrome.c"
#include "tests/host/desktop/fake_vfs.h"
#include "apps/files/operations.h"
#include "framebuffer/fbtk/event.c"
#include "sdk/netsurf/port/docmem.h"
#include "content/fetch.h"
static bool running,finished;
static unsigned damages,clicks;
static bool intercept_actions,navigation_done;
static unsigned navigations,backs,forwards,reloads,stops;
static char navigated[4096];
static enum browser_window_nav_flags navigate_flags;
static nsurl *fault_url;
static struct ciuki_browser_surface test_surface;
nserror __real_browser_window_navigate(struct browser_window *,nsurl *,nsurl *,enum browser_window_nav_flags,
    char *,struct fetch_multipart_data *,struct hlcache_handle *);
nserror __wrap_browser_window_navigate(struct browser_window *bw,nsurl *url,nsurl *ref,
    enum browser_window_nav_flags flags,char *post,struct fetch_multipart_data *multi,struct hlcache_handle *parent)
{
    if(intercept_actions) {
        navigations++;snprintf(navigated,sizeof(navigated),"%s",nsurl_access(url));navigate_flags=flags;
        return NSERROR_OK;
    }
    return __real_browser_window_navigate(bw,url,ref,flags,post,multi,parent);
}
bool __real_browser_window_back_available(struct browser_window *);
bool __real_browser_window_forward_available(struct browser_window *);
bool __wrap_browser_window_back_available(struct browser_window *bw)
{ return intercept_actions || __real_browser_window_back_available(bw); }
bool __wrap_browser_window_forward_available(struct browser_window *bw)
{ return intercept_actions || __real_browser_window_forward_available(bw); }
nserror __real_browser_window_history_back(struct browser_window *,bool);
nserror __real_browser_window_history_forward(struct browser_window *,bool);
nserror __wrap_browser_window_history_back(struct browser_window *bw,bool tab)
{ if(intercept_actions) { backs++;return NSERROR_OK; }return __real_browser_window_history_back(bw,tab); }
nserror __wrap_browser_window_history_forward(struct browser_window *bw,bool tab)
{ if(intercept_actions) { forwards++;return NSERROR_OK; }return __real_browser_window_history_forward(bw,tab); }
nserror __real_browser_window_reload(struct browser_window *,bool);
nserror __wrap_browser_window_reload(struct browser_window *bw,bool all)
{ if(intercept_actions) { reloads++;return NSERROR_OK; }return __real_browser_window_reload(bw,all); }
void __real_browser_window_stop(struct browser_window *);
void __wrap_browser_window_stop(struct browser_window *bw)
{ if(intercept_actions)stops++;else __real_browser_window_stop(bw); }
void __real_browser_window_mouse_click(struct browser_window *,browser_mouse_state,int,int);
void __wrap_browser_window_mouse_click(struct browser_window *bw,browser_mouse_state state,int x,int y)
{
    if(state&(BROWSER_MOUSE_CLICK_1|BROWSER_MOUSE_CLICK_2))clicks++;
    __real_browser_window_mouse_click(bw,state,x,y);
}
nsurl *__real_browser_window_access_url(struct browser_window *);
nsurl *__wrap_browser_window_access_url(struct browser_window *bw)
{ return fault_url?fault_url:__real_browser_window_access_url(bw); }
static int send_fixture(int channel,const struct ciuki_message *m,uint32_t flags)
{ (void)channel;(void)flags;if(m->data[1]==DESK_DAMAGE)damages++;return 0; }
static void input(unsigned type,int code,int value,int value2)
{
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2};
    ciuki_chrome_dispatch(&test_surface,&e);
}
static void press_key(int code)
{ input(CIUKI_INPUT_KEY,code,1,0);input(CIUKI_INPUT_KEY,code,0,0); }
static void text(const char *s)
{ for(;*s;s++)input(CIUKI_INPUT_TEXT,(unsigned char)*s,0,0); }
static void click_at(int x,int y)
{
    input(CIUKI_INPUT_MOTION,0,x,y);
    input(CIUKI_INPUT_BUTTON,1,1,0);input(CIUKI_INPUT_BUTTON,1,0,0);
}
static void shortcut(int code)
{ input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);press_key(code);input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0); }
static void drain(void);
/* nsband (2026-11-19): after the tab strip is invalidated and the whole chrome marked dirty (tab_show),
 * the first frame must still paint the toolbar; real-data frame check at this window's size. */
static int painted_pixels(struct du_rect r)
{
    int n=0;
    for(int y=r.y;y<r.y+r.h;y++)for(int x=r.x;x<r.x+r.w;x++)n+=(ui.canvas.pixels[(size_t)y*ui.canvas.width+x]&0xffffff)!=0;
    return n;
}
static void toolbar_first_frame_checks(void)
{
    struct du_rect toolbar={0,CIUKI_CHROME_TABS_H,ui.canvas.width,CIUKI_CHROME_TOOLBAR_H};
    for(int pass=0;pass<2;pass++) {
        memset(ui.canvas.pixels,0,(size_t)ui.canvas.width*CIUKI_BROWSER_TOP*4);
        ciuki_chrome_ui_set_tabs(&ui,&tabs);ui.dirty=1;      /* what tab_show does, with a stale region left */
        if(pass)du_invalidate(&ui,du_get(&ui,TABS)->box);
        ciuki_chrome_render();
        assert(painted_pixels(toolbar)==toolbar.w*toolbar.h);
        assert(painted_pixels(du_get(&ui,URL)->box)==du_get(&ui,URL)->box.w*du_get(&ui,URL)->box.h);
        assert(painted_pixels(du_get(&ui,BACK)->box)>0);
        assert(painted_pixels(du_get(&ui,WALLPAPER)->box)>0);
        assert(painted_pixels((struct du_rect){0,0,ui.canvas.width,CIUKI_CHROME_TABS_H})==ui.canvas.width*CIUKI_CHROME_TABS_H);
    }
}
/* nsband round 2: the page scroll bars of the real fbtk window are the toolkit's (ciuki/scrollbar.c): the frame under
 * the widget equals the toolkit's drawing of its state, pressed parts included, 16 px thick, arrows included in it. */
#include "framebuffer/fbtk/widget.h"
static void scrollbar_frame_check(fbtk_widget_t *bar,int pressed)
{
    nsfb_t *fb=fbtk_get_root_widget(bar)->u.root.fb;
    uint8_t *ptr;int stride,fb_w,fb_h;enum nsfb_format_e format;
    nsfb_get_buffer(fb,&ptr,&stride);nsfb_get_geometry(fb,&fb_w,&fb_h,&format);
    int w=fbtk_get_width(bar),h=fbtk_get_height(bar),x=fbtk_get_absx(bar),y=fbtk_get_absy(bar);
    assert(ptr && stride%4==0 && x>=0 && y>=0 && x+w<=fb_w && y+h<=fb_h);
    size_t n=(size_t)(stride/4)*fb_h;
    uint32_t *real=(uint32_t *)ptr,*expect=malloc(n*4);assert(expect);memcpy(expect,real,n*4);
    struct ciuki_scrollbar sb={w,h,bar->type==FB_WIDGET_TYPE_VSCROLL,bar->u.scroll.minimum,bar->u.scroll.maximum,
        bar->u.scroll.thumb,bar->u.scroll.position};
    ciuki_scrollbar_draw(expect,stride/4,fb_h,x,y,&sb,pressed);
    int bad=0;
    for(int yy=y;yy<y+h;yy++)for(int xx=x;xx<x+w;xx++)bad+=expect[(size_t)yy*(stride/4)+xx]!=real[(size_t)yy*(stride/4)+xx];
    if(bad)fprintf(stderr,"scrollbar frame: type %d pressed %d at %d,%d %dx%d: %d of %d pixels differ; scroll %d..%d thumb %d pos %d\n",bar->type,pressed,x,y,w,h,bad,w*h,sb.min,sb.max,sb.thumb,sb.position);
    assert(!bad);
    free(expect);
}
static void scrollbar_checks(void)
{
    fbtk_widget_t *v=window_list->vscroll,*hs=window_list->hscroll;
    assert(fbtk_get_width(v)==16 && fbtk_get_height(hs)==16);
    fbtk_set_scroll_parameters(v,0,5000,fbtk_get_height(window_list->browser),100);
    fbtk_set_scroll_position(v,1000);
    fbtk_set_scroll_parameters(hs,0,fbtk_get_width(window_list->browser)*3,fbtk_get_width(window_list->browser),100);
    fbtk_request_redraw(v);fbtk_request_redraw(hs);fbtk_redraw(fbtk);
    scrollbar_frame_check(v,0);scrollbar_frame_check(hs,0);
    /* the pressed up arrow is drawn pressed, and released normal again */
    int ax=fbtk_get_absx(v)+8,ay=fbtk_get_absy(v)+4+CIUKI_BROWSER_TOP;   /* the pointer is in desktop coordinates */
    input(CIUKI_INPUT_MOTION,0,ax,ay);drain();
    input(CIUKI_INPUT_BUTTON,1,1,0);drain();fbtk_redraw(fbtk);
    scrollbar_frame_check(v,1);
    input(CIUKI_INPUT_BUTTON,1,0,0);drain();fbtk_redraw(fbtk);
    scrollbar_frame_check(v,0);
}
static void chrome_checks(void)
{
    struct ciuki_browser_surface *s=&test_surface;
    toolbar_first_frame_checks();
    intercept_actions=true;
    struct du_widget *url=du_get(&ui,URL);
    du_set_text(url,"http://old.example/");
    /* Page -> bar -> key: real production dispatcher, no stale page press. */
    input(CIUKI_INPUT_MOTION,0,100,200);drain();
    /* fx-browser2-ui: the toolbar is below the 22 px tab strip (y 22..58) */
    click_at(url->box.x+20,40);
    assert(toolbar_keys && du_focused(&ui)==URL && !s->buttons && !s->count);
    assert(s->mouse_y==40 && ui.mouse_y==40);
    assert(!url->anchor && url->cursor==strlen(url->text));
    press_key(0x1e);text("abc"); /* KEY must not also insert US 'a'. */
    assert(!strcmp(url->text,"abc"));
    press_key(DU_KEY_LEFT);press_key(DU_KEY_BACKSPACE);assert(!strcmp(url->text,"ac"));
    press_key(DU_KEY_DELETE);assert(!strcmp(url->text,"a"));
    press_key(DU_KEY_HOME);text("x");press_key(DU_KEY_END);text("y");
    assert(!strcmp(url->text,"xay"));
    press_key(DU_KEY_LEFT);press_key(DU_KEY_RIGHT);assert(url->cursor==3);
    shortcut(0x1e);input(CIUKI_INPUT_TEXT,0xe8,0,0);text("@");
    press_key(DU_KEY_HOME);press_key(DU_KEY_DELETE);assert(!strcmp(url->text,"@"));
    shortcut(0x1e);text("http://example.com");
    press_key(DU_KEY_ENTER);
    assert(navigations==1 && !strcmp(navigated,"http://example.com/") && (navigate_flags&BW_NAVIGATE_HISTORY));
    assert(!toolbar_keys);
    shortcut(0x26);drain();assert(toolbar_keys && du_focused(&ui)==URL);
    assert(!url->anchor && url->cursor==strlen(url->text));
    /* QEMU 2026-10-25: the desktop sends a chord's character as TEXT too.
     * Ctrl+L (with its "l") selects the whole address and types nothing;
     * the next characters replace it. Alt chords type nothing either;
     * AltGr (right Alt) still types. */
    char before[DU_TEXT_MAX];snprintf(before,sizeof(before),"%s",url->text);
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);input(CIUKI_INPUT_KEY,0x26,1,0);input(CIUKI_INPUT_TEXT,'l',0,0);
    input(CIUKI_INPUT_KEY,0x26,0,0);input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);drain();
    assert(!strcmp(url->text,before) && !url->anchor && url->cursor==strlen(url->text));
    input(CIUKI_INPUT_KEY,DU_KEY_LALT,1,0);input(CIUKI_INPUT_TEXT,'d',0,0);input(CIUKI_INPUT_KEY,DU_KEY_LALT,0,0);
    assert(!strcmp(url->text,before));
    text("http://example.com");assert(!strcmp(url->text,"http://example.com"));
    input(CIUKI_INPUT_KEY,DU_KEY_RALT,1,0);input(CIUKI_INPUT_TEXT,'@',0,0);input(CIUKI_INPUT_KEY,DU_KEY_RALT,0,0);
    assert(!strcmp(url->text,"http://example.com@"));
    shortcut(0x26);drain();assert(!url->anchor && url->cursor==strlen(url->text));
    /* A late URL notification cannot replace the user's partially typed URL. */
    text("editing");nsurl *late;assert(nsurl_create("http://late.example/",&late)==NSERROR_OK);
    ciuki_chrome_url(window_list,late);nsurl_unref(late);assert(!strcmp(url->text,"editing"));
    /* Click the page, then each tool, without retaining a page button. */
    click_at(100,200);drain();assert(!toolbar_keys && !s->buttons);
    ciuki_chrome_loading(window_list,false);ciuki_chrome_render();
    click_at(108,40);assert(!stops); /* Stop is disabled on a finished page. */
    click_at(18,40);click_at(48,40);click_at(78,40);
    assert(backs==1 && forwards==1 && reloads==1);
    ciuki_chrome_loading(window_list,true);ciuki_chrome_render();click_at(78,40);assert(reloads==1);
    click_at(108,40);
    assert(stops==1 && !ciuki_chrome_busy());
    ciuki_chrome_render();click_at(138,40);
    assert(navigations==2 && !strcmp(navigated,nsoption_charp(homepage_url)?nsoption_charp(homepage_url):"about:welcome"));
    assert(!toolbar_keys && du_focused(&ui)!=URL);
    unsigned old_bookmarks=bookmarks;click_at(168,40);
    assert(bookmarks==old_bookmarks+1 || hotlist_has_url(browser_window_access_url(window_list->bw)));
    assert(strstr(du_get(&ui,STATUS)->text,"Bookmark saved"));
    /* Status clicks never become page clicks. Page input is restored by click. */
    click_at(20,470);assert(!s->buttons && !s->count);
    shortcut(0x26);click_at(100,200);drain();
    input(CIUKI_INPUT_TEXT,'z',0,0);assert(s->count==1);drain();
    assert(!toolbar_keys && !strcmp(url->text,"editing"));
    /* A page drag crossing chrome retains its release, then bar input works. */
    input(CIUKI_INPUT_BUTTON,1,1,0);drain();
    input(CIUKI_INPUT_MOTION,0,url->box.x+40,40);input(CIUKI_INPUT_BUTTON,1,0,0);drain();
    assert(!s->buttons);click_at(url->box.x+40,40);assert(toolbar_keys);
    /* Conversely, a URL selection drag never presses the page. */
    input(CIUKI_INPUT_BUTTON,1,1,0);input(CIUKI_INPUT_MOTION,0,400,200);
    input(CIUKI_INPUT_BUTTON,1,0,0);assert(!s->buttons && !s->count && ui.capture<0);
    ciuki_chrome_release();ciuki_browser_release(s);drain();clicks=0;
    intercept_actions=false;
    puts("PASS f6-23 chrome: routing, URL selection/editing/shortcuts, toolbar actions, drag ownership");
}
/* fx-browser2-ui: real tabs. Every tab is a browser window with its own gui window, shown one at a
 * time; leaving a tab keeps its page (the same content object, no reload) and its scroll offset. */
static void pump_until(bool (*done)(void *),void *context)
{
    for(unsigned i=0;i<3000 && !done(context);i++) {
        ciuki_fetch_pump();schedule_run();drain();
        nanosleep(&(struct timespec){0,2000000},NULL);
    }
    assert(done(context));
}
static bool title_is(void *context)
{
    const char *want=context;struct browser_window *bw=window_list->bw;
    struct hlcache_handle *c=browser_window_get_content(bw);
    return c && content_get_status(c)==CONTENT_STATUS_DONE && !strcmp(browser_window_get_title(bw),want);
}
static unsigned window_count(void)
{ unsigned n=0;for(struct gui_window *g=window_list;g;g=g->next)n++;return n; }
static struct gui_window *window_of(struct browser_window *bw)
{ for(struct gui_window *g=window_list;g;g=g->next)if(g->bw==bw)return g;return NULL; }
/* a local page with a form; its first control's value is the form state a tab must keep */
static void form_page(const char *name,char *url,size_t size)
{
    char path[700];snprintf(path,sizeof(path),"%s",ciuki_profile_path("Bookmarks.html"));
    char *slash=strrchr(path,'/');assert(slash && (size_t)(slash-path)+strlen(name)+2<sizeof(path));
    strcpy(slash+1,name);
    FILE *f=fopen(path,"w");assert(f);
    fputs("<!doctype html><title>Second</title><form><input name=q value=initial></form><p>two</p>\n",f);assert(!fclose(f));
    nsurl *u=NULL;assert(netsurf_path_to_nsurl(path,&u)==NSERROR_OK);snprintf(url,size,"%s",nsurl_access(u));nsurl_unref(u);
}
static struct form_control *first_control(struct browser_window *bw)
{
    struct html_content *html=(struct html_content *)hlcache_handle_get_content(browser_window_get_content(bw));
    return html && html->forms ? html->forms->controls : NULL;
}
static void tab_checks(void)
{
    struct browser_window *first=window_list->bw;
    struct gui_window *first_window=window_list;
    struct hlcache_handle *first_page=browser_window_get_content(first);
    assert(tabs.count==1 && tabs.active==0 && tabs.tab[0].handle==first && first_page && window_count()==1);
    struct browser_widget_s *first_widget=fbtk_get_userpw(first_window->browser);
    first_widget->scrolly=300;first_widget->scrollx=0;first_widget->panx=first_widget->pany=0;
    /* a new tab: a second browser window, shown; the first is hidden, intact */
    char form_url[600];form_page("form.html",form_url,sizeof(form_url));
    tab_new(form_url);
    assert(tabs.count==2 && tabs.active==1 && window_count()==2 && tabs.tab[1].handle && tabs.tab[1].handle!=first);
    assert(window_list->bw==tabs.tab[1].handle && window_list->window->mapped && !first_window->window->mapped);
    pump_until(title_is,"Second");
    assert(!strcmp(tabs.tab[1].title,"Second") && !strcmp(tabs.tab[1].url,form_url));
    /* the user types into the form of this tab: that state belongs to this tab's page */
    struct form_control *field=first_control(tabs.tab[1].handle);
    assert(field && field->value && !strcmp(field->value,"initial"));
    form_gadget_update_value(field,strdup("typed text"));
    struct hlcache_handle *second_page=browser_window_get_content(tabs.tab[1].handle);
    assert(!strcmp(tabs.tab[0].title,"Input"));
    assert(browser_window_get_content(first)==first_page);      /* the first page was not touched */
    /* a tab that is not shown does not own the status line, the address box or the busy state */
    ciuki_chrome_loading(first_window,true);
    assert(!ciuki_chrome_busy() && tabs.tab[0].loading);
    ciuki_chrome_loading(first_window,false);
    /* a blank tab: no address, "New tab" label */
    tab_new(NULL);
    assert(tabs.count==3 && tabs.active==2 && !du_get(&ui,URL)->text[0]);
    for(unsigned i=0;i<200 && !tabs.tab[2].url[0];i++) { ciuki_fetch_pump();schedule_run();drain(); }
    char label[CIUKI_TAB_TITLE];ciuki_tab_label(&tabs.tab[2],"New tab",label,sizeof(label));
    assert(!strcmp(label,"New tab") && !du_get(&ui,URL)->text[0]);
    /* switching shows the window again, with the page it had and the scroll it had */
    tab_switch(0);
    assert(tabs.active==0 && window_list==first_window && first_window->window->mapped && !window_of(tabs.tab[1].handle)->window->mapped);
    assert(browser_window_get_content(first)==first_page && !strcmp(browser_window_get_title(first),"Input"));
    assert(fbtk_get_userpw(first_window->browser)==first_widget && first_widget->scrolly==300);
    assert(!strcmp(du_get(&ui,URL)->text,tabs.tab[0].url));
    /* Ctrl+Tab and Ctrl+Shift+Tab walk the tabs, in a circle */
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);press_key(DU_KEY_TAB);assert(tabs.active==1 && window_list->bw==tabs.tab[1].handle);
    input(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0);press_key(DU_KEY_TAB);press_key(DU_KEY_TAB);
    input(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0);input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(tabs.active==2 && window_list->bw==tabs.tab[2].handle);
    /* closing the tab shown destroys its window and shows its neighbour */
    struct browser_window *second=tabs.tab[1].handle;
    shortcut(0x11);   /* Ctrl+W */
    assert(tabs.count==2 && window_count()==2 && tabs.active==1 && window_list->bw==second && window_list->window->mapped);
    assert(!strcmp(browser_window_get_title(second),"Second"));
    /* back from two other tabs: the same page object, the same control, the text typed */
    assert(browser_window_get_content(second)==second_page && first_control(second)==field && !strcmp(field->value,"typed text"));
    /* a middle click closes a tab that is not shown, keeping the one that is */
    assert(du_tabs_hit(du_get(&ui,TABS),du_get(&ui,TABS)->box.x+6,du_get(&ui,TABS)->box.y+6)==0);
    input(CIUKI_INPUT_MOTION,0,du_get(&ui,TABS)->box.x+6,du_get(&ui,TABS)->box.y+6);
    input(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_MIDDLE,1,0);input(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_MIDDLE,0,0);
    assert(tabs.count==1 && window_count()==1 && window_list->bw==second && tabs.tab[0].handle==second);
    /* the last tab stays, blank */
    tab_close(0);
    assert(tabs.count==1 && window_count()==1 && !tabs.tab[0].url[0] && !tabs.tab[0].title[0]);
    /* eight tabs at most */
    for(unsigned i=1;i<CIUKI_TABS_MAX;i++)tab_new(NULL);
    assert(tabs.count==CIUKI_TABS_MAX && window_count()==CIUKI_TABS_MAX);
    tab_new(NULL);assert(tabs.count==CIUKI_TABS_MAX && window_count()==CIUKI_TABS_MAX && strstr(du_get(&ui,STATUS)->text,"Too many"));
    while(tabs.count>1)tab_close(tabs.count-1);
    assert(window_count()==1 && window_list->window->mapped && tabs.tab[0].handle==window_list->bw);
    puts("PASS fx-browser2-ui tabs: a browser window per tab, page and scroll kept, switch/close/limit through the real core");
}
/* fx-browser2-ui: the Library's bookmark editing through the real hotlist, the profile files and the
 * dialogs the panel opens (a name to type, a deletion to confirm). */
static bool file_has(const char *name,const char *text)
{
    const char *path=ciuki_profile_path(name);FILE *f=path?fopen(path,"r"):NULL;
    if(!f)return false;
    char *buffer=calloc(1,65536);assert(buffer);
    size_t n=fread(buffer,1,65535,f);fclose(f);buffer[n]=0;
    bool found=strstr(buffer,text)!=NULL;free(buffer);return found;
}
static int row_of(const char *title)
{
    for(unsigned i=0;library && i<library->count;i++)if(!strcmp(library->row[i].title,title))return (int)i;
    return -1;
}
/* a local page with a title (bookmarks need an address the url database keeps: data: pages have none) */
static void page_file(const char *name,const char *title,char *url,size_t size)
{
    char path[700];snprintf(path,sizeof(path),"%s",ciuki_profile_path("Bookmarks.html"));
    char *slash=strrchr(path,'/');assert(slash && (size_t)(slash-path)+strlen(name)+2<sizeof(path));
    strcpy(slash+1,name);
    FILE *f=fopen(path,"w");assert(f);fprintf(f,"<!doctype html><title>%s</title><p>%s</p>\n",title,title);assert(!fclose(f));
    nsurl *u=NULL;assert(netsurf_path_to_nsurl(path,&u)==NSERROR_OK);snprintf(url,size,"%s",nsurl_access(u));nsurl_unref(u);
}
/* a click on one of the panel's buttons, by its slot in the dialog */
static void press_button(int slot)
{
    struct du_rect b=ui.dialog.items[slot].box;
    assert(!ui.dialog.items[slot].hidden);
    click_at(b.x+b.w/2,b.y+b.h/2);
}
static void select_row(int index)
{
    struct du_widget *list=&ui.dialog.items[7];
    assert(index>=0 && (unsigned)index<list->count);
    for(unsigned i=0;i<list->count;i++)((struct du_item *)list->items)[i].selected=i==(unsigned)index;
    list->active=(unsigned)index;ciuki_chrome_ui_library_sync(&ui,library);ciuki_chrome_ui_library_focus_list(&ui);
    /* the toolkit tells the panel when the user selects a row; this is that event */
    struct du_event chosen={.type=DU_EV_SELECT,.id=LIB_LIST,.index=index};
    library_changed(&ui,&chosen,NULL);
}
static void library_checks(void)
{
    /* the panel opens on the page asked for, with the keys of Firefox and Chrome */
    shortcut(0x30);assert(library && ui.dialog.id==LIBRARY_DIALOG && library->page==CIUKI_LIB_BOOKMARKS);
    unsigned base=library->count;
    /* the blank tab has no page to add */
    press_button(15);assert(strstr(du_get(&ui,STATUS)->text,"no page to bookmark") && library->count==base);
    press_key(DU_KEY_ESC);assert(!library && !ui.dialog.kind);
    char address[600];
    page_file("bookmarked.html","Bookmarked page",address,sizeof(address));
    tab_new(address);
    pump_until(title_is,"Bookmarked page");
    shortcut(0x30);assert(library);
    press_button(15);assert(strstr(du_get(&ui,STATUS)->text,"Bookmark saved") && library->count==base+1);
    int added=row_of("Bookmarked page");assert(added>=0 && !library->row[added].folder && !strcmp(library->row[added].url,address));
    assert(file_has("Bookmarks.html","Bookmarked page"));
    /* the same page twice is refused, nothing changes */
    press_button(15);assert(strstr(du_get(&ui,STATUS)->text,"already in your bookmarks") && library->count==base+1);
    /* a folder: the dialog asks for its name, Enter creates it */
    int first=ciuki_chrome_ui_library_row(&ui);
    int parent_of_first=library->row[first].folder?library->row[first].key:library->row[first].parent;
    press_button(16);assert(ui.dialog.id==LIB_NAME_DIALOG && du_dialog_depth(&ui)==1);
    assert(!strcmp(ui.dialog.items[2].text,"New folder"));
    shortcut(0x1e);text("Reading list");press_key(DU_KEY_ENTER);
    assert(ui.dialog.id==LIBRARY_DIALOG && library && !du_dialog_depth(&ui));
    int folder=row_of("Reading list");
    /* the user selected nothing (the panel selects its first row by itself): at the top level */
    assert(folder>=0 && library->row[folder].folder);
    assert(library->row[folder].parent==-1 && library->row[folder].depth==0);
    (void)parent_of_first;
    assert(strstr(du_get(&ui,STATUS)->text,"Folder created") && file_has("Bookmarks.html","Reading list"));
    /* an empty name creates nothing; Esc in the name dialog neither */
    unsigned rows=library->count;
    press_button(16);shortcut(0x1e);press_key(DU_KEY_BACKSPACE);press_key(DU_KEY_ENTER);
    assert(ui.dialog.id==LIBRARY_DIALOG && library->count==rows);
    press_button(16);press_key(DU_KEY_ESC);assert(ui.dialog.id==LIBRARY_DIALOG && library->count==rows);
    /* a page added with the folder selected goes into it */
    press_key(DU_KEY_ESC);assert(!library);
    page_file("filed.html","Filed page",address,sizeof(address));
    tab_new(address);
    pump_until(title_is,"Filed page");
    shortcut(0x30);folder=row_of("Reading list");assert(folder>=0);
    select_row(folder);press_button(15);
    int filed=row_of("Filed page");folder=row_of("Reading list");
    assert(filed==folder+1 && library->row[filed].depth==library->row[folder].depth+1 && library->row[filed].parent==library->row[folder].key);
    /* a subfolder inside it */
    select_row(folder);press_button(16);shortcut(0x1e);text("Sub");press_key(DU_KEY_ENTER);
    int sub=row_of("Sub");folder=row_of("Reading list");assert(sub==folder+1 && library->row[sub].depth==library->row[folder].depth+1 && library->row[sub].folder);
    /* rename: F2 asks with the current title, Enter renames, the file has it */
    filed=row_of("Filed page");select_row(filed);
    press_key(DU_KEY_F2);assert(ui.dialog.id==LIB_NAME_DIALOG && !strcmp(ui.dialog.items[2].text,"Filed page"));
    shortcut(0x1e);text("Renamed page");press_key(DU_KEY_ENTER);
    assert(row_of("Renamed page")==filed && row_of("Filed page")<0 && strstr(du_get(&ui,STATUS)->text,"renamed"));
    assert(file_has("Bookmarks.html","Renamed page") && !file_has("Bookmarks.html","Filed page"));
    /* the folder too */
    select_row(row_of("Sub"));press_key(DU_KEY_F2);shortcut(0x1e);text("Sub folder");press_key(DU_KEY_ENTER);
    assert(row_of("Sub folder")>=0 && file_has("Bookmarks.html","Sub folder"));
    /* Open in a new tab opens the page; Open on a folder does nothing */
    unsigned tab_count=tabs.count;
    select_row(row_of("Reading list"));press_button(8);press_button(9);assert(library && tabs.count==tab_count);
    /* removing a bookmark takes that one only */
    unsigned before=library->count;
    select_row(row_of("Bookmarked page"));press_key(DU_KEY_DELETE);
    assert(library->count==before-1 && row_of("Bookmarked page")<0 && !file_has("Bookmarks.html","Bookmarked page"));
    assert(row_of("Renamed page")>=0);
    /* removing a folder asks first, and Enter (the default) keeps it */
    folder=row_of("Reading list");select_row(folder);press_key(DU_KEY_DELETE);
    assert(ui.dialog.id==LIB_CONFIRM_DIALOG);
    press_key(DU_KEY_ENTER);assert(ui.dialog.id==LIBRARY_DIALOG && row_of("Reading list")>=0 && row_of("Renamed page")>=0);
    /* another window changed the bookmarks meanwhile: the stale row is not edited */
    select_row(row_of("Renamed page"));
    {
        struct internet_profile_lock lock;assert(!ciuki_profile_transaction_begin(&lock));
        nsurl *gone=NULL;assert(nsurl_create(library->row[row_of("Renamed page")].url,&gone)==NSERROR_OK);
        hotlist_fini();hotlist_ready=hotlist_init(ciuki_profile_path("Bookmarks.html"),NULL)==NSERROR_OK;assert(hotlist_ready);
        hotlist_remove_url(gone);nsurl_unref(gone);
        assert(!ciuki_profile_replace("Bookmarks.html",save_hotlist,NULL));internet_profile_unlock(&lock);
    }
    press_key(DU_KEY_F2);shortcut(0x1e);text("Stale");press_key(DU_KEY_ENTER);
    assert(strstr(du_get(&ui,STATUS)->text,"changed in another window") && !file_has("Bookmarks.html","Stale"));
    assert(row_of("Renamed page")<0);                              /* the panel shows what is stored now */
    /* the folder: Delete, then the Remove button, takes it with what is inside */
    folder=row_of("Reading list");select_row(folder);press_key(DU_KEY_DELETE);assert(ui.dialog.id==LIB_CONFIRM_DIALOG);
    du_dialog_finish(&ui,0,NULL);
    assert(ui.dialog.id==LIBRARY_DIALOG && row_of("Reading list")<0 && row_of("Sub folder")<0 && strstr(du_get(&ui,STATUS)->text,"Folder removed"));
    assert(!file_has("Bookmarks.html","Reading list") && !file_has("Bookmarks.html","Sub folder"));
    /* a search lists matches flat; the history page lists what the profile remembers */
    press_key(DU_KEY_ESC);assert(!library);
    shortcut(0x23);assert(library && library->page==CIUKI_LIB_HISTORY);
    press_key(DU_KEY_ESC);assert(!library);
    shortcut(0x24);assert(library && library->page==CIUKI_LIB_DOWNLOADS);
    press_key(DU_KEY_ESC);assert(!library);
    while(tabs.count>1)tab_close(tabs.count-1);
    puts("PASS fx-browser2-ui library: add, folders, rename, delete and confirmation through the real hotlist and profile, stale rows refused");
}
/* fx-browser2-ui: finished downloads are kept in the profile (Downloads.lst) and shown by the panel. */
static void download_list_checks(void)
{
    memset(&download_log,0,sizeof(download_log));
    download_record("a.zip","/Documents/a.zip",100,CIUKI_DL_SAVED);
    download_record("b.zip","",50,CIUKI_DL_FAILED);
    assert(download_log.count==2 && file_has("Downloads.lst","CiukiDownloads 1") && file_has("Downloads.lst","a.zip") && file_has("Downloads.lst","b.zip"));
    /* a new session reads them back */
    memset(&download_log,0,sizeof(download_log));downloads_load();
    assert(download_log.count==2 && !strcmp(download_log.row[0].title,"b.zip") && download_log.row[0].state==CIUKI_DL_FAILED);
    assert(!strcmp(download_log.row[1].title,"a.zip") && download_log.row[1].bytes==100 && !strcmp(download_log.row[1].url,"/Documents/a.zip"));
    /* another window finished a download meanwhile: its entry is merged, not overwritten */
    {
        struct ciuki_download_log other={0};ciuki_download_log_add(&other,"other.iso","/Documents/other.iso",7,5000,CIUKI_DL_SAVED);
        ciuki_download_log_add(&other,"a.zip","/Documents/a.zip",100,4000,CIUKI_DL_SAVED);
        struct ciuki_download_log mine=download_log;download_log=other;
        struct internet_profile_lock lock;assert(!ciuki_profile_transaction_begin(&lock));
        assert(!ciuki_profile_replace("Downloads.lst",save_downloads,NULL));internet_profile_unlock(&lock);
        download_log=mine;
    }
    download_record("c.zip","/Documents/c.zip",9,CIUKI_DL_SAVED);
    assert(download_log.count==3 && !strcmp(download_log.row[0].title,"c.zip") && !strcmp(download_log.row[1].title,"a.zip") && !strcmp(download_log.row[2].title,"other.iso"));
    assert(file_has("Downloads.lst","other.iso") && !file_has("Downloads.lst","b.zip"));
    /* the panel lists them; Remove from list takes one, Clear list the rest, in the file too */
    shortcut(0x24);assert(library && library->page==CIUKI_LIB_DOWNLOADS && library->count==3);
    assert(!strcmp(ui.dialog.items[7].items[0].text[0],"c.zip") && !strcmp(ui.dialog.items[7].items[0].text[1],"Saved"));
    select_row(2);press_button(10);
    assert(library->count==2 && !file_has("Downloads.lst","other.iso") && file_has("Downloads.lst","c.zip") && file_has("Downloads.lst","a.zip"));
    press_button(11);
    assert(library->count==0 && download_log.count==0 && file_has("Downloads.lst","CiukiDownloads 1") && !file_has("Downloads.lst","a.zip"));
    assert(!ui.dialog.items[11].disabled==0 && ui.dialog.items[10].disabled);
    press_key(DU_KEY_ESC);assert(!library);
    /* a damaged file leaves what is in memory alone */
    download_record("keep.zip","/Documents/keep.zip",1,CIUKI_DL_SAVED);
    {
        FILE *f=fopen(ciuki_profile_path("Downloads.lst"),"w");assert(f);fputs("garbage\n",f);assert(!fclose(f));
    }
    downloads_load();assert(download_log.count==1 && !strcmp(download_log.row[0].title,"keep.zip"));
    puts("PASS fx-browser2-ui downloads: list kept in the profile, merged with other windows, removed and cleared from the panel");
}
/* ---- fx-browser2-ui round 3: bookmarks at the top level by default, moving (Cut/Paste, drag) and sorting,
 * and deleting the file of a download ---- */
static nserror seed_clear(const void *context)
{ (void)context;while(hotlist_node_delete(0)==NSERROR_OK){} return NSERROR_OK; }
static void bookmarks_clear(void)
{ nserror result=NSERROR_NOT_FOUND;assert(bookmarks_edit(seed_clear,NULL,&result) && result==NSERROR_OK); }
struct find_node { const char *title;int index; };
static nserror find_node_cb(void *context,unsigned index,unsigned depth,bool folder,nsurl *url,const char *title)
{
    struct find_node *f=context;(void)depth;(void)folder;(void)url;
    if(title && !strcmp(title,f->title) && f->index<0)f->index=(int)index;
    return NSERROR_OK;
}
static int node_index(const char *title)
{ struct find_node f={title,-1};(void)hotlist_nodes(&f,find_node_cb);return f.index; }
/* an address or a folder made inside the folder called \a parent (NULL: the top level), first in it */
static void seed_entry(const char *title,const char *address,const char *parent)
{
    struct bookmark_op op;memset(&op,0,sizeof(op));
    snprintf(op.row.url,sizeof(op.row.url),"%s",address);snprintf(op.row.title,sizeof(op.row.title),"%s",title);
    op.parent=parent?node_index(parent):-1;assert(!parent || op.parent>=0);
    nserror result=NSERROR_NOT_FOUND;assert(bookmarks_edit(bookmark_op_add,&op,&result) && result==NSERROR_OK);
}
static void seed_folder(const char *title,const char *parent)
{
    struct bookmark_op op;memset(&op,0,sizeof(op));
    snprintf(op.text,sizeof(op.text),"%s",title);
    op.parent=parent?node_index(parent):-1;assert(!parent || op.parent>=0);
    nserror result=NSERROR_NOT_FOUND;assert(bookmarks_edit(bookmark_op_folder,&op,&result) && result==NSERROR_OK);
}
/* the titles of the panel's rows in order, "A|B|" */
static void row_titles(char *out,size_t size)
{
    out[0]=0;
    for(unsigned i=0;library && i<library->count;i++) {
        size_t used=strlen(out);snprintf(out+used,size-used,"%s|",library->row[i].title);
    }
}
static bool rows_are(const char *expected)
{ char got[2048];row_titles(got,sizeof(got));if(strcmp(got,expected)) { fprintf(stderr,"rows: %s\nwant: %s\n",got,expected);return false; }return true; }
static bool file_before(const char *file,const char *first,const char *second)
{
    const char *path=ciuki_profile_path(file);FILE *f=path?fopen(path,"r"):NULL;
    if(!f)return false;
    char *buffer=calloc(1,65536);assert(buffer);size_t n=fread(buffer,1,65535,f);fclose(f);buffer[n]=0;
    const char *a=strstr(buffer,first),*b=strstr(buffer,second);
    bool ok=a && b && a<b;free(buffer);return ok;
}
/* a point inside row \a index of the panel's list (where a click or a drag starts) */
static bool row_point(int index,int *px,int *py)
{
    struct du_widget *list=&ui.dialog.items[7];
    for(int y=list->box.y+1;y<list->box.y+list->box.h;y++) {
        int x=list->box.x+40;
        if(du_list_hit(list,x,y)==index) { *px=x;*py=y;return true; }
    }
    return false;
}
/* the real mouse: press on row \a from, move away, release at (x, y) */
static void drag_to_point(int from,int x,int y)
{
    int fx,fy;assert(row_point(from,&fx,&fy));
    input(CIUKI_INPUT_MOTION,0,fx,fy);input(CIUKI_INPUT_BUTTON,1,1,0);
    input(CIUKI_INPUT_MOTION,0,fx+8,fy);
    input(CIUKI_INPUT_MOTION,0,(fx+x)/2,(fy+y)/2);
    input(CIUKI_INPUT_MOTION,0,x,y);
    input(CIUKI_INPUT_BUTTON,1,0,0);
}
static void drag_to_row(int from,int to)
{ int x,y;assert(row_point(to,&x,&y));drag_to_point(from,x,y); }
static void click_row(int index)
{ int x,y;assert(row_point(index,&x,&y));ui.last_click_widget=-1;click_at(x,y);ui.last_click_widget=-1; }
static void remove_bookmark_row(const char *title)
{
    int row=row_of(title);assert(row>=0);select_row(row);press_key(DU_KEY_DELETE);
    if(ui.dialog.id==LIB_CONFIRM_DIALOG)du_dialog_finish(&ui,0,NULL);
    assert(ui.dialog.id==LIBRARY_DIALOG && row_of(title)<0);
}
static void library_move_checks(void)
{
    char address[600],added[600];
    page_file("added.html","Added page",added,sizeof(added));
    bookmarks_clear();
    seed_entry("Charlie page","https://z.test/",NULL);seed_entry("Mike page","https://a.test/",NULL);
    seed_folder("Beta",NULL);seed_folder("Alpha",NULL);
    seed_entry("Alpha one","https://q.test/","Alpha");seed_entry("Zulu page","https://b.test/","Alpha");
    shortcut(0x30);assert(library && library->page==CIUKI_LIB_BOOKMARKS && ui.dialog.id==LIBRARY_DIALOG);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    /* the panel selected its first row, a folder, on its own: the user chose nothing, so a new page goes to the top level */
    assert(ciuki_chrome_ui_library_row(&ui)==0 && library->row[0].folder && !library_chosen);
    press_key(DU_KEY_ESC);
    tab_new(added);pump_until(title_is,"Added page");
    shortcut(0x30);assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    press_button(15);
    assert(strstr(du_get(&ui,STATUS)->text,"Bookmark saved"));
    int row=row_of("Added page");assert(row==0 && library->row[row].parent==-1 && library->row[row].depth==0);
    assert(rows_are("Added page|Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    remove_bookmark_row("Added page");
    /* ... and so does a new folder */
    press_button(16);assert(ui.dialog.id==LIB_NAME_DIALOG);shortcut(0x1e);text("Gamma");press_key(DU_KEY_ENTER);
    row=row_of("Gamma");assert(row==0 && library->row[row].parent==-1 && library->row[row].depth==0 && library->row[row].folder);
    remove_bookmark_row("Gamma");
    /* a row the user selected (a real click) is where it goes: inside a folder, beside an address */
    click_row(row_of("Beta"));assert(library_chosen);
    press_button(15);row=row_of("Added page");
    assert(row==row_of("Beta")+1 && library->row[row].parent==library->row[row_of("Beta")].key && library->row[row].depth==1);
    remove_bookmark_row("Added page");
    /* a selected address: the new one goes right after it, in its folder (Firefox's Library), and is the row the panel selects next */
    click_row(row_of("Mike page"));press_button(15);
    row=row_of("Added page");assert(row==row_of("Mike page")+1 && library->row[row].parent==library->row[row_of("Mike page")].parent && library->row[row].depth==0);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Added page|Charlie page|") && ciuki_chrome_ui_library_row(&ui)==row);
    assert(file_before("Bookmarks.html","Mike page","Added page") && file_before("Bookmarks.html","Added page","Charlie page"));
    remove_bookmark_row("Added page");
    click_row(row_of("Zulu page"));press_button(15);
    row=row_of("Added page");assert(row==row_of("Zulu page")+1 && library->row[row].parent==library->row[row_of("Alpha")].key && library->row[row].depth==1);
    assert(rows_are("Alpha|Zulu page|Added page|Alpha one|Beta|Mike page|Charlie page|") && file_before("Bookmarks.html","Zulu page","Added page") && file_before("Bookmarks.html","Added page","Alpha one"));
    remove_bookmark_row("Added page");
    /* ... and so does a new folder */
    click_row(row_of("Mike page"));press_button(16);assert(ui.dialog.id==LIB_NAME_DIALOG);shortcut(0x1e);text("Delta");press_key(DU_KEY_ENTER);
    row=row_of("Delta");assert(row==row_of("Mike page")+1 && library->row[row].folder && library->row[row].parent==-1);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Delta|Charlie page|"));
    remove_bookmark_row("Delta");
    /* a stale selection (another window changed that row) is refused, nothing is added */
    click_row(row_of("Mike page"));
    {
        struct ciuki_library_row stale=library->row[row_of("Mike page")];
        snprintf(stale.title,sizeof(stale.title),"Mike page gone");
        struct bookmark_op op;memset(&op,0,sizeof(op));
        snprintf(op.row.url,sizeof(op.row.url),"%s",added);snprintf(op.row.title,sizeof(op.row.title),"Added page");
        op.parent=-1;op.has_target=1;op.target=stale;
        nserror result=NSERROR_OK;assert(bookmarks_edit(bookmark_op_add,&op,&result) && result==NSERROR_NOT_FOUND);
        op.text[0]='X';op.text[1]=0;result=NSERROR_OK;assert(bookmarks_edit(bookmark_op_folder,&op,&result) && result==NSERROR_NOT_FOUND);
        assert(row_of("Added page")<0 && row_of("X")<0);
    }
    library_chosen=false;
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    /* once a page was added the selection is the panel's again: the next one goes to the top level */
    click_row(row_of("Beta"));press_button(15);assert(!library_chosen);
    remove_bookmark_row("Added page");
    press_button(15);row=row_of("Added page");assert(row>=0 && library->row[row].parent==-1);
    remove_bookmark_row("Added page");
    /* switching pages and searching are not choices either */
    click_row(row_of("Beta"));assert(library_chosen);
    library_changed(&ui,&(struct du_event){.type=DU_EV_SELECT,.id=LIB_TABS,.index=CIUKI_LIB_BOOKMARKS},NULL);assert(!library_chosen);
    press_key(DU_KEY_ESC);assert(!library);

    /* ---- sorting: the top level when the user chose nothing; by name or by address, either direction ---- */
    shortcut(0x30);
    press_button(20);assert(strstr(du_get(&ui,STATUS)->text,"Sorted by name.") && rows_are("Alpha|Zulu page|Alpha one|Beta|Charlie page|Mike page|"));
    assert(file_before("Bookmarks.html","Charlie page","Mike page"));
    press_button(20);assert(strstr(du_get(&ui,STATUS)->text,"Z to A") && rows_are("Beta|Alpha|Zulu page|Alpha one|Mike page|Charlie page|"));
    assert(file_before("Bookmarks.html","Mike page","Charlie page"));
    press_button(21);assert(strstr(du_get(&ui,STATUS)->text,"Sorted by address.") && rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    press_button(21);assert(rows_are("Beta|Alpha|Zulu page|Alpha one|Charlie page|Mike page|"));
    /* the header of a column sorts too (the toolkit's DU_EV_SORT): Name, then Address */
    library_changed(&ui,&(struct du_event){.type=DU_EV_SORT,.id=LIB_LIST,.index=0},NULL);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Charlie page|Mike page|"));
    library_changed(&ui,&(struct du_event){.type=DU_EV_SORT,.id=LIB_LIST,.index=1},NULL);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    /* a folder the user chose: its own contents, the rest stays */
    click_row(row_of("Alpha"));press_button(20);
    assert(rows_are("Alpha|Alpha one|Zulu page|Beta|Mike page|Charlie page|") && file_before("Bookmarks.html","Alpha one","Zulu page"));
    /* an address the user chose: the folder it is in */
    click_row(row_of("Zulu page"));press_button(20);               /* the same field again: the other direction */
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|") && strstr(du_get(&ui,STATUS)->text,"Z to A"));
    /* the sort does not leave the choice behind */
    assert(!library_chosen);

    /* ---- Cut and Paste ---- */
    assert(ui.dialog.items[19].disabled);
    click_row(row_of("Mike page"));press_button(18);
    assert(strstr(du_get(&ui,STATUS)->text,"is cut") && !ui.dialog.items[19].disabled && library_cut_set);
    click_row(row_of("Beta"));press_button(19);
    row=row_of("Mike page");assert(strstr(du_get(&ui,STATUS)->text,"Bookmark moved") && row==row_of("Beta")+1);
    assert(library->row[row].parent==library->row[row_of("Beta")].key && library->row[row].depth==1);
    assert(ui.dialog.items[19].disabled && !library_cut_set);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    assert(file_before("Bookmarks.html","Beta","Mike page") && file_before("Bookmarks.html","Mike page","Charlie page"));
    /* with the keys: Ctrl+X on the list, Ctrl+V on an address puts it just before that address */
    click_row(row_of("Mike page"));
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);press_key(0x2d);input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(library_cut_set);
    click_row(row_of("Charlie page"));
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);press_key(0x2f);input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    row=row_of("Mike page");assert(row+1==row_of("Charlie page") && library->row[row].parent==-1 && library->row[row].depth==0);
    assert(rows_are("Alpha|Zulu page|Alpha one|Beta|Mike page|Charlie page|"));
    /* Paste with nothing chosen: the top level, last */
    click_row(row_of("Zulu page"));press_button(18);
    library_chosen=false;press_button(19);
    assert(row_of("Zulu page")==(int)library->count-1 && library->row[row_of("Zulu page")].parent==-1);
    assert(file_before("Bookmarks.html","Charlie page","Zulu page"));
    /* put it back where it was */
    click_row(row_of("Zulu page"));press_button(18);click_row(row_of("Alpha"));press_button(19);
    assert(row_of("Zulu page")==row_of("Alpha")+2 && library->row[row_of("Zulu page")].depth==1);
    /* a folder is not moved into itself or into what it holds; nothing changes */
    char before[2048];row_titles(before,sizeof(before));
    click_row(row_of("Alpha"));press_button(18);
    click_row(row_of("Alpha one"));press_button(19);
    assert(strstr(du_get(&ui,STATUS)->text,"cannot be moved into itself") && rows_are(before));
    click_row(row_of("Alpha"));press_button(18);click_row(row_of("Alpha"));press_button(19);
    assert(strstr(du_get(&ui,STATUS)->text,"already there") && rows_are(before));

    /* a folder moves with everything in it, and comes back the same way (nothing chosen: the top level, last) */
    click_row(row_of("Alpha"));press_button(18);click_row(row_of("Beta"));press_button(19);
    assert(rows_are("Beta|Alpha|Alpha one|Zulu page|Mike page|Charlie page|"));
    assert(library->row[row_of("Alpha")].depth==1 && library->row[row_of("Alpha one")].depth==2 && library->row[row_of("Zulu page")].depth==2);
    assert(library->row[row_of("Alpha one")].parent==library->row[row_of("Alpha")].key);
    assert(file_before("Bookmarks.html","Beta","Alpha one") && file_before("Bookmarks.html","Zulu page","Mike page"));
    click_row(row_of("Alpha"));press_button(18);library_chosen=false;press_button(19);
    assert(rows_are("Beta|Mike page|Charlie page|Alpha|Alpha one|Zulu page|") && library->row[row_of("Alpha")].depth==0 && library->row[row_of("Zulu page")].depth==1);

    /* ---- drag: onto a folder it goes inside, onto an address just before it, onto empty space to the top level ---- */
    int from=row_of("Charlie page"),to=row_of("Beta");
    drag_to_row(from,to);
    row=row_of("Charlie page");assert(strstr(du_get(&ui,STATUS)->text,"Bookmark moved") && row==row_of("Beta")+1 && library->row[row].depth==1);
    assert(library_drag_row==-1 && ui.dialog.items[7].drop_hot==0);
    drag_to_row(row_of("Charlie page"),row_of("Zulu page"));
    assert(row_of("Charlie page")+1==row_of("Zulu page") && library->row[row_of("Charlie page")].parent==library->row[row_of("Alpha")].key);
    int ex,ey;ex=ui.dialog.items[7].box.x+40;ey=ui.dialog.items[7].box.y+ui.dialog.items[7].box.h-6;
    assert(du_list_hit(&ui.dialog.items[7],ex,ey)<0);
    drag_to_point(row_of("Charlie page"),ex,ey);
    row=row_of("Charlie page");assert(row==(int)library->count-1 && library->row[row].parent==-1 && library->row[row].depth==0);
    /* a drop where the row was picked up changes nothing; so does a drag that stays inside the press square */
    char same[2048];row_titles(same,sizeof(same));
    int px,py;assert(row_point(row_of("Mike page"),&px,&py));
    input(CIUKI_INPUT_MOTION,0,px,py);input(CIUKI_INPUT_BUTTON,1,1,0);input(CIUKI_INPUT_MOTION,0,px+30,py);input(CIUKI_INPUT_MOTION,0,px,py);input(CIUKI_INPUT_BUTTON,1,0,0);
    assert(rows_are(same));
    /* a folder dragged into its own content is refused */
    drag_to_row(row_of("Alpha"),row_of("Zulu page"));
    assert(strstr(du_get(&ui,STATUS)->text,"cannot be moved into itself") && rows_are(same));
    /* a drag that starts on a row is remembered until the drop */
    library_changed(&ui,&(struct du_event){.type=DU_EV_DRAG,.id=LIB_LIST,.index=0,.key=1},NULL);
    assert(library_drag_row==0);library_drag_row=-1;
    press_key(DU_KEY_ESC);assert(!library);
    bookmarks_clear();
    while(tabs.count>1)tab_close(tabs.count-1);
    (void)address;
    puts("PASS fx-browser2-ui bookmarks round 3: top level unless the user selected, sort by name/address both ways, Cut/Paste, drag, never into itself, file order");
}
/* Delete file and Remove from list on the Downloads page */
/* the Recycle Bin service runs for real (the Files model's jobs, policy and INFO2 records) over the in-memory FAT-like tree of the
 * Files tests; only the volume capacity, the clock and the media state (which drives are fixed) are supplied */
static uint64_t recycle_capacity;
static uint32_t recycle_fixed;
static int64_t recycle_clock(void) { return 1792000000; }
static uint64_t recycle_size(char drive) { (void)drive;return recycle_capacity; }
static uint32_t recycle_media(void) { return recycle_fixed; }
static int live_owner(uint32_t pid,uint32_t *actual,uint64_t *start)
{ *actual=pid?pid:(uint32_t)getpid();*start=7;return 0; }
static unsigned bin_items(const char *prefix)
{
    unsigned n=0;
    for(int i=0;i<FAKE_NODES;i++)if(fake_nodes[i].live && !strncmp(fake_nodes[i].path,prefix,strlen(prefix)))n++;
    return n;
}
static bool info2_has(const char *drive_dir,const char *text)
{
    char path[64];snprintf(path,sizeof(path),"%s/INFO2",drive_dir);
    int n=fake_lookup(path);
    size_t length=strlen(text),size=n>=0?(size_t)fake_nodes[n].meta.size:0;
    for(size_t at=0;at+length<=size;at++)if(!memcmp(fake_nodes[n].data+at,text,length))return true;
    return false;
}
/* the shell's Undo journal (Files' Edit > Undo, apps/files/operations.inc): levels in it, and the newest one's kind and first source */
static unsigned undo_levels(unsigned *kind,char *source)
{
    struct fm_undo_log log;
    if(fm_undo_load(&fake_vfs,&log))return 0;
    unsigned levels=log.levels;
    if(kind)*kind=log.kind;
    if(source)snprintf(source,FM_PATH,"%s",log.count?log.entries[0].source:"");
    fm_undo_free(&log);
    return levels;
}
/* what Files' Edit > Undo does: start the newest level and run its job to the end; returns the start error */
static int files_undo(void)
{
    struct fm_job *job=calloc(1,sizeof(*job));
    assert(job);
    int error=fm_undo_start(job,&fake_vfs);
    if(!error) {
        for(unsigned i=0;(job->state==FM_RUNNING || job->state==FM_REPLACE) && i<100000;i++) {
            if(job->state==FM_REPLACE)fm_job_answer(job,FM_YES);else (void)fm_job_step(job);
        }
        assert(job->state==FM_DONE);
        fm_job_destroy(job);
    }
    free(job);
    return error;
}
static void shift_delete(void)
{ input(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0);press_key(DU_KEY_DELETE);input(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0); }
static void download_delete_checks(void)
{
    char path[700],real[700];
    snprintf(real,sizeof(real),"%s",ciuki_profile_path("Bookmarks.html"));
    char *slash=strrchr(real,'/');assert(slash);strcpy(slash+1,"download-real.bin");
    FILE *f=fopen(real,"w");assert(f);fputs("payload",f);assert(!fclose(f));
    fake_image_tree();
    assert(fake_create("/Downloads",FM_DIR)>=0 && fake_create("/mnt/d",FM_DIR)>=0 && fake_create("/mnt/d/Saved",FM_DIR)>=0);
    fake_file("/Downloads/one.bin",7,1);fake_file("/Downloads/two.bin",7,2);fake_file("/Downloads/big.bin",30000,3);
    fake_file("/mnt/d/Saved/usb.bin",9,4);fake_file("/Downloads/three.bin",5,5);fake_file("/Downloads/four.bin",5,6);
    recycle_capacity=1ull<<30;recycle_fixed=0;
    ciuki_recycle_vfs=&fake_vfs;ciuki_recycle_fixed_hook=recycle_media;rb_clock_hook=recycle_clock;rb_capacity_hook=recycle_size;
    (void)downloads_edit(download_clear,NULL);
    download_record("gone.bin","/Downloads/gone.bin",3,CIUKI_DL_SAVED);
    download_record("folder.bin","/Downloads",3,CIUKI_DL_SAVED);
    download_record("big.bin","/Downloads/big.bin",30000,CIUKI_DL_SAVED);
    download_record("usb.bin","/mnt/d/Saved/usb.bin",9,CIUKI_DL_SAVED);
    download_record("four.bin","/Downloads/four.bin",5,CIUKI_DL_SAVED);
    download_record("three.bin","/Downloads/three.bin",5,CIUKI_DL_SAVED);
    download_record("two.bin","/Downloads/two.bin",7,CIUKI_DL_SAVED);
    download_record("one.bin","/Downloads/one.bin",7,CIUKI_DL_SAVED);
    download_record("real.bin",real,7,CIUKI_DL_SAVED);
    download_record("failed.bin","",0,CIUKI_DL_FAILED);
    shortcut(0x24);assert(library && library->page==CIUKI_LIB_DOWNLOADS && library->count==10);
    assert(!strcmp(library->row[0].title,"failed.bin"));
    /* Delete file is for a saved file: a failed download has none */
    click_row(0);assert(ui.dialog.items[22].disabled);
    /* plain Delete file sends the file to the Recycle Bin, after asking (the policy asks by default); Cancel and Esc keep it */
    click_row(row_of("one.bin"));assert(!ui.dialog.items[22].disabled);
    press_button(22);assert(ui.dialog.id==LIB_DELETE_DIALOG && !strcmp(ui.dialog.title,"Delete file") && strstr(ui.dialog.text,"Recycle Bin") && ui.dialog.focus==0);
    du_dialog_finish(&ui,1,NULL);
    assert(ui.dialog.id==LIBRARY_DIALOG && fake_lookup("/Downloads/one.bin")>=0 && row_of("one.bin")>=0 && !bin_items("/RECYCLED/D"));
    press_button(22);assert(ui.dialog.id==LIB_DELETE_DIALOG);press_key(DU_KEY_ESC);
    assert(ui.dialog.id==LIBRARY_DIALOG && fake_lookup("/Downloads/one.bin")>=0 && row_of("one.bin")>=0);
    /* Delete moves the file to RECYCLED under its record (Files lists it and restores it), and the entry leaves the list */
    press_button(22);du_dialog_finish(&ui,0,NULL);
    assert(ui.dialog.id==LIBRARY_DIALOG && fake_lookup("/Downloads/one.bin")<0 && row_of("one.bin")<0 && strstr(du_get(&ui,STATUS)->text,"Recycle Bin"));
    assert(bin_items("/RECYCLED/D")==1 && info2_has("/RECYCLED","C:\\Downloads\\one.bin"));
    assert(!file_has("Downloads.lst","/Downloads/one.bin") && file_has("Downloads.lst","/Downloads/two.bin"));
    /* ... and records an Undo level in the shell's journal, like an Explorer delete: Files' Edit > Undo brings the file back */
    {
        unsigned kind=0;char source[FM_PATH];
        assert(undo_levels(&kind,source)==1 && kind==FM_DELETE && !strcmp(source,"/Downloads/one.bin"));
        assert(!files_undo() && fake_lookup("/Downloads/one.bin")>=0 && !bin_items("/RECYCLED/D") && !undo_levels(NULL,NULL));
        assert(!ciuki_recycle_delete("/Downloads/one.bin",0,NULL) && fake_lookup("/Downloads/one.bin")<0 && bin_items("/RECYCLED/D")==1);
    }
    /* Remove from list takes the entry and keeps the file */
    click_row(row_of("two.bin"));press_button(10);
    assert(row_of("two.bin")<0 && fake_lookup("/Downloads/two.bin")>=0 && !file_has("Downloads.lst","/Downloads/two.bin"));
    /* Delete (no Shift) in the list takes the entry only; the file stays */
    click_row(row_of("three.bin"));press_key(DU_KEY_DELETE);
    assert(ui.dialog.id==LIBRARY_DIALOG && row_of("three.bin")<0 && fake_lookup("/Downloads/three.bin")>=0);
    /* Shift+Delete deletes for good, after asking, and the default answer is Cancel */
    download_record("two.bin","/Downloads/two.bin",7,CIUKI_DL_SAVED);library_reload(0,false);
    click_row(row_of("two.bin"));shift_delete();
    assert(ui.dialog.id==LIB_DELETE_DIALOG && !strcmp(ui.dialog.title,"Delete file permanently") && strstr(ui.dialog.text,"cannot be restored") && ui.dialog.focus==1);
    du_dialog_finish(&ui,1,NULL);assert(fake_lookup("/Downloads/two.bin")>=0 && row_of("two.bin")>=0);
    shift_delete();du_dialog_finish(&ui,0,NULL);
    assert(fake_lookup("/Downloads/two.bin")<0 && row_of("two.bin")<0 && bin_items("/RECYCLED/D")==1 && strstr(du_get(&ui,STATUS)->text,"File deleted"));
    /* a delete for good has no inverse: as in Files it clears the journal (the earlier recycled delete can no longer be undone) */
    assert(!undo_levels(NULL,NULL));
    /* a file on a drive that is not a fixed disk goes for good, and the question says so */
    click_row(row_of("usb.bin"));press_button(22);
    assert(ui.dialog.id==LIB_DELETE_DIALOG && !strcmp(ui.dialog.title,"Delete file permanently") && strstr(ui.dialog.text,"cannot be restored") && ui.dialog.focus==1);
    du_dialog_finish(&ui,1,NULL);assert(fake_lookup("/mnt/d/Saved/usb.bin")>=0);
    /* the same drive, once the media state says it is fixed, has its own bin */
    recycle_fixed=1u<<3;
    press_button(22);assert(ui.dialog.id==LIB_DELETE_DIALOG && strstr(ui.dialog.text,"Recycle Bin") && ui.dialog.focus==0);
    du_dialog_finish(&ui,0,NULL);
    assert(fake_lookup("/mnt/d/Saved/usb.bin")<0 && bin_items("/mnt/d/RECYCLED/D")==1 && info2_has("/mnt/d/RECYCLED","D:\\Saved\\usb.bin") && bin_items("/RECYCLED/D")==1);
    /* Recycle Bin Properties: "Do not move files to the Recycle Bin" turns a Delete into a delete for good ... */
    struct rb_policy policy;rb_policy_default(&policy);policy.nuke=1;assert(!rb_policy_save(&fake_vfs,&policy));
    click_row(row_of("four.bin"));press_button(22);
    assert(ui.dialog.id==LIB_DELETE_DIALOG && !strcmp(ui.dialog.title,"Delete file permanently") && strstr(ui.dialog.text,"cannot be restored"));
    du_dialog_finish(&ui,1,NULL);assert(fake_lookup("/Downloads/four.bin")>=0);
    /* ... and without "Display delete confirmation dialog" the file is recycled at once, without a question */
    rb_policy_default(&policy);policy.confirm=0;assert(!rb_policy_save(&fake_vfs,&policy));
    press_button(22);
    assert(ui.dialog.id==LIBRARY_DIALOG && fake_lookup("/Downloads/four.bin")<0 && row_of("four.bin")<0 && bin_items("/RECYCLED/D")==2 &&
           strstr(du_get(&ui,STATUS)->text,"Recycle Bin") && info2_has("/RECYCLED","C:\\Downloads\\four.bin"));
    rb_policy_default(&policy);assert(!rb_policy_save(&fake_vfs,&policy));
    /* a file larger than the bin may hold stays where it is, with its entry, and the user is told what to do */
    recycle_capacity=100;      /* the bin may hold 10 % of the drive: 10 bytes */
    click_row(row_of("big.bin"));press_button(22);du_dialog_finish(&ui,0,NULL);
    assert(fake_lookup("/Downloads/big.bin")>=0 && row_of("big.bin")>=0 && bin_items("/RECYCLED/D")==2 && strstr(du_get(&ui,STATUS)->text,"too large for the Recycle Bin"));
    recycle_capacity=1ull<<30;
    /* a file that is already gone only leaves the list */
    click_row(row_of("gone.bin"));press_button(22);du_dialog_finish(&ui,0,NULL);
    assert(row_of("gone.bin")<0 && strstr(du_get(&ui,STATUS)->text,"File deleted"));
    /* a folder is never deleted, and keeps its entry */
    click_row(row_of("folder.bin"));press_button(22);du_dialog_finish(&ui,0,NULL);
    assert(row_of("folder.bin")>=0 && fake_lookup("/Downloads")>=0 && strstr(du_get(&ui,STATUS)->text,"Unable to delete"));
    /* a service failure is an error, never an implicit permanent delete: whichever file system operation of the job fails, the file
     * is either still where it was or is in the bin with its record (the failing operation is injected one after the other) */
    for(unsigned n=1;n<=120;n++) {
        int recycled=0;
        fake_file("/Downloads/inject.bin",5,9);
        unsigned before=bin_items("/RECYCLED/D");
        fake_countdown=(int)n;
        int r=ciuki_recycle_delete("/Downloads/inject.bin",0,&recycled);
        fake_countdown=0;
        bool stayed=fake_lookup("/Downloads/inject.bin")>=0,binned=bin_items("/RECYCLED/D")>before;
        if(r<0)assert(stayed && !recycled && !binned);          /* refused: nothing moved, nothing recorded */
        else assert(!stayed && recycled && binned);              /* done: in the bin */
        if(stayed)assert(!ciuki_recycle_delete("/Downloads/inject.bin",CIUKI_RECYCLE_PERMANENT,NULL) && fake_lookup("/Downloads/inject.bin")<0);
    }
    /* the journal: recycled deletes stack newest first (Explorer undoes the last ten), Undo restores them in turn, a delete that
     * cannot take its level never fails, and a journal held by another job for more than two seconds leaves the file alone */
    {
        int recycled=0,journaled=0;unsigned kind=0;char source[FM_PATH];
        /* the failure injection above may have failed the unlink of the lock or the journal itself: a fresh start, as the session start does */
        (void)fake_vfs.unlink(fake_vfs.ctx,FM_UNDO_LOCK_FILE);(void)fake_vfs.unlink(fake_vfs.ctx,FM_UNDO_FILE);
        for(int i=0;i<FAKE_NODES;i++)    /* ... and the bins' own locks (INFO2.lck) */
            if(fake_nodes[i].live && strstr(fake_nodes[i].path,".lck"))(void)fake_vfs.unlink(fake_vfs.ctx,fake_nodes[i].path);
        assert(!undo_levels(NULL,NULL));
        fake_file("/Downloads/j1.bin",5,11);fake_file("/Downloads/j2.bin",5,12);
        assert(!ciuki_recycle_delete_undo("/Downloads/j1.bin",0,&recycled,&journaled) && recycled && journaled && undo_levels(&kind,source)==1);
        assert(!ciuki_recycle_delete_undo("/Downloads/j2.bin",0,&recycled,&journaled) && recycled && journaled);
        assert(undo_levels(&kind,source)==2 && kind==FM_DELETE && !strcmp(source,"/Downloads/j2.bin"));
        assert(!files_undo() && fake_lookup("/Downloads/j2.bin")>=0 && fake_lookup("/Downloads/j1.bin")<0 && undo_levels(&kind,source)==1 && !strcmp(source,"/Downloads/j1.bin"));
        assert(!files_undo() && fake_lookup("/Downloads/j1.bin")>=0 && !undo_levels(NULL,NULL) && files_undo()==-ENOENT);
        /* a delete for good (Shift) reports no level and drops the older ones */
        assert(!ciuki_recycle_delete_undo("/Downloads/j1.bin",0,&recycled,&journaled) && journaled && undo_levels(NULL,NULL)==1);
        assert(!ciuki_recycle_delete_undo("/Downloads/j2.bin",CIUKI_RECYCLE_PERMANENT,&recycled,&journaled) && !recycled && !journaled && !undo_levels(NULL,NULL));
        /* a level whose original path is taken again is dropped, never replayed over the new file */
        fake_file("/Downloads/j2.bin",5,12);
        assert(!ciuki_recycle_delete_undo("/Downloads/j2.bin",0,&recycled,&journaled) && journaled && undo_levels(NULL,NULL)==1);
        fake_file("/Downloads/j2.bin",5,13);          /* the original path is taken again: Undo must not overwrite it */
        assert(files_undo()==-EEXIST && !undo_levels(NULL,NULL) && fake_lookup("/Downloads/j2.bin")>=0);
        /* a settings folder that cannot be written (no journal, no lock) never stops the delete: it still goes through the bin */
        {
            char folder[FM_PATH];snprintf(folder,sizeof(folder),"%s",FM_UNDO_FILE);
            char *cut=strrchr(folder,'/');assert(cut);*cut=0;
            fake_file("/Downloads/j3.bin",5,14);
            snprintf(fake_readonly,sizeof(fake_readonly),"%s",folder);
            assert(!ciuki_recycle_delete_undo("/Downloads/j3.bin",0,&recycled,&journaled) && recycled && !journaled && fake_lookup("/Downloads/j3.bin")<0);
            fake_readonly[0]=0;
            assert(!undo_levels(NULL,NULL) && fake_lookup(FM_UNDO_LOCK_FILE)<0);
        }
        /* the journal lock is held by a live job: the delete waits two seconds, then leaves the file and says so */
        const char *lock=FM_UNDO_LOCK_FILE;
        uint8_t record[24]={'C','I','U','K','U','L','K','1'};
        desk_link_put32(record+8,(uint32_t)getpid());desk_link_put32(record+16,7);desk_link_put32(record+20,0);
        assert(!fm_write_new(&fake_vfs,lock,record,sizeof(record)));
        fm_undo_owner_hook=live_owner;
        struct timespec t0,t1;clock_gettime(CLOCK_MONOTONIC,&t0);
        assert(ciuki_recycle_delete_undo("/Downloads/j2.bin",0,&recycled,&journaled)==-EBUSY && !recycled && !journaled);
        clock_gettime(CLOCK_MONOTONIC,&t1);
        long ms=(t1.tv_sec-t0.tv_sec)*1000+(t1.tv_nsec-t0.tv_nsec)/1000000;
        assert(ms>=1500 && ms<8000 && fake_lookup("/Downloads/j2.bin")>=0 && !undo_levels(NULL,NULL));
        download_record("j2.bin","/Downloads/j2.bin",5,CIUKI_DL_SAVED);library_reload(0,false);
        click_row(row_of("j2.bin"));press_button(22);du_dialog_finish(&ui,0,NULL);
        assert(row_of("j2.bin")>=0 && fake_lookup("/Downloads/j2.bin")>=0 && strstr(du_get(&ui,STATUS)->text,"Another file operation"));
        assert(library);
        assert(!fake_vfs.unlink(fake_vfs.ctx,lock));fm_undo_owner_hook=NULL;
        assert(!ciuki_recycle_delete_undo("/Downloads/j2.bin",0,&recycled,&journaled) && recycled && journaled);
        assert(!files_undo() && fake_lookup("/Downloads/j2.bin")>=0);
        library_reload(0,false);
    }
    /* the file system of the process itself (no test tree): Shift+Delete removes a real file */
    ciuki_recycle_vfs=NULL;
    click_row(row_of("real.bin"));shift_delete();assert(ui.dialog.id==LIB_DELETE_DIALOG);du_dialog_finish(&ui,0,NULL);
    assert(access(real,F_OK)!=0 && row_of("real.bin")<0 && strstr(du_get(&ui,STATUS)->text,"File deleted"));
    press_key(DU_KEY_ESC);assert(!library);
    ciuki_recycle_vfs=NULL;ciuki_recycle_fixed_hook=NULL;rb_clock_hook=NULL;rb_capacity_hook=NULL;
    (void)path;(void)downloads_edit(download_clear,NULL);
    puts("PASS fx-browser2-ui downloads round 4: Delete file goes through the Recycle Bin service (records, per-drive bins, policy), Shift+Delete deletes for good after asking, too-large and failing deletes keep the file");
}
/* fx-browser2-ui: the history panel lists the remembered pages, newest first, opens and forgets them. */
static void history_checks(void)
{
    assert(!ciuki_profile_visit("https://history-one.test/") && !ciuki_profile_visit("https://history-two.test/page") && !ciuki_profile_history_save());
    shortcut(0x23);assert(library && library->page==CIUKI_LIB_HISTORY);
    int first=-1,second=-1;       /* the url database knows no titles here: rows are found by address */
    for(unsigned i=0;i<library->count;i++) {
        if(!strcmp(library->row[i].url,"https://history-two.test/page"))first=(int)i;
        if(!strcmp(library->row[i].url,"https://history-one.test/"))second=(int)i;
    }
    assert(first>=0 && second==first+1 && library->row[first].when>0);        /* newest first */
    assert(!strncmp(ui.dialog.items[7].items[first].text[2],"Today",5));
    select_row(first);press_button(10);       /* Forget page */
    assert(strstr(du_get(&ui,STATUS)->text,"forgotten") && !file_has("History.html","history-two.test") && file_has("History.html","history-one.test"));
    first=-1;for(unsigned i=0;i<library->count;i++)if(!strcmp(library->row[i].url,"https://history-two.test/page"))first=(int)i;
    assert(first<0);
    press_key(DU_KEY_ESC);assert(!library);
    puts("PASS fx-browser2-ui history: rows newest first with dates, forget page, file updated");
}
/* ---- fx-browser2-ui round 3: a window the page asks for is a tab; the caret and the focus come back with the
 * tab; a background tab over its memory budget is unloaded and loaded again when shown ---- */
static void write_page(const char *name,const char *html,char *url,size_t size)
{
    char path[700];snprintf(path,sizeof(path),"%s",ciuki_profile_path("Bookmarks.html"));
    char *slash=strrchr(path,'/');assert(slash && (size_t)(slash-path)+strlen(name)+2<sizeof(path));
    strcpy(slash+1,name);
    FILE *f=fopen(path,"w");assert(f);fputs(html,f);assert(!fclose(f));
    nsurl *u=NULL;assert(netsurf_path_to_nsurl(path,&u)==NSERROR_OK);snprintf(url,size,"%s",nsurl_access(u));nsurl_unref(u);
}
static void page_click(int x,int y)
{ click_at(x,CIUKI_BROWSER_TOP+y);drain(); }
struct bw_title { struct browser_window *bw;const char *title; };
static bool bw_title_is(void *context)
{
    const struct bw_title *w=context;
    struct hlcache_handle *c=browser_window_get_content(w->bw);
    return c && content_get_status(c)==CONTENT_STATUS_DONE && !strcmp(browser_window_get_title(w->bw),w->title);
}
static void pump_title(struct browser_window *bw,const char *title)
{
    struct bw_title w={bw,title};
    for(unsigned i=0;i<3000 && !bw_title_is(&w);i++) { ciuki_fetch_pump();schedule_run();drain();nanosleep(&(struct timespec){0,2000000},NULL); }
    if(!bw_title_is(&w)) {
        struct hlcache_handle *c=browser_window_get_content(bw);
        fprintf(stderr,"pump_title %s: title=%s status=%d content=%p\n",title,browser_window_get_title(bw),c?(int)content_get_status(c):-1,(void *)c);
    }
    assert(bw_title_is(&w));
}
static void window_open_checks(void)
{
    assert(tabs.count==1 && window_count()==1);
    char opener[600],c1[600],c2[600],c3[600];
    write_page("child1.html","<!doctype html><title>Child one</title><p>one</p>\n",c1,sizeof(c1));
    write_page("child2.html","<!doctype html><title>Child two</title><p>two</p>\n",c2,sizeof(c2));
    write_page("child3.html","<!doctype html><title>Child three</title><p>three</p>\n",c3,sizeof(c3));
    char html[2200];
    snprintf(html,sizeof(html),"<!doctype html><title>Opener</title><body style=\"margin:0\">"
        "<a href=\"child1.html\" target=\"_blank\" style=\"display:block;width:300px;height:80px\">one</a>"
        "<a href=\"child2.html\" target=\"named\" style=\"display:block;width:300px;height:80px\">two</a>"
        "<a href=\"child3.html\" target=\"_blank\" style=\"display:block;width:300px;height:80px\">three</a></body>\n");
    write_page("opener.html",html,opener,sizeof(opener));
    navigate(opener);
    struct browser_window *first=window_list->bw;pump_title(first,"Opener");
    ciuki_chrome_activation(false);launch_request=0;
    /* target=_blank: a tab of this window, shown, no browser window of its own (the launch request stays empty) */
    page_click(50,40);
    assert(tabs.count==2 && tabs.active==1 && window_count()==2 && !launch_request && !window_token[0]);
    pump_title(tabs.tab[1].handle,"Child one");
    assert(window_list->bw==tabs.tab[1].handle && window_list->window->mapped && !window_of(first)->window->mapped);
    assert(tabs.tab[1].owner[0] && !strcmp(tabs.tab[1].owner,tabs.tab[0].id) && !tabs.tab[1].script);
    assert(!strcmp(du_get(&ui,URL)->text,c1));
    /* closing it returns to the tab it came from (Firefox: browser.tabs.selectOwnerOnClose) */
    tab_close(1);assert(tabs.count==1 && tabs.active==0 && window_list->bw==first && window_count()==1);
    /* an unnamed target opened beside a tab that is not the last: the new tab follows the opener */
    tab_new(NULL);tab_switch(0);assert(tabs.count==2 && tabs.active==0);
    page_click(50,40);
    assert(tabs.count==3 && tabs.active==1 && window_count()==3);        /* beside its opener, before the blank tab */
    pump_title(tabs.tab[1].handle,"Child one");
    tab_close(1);assert(tabs.active==0);tab_close(1);assert(tabs.count==1);
    /* a name that nothing has: a new tab that carries the name; the same link again finds it and shows it */
    page_click(50,120);
    assert(tabs.count==2 && tabs.active==1);
    pump_title(tabs.tab[1].handle,"Child two");
    const char *name=NULL;assert(browser_window_get_name(tabs.tab[1].handle,&name)==NSERROR_OK && name && !strcmp(name,"named"));
    tab_switch(0);assert(tabs.active==0);
    page_click(50,120);
    assert(tabs.count==2 && tabs.active==1 && window_count()==2);
    assert(tab_find_named("named")==1 && tab_find_named("nothing")==-1 && tab_find_named("")==-1);
    tab_close(1);assert(tabs.count==1);
    /* without a click the same link is held for Allow pop-up; Allow opens it as a tab */
    char handle[17]="";
    nsurl *base=browser_window_access_url(first);
    assert(ciuki_chrome_script_open_features(base,"child1.html","","",handle)==0 && blocked_window.url && blocked_window.tab);
    assert(strstr(du_get(&ui,STATUS)->text,"New tab blocked") && !du_get(&ui,POPUP_ALLOW)->hidden && tabs.count==1);
    action(POPUP_ALLOW);
    assert(tabs.count==2 && tabs.active==1 && !blocked_window.url && du_get(&ui,POPUP_ALLOW)->hidden);
    assert(!strcmp(tabs.tab[1].id,handle) && tabs.tab[1].script);
    pump_title(tabs.tab[1].handle,"Child one");
    tab_close(1);
    /* window.open(url, name, features): no features (or none that ask for a pop-up) is a tab, with a WindowProxy */
    ciuki_chrome_activation(true);
    handle[0]=0;
    assert(ciuki_chrome_script_open_features(base,"child2.html","kid","",handle)==2);
    assert(tabs.count==2 && tabs.active==1 && ciuki_window_handle_valid(handle) && !strcmp(tabs.tab[1].id,handle) && !launch_request);
    pump_title(tabs.tab[1].handle,"Child two");
    assert(!ciuki_chrome_window_closed(handle));
    char proxy_name[CIUKI_WINDOW_NAME];assert(ciuki_chrome_window_name(handle,proxy_name) && !strcmp(proxy_name,"kid"));
    /* the same name with no address is that window again, unchanged */
    tab_switch(0);                  /* asked by the opener: from the tab itself, its own name is _self */
    char again[17]="";assert(ciuki_chrome_script_open_features(base,"","kid","",again)==2 && !strcmp(again,handle) && tabs.count==2 && tabs.active==0);
    /* location, focus and close through the proxy: close is allowed because a script opened it */
    assert(ciuki_chrome_window_navigate(handle,base,"child3.html"));
    pump_title(tabs.tab[1].handle,"Child three");
    assert(tabs.active==0);
    assert(ciuki_chrome_window_command(handle,"focus") && tabs.active==1);
    tab_switch(0);
    assert(ciuki_chrome_window_command(handle,"close") && tabs.count==1 && ciuki_chrome_window_closed(handle));
    assert(!ciuki_chrome_window_name(handle,proxy_name) && !ciuki_chrome_window_command(handle,"close"));
    /* a tab a link opened is not closable by script */
    page_click(50,40);assert(tabs.count==2);
    pump_title(tabs.tab[1].handle,"Child one");tab_id_make(&tabs.tab[1]);
    char link_tab[17];snprintf(link_tab,sizeof(link_tab),"%s",tabs.tab[1].id);
    assert(!ciuki_chrome_window_command(link_tab,"close") && tabs.count==2);
    tab_close(1);
    /* a pop-up window needs features that ask for one (HTML "check if a popup window is requested"): not a tab */
    unsigned tabs_before=tabs.count;
    char popup[17]="";launch_request=0;ciuki_chrome_activation(true);
    int r=ciuki_chrome_script_open_features(base,"child1.html","pop","width=300,height=200",popup);
    if(!(r==2 && tabs.count==tabs_before && window_token[0]))fprintf(stderr,"popup r=%d tabs=%u/%u token=%s status=%s launch=%u\n",r,tabs.count,tabs_before,window_token,du_get(&ui,STATUS)->text,launch_request);
    assert(r==2 && tabs.count==tabs_before && window_token[0]);
    assert(ciuki_window_handle_valid(popup));
    if(window_token[0]) { ciuki_navigation_remove(profile_path,window_token);window_token[0]=0; }
    launch_request=0;
    /* features that do not ask for a pop-up: a tab */
    const char *plain[]={"noopener","noreferrer","popup=0,width=300","location=yes,toolbar=yes,menubar=yes,scrollbars=yes,status=yes"};
    for(unsigned i=0;i<sizeof(plain)/sizeof(*plain);i++) {
        ciuki_chrome_activation(true);
        /* noopener and noreferrer open the tab all the same, but the script gets no WindowProxy (null) */
        int expected=i<2?3:2;
        assert(ciuki_chrome_script_open_features(base,"child1.html","",plain[i],handle)==expected && tabs.count==2 && !launch_request);
        tab_close(1);assert(tabs.count==1);
    }
    /* _self, _top and _parent are this window, not a tab */
    assert(ciuki_chrome_script_open_features(base,"","_self","",handle)==1 && tabs.count==1);
    /* a full tab list refuses a new one with a message and opens nothing */
    for(unsigned i=1;i<CIUKI_TABS_MAX;i++)tab_new(NULL);
    assert(ciuki_chrome_script_open_features(base,"child1.html","","",handle)==0 && tabs.count==CIUKI_TABS_MAX && strstr(du_get(&ui,STATUS)->text,"Too many"));
    while(tabs.count>1)tab_close(tabs.count-1);
    assert(window_count()==1 && !blocked_window.url);
    ciuki_chrome_activation(false);
    puts("PASS fx-browser2-ui round 3 windows: _blank and window.open without pop-up features open tabs (owner returns, names reused, blocked until Allow), pop-up features open a window, proxy closed/name/focus/navigate/close");
}
#include "desktop/textarea.h"
static void modkeys_form_text(struct form_control *field,const char *expected)
{
    char value[80];
    assert(textarea_get_text(field->data.text.ta,value,sizeof(value))>0);
    assert(!strcmp(value,expected));
}
static void modkeys_page_key(unsigned code,unsigned ch)
{
    input(CIUKI_INPUT_KEY,code,1,0);input(CIUKI_INPUT_TEXT,ch,0,0);
    input(CIUKI_INPUT_KEY,code,0,0);drain();
}
static void modkeys_page_checks(void)
{
    char page[600];
    write_page("modkeys.html","<!doctype html><title>Modifiers</title><body style=\"margin:0\"><form><input value=original style=\"width:200px;height:24px\"></form>",page,sizeof(page));
    navigate(page);pump_title(window_list->bw,"Modifiers");
    test_clock_offset+=1000000000u;page_click(30,12);
    struct form_control *field=first_control(window_list->bw);assert(field);
    for(unsigned side=0;side<2;side++) {
        unsigned ctrl=side?DU_KEY_RCTRL:DU_KEY_LCTRL;
        input(CIUKI_INPUT_KEY,ctrl,1,0);drain();
        modkeys_page_key(0x1e,'a');modkeys_form_text(field,"original");
        modkeys_page_key(0x2e,'c');modkeys_form_text(field,"original");
        modkeys_page_key(0x2d,'x');modkeys_form_text(field,"");
        modkeys_page_key(0x2f,'v');modkeys_form_text(field,"original");
        modkeys_page_key(0x2c,'z');modkeys_form_text(field,"");
        modkeys_page_key(0x2f,'v');modkeys_form_text(field,"original");
        modkeys_page_key(0x10,'q');modkeys_form_text(field,"original");
        input(CIUKI_INPUT_KEY,ctrl,0,0);drain();
    }
    /* The modifier starts in the address and stays down as focus returns to
     * the page; neither side may forget it just because chrome took keys. */
    click_at(du_get(&ui,URL)->box.x+40,40);drain();
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);drain();
    test_clock_offset+=1000000000u;page_click(30,12);
    modkeys_page_key(0x1e,'a');modkeys_form_text(field,"original");
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);drain();
    text("after");drain();modkeys_form_text(field,"after");
    shortcut(0x26);drain(); /* address field: the same edit commands */
    struct du_widget *url=du_get(&ui,URL);snprintf(url->text,sizeof(url->text),"original");
    url->cursor=url->anchor=8;url->edit_undo.kind=0;
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);drain();
    modkeys_page_key(0x1e,'a');assert(url->anchor==0 && url->cursor==8);
    modkeys_page_key(0x2e,'c');assert(!strcmp(url->text,"original"));
    modkeys_page_key(0x2d,'x');assert(!url->text[0]);
    modkeys_page_key(0x2f,'v');assert(!strcmp(url->text,"original"));
    modkeys_page_key(0x2c,'z');assert(!url->text[0]);
    input(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);drain();
    text("typed");drain();assert(!strcmp(url->text,"typed"));
    shortcut(0x2c);drain();assert(!url->text[0]);
    puts("PASS fx-modkeys NetSurf page: Ctrl+A/C/X/V/Z, unsupported chords, both sides, chrome focus handoff and release");
}
/* The caret of a field and the focus come back with the tab. */
static void tab_focus_checks(void)
{
    char page[600];
    write_page("focus.html","<!doctype html><title>Focus</title><body style=\"margin:0\"><form><input name=f value=abc style=\"display:block;width:200px;height:24px\"><input name=g value=xyz style=\"display:block;margin-top:20px;width:200px;height:24px\"></form><p>text</p></body>\n",page,sizeof(page));
    navigate(page);struct browser_window *first=window_list->bw;pump_title(first,"Focus");
    struct gui_window *first_window=window_list;
    /* a real click on the field: the framebuffer front end hands it to the core, the core puts the form field's caret
     * where the click fell and asks the front end for it (gui_window_place_caret), as on the target. The framebuffer's
     * double-click rule (a second click within 500 ms is a double click, which selects the word and hides the caret) reads
     * the monotonic clock, so the test clock moves on first: this click is a single click, whatever ran before it. */
    int cx,cy,ch;
    test_clock_offset+=1000000000u;
    page_click(30,12);
    assert(first_window->caret_held && fbtk_get_caret(first_window->browser,&cx,&cy,&ch) && !toolbar_keys && ui.focus<0);
    int held_x=first_window->caret_x,held_y=first_window->caret_y,held_h=first_window->caret_h;
    assert(held_x>0 && held_x<=200 && held_y>=0 && held_y<24 && held_h>=10 && held_h<=24);   /* inside the 200x24 field */
    assert(held_x==cx && held_y==cy && held_h==ch);
    /* another tab shows: the first gives up its caret, but remembers where it was */
    tab_new(NULL);
    assert(window_list!=first_window && !fbtk_get_caret(first_window->browser,&cx,&cy,&ch) && first_window->caret_held);
    /* a click reaches the core while the tab is hidden (the same call the front end makes for a mouse press and its release,
     * here on the hidden window: what a script focusing another field leads to): the core puts the caret of the second field
     * (below the first, 44..68 px) and the hidden tab keeps the new place instead of showing it */
    browser_window_mouse_click(first,BROWSER_MOUSE_PRESS_1,30,56);
    browser_window_mouse_click(first,BROWSER_MOUSE_CLICK_1,30,56);
    assert(!fbtk_get_caret(first_window->browser,&cx,&cy,&ch) && first_window->caret_held);
    int second_y=first_window->caret_y,second_x=first_window->caret_x,second_h=first_window->caret_h;
    assert(second_y>=44 && second_y<68 && second_x>0 && second_x<=200 && second_h>=10 && second_h<=24 && second_y>held_y);
    /* back: the caret is at the place the core chose, and the keys go to the page, not to the strip or the address */
    tab_switch(0);
    assert(window_list==first_window && fbtk_get_caret(first_window->browser,&cx,&cy,&ch) && cx==second_x && cy==second_y && ch==second_h);
    assert(!toolbar_keys && ui.focus<0 && fbtk->u.root.input==first_window->browser);
    held_x=second_x;held_y=second_y;held_h=second_h;
    test_surface.count=0;
    text("Z");assert(test_surface.count==1);drain();          /* the character is queued for the page */
    assert(first_window->caret_x>held_x && first_window->caret_y==held_y);   /* the second field took it: the core moved its caret on */
    held_x=first_window->caret_x;
    /* a click on the tab strip hands the keys to the page too (Firefox leaves the strip), the field still has the caret */
    tab_switch(1);
    struct du_widget *strip=du_get(&ui,TABS);
    int width=(strip->box.w-6)/2>CIUKI_CHROME_TAB_MAX_W?CIUKI_CHROME_TAB_MAX_W:(strip->box.w-6)/2;
    click_at(strip->box.x+2+width/2,strip->box.y+8);
    assert(tabs.active==0 && window_list==first_window && fbtk_get_caret(first_window->browser,&cx,&cy,&ch) && !toolbar_keys && ui.focus<0);
    /* the page removed its caret while hidden: it does not come back */
    tab_switch(1);
    gui_window_remove_caret(first_window);assert(!first_window->caret_held);
    tab_switch(0);assert(!fbtk_get_caret(first_window->browser,&cx,&cy,&ch));
    /* the address box keeps the focus a tab had in it */
    shortcut(0x26);drain();assert(toolbar_keys && du_focused(&ui)==URL);
    tab_switch(1);
    assert(!toolbar_keys && du_focused(&ui)!=URL);
    tab_switch(0);
    assert(toolbar_keys && du_focused(&ui)==URL);
    click_at(100,200);drain();assert(!toolbar_keys);
    while(tabs.count>1)tab_close(tabs.count-1);
    puts("PASS fx-browser2-ui round 3 focus: the caret of a field and the keys come back with its tab, the address box keeps its focus, a removed caret stays removed");
}
/* The page's icon: the core fetches <link rel="icon"> (here a data: PNG, 32x32, red left half and blue right half), the front end
 * keeps it reduced to 16x16 with the tab that owns the window, the strip shows it, and an unloaded tab shows it dimmed. */
static void tab_icon_checks(void)
{
    static const char png[]="iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAYAAABzenr0AAAAMElEQVR42u3OoQ0AAAzDsP7/dHdEwYhBYCSnSZfGvQEAAAAAAAAAAAAAAAAAAPgGHFfR+GqIPd1EAAAAAElFTkSuQmCC";
    char html[700],page[600],plain[600];
    snprintf(html,sizeof(html),"<!doctype html><title>Icon</title><link rel=\"icon\" href=\"data:image/png;base64,%s\"><p>icon page</p>\n",png);
    write_page("icon.html",html,page,sizeof(page));
    write_page("plain.html","<!doctype html><title>Plain</title><p>no icon</p>\n",plain,sizeof(plain));
    navigate(page);struct browser_window *bw=window_list->bw;pump_title(bw,"Icon");
    for(unsigned i=0;i<3000 && !tabs.tab[0].has_icon;i++) { ciuki_fetch_pump();schedule_run();drain();nanosleep(&(struct timespec){0,2000000},NULL); }
    assert(tabs.tab[0].has_icon);
    /* 32x32 to 16x16: each icon pixel averages one 2x2 block of one colour, exactly */
    for(unsigned row=0;row<CIUKI_TAB_ICON;row++)
        for(unsigned col=0;col<CIUKI_TAB_ICON;col++)
            assert(tabs.tab[0].icon[row*CIUKI_TAB_ICON+col]==(col<8?0xffff0000u:0xff0000ffu));
    struct du_widget *strip=du_get(&ui,TABS);
    assert(strip->items[0].icon16==tabs.tab[0].icon && !strip->items[0].ghost);
    /* a second tab: its own icon state; the first keeps its icon while it is hidden */
    tab_new(plain);pump_title(tabs.tab[1].handle,"Plain");
    assert(!tabs.tab[1].has_icon && tabs.tab[0].has_icon && !strip->items[1].icon16 && strip->items[0].icon16);
    /* the first tab loses its page to save memory: the strip keeps its icon and dims it with the title */
    tab_unload(0);
    assert(tabs.tab[0].unloaded && tabs.tab[0].has_icon && strip->items[0].ghost && strip->items[0].icon16==tabs.tab[0].icon);
    /* loaded again, the page's icon comes back with the page (its own fetch) */
    tab_switch(0);pump_title(tabs.tab[0].handle,"Icon");
    for(unsigned i=0;i<3000 && !tabs.tab[0].has_icon;i++) { ciuki_fetch_pump();schedule_run();drain();nanosleep(&(struct timespec){0,2000000},NULL); }
    assert(tabs.tab[0].has_icon && !strip->items[0].ghost);
    /* a navigation starts: the core says "no icon" (set_icon(NULL)) until the new page has its own */
    navigate(plain);
    assert(!tabs.tab[0].has_icon && !strip->items[0].icon16);
    pump_title(tabs.tab[0].handle,"Plain");
    assert(!tabs.tab[0].has_icon);
    while(tabs.count>1)tab_close(tabs.count-1);
    puts("PASS fx-browser2-ui round 5 tab icons: the core's favicon is kept per tab at 16x16, shown dimmed while the tab is unloaded, cleared by a navigation");
}
/* ---- the memory of tabs ---- */
static void big_page(const char *name,const char *title,unsigned paragraphs,const char *head,char *url,size_t size)
{
    char path[700];snprintf(path,sizeof(path),"%s",ciuki_profile_path("Bookmarks.html"));
    char *slash=strrchr(path,'/');assert(slash);strcpy(slash+1,name);
    FILE *f=fopen(path,"w");assert(f);
    fprintf(f,"<!doctype html><title>%s</title><body>\n%s",title,head?head:"");
    for(unsigned i=0;i<paragraphs;i++)
        fprintf(f,"<p>%s paragraph %05u with enough words in it to look like text a page would carry on a long afternoon</p>\n",title,i);
    assert(!fclose(f));
    nsurl *u=NULL;assert(netsurf_path_to_nsurl(path,&u)==NSERROR_OK);snprintf(url,size,"%s",nsurl_access(u));nsurl_unref(u);
}
static void tab_memory_checks(void)
{
    char small[600],large[600],third[600];
    tab_unloads=0;      /* the count of unloads for memory starts here (the icon checks unloaded a tab by hand) */
    write_page("small.html","<!doctype html><title>Small</title><p>small</p>\n",small,sizeof(small));
    big_page("large.html","Large",6500,NULL,large,sizeof(large));
    write_page("third.html","<!doctype html><title>Third</title><p>third</p>\n",third,sizeof(third));
    setenv("CIUKI_NETSURF_FREE_BYTES","536870912",1);            /* 512 MiB free: nothing is short */
    navigate(small);struct browser_window *first=window_list->bw;pump_title(first,"Small");
    /* the estimate follows what the core holds: the source of an HTML page, eight times */
    size_t source=0;(void)content_get_source_data(browser_window_get_content(first),&source);
    assert(source>20 && tab_estimate(first)==ciuki_tab_bytes(source,0,0) && tab_estimate(first)==source*8);
    tab_new(large);struct browser_window *second=tabs.tab[1].handle;pump_title(second,"Large");
    size_t large_source=0;(void)content_get_source_data(browser_window_get_content(second),&large_source);
    assert(large_source>500000 && tab_estimate(second)>=CIUKI_TAB_BUDGET_MIN);
    /* scrolled down, then another tab: the scroll offset is saved when the tab is left */
    struct browser_widget_s *wide=fbtk_get_userpw(window_list->browser);
    wide->scrolly=1200;wide->scrollx=0;wide->panx=wide->pany=0;
    tab_new(third);pump_title(tabs.tab[2].handle,"Third");
    assert(tabs.tab[1].scroll_y==1200 && tabs.tab[1].bytes>=CIUKI_TAB_BUDGET_MIN);
    unsigned windows=window_count();assert(windows==3);
    /* memory plentiful (512 MiB free: a budget of 32 MiB for each tab): nothing goes */
    tabs_trim();assert(tab_unloads==0 && !tabs.tab[1].unloaded);
    /* 20 MiB free: the tabs together could hold about 26 MiB, so each has the 4 MiB minimum; the large tab holds more */
    setenv("CIUKI_NETSURF_FREE_BYTES","20971520",1);
    tabs_trim();
    assert(tabs.tab[1].unloaded && !tabs.tab[1].handle && !tabs.tab[0].unloaded && !tabs.tab[2].unloaded && window_count()==2 && tab_unloads==1);
    assert(!strcmp(tabs.tab[1].url,large) && !strcmp(tabs.tab[1].title,"Large") && tabs.tab[1].scroll_y==1200 && !tabs.tab[1].bytes);
    assert(tabs.count==3 && tabs.active==2);                          /* the strip still lists it */
    /* ... with its title dimmed (the toolkit's ghost flag on the strip's item), the others as they were */
    {
        struct du_widget *strip=du_get(&ui,TABS);
        assert(strip->count==3 && strip->items[1].ghost && !strip->items[0].ghost && !strip->items[2].ghost && !strcmp(strip->items[1].text[0],"Large"));
    }
    tabs_trim();assert(tab_unloads==1);                                /* nothing else is over its budget */
    /* showing it loads the page again in a window of its own, and scrolls back (memory is plentiful again: the
     * document ledger admits the large page against the memory free when it starts) */
    setenv("CIUKI_NETSURF_FREE_BYTES","536870912",1);
    tab_switch(1);
    assert(!tabs.tab[1].unloaded && tabs.tab[1].handle && window_count()==3 && window_list->bw==tabs.tab[1].handle);
    assert(tabs.tab[1].loading && strstr(du_get(&ui,STATUS)->text,"Loading the tab again"));
    assert(!du_get(&ui,TABS)->items[1].ghost);                         /* loaded again: the title is plain */
    pump_title(tabs.tab[1].handle,"Large");
    for(unsigned i=0;i<200 && tabs.tab[1].restore_scroll;i++) { ciuki_fetch_pump();schedule_run();drain();tab_restore_scroll(); }
    assert(!tabs.tab[1].restore_scroll);
    struct browser_widget_s *again=fbtk_get_userpw(window_list->browser);
    assert(again->scrolly+again->pany==1200);
    /* a tab shown is never unloaded, however big */
    tabs_trim();assert(!tabs.tab[1].unloaded && tab_unloads==1);
    /* a tab that is loading is not unloaded either */
    tab_switch(2);tabs.tab[1].loading=1;tabs_trim();assert(!tabs.tab[1].unloaded);tabs.tab[1].loading=0;
    /* memory short (under CIUKI_TAB_LOW_FREE free): the background tab shown longest ago goes, one at a time */
    tab_close(1);assert(tabs.count==2);
    tab_switch(0);
    tab_new(small);pump_title(tabs.tab[tabs.active].handle,"Small");
    tab_new(third);pump_title(tabs.tab[tabs.active].handle,"Third");
    unsigned unloads=tab_unloads;
    assert(tabs.count==4);
    setenv("CIUKI_NETSURF_FREE_BYTES","8388608",1);
    low_unload_ms=0;
    unsigned oldest=0;for(unsigned i=1;i<tabs.count;i++)if(i!=tabs.active && tabs.tab[i].shown_at<tabs.tab[oldest].shown_at)oldest=i;
    if(oldest==tabs.active)oldest=1;
    tabs_trim();
    assert(tab_unloads==unloads+1 && tabs.tab[oldest].unloaded);
    /* the freed memory need not come back at once: no second unload for a few seconds, then the next oldest */
    tabs_trim();assert(tab_unloads==unloads+1);
    test_clock_offset+=(uint64_t)(CIUKI_TAB_LOW_WAIT_MS+1000u)*1000000u;
    tabs_trim();assert(tab_unloads==unloads+2);
    /* one tab (the shown one) always stays loaded */
    test_clock_offset+=(uint64_t)(CIUKI_TAB_LOW_WAIT_MS+1000u)*1000000u;
    tabs_trim();test_clock_offset+=(uint64_t)(CIUKI_TAB_LOW_WAIT_MS+1000u)*1000000u;tabs_trim();
    assert(!tabs.tab[tabs.active].unloaded && tabs.tab[tabs.active].handle);
    /* an unloaded tab keeps its window name and is found by it: the link navigates it, which loads it again */
    setenv("CIUKI_NETSURF_FREE_BYTES","536870912",1);
    unsigned named_at=0;for(unsigned i=0;i<tabs.count;i++)if(tabs.tab[i].unloaded) { named_at=i;break; }
    assert(tabs.tab[named_at].unloaded);
    snprintf(tabs.tab[named_at].name,sizeof(tabs.tab[named_at].name),"%s","sleeper");
    assert(tab_find_named("sleeper")==(int)named_at);
    /* a proxy navigating it only changes the address it will load */
    tab_id_make(&tabs.tab[named_at]);
    assert(ciuki_chrome_window_navigate(tabs.tab[named_at].id,browser_window_access_url(window_list->bw),third) && !strcmp(tabs.tab[named_at].url,third) && tabs.tab[named_at].unloaded);
    assert(!ciuki_chrome_window_closed(tabs.tab[named_at].id));
    /* a tab that cannot get a window (no memory) stays unloaded and the tab whose window is shown stays active:
     * the strip, the address and the keys agree with the screen */
    {
        unsigned shown=tabs.active;assert(!tabs.tab[shown].unloaded && tabs.tab[named_at].unloaded && shown!=named_at);
        struct browser_window *shown_bw=window_list->bw;
        fail_allocation=allocation_count+1;
        tab_switch(named_at);
        fail_allocation=0;
        assert(tabs.active==shown && tabs.tab[named_at].unloaded && !tabs.tab[named_at].handle && window_list->bw==shown_bw);
        assert(strstr(du_get(&ui,STATUS)->text,"Unable to open") || strstr(du_get(&ui,STATUS)->text,"Insufficient memory"));
        /* and once memory is there it loads */
        tab_switch(named_at);
        assert(tabs.active==named_at && !tabs.tab[named_at].unloaded && tabs.tab[named_at].handle && window_list->bw==tabs.tab[named_at].handle);
        pump_title(tabs.tab[named_at].handle,"Third");
    }
    /* a link in a page that is over its budget opens a tab: the opener is not unloaded while the core is still in its
     * navigation (that would destroy the window that is running the callback); the scheduler's pass does it afterwards */
    {
        while(tabs.count>1)tab_close(tabs.count-1);
        char linked[600],head[700];
        snprintf(head,sizeof(head),"<a href=\"%s\" target=\"_blank\" style=\"display:block;width:300px;height:60px\">go</a>\n",third);
        big_page("linked.html","Linked",6500,head,linked,sizeof(linked));
        setenv("CIUKI_NETSURF_FREE_BYTES","536870912",1);
        navigate(linked);struct browser_window *opener=window_list->bw;pump_title(opener,"Linked");
        setenv("CIUKI_NETSURF_FREE_BYTES","20971520",1);
        unsigned before=tab_unloads;
        ciuki_chrome_activation(false);
        page_click(40,28);
        assert(tabs.count==2 && tabs.active==1 && tab_unloads==before && !tabs.tab[0].unloaded && tabs.tab[0].handle==opener);
        assert(tabs.tab[0].bytes>=CIUKI_TAB_BUDGET_MIN);
        pump_title(tabs.tab[1].handle,"Third");
        tabs_trim();
        assert(tabs.tab[0].unloaded && !tabs.tab[0].handle && tab_unloads==before+1 && !tabs.tab[1].unloaded);
        tab_close(0);assert(tabs.count==1 && !tabs.tab[0].unloaded);
    }
    unsetenv("CIUKI_NETSURF_FREE_BYTES");
    while(tabs.count>1)tab_close(tabs.count-1);
    assert(window_count()==1 && tabs.tab[0].handle==window_list->bw);
    puts("PASS fx-browser2-ui round 3 memory: a background tab over its budget or the oldest when memory is short is unloaded (one at a time), shown again it loads and scrolls back, the tab shown stays");
}
static void log_checks(void)
{
    input_records=0;   /* the earlier tests used some of this window's 512 records; the log counts from a fresh window */
    unsigned before=input_records,lines=0,last=0;
    int saved=dup(2);FILE *log=tmpfile();assert(saved>=0 && log);
    fflush(stderr);assert(dup2(fileno(log),2)==2);
    for(unsigned i=0;i<600;i++)input(CIUKI_INPUT_KEY,0,0,0);
    fflush(stderr);assert(dup2(saved,2)==2);close(saved);
    assert(input_records==512);
    rewind(log);char line[512];
    while(fgets(line,sizeof(line),log)) {
        assert(strstr(line,"[netsurf] input target=") && strstr(line,"widget="));
        if(strstr(line,"last=1"))last++;
        lines++;
    }
    fclose(log);assert(lines==512-before && last==1);
    puts("PASS f6-23 input log: one record per edge up to 512, final marker, then silence");
}
bool __real_nsfb_event(nsfb_t *,nsfb_event_t *,int);
bool __wrap_nsfb_event(nsfb_t *fb,nsfb_event_t *event,int timeout);
static void drain(void)
{
    nsfb_event_t e;
    while(test_surface.count)fbtk_event(fbtk,&e,0);
}
static int files(void *ctx,const char *path,struct du_file_entry *out,unsigned cap,unsigned *count)
{ (void)ctx;(void)path;(void)cap;*count=1;snprintf(out[0].name,sizeof(out[0].name),"caff\xc3\xa8.html");out[0].directory=0;return 0; }
static void exercise(void)
{
    amendment_layout_checks(hlcache_handle_get_content(browser_window_get_content(window_list->bw)));
    int *budget=talloc_zero(NULL,int);assert(budget);
    /* fx-14: the box ledger's count from the memory budget, not 8192. */
    *budget=(int)ciuki_doc_box_limit();unsigned before_alloc=allocation_count;
    fail_allocation=allocation_count+1;
    assert(!box_create(NULL,NULL,false,NULL,NULL,NULL,NULL,budget));
    assert(allocation_count==before_alloc);fail_allocation=0;
    *budget=0;fail_allocation=allocation_count+1;
    assert(!box_create(NULL,NULL,false,NULL,NULL,NULL,NULL,budget));
    fail_allocation=0;assert(!*budget);talloc_free(budget);
    /* Fail every bitmap allocation (object/routines/plotters/pixels) and
     * verify reservation rollback in the actual framebuffer bitmap table. */
    allocation_count=0;
    void *bitmap=framebuffer_bitmap_table->create(32,32,BITMAP_OPAQUE);assert(bitmap);
    unsigned bitmap_allocs=allocation_count;framebuffer_bitmap_table->destroy(bitmap);
    size_t baseline=ciuki_image_used();
    for(unsigned i=1;i<=bitmap_allocs;i++) {
        allocation_count=0;fail_allocation=i;
        bitmap=framebuffer_bitmap_table->create(32,32,BITMAP_OPAQUE);
        fail_allocation=0;
        if(bitmap)framebuffer_bitmap_table->destroy(bitmap);
        assert(ciuki_image_used()==baseline);
    }
    struct ciuki_browser_surface *s=&test_surface;
    s->window=s->generation=1;s->ready=true;
    s->current.info.width=640;s->current.info.height=480;s->current.info.stride=2560;
    s->current.back=calloc(640*480,4);s->current.map=calloc(640*480,4);
    assert(s->current.back && s->current.map);
    s->connection.transport.send=send_fixture;
    ciuki_browser_active=s;ciuki_chrome_init(s);
    if(getenv("CIUKI_MODKEYS_ONLY")) { modkeys_page_checks();goto done; }
    /* QEMU 2026-10-25 (typed http address: NO_FETCH_HANDLER): with a page
     * shown, the production fetcher table still serves http and https, and
     * the patch 0013 description names the matching slot as accepting. */
    for(unsigned i=0;i<2;i++) {
        nsurl *u=NULL;assert(nsurl_create(i?"https://example.com/":"http://example.com/",&u)==NSERROR_OK);
        char table[320];assert(fetch_can_fetch(u) && fetch_ciuki_describe(u,table,sizeof(table))>0);
        assert(strstr(table,"=ok") && !strstr(table,"=refused"));
        nsurl_unref(u);
    }
    chrome_checks();
    scrollbar_checks();
    /* Wheel reaches actual page scrolling, in both directions and detents. */
    input(CIUKI_INPUT_MOTION,0,100,200);drain();
    struct browser_widget_s *bw=fbtk_get_userpw(window_list->browser);
    bw->panx=bw->pany=bw->scrollx=bw->scrolly=0;
    /* fx-browser2-ui: the wheel scrolls by easing; a detent is three 100 px steps, the first one moves at
     * once and the others add to the target. fx-nsresponsive round 2: eased by time (smooth.h). */
    input(CIUKI_INPUT_WHEEL,0,-3,0);drain();
    assert(bw->pany==ciuki_smooth_offset(100,0) && bw->smooth_active && bw->smooth_target==300);
    for(unsigned i=0;i<60 && bw->smooth_active;i++) { nanosleep(&(struct timespec){0,17000000},NULL);schedule_run(); }
    assert(!bw->smooth_active && bw->scrolly+bw->pany==300);
    /* a second detent in the opposite direction while at rest returns by easing too */
    bw->pany=0;bw->scrolly=400;
    input(CIUKI_INPUT_WHEEL,0,2,0);drain();
    assert(bw->pany==ciuki_smooth_offset(-100,0) && bw->smooth_target==200);
    for(unsigned i=0;i<60 && bw->smooth_active;i++) { nanosleep(&(struct timespec){0,17000000},NULL);schedule_run(); }
    assert(!bw->smooth_active && bw->scrolly+bw->pany==200);
    bw->pany=0;bw->scrolly=0;bw->smooth_active=false;
    input(CIUKI_INPUT_MOTION,0,100,10);drain();
    input(CIUKI_INPUT_WHEEL,0,-2,0);assert(!s->count && !bw->pany);
    /* Lose focus after press, and capture during a drag: neither clicks. */
    for(unsigned drag=0;drag<2;drag++) {
        input(CIUKI_INPUT_MOTION,0,20,60);drain();
        input(CIUKI_INPUT_BUTTON,1,1,0);drain();assert(gui_drag.state==GUI_DRAG_PRESSED);
        if(drag) {
            input(CIUKI_INPUT_MOTION,0,60,80);drain();
            assert(gui_drag.state==GUI_DRAG_DRAG && gui_drag.grabbed_pointer);
            assert(fbtk->u.root.grabbed);
        }
        struct desk_packet loss={.window_id=1,.generation=1,
            .opcode=drag?DESK_V3_POINTER_STATE:DESK_V3_ACTIVATE,.focused=0};
        ciuki_browser_packet(s,&loss);drain();
        assert(!s->buttons && gui_drag.state==GUI_DRAG_NONE && !gui_drag.grabbed_pointer && !fbtk->u.root.grabbed);
        input(CIUKI_INPUT_BUTTON,1,0,0);drain();assert(!clicks);
    }
    assert(!du_file_dialog(&ui,OPEN,0,"Open","/Documents","",files,NULL));
    /* Dialog keeps wheel ownership. */
    input(CIUKI_INPUT_WHEEL,0,-2,0);assert(!s->count);
    struct du_widget *name=&ui.dialog.items[ui.dialog.focus];assert(name->kind==DU_EDIT);
    /* Italian punctuation and accented filename are supplied by desktop TEXT.
     * US scancode punctuation and AltGr's US value must never be inserted. */
    input(CIUKI_INPUT_KEY,0x27,1,0);input(CIUKI_INPUT_TEXT,0x00e8,0,0);
    input(CIUKI_INPUT_KEY,0x138,1,0);input(CIUKI_INPUT_KEY,0x1d,1,0);
    input(CIUKI_INPUT_KEY,0x27,1,0);input(CIUKI_INPUT_TEXT,'@',0,0);
    input(CIUKI_INPUT_KEY,0x1d,0,0);input(CIUKI_INPUT_KEY,0x138,0,0);
    assert(!strcmp(name->text,"\xc3\xa8@"));
    input(CIUKI_INPUT_KEY,DU_KEY_LEFT,1,0);input(CIUKI_INPUT_KEY,DU_KEY_BACKSPACE,1,0);
    assert(!strcmp(name->text,"@"));
    input(CIUKI_INPUT_KEY,0x1d,1,0);input(CIUKI_INPUT_KEY,0x1e,1,0); /* Ctrl+A */
    input(CIUKI_INPUT_KEY,0x1d,0,0);input(CIUKI_INPUT_TEXT,0x00e0,0,0);
    assert(!strcmp(name->text,"\xc3\xa0"));
    input(CIUKI_INPUT_KEY,0x1d,1,0);input(CIUKI_INPUT_KEY,0x1e,1,0);
    input(CIUKI_INPUT_KEY,0x1d,0,0);
    const unsigned filename[]={'c','a','f','f',0xe8,'.','h','t','m','l'};
    for(unsigned i=0;i<sizeof(filename)/sizeof(*filename);i++)input(CIUKI_INPUT_TEXT,filename[i],0,0);
    assert(!strcmp(name->text,"caff\xc3\xa8.html"));
    ciuki_chrome_status("Loading local page");ciuki_chrome_render();
    assert(!ciuki_browser_present(s));unsigned before=damages;assert(before);
    for(unsigned i=0;i<5;i++) { ciuki_chrome_render();assert(!ciuki_browser_present(s)); }
    assert(damages==before && !status_dirty);
    du_dialog_close(&ui);
    /* History errors are visible to the user and do not mutate records. */
    assert(ciuki_profile_path("History.html"));
    /* A URL over the profile cap exercises completion error handling. */
    ciuki_chrome_complete(window_list); /* duplicate suppression */
    char address[4200];snprintf(address,sizeof(address),"data:text/plain,");
    memset(address+16,'x',sizeof(address)-17);address[sizeof(address)-1]=0;
    assert(nsurl_create(address,&fault_url)==NSERROR_OK);
    ciuki_chrome_complete(window_list);
    assert(strstr(du_get(&ui,STATUS)->text,"Unable to record"));
    nsurl_unref(fault_url);fault_url=NULL;
    /* the tabs end with one window, which the bar navigation below then uses */
    tab_checks();
    library_checks();
    history_checks();
    download_list_checks();
    window_open_checks();
    tab_focus_checks();
    tab_icon_checks();
    tab_memory_checks();
    library_move_checks();
    download_delete_checks();
    /* End-to-end core navigation from the bar, completed by the event loop. */
    shortcut(0x26);text("data:text/html,<title>Bar navigation</title><p>Ciuki</p>");press_key(DU_KEY_ENTER);
    log_checks();
done:
    free(s->current.back);free(s->current.map);s->current.back=s->current.map=NULL;
    active=false;surface=NULL;ciuki_browser_active=NULL;
    puts(getenv("CIUKI_MODKEYS_ONLY") ? "NetSurf frontend: focused modifier editing passed" :
         "NetSurf frontend: real chrome wheel/modal Unicode, idle DAMAGE, press/drag cancellation passed");fflush(stdout);
}
bool __wrap_nsfb_event(nsfb_t *fb,nsfb_event_t *event,int timeout)
{
    if(running)return ciuki_browser_event(&test_surface,event);
    if(!finished && window_list && browser_window_get_content(window_list->bw) &&
       content_get_status(browser_window_get_content(window_list->bw))==CONTENT_STATUS_DONE) {
        running=true;exercise();running=false;finished=true;
    }
    if(finished && getenv("CIUKI_MODKEYS_ONLY")) {
        event->type=NSFB_EVENT_CONTROL;event->value.controlcode=NSFB_CONTROL_QUIT;return true;
    }
    if(finished && window_list && browser_window_get_content(window_list->bw) &&
       content_get_status(browser_window_get_content(window_list->bw))==CONTENT_STATUS_DONE &&
       !strcmp(browser_window_get_title(window_list->bw),"Bar navigation")) {
        navigation_done=true;
        puts("PASS f6-23 navigation: address Enter loaded and laid out the page through the real core");
        fflush(stdout);
        event->type=NSFB_EVENT_CONTROL;event->value.controlcode=NSFB_CONTROL_QUIT;return true;
    }
    return __real_nsfb_event(fb,event,timeout);
}
int main(int argc,char **argv)
{ int result=netsurf_entry(argc,argv);assert(finished && (getenv("CIUKI_MODKEYS_ONLY") || navigation_done));return result; }
