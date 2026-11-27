/* SPDX-License-Identifier: MIT */
#include <stdbool.h>
#include "utils/errors.h"
struct gui_window;
struct hlcache_handle;
struct form_control;
struct nsurl;
struct ciuki_browser_surface;
struct desk_packet;
void ciuki_chrome_launch_result(const struct desk_packet *);
void ciuki_chrome_notify_event(const struct desk_packet *);   /* fx-notify */
void ciuki_chrome_status(const char *);
void ciuki_chrome_url(struct gui_window *,struct nsurl *);
void ciuki_chrome_loading(struct gui_window *,bool);
void ciuki_chrome_pointer(unsigned);
void ciuki_chrome_reload(void);
bool ciuki_chrome_new_window(struct nsurl *);
bool ciuki_chrome_busy(void);
void ciuki_chrome_complete(struct gui_window *);
void ciuki_chrome_title(struct gui_window *,const char *);
void ciuki_chrome_icon(struct gui_window *,struct hlcache_handle *);   /* the page's icon (NULL: none), patch 0050 */
void ciuki_chrome_file(struct gui_window *,struct hlcache_handle *,struct form_control *);
bool ciuki_chrome_modal(void);
bool ciuki_chrome_forms(const char *host);
/* Private framebuffer adapter: coordinates already include scroll. */
bool ciuki_chrome_context(struct gui_window *,int x,int y);
int ciuki_chrome_start(void);
void ciuki_chrome_finish(void);
int ciuki_chrome_arguments(int *,char **);
void ciuki_chrome_defaults(void);
/* fx-mail round 2: the framebuffer frontend's launch_url (patch 0069): a URL no
 * fetcher here accepts. The mail view hands a followed link to its host; the
 * browser keeps NetSurf's default (no handler). */
nserror ciuki_launch_url(struct nsurl *);
extern const char *ciuki_resource_path;
extern const char *ciuki_capture_path;
const char *ciuki_chrome_choices(void);
void ciuki_chrome_capture(void *);
void ciuki_chrome_present(void); /* fx-nsperf: end of a main-loop turn */
/* f6-20: why the main loop ended. NULL asks the surface (desktop close
 * request, channel loss); the first reason recorded wins. The report is one
 * "[netsurf] exit reason=..." line on stderr, before netsurf_exit(). */
void ciuki_chrome_exit_reason(const char *);
void ciuki_chrome_exit_report(void);
extern struct gui_download_table ciuki_download_table;
/* fx-nsperf host frame bench (framebench.c): --ciuki-frame-bench on host
 * builds; the main loop runs it once the page has loaded. */
extern bool ciuki_frame_bench;
void ciuki_frame_bench_run(void *root,struct gui_window *);

/* Private framebuffer caret bridge (not a native SDK interface). */
void ciuki_chrome_caret_set(void (*)(void *),void *);
void ciuki_chrome_caret_clear(void *);
bool ciuki_chrome_caret_visible(void);
void ciuki_chrome_caret_packet(const struct desk_packet *);
int ciuki_chrome_caret_timeout(int);
