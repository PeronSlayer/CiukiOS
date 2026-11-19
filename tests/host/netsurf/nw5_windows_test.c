/* fx-bc-nw5: named windows across browser processes and the cross-process
 * WindowProxy, through the real core, Duktape and frontend. Another window
 * process is a live child registered in the profile's window registry.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include "content/fetch.h"
#include "content/handlers/html/private.h"
#include "content/handlers/html/interaction.h"
#include "content/handlers/html/box.h"
#include "content/handlers/html/box_construct.h"
#include "content/handlers/html/box_inspect.h"
#include "content/handlers/html/form_internal.h"
static unsigned sent;
static char sent_address[DESK_ARG_MAX+1];
uint32_t __wrap_du3_request(struct du3_connection *c,unsigned opcode,uint32_t w,uint32_t generation,
                          const void *payload,unsigned bytes,int fd)
{
    (void)c;(void)w;(void)generation;(void)fd;
    if(opcode!=DESK_LAUNCH)return 1;
    assert(bytes>=4 && desk_get32(payload)==bytes-4 && bytes-4<sizeof(sent_address));
    memcpy(sent_address,(const char *)payload+4,bytes-4);sent_address[bytes-4]=0;return ++sent;
}
static void launch_done(void)
{ struct desk_packet answer={.request=launch_request,.index=DESK_LAUNCH,.result=0};ciuki_chrome_launch_result(&answer); }
static pid_t other;
static const char other_handle[]="00112233aabbccdd";
/* The other window's queued commands, in arrival order of their kinds. */
static unsigned take_commands(char kinds[8][16],char arguments[8][32])
{
    char folder[700];snprintf(folder,sizeof(folder),"%s/Windows",profile_path);
    DIR *d=opendir(folder);assert(d);char prefix[40];snprintf(prefix,sizeof(prefix),"M-%ld-",(long)other);
    unsigned n=0;struct dirent *x;
    while((x=readdir(d)) && n<8) {
        if(strncmp(x->d_name,prefix,strlen(prefix)))continue;
        char path[800],text[128];snprintf(path,sizeof(path),"%s/%s",folder,x->d_name);
        FILE *f=fopen(path,"r");assert(f);size_t got=fread(text,1,sizeof(text)-1,f);fclose(f);text[got]=0;unlink(path);
        assert(!strncmp(text,"CiukiWindowCommand1\n",20));
        char *a=text+20,*b=strchr(a,'\n');assert(b);*b++=0;char *c=strchr(b,'\n');assert(c);*c=0;
        strcpy(kinds[n],a);strcpy(arguments[n],b);n++;
    }
    closedir(d);return n;
}
static unsigned count_kind(char kinds[8][16],unsigned n,const char *kind)
{ unsigned c=0;for(unsigned i=0;i<n;i++)if(!strcmp(kinds[i],kind))c++;return c; }
static void check_navigation(const char *token,const char *url)
{
    struct ciuki_navigation n;assert(!ciuki_navigation_read(profile_path,token,&n));
    assert(!strcmp(nsurl_access(n.url),url));ciuki_navigation_free(&n);
}
static void click(struct hlcache_handle *page,struct browser_window *bw,const char *element)
{
    html_content *html=(html_content *)hlcache_handle_get_content(page);
    dom_string *id=NULL;dom_element *button=NULL;
    assert(dom_string_create((const uint8_t *)element,strlen(element),&id)==DOM_NO_ERR);
    assert(dom_document_get_element_by_id(html->document,id,&button)==DOM_NO_ERR && button);
    struct box *b=box_for_node((dom_node *)button);assert(b);int x,y;box_coords(b,&x,&y);
    dom_node_unref(button);dom_string_unref(id);
    assert(html_mouse_action(hlcache_handle_get_content(page),bw,BROWSER_MOUSE_CLICK_1,x+5,y+5)==NSERROR_OK);
}
/* The page reports results through window.name (browser_window_get_name). */
static const char *title(struct browser_window *bw) { const char *t=NULL;browser_window_get_name(bw,&t);return t?t:""; }
static bool checked;
bool __wrap_nsfb_event(nsfb_t *fb,nsfb_event_t *e,int timeout)
{
    (void)timeout;
    struct hlcache_handle *page=window_list?browser_window_get_content(window_list->bw):NULL;
    if(page && content_get_status(page)==CONTENT_STATUS_DONE && !checked) {
        checked=true;
        static struct ciuki_browser_surface fake;uint8_t *pixels;int stride;
        assert(!nsfb_get_buffer(fb,&pixels,&stride));
        fake.current.back=(uint32_t *)pixels;fake.current.info.width=640;fake.current.info.height=480;
        fake.ready=true;ciuki_chrome_init(&fake);
        struct browser_window *bw=window_list->bw;
        /* One click runs its handler once (libdom dispatched the target's
         * listeners in the target and bubbling phases: twice). */
        click(page,bw,"counter");assert(!strcmp(title(bw),"clicks 1"));
        /* This window registered itself when the profile opened. */
        assert(profile_ready && window_registered && ciuki_window_handle_valid(own_window.handle));
        /* Another browser window process named "reports", opened by a link. */
        other=fork();assert(other>=0);
        if(!other) { prctl(PR_SET_PDEATHSIG,SIGKILL);close(0);close(1);close(2);pause();_exit(0); }
        char folder[700],path[800];snprintf(folder,sizeof(folder),"%s/Windows",profile_path);
        snprintf(path,sizeof(path),"%s/W-%ld",folder,(long)other);
        FILE *f=fopen(path,"w");assert(f);fprintf(f,"CiukiWindowName1\n%s\n0\nreports\n",other_handle);fclose(f);
        char kinds[8][16],arguments[8][32];
        /* A link with target="reports" reaches the existing window: no new
         * window, a single-use record, no pop-up blocking needed. */
        nsurl *url=NULL;assert(nsurl_create("https://target.example/link",&url)==NSERROR_OK);
        assert(browser_window_find_target(bw,"reports",0)==bw && pending_target[0]);
        assert(browser_window_navigate(bw,url,NULL,BW_NAVIGATE_HISTORY,NULL,NULL,NULL)==NSERROR_OK);nsurl_unref(url);
        assert(!sent && browser_window_get_content(bw)==page);
        unsigned n=take_commands(kinds,arguments);
        assert(n==2 && count_kind(kinds,n,"navigate")==1 && count_kind(kinds,n,"focus")==1);
        for(unsigned i=0;i<n;i++)if(!strcmp(kinds[i],"navigate"))check_navigation(arguments[i],"https://target.example/link");
        /* A form posted to "reports" carries its body in the record. */
        html_content *html=(html_content *)hlcache_handle_get_content(page);assert(html->forms);
        assert(nsurl_create("https://target.example/form",&url)==NSERROR_OK);
        assert(browser_window_find_target(bw,"reports",0)==bw);
        assert(form_submit(url,bw,html->forms,NULL)==NSERROR_OK);nsurl_unref(url);
        n=take_commands(kinds,arguments);assert(n==2 && !sent);
        for(unsigned i=0;i<n;i++)if(!strcmp(kinds[i],"navigate")) {
            struct ciuki_navigation record;assert(!ciuki_navigation_read(profile_path,arguments[i],&record));
            assert(record.post && !strcmp(record.post,"dog=Ciuki"));ciuki_navigation_free(&record);
        }
        /* An unknown name opens a new tab of this window that carries the name (fx-browser2-ui round 3: a link
         * to a new window is a tab); no browser window process is started. */
        assert(nsurl_create("about:blank",&url)==NSERROR_OK);
        ciuki_chrome_activation(true);
        assert(browser_window_find_target(bw,"helpwin",BROWSER_MOUSE_CLICK_1)==bw);
        assert(browser_window_navigate(bw,url,NULL,BW_NAVIGATE_HISTORY,NULL,NULL,NULL)==NSERROR_OK);nsurl_unref(url);
        ciuki_chrome_activation(false);
        assert(!sent && tabs.count==2 && tabs.active==1);
        {
            const char *tab_name=NULL;assert(browser_window_get_name(tabs.tab[1].handle,&tab_name)==NSERROR_OK && tab_name && !strcmp(tab_name,"helpwin"));
        }
        tab_close(1);assert(tabs.count==1 && window_list->bw==bw);
        /* A window.open() that asks for a pop-up window (features) starts a browser window that carries the name
         * and the script flag. */
        assert(nsurl_create("https://target.example/new",&url)==NSERROR_OK);
        ciuki_chrome_activation(true);
        char popup_handle[17];
        assert(ciuki_chrome_script_open_features(url,"","helpwin","width=300,height=200",popup_handle)==2);nsurl_unref(url);
        ciuki_chrome_activation(false);
        assert(sent==1 && !strncmp(sent_address,"about:ciuki-window/",19));
        struct ciuki_navigation record;assert(!ciuki_navigation_read(profile_path,sent_address+19,&record));
        assert(!strcmp(record.name,"helpwin") && ciuki_window_handle_valid(record.handle) && record.script && !strcmp(record.handle,popup_handle));
        ciuki_navigation_free(&record);launch_done();
        /* window.open(url, "reports") from a click: a WindowProxy whose
         * closed, name, location and focus act on the other process; close()
         * is refused because a link, not a script, opened that window. */
        click(page,bw,"use-reports");
        assert(!strcmp(title(bw),"proxy reports open"));
        n=take_commands(kinds,arguments);
        assert(count_kind(kinds,n,"navigate")==2 && count_kind(kinds,n,"focus")==2 && !count_kind(kinds,n,"close") && sent==1);
        /* window.open("", "reports") returns the window without navigating it. */
        click(page,bw,"peek-reports");assert(!strcmp(title(bw),"peek reports"));
        n=take_commands(kinds,arguments);assert(!count_kind(kinds,n,"navigate"));
        /* Once that process is gone, the proxy reports closed and its entry is removed. */
        kill(other,SIGKILL);waitpid(other,NULL,0);
        click(page,bw,"check-closed");assert(!strcmp(title(bw),"closed true"));
        assert(access(path,F_OK));
        /* A script-opened new window: the proxy may close it. */
        click(page,bw,"open-script");assert(sent==2 && !strcmp(title(bw),"script window"));
        assert(!ciuki_navigation_read(profile_path,sent_address+19,&record) && record.script && !strcmp(record.name,"tool"));
        char script_handle[17];strcpy(script_handle,record.handle);ciuki_navigation_free(&record);launch_done();
        /* fx-browser2-ui round 3, through the real script engine: window.open() without pop-up features is a tab of this
         * window, and its WindowProxy answers for it; with noopener the tab opens and the script gets null. */
        click(page,bw,"open-tab");assert(!strcmp(title(bw),"tab jstab open") && tabs.count==2 && tabs.active==1 && tabs.tab[1].script && sent==2);
        tab_close(1);assert(tabs.count==1 && tabs.active==0 && window_list->bw==bw);
        click(page,bw,"open-quiet");assert(!strcmp(title(bw),"quiet null") && tabs.count==2 && sent==2);
        tab_close(1);assert(tabs.count==1 && window_list->bw==bw);
        /* Without a click the same open is blocked and returns null. */
        assert(ciuki_chrome_script_open_named(html->base_url,"/later","later",script_handle)==0 && blocked_window.url);
        /* window.name and _self target this window itself. */
        click(page,bw,"rename");window_poll();
        f=fopen(path,"r");assert(!f); /* the dead entry stays removed */
        char own_path[800];snprintf(own_path,sizeof(own_path),"%s/W-%ld",folder,(long)getpid());
        f=fopen(own_path,"r");assert(f);char text[256];size_t got=fread(text,1,sizeof(text)-1,f);fclose(f);text[got]=0;
        assert(strstr(text,"\nrenamed\n"));
        /* Commands from another window: navigate this one, then close it
         * (allowed only when a script opened this window). */
        struct ciuki_navigation incoming;assert(nsurl_create("https://target.example/incoming",&url)==NSERROR_OK);
        assert(ciuki_navigation_copy(&incoming,url,NULL,NULL,NULL));nsurl_unref(url);
        char token[32];assert(!ciuki_navigation_write(profile_path,&incoming,token));ciuki_navigation_free(&incoming);
        assert(!ciuki_window_send(profile_path,getpid(),"close",""));
        own_window.script=false;window_poll();assert(!fake.closed);
        assert(!ciuki_window_send(profile_path,getpid(),"navigate",token));window_poll();
        assert(ciuki_navigation_read(profile_path,token,&incoming)==-1); /* consumed by the navigation */
        assert(!ciuki_window_send(profile_path,getpid(),"close",""));own_window.script=true;window_poll();assert(fake.closed);
        puts("PASS fx-bc-nw5 named windows: one handler run per click, link/form targets reach another process, new named windows, WindowProxy closed/name/location/focus/close policy, blocking, window.name, incoming commands");
        active=false;
    }
    memset(e,0,sizeof(*e));return false;
}
int __real_main(int,char **);
int __wrap_main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);int result=__real_main(argc,argv);assert(checked);
    if(other>0) { kill(other,SIGKILL);waitpid(other,NULL,0); }
    return result;
}
