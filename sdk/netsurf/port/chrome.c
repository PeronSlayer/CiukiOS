/* SPDX-License-Identifier: GPL-2.0-only
 * Single UI owner: deskui chrome/dialogs; fbtk owns the content viewport. */
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
/* The NetSurf build copies this port into its own tree (repository root on
 * the include path); the CiukiOS apps include it in place. */
#if __has_include("src/shared/native_locations.h")
#include "src/shared/native_locations.h"
#else
#include "../../../src/shared/native_locations.h"
#endif
#include "src/shared/caret_clock.h"
#if __has_include(<ciuki/sizefmt.h>)   /* fx-winunits2: Windows StrFormatByteSize */
#include <ciuki/sizefmt.h>
#elif __has_include("sdk/sysroot-overlay/include/ciuki/sizefmt.h")
#include "sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#else
#include "../../sysroot-overlay/include/ciuki/sizefmt.h"
#endif
#include <limits.h>
#include <unistd.h>
#include <libnsfb.h>
#include <libnsfb_event.h>
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "utils/nsoption.h"
#include "utils/file.h"
#include "netsurf/browser_window.h"
#include "netsurf/plot_style.h"
#include "netsurf/browser.h"
#include "netsurf/download.h"
#include "desktop/download.h"
#include "download_store.h"
#include "recycle.h"
#include "apps/control/internet_storage.h"
#include "apps/control/profile_lock.h"
#include "netsurf/content.h"
#include "content/hlcache.h"
#include "content/content.h"
#include "desktop/browser_history.h"
#include "desktop/hotlist.h"
#include "bookmark_records.h"
#include "netsurf/bitmap.h"
#include "desktop/gui_internal.h"
#include "desktop/browser_private.h"
#include "utils/corestrings.h"
#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"
#include "framebuffer/framebuffer.h"
#include "framebuffer/schedule.h"
#include "apps/libdeskui/deskui.h"
#include "apps/libdeskui/internal.h"
#include "apps/desktop/input_text.h"
#include "apps/libdeskui/keymap.h"
#include "apps/libprint/dialog.h"
#include "apps/libprint/areatest_root.h"
#include "printing.h"
#include "apps/desktop/browser_launch.h"
#include "apps/desktop/download_policy.h"
#ifdef CIUKI_HOST
extern uint32_t ciuki_browser_registry_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *) __attribute__((weak));
#define DOWNLOAD_REGISTRY ciuki_browser_registry_exchange
#else
extern uint32_t files_registry_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *);
#define DOWNLOAD_REGISTRY files_registry_exchange
#endif
static int download_confirm_on_worker(const char *path)
{ return desk_download_confirm(path,DOWNLOAD_REGISTRY); }
#include "apps/desktop/profile.h"
#include "apps/desktop/wallpaper.h"
#include "apps/desktop/settings.h"
#include "surface.h"
void ciuki_font_prefetch(void); /* font.c (fx-15) */
#include "profile.h"
#include "profile_argument.h"
#include "js_memory.h"
#include "docmem_query.h"
#include "content/handlers/html/html.h"
#include "chrome.h"
#include "budget.h"
#include "js_bytecode.h"
#include "responsive.h"
/* <ciuki/font.h> (browser area round 2); weak: the chrome unit tests link
 * no libfont. */
extern void (*ciuki_font_progress)(void) __attribute__((weak));
#include "logline.h"
#include "pointer.h"
#include "navigation.h"
#include "window_names.h"
#include "l10n.h"

#include "chrome_ui.h"
#include <time.h>
#include "netsurf/url_db.h"
static struct du_ui ui;
/* Browser area round 3: chrome code on the stack (its render, toolkit event
 * callback and scheduled ticks). A yield turn reached from inside it
 * (responsive.h) hands nothing to the chrome and paints nothing. */
