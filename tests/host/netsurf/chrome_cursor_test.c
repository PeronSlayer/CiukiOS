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
    puts("PASS f2-99 browser chrome: content hand/caret/help, URL and dialog I-beams, status arrow, loading feedback and viewport return");
    fflush(stdout);return 0;
}
