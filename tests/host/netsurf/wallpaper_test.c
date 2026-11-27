/* SPDX-License-Identifier: GPL-2.0-only
 * Production picture context/persistence path; upstream content and launch
 * transport are fixtures. No network, browser build, guest or leak override. */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
fbtk_widget_t *fbtk;
void fbtk_request_redraw(fbtk_widget_t *w) { (void)w; }
void du_dialog_close(struct du_ui *u) { (void)u;abort(); }
const char *download_context_get_filename(const download_context *c) { (void)c;abort(); }
unsigned long long int download_context_get_total_length(const download_context *c) { (void)c;abort(); }
void download_context_destroy(download_context *c) { (void)c;abort(); }
struct nsurl *download_context_get_url(const download_context *c) { (void)c;abort(); }
lwc_string *nsurl_get_component(const nsurl *url,nsurl_component part) { (void)url;(void)part;abort(); }
void lwc_string_destroy(lwc_string *string) { (void)string;abort(); }
int ciuki_download_begin(struct ciuki_download_store *s,const char *d,const char *n) { (void)s;(void)d;(void)n;abort(); }
int ciuki_download_write(struct ciuki_download_store *s,const void *b,size_t n) { (void)s;(void)b;(void)n;abort(); }
int ciuki_download_complete(struct ciuki_download_store *s) { (void)s;abort(); }
void ciuki_download_discard(struct ciuki_download_store *s) { (void)s;abort(); }
void ciuki_download_task_abandon(struct ciuki_download_task *t) { (void)t;abort(); }
/* fx-suitereds: since fx-nsresponsive the picture menu is the page context
 * menu (context_actions.inc, items from the production context_menu.c). Its
 * hit queries answer an image with no editor state, history or page source;
 * the library, profile and URL functions linked by the chrome are never
 * reached by this flow and refuse loudly. */
browser_editor_flags browser_window_get_editor_flags(struct browser_window *bw) { assert(bw);return BW_EDITOR_NONE; }
bool browser_window_back_available(struct browser_window *bw) { assert(bw);return false; }
bool browser_window_forward_available(struct browser_window *bw) { assert(bw);return false; }
struct hlcache_handle *browser_window_get_content(struct browser_window *bw) { assert(bw);return NULL; }
void browser_window_mouse_click(struct browser_window *bw,browser_mouse_state m,int x,int y) { (void)bw;(void)m;(void)x;(void)y;abort(); }
void ciuki_chrome_ui_library_fill(struct du_ui *u,struct ciuki_library *l,uint64_t now,int tz,unsigned select)
{ (void)u;(void)l;(void)now;(void)tz;(void)select;abort(); }
const char *ciuki_chrome_ui_library_query(const struct du_ui *u) { (void)u;abort(); }
void ciuki_download_log_add(struct ciuki_download_log *l,const char *n,const char *p,uint64_t b,uint64_t w,int st)
{ (void)l;(void)n;(void)p;(void)b;(void)w;(void)st;abort(); }
int ciuki_download_log_read(struct ciuki_download_log *l,FILE *in) { (void)l;(void)in;abort(); }
int ciuki_download_log_write(const struct ciuki_download_log *l,FILE *out) { (void)l;(void)out;abort(); }
int ciuki_library_add(struct ciuki_library *l,const char *u,const char *t,uint64_t w,uint64_t b,int st)
{ (void)l;(void)u;(void)t;(void)w;(void)b;(void)st;abort(); }
int ciuki_library_add_live(struct ciuki_library *l,const char *n,uint64_t b,uint64_t t,int st,int slot)
{ (void)l;(void)n;(void)b;(void)t;(void)st;(void)slot;abort(); }
int ciuki_library_add_node(struct ciuki_library *l,const char *u,const char *t,int node,int parent,unsigned depth,int folder)
{ (void)l;(void)u;(void)t;(void)node;(void)parent;(void)depth;(void)folder;abort(); }
void ciuki_library_reset(struct ciuki_library *l,enum ciuki_library_page page,const char *q) { (void)l;(void)page;(void)q;abort(); }
const char *ciuki_profile_history_at(unsigned i,uint64_t *visited) { (void)i;(void)visited;abort(); }
unsigned ciuki_profile_history_count(void) { abort(); }
int ciuki_profile_history_reload(void) { abort(); }
const char *ciuki_profile_path(const char *name) { (void)name;abort(); }
int ciuki_profile_replace(const char *name,int (*save)(const char *,void *),void *ctx) { (void)name;(void)save;(void)ctx;abort(); }
int ciuki_profile_transaction_begin(struct internet_profile_lock *l) { (void)l;abort(); }
nserror hotlist_nodes(void *ctx,hotlist_node_cb cb) { (void)ctx;(void)cb;abort(); }
const char *nsurl_access(const nsurl *url) { (void)url;abort(); }
nserror nsurl_create(const char *const text,nsurl **url) { (void)text;(void)url;abort(); }
nsurl *nsurl_ref(nsurl *url) { (void)url;abort(); }
void nsurl_unref(nsurl *url) { (void)url;abort(); }
const struct url_data *urldb_get_url_data(struct nsurl *url) { (void)url;abort(); }