static unsigned chrome_depth;
bool ciuki_chrome_reentered(void) { return chrome_depth!=0; }
static struct ciuki_tabs tabs;   /* fx-browser2-ui */
static struct cp_ui printing;
static struct ciuki_browser_surface *surface;
static bool active, loading, hotlist_ready, profile_ready, toolbar_keys;
static bool status_dirty;
static bool profile_requested;
static struct cp_internet_options browser_internet;
static char saved_download[128];
/* The page owns geometry/redraw; the common clock owns phase and wakeup. */
static void (*content_caret_redraw)(void *);
static void *content_caret_ctx;
static int content_caret_on=1;
static uint64_t content_caret_next;
static uint64_t caret_now(void)
{
    struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return ui.now;
    return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
static bool content_caret_active(void)
{ return active && ui.focused_window && ui.focus<0 && !ui.dialog.kind && !ui.popup && content_caret_redraw; }
static void content_caret_restart(void)
{
    content_caret_next=0;
    if(!content_caret_on && content_caret_redraw)content_caret_redraw(content_caret_ctx);
    content_caret_on=1;
}
void ciuki_chrome_caret_set(void (*redraw)(void *),void *ctx)
{ content_caret_redraw=redraw;content_caret_ctx=ctx;content_caret_restart(); }
void ciuki_chrome_caret_clear(void *ctx)
{ if(ctx==content_caret_ctx) {content_caret_redraw=NULL;content_caret_ctx=NULL;content_caret_next=0;} }
bool ciuki_chrome_caret_visible(void)
{ return content_caret_active() && content_caret_on; }
void ciuki_chrome_caret_packet(const struct desk_packet *p)
{
    if(!active)return;
    if(p->opcode==DESK_INPUT_STATE) {
        ui.input_layout=p->input_settings[0];ui.input_blink_ms=p->input_settings[3];
        ui.input_wheel_lines=p->input_settings[6];ui.input_double_ms=p->input_settings[9];
        du_caret_restart(&ui);content_caret_restart();
    } else if(p->opcode==DESK_V3_ACTIVATE) {
        du_window_focus(&ui,p->focused!=0);content_caret_restart();
        if(content_caret_redraw)content_caret_redraw(content_caret_ctx);
    }
}
int ciuki_chrome_caret_timeout(int timeout)
{
    if(!active)return timeout;
    uint64_t now=caret_now(),next=du_next_deadline(&ui);
    if(content_caret_active() && ui.input_blink_ms) {
        uint64_t due=content_caret_next ? content_caret_next : du_caret_after(now,ui.input_blink_ms);
        if(due<next)next=due;
    }
    if(next==UINT64_MAX)return timeout;
    uint64_t ms=next>now ? (next-now)/1000000+((next-now)%1000000!=0) : 0;
    int wait=ms>INT_MAX ? INT_MAX : (int)ms;
    return timeout<0 || wait<timeout ? wait : timeout;
}
static uint32_t launch_request;
static unsigned input_records;
static unsigned bookmarks;
static struct ciuki_navigation blocked_window;
static bool user_activation,proxy_prompt_pending;
static char window_token[32],proxy_user[96];
static unsigned proxy_prompt;
#ifdef CIUKI_HOST
static const char *print_sink;
#endif
static const char *profile_path="/Documents/NetSurf";
#include "autodial_chrome.inc"
struct gui_download_window {
    struct download_context *context;
    struct ciuki_download_store store;
    struct ciuki_download_task *task;
    bool failed,save_task,cancelling;
    size_t progress;
    size_t reported_bytes[2];
    uint64_t reported_ms[2];
    uint64_t total;
    char destination[560];
};
static struct gui_download_window *downloads[4], *saving_download,*progress_download;
static void downloads_poll(void);
static void downloads_finish(void);
static void download_tick(void *);
static void download_release(struct gui_download_window *);
static void layout(void);
static void focus_address(void);
static void chrome_cursor(void);
void ciuki_chrome_proxy_prompt(const char *host,unsigned port)
{
    if(!proxy_prompt && !strcmp(host,browser_internet.proxy) && port==browser_internet.port)proxy_prompt_pending=true;
}
static void proxy_dialog(void)
{
    if(!active || ui.dialog.kind || !proxy_prompt_pending)return;
    proxy_prompt_pending=false;
    du_input_box(&ui,PROXY_USER,_("Proxy authentication"),_("Proxy user name:"),browser_internet.proxy_user);
    proxy_prompt=PROXY_USER;
}
static void chrome_ui_render(void)
{
    /* Password presentation stays private to this dialog; the toolkit still
     * edits the actual bytes. ASCII credentials have equal-length masks. */
    char secret[DU_TEXT_MAX];struct du_widget *edit=NULL;
    if(ui.dialog.kind==DU_DLG_INPUT && ui.dialog.id==PROXY_PASSWORD && ui.dialog.count>2) {
        edit=&ui.dialog.items[2];strcpy(secret,edit->text);memset(edit->text,'*',strlen(secret));
    }
    du_render(&ui);
    if(edit) { strcpy(edit->text,secret);memset(secret,0,sizeof(secret)); }
}
static unsigned content_cursor=DESK_CURSOR_ARROW;
static struct form_control *file_gadget;
static struct gui_window *file_window;
static struct hlcache_handle *wallpaper_picture;
static struct nsurl *context_link;   /* fx-nsresponsive: the link under the context menu */
static uint32_t *wallpaper_underlay;
static struct du_rect wallpaper_box;
static void wallpaper_restore(void)
{
    if(!wallpaper_underlay)return;
    for(int y=0;y<wallpaper_box.h;y++)
        memcpy(ui.canvas.pixels+(wallpaper_box.y+y)*ui.canvas.width+wallpaper_box.x,
            wallpaper_underlay+y*wallpaper_box.w,(size_t)wallpaper_box.w*4);
    ciuki_browser_damage(surface,(nsfb_bbox_t){wallpaper_box.x,wallpaper_box.y,
        wallpaper_box.x+wallpaper_box.w,wallpaper_box.y+wallpaper_box.h});
}
static void wallpaper_menu_end(void)
{
    wallpaper_restore();free(wallpaper_underlay);wallpaper_underlay=NULL;
}
static void wallpaper_release(void)
{
    if(wallpaper_picture)hlcache_handle_release(wallpaper_picture);
    wallpaper_picture=NULL;
    if(context_link)nsurl_unref(context_link);
    context_link=NULL;
}
const char *ciuki_resource_path="/system/netsurf";
const char *ciuki_capture_path;
int ciuki_capture_scroll;
int ciuki_capture_wait_ms;   /* --ciuki-capture-wait=MS: let timers run this long before the capture */   /* fx-browser2-visual: --ciuki-capture-scroll=N, host tests */
/* f6-22: NETSURF.LOG keeps one line per browser exit. Host runs write it only
 * when --ciuki-log= names a file. sec-sysvc: on CiukiOS it is the user's own
 * log (<profile>\Local Settings\Application Data\CiukiOS\Logs), appended
 * through the SYSTEM log service (ciuki/recovery.h); C:\SYSTEM\LOGS is
 * SYSTEM's. The path remains for --ciuki-log= and an older kernel (ENOSYS). */
#ifdef CIUKI_HOST
const char *ciuki_netsurf_log_path;
#else
#include <ciuki/recovery.h>
const char *ciuki_netsurf_log_path="/system/logs/NETSURF.LOG";
static bool netsurf_log_named;
#endif
#define CIUKI_NETSURF_LOG_MAX (64u*1024u)
#ifndef CIUKI_HOST
/* sec-user-05 (user-security-contract.md 8.2, A1-10): in a profile session
 * the browser's choices, bookmarks and history live in the user's
 * Application Data and its exit/fetch log in Local Settings\Application
 * Data, both below the committed profile root the kernel launch generated
 * (USERPROFILE). A profile-less bootstrap desktop keeps the former shared
 * locations. Missing folders are created inside the profile.
 * sec-sysvc2: the log is in the one per-user log folder, Local Settings\
 * Application Data\CiukiOS\Logs (the log service's USER scope, also used
 * for crash reports); the path below is only the fallback without the
 * service, its folder made when that fallback first writes. */
static char user_profile_path[160],user_log_path[200],user_log_dir[180];
static bool ensure_tree(char *path)
{
    for(char *p=path+1;;p++){
        if(*p && *p!='/')continue;
        char c=*p;*p=0;struct stat st;
        bool ok=!stat(path,&st)?S_ISDIR(st.st_mode):errno==ENOENT && (!mkdir(path,0700) || errno==EEXIST);
        *p=c;if(!ok)return false;if(!c)return true;
    }
}
static void select_user_paths(void)
{
    const char *root=getenv("USERPROFILE");
    /* img53L: either layout's committed root; a native profile keeps the
     * same folders under its contract names (16 Roaming, 19 user logs). */
    bool native=root && nl_location_native_path(root);
    if(!root || (!native && (strncmp(root,"/Windows/Profiles/",18) || !root[18])) || strlen(root)>=96 || strstr(root,"/.."))return;
    snprintf(user_profile_path,sizeof(user_profile_path),"%s%s/NetSurf",root,nl_name_profile_suffix(16,native));
    snprintf(user_log_dir,sizeof(user_log_dir),"%s%s",root,nl_name_profile_suffix(19,native));
    snprintf(user_log_path,sizeof(user_log_path),"%s/NETSURF.LOG",user_log_dir);
    ciuki_netsurf_log_path=user_log_path;
    if(!profile_requested) {
        profile_path=user_profile_path;
        (void)ensure_tree(user_profile_path);
    }
}
#endif
const char *ciuki_chrome_choices(void)
{
    static char path[560];snprintf(path,sizeof(path),"%s/Choices",profile_path);
    struct stat st;
    if(!stat(path,&st) && (st.st_size<0 || st.st_size>65536))return "/system/netsurf/Choices";
    return path;
}
extern fbtk_widget_t *fbtk;
#ifdef CIUKI_HOST
struct ciuki_browser_surface *ciuki_browser_active;
int ciuki_browser_channel=-1;
#endif
static struct browser_window *browser(void) { return window_list?window_list->bw:NULL; }
static nserror count_bookmark(void *context,nsurl *url,const char *title)
{ (void)context;(void)url;(void)title;bookmarks++;return bookmarks>500?NSERROR_BAD_SIZE:NSERROR_OK; }
size_t fetch_ciuki_describe(const nsurl *,char *,size_t);
/* fx-bc-nw5: Advanced > Search from the Address bar. As IE 5, words that
 * are not an address ("go"/"find"/"?" prefixes, or text with spaces and no
 * scheme or dot) are sent to the default search page of Internet Options
 * with a q= query, the parameter of the search services it offers. */
static bool search_terms(const char *text,const char **terms)
{
    static const char *const prefixes[]={"? ","go ","find "};
    for(unsigned i=0;i<3;i++)if(!strncasecmp(text,prefixes[i],strlen(prefixes[i]))) { *terms=text+strlen(prefixes[i]);return **terms!=0; }
    /* Anything that starts with a URL scheme ("data:", "about:", "http://"...)
     * is an address, spaces or not. */
    const char *p=text;
    if((*p>='a' && *p<='z') || (*p>='A' && *p<='Z')) {
        while((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9') || *p=='+' || *p=='-' || *p=='.')p++;
        if(*p==':')return false;
    }
    const char *space=strchr(text,' ');
    if(space && (!strchr(text,'.') || strchr(text,'.')>space)) { *terms=text;return true; }
    return false;
}
static nsurl *search_url(const char *terms)
{
    const char *base=browser_internet.search;char *query=malloc(strlen(base)+3*strlen(terms)+4);if(!query)return NULL;
    size_t at=(size_t)sprintf(query,"%s%cq=",base,strchr(base,'?')?'&':'?');
    for(const unsigned char *p=(const void *)terms;*p;p++) {
        if((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||strchr("-_.~",*p))query[at++]=(char)*p;
        else if(*p==' ')query[at++]='+';
        else at+=(size_t)sprintf(query+at,"%%%02X",*p);
    }
    query[at]=0;nsurl *url=NULL;
    if(nsurl_create(query,&url)!=NSERROR_OK)url=NULL;
    free(query);return url;
}
static void navigate(const char *text)
{
    if(automatic_choice==-1)automatic_choice=0;
    nsurl *url=NULL;const char *terms=NULL;
    nserror err=browser_internet.address_search && !browser_internet.policy_error && search_terms(text,&terms)?
        ((url=search_url(terms))?NSERROR_OK:NSERROR_BAD_URL):nsurl_create(text,&url);
    if(!err && browser())err=browser_window_navigate(browser(),url,NULL,BW_NAVIGATE_HISTORY,NULL,NULL,NULL);
    if(err) {
        /* No address text (privacy, as the input records); the nserror tells
         * an unparsable address from a missing fetcher (NO_FETCH_HANDLER) or
         * a refused fetch setup (NOMEM) when no fetch record follows, and the
         * fetcher table (patch 0013) why a scheme has no fetcher. */
        ciuki_log_line("[netsurf] navigate error=%d parsed=%d window=%d",(int)err,url!=NULL,browser()!=NULL);
        if(url && err==NSERROR_NO_FETCH_HANDLER) {
            char table[CIUKI_LOG_LINE_MAX-32]="";
            fetch_ciuki_describe(url,table,sizeof(table));
            ciuki_log_line("[netsurf] fetchers %s",table);
        }
        ciuki_chrome_status(_("Unable to open this address."));
    }
    if(url)nsurl_unref(url);
}
static int save_hotlist(const char *path,void *unused)
{ (void)unused;return hotlist_export(path,_("NetSurf Bookmarks"))==NSERROR_OK?0:-1; }
static int save_choices(const char *path,void *unused)
{ (void)unused;return nsoption_write(path,nsoptions,nsoptions_default)==NSERROR_OK?0:-1; }
bool ciuki_chrome_new_window(struct nsurl *url)
{
    if(!active || !url)return false;
    if(launch_request) { ciuki_chrome_status(_("A new window is still opening. Try again."));return false; }
    const char *address=nsurl_access(url);size_t n=strlen(address);
    if(n>DESK_ARG_MAX) { ciuki_chrome_status(_("The address is too long for a new window."));return false; }
    uint8_t payload[4+DESK_ARG_MAX];desk_put32(payload,(uint32_t)n);memcpy(payload+4,address,n);
    launch_request=du3_request(&surface->connection,DESK_LAUNCH,surface->window,surface->generation,payload,4+n,-1);
    if(!launch_request) {
        ciuki_chrome_status(_("Unable to request a new browser window."));return false;
    }
    ciuki_chrome_status(_("Opening a new browser window..."));return true;
}
void ciuki_chrome_activation(bool active_click) { user_activation=active_click; }
static bool launch_navigation(struct ciuki_navigation *n)
{
    /* Only one outstanding launch owns the cleanup token. Backpressure is
     * explicit; never overwrite a pending request or replay a submitted form. */
    if(launch_request) { ciuki_chrome_status(_("A new window is still opening. Try again."));return false; }
    if(ciuki_navigation_write(profile_path,n,window_token)) {
        ciuki_chrome_status(_("Unable to prepare the new window."));return false;
    }
    char address[64];snprintf(address,sizeof(address),"about:ciuki-window/%s",window_token);
    nsurl *handoff=NULL;
    bool ok=nsurl_create(address,&handoff)==NSERROR_OK && ciuki_chrome_new_window(handoff);
    if(handoff)nsurl_unref(handoff);
    if(!ok) { ciuki_navigation_remove(profile_path,window_token);window_token[0]=0; }
    return ok;
}
/* fx-bc-nw5: cross-process window names (window_names.h). This window's
 * registry entry, and a link/form target name that browser_window.c did
 * not find among this process's frames. */
static struct ciuki_window_entry own_window;
static bool window_registered;
static char pending_target[CIUKI_WINDOW_NAME];
void ciuki_chrome_pending_target(const char *name)
{ snprintf(pending_target,sizeof(pending_target),"%s",name && ciuki_window_name_valid(name)?name:""); }
static void window_register(void)
{
    if(!profile_ready)return;
    if(!own_window.handle[0] && ciuki_window_handle(own_window.handle))return;
    window_registered=!ciuki_window_register(profile_path,&own_window);
}
/* ---- fx-browser2-ui round 3: a window the page asks for opens as a tab ----
 * Firefox opens every link to a new window (target="_blank" or a name nothing has) and every
 * window.open() without pop-up features as a tab, in the foreground, and keeps the pop-up window
 * for window.open() with features (browser.link.open_newwindow=3, .restriction=2, firefox.js;
 * HTML "window open steps" for the features). A name is looked up among this browser window's
 * tabs, then among the other browser windows, before anything opens. */
static int tab_create(nsurl *,nsurl *,const char *,bool);
static void tab_switch(unsigned);
static void tab_leave(void);
static void tab_enter(void);
static void tab_close(unsigned);
static int tab_by_id(const char *);
static void tab_id_make(struct ciuki_tab *);
static int tab_find_named(const char *name)
{
    for(unsigned i=0;name && *name && i<tabs.count;i++) {
        const struct ciuki_tab *t=&tabs.tab[i];
        const char *own=NULL;
        if(t->handle)(void)browser_window_get_name(t->handle,&own);
        else if(t->unloaded)own=t->name;
        if(own && !strcmp(own,name))return (int)i;
    }
    return -1;
}
/* Opens \a n in a new tab (a POST or a form with files goes through navigate once the tab exists). */
static bool open_tab(const struct ciuki_navigation *n,const char *name,bool script,const char *id)
{
    bool plain=!n->post && !n->multipart;
    nsurl *blank=NULL;
    if(!plain && nsurl_create("about:blank",&blank)!=NSERROR_OK)return false;
    int at=tab_create(plain?n->url:blank,plain?n->referrer:NULL,name,script);
    if(blank)nsurl_unref(blank);
    if(at<0)return false;
    struct ciuki_tab *t=&tabs.tab[at];
    if(id && id[0] && ciuki_window_handle_valid(id))snprintf(t->id,sizeof(t->id),"%s",id);
    if(!plain)(void)browser_window_navigate(t->handle,n->url,n->referrer,BW_NAVIGATE_HISTORY,n->post,n->multipart,NULL);
    return true;
}
/* Navigates the tab \a at with \a n and shows it. */
static bool tab_navigate(unsigned at,const struct ciuki_navigation *n)
{
    struct ciuki_tab *t=&tabs.tab[at];
    if(at!=tabs.active)tab_switch(at);
    if(!t->handle)return false;
    return browser_window_navigate(t->handle,n->url,n->referrer,BW_NAVIGATE_HISTORY,n->post,n->multipart,NULL)==NSERROR_OK;
}
/* Targets the named window when one exists (HTML's rules for choosing a navigable search every
 * top-level window: a tab of this window, then the other windows), else a new tab (\a popup false)
 * or a new window of its own (\a popup true, and the window the user pressed New window for).
 * Popup blocking applies to new tabs and windows. 2: handled (handle set), 0: blocked or failed,
 * 1 is never returned here. */
static int target_named(struct nsurl *url,struct nsurl *ref,const char *post,const struct fetch_multipart_data *multi,
                        const char *name,bool script,bool popup,char handle[CIUKI_WINDOW_HANDLE])
{
    struct ciuki_navigation n;
    if(!ciuki_navigation_copy(&n,url,ref,post,multi))return 0;
    bool named=name && *name && name[0]!='_' && ciuki_window_name_valid(name);
    int at=named?tab_find_named(name):-1;
    if(at>=0 && !popup) {
        bool ok=tab_navigate((unsigned)at,&n);
        if(handle) { tab_id_make(&tabs.tab[at]);strcpy(handle,tabs.tab[at].id); }
        ciuki_navigation_free(&n);
        if(!ok)ciuki_chrome_status(_("The named tab could not be reached."));
        return ok?2:0;
    }
    struct ciuki_window_entry e;
    if(named && profile_ready && !ciuki_window_find(profile_path,name,NULL,&e)) {
        char token[32];
        int error=ciuki_navigation_write(profile_path,&n,token);
        if(!error && (error=ciuki_window_send(profile_path,e.pid,"navigate",token)))ciuki_navigation_remove(profile_path,token);
        ciuki_navigation_free(&n);
        if(error) { ciuki_chrome_status(_("The named browser window could not be reached."));return 0; }
        (void)ciuki_window_send(profile_path,e.pid,"focus","");
        if(handle)strcpy(handle,e.handle);
        ciuki_chrome_status(_("The page opened in another browser window."));return 2;
    }
    if(named)snprintf(n.name,sizeof(n.name),"%s",name);
    if(ciuki_window_handle(n.handle)) { ciuki_navigation_free(&n);return 0; }
    n.script=script;n.tab=!popup;
    if(handle)strcpy(handle,n.handle);
    if(!user_activation) {
        ciuki_navigation_free(&blocked_window);blocked_window=n;
        if(active) { du_get(&ui,POPUP_ALLOW)->hidden=0;layout();ui.dirty=1; }
        ciuki_chrome_status(popup?_("Pop-up blocked. Choose Allow pop-up to open it."):_("New tab blocked. Choose Allow pop-up to open it."));return 0;
    }
    bool ok=popup?launch_navigation(&n):open_tab(&n,n.name,script,n.handle);
    ciuki_navigation_free(&n);return ok?2:0;
}
bool ciuki_chrome_target(struct nsurl *url,struct nsurl *ref,const char *post,const struct fetch_multipart_data *multi)
{
    char name[CIUKI_WINDOW_NAME];strcpy(name,pending_target);pending_target[0]=0;
    int r=target_named(url,ref,post,multi,name,false,false,NULL);
    /* A blocked new tab is retained for Allow pop-up: still handled. */
    return r==2 || (r==0 && blocked_window.url && !user_activation);
}
int ciuki_chrome_script_open_features(struct nsurl *base,const char *relative,const char *name,const char *features,char handle[CIUKI_WINDOW_HANDLE])
{
    if(!name)name="_blank";
    bool empty=!relative || !*relative;
    struct browser_window *bw=browser();
    const char *own=NULL;if(bw)browser_window_get_name(bw,&own);
    if(!strcasecmp(name,"_self") || !strcasecmp(name,"_top") || !strcasecmp(name,"_parent") || (*name && own && !strcmp(name,own))) {
        nsurl *url=NULL;
        if(!empty && bw && nsurl_join(base,relative,&url)==NSERROR_OK) { browser_window_navigate(bw,url,base,BW_NAVIGATE_HISTORY,NULL,NULL,NULL);nsurl_unref(url); }
        return 1;
    }
    if(!strcasecmp(name,"_blank"))name="";
    struct ciuki_window_entry e;
    /* window.open("", name) of an existing window returns it unchanged. */
    int at=*name && empty?tab_find_named(name):-1;
    if(at>=0) { tab_id_make(&tabs.tab[at]);strcpy(handle,tabs.tab[at].id);return 2; }
    if(*name && empty && profile_ready && !ciuki_window_find(profile_path,name,NULL,&e)) { strcpy(handle,e.handle);return 2; }
    nsurl *url=NULL;
    if(nsurl_join(base,empty?"about:blank":relative,&url)!=NSERROR_OK)return 0;
    int r=target_named(url,base,NULL,NULL,name,true,ciuki_window_popup_requested(features),handle);nsurl_unref(url);
    /* noopener: the window opens and the script gets null (3 reads as "no proxy" to the binding) */
    return r==2 && ciuki_window_noopener(features)?3:r;
}
int ciuki_chrome_script_open_named(struct nsurl *base,const char *relative,const char *name,char handle[CIUKI_WINDOW_HANDLE])
{ return ciuki_chrome_script_open_features(base,relative,name,"",handle); }
/* The handle of a window.open() result is that of a tab of this window or of another browser
 * window; a tab answers from the tab list, the rest through the window registry. */
bool ciuki_chrome_window_closed(const char *handle)
{
    if(tab_by_id(handle)>=0)return false;
    struct ciuki_window_entry e;return !profile_ready || !ciuki_window_handle_valid(handle) || ciuki_window_find(profile_path,NULL,handle,&e);
}
bool ciuki_chrome_window_name(const char *handle,char out[CIUKI_WINDOW_NAME])
{
    int at=tab_by_id(handle);
    out[0]=0;
    if(at>=0) {
        const char *own=NULL;const struct ciuki_tab *t=&tabs.tab[at];
        if(t->handle)(void)browser_window_get_name(t->handle,&own);else own=t->name;
        snprintf(out,CIUKI_WINDOW_NAME,"%s",own?own:"");return true;
    }
    struct ciuki_window_entry e;
    if(!profile_ready || !ciuki_window_handle_valid(handle) || ciuki_window_find(profile_path,NULL,handle,&e))return false;
    strcpy(out,e.name);return true;
}
bool ciuki_chrome_window_command(const char *handle,const char *kind)
{
    int at=tab_by_id(handle);
    if(at>=0) {
        /* HTML: only a window that a script opened may be closed by script. */
        if(!strcmp(kind,"close")) {
            if(!tabs.tab[at].script)return false;
            tab_close((unsigned)at);return true;
        }
        if(!strcmp(kind,"focus")) { tab_switch((unsigned)at);return true; }
        return false;
    }
    struct ciuki_window_entry e;
    if(!profile_ready || !ciuki_window_handle_valid(handle) || ciuki_window_find(profile_path,NULL,handle,&e))return false;
    /* HTML: only a window that a script opened may be closed by script. */
    if(!strcmp(kind,"close") && !e.script)return false;
    return !ciuki_window_send(profile_path,e.pid,kind,"");
}
bool ciuki_chrome_window_navigate(const char *handle,struct nsurl *base,const char *relative)
{
    int at=tab_by_id(handle);
    nsurl *url=NULL;
    if(at>=0) {
        if(nsurl_join(base,relative && *relative?relative:"about:blank",&url)!=NSERROR_OK)return false;
        struct ciuki_tab *t=&tabs.tab[at];bool ok=false;
        if(t->handle)ok=browser_window_navigate(t->handle,url,base,BW_NAVIGATE_HISTORY,NULL,NULL,NULL)==NSERROR_OK;
        else if(t->unloaded) {
            /* an unloaded tab goes to the new address when it is loaded again */
            snprintf(t->url,sizeof(t->url),"%s",nsurl_access(url));t->title[0]=0;t->scroll_y=0;ok=true;
        }
        nsurl_unref(url);return ok;
    }
    struct ciuki_window_entry e;
    if(!profile_ready || !ciuki_window_handle_valid(handle) || ciuki_window_find(profile_path,NULL,handle,&e) ||
       nsurl_join(base,relative && *relative?relative:"about:blank",&url)!=NSERROR_OK)return false;
    struct ciuki_navigation n;bool ok=ciuki_navigation_copy(&n,url,base,NULL,NULL);nsurl_unref(url);
    if(!ok)return false;
    char token[32];ok=!ciuki_navigation_write(profile_path,&n,token);ciuki_navigation_free(&n);
    if(ok && ciuki_window_send(profile_path,e.pid,"navigate",token)) { ciuki_navigation_remove(profile_path,token);ok=false; }
    return ok;
}
bool ciuki_chrome_script_open(struct nsurl *base,const char *relative)
{
    nsurl *url=NULL;
    if(nsurl_join(base,relative && *relative?relative:"about:blank",&url)!=NSERROR_OK)return false;
    bool ok=ciuki_chrome_target(url,base,NULL,NULL);nsurl_unref(url);return ok;
}
int ciuki_chrome_handoff(struct browser_window *bw,struct nsurl *url)
{
    const char *address=nsurl_access(url),*prefix="about:ciuki-window/";
    if(strncmp(address,prefix,strlen(prefix)))return -1;
    struct ciuki_navigation n;
    if(ciuki_navigation_read(profile_path,address+strlen(prefix),&n))return NSERROR_BAD_PARAMETER;
    /* fx-bc-nw5: a new window adopts the name and handle its opener chose. */
    if(n.handle[0]) {
        strcpy(own_window.handle,n.handle);strcpy(own_window.name,n.name);own_window.script=n.script;
        if(n.name[0])browser_window_set_name(bw,n.name);
        window_register();
    }
    /* A record cannot redirect into another handoff and consume unrelated data. */
    nserror result=strncmp(nsurl_access(n.url),prefix,strlen(prefix))?
        browser_window_navigate(bw,n.url,n.referrer,BW_NAVIGATE_HISTORY,n.post,n.multipart,NULL):NSERROR_BAD_PARAMETER;
    ciuki_navigation_free(&n);return result;
}
void ciuki_chrome_launch_result(const struct desk_packet *p)
{
    if(p->request==launch_request && (p->index==DESK_LAUNCH || p->index==DESK_V3_LAUNCH)) {
        launch_request=0;
        if(p->result) {
            if(window_token[0])ciuki_navigation_remove(profile_path,window_token);
            ciuki_chrome_status(_("The desktop could not open the requested window."));
        }
        window_token[0]=0;
    }
}
static bool open_download(int with)
{
    char argument[160];
    if(with)snprintf(argument,sizeof(argument),"--file-action=%d:%s",FILES_OPEN_WITH,saved_download);
    else snprintf(argument,sizeof(argument),"--open=%s",saved_download);
    if(!desk_browser_file_argument(argument)) { ciuki_chrome_status(_("The saved file path cannot be opened."));return false; }
    unsigned n=strlen(argument);uint8_t payload[240];
    desk_put32(payload,5);memcpy(payload+4,"files",5);desk_put32(payload+9,n);memcpy(payload+13,argument,n);
    launch_request=du3_request(&surface->connection,DESK_V3_LAUNCH,surface->window,surface->generation,payload,13+n,-1);
    ciuki_chrome_status(launch_request?_("Opening the saved file in Files..."):_("Unable to request Files."));return launch_request!=0;
}
/* fx-notify: a saved download the modal Download Complete dialog could not
 * show (another dialog was open) becomes a desktop notification with Open
 * and Show in folder (docs/design/notifications.md). The desktop answers
 * with DESK_NOTIFY_EVENT; four recent paths are remembered by serial. */
static uint32_t notify_serial;
static struct { uint32_t serial; char path[128]; } notify_paths[4];
static void download_notify(const char *path)
{
    if(!surface || !surface->window || !path[0])return;
    const char *name=strrchr(path,'/');name=name?name+1:path;
    char folder[128];snprintf(folder,sizeof(folder),"%.*s",(int)(name>path?name-path-1:0),path);
    char body[DESK_NOTIFY_BODY_MAX+1];snprintf(body,sizeof(body),_("%.*s was saved in %s."),100,name,folder[0]?folder:"/");
    uint32_t serial=++notify_serial?notify_serial:++notify_serial;
    struct desk_notify_request r={.serial=serial,.urgency=1,.timeout_ms=-1,.app="NetSurf",.icon="document-save",
        .category="transfer.complete",.summary=_("Download complete"),.body=body,.action_count=2,
        .action_key={"open","folder"},.action_label={_("Open"),_("Show in folder")}};
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int n=desk_notify_messages(&r,m);
    for(int k=0;k<n;k++)
        if(!du3_request(&surface->connection,DESK_NOTIFY,surface->window,surface->generation,m[k].data+4,m[k].length-4,-1))return;
    unsigned slot=serial%4;notify_paths[slot].serial=serial;snprintf(notify_paths[slot].path,sizeof(notify_paths[slot].path),"%s",path);
    ciuki_log_line("[netsurf] download event=notify serial=%u",(unsigned)serial);
}
void ciuki_chrome_notify_event(const struct desk_packet *p)
{
    if(p->opcode!=DESK_NOTIFY_EVENT || p->flags!=DESK_NOTIFY_ACTION_INVOKED || !active)return;
    unsigned slot=p->serial%4;
    if(notify_paths[slot].serial!=p->serial || !notify_paths[slot].path[0] || launch_request)return;
    if(!strcmp(p->title,"folder")) {
        char folder[161];const char *name=strrchr(notify_paths[slot].path,'/');
        snprintf(folder,sizeof(folder),"%.*s",(int)(name && name>notify_paths[slot].path?name-notify_paths[slot].path:1),notify_paths[slot].path);
        unsigned n=strlen(folder);uint8_t payload[240];
        desk_put32(payload,5);memcpy(payload+4,"files",5);desk_put32(payload+9,n);memcpy(payload+13,folder,n);
        launch_request=du3_request(&surface->connection,DESK_V3_LAUNCH,surface->window,surface->generation,payload,13+n,-1);
        return;
    }
    /* "open" and a click on the body ("default") open the file. */
    snprintf(saved_download,sizeof(saved_download),"%s",notify_paths[slot].path);
    if(open_download(0))saved_download[0]=0;
}
/* Snapshot loaded picture bytes, never refetch a remote URL. Two slots per
 * format avoid overwriting the active file and bound retained browser images.
 * The existing Control Panel command owns settings persistence and reload. */
static bool wallpaper_publish(struct hlcache_handle *picture)
{
    size_t length=0;
    if(!profile_ready || !picture || content_get_type(picture)!=CONTENT_IMAGE ||
       content_get_status(picture)!=CONTENT_STATUS_DONE) {
        ciuki_chrome_status(_("Choose a fully loaded BMP, PNG, JPEG or GIF picture."));return false;
    }
    const uint8_t *bytes=content_get_source_data(picture,&length);
    const char *ext=NULL;
    if(bytes && length>=8 && !memcmp(bytes,"\x89PNG\r\n\x1a\n",8))ext="png";
    else if(bytes && length>=3 && bytes[0]==255 && bytes[1]==216 && bytes[2]==255)ext="jpg";
    else if(bytes && length>=6 && (!memcmp(bytes,"GIF87a",6) || !memcmp(bytes,"GIF89a",6)))ext="gif";
    else if(bytes && length>=2 && bytes[0]=='B' && bytes[1]=='M')ext="bmp";
    if(!ext || length>DESK_IMAGE_FILE_MAX) {
        ciuki_chrome_status(_("This picture cannot be used as wallpaper (format or size)."));return false;
    }
    struct internet_profile_lock lock;
    if(internet_profile_lock(profile_path,&lock)) {
        ciuki_chrome_status(_("The picture folder is busy. Try again."));return false;
    }
    char path[CFG_PATH_MAX],temp[CFG_PATH_MAX+8],arg[DESK_ARG_MAX+1];
    bool success=false;int slot=0;
    int n=snprintf(path,sizeof(path),"%s/Wallpaper-0.%s",profile_path,ext);
    if(n<0 || (size_t)n>=sizeof(path))goto done;
    FILE *cfg=fopen(profile_settings(),"rb");
    if(cfg) {
        char line[CFG_PATH_MAX+16];
        while(fgets(line,sizeof(line),cfg)) {
            line[strcspn(line,"\r\n")]=0;
            if(!strncmp(line,"wallpaper=",10) && !strcmp(line+10,path))slot=1;
        }
        int bad=ferror(cfg);if(fclose(cfg))bad=1;if(bad)goto done;
    } else if(errno!=ENOENT)goto done;
    snprintf(path,sizeof(path),"%s/Wallpaper-%d.%s",profile_path,slot,ext);
    n=snprintf(arg,sizeof(arg),"--set-wallpaper=%s",path);
    /* v3 launch has two lengths and the seven-byte program name. */
    if(n<0 || (size_t)n>=sizeof(arg))goto done;
    snprintf(temp,sizeof(temp),"%s.tmp",path);
    FILE *f=fopen(temp,"wb");if(!f)goto done;
    int failed=fwrite(bytes,1,length,f)!=length;
    if(fflush(f))failed=1;
    if(!failed && fsync(fileno(f)))failed=1;
    if(fclose(f))failed=1;
    if(!failed && rename(temp,path))failed=1;
    if(failed) { unlink(temp);goto done; }
    uint8_t payload[240];
    desk_put32(payload,7);memcpy(payload+4,"control",7);
    desk_put32(payload+11,(unsigned)n);memcpy(payload+15,arg,(unsigned)n);
    launch_request=du3_request(&surface->connection,DESK_V3_LAUNCH,surface->window,
        surface->generation,payload,15+(unsigned)n,-1);
    success=launch_request!=0;
done:
    internet_profile_unlock(&lock);
    ciuki_chrome_status(success ? _("Wallpaper sent to Display Properties.") : _("The wallpaper could not be saved or sent."));
    return success;
}
/* Called by the framebuffer click handler with scrolled coordinates. The
 * core applies zoom and resolves frames and embedded image objects. Retain
 * the object while the menu is open, even if the page navigates meanwhile. */
/* fx-nsresponsive: the page context menu (context_menu.h), opened by the
 * click handler (patch 0014) for a right click at page point (x, y). */
static bool context_open(struct browser_window *,const struct browser_window_features *,int,int,int,int);
bool ciuki_chrome_context(struct gui_window *window,int x,int y)
{
    struct browser_window_features features;
    if(!active || !window || browser_window_get_features(window->bw,x,y,&features)!=NSERROR_OK)return false;
    return context_open(window->bw,&features,x,y,ui.mouse_x,ui.mouse_y);
}
static void wallpaper_activate(void)
{
    wallpaper_publish(wallpaper_picture);wallpaper_release();
}
static void action(int id)
{
    struct browser_window *bw=browser();if(!bw)return;
    switch(id) {
    case POPUP_ALLOW:
        if(!blocked_window.url || (blocked_window.tab?open_tab(&blocked_window,blocked_window.name,blocked_window.script,blocked_window.handle):launch_navigation(&blocked_window))) {
            ciuki_navigation_free(&blocked_window);
            du_get(&ui,POPUP_ALLOW)->hidden=1;layout();ui.dirty=1;
        }
        break;
    case BACK: if(browser_window_back_available(bw))browser_window_history_back(bw,false);break;
    case FORWARD:if(browser_window_forward_available(bw))browser_window_history_forward(bw,false);break;
    case RELOAD:ciuki_chrome_reload();break;
    case STOP:browser_window_stop(bw);ciuki_chrome_loading(window_list,false);break;
    case HOME:navigate(nsoption_charp(homepage_url)?nsoption_charp(homepage_url):"about:welcome");break;
    case NEW_WINDOW:ciuki_chrome_new_window(browser_window_access_url(bw));break;
    case BOOKMARK: {
        if(!profile_ready) { ciuki_chrome_status(_("Profile unavailable."));break; }
        struct internet_profile_lock lock;
        if(ciuki_profile_transaction_begin(&lock)) { ciuki_chrome_status(_("Bookmarks are busy. Try again."));break; }
        if(hotlist_ready)hotlist_fini();
        hotlist_ready=hotlist_init(ciuki_profile_path("Bookmarks.html"),NULL)==NSERROR_OK;
        bookmarks=0;
        int error=!hotlist_ready || hotlist_iterate(NULL,NULL,count_bookmark,NULL)!=NSERROR_OK;
        if(!error && !hotlist_has_url(browser_window_access_url(bw))) {
            error=bookmarks>=500 || hotlist_add_url(browser_window_access_url(bw))!=NSERROR_OK;
            if(!error)bookmarks++;
        }
        if(!error)error=ciuki_profile_replace("Bookmarks.html",save_hotlist,NULL);
        internet_profile_unlock(&lock);
        ciuki_chrome_status(error?_("Unable to finish saving bookmarks. Reload before retrying."):_("Bookmark saved. Ctrl+B opens Bookmarks; Ctrl+H opens History."));
        break;
    case WALLPAPER:
        wallpaper_publish(browser_window_get_content(bw));
        break;
    }
    }
}
/* The common picker resolves relative names, but deliberately returns typed
 * absolute drive paths to its caller. File workers and NetSurf use native
 * paths; translate the picker result without changing its access rights. */
static int file_dialog_path(const char *text,char *out,size_t capacity)
{
    if(!text || !text[0]) { errno=EINVAL;return -1; }
    unsigned drive=(unsigned char)text[0]|32u;
    int n;
    if(drive>='a' && drive<='z' && text[1]==':' && (text[2]=='/' || text[2]=='\\'))
        n=drive=='c' ? snprintf(out,capacity,"%s",text+2) : snprintf(out,capacity,"/mnt/%c%s",drive,text+2);
    else if(text[0]=='/')n=snprintf(out,capacity,"%s",text);
    else { errno=EINVAL;return -1; }
    if(n<0 || (size_t)n>=capacity) { errno=ENAMETOOLONG;return -1; }
    for(char *p=out;*p;p++)if(*p=='\\')*p='/';
    return 0;
}
/* ---- fx-browser2-ui: tabs and address suggestions ------------------------------
 * A tab is a browser window of its own (tabs.h; the front end gives each one a
 * gui window and shows one, patch 0044): it keeps its page, form fields,
 * history and script state while another tab is shown. This list holds what the
 * strip and the address box need. Switching shows the window of the tab;
 * closing destroys it; a new tab creates one. */
bool ciuki_window_activate(struct browser_window *);   /* gui.c (patch 0044) */
int ciuki_window_scroll_get(void);                      /* gui.c (patch 0041): the shown window's offset */
void ciuki_window_scroll_set(int);
void ciuki_window_allow_new(bool);
static bool blank_address(const char *address)
{ return !address || !address[0] || !strncmp(address,"about:blank",11); }
static void tab_show(void)
{
    ciuki_chrome_ui_set_tabs(&ui,&tabs);ui.dirty=1;
}
/* The tab that owns a window. The first window adopts the first tab (and a window
 * being created adopts the tab that was just opened for it), no other. */
static int tab_of(const struct gui_window *window)
{
    if(!window)return -1;
    if(!tabs.count)ciuki_tabs_init(&tabs,NULL);
    for(unsigned i=0;i<tabs.count;i++)if(tabs.tab[i].handle==window->bw)return (int)i;
    if(!tabs.tab[tabs.active].handle) { tabs.tab[tabs.active].handle=window->bw;return (int)tabs.active; }
    return -1;
}
static void tab_free(struct ciuki_tab *t)
{
    if(t->shown) { nsurl_unref(t->shown);t->shown=NULL; }
}
static nsurl *shown_url(void)
{ return tabs.count?tabs.tab[tabs.active].shown:NULL; }
static void window_title(const char *title)
{
    if(!active || !surface->ready)return;
    unsigned n=title?strlen(title):0;if(n>DESK_TITLE_MAX)n=DESK_TITLE_MAX;
    while(n && !desk_utf8_valid((const uint8_t *)title,n))n--;
    uint8_t b[4+DESK_TITLE_MAX];desk_put32(b,n);if(n)memcpy(b+4,title,n);
    du3_request(&surface->connection,DESK_SET_TITLE,surface->window,surface->generation,b,n+4,-1);
}
/* ---- fx-browser2-ui round 3: what a tab remembers, its memory, its window handle ----
 * Leaving a tab saves what the window cannot keep for itself: where the focus was (the
 * address box, or the page: the page's own caret comes back with its window, gui.c),
 * the scroll offset (a tab that is unloaded loses its window and gets it back), and an
 * estimate of the page's memory. */
static unsigned long tab_clock;
static struct browser_window *shown_window;   /* the window the last tab_enter showed */
static unsigned tab_unloads;            /* tabs unloaded for memory since the start */
static uint64_t low_unload_ms;
static uint64_t clock_ms(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_MONOTONIC,&t)?0:(uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
}
static void tab_id_make(struct ciuki_tab *t)
{
    if(!t->id[0] && ciuki_window_handle(t->id))t->id[0]=0;
}
static int tab_by_id(const char *id)
{
    if(!id || !ciuki_window_handle_valid(id))return -1;
    for(unsigned i=0;i<tabs.count;i++)if(!strcmp(tabs.tab[i].id,id))return (int)i;
    return -1;
}
/* The memory of the page a window shows, from what the core says (tabs.h, ciuki_tab_bytes) */
static size_t tab_estimate(struct browser_window *bw)
{
    struct hlcache_handle *c=bw?browser_window_get_content(bw):NULL;
    size_t html=0,other=0;uint64_t pixels=0;
    if(!c)return 0;
    (void)content_get_source_data(c,&html);
    if(content_get_type(c)==CONTENT_HTML) {
        unsigned count=0;
        for(struct content_html_object *o=html_get_objects(c,&count);o;o=o->next) {
            if(!o->content)continue;
            if(content_get_type(o->content)==CONTENT_IMAGE) {
                int w=content_get_width(o->content),h=content_get_height(o->content);
                if(w>0 && h>0)pixels+=(uint64_t)w*(uint64_t)h;
            } else {
                size_t bytes=0;(void)content_get_source_data(o->content,&bytes);other+=bytes;
            }
        }
    } else if(content_get_type(c)==CONTENT_IMAGE) {
        int w=content_get_width(c),h=content_get_height(c);
        html=0;if(w>0 && h>0)pixels=(uint64_t)w*(uint64_t)h;
    }
    return ciuki_tab_bytes(html,other,pixels);
}
/* the active tab is about to be left */
static void tab_leave(void)
{
    if(!tabs.count)return;
    struct ciuki_tab *t=&tabs.tab[tabs.active];
    t->focus_address=active && du_focused(&ui)==URL && toolbar_keys;
    if(t->handle && !t->unloaded) {
        t->scroll_y=ciuki_window_scroll_get();
        t->bytes=tab_estimate(t->handle);
    }
}
/* Unload a background tab: its window (and with it the document, its images and the
 * script heap) goes; its address, title, name, scroll offset and place in the strip stay. */
static void tab_unload(unsigned index)
{
    if(index>=tabs.count || index==tabs.active)return;
    struct ciuki_tab *t=&tabs.tab[index];
    struct browser_window *bw=t->handle;
    if(!bw || t->unloaded)return;
    const char *name=NULL;
    (void)browser_window_get_name(bw,&name);
    snprintf(t->name,sizeof(t->name),"%s",name?name:"");
    tab_free(t);
    unsigned long bytes=t->bytes;
    ciuki_tabs_unloaded(&tabs,index);
    if(shown_window==bw)shown_window=NULL;
    browser_window_destroy(bw);
    tab_unloads++;
    ciuki_log_line("[netsurf] tab event=unload tab=%u bytes=%lu unloads=%u",index,bytes,tab_unloads);
    if(active)tab_show();
}
/* One pass of the memory policy (tabs.h): at most one background tab goes. */
static void tabs_trim(void)
{
    if(!tabs.count)return;
    size_t held=0;
    for(unsigned i=0;i<tabs.count;i++) {
        struct ciuki_tab *t=&tabs.tab[i];
        if(!t->handle || t->unloaded)continue;
        t->bytes=tab_estimate(t->handle);
        held+=t->bytes;
    }
    size_t free_bytes=ciuki_docmem_query(),budget=ciuki_tab_budget(free_bytes,held);
    int pick=ciuki_tabs_pick_unload(&tabs,free_bytes,budget);
    if(pick<0)return;
    bool over=tabs.tab[pick].bytes>budget;
    uint64_t now=clock_ms();
    /* Memory the browser frees need not return to the system at once: after a
     * low-memory unload wait before the next, or every background tab would go. */
    if(!over && low_unload_ms && now-low_unload_ms<CIUKI_TAB_LOW_WAIT_MS)return;
    if(!over)low_unload_ms=now?now:1;
    tab_unload((unsigned)pick);
}
static void tabs_tick_body(void *unused);
static void tabs_tick(void *unused)
{ chrome_depth++;tabs_tick_body(unused);chrome_depth--; }
static void tabs_tick_body(void *unused)
{
    (void)unused;
    tabs_trim();
    (void)framebuffer_schedule(1000,tabs_tick,NULL);
}
/* A page loaded again goes back to where it was scrolled to: when its layout is tall enough for the old
 * offset, or when CIUKI_TAB_RESTORE_MS have passed since it finished loading (then as far as it goes). Called
 * on every turn of the event loop while the shown tab waits for it. */
static void tab_restore_scroll(void)
{
    if(!tabs.count)return;
    struct ciuki_tab *t=&tabs.tab[tabs.active];
    if(!t->restore_scroll || !t->handle || t->loading)return;
    int width=0,height=0,view=surface?(int)surface->current.info.height-CIUKI_BROWSER_TOP-CIUKI_BROWSER_STATUS:0;
    (void)browser_window_get_extents(t->handle,true,&width,&height);
    if(height-view>=t->scroll_y || (t->restore_by_ms && clock_ms()>=t->restore_by_ms)) {
        ciuki_window_scroll_set(t->scroll_y);t->restore_scroll=0;t->restore_by_ms=0;
    }
}
/* A tab whose window was unloaded gets a window again and loads its page. */
static bool tab_load(struct ciuki_tab *t)
{
    nsurl *url=NULL;struct browser_window *bw=NULL;
    if(nsurl_create(t->url[0]?t->url:"about:blank",&url)!=NSERROR_OK) { ciuki_chrome_status(_("Unable to open this address."));return false; }
    ciuki_window_allow_new(true);
    nserror err=browser_window_create(BW_CREATE_HISTORY,url,NULL,NULL,&bw);
    ciuki_window_allow_new(false);
    nsurl_unref(url);
    if(err!=NSERROR_OK || !bw) {
        ciuki_chrome_status(err==NSERROR_NOMEM?_("Insufficient memory to open a tab."):_("Unable to open a tab."));
        return false;
    }
    t->handle=bw;t->unloaded=0;t->loading=1;t->restore_scroll=t->scroll_y>0;
    if(t->name[0])(void)browser_window_set_name(bw,t->name);
    ciuki_log_line("[netsurf] tab event=reload");
    return true;
}
/* The active tab's window is shown, its address, title and loading state with it. */
static void tab_enter(void)
{
    struct ciuki_tab *t=&tabs.tab[tabs.active];
    struct ciuki_suggestion none[1];
    t->shown_at=++tab_clock;
    if(t->unloaded) {
        if(tab_load(t))ciuki_chrome_status(_("Loading the tab again..."));
        else {
            /* No window for it (the status line says why): stay on the tab whose window is shown, so the
             * address, the strip and the keys keep agreeing with what is on screen. */
            for(unsigned i=0;i<tabs.count;i++)if(tabs.tab[i].handle && tabs.tab[i].handle==shown_window) { ciuki_tabs_select(&tabs,i);break; }
            if(tabs.tab[tabs.active].unloaded) {
                /* the window shown is gone too: the tab stays unloaded and blank until it can be loaded */
                du_set_text(du_get(&ui,URL),t->url);window_title(t->title);tab_show();fbtk_request_redraw(fbtk);return;
            }
            t=&tabs.tab[tabs.active];
        }
    }
    if(t->handle)(void)ciuki_window_activate(t->handle);
    loading=t->loading;
    du_set_text(du_get(&ui,URL),t->url);
    ciuki_chrome_ui_set_suggestions(&ui,none,0);
    window_title(t->title);
    /* the focus the tab had: the address box, else the page (the caret came back with its window) */
    if(t->focus_address)focus_address();
    else { toolbar_keys=false;ui.focus=-1;if(content_caret_redraw)content_caret_redraw(content_caret_ctx); }
    tab_restore_scroll();
    chrome_cursor();
    tab_show();fbtk_request_redraw(fbtk);
    /* No tabs_trim() here: a tab can be opened (or shown) from inside a callback of the core for the tab that is
     * being left, and unloading destroys that tab's window. The once-a-second tick does it from the scheduler. */
    shown_window=t->handle;
}
static void tab_switch(unsigned index)
{
    if(index>=tabs.count || index==tabs.active) { tab_show();return; }
    tab_leave();
    ciuki_tabs_select(&tabs,index);tab_enter();
}
/* A tab beside the active one showing \a url (with \a referrer); it is shown. Returns its index,
 * or -1 and the status line says why. \a script: opened by window.open(). */
static int tab_create(nsurl *url,nsurl *referrer,const char *name,bool script)
{
    if(!tabs.count)ciuki_tabs_init(&tabs,NULL);
    if(tabs.count>=CIUKI_TABS_MAX) { ciuki_chrome_status(_("Too many tabs. Close one first."));return -1; }
    tab_leave();
    unsigned previous=tabs.active;
    tab_id_make(&tabs.tab[previous]);
    char owner[CIUKI_TAB_ID];snprintf(owner,sizeof(owner),"%s",tabs.tab[previous].id);
    int at=ciuki_tabs_open(&tabs,"");
    struct browser_window *bw=NULL;
    ciuki_window_allow_new(true);
    nserror err=browser_window_create(BW_CREATE_HISTORY,url,referrer,NULL,&bw);
    ciuki_window_allow_new(false);
    if(err!=NSERROR_OK || !bw) {
        /* no window: forget the tab and show the one that was there */
        tab_free(&tabs.tab[at]);ciuki_tabs_close(&tabs,(unsigned)at);ciuki_tabs_select(&tabs,previous);
        tab_enter();
        ciuki_chrome_status(err==NSERROR_NOMEM?_("Insufficient memory to open a tab."):_("Unable to open a tab."));
        return -1;
    }
    struct ciuki_tab *t=&tabs.tab[at];
    t->handle=bw;t->script=script;
    tab_id_make(t);snprintf(t->owner,sizeof(t->owner),"%s",owner);
    if(name && name[0])(void)browser_window_set_name(bw,name);
    tab_enter();
    return at;
}
static void tab_new(const char *address)
{
    nsurl *url=NULL;
    if(nsurl_create(blank_address(address)?"about:blank":address,&url)!=NSERROR_OK) { ciuki_chrome_status(_("Unable to open this address."));return; }
    int at=tab_create(url,NULL,NULL,false);
    nsurl_unref(url);
    if(at>=0 && blank_address(address))focus_address();
}
static void tab_close(unsigned index)
{
    if(index>=tabs.count)return;
    if(tabs.count==1) {
        /* the last tab stays, blank */
        struct ciuki_tab *t=&tabs.tab[0];nsurl *blank=NULL;
        if(t->handle && nsurl_create("about:blank",&blank)==NSERROR_OK) {
            browser_window_navigate(t->handle,blank,NULL,BW_NAVIGATE_HISTORY,NULL,NULL,NULL);nsurl_unref(blank);
        }
        tab_free(t);t->url[0]=t->title[0]=0;t->loading=0;t->unloaded=0;t->bytes=0;t->restore_scroll=0;t->name[0]=0;
        tab_enter();return;
    }
    bool was_active=index==tabs.active;
    struct browser_window *bw=tabs.tab[index].handle;
    char owner[CIUKI_TAB_ID];snprintf(owner,sizeof(owner),"%s",tabs.tab[index].owner);
    tab_free(&tabs.tab[index]);
    ciuki_tabs_close(&tabs,index);
    /* a tab opened from another returns to it when closed (Firefox: browser.tabs.selectOwnerOnClose) */
    int back=was_active?tab_by_id(owner):-1;
    if(back>=0)ciuki_tabs_select(&tabs,(unsigned)back);
    if(shown_window==bw)shown_window=NULL;
    if(bw)browser_window_destroy(bw);
    if(was_active)tab_enter();else tab_show();
}
static struct ciuki_suggest_entry suggest_pool[256];
static unsigned suggest_count;
static const char *suggest_query;
static bool suggest_visit(struct nsurl *url,const struct url_data *data)
{
    if(suggest_count>=sizeof(suggest_pool)/sizeof(*suggest_pool))return false;
    struct ciuki_suggest_entry *e=&suggest_pool[suggest_count];
    const char *address=nsurl_access(url);
    if(!strncmp(address,"about:",6) || !strncmp(address,"data:",5))return true;
    if(!ciuki_text_matches(suggest_query,address,data->title))return true;
    memset(e,0,sizeof(*e));
    snprintf(e->url,sizeof(e->url),"%s",address);
    snprintf(e->title,sizeof(e->title),"%s",data->title?data->title:"");
    e->visits=data->visits;e->last_visit=(uint64_t)(data->last_visit>0?data->last_visit:0);
    suggest_count++;return true;
}
static nserror suggest_bookmark(void *context,nsurl *url,const char *title)
{
    (void)context;
    if(suggest_count>=sizeof(suggest_pool)/sizeof(*suggest_pool) || !ciuki_text_matches(suggest_query,nsurl_access(url),title))return NSERROR_OK;
    struct ciuki_suggest_entry *e=&suggest_pool[suggest_count++];
    memset(e,0,sizeof(*e));
    snprintf(e->url,sizeof(e->url),"%s",nsurl_access(url));
    snprintf(e->title,sizeof(e->title),"%s",title?title:"");
    e->bookmark=1;e->visits=1;return NSERROR_OK;
}
static void address_changed(void)
{
    struct ciuki_suggestion found[CIUKI_SUGGEST_MAX];
    const char *typed=du_get(&ui,URL)->text;
    if(!typed[0]) { ciuki_chrome_ui_set_suggestions(&ui,found,0);return; }
    suggest_count=0;suggest_query=typed;
    if(hotlist_ready)(void)hotlist_iterate(NULL,NULL,suggest_bookmark,NULL);
    urldb_iterate_entries(suggest_visit);
    /* the pages remembered from earlier sessions (the urldb only knows this one) */
    for(unsigned i=ciuki_profile_history_count();i-->0 && suggest_count<sizeof(suggest_pool)/sizeof(*suggest_pool);) {
        uint64_t when=0;const char *address=ciuki_profile_history_at(i,&when);
        if(!ciuki_text_matches(typed,address,NULL))continue;
        struct ciuki_suggest_entry *e=&suggest_pool[suggest_count++];
        memset(e,0,sizeof(*e));snprintf(e->url,sizeof(e->url),"%s",address);e->visits=1;e->last_visit=when;
    }
    unsigned n=ciuki_suggest(suggest_pool,suggest_count,typed,found,CIUKI_SUGGEST_MAX);
    ciuki_chrome_ui_set_suggestions(&ui,found,n);
}
/* ---- fx-browser2-ui: the Library panel (bookmarks, history, downloads) -----------
 * A form dialog built by chrome_ui.c; the rows come from the hotlist, the
 * saved history and this session's download log, filtered by the search text
 * (library.c). Removing a bookmark or a remembered page changes the profile
 * under the same lock and replacement the other windows use. */
static struct ciuki_library *library;
static struct ciuki_download_log download_log;
/* round 3: what the user chose in the panel. A new bookmark or folder goes into the row the user selected
 * (a folder: inside it; an address: beside it); with nothing selected by the user (the panel selects its
 * first row on its own) it goes to the top level. */
static bool library_chosen;
static bool library_cut_set;                        /* a bookmark was cut and waits for Paste */
static struct ciuki_library_row library_cut;
static int library_sort_field=-1;                   /* the last sort (0 name, 1 address) and its direction */
static bool library_sort_descending;
static int library_drag_row=-1;                     /* the row being dragged, -1 none */
static struct ciuki_library_row library_delete;      /* the saved download a Delete file asks about */
static unsigned library_delete_flags;                /* CIUKI_RECYCLE_PERMANENT for Shift+Delete */
static bool library_permanent;                       /* library_act: this Delete file is Shift+Delete */
static int library_zone(void)
{
    time_t now=time(NULL);
    struct tm *l=localtime(&now);if(!l)return 0;
    struct tm local=*l;
    struct tm *g=gmtime(&now);if(!g)return 0;
    struct tm utc=*g;utc.tm_isdst=local.tm_isdst;
    time_t shifted=mktime(&utc);
    return shifted==(time_t)-1?0:(int)(now-shifted);
}
/* ---- the bookmarks: the hotlist as a tree, edited by node index (patch 0045) ---- */
struct library_scan { struct ciuki_library *lib;int folder_at[16]; };
static nserror library_node(void *context,unsigned index,unsigned depth,bool folder,nsurl *url,const char *title)
{
    struct library_scan *scan=context;
    int parent=depth && depth<=16?scan->folder_at[depth-1]:-1;
    if(folder && depth<16)scan->folder_at[depth]=(int)index;
    return ciuki_library_add_node(scan->lib,url?nsurl_access(url):"",title,(int)index,parent,depth,folder)<0?NSERROR_BAD_SIZE:NSERROR_OK;
}
/* ---- the downloads: running ones from memory, finished ones from Downloads.lst ---- */
static int save_downloads(const char *path,void *unused)
{
    (void)unused;
    FILE *f=fopen(path,"w");if(!f)return -1;
    int error=ciuki_download_log_write(&download_log,f);
    if(fclose(f))error=-1;
    return error;
}
/* The finished downloads as the profile file has them (another window may have added some);
 * without a file the list in memory stays. */
static void downloads_load(void)
{
    const char *path=profile_ready?ciuki_profile_path("Downloads.lst"):NULL;
    struct stat st;
    if(!path || stat(path,&st) || st.st_size<0 || st.st_size>64*1024)return;
    FILE *f=fopen(path,"r");if(!f)return;
    struct ciuki_download_log *fresh=malloc(sizeof(*fresh));
    if(fresh && ciuki_download_log_read(fresh,f)>=0)download_log=*fresh;
    free(fresh);fclose(f);
}
/* Change the finished downloads under the profile lock: reload, edit, replace. */
static bool downloads_edit(void (*edit)(struct ciuki_download_log *,const void *),const void *context)
{
    struct internet_profile_lock lock;
    bool locked=profile_ready && !ciuki_profile_transaction_begin(&lock),ok=true;
    if(locked)downloads_load();
    edit(&download_log,context);
    if(locked) {
        ok=!ciuki_profile_replace("Downloads.lst",save_downloads,NULL);
        internet_profile_unlock(&lock);
    }
    return ok;
}
static void downloads_live(struct ciuki_library *lib)
{
    for(unsigned i=0;i<4;i++) {
        const struct gui_download_window *d=downloads[i];
        if(!d)continue;
        int state=d->task?CIUKI_DL_FLUSHING:d->store.complete?CIUKI_DL_READY:CIUKI_DL_RUNNING;
        if(ciuki_library_add_live(lib,d->store.name,d->store.bytes,d->task?0:d->total,state,(int)i)<0)break;
    }
}
/* the rows of the page, newest history first; \a fresh re-reads the saved stores */
static void library_scan(struct ciuki_library *lib,bool fresh)
{
    if(lib->page==CIUKI_LIB_BOOKMARKS) {
        struct library_scan scan={.lib=lib};
        memset(scan.folder_at,-1,sizeof(scan.folder_at));
        if(hotlist_ready)(void)hotlist_nodes(&scan,library_node);
    } else if(lib->page==CIUKI_LIB_HISTORY) {
        if(fresh && profile_ready)(void)ciuki_profile_history_reload();
        for(unsigned i=ciuki_profile_history_count();i-->0;) {
            uint64_t when=0;const char *address=ciuki_profile_history_at(i,&when);
            const struct url_data *data=NULL;nsurl *url=NULL;
            if(nsurl_create(address,&url)==NSERROR_OK) { data=urldb_get_url_data(url);nsurl_unref(url); }
            if(ciuki_library_add(lib,address,data && data->title?data->title:"",when,0,0)<0)break;
        }
    } else {
        if(fresh)downloads_load();
        downloads_live(lib);
        for(unsigned i=0;i<download_log.count;i++) {
            const struct ciuki_library_row *r=&download_log.row[i];
            if(ciuki_library_add(lib,r->url,r->title,r->when,r->bytes,r->state)<0)break;
        }
    }
}
/* \a select: the row to select; the row of \a keep_key (a running download's slot) wins when >=0 */
static void library_reload(unsigned select,bool fresh)
{
    if(!library || ui.dialog.id!=LIBRARY_DIALOG)return;    /* a dialog above the panel owns the items */
    ciuki_library_reset(library,library->page,ciuki_chrome_ui_library_query(&ui));
    library_scan(library,fresh);
    ciuki_chrome_ui_library_fill(&ui,library,(uint64_t)time(NULL),library_zone(),select);
    ui.dirty=1;
}
static void library_close(void)
{
    while(ui.dialog.id==LIB_NAME_DIALOG || ui.dialog.id==LIB_CONFIRM_DIALOG || ui.dialog.id==LIB_DELETE_DIALOG || ui.dialog.id==LIBRARY_DIALOG)du_dialog_close(&ui);
    free(library);library=NULL;fbtk_request_redraw(fbtk);
}
static void library_changed(struct du_ui *,const struct du_event *,void *);
static int library_key(struct du_ui *,unsigned);
static void library_open(enum ciuki_library_page page)
{
    if(!active || ui.dialog.kind || library)return;
    library=ciuki_library_new(page,NULL);
    if(!library) { ciuki_chrome_status(_("Insufficient memory to open the Library."));return; }
    library_chosen=false;library_cut_set=false;library_sort_field=-1;library_sort_descending=false;library_drag_row=-1;
    ciuki_chrome_ui_library_set_cut(&ui,library,0);
    library_scan(library,true);
    if(ciuki_chrome_ui_library_open(&ui,library,(uint64_t)time(NULL),library_zone())) { free(library);library=NULL;return; }
    ui.dialog.changed=library_changed;ui.dialog.on_key=library_key;ui.dialog.sheet_ctx=NULL;
    fbtk_request_redraw(fbtk);
}
/* Edit the bookmarks: reload them under the profile lock (another window may have changed them),
 * let \a edit change the tree, write it back. \a edit returns an nserror. */
static bool bookmarks_edit(nserror (*edit)(const void *),const void *context,nserror *result)
{
    if(!profile_ready) { ciuki_chrome_status(_("Profile unavailable."));return false; }
    struct internet_profile_lock lock;
    if(ciuki_profile_transaction_begin(&lock)) { ciuki_chrome_status(_("Bookmarks are busy. Try again."));return false; }
    if(hotlist_ready)hotlist_fini();
    hotlist_ready=hotlist_init(ciuki_profile_path("Bookmarks.html"),NULL)==NSERROR_OK;
    bookmarks=0;
    bool error=!hotlist_ready || hotlist_iterate(NULL,NULL,count_bookmark,NULL)!=NSERROR_OK;
    nserror outcome=error?NSERROR_NOT_FOUND:edit(context);
    if(result)*result=outcome;
    if(!error && outcome==NSERROR_OK)error=ciuki_profile_replace("Bookmarks.html",save_hotlist,NULL);
    internet_profile_unlock(&lock);
    if(error)ciuki_chrome_status(_("Unable to finish saving bookmarks. Reload before retrying."));
    return !error;
}
/* the node the panel row stands for must still be the node at that index */
struct bookmark_probe { unsigned index;bool found,folder;char url[CIUKI_LIBRARY_URL],title[CIUKI_LIBRARY_TITLE]; };
static nserror bookmark_probe_node(void *context,unsigned index,unsigned depth,bool folder,nsurl *url,const char *title)
{
    struct bookmark_probe *p=context;(void)depth;
    if(index!=p->index)return NSERROR_OK;
    p->found=true;p->folder=folder;
    snprintf(p->url,sizeof(p->url),"%s",url?nsurl_access(url):"");
    snprintf(p->title,sizeof(p->title),"%s",title?title:"");
    return NSERROR_OK;
}
static bool bookmark_is(const struct ciuki_library_row *row)
{
    struct bookmark_probe p={.index=(unsigned)row->key};
    (void)hotlist_nodes(&p,bookmark_probe_node);
    return p.found && p.folder==(row->folder!=0) && !strcmp(p.url,row->url) && !strcmp(p.title,row->title);
}
struct bookmark_op {
    struct ciuki_library_row row;
    int parent,rename;
    char text[DU_TEXT_MAX];
    /* round 3: a move (where: HOTLIST_MOVE_*; target: the row it is relative to, which must still be the node at
     * its index; none for the top level) and a sort (field and direction, parent is the folder, -1 the top level) */
    int where,has_target,sort_field,sort_descending;
    struct ciuki_library_row target;
    const char *refused;      /* what NSERROR_BAD_PARAMETER means for this operation */
};
static struct bookmark_op library_op;   /* what the dialog the panel opened will do */
static nserror bookmark_op_delete(const void *context)
{
    const struct bookmark_op *op=context;
    return bookmark_is(&op->row)?hotlist_node_delete((unsigned)op->row.key):NSERROR_NOT_FOUND;
}
static nserror bookmark_op_rename(const void *context)
{
    const struct bookmark_op *op=context;
    return bookmark_is(&op->row)?hotlist_node_rename((unsigned)op->row.key,op->text):NSERROR_NOT_FOUND;
}
static nserror bookmark_op_move(const void *context)
{
    const struct bookmark_op *op=context;
    if(!bookmark_is(&op->row))return NSERROR_NOT_FOUND;
    if(op->has_target && !bookmark_is(&op->target))return NSERROR_NOT_FOUND;
    return hotlist_node_move((unsigned)op->row.key,op->has_target?op->target.key:-1,(enum hotlist_move)op->where);
}
static nserror bookmark_op_sort(const void *context)
{
    const struct bookmark_op *op=context;
    if(op->parent>=0) {
        struct bookmark_probe p={.index=(unsigned)op->parent};
        (void)hotlist_nodes(&p,bookmark_probe_node);
        if(!p.found || !p.folder)return NSERROR_NOT_FOUND;
    }
    return hotlist_node_sort(op->parent,(enum hotlist_sort)op->sort_field,op->sort_descending!=0);
}
static nserror bookmark_op_folder(const void *context)
{
    const struct bookmark_op *op=context;
    if(op->has_target)return bookmark_is(&op->target)?hotlist_node_add_folder_after((unsigned)op->target.key,op->text):NSERROR_NOT_FOUND;
    if(op->parent>=0) {
        struct bookmark_probe p={.index=(unsigned)op->parent};
        (void)hotlist_nodes(&p,bookmark_probe_node);
        if(!p.found || !p.folder)return NSERROR_NOT_FOUND;
    }
    return hotlist_node_add_folder(op->parent,op->text);
}
static nserror bookmark_op_add(const void *context)
{
    const struct bookmark_op *op=context;
    nsurl *url=NULL;
    nserror err=nsurl_create(op->row.url,&url);
    if(err!=NSERROR_OK)return err;
    if(hotlist_has_url(url))err=NSERROR_BAD_PARAMETER;       /* already there */
    else if(bookmarks>=500)err=NSERROR_BAD_SIZE;
    else if(op->has_target && !bookmark_is(&op->target))err=NSERROR_NOT_FOUND;
    else if(op->has_target)err=hotlist_node_add_entry_after((unsigned)op->target.key,url,op->row.title);   /* right after the selected page */
    else err=hotlist_node_add_entry(op->parent,url,op->row.title);
    nsurl_unref(url);
    return err;
}
/* run a bookmark operation and tell the user; the panel shows the result */
static void bookmark_run(nserror (*edit)(const void *),const struct bookmark_op *op,const char *done,unsigned select)
{
    nserror result=NSERROR_OK;
    if(bookmarks_edit(edit,op,&result)) {
        if(result==NSERROR_OK)ciuki_chrome_status(done);
        else if(result==NSERROR_NOT_FOUND)ciuki_chrome_status(_("The bookmarks changed in another window. Select the item again."));
        else if(result==NSERROR_BAD_PARAMETER)ciuki_chrome_status(op->refused?op->refused:_("This page is already in your bookmarks."));
        else if(result==NSERROR_BAD_SIZE)ciuki_chrome_status(_("There are too many bookmarks. Remove some first."));
        else ciuki_chrome_status(_("Unable to change the bookmarks."));
    }
    library_reload(select,false);
}
static void show_folder(const char *path)
{
    char folder[161];
    ciuki_library_folder(path,folder,sizeof(folder));
    unsigned n=strlen(folder);uint8_t payload[240];
    if(!surface || !surface->window || launch_request || n>sizeof(payload)-13-1) { ciuki_chrome_status(_("A new window is still opening. Try again."));return; }
    desk_put32(payload,5);memcpy(payload+4,"files",5);desk_put32(payload+9,n);memcpy(payload+13,folder,n);
    launch_request=du3_request(&surface->connection,DESK_V3_LAUNCH,surface->window,surface->generation,payload,13+n,-1);
    ciuki_chrome_status(launch_request?_("Opening the folder in Files..."):_("Unable to request Files."));
}
/* a download ends: keep it in the list (shared with the other windows through the profile file) */
struct download_entry { char name[CIUKI_LIBRARY_TITLE],path[CIUKI_LIBRARY_URL];uint64_t bytes,when;int state; };
static void download_add(struct ciuki_download_log *log,const void *context)
{
    const struct download_entry *e=context;
    ciuki_download_log_add(log,e->name,e->path,e->bytes,e->when,e->state);
}
static void download_record(const char *name,const char *path,size_t bytes,int state)
{
    struct download_entry e={.bytes=bytes,.state=state};
    time_t now=time(NULL);
    e.when=now>0?(uint64_t)now:0;
    snprintf(e.name,sizeof(e.name),"%s",name?name:"");snprintf(e.path,sizeof(e.path),"%s",path?path:"");
    if(!downloads_edit(download_add,&e))ciuki_chrome_status(_("Unable to keep the download list; it stays in memory."));
    if(library && library->page==CIUKI_LIB_DOWNLOADS)library_reload(0,false);
}
static void download_forget(struct ciuki_download_log *log,const void *context)
{
    const struct ciuki_library_row *row=context;
    for(unsigned i=0;i<log->count;i++) {
        const struct ciuki_library_row *r=&log->row[i];
        if(r->when==row->when && r->state==row->state && !strcmp(r->title,row->title) && !strcmp(r->url,row->url)) { ciuki_download_log_remove(log,i);break; }
    }
}
static void download_clear(struct ciuki_download_log *log,const void *context)
{ (void)context;ciuki_download_log_clear(log); }
static void download_cancel(struct gui_download_window *d);
/* Delete the saved file of a download (after the user confirmed, or the policy did not ask) and take it off the
 * list. The file goes to the Recycle Bin like Explorer's Delete (recycle.h: the system service, its policy and its
 * records) and records an Undo level in the shell's journal, so Files' Edit > Undo brings it back, or is deleted for
 * good (\a flags CIUKI_RECYCLE_PERMANENT, Shift+Delete; also a removable drive or a bin switched off; that clears the
 * journal, as in Files). A file that is already gone only leaves the list; anything that is not a regular file is not
 * touched; a file the bin may not hold stays with its entry. */
static void download_delete_file(const struct ciuki_library_row *row,unsigned select,unsigned flags)
{
    int recycled=0,journaled=0;
    int error=-ciuki_recycle_delete_undo(row->url,flags,&recycled,&journaled);
    if(error) {
        ciuki_log_line("[netsurf] download event=delete-error errno=%d",error);
        ciuki_chrome_status(error==EBUSY?_("Another file operation is in progress. Try again in a moment."):
                            error==EFBIG?_("The file is too large for the Recycle Bin. Hold Shift while you delete to remove it permanently."):
                            error==ENAMETOOLONG?_("The path is too long for the Recycle Bin. Hold Shift while you delete to remove it permanently."):
                            _("Unable to delete the file."));
    } else {
        ciuki_log_line("[netsurf] download event=delete recycled=%d undo=%d",recycled,journaled);
        if(!downloads_edit(download_forget,row))ciuki_chrome_status(_("Unable to keep the download list; it stays in memory."));
        else ciuki_chrome_status(recycled?_("File sent to the Recycle Bin."):_("File deleted."));
    }
    library_reload(select,false);
}
/* Live rows refresh while the Downloads page is open (at most four times a second). */
static void downloads_changed(bool force)
{
    static uint64_t last;
    struct timespec clock;uint64_t now=0;
    if(!library || library->page!=CIUKI_LIB_DOWNLOADS)return;
    if(!clock_gettime(CLOCK_MONOTONIC,&clock))now=(uint64_t)clock.tv_sec*1000u+clock.tv_nsec/1000000u;
    if(!force && now-last<250u)return;
    last=now;
    int key=-1;
    int row=ciuki_chrome_ui_library_row(&ui);
    if(row>=0 && (unsigned)row<library->count && ciuki_download_live(library->row[row].state))key=library->row[row].key;
    library_reload((unsigned)(row<0?0:row),false);
    if(key>=0)for(unsigned i=0;i<library->count;i++)if(ciuki_download_live(library->row[i].state) && library->row[i].key==key) { library_reload(i,false);break; }
}
/* Move a bookmark (\a from, a row of the panel) beside or into \a to (a folder: inside it, last; an address:
 * just before it; NULL: the top level, last). Used by Paste and by a drop. */
static void bookmark_move_to(const struct ciuki_library_row *from,const struct ciuki_library_row *to)
{
    struct bookmark_op *op=&library_op;
    memset(op,0,sizeof(*op));
    op->row=*from;
    if(to) {
        if(to->key==from->key) { ciuki_chrome_status(_("The bookmark is already there."));return; }
        op->has_target=1;op->target=*to;op->where=to->folder?HOTLIST_MOVE_INTO:HOTLIST_MOVE_BEFORE;
    } else op->where=HOTLIST_MOVE_INTO;
    op->refused=_("A folder cannot be moved into itself.");
    library_cut_set=false;library_chosen=false;
    ciuki_chrome_ui_library_set_cut(&ui,library,0);
    bookmark_run(bookmark_op_move,op,_("Bookmark moved."),0);
}
static void library_act(int id)
{
    if(!library)return;
    int index=ciuki_chrome_ui_library_row(&ui);
    struct ciuki_library_row row;
    memset(&row,0,sizeof(row));
    if(id==LIB_CLEAR) { (void)downloads_edit(download_clear,NULL);library_reload(0,false);return; }
    if(index>=0 && (unsigned)index<library->count)row=library->row[index];
    else if(id!=LIB_ADD && id!=LIB_NEW_FOLDER && id!=LIB_PASTE && id!=LIB_SORT_NAME && id!=LIB_SORT_ADDRESS)return;
    enum ciuki_library_page page=library->page;
    bool chosen=library_chosen && index>=0;   /* the user selected that row */
    struct bookmark_op *op=&library_op;
    if(id==LIB_OPEN && page==CIUKI_LIB_DOWNLOADS) {
        if(row.state!=CIUKI_DL_SAVED || !row.url[0] || strlen(row.url)>=sizeof(saved_download)) { ciuki_chrome_status(_("That download was not saved, or its path cannot be opened."));return; }
        library_close();
        strcpy(saved_download,row.url);
        if(open_download(0))saved_download[0]=0;
    } else if(id==LIB_OPEN) {
        if(row.folder || !row.url[0])return;
        library_close();navigate(row.url);
    } else if(id==LIB_OPEN_TAB && page!=CIUKI_LIB_DOWNLOADS) {
        if(row.folder || !row.url[0])return;
        library_close();tab_new(row.url);
    } else if(id==LIB_FOLDER && page==CIUKI_LIB_DOWNLOADS) {
        if(!row.url[0]) { ciuki_chrome_status(_("That download was not saved."));return; }
        library_close();show_folder(row.url);
    } else if(id==LIB_ADD && page==CIUKI_LIB_BOOKMARKS) {
        /* the page of the active tab goes into the folder of the selected row (the selected folder itself) */
        struct ciuki_tab *t=&tabs.tab[tabs.active];
        nsurl *shown=shown_url();
        const char *address=shown?nsurl_access(shown):t->url;
        if(blank_address(address)) { ciuki_chrome_status(_("There is no page to bookmark in this tab."));return; }
        memset(op,0,sizeof(*op));
        snprintf(op->row.url,sizeof(op->row.url),"%s",address);snprintf(op->row.title,sizeof(op->row.title),"%s",t->title);
        /* a selected page: the new one goes right after it; a selected folder: inside it; nothing selected: the top level */
        op->parent=chosen?(row.folder?row.key:row.parent):-1;
        if(chosen && !row.folder) { op->has_target=1;op->target=row; }
        library_chosen=false;
        bookmark_run(bookmark_op_add,op,_("Bookmark saved."),op->has_target?(unsigned)index+1:0);   /* the new row is the next one */
    } else if(id==LIB_NEW_FOLDER && page==CIUKI_LIB_BOOKMARKS) {
        memset(op,0,sizeof(*op));
        op->parent=chosen?(row.folder?row.key:row.parent):-1;
        if(chosen && !row.folder) { op->has_target=1;op->target=row; }     /* right after the selected page */
        du_input_box(&ui,LIB_NAME_DIALOG,_("New folder"),_("Folder name:"),_("New folder"));
    } else if(id==LIB_CUT && page==CIUKI_LIB_BOOKMARKS) {
        library_cut=row;library_cut_set=true;
        ciuki_chrome_ui_library_set_cut(&ui,library,1);
        char message[CIUKI_LIBRARY_TITLE+96];
        snprintf(message,sizeof(message),_("\"%s\" is cut. Select where it goes and press Paste."),row.title);
        ciuki_chrome_status(message);
    } else if(id==LIB_PASTE && page==CIUKI_LIB_BOOKMARKS) {
        if(!library_cut_set)return;
        bookmark_move_to(&library_cut,chosen?&row:NULL);
    } else if((id==LIB_SORT_NAME || id==LIB_SORT_ADDRESS) && page==CIUKI_LIB_BOOKMARKS) {
        /* the folder the selected row is, or is in; the top level when the user selected nothing */
        int field=id==LIB_SORT_ADDRESS;
        library_sort_descending=field==library_sort_field?!library_sort_descending:false;library_sort_field=field;
        memset(op,0,sizeof(*op));
        if(chosen) { op->row=row;op->parent=row.folder?row.key:row.parent; }
        else op->parent=-1;
        op->sort_field=field;op->sort_descending=library_sort_descending;
        library_chosen=false;
        bookmark_run(bookmark_op_sort,op,field?(library_sort_descending?_("Sorted by address, Z to A."):_("Sorted by address.")):
                                                (library_sort_descending?_("Sorted by name, Z to A."):_("Sorted by name.")),0);
    } else if(id==LIB_DELETE_FILE && page==CIUKI_LIB_DOWNLOADS) {
        if(row.state!=CIUKI_DL_SAVED || !row.url[0]) { ciuki_chrome_status(_("That download was not saved."));return; }
        library_delete=row;library_delete_flags=library_permanent?CIUKI_RECYCLE_PERMANENT:0;
        int recycle=0,confirm=1;
        if(ciuki_recycle_plan(row.url,library_delete_flags,&recycle,&confirm))ciuki_chrome_status(_("Unable to delete the file."));
        else if(!confirm)download_delete_file(&row,(unsigned)index,library_delete_flags);   /* the policy does not ask (Recycle Bin Properties) */
        else {
            /* the bin is reversible: Delete is the default answer, as Explorer's Yes; a delete for good defaults to Cancel */
            const char *const choices[]={_("Delete"),_("Cancel")};
            char message[CIUKI_LIBRARY_URL+CIUKI_LIBRARY_TITLE+120];
            snprintf(message,sizeof(message),recycle?_("Send the file \"%s\" to the Recycle Bin?"):_("Delete the file \"%s\"? It cannot be restored."),row.url);
            du_message(&ui,LIB_DELETE_DIALOG,recycle?_("Delete file"):_("Delete file permanently"),message,DU_DLG_ICON_QUESTION,choices,2,recycle?0:1,1);
        }
    } else if(id==LIB_RENAME && page==CIUKI_LIB_BOOKMARKS) {
        memset(op,0,sizeof(*op));op->row=row;op->rename=1;
        du_input_box(&ui,LIB_NAME_DIALOG,row.folder?_("Rename folder"):_("Rename bookmark"),_("Name:"),row.title);
    } else if(id==LIB_REMOVE) {
        if(page==CIUKI_LIB_BOOKMARKS) {
            memset(op,0,sizeof(*op));op->row=row;
            if(row.folder) {
                const char *const choices[]={_("Remove"),_("Cancel")};
                char message[CIUKI_LIBRARY_TITLE+160];
                snprintf(message,sizeof(message),_("Remove the folder \"%s\" and every bookmark in it?"),row.title);
                du_message(&ui,LIB_CONFIRM_DIALOG,_("Remove folder"),message,DU_DLG_ICON_QUESTION,choices,2,1,1);
                return;
            }
            library_chosen=false;     /* the row that is selected next is the panel's choice */
            bookmark_run(bookmark_op_delete,op,_("Bookmark removed."),(unsigned)index);
            return;
        } else if(page==CIUKI_LIB_HISTORY) {
            if(!profile_ready || ciuki_profile_history_forget(row.url))ciuki_chrome_status(_("Unable to save history; the previous file was kept."));
            else ciuki_chrome_status(_("Page forgotten."));
        } else if(ciuki_download_live(row.state)) {
            struct gui_download_window *d=row.key>=0 && row.key<4?downloads[row.key]:NULL;
            if(d)download_cancel(d);
        } else if(!downloads_edit(download_forget,&row))ciuki_chrome_status(_("Unable to keep the download list; it stays in memory."));
        library_reload((unsigned)index,false);
    }
}
/* the answers of the dialogs the panel opens (the panel is the current dialog again when they arrive) */
static void library_dialog_result(const struct du_event *e)
{
    struct bookmark_op *op=&library_op;
    const char *text=e->text?e->text:"";
    unsigned select=library?(unsigned)(ciuki_chrome_ui_library_row(&ui)<0?0:ciuki_chrome_ui_library_row(&ui)):0;
    if(!library)return;
    if(e->id==LIB_NAME_DIALOG && e->index==0 && text[0]) {
        snprintf(op->text,sizeof(op->text),"%s",text);
        if(op->rename)bookmark_run(bookmark_op_rename,op,_("Bookmark renamed."),select);
        else { library_chosen=false;bookmark_run(bookmark_op_folder,op,_("Folder created."),op->has_target?select+1:0); }
    } else if(e->id==LIB_CONFIRM_DIALOG && e->index==0) { library_chosen=false;bookmark_run(bookmark_op_delete,op,_("Folder removed."),select); }
    else if(e->id==LIB_DELETE_DIALOG && e->index==0)download_delete_file(&library_delete,select,library_delete_flags);
    else library_reload(select,false);
}
/* A bookmark row dragged onto another: onto a folder it goes inside, onto an address it goes just before it,
 * onto empty space it goes to the top level. */
static void library_drag(const struct du_event *e)
{
    if(!library || library->page!=CIUKI_LIB_BOOKMARKS)return;
    if(e->key==DU_DRAG_DROP) {
        int from=library_drag_row;library_drag_row=-1;
        if(from<0 || (unsigned)from>=library->count)return;
        if(e->index>=0 && (unsigned)e->index>=library->count)return;
        if(e->index==from)return;                       /* dropped where it was picked up */
        struct ciuki_library_row source=library->row[from];
        if(e->index<0)bookmark_move_to(&source,NULL);
        else { struct ciuki_library_row target=library->row[e->index];bookmark_move_to(&source,&target); }
    } else if(e->key==1 && e->index>=0 && (unsigned)e->index<library->count)library_drag_row=e->index;
}
static void library_changed(struct du_ui *u,const struct du_event *e,void *unused)
{
    (void)u;(void)unused;
    if(!library)return;
    if(e->id==LIB_TABS && e->type==DU_EV_SELECT && e->index>=0 && e->index<CIUKI_LIB_PAGES) {
        library->page=(enum ciuki_library_page)e->index;library_chosen=false;library_reload(0,true);
    } else if(e->id==LIB_SEARCH && e->type==DU_EV_CHANGE) { library_chosen=false;library_reload(0,false); }
    else if(e->id==LIB_LIST && e->type==DU_EV_OPEN)library_act(LIB_OPEN);
    else if(e->id==LIB_LIST && e->type==DU_EV_SELECT) { library_chosen=true;ciuki_chrome_ui_library_sync(&ui,library); }
    else if(e->id==LIB_LIST && e->type==DU_EV_CHANGE)ciuki_chrome_ui_library_sync(&ui,library);
    else if(e->id==LIB_LIST && e->type==DU_EV_SORT && library->page==CIUKI_LIB_BOOKMARKS)library_act(e->index==1?LIB_SORT_ADDRESS:LIB_SORT_NAME);
    else if(e->id==LIB_LIST && e->type==DU_EV_DRAG)library_drag(e);
    else if(e->type==DU_EV_ACTIVATE && ((e->id>=LIB_OPEN && e->id<=LIB_FOLDER) || (e->id>=LIB_ADD && e->id<=LIB_RENAME) ||
            (e->id>=LIB_CUT && e->id<=LIB_DELETE_FILE)))library_act(e->id);
}
static int library_key(struct du_ui *u,unsigned code)
{
    int focus=ciuki_chrome_ui_library_focus(u);
    if(library && focus==LIB_LIST && (u->modifiers&DU_CTRL) && !(u->modifiers&(DU_ALT|DU_SHIFT)) && library->page==CIUKI_LIB_BOOKMARKS) {
        if(code==0x2d) { library_act(LIB_CUT);return 1; }    /* Ctrl+X (scan code) */
        if(code==0x2f) { library_act(LIB_PASTE);return 1; }  /* Ctrl+V */
    }
    if(!library || (u->modifiers&(DU_ALT|DU_CTRL)))return 0;
    if(code==DU_KEY_DELETE && focus==LIB_LIST && (u->modifiers&DU_SHIFT) && library->page==CIUKI_LIB_DOWNLOADS) { library_permanent=true;library_act(LIB_DELETE_FILE);library_permanent=false;return 1; }
    if(code==DU_KEY_ENTER && (focus==LIB_SEARCH || focus==LIB_LIST)) { library_act(LIB_OPEN);return 1; }
    if(code==DU_KEY_DELETE && focus==LIB_LIST) { library_act(LIB_REMOVE);return 1; }
    if(code==DU_KEY_F2 && focus==LIB_LIST && library->page==CIUKI_LIB_BOOKMARKS) { library_act(LIB_RENAME);return 1; }
    if(code==DU_KEY_DOWN && focus==LIB_SEARCH && ciuki_chrome_ui_library_row(u)>=0) { ciuki_chrome_ui_library_focus_list(u);return 1; }
    return 0;
}
#include "context_actions.inc"   /* fx-nsresponsive */
static void event_body(struct du_ui *u,const struct du_event *e,void *unused);
static void event(struct du_ui *u,const struct du_event *e,void *unused)
{ chrome_depth++;event_body(u,e,unused);chrome_depth--; }
static void event_body(struct du_ui *u,const struct du_event *e,void *unused)
{
    (void)unused;
    if(automatic_event(u,e))return;
    if(e->type==DU_EV_ACTIVATE && ciuki_context_id(e->id)) { context_activate(e->id);return; }
    /* fx-browser2-ui: tab strip, address suggestions */
    if(e->id==TABS && e->type==DU_EV_SELECT) { tab_switch((unsigned)e->index);return; }
    if(e->id==TABS && e->type==DU_EV_CANCEL && e->index>=0) { tab_close((unsigned)e->index);return; }
    if(e->id==LIBRARY && e->type==DU_EV_ACTIVATE) { library_open(CIUKI_LIB_BOOKMARKS);return; }
    if(e->type==DU_EV_DIALOG && e->id==LIBRARY_DIALOG) { library_close();return; }
    if(e->type==DU_EV_DIALOG && (e->id==LIB_NAME_DIALOG || e->id==LIB_CONFIRM_DIALOG || e->id==LIB_DELETE_DIALOG)) { library_dialog_result(e);return; }
    if(e->id==NEW_TAB && e->type==DU_EV_ACTIVATE) { tab_new(NULL);return; }
    if(e->id==URL && e->type==DU_EV_CHANGE && e->index!=1) { address_changed();return; }
    if(e->id==URL && e->type==DU_EV_SELECT) {
        const char *address=ciuki_chrome_ui_suggestion_url((unsigned)e->index);
        u->focus=-1;toolbar_keys=false;if(address[0])navigate(address);return;
    }
    if(cp_ui_event(&printing,u,e)) { fbtk_request_redraw(fbtk);return; }
    if(e->type==DU_EV_ACTIVATE || e->type==DU_EV_COMMIT) {
        if(e->id==URL) { u->focus=-1;toolbar_keys=false;navigate(du_get(u,URL)->text); }
        else if(e->id==PICTURE_WALLPAPER)wallpaper_activate();
        else action(e->id);
    } else if(e->type==DU_EV_DIALOG && (e->id==PROXY_USER || e->id==PROXY_PASSWORD)) {
        const char *text=e->text ? e->text : "";
        char value[96];size_t length=strlen(text);
        bool accepted=e->index==0 && length<sizeof(value);
        if(accepted)memcpy(value,text,length+1);else value[0]=0;
        memset(u->dialog.text,0,sizeof(u->dialog.text));
        if(u->dialog.count>2)memset(u->dialog.items[2].text,0,sizeof(u->dialog.items[2].text));
        du_dialog_close(u);
        if(accepted && e->id==PROXY_USER && value[0]) {
            strcpy(proxy_user,value);proxy_prompt=PROXY_PASSWORD;
            du_input_box(u,PROXY_PASSWORD,_("Proxy authentication"),_("Proxy password:"),"");
        } else {
            if(accepted && e->id==PROXY_PASSWORD) {
                struct cp_internet_options *next=malloc(sizeof(*next));
                if(!next) {ciuki_chrome_status(_("Insufficient memory for proxy credentials."));proxy_prompt=0;memset(proxy_user,0,sizeof(proxy_user));memset(value,0,sizeof(value));return;}
                *next=browser_internet;
                strcpy(next->proxy_user,proxy_user);strcpy(next->proxy_password,value);
                char path[600];snprintf(path,sizeof(path),"%s/Proxy.cfg",profile_path);
                if(internet_valid(next) && !internet_save(path,next)) {
                    browser_internet=*next;
                    ciuki_chrome_status(_("Proxy credentials saved. Retry the page to continue."));
                } else ciuki_chrome_status(_("Unable to save proxy credentials."));
                volatile unsigned char *secret=(void *)next;for(size_t i=0;i<sizeof(*next);i++)secret[i]=0;free(next);
            }
            proxy_prompt=0;memset(proxy_user,0,sizeof(proxy_user));
        }
        memset(value,0,sizeof(value));fbtk_request_redraw(fbtk);
    } else if(e->type==DU_EV_DIALOG && e->id==DOWNLOAD_PROGRESS) {
        struct gui_download_window *d=progress_download;progress_download=NULL;
        du_dialog_close(u);
        if(d)download_cancel(d);
    } else if(e->type==DU_EV_DIALOG && e->id==SAVE_DOWNLOAD) {
        struct gui_download_window *d=saving_download;saving_download=NULL;
        /* deskui closes and clears the dialog before emitting its result. */
        const char *path=e->text ? e->text : "";
        if(d && e->index==0 && path[0]) {
            char native[sizeof(d->destination)];
            d->task=file_dialog_path(path,native,sizeof(native)) ? NULL : ciuki_download_task_start_checked(&d->store,native,download_confirm_on_worker);
            if(!d->task) {
                ciuki_log_line("[netsurf] download event=save-error errno=%d",errno);
                ciuki_chrome_status(_("Unable to start saving the download. Choose another location."));
            } else {
                strcpy(d->destination,native);d->save_task=true;
                ciuki_chrome_status(_("Saving download..."));
                (void)framebuffer_schedule(10,download_tick,NULL);
            }
        } else if(d) {
            ciuki_chrome_status(_("Download canceled."));
            download_record(d->store.name,"",d->store.bytes,CIUKI_DL_CANCELLED);download_release(d);
            ciuki_log_line("[netsurf] download event=cancel phase=save");
        }
        du_dialog_close(u);fbtk_request_redraw(fbtk);
    } else if(e->type==DU_EV_DIALOG && e->id==SAVED_DOWNLOAD) {
        if(e->index==0 || e->index==1)open_download(e->index==1);
        du_dialog_close(u);saved_download[0]=0;fbtk_request_redraw(fbtk);
    } else if(e->type==DU_EV_DIALOG && (e->id==OPEN || e->id==FILE_PICKER)) {
        char path[DU_TEXT_MAX];
        if(e->index==0 && e->text && !file_dialog_path(e->text,path,sizeof(path))) {
            if(e->id==FILE_PICKER && file_window && file_gadget)
                browser_window_set_gadget_filename(file_window->bw,file_gadget,path);
            else {
                nsurl *url=NULL;
                if(netsurf_path_to_nsurl(path,&url)==NSERROR_OK) { navigate(nsurl_access(url));nsurl_unref(url); }
            }
        }
        du_dialog_close(u);file_window=NULL;file_gadget=NULL;fbtk_request_redraw(fbtk);
    } else if(e->type==DU_EV_DIALOG) { du_dialog_close(u);fbtk_request_redraw(fbtk); }
}
/* fx-browser2-ui: the tab strip is always shown; ciuki_chrome_ui_* place the controls */
static void layout(void)
{
    ciuki_chrome_ui_layout(&ui,surface->current.info.width,surface->current.info.height,1,
        du_get(&ui,POPUP_ALLOW)&&blocked_window.url!=NULL);
}
void ciuki_chrome_init(struct ciuki_browser_surface *s)
{
    /* fx-nsresponsive round 4: the bands painted so far, between slices. */
    ciuki_turn_present=ciuki_chrome_present;
    content_cursor=DESK_CURSOR_ARROW;
    surface=s;active=status_dirty=true;toolbar_keys=false;input_records=0;
    du_init(&ui,s->current.back,s->current.info.width,s->current.info.height);
    ui.event=event;
    ciuki_chrome_ui_build(&ui);
    du_get(&ui,POPUP_ALLOW)->hidden=blocked_window.url==NULL;
    if(!tabs.count)ciuki_tabs_init(&tabs,NULL);
    ciuki_chrome_ui_set_tabs(&ui,&tabs);
    layout();
    (void)framebuffer_schedule(1000,tabs_tick,NULL);   /* fx-browser2-ui: the memory of the tabs */
}
void ciuki_chrome_resize(void)
{
    /* The surface may already have unmapped the old canvas. Its popup
     * underlay must be discarded rather than restored into that canvas. */
    free(wallpaper_underlay);wallpaper_underlay=NULL;du_menu_close(&ui);wallpaper_release();
    if(!active)return;
    du_resize(&ui,surface->current.back,surface->current.info.width,surface->current.info.height);layout();
    status_dirty=true;
}
static void chrome_cursor(void)
{
    if(!active)return;
    int chrome=ui.dialog.kind || ui.popup || ui.capture>=0 || ui.mouse_y<CIUKI_BROWSER_TOP ||
        ui.mouse_y>=(int)surface->current.info.height-CIUKI_BROWSER_STATUS;
    unsigned shape=chrome ? du_cursor_at(&ui) : content_cursor;
    if(!chrome && loading && shape==DESK_CURSOR_ARROW)shape=DESK_CURSOR_ARROW_BUSY;
    (void)ciuki_browser_cursor(surface,shape);
}
void ciuki_chrome_pointer(unsigned shape)
{ content_cursor=ciuki_pointer_shape(shape);chrome_cursor(); }
static bool profile_page(nsurl *url)
{
    if(!profile_ready || !url || nsurl_get_scheme_type(url)!=NSURL_SCHEME_FILE)return false;
    char *path=NULL;bool matches=false;
    if(netsurf_nsurl_to_path(url,&path)==NSERROR_OK) {
        matches=!strcmp(path,ciuki_profile_path("Bookmarks.html")) || !strcmp(path,ciuki_profile_path("History.html"));
        free(path);
    }
    return matches;
}
/* Browser area round 4 (lead decision 2026-11-20): another window's change
 * is found and read by a check on a thread of its own (profile.c
 * ciuki_profile_refresh_async: change token, clear marker, the profile lock,
 * History.html). The UI thread adopts the result and re-reads the bookmarks
 * only when Bookmarks.html itself changed: the hotlist is NetSurf core state
 * (desktop/hotlist.c over libdom and the treeview) of the UI thread. The file
 * is replaced by rename (profile.c replace), so it is read whole, old or new,
 * without the lock. Before this round the UI thread took the lock, re-read
 * both files and rebuilt the history list one second after every change,
 * this window's own saves included. */
static uint64_t profile_clock_us(void)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u;
}
/* Browser area round 5 (lead decision 2026-11-20): the bookmarks another
 * window replaced were read and parsed on the check's thread (profile.c,
 * bookmark_records.h); the UI thread only builds the hotlist from the
 * records (patch 0068 ciuki_hotlist_init_records: the same tree
 * hotlist_load builds from the file). A file not in NetSurf's own format,
 * or records the hotlist refuses, are read here as before. */
static void bookmarks_reload_parsed(void)
{
    struct ciuki_bookmark_list list;
    int parsed=ciuki_profile_bookmarks_take(&list);
    if(hotlist_ready)hotlist_fini();
    hotlist_ready=parsed && ciuki_hotlist_init_records(list.records,list.count,NULL)==NSERROR_OK;
    ciuki_bookmarks_free(&list);
    if(!hotlist_ready) {
        ciuki_profile_bookmarks_fallback();
        hotlist_ready=hotlist_init(ciuki_profile_path("Bookmarks.html"),NULL)==NSERROR_OK;
    }
    bookmarks=0;
    if(hotlist_ready)(void)hotlist_iterate(NULL,NULL,count_bookmark,NULL);
}
static void profile_poll(void)
{
    static time_t checked;
    if(profile_ready && ciuki_profile_history_poll()<0)
        ciuki_chrome_status(_("Unable to record this page in history."));
    unsigned changes=0;
    uint64_t t0=profile_clock_us();
    if(profile_ready && ciuki_profile_refresh_poll(&changes)>0 && changes) {
        if(changes&CIUKI_PROFILE_BOOKMARKS_CHANGED)bookmarks_reload_parsed();
        struct browser_window *bw=browser();nsurl *url=bw?browser_window_access_url(bw):NULL;
        if(profile_page(url))browser_window_reload(bw,true);
        uint64_t t1=profile_clock_us();
        if(t0 && t1>=t0)ciuki_profile_refresh_ui_time(t1-t0);
    }
    time_t now=time(NULL);
    bool polling=active;
#ifdef CIUKI_HOST
    /* browser area round 5: the host twin has no chrome; its test of
     * another window's change runs the poll (test_responsive.py) */
    if(getenv("CIUKI_NETSURF_PROFILE_POLL"))polling=true;
#endif
    if(!polling || !profile_ready || now==checked)return;
    /* a save or check still running: look again next second, without waiting */
    if(ciuki_profile_history_busy())return;
    checked=now;
    (void)ciuki_profile_refresh_async();
}
static void profile_tick_body(void *unused);
static void profile_tick(void *unused)
{ chrome_depth++;profile_tick_body(unused);chrome_depth--; }
static void profile_tick_body(void *unused)
{
    (void)unused;
    if(!profile_ready)return;
    profile_poll();
    (void)framebuffer_schedule(1000,profile_tick,NULL);
}
/* fx-bc-nw5: commands from other window processes and window.name changes. */
static void window_poll(void)
{
    struct browser_window *bw=browser();if(!bw || !profile_ready)return;
    char kind[16],argument[32];
    for(unsigned i=0;i<8 && ciuki_window_receive(profile_path,kind,argument)==1;i++) {
        if(!strcmp(kind,"navigate")) {
            char address[64];nsurl *url=NULL;snprintf(address,sizeof(address),"about:ciuki-window/%s",argument);
            if(nsurl_create(address,&url)==NSERROR_OK) { (void)ciuki_chrome_handoff(bw,url);nsurl_unref(url); }
        } else if(!strcmp(kind,"close") && own_window.script) {
            if(surface)ciuki_browser_mark_closed(surface,"script-close",0);
        } else if(!strcmp(kind,"focus") && surface && surface->ready)
            (void)du3_window_order(&surface->connection,surface->window,surface->generation,DESK_V3_ORDER_Z,DESK_V3_ORDER_TOP,0,0,0);
    }
    const char *name=NULL;browser_window_get_name(bw,&name);if(!name)name="";
    if((strcmp(name,own_window.name) || !window_registered) && ciuki_window_name_valid(name)) {
        snprintf(own_window.name,sizeof(own_window.name),"%s",name);window_register();
    }
}
static void window_tick_body(void *unused);
static void window_tick(void *unused)
{ chrome_depth++;window_tick_body(unused);chrome_depth--; }
static void window_tick_body(void *unused)
{
    (void)unused;
    if(!profile_ready)return;
    window_poll();
    (void)framebuffer_schedule(250,window_tick,NULL);
}
static void chrome_caret_tick(void)
{
    if(active) {
        uint64_t now=caret_now();du_tick(&ui,now);
        if(du_caret_step(now,ui.input_blink_ms,content_caret_active(),&content_caret_on,&content_caret_next) && content_caret_redraw)
            content_caret_redraw(content_caret_ctx);
    }
}
static void chrome_strips(void);
static void chrome_render_body(void);
void ciuki_chrome_render(void)
{ chrome_depth++;chrome_render_body();chrome_depth--; }
static void chrome_render_body(void)
{
    chrome_caret_tick();
    tab_restore_scroll();
    profile_poll();
    if(ciuki_browser_chromeless()) {
        if(ciuki_browser_embedded() && active) {
            cp_ui_poll(&printing,&ui);
            if(ui.dialog.kind) {
                chrome_ui_render();
                ciuki_browser_damage(surface,(nsfb_bbox_t){0,0,ui.canvas.width,ui.canvas.height});
            }
        }
        if(surface)(void)ciuki_browser_cursor(surface,content_cursor);
        return;
    }
    if(active)cp_ui_poll(&printing,&ui);
    proxy_dialog();
    downloads_poll();
    chrome_cursor(); /* also retry a refused cursor send on an otherwise idle UI turn */
    chrome_strips();
}
/* The toolbar, tab strip, popups and status bar when they changed; the page
 * pixels below stay as the framebuffer painted them. */
static void chrome_strips(void)
{
    if(!active || (!ui.dirty && !status_dirty))return;
    struct browser_window *bw=browser();
    du_get(&ui,BACK)->disabled=!bw || !browser_window_back_available(bw);
    du_get(&ui,FORWARD)->disabled=!bw || !browser_window_forward_available(bw);
    du_get(&ui,RELOAD)->disabled=!bw || loading;du_get(&ui,STOP)->disabled=!bw || !loading;
    if(ui.popup) {
        wallpaper_restore();ui.canvas.clip=(struct du_rect){0,0,ui.canvas.width,ui.canvas.height};
        du_draw_menus(&ui);ui.dirty=0;ui.update_count=0;return;
    }
    struct du_rect changed=ui.invalid;int partial=ui.dirty==3 && ui.update_count>0;
    if(ui.dialog.kind) {
        chrome_ui_render();ciuki_browser_damage(surface,(nsfb_bbox_t){0,0,ui.canvas.width,ui.canvas.height});status_dirty=false;return;
    }
    /* Render only chrome strips, preserving the framebuffer's owned content.
     * du_render repaints ui.updates, not ui.invalid: a full repaint (dirty 1)
     * must discard the regions a former du_invalidate left there (the tab
     * strip alone, after tab_show), or the toolbar is never painted until a
     * resize; a partial one must not repaint over the page. */
    if(ui.dirty) {
        struct du_rect strip={0,0,ui.canvas.width,CIUKI_BROWSER_TOP},r=strip;
        unsigned n=0;
        if(partial) {
            r=du_intersection(changed,strip);
            for(unsigned i=0;i<ui.update_count;i++) {
                struct du_rect q=du_intersection(ui.updates[i],strip);
                if(q.w>0 && q.h>0)ui.updates[n++]=q;
            }
        } else ui.updates[n++]=strip;
        ui.update_count=n;ui.dirty=3;ui.invalid=r;
        if(n) {
            chrome_ui_render();
            ciuki_browser_damage(surface,(nsfb_bbox_t){r.x,r.y,r.x+r.w,r.y+r.h});
        } else ui.dirty=0;
    }
    if(status_dirty) {
        struct du_rect st={0,ui.canvas.height-CIUKI_BROWSER_STATUS,ui.canvas.width,CIUKI_BROWSER_STATUS};
        ui.updates[0]=st;ui.update_count=1;ui.dirty=3;ui.invalid=st;chrome_ui_render();
        ciuki_browser_damage(surface,(nsfb_bbox_t){st.x,st.y,st.x+st.w,st.y+st.h});status_dirty=false;
    }
}
/* fx-nsperf: libnsfb updates only collect damage (surface.c). The frame
 * drawn in a main-loop turn is presented at its end, before the scheduler
 * can run a long layout; while input is still queued (several wheel
 * detents) the next turns draw first and one present covers them all. */
void ciuki_chrome_present(void)
{ if(active && surface && !surface->count)ciuki_browser_present(surface); }
void ciuki_chrome_status(const char *text)
{ if(active) { du_set_text(du_get(&ui,STATUS),text?text:"");status_dirty=true; } }
/* The URL the core last displayed: for its internal query pages this is the
 * site being loaded (the core's loading parameters), not the about: page. */
void ciuki_chrome_url(struct gui_window *window,nsurl *url)
{
    int at=tab_of(window);
    if(at>=0 && (unsigned)at==tabs.active)ciuki_help_location(url);
    if(url && at>=0) {
        struct ciuki_tab *t=&tabs.tab[at];
        if(t->shown)nsurl_unref(t->shown);
        t->shown=nsurl_ref(url);
        /* a blank tab shows no address */
        ciuki_tabs_update(&tabs,(unsigned)at,blank_address(nsurl_access(url))?"":nsurl_access(url),NULL,NULL);
        if(active)tab_show();
    }
    /* A late loading notification must not overwrite an address being edited;
     * a tab that is not shown does not own the address box. */
    if(active && url && at>=0 && (unsigned)at==tabs.active && !(toolbar_keys && du_focused(&ui)==URL)) {
        du_set_text(du_get(&ui,URL),blank_address(nsurl_access(url))?"":nsurl_access(url));ui.dirty=1;
    }
}
/* browser_window_reload re-fetches the content URL. On the core's internal
 * error pages (about:query/...) that navigation needs the page's form data
 * and browser_window_navigate refuses it (NSERROR_NEED_DATA), so a reload
 * would never retry the site. Navigate to the displayed site URL instead,
 * without a history entry or POST replay: a reload after "not ready" then
 * retries HTTPS with a fresh entropy request. */
void ciuki_chrome_reload(void)
{
    struct browser_window *bw=browser();if(!bw)return;
    nsurl *current=browser_window_access_url(bw);
    nsurl *shown=shown_url();
    if(current && shown && !strncmp(nsurl_access(current),"about:query/",12) && strncmp(nsurl_access(shown),"about:query/",12)) {
        if(browser_window_navigate(bw,shown,NULL,BW_NAVIGATE_NONE,NULL,NULL,NULL)!=NSERROR_OK)ciuki_chrome_status(_("Unable to reload this address."));
        return;
    }
    browser_window_reload(bw,true);
}
void ciuki_chrome_complete(struct gui_window *window)
{
    if(!profile_ready || !window)return;
    struct hlcache_handle *content=browser_window_get_content(window->bw);
    /* READY may have scheduled a layout error that has not broadcast yet. */
    if(!content || content_is_layout_rejected(content))return;
    nsurl *url=browser_window_access_url(window->bw);
    /* Store views are not visits: otherwise a notification reload would
     * save another visit and notify every window again, once per second. */
    if(profile_page(url))return;
    /* Browser area round 3: the save runs on a thread of its own (profile.c);
     * profile_poll adopts it and reports a failure. */
    if(url && (ciuki_profile_visit(nsurl_access(url)) || ciuki_profile_history_save_async()))
        ciuki_chrome_status(_("Unable to record this page in history."));
}
/* f6-18 test profile: gate, fixture anchors and the one-shot page report. */
#include "testmode.inc"
void ciuki_chrome_loading(struct gui_window *window,bool value)
{
    int at=tab_of(window);
    if(at>=0)tabs.tab[at].loading=value;
    if(at<0 || (unsigned)at==tabs.active) { loading=value;if(active)ui.dirty=1;chrome_cursor(); }
    /* a tab loaded again after it was unloaded goes back to where it was scrolled to, once its layout is tall enough */
    if(!value && at>=0 && tabs.tab[at].restore_scroll)tabs.tab[at].restore_by_ms=clock_ms()+CIUKI_TAB_RESTORE_MS;
    if(!value)ciuki_test_page_done();
}
bool ciuki_chrome_busy(void) { return loading; }
void ciuki_chrome_title(struct gui_window *window,const char *title)
{
    int at=tab_of(window);
    /* the core titles an untitled page with its address: a blank tab keeps no title */
    if(at>=0 && title) { ciuki_tabs_update(&tabs,(unsigned)at,NULL,blank_address(title)?"":title,NULL);if(active)tab_show(); }
    /* the desktop window carries the title of the tab shown */
    if(at>=0 && (unsigned)at!=tabs.active)return;
    window_title(title);
}
/* Is \a icon the icon the page being loaded (else the page shown) asks for? The core starts the icon fetch from the page's
 * <link rel="icon"> (or its default location) and delivers it to the window whatever the window shows by then: an icon fetch
 * still running when the user navigates away would put the old page's icon on the new page. The candidates are what
 * browser_window_update_favicon() chooses: the first "icon" and "shortcut icon" links, else /favicon.ico of an http(s) page,
 * else the resource: default. */
static bool icon_of_page(struct browser_window *bw,struct hlcache_handle *icon)
{
    struct hlcache_handle *page=bw->loading_content?bw->loading_content:bw->current_content;
    nsurl *url=hlcache_handle_get_url(icon),*candidate=NULL;
    bool same=false;
    if(!page)return false;
    for(int rel=0;rel<2 && !same;rel++) {
        struct content_rfc5988_link *link=content_find_rfc5988_link(page,rel?corestring_lwc_shortcut_icon:corestring_lwc_icon);
        if(link && link->href)same=nsurl_compare(link->href,url,NSURL_COMPLETE);
    }
    if(!same && nsurl_join(hlcache_handle_get_url(page),"/favicon.ico",&candidate)==NSERROR_OK) {
        same=nsurl_compare(candidate,url,NSURL_COMPLETE);
        nsurl_unref(candidate);candidate=NULL;
    }
    if(!same && nsurl_create("resource:favicon.ico",&candidate)==NSERROR_OK) {
        same=nsurl_compare(candidate,url,NSURL_COMPLETE);
        nsurl_unref(candidate);
    }
    return same;
}
/* The core fetched the page's icon (or, with NULL, starts a navigation): keep it, reduced to 16x16, with the tab that owns the
 * window; the strip shows it before the title, dimmed when the tab is unloaded. The handle is not kept. An icon that the page
 * shown or loading does not name (a fetch of the page before it) is ignored, so the strip never shows the previous page's. */
void ciuki_chrome_icon(struct gui_window *window,struct hlcache_handle *icon)
{
    int at=tab_of(window);
    if(at<0)return;
    struct ciuki_tab *t=&tabs.tab[at];
    struct bitmap *bitmap=icon?content_get_bitmap(icon):NULL;
    const struct gui_bitmap_table *gb=guit->bitmap;
    if(icon && !icon_of_page(window->bw,icon))return;
    if(!bitmap || ciuki_tab_icon_set(t,gb->get_buffer(bitmap),gb->get_width(bitmap),gb->get_height(bitmap),
                                     gb->get_rowstride(bitmap),gb->get_opaque(bitmap)))
        ciuki_tab_icon_clear(t);
    if(active)tab_show();
}
void ciuki_chrome_release(void)
{ if(active)du_pointer_release(&ui); }
bool ciuki_chrome_modal(void) { return active && (ui.dialog.kind || ui.popup); }
static void open_profile_page(const char *name)
{
    const char *path=ciuki_profile_path(name);nsurl *url=NULL;
    if(!strcmp(name,"History.html") && ciuki_profile_history_save()) {
        ciuki_chrome_status(_("Unable to save history; the previous file was kept."));return;
    }
    if(path && netsurf_path_to_nsurl(path,&url)==NSERROR_OK) { navigate(nsurl_access(url));nsurl_unref(url); }
}
static void focus_address(void)
{
    du_focus(&ui,URL);du_caret_restart(&ui);toolbar_keys=true;
    if(content_caret_redraw)content_caret_redraw(content_caret_ctx);
    struct du_widget *edit=du_get(&ui,URL);
    edit->anchor=0;edit->cursor=strlen(edit->text);edit->selection.ns=0;ui.dirty=1;
}
static bool print_key(int code)
{
    if(code!=0x19 || !(ui.modifiers&DU_CTRL))return false;
    if(ui.modifiers&DU_SHIFT)cp_ui_setup(&printing,&ui);
    else if(surface && surface->ready)ciuki_print_document(&printing,&ui,browser());
    return true;
}
void ciuki_chrome_help_print(void)
{
    if(active && surface && surface->ready && !ui.dialog.kind)
        ciuki_print_document(&printing,&ui,browser());
}
/* fx-dlcancel: the keyboard across a command.
 *
 * The kernel queues a key's character as TEXT right after every make (a
 * typematic repeat too, whatever modifier is down: i8042.c key_emit) and the
 * desktop routes both to the window with the focus; the toolkit takes its
 * own text from KEY, the chrome's text fields and the page take it from
 * TEXT. So the command a key runs comes between the key and its character.
 * acc-t23 beta-download-cancel (image 97a4e40b): Ctrl+J opened the Library,
 * the dialog's opening released the toolkit's key table (du_release in
 * dialog.c begin/push) and with it the Ctrl the chord rule below looks at,
 * and the "j" was typed into the Search field the Library opens with; the
 * next progress refresh filtered the live row away, so Down and Delete had
 * no row to cancel. Two rules, as in Windows:
 *
 * The toolkit now retains keyboard state across dialog opening; there is
 * no frontend-specific modifier restoration.
 *
 * - A character belongs to what had the keyboard when its key went down.
 *   TranslateMessage posts WM_CHAR for the window of the WM_KEYDOWN before
 *   that message is dispatched, and a key that TranslateAccelerator or the
 *   dialog manager took as a command is never translated. A key-derived
 *   TEXT (a source 2 event without hardware identity is committed text:
 *   numeric Alt or an inserted character) is delivered only if the page, or the same text field of the
 *   same dialog, has the keyboard now as it had at its make. This
 *   covers what no modifier marks: Space or an access key on a button whose
 *   command opens a dialog with a text field, a menu's access key, a dialog
 *   that opens by itself between a key and its character, Space on a
 *   dialog's Close button reaching the page. The record is the make's and
 *   one character's: the TEXT is the event right after its make, so any
 *   other key event, a pointer press or a RESYNC ends it, and a TEXT that
 *   follows no make is taken where the keyboard is. */
struct keyboard_owner { const struct du_widget *edit;unsigned serial;bool page,menu; };
static struct keyboard_owner text_owner;
static bool text_owner_known;
static const unsigned short modifier_keys[]={DU_KEY_LCTRL,DU_KEY_RCTRL,DU_KEY_LSHIFT,DU_KEY_RSHIFT,DU_KEY_LALT,DU_KEY_RALT};
enum { MODIFIER_KEYS=sizeof(modifier_keys)/sizeof(*modifier_keys) };
static struct keyboard_owner keyboard_owner_now(void)
{
    struct keyboard_owner o={0};
    if(ui.dialog.kind)o.serial=ui.dialog.serial;
    if(ui.popup || ui.menu>=0)o.menu=true;                 /* an open menu takes the keys */
    else if(ui.dialog.kind) {
        if(ui.dialog.focus>=0 && (unsigned)ui.dialog.focus<ui.dialog.count &&
           ui.dialog.items[ui.dialog.focus].kind==DU_EDIT)o.edit=&ui.dialog.items[ui.dialog.focus];
    } else if(ciuki_browser_chromeless() || !toolbar_keys)o.page=true;
    else if(du_focused(&ui)==URL)o.edit=du_get(&ui,URL);
    return o;
}
static bool chrome_input(const struct ciuki_input_event *input);
bool ciuki_chrome_input(const struct ciuki_input_event *input)
{
    if(!active)return false;
    bool key=input->type==CIUKI_INPUT_KEY && input->code>=0 && input->code<=0x200,modifier=false;
    for(unsigned i=0;i<MODIFIER_KEYS;i++)if(key && input->code==modifier_keys[i])modifier=true;
    if(key) {
        text_owner_known=input->value && !modifier;
        if(text_owner_known)text_owner=keyboard_owner_now();
    } else if((input->type==CIUKI_INPUT_BUTTON && input->value) || input->type==CIUKI_INPUT_RESYNC)text_owner_known=false;
    else if(input->type==CIUKI_INPUT_TEXT && !ciuki_input_committed(input->source,input->sequence,input->generation) && text_owner_known) {
        struct keyboard_owner now=keyboard_owner_now();
        text_owner_known=false;
        if(now.edit!=text_owner.edit || now.serial!=text_owner.serial || now.page!=text_owner.page || now.menu!=text_owner.menu)
            return true;        /* the character of a key that was a command, or was another control's */
    }
    return chrome_input(input);
}
static bool chrome_input(const struct ciuki_input_event *input)
{
    if((input->type==CIUKI_INPUT_KEY && input->value) || input->type==CIUKI_INPUT_TEXT ||
       (input->type==CIUKI_INPUT_BUTTON && input->value)) {
        ui.now=caret_now();du_caret_restart(&ui);content_caret_restart();
    }
    if(ciuki_browser_chromeless()) {
        if(ciuki_browser_embedded() && ui.dialog.kind) { du_input(&ui,input);return true; }
        return false;
    }
    struct ciuki_input_event e=*input;
    if(e.type==CIUKI_INPUT_RESYNC) { wallpaper_menu_end();du_menu_close(&ui);wallpaper_release();du_release(&ui);return false; }
    if(ui.popup) {
        du_input(&ui,&e);
        if(!ui.popup) { wallpaper_menu_end();wallpaper_release();fbtk_request_redraw(fbtk); }
        chrome_cursor();return true;
    }
    if(e.type==CIUKI_INPUT_KEY && e.code>=0 && e.code<=0x200) {
        /* Keep toolkit modifiers current even while content owns keyboard. */
        if(e.code==DU_KEY_LCTRL || e.code==DU_KEY_RCTRL || e.code==DU_KEY_LSHIFT || e.code==DU_KEY_RSHIFT || e.code==DU_KEY_LALT || e.code==DU_KEY_RALT) {
            du_input(&ui,&e);return false;
        }
        bool ctrl=ui.modifiers&DU_CTRL,alt=ui.modifiers&DU_ALT;
        if(e.value && !ui.dialog.kind) {
            if(ctrl && (ui.modifiers&DU_SHIFT) && e.code==0x18) {
                browser_internet.work_offline=!browser_internet.work_offline;automatic_choice=0;
                ciuki_chrome_status(browser_internet.work_offline?_("Working Offline. Ctrl+Shift+O returns online."):_("Working Online."));return true;
            }
            if(print_key(e.code))return true;
            /* fx-nsresponsive: Shift+F10 and the Menu key open the page's context menu */
            if(!toolbar_keys && ciuki_context_menu_key(e.code,ui.modifiers)) { (void)context_keyboard();return true; }
            if(ctrl && e.code==0x26) { focus_address();return true; }
            if(ctrl && e.code==0x31) { action(NEW_WINDOW);return true; }
            /* fx-browser2-ui: tabs (Ctrl+T new, Ctrl+W close, Ctrl+Tab next, Ctrl+Shift+Tab previous) */
            if(ctrl && e.code==0x14) { tab_new(NULL);return true; }
            if(ctrl && e.code==0x11) { tab_close(tabs.active);return true; }
            if(ctrl && e.code==DU_KEY_TAB) {
                tab_leave();
                if(ui.modifiers&DU_SHIFT)ciuki_tabs_previous(&tabs);else ciuki_tabs_next(&tabs);
                tab_enter();return true;
            }
            if(ctrl && e.code==0x13) { action(RELOAD);return true; }
            if(e.code==DU_KEY_ESC) { action(STOP);return true; }
            if(alt && e.code==DU_KEY_LEFT) { action(BACK);return true; }
            if(alt && e.code==DU_KEY_RIGHT) { action(FORWARD);return true; }
            if(ctrl && e.code==0x18) { du_file_dialog(&ui,OPEN,0,_("Open local page"),"/Documents","",NULL,NULL);return true; }
            /* fx-browser2-ui: the Library panel; with Shift the full profile pages */
            if(ctrl && e.code==0x30) { if(ui.modifiers&DU_SHIFT)open_profile_page("Bookmarks.html");else library_open(CIUKI_LIB_BOOKMARKS);return true; }
            if(ctrl && e.code==0x23) { if(ui.modifiers&DU_SHIFT)open_profile_page("History.html");else library_open(CIUKI_LIB_HISTORY);return true; }
            if(ctrl && e.code==0x24) { library_open(CIUKI_LIB_DOWNLOADS);return true; }
        }
        if(!ui.dialog.kind && !toolbar_keys)return false;
    }
    if(e.type==CIUKI_INPUT_MOTION) {
        bool chrome=e.value2<CIUKI_BROWSER_TOP || e.value2>=(int)surface->current.info.height-CIUKI_BROWSER_STATUS;
        if(!chrome && !ui.dialog.kind && ui.capture<0) { ui.mouse_x=e.value;ui.mouse_y=e.value2;chrome_cursor();return false; }
    }
    if(e.type==CIUKI_INPUT_BUTTON && !ui.dialog.kind && ui.capture<0 &&
       ui.mouse_y>=CIUKI_BROWSER_TOP && ui.mouse_y<(int)surface->current.info.height-CIUKI_BROWSER_STATUS) {
        if(e.value) { if(toolbar_keys || ui.focus>=0)ui.dirty=1;toolbar_keys=false;ui.focus=-1; }return false;
    }
    if(e.type==CIUKI_INPUT_TEXT && !toolbar_keys && !ui.dialog.kind)return false;
    struct du_widget *edit=NULL;
    if(ui.dialog.kind && ui.dialog.focus>=0 && (unsigned)ui.dialog.focus<ui.dialog.count) {
        struct du_widget *focused=&ui.dialog.items[ui.dialog.focus];
        if(focused->kind==DU_EDIT)edit=focused;
    } else if(!ui.dialog.kind && du_focused(&ui)==URL)edit=du_get(&ui,URL);
    /* Desktop TEXT owns printable input, including AltGr (right Alt or
     * Ctrl+right Alt). KEY still owns editing, navigation and shortcuts. */
    bool altgr=ui.keys[DU_KEY_RALT];
    if(e.type==CIUKI_INPUT_TEXT && edit) {
        /* QEMU 2026-10-25: the desktop also sends the character of a
         * Ctrl or Alt chord, so Ctrl+L selected the address and then typed
         * "l" over it ("lhttp://..."). As in a Windows edit control, a Ctrl
         * or (left) Alt chord is a command, never text; AltGr still types. */
        if(!ciuki_input_committed(e.source,e.sequence,e.generation) &&
           (ui.modifiers&(DU_CTRL|DU_ALT)) && !altgr)return true;
        char utf8[5];
        if(e.code>=32 && e.code!=127 && du_utf8_encode(e.code,utf8)) {
            /* TEXT owns layout characters here, so keep the same typing
             * undo record the toolkit makes for its KEY-derived text. */
            char before[DU_TEXT_MAX];size_t cursor=edit->cursor,anchor=edit->anchor;
            if(!edit->secret)snprintf(before,sizeof(before),"%s",edit->text);
            du_edit_insert(edit,utf8);
            if(!edit->secret && strcmp(before,edit->text))du_undo_note(&ui,edit,before,cursor,anchor,1);
        }
        ui.dirty=1;return true;
    }
    if(e.type==CIUKI_INPUT_KEY && e.value && edit &&
       (!(ui.modifiers&(DU_CTRL|DU_ALT)) || altgr) && du_keymap(DU_LAYOUT_US,e.code,0))return true;
    if((e.type==CIUKI_INPUT_WHEEL || e.type==CIUKI_INPUT_HWHEEL) && !ui.dialog.kind && ui.capture<0 &&
       ui.mouse_y>=CIUKI_BROWSER_TOP && ui.mouse_y<(int)surface->current.info.height-CIUKI_BROWSER_STATUS)return false;
    if(e.type==CIUKI_INPUT_KEY && e.value && e.code==DU_KEY_TAB && du_focused(&ui)==URL && !(ui.modifiers&DU_SHIFT)) {
        toolbar_keys=false;ui.focus=-1;ui.dirty=1;return false;
    }
    /* fx-browser2-ui: a middle click on a tab closes it, as in every tabbed browser */
    if(e.type==CIUKI_INPUT_BUTTON && e.code==CIUKI_BUTTON_MIDDLE && e.value && !ui.dialog.kind) {
        int at=du_tabs_hit(du_get(&ui,TABS),ui.mouse_x,ui.mouse_y);
        if(at>=0) { tab_close((unsigned)at);return true; }
    }
    bool entering_address=e.type==CIUKI_INPUT_BUTTON && e.code==1 && e.value && !ui.dialog.kind &&
        (!toolbar_keys || du_focused(&ui)!=URL) && du_contains(du_get(&ui,URL)->box,ui.mouse_x,ui.mouse_y);
    if(e.type==CIUKI_INPUT_BUTTON && e.code==1 && e.value && !ui.dialog.kind) {
        int hit=du_hit(&ui,ui.mouse_x,ui.mouse_y);
        /* deskui toolbuttons deliberately do not take keyboard focus. Blur
         * the edit before their navigation can report the new page's URL. */
        if(hit>=0 && ui.widgets[hit].kind==DU_TOOLBUTTON) {
            toolbar_keys=false;ui.focus=-1;ui.dirty=1;
        }
    }
    du_input(&ui,&e);
    if(e.type==CIUKI_INPUT_BUTTON && e.value && !ui.dialog.kind)toolbar_keys=du_focused(&ui)!=0;
    if(entering_address)focus_address();
    chrome_cursor();
    return true;
}
/* Both owners need the latest client position, even when one consumes motion.
 * Only the page translator subtracts CIUKI_BROWSER_TOP. A held page button
 * keeps its release/drag; deskui's own capture keeps chrome selections. */
void ciuki_chrome_dispatch(struct ciuki_browser_surface *s,const struct ciuki_input_event *e)
{
    if(e->type==CIUKI_INPUT_MOTION) {
        s->mouse_x=ui.mouse_x=e->value;s->mouse_y=ui.mouse_y=e->value2;
    }
    bool page_drag=s->buttons && (e->type==CIUKI_INPUT_MOTION || e->type==CIUKI_INPUT_BUTTON);
    int id=0;
    if(active) {
        int hit=e->type==CIUKI_INPUT_BUTTON?du_hit(&ui,ui.mouse_x,ui.mouse_y):ui.focus;
        if(hit>=0 && (unsigned)hit<ui.count)id=ui.widgets[hit].id;
        if(ui.capture>=0 && e->type==CIUKI_INPUT_BUTTON)id=ui.widgets[ui.capture].id;
    }
    bool chrome=!page_drag && ciuki_chrome_input(e);
    /* A modifier is input state even while a chrome field or dialog takes
     * the keyboard. The page may receive the following key without a new
     * modifier make (click/focus change, dialog close, Ctrl+L then Tab). */
    bool modifier=e->type==CIUKI_INPUT_KEY &&
        (e->code==DU_KEY_LCTRL || e->code==DU_KEY_RCTRL || e->code==DU_KEY_LSHIFT ||
         e->code==DU_KEY_RSHIFT || e->code==DU_KEY_LALT || e->code==DU_KEY_RALT);
    if(!chrome || modifier)ciuki_browser_input(s,e);
    /* First 512 edges per window, then silence; no motion or typed text data. */
    if(e->type==CIUKI_INPUT_BUTTON || e->type==CIUKI_INPUT_KEY || e->type==CIUKI_INPUT_TEXT) {
        if(input_records<512) {
            const char *widget="toolbar";
            if(!chrome)widget="content";
            else if(ui.dialog.kind)widget="dialog";
            else if(id==URL || (!id && du_focused(&ui)==URL))widget="address";
            else if(id==BACK)widget="back";else if(id==FORWARD)widget="forward";
            else if(id==RELOAD)widget="reload";else if(id==STOP)widget="stop";
            else if(id==HOME)widget="home";else if(id==BOOKMARK)widget="bookmark";
            else if(id==STATUS)widget="status";
            ciuki_log_line("[netsurf] input target=%s widget=%s type=%u code=%d value=%d last=%u",
                chrome?"chrome":"page",widget,(unsigned)e->type,
                e->type==CIUKI_INPUT_TEXT?0:e->code,e->value,input_records==511);
            input_records++;
        }
    }
}
/* Browser area round 3: yield turns (responsive.h). This mirrors the paths
 * of ciuki_chrome_input above and answers true only where the event changes
 * chrome state alone or is routed to the page, which only queues it
 * (ciuki_browser_input): pointer motion (hover, the pressed button, an
 * address selection drag), a left press on a toolbar button (the command
 * runs on the release, widgets.c) or in the address box, the end of an
 * address selection drag, and editing keys and text in the address box.
 * Every shortcut, Enter, Esc, Tab, a button release, a menu, popup or dialog,
 * the tab strip and anything unknown answer false: the packet then waits for
 * the main loop with everything after it. Keep in step with
 * ciuki_chrome_input. */
bool ciuki_chrome_yield_safe(const struct ciuki_browser_surface *s,const struct desk_packet *p)
{
    const struct ciuki_input_event *e=&p->event;
    if(chrome_depth)return false;
    if(!active)return true;    /* no chrome: ciuki_chrome_input routes all of it to the page */
    if(ciuki_browser_chromeless())return !(ciuki_browser_embedded() && ui.dialog.kind);
    if(e->type==CIUKI_INPUT_RESYNC || ui.popup || ui.dialog.kind || ui.combo_open || ui.whats_this || ui.menu>=0)return false;
    if(s->buttons && (e->type==CIUKI_INPUT_MOTION || e->type==CIUKI_INPUT_BUTTON))return true;   /* a page drag */
    int top=CIUKI_BROWSER_TOP,bottom=(int)surface->current.info.height-CIUKI_BROWSER_STATUS;
    const struct du_widget *captured=ui.capture>=0 && (unsigned)ui.capture<ui.count?&ui.widgets[ui.capture]:NULL;
    if(ui.capture>=0 && !captured)return false;
    switch(e->type) {
    case CIUKI_INPUT_MOTION:
        return !captured || captured->kind==DU_TOOLBUTTON || captured->id==URL;
    case CIUKI_INPUT_WHEEL: case CIUKI_INPUT_HWHEEL:
        return !captured && ui.mouse_y>=top && ui.mouse_y<bottom;
    case CIUKI_INPUT_BUTTON:
        if(!captured && ui.mouse_y>=top && ui.mouse_y<bottom)return true;   /* a page click */
        if(e->code==1 && e->value && !captured) {
            int hit=du_hit(&ui,ui.mouse_x,ui.mouse_y);
            if(hit<0 || (unsigned)hit>=ui.count)return false;
            const struct du_widget *w=&ui.widgets[hit];
            if(w->disabled)return false;
            if(w->kind==DU_TOOLBUTTON)return !(w->dropdown>0 && ui.mouse_x>=w->box.x+w->box.w-w->dropdown);
            return w->id==URL;
        }
        return e->code==1 && !e->value && captured && captured->id==URL;
    case CIUKI_INPUT_TEXT:
        return !toolbar_keys || du_focused(&ui)==URL;
    case CIUKI_INPUT_KEY: {
        int code=e->code;
        if(code<0 || code>0x200)return false;
        if(code==DU_KEY_LCTRL || code==DU_KEY_RCTRL || code==DU_KEY_LSHIFT || code==DU_KEY_RSHIFT || code==DU_KEY_LALT || code==DU_KEY_RALT)return true;
        if(!e->value)return !toolbar_keys || du_focused(&ui)==URL;
        bool altgr=ui.keys[DU_KEY_RALT];
        if((ui.modifiers&DU_CTRL) || ((ui.modifiers&DU_ALT) && !altgr))return false;
        if(code==DU_KEY_ESC || ciuki_context_menu_key((unsigned)code,ui.modifiers))return false;
        if(!toolbar_keys)return true;   /* the page's key: queued */
        if(du_focused(&ui)!=URL)return false;
        return code==DU_KEY_BACKSPACE || code==DU_KEY_DELETE || code==DU_KEY_LEFT || code==DU_KEY_RIGHT ||
               code==DU_KEY_HOME || code==DU_KEY_END || du_keymap(DU_LAYOUT_US,code,0);
    }
    default:
        return false;
    }
}
/* Browser area round 4 (responsive.h, cancellation): the held commands that
 * cancel a running operation. Browser area round 5 (lead decision 2026-11-20:
 * every command cancels): this mirrors ciuki_chrome_input and the toolkit's
 * own command paths (menu.c, controls.c, widgets.c) and answers
 * - CIUKI_CHROME_CANCEL_ALL for a command that does not read the page's
 *   layout: Esc (Stop), Alt+Left/Right, the toolbar's buttons released over
 *   themselves (Back, Forward, Reload, Stop, Home, Bookmark, New tab, New
 *   window, Library, Wallpaper, Allow pop-up), Enter in the address box, a
 *   click on an address suggestion, a press on another tab or on a tab's
 *   close box, a middle press on a tab (closes it), the browser's Ctrl
 *   shortcuts (R, W, T, Tab, L, N, O, B, H, J), and the right-click menu's
 *   items but those below;
 * - CIUKI_CHROME_CANCEL_KEEP_LAYOUT for a command that reads the layout
 *   (the page's selection, editing in a page field, printing: the menu's
 *   Copy, Select All, Print and its text-field items; Ctrl+P; any other Ctrl
 *   or Alt chord, which goes to the page or edits the address box; the
 *   context-menu key, which hit-tests the page; an access key in an open
 *   menu, whose item is not resolved here): scripts and paints end, the
 *   layout pass finishes, then the command runs;
 * - CIUKI_CHROME_CANCEL_NONE otherwise (hover, a press that only arms a
 *   button, a release outside its button, a menu's separator or disabled
 *   item, keys that move a menu's highlight).
 * The held packets before this one have not reached the chrome: the scan
 * state carries the pointer, the modifiers and a left press they leave
 * (ciuki_chrome_cancel_scan_begin; this function advances it). Dialogs run
 * their own commands: nothing is cancelled for them. The window's Close
 * (DESK_CLOSE_REQUEST) is the surface's. */
static int cancel_kind_of(int id)
{
    switch(id) {
    case CTX_PRINT: case CTX_SELECT_ALL: case CTX_COPY:
    case CTX_EDIT_UNDO: case CTX_EDIT_CUT: case CTX_EDIT_COPY: case CTX_EDIT_PASTE:
    case CTX_EDIT_DELETE: case CTX_EDIT_SELECT_ALL:
        return CIUKI_CHROME_CANCEL_KEEP_LAYOUT;
    default:
        return CIUKI_CHROME_CANCEL_ALL;
    }
}
/* The items and the box of open menu level k (0: the popup or the drop-down). */
static const struct du_menu_item *cancel_menu_level(unsigned k,unsigned *n,struct du_rect *box)
{
    const struct du_menu_item *items=NULL;
    *n=0;
    if(k==0) {
        if(ui.popup) { items=ui.popup;*n=ui.popup_count; }
        else if(ui.menu>=0 && (unsigned)ui.menu<ui.menu_count) { items=ui.menus[ui.menu].items;*n=ui.menus[ui.menu].count; }
    } else if(k<=ui.cascades && k<=DU_SUBMENU_DEPTH) { items=ui.cascade[k-1].items;*n=ui.cascade[k-1].count; }
    *box=du_menu_level_box(&ui,k);
    return items;
}
static int cancel_menu_item(const struct du_menu_item *items,unsigned n,int index)
{
    if(!items || index<0 || (unsigned)index>=n)return CIUKI_CHROME_CANCEL_NONE;
    const struct du_menu_item *it=&items[index];
    if(it->flags&(DU_ITEM_DISABLED|DU_ITEM_SEPARATOR|DU_ITEM_SUBMENU))return CIUKI_CHROME_CANCEL_NONE;
    return cancel_kind_of(it->id);
}
static bool cancel_modifier(int code)
{ return code==DU_KEY_LCTRL || code==DU_KEY_RCTRL || code==DU_KEY_LSHIFT || code==DU_KEY_RSHIFT || code==DU_KEY_LALT || code==DU_KEY_RALT; }
void ciuki_chrome_cancel_scan_begin(const struct ciuki_browser_surface *s,struct ciuki_cancel_scan *st)
{
    (void)s;
    st->x=ui.mouse_x;st->y=ui.mouse_y;st->modifiers=ui.modifiers;st->altgr=ui.keys[DU_KEY_RALT]!=0;st->pressed=-1;
}
static int cancel_classify(const struct desk_packet *p,const struct ciuki_cancel_scan *st)
{
    const struct ciuki_input_event *e=&p->event;
    if(!active || ciuki_browser_chromeless() || chrome_depth)return CIUKI_CHROME_CANCEL_NONE;
    if(ui.dialog.kind || ui.whats_this)return CIUKI_CHROME_CANCEL_NONE;
    bool key=p->opcode==DESK_KEY && e->type==CIUKI_INPUT_KEY && e->value && e->code>=0 && e->code<=0x200;
    bool button=p->opcode==DESK_BUTTON && e->type==CIUKI_INPUT_BUTTON;
    bool ctrl=st->modifiers&DU_CTRL,alt=(st->modifiers&DU_ALT) && !st->altgr;
    if(key && cancel_modifier(e->code))return CIUKI_CHROME_CANCEL_NONE;
    /* the right-click menu and the drop-down menus (menu.c du_menu_release, du_menu_key) */
    if(ui.popup || ui.menu>=0) {
        if(button && !e->value) {
            for(unsigned k=ui.cascades+1;k-->0;) {
                unsigned n;struct du_rect box;
                const struct du_menu_item *items=cancel_menu_level(k,&n,&box);
                if(items && du_contains(box,st->x,st->y))return cancel_menu_item(items,n,du_menu_item_at(items,n,box,st->y));
            }
            return CIUKI_CHROME_CANCEL_NONE;
        }
        if(!key)return CIUKI_CHROME_CANCEL_NONE;
        int code=e->code;
        if(code==DU_KEY_ENTER || code==DU_KEY_SPACE) {
            unsigned k=ui.cascades,n;struct du_rect box;
            const struct du_menu_item *items=cancel_menu_level(k,&n,&box);
            return cancel_menu_item(items,n,k?ui.cascade[k-1].item:ui.menu_item);
        }
        if(code==DU_KEY_ESC || code==DU_KEY_F10 || code==DU_KEY_UP || code==DU_KEY_DOWN || code==DU_KEY_LEFT ||
           code==DU_KEY_RIGHT || code==DU_KEY_HOME || code==DU_KEY_END || code==DU_KEY_TAB)return CIUKI_CHROME_CANCEL_NONE;
        return CIUKI_CHROME_CANCEL_KEEP_LAYOUT;   /* an access key */
    }
    if(key) {
        int code=e->code;
        if(code==DU_KEY_ESC)return CIUKI_CHROME_CANCEL_ALL;
        if(alt && (code==DU_KEY_LEFT || code==DU_KEY_RIGHT))return CIUKI_CHROME_CANCEL_ALL;
        if(ctrl && !alt) {
            /* R reload, W close tab, T new tab, Tab next tab, L address, N new
             * window, O open, B/H/J the Library (ciuki_chrome_input) */
            if(code==0x13 || code==0x11 || code==0x14 || code==DU_KEY_TAB || code==0x26 || code==0x31 ||
               code==0x18 || code==0x30 || code==0x23 || code==0x24)return CIUKI_CHROME_CANCEL_ALL;
            return CIUKI_CHROME_CANCEL_KEEP_LAYOUT;   /* Ctrl+P, or the page's / the address box's */
        }
        if(alt)return CIUKI_CHROME_CANCEL_KEEP_LAYOUT;
        if(!toolbar_keys && ciuki_context_menu_key((unsigned)code,st->modifiers))return CIUKI_CHROME_CANCEL_KEEP_LAYOUT;
        if(code==DU_KEY_ENTER && toolbar_keys && du_focused(&ui)==URL)return CIUKI_CHROME_CANCEL_ALL;
        return CIUKI_CHROME_CANCEL_NONE;
    }
    if(!button)return CIUKI_CHROME_CANCEL_NONE;
    struct du_widget *tabs=du_get(&ui,TABS);
    bool on_tabs=tabs && !tabs->hidden && du_tabs_hit(tabs,st->x,st->y)>=0;
    /* a middle press on a tab closes it */
    if(e->code==CIUKI_BUTTON_MIDDLE && e->value)return on_tabs?CIUKI_CHROME_CANCEL_ALL:CIUKI_CHROME_CANCEL_NONE;
    if(e->code!=1)return CIUKI_CHROME_CANCEL_NONE;
    if(e->value) {
        /* widgets.c: a press on a tab's close box closes it, on another tab shows it */
        if(on_tabs && ui.capture<0 && (du_tabs_close_hit(tabs,st->x,st->y)>=0 || du_tabs_hit(tabs,st->x,st->y)!=(int)tabs->active))
            return CIUKI_CHROME_CANCEL_ALL;
        return CIUKI_CHROME_CANCEL_NONE;
    }
    /* controls.c: a release on an address suggestion navigates */
    if(ui.combo_open && ui.combo_open==du_get(&ui,URL) && du_combo_item_at(&ui,st->x,st->y)>=0)return CIUKI_CHROME_CANCEL_ALL;
    int at=ui.capture>=0?ui.capture:st->pressed;
    if(at<0 || (unsigned)at>=ui.count)return CIUKI_CHROME_CANCEL_NONE;
    const struct du_widget *w=&ui.widgets[at];
    if(w->kind!=DU_TOOLBUTTON || w->disabled || !du_contains(w->box,st->x,st->y))return CIUKI_CHROME_CANCEL_NONE;
    /* the drop-down part of a split button opens a menu */
    if(w->dropdown>0 && st->x>=w->box.x+w->box.w-w->dropdown)return CIUKI_CHROME_CANCEL_NONE;
    return CIUKI_CHROME_CANCEL_ALL;
}
int ciuki_chrome_yield_cancels(const struct ciuki_browser_surface *s,const struct desk_packet *p,struct ciuki_cancel_scan *st)
{
    (void)s;
    int kind=cancel_classify(p,st);
    /* what this packet leaves for the next one */
    const struct ciuki_input_event *e=&p->event;
    if(e->type==CIUKI_INPUT_MOTION) { st->x=e->value;st->y=e->value2; }
    else if(p->opcode==DESK_KEY && e->type==CIUKI_INPUT_KEY && cancel_modifier(e->code)) {
        unsigned bit=e->code==DU_KEY_LCTRL || e->code==DU_KEY_RCTRL?DU_CTRL:e->code==DU_KEY_LALT || e->code==DU_KEY_RALT?DU_ALT:DU_SHIFT;
        if(e->value)st->modifiers|=bit; else st->modifiers&=~bit;
        if(e->code==DU_KEY_RALT)st->altgr=e->value!=0;
    } else if(p->opcode==DESK_BUTTON && e->type==CIUKI_INPUT_BUTTON && e->code==1) {
        st->pressed=e->value && ui.capture<0?du_hit(&ui,st->x,st->y):-1;
    }
    return kind;
}
/* The yield turn's paint: the chrome strips only. The page is locked or being
 * plotted; polls (profile, downloads, printing, proxy) wait for the main loop. */
void ciuki_chrome_yield_render(void)
{
    if(chrome_depth || !active || ciuki_browser_chromeless() || ui.dialog.kind)return;
    chrome_cursor();
    chrome_strips();
}
void ciuki_chrome_file(struct gui_window *window,struct hlcache_handle *content,struct form_control *gadget)
{
    (void)content;
    if(!active)return;
    file_window=window;file_gadget=gadget;
    if(du_file_dialog(&ui,FILE_PICKER,0,_("Choose a file"),"/Documents","",NULL,NULL))ciuki_chrome_status(_("File picker unavailable."));
}
static void download_release(struct gui_download_window *d)
{
    for(unsigned i=0;i<4;i++)if(downloads[i]==d)downloads[i]=NULL;
    if(saving_download==d)saving_download=NULL;
    if(progress_download==d) { progress_download=NULL;if(ui.dialog.id==DOWNLOAD_PROGRESS)du_dialog_close(&ui);fbtk_request_redraw(fbtk); }
    if(d->task)ciuki_download_task_abandon(d->task);
    ciuki_download_discard(&d->store);
    if(d->context)download_context_destroy(d->context);
    free(d);
    downloads_changed(true);   /* a row of the Downloads page goes (the record comes first) */
}
/* End a download from the Downloads page or the progress dialog. A copy in progress is cancelled
 * and ends through downloads_poll; one still receiving or waiting for its Save dialog is dropped. */
static void download_cancel(struct gui_download_window *d)
{
    bool pending=d->task!=NULL;
    if(pending) {
        ciuki_download_task_cancel(d->task);d->cancelling=true;
    } else { if(d->context)download_context_abort(d->context);download_record(d->store.name,"",d->store.bytes,CIUKI_DL_CANCELLED);download_release(d); }
    ciuki_log_line("[netsurf] download event=cancel phase=progress");
    ciuki_chrome_status(pending ? _("Canceling download...") : _("Download canceled."));
    if(active)fbtk_request_redraw(fbtk);
}
static const char *download_directory(void)
{
#ifdef CIUKI_HOST
    const char *path=getenv("CIUKI_DOWNLOAD_DIRECTORY");if(path && path[0]=='/')return path;
#endif
    return "/Documents";
}
static struct gui_download_window *download_create(struct download_context *context,struct gui_window *window)
{
    nsurl *url=download_context_get_url(context);
    lwc_string *host=nsurl_get_component(url,NSURL_HOST);
    int allowed=internet_allowed(&browser_internet,host?lwc_string_data(host):"",INTERNET_DOWNLOAD);
    if(host)lwc_string_unref(host);
    if(!allowed) { ciuki_chrome_status(_("File downloads are disabled for this security zone.")); return NULL; }
    (void)window;
    unsigned slot=0;while(slot<4 && downloads[slot])slot++;
    if(slot==4 || !active) { ciuki_chrome_status(_("Finish a download before starting another."));return NULL; }
    struct gui_download_window *d=calloc(1,sizeof(*d));if(!d)return NULL;
    if(ciuki_download_begin(&d->store,download_directory(),download_context_get_filename(context))) {
        free(d);ciuki_chrome_status(_("Unable to create the download file."));return NULL;
    }
    ciuki_log_line("[netsurf] download event=create quota=%zu",d->store.quota);
    d->context=context;d->total=download_context_get_total_length(context);downloads[slot]=d;ciuki_chrome_status(_("Downloading... Ctrl+J shows its progress; a Save dialog opens when the file is ready."));return d;
}
static void download_progress(struct gui_download_window *d,unsigned phase,size_t bytes)
{
    struct timespec clock;
    uint64_t now=0;
    if(!clock_gettime(CLOCK_MONOTONIC,&clock))now=(uint64_t)clock.tv_sec*1000u+clock.tv_nsec/1000000u;
    if(bytes<=d->reported_bytes[phase])return;
    if(bytes-d->reported_bytes[phase]<CIUKI_DOWNLOAD_BUFFER && now-d->reported_ms[phase]<1000u)return;
    d->reported_bytes[phase]=bytes;d->reported_ms[phase]=now;
    ciuki_log_line("[netsurf] download event=progress phase=%s bytes=%zu",phase ? "save" : "receive",bytes);
    ciuki_test_download_progress(phase,bytes);
}
static nserror download_data(struct gui_download_window *d,const char *data,unsigned int size)
{
    if(d->failed || ciuki_download_write(&d->store,data,size)) {
        ciuki_log_line("[netsurf] download event=storage-error errno=%d",errno);
        d->failed=true;ciuki_chrome_status(_("Download failed: storage full or file too large."));return NSERROR_SAVE_FAILED;
    }
    download_progress(d,0,d->store.bytes);
    downloads_changed(false);
    return NSERROR_OK;
}
static void download_error(struct gui_download_window *d,const char *message)
{
    ciuki_chrome_status(message);download_record(d->store.name,"",d->store.bytes,CIUKI_DL_FAILED);download_release(d);
    /* Publishing the terminal state permits a consumer to stop immediately.
     * History persistence and staging release must already have finished. */
    ciuki_log_line("[netsurf] download event=transport-error");
}
static void download_done(struct gui_download_window *d)
{
    download_context_destroy(d->context);d->context=NULL;
    if(d->failed || !(d->task=ciuki_download_task_start(&d->store,NULL))) {
        ciuki_chrome_status(_("The download could not be completed."));download_record(d->store.name,"",d->store.bytes,CIUKI_DL_FAILED);download_release(d);return;
    }
    (void)framebuffer_schedule(10,download_tick,NULL);
    if(progress_download==d) { progress_download=NULL;if(ui.dialog.id==DOWNLOAD_PROGRESS)du_dialog_close(&ui);fbtk_request_redraw(fbtk); }
    ciuki_chrome_status(_("Flushing download..."));
}
static void download_tick_body(void *unused);
static void download_tick(void *unused)
{ chrome_depth++;download_tick_body(unused);chrome_depth--; }
static void download_tick_body(void *unused)
{ (void)unused;downloads_poll(); }
static void downloads_poll(void)
{
    for(unsigned i=0;i<4;i++)if(downloads[i] && downloads[i]->failed) {
        if(downloads[i]->context)download_context_abort(downloads[i]->context);
        download_record(downloads[i]->store.name,"",downloads[i]->store.bytes,CIUKI_DL_FAILED);
        download_release(downloads[i]);
    }
    bool busy=false;
    for(unsigned i=0;i<4;i++)if(downloads[i] && downloads[i]->task) {
        struct gui_download_window *d=downloads[i];int error=0;
        int done=ciuki_download_task_take(d->task,&d->store,&d->progress,&error);
        if(d->save_task)download_progress(d,1,d->progress);
        if(!done) { busy=true;continue; }
        d->task=NULL;
        if(progress_download==d) {
            progress_download=NULL;
            if(ui.dialog.id==DOWNLOAD_PROGRESS)du_dialog_close(&ui);
            fbtk_request_redraw(fbtk);
        }
        if(error==ECANCELED) {
            ciuki_chrome_status(_("Download canceled."));download_record(d->store.name,"",d->store.bytes,CIUKI_DL_CANCELLED);download_release(d);
        } else if(error) {
            ciuki_chrome_status(error==EEXIST ? _("That file already exists. Choose another name.") : _("Unable to save the download. Choose another location."));
            if(!d->save_task) { download_record(d->store.name,"",d->store.bytes,CIUKI_DL_FAILED);download_release(d); }
            ciuki_log_line("[netsurf] download event=save-error errno=%d",error);
        } else if(d->save_task) {
            size_t bytes=d->store.bytes;
            bool saved=strlen(d->destination)<sizeof(saved_download);
            int confirm=d->store.confirm_open || d->cancelling;
            if(saved)strcpy(saved_download,d->destination);
            ciuki_chrome_status(_("Download saved."));
            download_record(d->store.name,strlen(d->destination)<CIUKI_LIBRARY_URL?d->destination:"",d->store.bytes,CIUKI_DL_SAVED);
            download_release(d);
            ciuki_log_line("[netsurf] download event=saved bytes=%zu",bytes);
            if(saved && active && !ui.dialog.kind && !confirm) {
                if(open_download(0))saved_download[0]=0;
            } else if(saved && active && !ui.dialog.kind) {
                const char *const choices[]={_("Open"),_("Open With..."),_("Close")};
                du_message(&ui,SAVED_DOWNLOAD,_("Download Complete"),saved_download,DU_DLG_ICON_INFO,choices,3,2,2);
            } else if(saved && active) { download_notify(saved_download);saved_download[0]=0; }
        } else {
            ciuki_log_line("[netsurf] download event=complete bytes=%zu",d->store.bytes);
            ciuki_chrome_status(_("Download complete. Choose where to save it."));
        }
    }
    if(busy)(void)framebuffer_schedule(10,download_tick,NULL);
    if(!active)return;
    downloads_changed(false);
    if(progress_download && ui.dialog.id==DOWNLOAD_PROGRESS) {
        struct gui_download_window *d=progress_download;char message[256];
        if(d->task) {
            char done[32],whole[32];   /* fx-winunits2: Internet Explorer's "(1.25 MB of 4.50 MB copied)", StrFormatByteSize */
            ciuki_format_size_as(done,sizeof(done),d->progress,_("%llu bytes"));ciuki_format_size_as(whole,sizeof(whole),d->store.bytes,_("%llu bytes"));
            snprintf(message,sizeof(message),_("%s\n%s (%s of %s copied)"),d->store.name,
                     d->cancelling ? _("Canceling...") : d->save_task ? _("Saving and flushing...") : _("Flushing..."),done,whole);
            unsigned value=d->store.bytes?(unsigned)((uint64_t)d->progress*1000/d->store.bytes):0;
            du_progress(&ui,DOWNLOAD_PROGRESS,_("File Download"),message,value,d->store.bytes?1000:0);
        } else {
            char done[32],whole[32],limit[32];
            ciuki_format_size_as(done,sizeof(done),d->store.bytes,_("%llu bytes"));ciuki_format_size_as(whole,sizeof(whole),d->total,_("%llu bytes"));
            ciuki_format_size_as(limit,sizeof(limit),d->store.quota,_("%llu bytes"));
            snprintf(message,sizeof(message),_("%s\n%s of %s received (limit %s)"),d->store.name,done,whole,limit);
            unsigned value=d->total?(unsigned)((uint64_t)d->store.bytes*1000/d->total):0;if(value>1000)value=1000;
            du_progress(&ui,DOWNLOAD_PROGRESS,_("File Download"),message,value,d->total?1000:0);
        }
        return;
    }
    if(ui.dialog.kind || saving_download)return;
    for(unsigned i=0;i<4;i++)if(downloads[i] && !downloads[i]->task && downloads[i]->store.complete) {
        struct gui_download_window *d=downloads[i];
        struct du_file_options options={.flags=DU_FILE_SAVE,.title=_("Save download"),.folder=download_directory(),.name=d->store.name};
        if(!du_file_open(&ui,SAVE_DOWNLOAD,&options))saving_download=d;
        return;
    }
    /* a download that is still arriving shows in the Downloads page (Ctrl+J), not in a modal
     * dialog; the dialog is for the copy to disk, which ends by itself */
    for(unsigned i=0;i<4;i++)if(downloads[i] && downloads[i]->task) {
        progress_download=downloads[i];du_progress(&ui,DOWNLOAD_PROGRESS,_("File Download"),progress_download->store.name,0,0);return;
    }
}
static void downloads_finish(void)
{
    (void)framebuffer_schedule(-1,download_tick,NULL);
    for(unsigned i=0;i<4;i++)if(downloads[i] && downloads[i]->task)
        ciuki_download_task_cancel(downloads[i]->task);
    for(unsigned i=0;i<4;i++)if(downloads[i]) {
        /* Process teardown happens after the UI loop. Reap cancelled disk
         * work before process exit, so no exclusive partial file is orphaned.
         * Active Save/Cancel handlers only poll; they never wait for I/O. */
        struct gui_download_window *d=downloads[i];
        while(d->task) {
            int error;
            if(ciuki_download_task_take(d->task,&d->store,&d->progress,&error))d->task=NULL;
            else { struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL); }
        }
        if(downloads[i]->context)download_context_abort(downloads[i]->context);
        download_release(downloads[i]);
    }
}
struct gui_download_table ciuki_download_table={.create=download_create,.data=download_data,.error=download_error,.done=download_done};
/* fx-bc-nw5: General > Colors, Fonts and Accessibility, Advanced > Underline
 * links, as NetSurf's user style sheet (resource:user.css, CSS user origin:
 * normal rules yield to the page, !important ones win, CSS 2.1 6.4.1). IE 5
 * applies the same choices. Served as a data: URL, no profile file. */
#define USER_CSS_FILE_LIMIT (32u*1024u)
size_t ciuki_chrome_user_css_text(const struct cp_internet_options *o,char *out,size_t cap)
{
    size_t at=0;int n;
#define CSS(...) do { n=snprintf(out+at,cap>at?cap-at:0,__VA_ARGS__);if(n<0 || (size_t)n>=cap-at)return 0;at+=(size_t)n; } while(0)
    unsigned text=o->windows_colors?0x000000:o->text_color,back=o->windows_colors?0xffffff:o->background_color;
    CSS("a:link{color:#%06x}a:visited{color:#%06x}",o->link_color,o->visited_color);
    if(o->use_hover)CSS("a:link:hover,a:visited:hover{color:#%06x}",o->hover_color);
    if(!o->windows_colors)CSS("html{color:#%06x;background-color:#%06x}",text,back);
    if(o->underline_links==INTERNET_UNDERLINE_NEVER)CSS("a:link,a:visited{text-decoration:none}");
    else if(o->underline_links==INTERNET_UNDERLINE_HOVER)CSS("a:link,a:visited{text-decoration:none}a:link:hover,a:visited:hover{text-decoration:underline}");
    else CSS("a:link,a:visited{text-decoration:underline}");
    if(o->ignore_colors) {
        CSS("*{color:#%06x !important;background-color:transparent !important;border-color:#%06x !important}html{background-color:#%06x !important}",text,text,back); /* l10n-ignore: CSS */
        CSS("a:link{color:#%06x !important}a:visited{color:#%06x !important}",o->link_color,o->visited_color); /* l10n-ignore: CSS */
        if(o->use_hover)CSS("a:link:hover,a:visited:hover{color:#%06x !important}",o->hover_color); /* l10n-ignore: CSS */
    }
    if(o->ignore_font_styles)CSS("*{font-family:%s !important}pre,code,kbd,samp,tt,textarea{font-family:monospace !important}",o->font_family?"serif":"sans-serif"); /* l10n-ignore: CSS */
    if(o->ignore_font_sizes)CSS("html{font-size:medium !important}*{font-size:inherit !important}"); /* l10n-ignore: CSS */
#undef CSS
    if(o->user_css[0]) {
        /* "Format documents using my style sheet": the user's own file. */
        FILE *f=fopen(o->user_css,"rb");
        if(f) {
            size_t room=cap-at-1;if(room>USER_CSS_FILE_LIMIT+1)room=USER_CSS_FILE_LIMIT+1;
            if(room>1) {
                out[at]='\n';size_t got=fread(out+at+1,1,room-1,f);
                /* A file larger than the limit is not applied in part. */
                if(!ferror(f) && fgetc(f)==EOF)at+=1+got;
            }
            fclose(f);
        }
    }
    out[at]=0;return at;
}
nsurl *ciuki_chrome_user_css(void)
{
    size_t cap=USER_CSS_FILE_LIMIT+4096;char *css=malloc(cap),*url=NULL;nsurl *result=NULL;
    size_t n=css?ciuki_chrome_user_css_text(&browser_internet,css,cap):0;
    if(css && (url=malloc(32+4*((n+2)/3)+1))) {
        static const char d[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        size_t at=(size_t)sprintf(url,"data:text/css;base64,");
        for(size_t i=0;i<n;i+=3) {
            unsigned a=(unsigned char)css[i],b=i+1<n?(unsigned char)css[i+1]:0,c=i+2<n?(unsigned char)css[i+2]:0;
            url[at++]=d[a>>2];url[at++]=d[((a&3)<<4)|(b>>4)];url[at++]=i+1<n?d[((b&15)<<2)|(c>>6)]:'=';url[at++]=i+2<n?d[c&63]:'=';
        }
        url[at]=0;
        if(nsurl_create(url,&result)!=NSERROR_OK)result=NULL;
    }
    free(url);free(css);return result;
}
bool ciuki_print_backgrounds(void) { return browser_internet.policy_error || browser_internet.print_backgrounds; }
void ciuki_chrome_defaults(void)
{
    /* fx-browser2-replaced: 1 CSS px = 1 screen pixel (96 dpi), as in
     * current browsers (CSS Values 4 section 6.2: the reference pixel). At
     * NetSurf's 90 dpi default a 1024-pixel window was 1092 CSS px wide,
     * so max-width media queries of modern sites took their wide layout. */
    browser_set_dpi(96);
    struct cp_internet_options *internet=malloc(sizeof(*internet));
    internet_defaults(&browser_internet);
    if(internet && !internet_load(INTERNET_OPTIONS_PATH,internet)) {
        browser_internet=*internet;
        ciuki_profile_history_days(internet->history_days);
        nsoption_set_charp(homepage_url,strdup(internet->home));
        /* Temporary Internet Files is a disk allowance. Keep NetSurf's
         * independently configured memory cache choice. */
        nsoption_set_bool(http_proxy,internet->proxy[0]!=0);
        nsoption_set_charp(http_proxy_host,internet->proxy[0]?strdup(internet->proxy):NULL);
        nsoption_set_int(http_proxy_port,internet->port);
        /* fx-bc-nw5: Advanced > Multimedia and Printing, General > Fonts. */
        nsoption_set_bool(foreground_images,internet->show_pictures!=0);
        nsoption_set_bool(background_images,internet->show_pictures!=0);
        nsoption_set_bool(animate_images,internet->play_animations!=0);
        nsoption_set_bool(remove_backgrounds,!internet->print_backgrounds);
        /* decipoints, Smallest .. Largest. fx-browser2: at 96 dpi Medium is
         * 12 pt = 16 CSS px, the default of current browsers (it was 12.8 pt
         * at 90 dpi, also 16 screen pixels). */
        static const int sizes[]={90,105,120,150,180};
        nsoption_set_int(font_size,sizes[internet->font_size<5?internet->font_size:2]);
        nsoption_set_int(font_default,internet->font_family?PLOT_FONT_FAMILY_SERIF:PLOT_FONT_FAMILY_SANS_SERIF);
    } else {browser_internet.policy_error=1;nsoption_set_int(memory_cache_size,2*1024*1024);nsoption_set_int(font_size,120);}
    free(internet);
    /* JavaScript's default is installed in gui.c set_defaults, before
     * Choices and command-line options. Do not overwrite that preference
     * here: this function runs after both have been read. */
    nsoption_set_bool(target_blank,true);
    nsoption_set_uint(disc_cache_size,0);
    nsoption_set_charp(disc_cache_path,NULL);nsoption_set_charp(cookie_file,NULL);nsoption_set_charp(cookie_jar,NULL);
    nsoption_set_int(max_fetchers,8);nsoption_set_int(max_fetchers_per_host,2);
    nsoption_set_charp(fb_toolbar_layout,strdup("q"));
    /* fx-mail round 2: no script in mail (Outlook Express 6 reads mail in the
     * Restricted sites zone, where Active scripting is disabled). */
    if(ciuki_mail_view)nsoption_set_bool(enable_javascript,false);
}
static const char *exit_reason;
static int exit_detail;
static bool exit_reported;
static void exit_fallback(void);
static int area_print_root(const char *root)
{
    return cp_areatest_root_valid(root) ? setenv("CIUKI_AREATEST_PRINT_ROOT",root,1):-1;
}
int ciuki_chrome_arguments(int *argc,char **argv)
{
    /* f6-22: every complete stderr line, NetSurf's own log included, leaves
     * as one write (see logline.h); C allows a line-buffered stderr. */
    static char stderr_buffer[1024];
    setvbuf(stderr,stderr_buffer,_IOLBF,sizeof(stderr_buffer));
    atexit(exit_fallback);
    /* fx-l10n: NetSurf picks <resources>/<language>/Messages and its about:
     * pages from LANGUAGE, LC_ALL, LC_MESSAGES, LANG (findfile.c). CiukiOS's
     * LANG names the regional formats, not the UI language, so the session's
     * UI language (<ciuki/intl.h>) goes first; an explicit LANGUAGE wins. */
    const char *language=getenv("LANGUAGE");
    if(!language || !language[0])setenv("LANGUAGE",ciuki_intl_language_code(),1);
    for(int i=1;i<*argc;) {
        const char *a=argv[i];bool consumed=false;
        if(!strncmp(a,"--areatest-print=",17)) {
            if(area_print_root(a+17)) {exit_reason="bad-arguments";return -1;}
            consumed=true;
        }
        else if(!strncmp(a,"--desktop-web=",14)) {
            if(!ciuki_browser_web_argument || ciuki_browser_web_argument(a+14)) { exit_reason="bad-arguments";return -1; }
            consumed=true;
        }
        else if(!strncmp(a,"--help-view=",12)) {
            if(ciuki_help_arguments(a+12)) { exit_reason="bad-arguments";return -1; }
            consumed=true;
        }
        else if(!strcmp(a,"--mail-view")) { ciuki_mail_view=true;consumed=true; }   /* fx-mail round 2, help_embed.h */
        else if(!strncmp(a,"--help-store-fd=",16)) {
            char *end;long n=strtol(a+16,&end,10);
            if(*end || n<3 || n>63) { exit_reason="bad-arguments";return -1; }
            ciuki_help_store=(int)n;consumed=true;
        }
        else if(!strncmp(a,"--channel-fd=",13)) {
            char *end;long n=strtol(a+13,&end,10);if(*end || n<3 || n>63) { exit_reason="bad-arguments";return -1; }
            ciuki_browser_channel=n;consumed=true;
        }
        else if(!strcmp(a,"--test=browser")) { test_requested=true;consumed=true; }
        /* The native printing witness needs a private writable browser
         * profile too. Consume it before upstream getopt sees it. */
        else if(!strncmp(a,"--ciuki-profile=",16)) {
            if(ciuki_profile_argument(a,&profile_path)<0) {exit_reason="bad-arguments";return -1;}
            profile_requested=true;consumed=true;
        }
#ifdef CIUKI_HOST
        else if(!strncmp(a,"--ciuki-resources=",18)) { ciuki_resource_path=a+18;consumed=true; }
        else if(!strncmp(a,"--ciuki-capture=",16)) { ciuki_capture_path=a+16;consumed=true; }
        else if(!strncmp(a,"--ciuki-capture-wait=",21)) { ciuki_capture_wait_ms=atoi(a+21);consumed=true; }
        else if(!strncmp(a,"--ciuki-capture-scroll=",23)) { ciuki_capture_scroll=atoi(a+23);consumed=true; }
        else if(!strncmp(a,"--ciuki-print-sink=",19)) { print_sink=a+19;consumed=true; }
        else if(!strcmp(a,"--ciuki-frame-bench")) { ciuki_frame_bench=true;consumed=true; }
        else if(!strncmp(a,"--ciuki-log=",12)) {
            ciuki_netsurf_log_path=a+12;consumed=true;
#ifndef CIUKI_HOST
            netsurf_log_named=true;
#endif
        }
        else if(!strncmp(a,"--ciuki-clock-scale=",20)) {
            /* f6-20 T23 model: charge host layouts as a slower CPU. */
            char *end;unsigned long n=strtoul(a+20,&end,10);if(*end || !n || n>1000000) { exit_reason="bad-arguments";return -1; }
            ciuki_layout_clock_scale=(uint32_t)n;consumed=true;
        }
#endif
        if(consumed) { memmove(argv+i,argv+i+1,(size_t)(*argc-i)*sizeof(*argv));(*argc)--; } else i++;
    }
#ifndef CIUKI_HOST
    select_user_paths(); /* logs follow USERPROFILE even with an explicit browser profile */
#endif
    /* Before netsurf_init registers the fetchers, which create the network
     * with the trust anchors the profile selects. */
    ciuki_test_arm();
    /* fx-nsresponsive (browser area round 2): a long text run's measurement
     * or paint is a UI slice point every 64 glyphs; installed before the
     * prefetch thread starts, so no other thread sees it change. */
    if(&ciuki_font_progress && ciuki_turn_font_progress)ciuki_font_progress=ciuki_turn_font_progress;
    /* fx-15: the body faces load while the rest of start-up runs. */
    if(!ciuki_capture_path && !ciuki_frame_bench)ciuki_font_prefetch();
    return 0;
}
int ciuki_chrome_start(void)
{
    if((ciuki_capture_path || ciuki_frame_bench) && !profile_requested)return 0;
    profile_ready=ciuki_profile_init(profile_path)==0;
    if(!profile_ready)return -1;
    char proxy_path[600];snprintf(proxy_path,sizeof(proxy_path),"%s/Proxy.cfg",profile_path);
    struct cp_internet_options *credentials=malloc(sizeof(*credentials));
    if(!credentials)return -1;
    /* Credentials from a global configuration are never used by the browser. */
    browser_internet.proxy_user[0]=browser_internet.proxy_password[0]=0;
    if(!internet_load(proxy_path,credentials) && !strcmp(credentials->proxy,browser_internet.proxy) && credentials->port==browser_internet.port) {
        strcpy(browser_internet.proxy_user,credentials->proxy_user);
        strcpy(browser_internet.proxy_password,credentials->proxy_password);
    }
    volatile unsigned char *secret=(void *)credentials;for(size_t i=0;i<sizeof(*credentials);i++)secret[i]=0;free(credentials);
    const char *bookmarks_path=ciuki_profile_path("Bookmarks.html");
    if(ciuki_profile_admit(bookmarks_path,512*1024,500) && errno!=ENOENT)return -1;
    hotlist_ready=hotlist_init(bookmarks_path,NULL)==NSERROR_OK;
    if(hotlist_ready && hotlist_iterate(NULL,NULL,count_bookmark,NULL)!=NSERROR_OK) {
        hotlist_fini();hotlist_ready=false;return -1;
    }
    if(hotlist_ready)(void)framebuffer_schedule(1000,profile_tick,NULL);
    window_register();(void)framebuffer_schedule(250,window_tick,NULL);
    return hotlist_ready?0:-1;
}
void ciuki_chrome_finish(void)
{
    ciuki_autodial_cancel(automatic_call);ciuki_autodial_release(automatic_call);automatic_call=NULL;
    wallpaper_menu_end();wallpaper_release();
    (void)framebuffer_schedule(-1,profile_tick,NULL);
    (void)framebuffer_schedule(-1,window_tick,NULL);
    (void)framebuffer_schedule(-1,tabs_tick,NULL);
    if(window_registered)ciuki_window_unregister(profile_path);
    window_registered=false;
    ciuki_navigation_free(&blocked_window);
    cp_ui_destroy(&printing);
    free(library);library=NULL;   /* fx-browser2-ui */
    downloads_finish();
    if(profile_ready) {
        int error=ciuki_profile_history_save();
        struct internet_profile_lock lock;
        if(ciuki_profile_transaction_begin(&lock))error=-1;
        else {
            if(ciuki_profile_replace("Choices",save_choices,NULL))error=-1;
            internet_profile_unlock(&lock);
        }
        if(error)
            fprintf(stderr,"NetSurf: unable to finish saving the profile.\n");
    }
    if(hotlist_ready)hotlist_fini();
    for(unsigned i=0;i<tabs.count;i++)tab_free(&tabs.tab[i]);
    ciuki_profile_fini();active=profile_ready=hotlist_ready=false;
}
void ciuki_chrome_exit_reason(const char *reason)
{
    if(exit_reason)return;
    if(reason) { exit_reason=reason;return; }
    struct ciuki_browser_surface *s=ciuki_browser_active;
    exit_reason=s && s->close_reason?s->close_reason:"quit-event";
    exit_detail=s && s->close_reason?s->close_detail:0;
}
/* Builds without the native fetcher (unit harnesses) report "unknown". */
__attribute__((weak)) const char *ciuki_net_state_word(void);
__attribute__((weak)) size_t ciuki_net_fetch_summary(char *,size_t);
__attribute__((weak)) unsigned ciuki_net_connect_retries(void);
__attribute__((weak)) unsigned ciuki_net_pump_deferrals(void);
__attribute__((weak)) void ciuki_js_cache_stats_get(struct ciuki_js_cache_stats *out);
__attribute__((format(printf,3,4)))
static int format_line(char *line,size_t size,const char *format,...)
{ va_list ap;va_start(ap,format);int n=ciuki_line_vformat(line,size,format,ap);va_end(ap);return n; }
static int exit_line(char *line,size_t size,bool surface)
{
    struct ciuki_browser_surface *s=surface?ciuki_browser_active:NULL;
    char fetches[128]=" ";
    if(!ciuki_net_fetch_summary || !ciuki_net_fetch_summary(fetches+1,sizeof(fetches)-1))fetches[0]=0;
    /* fx-nsperf: present work (DAMAGE messages, refused sends) and connects
     * retried after the system refused a socket. */
    return format_line(line,size,"[netsurf] exit reason=%s detail=%d layout_rejections=%u layout_max_us=%llu local_max_us=%llu remote_max_us=%llu input_overflows=%u keepalive_pumps=%u presents=%llu damage_messages=%llu present_refused=%llu box_slices=%llu box_elements=%llu box_slice_max_us=%llu box_element_max_us=%llu image_reuse=%u connect_retries=%u%s network=%s",
            exit_reason?exit_reason:"unknown",exit_detail,ciuki_layout_rejections,
            (unsigned long long)(ciuki_layout_max_ns/1000u),(unsigned long long)(ciuki_layout_local_max_ns/1000u),
            (unsigned long long)(ciuki_layout_remote_max_ns/1000u),s?s->overflows:0u,s?s->pumps:0u,
            (unsigned long long)(s?s->stats.presents:0),(unsigned long long)(s?s->stats.messages:0),(unsigned long long)(s?s->stats.refused:0),
            (unsigned long long)ciuki_box_slices,(unsigned long long)ciuki_box_elements,(unsigned long long)(ciuki_box_slice_max_ns/1000u),(unsigned long long)(ciuki_box_element_max_ns/1000u),ciuki_speculative_adoptions,
            ciuki_net_connect_retries?ciuki_net_connect_retries():0u,fetches,
            ciuki_net_state_word?ciuki_net_state_word():"unknown");
}
/* Appends "<UTC time> <line>"; past 64 KiB the file starts over. */
static void netsurf_log(const char *line)
{
    if(!ciuki_netsurf_log_path)return;
    char stamp[32]="unknown-time ";struct timespec now;struct tm utc;
    if(!clock_gettime(CLOCK_REALTIME,&now) && gmtime_r(&now.tv_sec,&utc))
        snprintf(stamp,sizeof(stamp),"%04d-%02d-%02dT%02d:%02d:%02dZ ",utc.tm_year+1900,utc.tm_mon+1,utc.tm_mday,utc.tm_hour,utc.tm_min,utc.tm_sec);
#ifndef CIUKI_HOST
    if(!netsurf_log_named) {
        /* The service starts the file over past the limit, like the file path. */
        size_t a=strlen(stamp),b=strlen(line);char *record=malloc(a+b);
        if(!record)return;
        memcpy(record,stamp,a);memcpy(record+a,line,b);
        int r=ciuki_system_log_write(CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",0,record,a+b,CIUKI_NETSURF_LOG_MAX);
        int error=errno;free(record);
        if(!r || (error!=ENOSYS && error!=ENODEV))return;
        /* sec-sysvc2: the profile's log folder, made on this first fallback. */
        if(ciuki_netsurf_log_path==user_log_path && !ensure_tree(user_log_dir))return;
    }
#endif
    struct stat st;int flags=O_WRONLY|O_CREAT|O_APPEND;
    if(!stat(ciuki_netsurf_log_path,&st) && st.st_size>=(off_t)CIUKI_NETSURF_LOG_MAX)flags=O_WRONLY|O_CREAT|O_TRUNC;
    int fd=open(ciuki_netsurf_log_path,flags,0666);if(fd<0)return;
    ciuki_write_all(fd,stamp,strlen(stamp));ciuki_write_all(fd,line,strlen(line));close(fd);
}
/* fx-11: net.c's fetch error records (stage, errno, TLS codes, RTC state),
 * at most 16 per browser session so a failing page cannot fill the file. */
void ciuki_netsurf_log_record(const char *line)
{
    static unsigned records;
    if(records>=16)return;
    records++;netsurf_log(line);
}
void ciuki_chrome_exit_report(void)
{
#ifndef CIUKI_HOST
    /* Called right before netsurf_exit(): see ciuki_js_exiting. */
    ciuki_js_exiting=true;
#endif
    char line[CIUKI_LOG_LINE_MAX];
    if(exit_reported || exit_line(line,sizeof(line),true)<=0)return;
    exit_reported=true;
    fflush(stderr);ciuki_write_all(2,line,strlen(line));
    netsurf_log(line);
    /* fx-nsresponsive: the longest UI turn (the browser's own input latency
     * bound, responsive.h), its main phase and the background step changes. */
    if(format_line(line,sizeof(line),"[netsurf] turns count=%llu long=%llu max_us=%llu phase=%s pump_max_us=%llu schedule_max_us=%llu input_max_us=%llu redraw_max_us=%llu present_max_us=%llu lowered=%llu raised=%llu refused=%llu slices=%llu over=%llu span_max_us=%llu band_presents=%llu",
            (unsigned long long)ciuki_turns.turns,(unsigned long long)ciuki_turns.long_turns,
            (unsigned long long)(ciuki_turns.max_ns/1000u),ciuki_turn_phase_name(ciuki_turns.max_phase),
            (unsigned long long)(ciuki_turns.max_phase_ns[CIUKI_TURN_PUMP]/1000u),
            (unsigned long long)(ciuki_turns.max_phase_ns[CIUKI_TURN_SCHEDULE]/1000u),
            (unsigned long long)(ciuki_turns.max_phase_ns[CIUKI_TURN_INPUT]/1000u),
            (unsigned long long)(ciuki_turns.max_phase_ns[CIUKI_TURN_REDRAW]/1000u),
            (unsigned long long)(ciuki_turns.max_phase_ns[CIUKI_TURN_PRESENT]/1000u),
            (unsigned long long)ciuki_turns.lowered,(unsigned long long)ciuki_turns.raised,
            (unsigned long long)ciuki_turns.refused,(unsigned long long)ciuki_turns.slices,
            (unsigned long long)ciuki_turns.over_budget,(unsigned long long)(ciuki_turns.span_max_ns/1000u),
            (unsigned long long)ciuki_turns.band_presents)>0) {
        ciuki_write_all(2,line,strlen(line));
        netsurf_log(line);
    }
    /* fx-nsresponsive round 3: where the browser's CPU went (budget time,
     * exclusive per kind, responsive.h) and the longest turns, by phase and
     * by kind: the T23 evidence of what a long turn ran. The serial console
     * (stderr) only: NETSURF.LOG keeps one exit and one turns line per run. */
    char work[160];
    ciuki_work_format(work,sizeof(work),ciuki_work_total_ns);
    if(format_line(line,sizeof(line),"[netsurf] work busy_us=%llu%s pump_deferrals=%u pump_phase_max_us=%llu",
            (unsigned long long)(ciuki_turns.busy_ns/1000u),work,
            ciuki_net_pump_deferrals?ciuki_net_pump_deferrals():0u,
            (unsigned long long)(ciuki_turns.pump_phase_max_ns/1000u))>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    /* Browser area round 3: history saves on their own thread (profile.c). */
    struct ciuki_profile_save_stats saves={0};
    ciuki_profile_save_stats_get(&saves);   /* kept after ciuki_profile_fini */
    if(format_line(line,sizeof(line),"[netsurf] history saves=%llu ok=%llu failed=%llu folded=%llu waits=%llu own_tokens=%llu sync=%llu max_us=%llu",
            (unsigned long long)saves.started,(unsigned long long)saves.saved,(unsigned long long)saves.failed,
            (unsigned long long)saves.folded,(unsigned long long)saves.waits,(unsigned long long)saves.own_tokens,
            (unsigned long long)saves.sync_fallbacks,(unsigned long long)saves.max_us)>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    /* Browser area round 3: the yield turns inside layout passes (responsive.h)
     * and gap_max_us, the longest work between two turns that handled input. */
    if(format_line(line,sizeof(line),"[netsurf] yields count=%llu packets=%llu held=%llu max_us=%llu gap_max_us=%llu layout_gap_max_us=%llu",
            (unsigned long long)ciuki_turns.yields,(unsigned long long)ciuki_turns.yield_packets,
            (unsigned long long)ciuki_turns.yield_held,(unsigned long long)(ciuki_turns.yield_max_ns/1000u),
            (unsigned long long)(ciuki_turns.gap_max_ns/1000u),(unsigned long long)(ciuki_turns.layout_gap_max_ns/1000u))>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    /* Browser area round 4: the scrolls of the last frame inside operations
     * (gui.c), the commands that cut an operation, the input-to-screen lag
     * (surface.c) and the profile refreshes off the UI thread (profile.c).
     * The serial console only, as above (NETSURF.LOG keeps two lines a run). */
    struct ciuki_async_stats async={0};
    if(ciuki_frontend_async_stats)ciuki_frontend_async_stats(&async);
    /* round 5: hwheels (the horizontal wheel), fills and the fill colour of
     * the uncovered strips (the page's canvas colour at the last paint) */
    if(format_line(line,sizeof(line),"[netsurf] async scrolls=%llu px=%llu wheels=%llu hwheels=%llu bar_events=%llu markers=%llu cut_paints=%llu catch_ups=%llu fills=%llu fill=%06x max_us=%llu",
            (unsigned long long)async.scrolls,(unsigned long long)async.px,(unsigned long long)async.wheels,
            (unsigned long long)async.hwheels,(unsigned long long)async.bar_events,(unsigned long long)async.markers,
            (unsigned long long)async.cut_paints,(unsigned long long)async.catch_ups,(unsigned long long)async.fills,
            (unsigned)async.fill_rgb,(unsigned long long)(async.max_ns/1000u))>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    if(format_line(line,sizeof(line),"[netsurf] cancels requests=%llu layouts=%llu scripts=%llu paints=%llu pumps=%llu kept_layouts=%llu cut_max_us=%llu max_us=%llu resumes=%llu resume_max_us=%llu",
            (unsigned long long)ciuki_turns.cancels,(unsigned long long)ciuki_turns.cancel_layouts,
            (unsigned long long)ciuki_turns.cancel_scripts,(unsigned long long)ciuki_turns.cancel_paints,
            (unsigned long long)ciuki_turns.cancel_pumps,(unsigned long long)ciuki_turns.cancel_kept_layouts,
            (unsigned long long)(ciuki_turns.cancel_cut_max_ns/1000u),(unsigned long long)(ciuki_turns.cancel_max_ns/1000u),
            (unsigned long long)ciuki_turns.resumes,(unsigned long long)(ciuki_turns.resume_max_ns/1000u))>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    if(format_line(line,sizeof(line),"[netsurf] lag samples=%llu max_us=%llu over_frame=%llu scroll_samples=%llu scroll_max_us=%llu scroll_over_frame=%llu frame_us=%u",
            (unsigned long long)ciuki_browser_lag.samples,(unsigned long long)(ciuki_browser_lag.max_ns/1000u),
            (unsigned long long)ciuki_browser_lag.over_frame,(unsigned long long)ciuki_browser_lag.scroll_samples,
            (unsigned long long)(ciuki_browser_lag.scroll_max_ns/1000u),(unsigned long long)ciuki_browser_lag.scroll_over_frame,
            (unsigned)(CIUKI_BROWSER_FRAME_NS/1000u))>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    struct ciuki_profile_refresh_stats refresh={0};
    ciuki_profile_refresh_stats_get(&refresh);
    /* round 5: bookmarks parsed off the UI thread, left to it, read on it */
    if(format_line(line,sizeof(line),"[netsurf] profile refreshes=%llu unchanged=%llu adopted=%llu bookmarks=%llu parsed=%llu unparsed=%llu fallbacks=%llu read_max_us=%llu failed=%llu ui_max_us=%llu max_us=%llu",
            (unsigned long long)refresh.started,(unsigned long long)refresh.unchanged,(unsigned long long)refresh.adopted,
            (unsigned long long)refresh.bookmarks,(unsigned long long)refresh.bookmarks_parsed,(unsigned long long)refresh.bookmarks_unparsed,
            (unsigned long long)refresh.bookmarks_fallbacks,(unsigned long long)refresh.bookmarks_read_max_us,
            (unsigned long long)refresh.failed,(unsigned long long)refresh.ui_max_us,
            (unsigned long long)refresh.max_us)>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    /* Scripts compiled once and in the background (js_bytecode.h). */
    struct ciuki_js_cache_stats js={0};
    if(ciuki_js_cache_stats_get)ciuki_js_cache_stats_get(&js);
    if(format_line(line,sizeof(line),"[netsurf] jscache hits=%llu misses=%llu stores=%llu evictions=%llu entries=%llu bytes=%llu jobs=%llu jobs_ok=%llu jobs_failed=%llu jobs_abandoned=%llu joins=%llu job_max_ms=%llu job_bytes_max=%llu",
            (unsigned long long)js.hits,(unsigned long long)js.misses,(unsigned long long)js.stores,
            (unsigned long long)js.evictions,(unsigned long long)js.entries,(unsigned long long)js.bytes,
            (unsigned long long)js.jobs,(unsigned long long)js.jobs_ok,(unsigned long long)js.jobs_failed,
            (unsigned long long)js.jobs_abandoned,(unsigned long long)js.joins,(unsigned long long)js.job_max_ms,(unsigned long long)js.job_bytes_max)>0) {
        ciuki_write_all(2,line,strlen(line));
    }
    for(unsigned i=0;i<CIUKI_TURN_TOP && ciuki_turn_top[i].ns;i++) {
        const struct ciuki_turn_record *r=&ciuki_turn_top[i];
        ciuki_work_format(work,sizeof(work),r->work_ns);
        if(format_line(line,sizeof(line),"[netsurf] turn top rank=%u us=%llu pump_us=%llu schedule_us=%llu input_us=%llu redraw_us=%llu present_us=%llu%s",
                i+1,(unsigned long long)(r->ns/1000u),
                (unsigned long long)(r->phase_ns[CIUKI_TURN_PUMP]/1000u),(unsigned long long)(r->phase_ns[CIUKI_TURN_SCHEDULE]/1000u),
                (unsigned long long)(r->phase_ns[CIUKI_TURN_INPUT]/1000u),(unsigned long long)(r->phase_ns[CIUKI_TURN_REDRAW]/1000u),
                (unsigned long long)(r->phase_ns[CIUKI_TURN_PRESENT]/1000u),work)>0) {
            ciuki_write_all(2,line,strlen(line));
        }
    }
}
/* die() and early returns: stderr already has their message; the log file
 * still gets an exit line. The surface may be gone, so it is not read. */
static void exit_fallback(void)
{
    char line[CIUKI_LOG_LINE_MAX];
    if(exit_reported)return;
    exit_reported=true;
    if(!exit_reason)exit_reason="fatal";
    if(exit_line(line,sizeof(line),false)>0)netsurf_log(line);
}
void ciuki_chrome_capture(void *context)
{
#ifdef CIUKI_HOST
    if(!ciuki_capture_path)return;
    if(print_sink) {
        struct cp_page page={144,216,0,12,18,12,18,2,0,0};
        FILE *sink=fopen(print_sink,"wb");
        int result=sink?ciuki_print_render(browser(),sink,CP_POSTSCRIPT,&page):-1;
        if(sink && fclose(sink))result=-1;
        fprintf(stderr,"NetSurf print sink: result=%d\n",result);
    }
    extern unsigned ciuki_file_slices;
    {
        extern size_t ciuki_js_peak(void),ciuki_js_charged(void);
        fprintf(stderr,"NetSurf local capture: layout_max_ns=%llu local_max_ns=%llu remote_max_ns=%llu clock_scale=%u file_slices=%u js_peak=%zu js_charged=%zu\n",
            (unsigned long long)ciuki_layout_max_ns,(unsigned long long)ciuki_layout_local_max_ns,
            (unsigned long long)ciuki_layout_remote_max_ns,(unsigned)ciuki_layout_clock_scale,ciuki_file_slices,
            ciuki_js_peak(),ciuki_js_charged());
    }
    if(browser())fprintf(stderr,"NetSurf local title: %s\n",browser_window_get_title(browser()));
    nsfb_t *fb=context;uint8_t *pixels;int stride;
    nsfb_get_buffer(fb,&pixels,&stride);
    int w,h;nsfb_get_geometry(fb,&w,&h,NULL);
    FILE *out=fopen(ciuki_capture_path,"wb");if(!out)return;
    for(int y=0;y<h;y++)fwrite(pixels+(size_t)y*stride,4,w,out);
    fclose(out);
#else
    (void)context;
#endif
}

/* Called before a document enables its script engine, including frames. */
bool ciuki_chrome_scripts(const char *host)
{ return internet_allowed(&browser_internet,host?host:"",INTERNET_SCRIPT); }

bool ciuki_chrome_forms(const char *host)
{
    bool allowed=internet_allowed(&browser_internet,host?host:"",INTERNET_FORM);
    if(!allowed)ciuki_chrome_status(_("Form submission is disabled for this security zone."));
    return allowed;
}

const struct cp_internet_options *ciuki_chrome_internet(void) { return &browser_internet; }

/* fx-browser2-js round 5: the language list whose first tag selects the default encoding of a document that names none
 * (HTML "determining the character encoding" step 9): the Internet Options language list the browser also sends as
 * Accept-Language; the host build lets a test choose it with CIUKI_NETSURF_LANGUAGES. "" means windows-1252. */
const char *ciuki_charset_language(void)
{
#ifdef CIUKI_HOST
    const char *test=getenv("CIUKI_NETSURF_LANGUAGES");
    if(test) return test;
#endif
    return browser_internet.languages[0] ? browser_internet.languages : "";
}

#ifdef CIUKI_HOST
/* Browser area round 5 host evidence (tests/host/netsurf/test_responsive.py
 * BookmarksTests): with CIUKI_NETSURF_BOOKMARKS_PROBE=<Bookmarks.html> the
 * real NetSurf core builds the hotlist from the file both ways, the UI
 * thread's reader of rounds 1-4 (hotlist_init: read, libdom parse, tree)
 * and round 5's (the file read and parsed as the check's thread does,
 * then ciuki_hotlist_init_records on the UI thread), dumps both trees and
 * reports whether they are identical and what each step costs on the turn
 * clock (the T23 model on the host: UI-thread CPU time x the clock scale). */
struct bookmarks_dump { char *text; size_t used, cap; unsigned entries, folders; };
static void dump_put(struct bookmarks_dump *d,const char *a,const char *b)
{
    size_t need=strlen(a)+(b?strlen(b):0)+2;
    if(d->used+need>d->cap) {
        size_t cap=d->cap?d->cap*2:65536;
        while(cap<d->used+need)cap*=2;
        char *t=realloc(d->text,cap);
        if(!t)abort();
        d->text=t;d->cap=cap;
    }
    d->used+=(size_t)sprintf(d->text+d->used,"%s%s\n",a,b?b:"");
}
static nserror dump_enter(void *ctx,const char *title) { struct bookmarks_dump *d=ctx;d->folders++;dump_put(d,"F ",title);return NSERROR_OK; }
static nserror dump_leave(void *ctx) { dump_put(ctx,"L",NULL);return NSERROR_OK; }
static nserror dump_address(void *ctx,nsurl *url,const char *title)
{
    struct bookmarks_dump *d=ctx;d->entries++;
    dump_put(d,"E ",nsurl_access(url));dump_put(d,"  ",title);return NSERROR_OK;
}
static uint64_t probe_now(void) { return ciuki_turn_clock?ciuki_turn_clock():0; }
static uint64_t probe_us(uint64_t t0,uint64_t t1) { return t1>=t0 && ciuki_turn_charged?ciuki_turn_charged(t1-t0)/1000u:0; }
void ciuki_chrome_bookmarks_probe(const char *path);
void ciuki_chrome_bookmarks_probe(const char *path)
{
    /* the window's own hotlist steps aside and comes back after */
    bool had=hotlist_ready;
    if(had) { hotlist_fini();hotlist_ready=false; }
    uint64_t old_us[3],read_us[3],records_us[3];
    struct bookmarks_dump old_dump={0},new_dump={0};
    int parsed=-2;
    size_t records=0;
    char export_path[600];
    bool exported=false;
    for(unsigned run=0;run<3;run++) {
        /* rounds 1-4: everything on the UI thread */
        uint64_t t0=probe_now();
        bool ok=hotlist_init(path,NULL)==NSERROR_OK;
        uint64_t t1=probe_now();
        old_us[run]=probe_us(t0,t1);
        if(run==0 && ok) {
            (void)hotlist_iterate(&old_dump,dump_enter,dump_address,dump_leave);
            /* NetSurf's own writer: its file must read back as the same tree */
            snprintf(export_path,sizeof(export_path),"%s.export",path);
            exported=hotlist_export(export_path,NULL)==NSERROR_OK;
        }
        if(ok)hotlist_fini();
        /* round 5: read and parse (the check's thread), then the tree */
        t0=probe_now();
        struct ciuki_bookmark_list list={0};
        FILE *in=fopen(path,"rb");
        char *data=NULL;size_t size=0;
        if(in) {
            if(!fseek(in,0,SEEK_END) && (size=(size_t)ftell(in))>0 && !fseek(in,0,SEEK_SET) && (data=malloc(size)) &&
               fread(data,1,size,in)==size)parsed=ciuki_bookmarks_parse(data,size,&list);
            fclose(in);
        }
        free(data);
        t1=probe_now();
        read_us[run]=probe_us(t0,t1);
        records=list.count;
        t0=probe_now();
        ok=!parsed && ciuki_hotlist_init_records(list.records,list.count,NULL)==NSERROR_OK;
        t1=probe_now();
        records_us[run]=probe_us(t0,t1);
        ciuki_bookmarks_free(&list);
        if(run==0 && ok)(void)hotlist_iterate(&new_dump,dump_enter,dump_address,dump_leave);
        if(ok)hotlist_fini();
    }
    /* the middle of three runs */
    for(unsigned i=0;i<3;i++)for(unsigned j=i+1;j<3;j++) {
        uint64_t *v[3]={old_us,read_us,records_us};
        for(unsigned k=0;k<3;k++)if(v[k][j]<v[k][i]) { uint64_t t=v[k][i];v[k][i]=v[k][j];v[k][j]=t; }
    }
    bool same=old_dump.used==new_dump.used && old_dump.used && !memcmp(old_dump.text,new_dump.text,old_dump.used);
    /* the export read back by the round 5 path */
    int export_same=-1;
    if(exported) {
        struct ciuki_bookmark_list list={0};
        struct bookmarks_dump dump={0};
        FILE *in=fopen(export_path,"rb");
        char *data=NULL;size_t size=0;
        int r=-2;
        if(in) {
            if(!fseek(in,0,SEEK_END) && (size=(size_t)ftell(in))>0 && !fseek(in,0,SEEK_SET) && (data=malloc(size)) &&
               fread(data,1,size,in)==size)r=ciuki_bookmarks_parse(data,size,&list);
            fclose(in);
        }
        free(data);
        if(!r && ciuki_hotlist_init_records(list.records,list.count,NULL)==NSERROR_OK) {
            (void)hotlist_iterate(&dump,dump_enter,dump_address,dump_leave);
            hotlist_fini();
        }
        ciuki_bookmarks_free(&list);
        export_same=dump.used==old_dump.used && dump.used && !memcmp(dump.text,old_dump.text,dump.used);
        free(dump.text);
        unlink(export_path);
    }
    fprintf(stderr,"[netsurf] bookmarks probe parsed=%d records=%zu entries=%u folders=%u same=%d export_same=%d old_ui_us=%llu thread_read_parse_us=%llu records_ui_us=%llu\n",
        parsed,records,old_dump.entries,old_dump.folders,same,export_same,(unsigned long long)old_us[1],(unsigned long long)read_us[1],
        (unsigned long long)records_us[1]);
    if(!same && getenv("CIUKI_NETSURF_BOOKMARKS_DUMP")) {
        FILE *o=fopen(getenv("CIUKI_NETSURF_BOOKMARKS_DUMP"),"w");
        if(o) { fwrite(old_dump.text,1,old_dump.used,o);fputs("=====\n",o);if(new_dump.text)fwrite(new_dump.text,1,new_dump.used,o);fclose(o); }
    }
    free(old_dump.text);free(new_dump.text);
    if(had)hotlist_ready=hotlist_init(ciuki_profile_path("Bookmarks.html"),NULL)==NSERROR_OK;
}
#endif
