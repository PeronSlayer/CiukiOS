/* SPDX-License-Identifier: MIT
 * /Programs/wordpad: a WordPad-class rich text editor on libdeskui (G28).
 * Usage: wordpad [--channel-fd=N] [path] */
#include "fonts.h"
#include "../desktop/caption.h"
#include "l10n.h"
#include "image.h"
#include "objects.h"
#include "../accessories/com_bridge.h"
#include "../libdeskui/job.h"
#include "../libdeskui/recent.h"
#include "../libdeskui/mediaobj.h"
#include "../libprint/dialog.h"
#include "../accessories/send.h"
#include "../desktop/profile.h"
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

struct media_stage {struct media_stage *next;uint32_t serial;char path[DESK_ARG_MAX+1];};
struct pad_main {
    struct media_stage *media_stages;uint32_t media_serial;
    struct wp_app app; struct du_ui ui; struct du_window window; struct cp_ui printing;
    struct du_job opening; const char *path; char *raw; size_t length; int open_error; char resolved[CN_PATH]; uint64_t open_revision;
    uint64_t links_at; /* next automatic-link check (monotonic seconds) */
    struct wp_float_host floats;   /* fx-bc-ax8 */
    char shown_title[64];   /* fx-w98audit: the caption sent last; Open/Save As/New update it */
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
/* File > Send: CiukiOS Mail opens a message with the file attached (accessories/send.h). */
static int host_send(void *p, const char *file)
{
    struct pad_main *m = p;
    if (m->app.send_folder[0]) acc_send_prune(m->app.send_folder);   /* copies older than a week go */
    return acc_send_mail(&m->window, file);
}
static void host_recent(const char *path) { if(!getenv("CIUKI_AREATEST_OBSERVE")) (void)du_recent_add(path); }
static void host_quit(void *p) { du_window_close(&((struct pad_main *)p)->window); }
static int close_request(struct du_window *w, void *p) { (void)w; return wp_close_request(p); }
static void host_declined(void *p) { du_window_close_reply(&((struct pad_main *)p)->window, 0); }
/* G31: Print opens the shared print dialog; the document is laid out for the chosen printer when OK is pressed. */
static void host_print(void *p, const struct cp_page *initial)
{
    struct pad_main *m = p;
    cp_ui_doc_ex(&m->printing, &m->ui, m->app.named ? cn_basename(m->app.path) : _("Untitled - WordPad"), initial, wp_print_prepare2, &m->app,
                 m->app.print_selection);   /* Selection is offered when text or an object is selected */
}
static void print_event(struct du_ui *u, const struct du_event *e, void *arg)
{
    struct wp_app *a = arg; struct pad_main *m = a->host;
    if (!cp_ui_event(&m->printing, u, e)) wp_event(u, e, a);
}
static const struct wp_image_ops image_ops = {wp_image_decode, wp_image_png, wp_image_metafile};
static int object_checkpoint(void *ctx)
{
    struct pad_main *m=ctx;struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now))return -errno;
    if(du_window_turn(&m->window,(uint64_t)now.tv_sec*1000+(unsigned long)now.tv_nsec/1000000)<0)m->app.object_cancel=1;
    return m->app.object_cancel||m->window.closed?-ECANCELED:0;
}
static int object_read(const char *path,uint8_t **out,size_t *bytes)
{
    *out=NULL;*bytes=0;FILE *f=fopen(path,"rb");if(!f)return -errno;
    int e=0;if(fseek(f,0,SEEK_END))e=-EIO;long length=e?-1:ftell(f);
    if(!e && (length<=0||length>(16<<20)))e=length>(16<<20)?-EFBIG:-EINVAL;
    if(!e && fseek(f,0,SEEK_SET))e=-EIO;
    if(!e){*out=malloc((size_t)length);if(!*out)e=-ENOMEM;}
    if(!e && fread(*out,1,(size_t)length,f)!=(size_t)length)e=-EIO;
    if(fclose(f)&&!e)e=-EIO;
    if(e){free(*out);*out=NULL;}else *bytes=(size_t)length;return e;
}
static int object_worker(void *ctx,const char *mode,const char *input,const struct wp_pic *old,
                         struct wp_pic **out,struct wp_object_class *classes,unsigned cap)
{
    char folder[128],data_path[160],image_path[160],input_path[160];int e=-EEXIST;
    for(unsigned i=0;i<100;i++) {
        snprintf(folder,sizeof(folder),"/WINDOWS/TEMP/wp-object-%u-%u",(unsigned)getpid(),i);
        if(!mkdir(folder,0700)){e=0;break;}if(errno!=EEXIST)return -errno;
    }
    if(e)return e;
    snprintf(data_path,sizeof(data_path),"%s/object.ole",folder);snprintf(image_path,sizeof(image_path),"%s/result.emf",folder);
    snprintf(input_path,sizeof(input_path),"%s/input.ole",folder);
    unsigned mask=12;
    if(!strcmp(mode,"new")||!strcmp(mode,"edit"))mask|=ACC_COM_INTERACTIVE;
    if(old) {
        FILE *f=fopen(input_path,"wb");
        if(!f)e=-errno;
        else {if(!old->objdata||!old->objlen||fwrite(old->objdata,1,old->objlen,f)!=old->objlen)e=-EIO;if(fclose(f)&&!e)e=-EIO;}
        input=input_path;mask|=2;
    } else if(!strcmp(mode,"embed")||!strcmp(mode,"link"))mask|=2;
    const char *args[]={mode,input?input:"unused",data_path,image_path};
    if(!e)e=acc_com_run("/System/Win32/oleobject.exe",args,4,mask,object_checkpoint,ctx);
    uint8_t *data=NULL,*image=NULL;size_t bytes=0,image_bytes=0;unsigned count=0;
    if(!e && classes) {
        FILE *f=fopen(data_path,"rb");if(!f)e=-errno;
        else {
            char row[640];
            while(!e && fgets(row,sizeof(row),f)) {
                char *tab=strchr(row,'\t'),*nl=strchr(row,'\n');
                if(!tab||!nl||tab-row!=38||row[0]!='{'||tab[-1]!='}'||count>=cap){e=-EINVAL;break;}
                *tab++=0;*nl=0;
                if(!*tab||strlen(tab)>=sizeof(classes[count].name)){e=-EINVAL;break;}
                strcpy(classes[count].clsid,row);strcpy(classes[count].name,tab);count++;
            }
            if(ferror(f))e=-EIO;if(fclose(f)&&!e)e=-EIO;
        }
    } else {
        if(!e)e=object_read(data_path,&data,&bytes);if(!e)e=object_read(image_path,&image,&image_bytes);
        if(!e)e=wp_object_result_kind(data,bytes,image,image_bytes,
            old?old->objkind:!strcmp(mode,"link")?WP_OBJ_LINK:WP_OBJ_EMB,out);
    }
    free(data);free(image);(void)unlink(input_path);(void)unlink(data_path);(void)unlink(image_path);(void)rmdir(folder);
    return e?e:classes?(int)count:0;
}
static int object_from_file(void *ctx,const char *path,struct wp_pic **out)
{return object_worker(ctx,"embed",path,NULL,out,NULL,0);}
static int object_operation(void *ctx,enum wp_object_op op,const char *input,const struct wp_pic *old,struct wp_pic **out)
{
    static const char *const modes[]={"new","link","edit","update"};
    if((unsigned)op>=sizeof(modes)/sizeof(*modes))return -EINVAL;
    return object_worker(ctx,modes[op],input,old,out,NULL,0);
}
static int object_catalog(void *ctx,struct wp_object_class *classes,unsigned cap)
{return object_worker(ctx,"list",NULL,NULL,NULL,classes,cap);}
/* A link source names a Windows path (the moniker's display path): drive C:
 * is the native root, other drives are /mnt/<letter>, as the COM bridge maps them. */
