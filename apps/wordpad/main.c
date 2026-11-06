/* SPDX-License-Identifier: MIT
 * /Programs/wordpad: a WordPad-class rich text editor on libdeskui (G28).
 * Usage: wordpad [--channel-fd=N] [path] */
#include "fonts.h"
#include "image.h"
#include "../libdeskui/job.h"
#include "../libdeskui/recent.h"
#include "../libdeskui/mediaobj.h"
#include "../libprint/dialog.h"
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct media_stage {struct media_stage *next;uint32_t serial;char path[DESK_ARG_MAX+1];};
struct pad_main {
    struct media_stage *media_stages;uint32_t media_serial;
    struct wp_app app; struct du_ui ui; struct du_window window; struct cp_ui printing;
    struct du_job opening; const char *path; char *raw; size_t length; int open_error; char resolved[CN_PATH]; uint64_t open_revision;
};

/* A toolkit tx entry disappears only after channel_send succeeds. Until
 * then WordPad owns the stage; afterwards the desktop owns launch failure
 * cleanup and the child owns a successful transfer, even if WordPad closes. */
static int media_stage_queued(const struct pad_main *m,uint32_t serial)
{
    for(unsigned k=0;k<m->window.count;k++){
        const struct ciuki_message *q=&m->window.tx[(m->window.head+k)%16];
        if(q->data[1]==DESK_LAUNCH && desk_get32(q->data+4)==serial)return 1;
    }
    return 0;
}
static void media_stages_cleanup(struct pad_main *m,int closing)
{
    struct media_stage **at=&m->media_stages;
    while(*at){
        struct media_stage *s=*at;int queued=media_stage_queued(m,s->serial);
        if(queued && !closing){at=&s->next;continue;}
        if(queued)unlink(s->path);
        *at=s->next;free(s);
    }
}
static int host_activate_media(void *ctx,const void *data,uint32_t n)
{
    struct pad_main *m=ctx;media_stages_cleanup(m,0);
    if(m->window.count>=16)return -EAGAIN;
    struct media_stage *stage=calloc(1,sizeof(*stage));if(!stage)return -ENOMEM;
    stage->serial=0x4d450000u | (++m->media_serial&0xffffu);
    int e=du_media_temp(data,n,stage->path,sizeof(stage->path)-11);if(e){free(stage);return e;}
    char argument[DESK_ARG_MAX+1];snprintf(argument,sizeof(argument),"--embedded=%s",stage->path);
    const char program[]="mplayer";size_t name=sizeof(program)-1,len=strlen(argument);struct ciuki_message msg;
    desk_message(&msg,DESK_LAUNCH,(unsigned)(16+name+len));desk_put32(msg.data+4,stage->serial);desk_put32(msg.data+8,(uint32_t)name);
    memcpy(msg.data+12,program,name);desk_put32(msg.data+12+name,(uint32_t)len);memcpy(msg.data+16+name,argument,len);
    e=du_window_queue(&m->window,&msg);if(e){int error=errno;unlink(stage->path);free(stage);return -error;}stage->next=m->media_stages;m->media_stages=stage;return 0;
}
static time_t host_now(void *p) { (void)p; return time(NULL); }
static void host_recent(const char *path) { (void)du_recent_add(path); }
static void host_quit(void *p) { du_window_close(&((struct pad_main *)p)->window); }
static int close_request(struct du_window *w, void *p) { (void)w; return wp_close_request(p); }
static void host_declined(void *p) { du_window_close_reply(&((struct pad_main *)p)->window, 0); }
/* G31: Print opens the shared print dialog; the document is laid out for the chosen printer when OK is pressed. */
static void host_print(void *p, const struct cp_page *initial)
{
    struct pad_main *m = p;
    cp_ui_doc(&m->printing, &m->ui, m->app.named ? cn_basename(m->app.path) : "Untitled - WordPad", initial, wp_print_prepare, &m->app);
}
static void print_event(struct du_ui *u, const struct du_event *e, void *arg)
{
    struct wp_app *a = arg; struct pad_main *m = a->host;
    if (!cp_ui_event(&m->printing, u, e)) wp_event(u, e, a);
}
static const struct wp_image_ops image_ops = {wp_image_decode, wp_image_png, wp_image_metafile};