static unsigned image, document, clones, releases, launches;
static struct hlcache_handle *pic=(struct hlcache_handle *)&image;
static const uint8_t gif[]={ 'G','I','F','8','9','a',2,0,1,0,0x80,0,0,0,0,0,255,255,255,
    0x2c,0,0,0,0,2,0,1,0,0,2,2,0x44,0x0a,0,0x3b };
static content_status status=CONTENT_STATUS_DONE;
static bool embedded=true,bad_format,refuse_launch;
static char launched_path[CFG_PATH_MAX];
static int expected_x,expected_y;
nserror browser_window_get_features(struct browser_window *bw,int x,int y,struct browser_window_features *f)
{
    assert(bw && x==expected_x && y==expected_y);
    memset(f,0,sizeof(*f));f->main=embedded ? (struct hlcache_handle *)&document : pic;
    if(embedded)f->object=pic;return NSERROR_OK;
}
content_type content_get_type(struct hlcache_handle *h) { return h==pic ? CONTENT_IMAGE : CONTENT_HTML; }
content_status content_get_status(struct hlcache_handle *h) { assert(h==pic);return status; }
const uint8_t *content_get_source_data(struct hlcache_handle *h,size_t *n)
{ assert(h==pic);*n=sizeof(gif);return bad_format ? (const uint8_t *)"unsupported format data must never be saved" : gif; }
nserror hlcache_handle_clone(struct hlcache_handle *h,struct hlcache_handle **out)
{ assert(h==pic);*out=h;clones++;return NSERROR_OK; }
nserror hlcache_handle_release(struct hlcache_handle *h) { assert(h==pic);releases++;return NSERROR_OK; }
struct du_widget *du_get(struct du_ui *u,int id) { assert(u==&ui && id==STATUS);return &ui.widgets[0]; }
void du_set_text(struct du_widget *w,const char *text) { snprintf(w->text,sizeof(w->text),"%s",text); }
void du_popup(struct du_ui *u,const struct du_menu_item *items,unsigned n,int x,int y,int owner)
{
    /* The image group of the page context menu (context_menu.c) ends with an
     * enabled Set as Wallpaper for a complete picture. */
    unsigned found=0;
    for(unsigned i=0;i<n;i++) if(items[i].id==CTX_IMAGE_WALLPAPER) {
        assert(!found && strstr(items[i].label,"Wallpaper") && !(items[i].flags&DU_ITEM_DISABLED));found=1;
    }
    assert(u==&ui && found && x==100 && y==120 && owner==-1);u->popup=items;
}
uint32_t du3_request(struct du3_connection *c,unsigned opcode,uint32_t window,uint32_t generation,const void *p,unsigned n,int fd)
{
    assert(c==&surface->connection && opcode==DESK_V3_LAUNCH && window==7 && generation==8 && fd==-1);
    const uint8_t *b=p;assert(n<=240 && desk_get32(b)==7 && !memcmp(b+4,"control",7));
    unsigned len=desk_get32(b+11);assert(n==15+len && len>=16 && !memcmp(b+15,"--set-wallpaper=",16));
    assert(len-16<sizeof(launched_path));memcpy(launched_path,b+31,len-16);launched_path[len-16]=0;
    launches++;return refuse_launch ? 0 : 42;
}
void du_menu_close(struct du_ui *u) { u->popup=NULL; }
struct du_rect du_menu_box(const struct du_ui *u,const struct du_menu_item *items,unsigned n,int x,int y)
{ (void)u;assert(items && n>=1 && n<=CIUKI_CONTEXT_ITEMS_MAX);return (struct du_rect){x,y,200,28}; }
struct du_rect du_intersection(struct du_rect a,struct du_rect b)
{ assert(a.x>=b.x && a.y>=b.y && a.x+a.w<=b.w && a.y+a.h<=b.h);return a; }
void ciuki_browser_damage(struct ciuki_browser_surface *s,nsfb_bbox_t b)
{ assert(s==surface && b.x0>=0 && b.y0>=0 && b.x1<=640 && b.y1<=480); }
static void verify_file(void)
{
    uint8_t bytes[sizeof(gif)+1];FILE *f=fopen(launched_path,"rb");assert(f);
    assert(fread(bytes,1,sizeof(bytes),f)==sizeof(gif) && !memcmp(bytes,gif,sizeof(gif)) && !fclose(f));
}
int main(int argc,char **argv)
{
    assert(argc==2);struct ciuki_browser_surface s={.window=7,.generation=8};surface=&s;
    struct gui_window window={.bw=(struct browser_window *)&document};
    static uint32_t canvas[640*480];
    for(unsigned i=0;i<640*480;i++)canvas[i]=0x123456u;
    ui.canvas=(struct du_canvas){.pixels=canvas,.width=640,.height=480};
    active=true;profile_ready=true;profile_path=argv[1];ui.mouse_x=100;ui.mouse_y=120;
    char cfg[512];snprintf(cfg,sizeof(cfg),"%s/desktop.cfg",argv[1]);assert(!setenv("CIUKI_SETTINGS",cfg,1));
    expected_x=337;expected_y=991; /* scrolled framebuffer coordinates are forwarded unchanged */
    assert(ciuki_chrome_context(&window,expected_x,expected_y) && wallpaper_picture==pic);
    canvas[120*640+100]=0xffffffu; /* menu painted over the page */
    wallpaper_activate();wallpaper_menu_end();ui.popup=NULL;
    assert(canvas[120*640+100]==0x123456u && !wallpaper_underlay);
    assert(launches==1 && clones==1 && releases==1 && !wallpaper_picture);verify_file();
    assert(strstr(launched_path,"/Wallpaper-0.gif"));
    FILE *f=fopen(cfg,"wb");assert(f && fprintf(f,"wallpaper=%s\n",launched_path)>0 && !fclose(f));
    embedded=false; /* standalone image document, not only HTML <img> */
    assert(ciuki_chrome_context(&window,expected_x,expected_y));wallpaper_activate();wallpaper_menu_end();ui.popup=NULL;
    assert(launches==2 && strstr(launched_path,"/Wallpaper-1.gif"));verify_file();
    bad_format=true;assert(!wallpaper_publish(pic) && launches==2);bad_format=false;
    status=CONTENT_STATUS_READY;assert(!wallpaper_publish(pic) && launches==2);status=CONTENT_STATUS_DONE;
    profile_ready=false;assert(!wallpaper_publish(pic) && launches==2);profile_ready=true;
    refuse_launch=true;assert(!wallpaper_publish(pic) && launches==3);refuse_launch=false;
    const char *original=profile_path;profile_path="/nonexistent-wallpaper-profile";
    assert(!wallpaper_publish(pic) && launches==3);profile_path=original;
    assert(ciuki_chrome_context(&window,expected_x,expected_y));wallpaper_menu_end();wallpaper_release();ui.popup=NULL;
    assert(clones==releases && !wallpaper_picture);
    puts("PASS browser wallpaper: embedded/standalone picture menu, retained cache, durable GIF bytes, alternate active slot, bounded launch and failures");
    fflush(stdout);return 0;
}