static int link_stamp(void *ctx,const char *source,int64_t *mtime)
{
    (void)ctx;char native[1024];
    if(!source||!((source[0]>='A'&&source[0]<='Z')||(source[0]>='a'&&source[0]<='z'))||source[1]!=':'||source[2]!='\\')return -EINVAL;
    char drive=(char)(source[0]|0x20);
    int n=drive=='c'?snprintf(native,sizeof(native),"/%s",source+3):snprintf(native,sizeof(native),"/mnt/%c/%s",drive,source+3);
    if(n<0||(size_t)n>=sizeof(native))return -ENAMETOOLONG;
    for(char *p=native;*p;p++)if(*p=='\\')*p='/';
    struct stat st;if(stat(native,&st))return -errno;
    *mtime=(int64_t)st.st_mtime;return 0;
}

/* The file named on the command line is read by a worker, so a large document never stalls the window. */
/* fx-bc-ax8: the floating toolbar and format bar are tool windows owned by WordPad's window (libdeskui du_tool_*). */
static int float_open(void *ctx, unsigned band, struct du_ui *tool, int width, int height, int x, int y, const char *title)
{
    struct pad_main *m = ctx;
    return du_tool_open(&m->window, band, tool, width, height, x, y, title, band ? W_FBFLOAT : W_TBFLOAT) ? -errno : 0;
}
static void float_close(void *ctx, unsigned band) { du_tool_close(&((struct pad_main *)ctx)->window, band); }
static int float_place(void *ctx, unsigned band, int *x, int *y)
{ return du_tool_place(&((struct pad_main *)ctx)->window, band, x, y) ? -errno : 0; }
static void load_argument(void *arg)
{
    struct pad_main *m = arg;
    m->open_error = cn_resolve(m->resolved, "/", m->path);
    if (m->open_error) return;
    m->raw = malloc((size_t)WP_FILE_MAX + 1);
    m->open_error = m->raw ? m->app.fs->load(m->app.fs->ctx, m->resolved, m->raw, (size_t)WP_FILE_MAX + 1, &m->length) : -ENOMEM;
}
/* fx-w98audit: Windows 98 WordPad's caption names the open document after
 * Open, Save As and New ("Document - WordPad"); WordPad keeps its
 * "WordPad - name" form and now follows the document. */