/* The file named on the command line is read by a worker, so a large document never stalls the window. */
static void load_argument(void *arg)
{
    struct pad_main *m = arg;
    m->open_error = cn_resolve(m->resolved, "/", m->path);
    if (m->open_error) return;
    m->raw = malloc((size_t)WP_FILE_MAX + 1);
    m->open_error = m->raw ? m->app.fs->load(m->app.fs->ctx, m->resolved, m->raw, (size_t)WP_FILE_MAX + 1, &m->length) : -ENOMEM;
}
static void idle(void *arg)
{
    struct pad_main *m = arg;
    media_stages_cleanup(m,0);
    cp_ui_poll(&m->printing, &m->ui);
    if (du_job_ready(&m->opening)) {
        du_job_finish(&m->opening);
        int r = m->open_error;
        if (!r && m->open_revision != m->app.doc.revision) r = -EBUSY;   /* the user typed meanwhile */
        if (!r && m->length > WP_FILE_MAX) r = -EFBIG;
        if (!r) r = wp_open_bytes(&m->app, m->resolved, m->raw, m->length);
        if (r) du_message(&m->ui, 999, "WordPad", (r == -ENOTSUP || r == -EINVAL) && m->app.reason ? m->app.reason :
                          r == -EFBIG ? "The file is larger than 16 MiB." : strerror(-r), DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
        free(m->raw); m->raw = NULL; m->path = NULL;
        wp_refresh(&m->app);
    } else if (m->path && !m->opening.started && m->window.configured && !m->ui.dirty && m->ui.frame_count) {
        m->open_revision = m->app.doc.revision;
        int r = du_job_start_ui(&m->opening, load_argument, m, &m->ui);
        if (r) { du_message(&m->ui, 999, "WordPad", strerror(-r), DU_DLG_ICON_ERROR, NULL, 0, 0, 0); m->path = NULL; }
    }
}

int main(int argc, char **argv)
{
    int channel = 3; const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--channel-fd=", 13)) {
            char *end; long n = strtol(argv[i] + 13, &end, 10);
            if (!argv[i][13] || *end || n < 3 || n >= 128) return 2;
            channel = (int)n;
        } else if (argv[i][0] == '-' || path) return 2;
        else path = argv[i];
    }
    struct pad_main *m = calloc(1, sizeof(*m));
    if (!m) return 1;
    char title[64] = "WordPad";
    if (path) {   /* the protocol has no title update: the file's name is part of the creation title */
        size_t n = (size_t)snprintf(title, sizeof(title), "WordPad - %s", cn_basename(path));
        for (size_t i = 0; i < n && i < sizeof(title) - 1; i++) if ((unsigned char)title[i] < 0x20 || (unsigned char)title[i] > 0x7e) title[i] = '?';
    }
    long dw = 640, dh = 480;
    const char *d = getenv("CIUKI_DISPLAY");
    if (d) { char *end; dw = strtol(d, &end, 10); if (*end == 'x') dh = strtol(end + 1, NULL, 10); }
    int width = dw >= 1000 && dh >= 700 ? 700 : dw >= 800 && dh >= 600 ? 640 : 600;
    int height = dw >= 1000 && dh >= 700 ? 520 : dw >= 800 && dh >= 600 ? 420 : 360;
    if (du_window_open_resizable(&m->window, &m->ui, channel, width, height, title, 480, 300)) {
        fprintf(stderr, "WordPad: desktop connection failed: %s\n", strerror(errno)); free(m); return 1;
    }
    struct wp_app *a = &m->app;
    m->window.close_request = close_request; m->window.user = a;
    (void)setlocale(LC_ALL, "");   /* G24: dates and times follow the user's regional settings */
    du_help_topic(&m->ui, "wordpad");   /* G15: F1 opens this program's Help topic */
    a->activate_media=host_activate_media;
    a->fs = cn_native_fs(); a->draw = wp_fonts(); a->images = &image_ops; a->format_time = strftime; a->print = host_print;
    a->now = host_now; a->quit = host_quit; a->declined = host_declined;
    a->recent = host_recent; a->host = m;
    const char *tz = getenv("LANG");
    a->a4 = !tz || strncmp(tz, "en_US", 5) != 0;   /* A4 unless the region says US: the desktop passes the Regional Settings region as LANG (G24) */
    if (wp_attach(a, &m->ui)) { fprintf(stderr, "WordPad: out of memory\n"); wp_detach(a); du_window_destroy(&m->window); free(m); return 1; }
    m->ui.event = print_event;
    m->path = path;
    du_window_accept_files(&m->window, 1);
    int r = du_run(&m->window, idle, m);
    du_job_finish(&m->opening); free(m->raw);
    cp_ui_destroy(&m->printing);
    wp_detach(a);media_stages_cleanup(m,1);du_window_destroy(&m->window);free(m);
    return r < 0 ? 1 : 0;
}