static void title_service(struct pad_main *m)
{
    if (!m->window.configured || m->path) return;
    char title[64];
    if (m->app.named) snprintf(title, sizeof(title), "WordPad - %s", cn_basename(m->app.path));  /* l10n-ignore: product name */
    else snprintf(title, sizeof(title), "WordPad");  /* l10n-ignore: product name */
    desk_caption_clean(title);
    if (strcmp(title, m->shown_title) && !du_window_set_title(&m->window, title))
        snprintf(m->shown_title, sizeof(m->shown_title), "%s", title);
}
static void idle(void *arg)
{
    struct pad_main *m = arg;
    title_service(m);
    media_stages_cleanup(m,0);
    int automatic_links=0,link_timer=0;
    for(unsigned i=0;i<m->app.doc.npics;i++)
        if(m->app.doc.pics[i] && m->app.doc.pics[i]->objkind==WP_OBJ_AUTLINK) {automatic_links=1;break;}
    for(unsigned i=0;i<DU_TIMERS;i++)if(m->ui.timers[i].active && m->ui.timers[i].id==1)link_timer=1;
    /* Link updates remain scheduled even with a steady or unfocused caret. */
    if(automatic_links && !link_timer)du_timer_start(&m->ui,1,2000000000ull,1);
    else if(!automatic_links && link_timer)du_timer_stop(&m->ui,1);
    struct timespec now;
    if (!clock_gettime(CLOCK_MONOTONIC,&now) && (uint64_t)now.tv_sec>=m->links_at) {
        m->links_at=(uint64_t)now.tv_sec+2;   /* automatic links: OLEUPDATE_ALWAYS */
        (void)wp_links_poll(&m->app);
    }
    cp_ui_poll(&m->printing, &m->ui);
    wp_clip_poll(&m->app);   /* the Clipboard changed what the Edit menu may paste */
    if (du_job_ready(&m->opening)) {
        du_job_finish(&m->opening);
        int r = m->open_error;
        if (!r && m->open_revision != m->app.doc.revision) r = -EBUSY;   /* the user typed meanwhile */
        if (!r && m->length > WP_FILE_MAX) r = -EFBIG;
        if (!r) r = wp_open_bytes(&m->app, m->resolved, m->raw, m->length);
        if (r) wp_open_failure(&m->app, m->path, r);
        free(m->raw); m->raw = NULL; m->path = NULL;
        wp_refresh(&m->app);
    } else if (m->path && !m->opening.started && m->window.configured && !m->ui.dirty && m->ui.frame_count) {
        m->open_revision = m->app.doc.revision;
        m->app.reason = NULL;
        int r = du_job_start_ui(&m->opening, load_argument, m, &m->ui);
        if (r) { wp_open_failure(&m->app, m->path, r); m->path = NULL; }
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
        snprintf(title, sizeof(title), "WordPad - %s", cn_basename(path));  /* l10n-ignore: product name */
        desk_caption_clean(title);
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
    a->send = host_send;
    if (getenv("CIUKI_AREATEST_OBSERVE") || !profile_data(a->send_folder, sizeof(a->send_folder), "CiukiOS/Outgoing", 1)) a->send_folder[0] = 0;   /* no profile folder: only a saved document can be sent */
    a->recent = host_recent; a->host = m;a->object_from_file=object_from_file;a->object_operation=object_operation;a->object_catalog=object_catalog;a->link_stamp=link_stamp;
    m->floats = (struct wp_float_host){float_open, float_close, float_place, m}; a->floats = &m->floats;
    const char *tz = getenv("LANG");
    a->a4 = !tz || strncmp(tz, "en_US", 5) != 0;   /* A4 unless the region says US: the desktop passes the Regional Settings region as LANG (G24) */
    if (wp_attach(a, &m->ui)) { fprintf(stderr, "WordPad: out of memory\n"); wp_detach(a); du_window_destroy(&m->window); free(m); return 1; }
    m->ui.event = print_event;
    m->path = path;
    du_window_accept_files(&m->window, 1);
    snprintf(m->shown_title, sizeof(m->shown_title), "%s", title);
    int r = du_run(&m->window, idle, m);
    du_job_finish(&m->opening); free(m->raw);
    cp_ui_destroy(&m->printing);
    wp_detach(a);media_stages_cleanup(m,1);du_window_destroy(&m->window);free(m);
    return r < 0 ? 1 : 0;
}
