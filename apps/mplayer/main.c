/* Native Media Player controls over the shared MCI path. SPDX-License-Identifier: MIT */
#include "runtime.h"
#include "l10n.h"
#include "../accessories/acc.h"
#include "../libdeskui/clipboard.h"
#include "../libdeskui/clipstore.h"
#include "../libdeskui/mediaobj.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
extern int unlink(const char *);
enum { TITLE=1,POSITION,SELECTION,SEEK,PLAY,PAUSE,STOP,MARK_IN,MARK_OUT,BACK,FORWARD,STATUS,
    OPEN=30,COPY,EXIT,DEVICE_WAVE,DEVICE_MIDI,DEVICE_AVI,DEVICE_CD,TIME,FRAMES,TRACKS,REWIND,REPEAT,POLL,DIALOG };
struct app {
    struct du_window window;struct du_ui ui;struct mp_runtime *runtime;
    struct mp_selection selection;struct mp_reply reply;struct mp_request pending;
    unsigned serial;int busy,autoplay,error,closing;
    char path[MP_PATH], embedded_path[MP_PATH],display_path[MP_PATH],retired_path[MP_PATH];
    int retired_safe;
    uint32_t embedded_in,embedded_out;int embedded_pending,consume_embedded;
    struct du_menu menus[5];struct du_menu_item file[3],edit[1],device[4],scale[3],options[2];
};
static void wake(void *ctx){du_wake(&((struct app *)ctx)->ui);}
static void label(struct app *a,int id,const char *text)
{
    struct du_widget *w=du_get(&a->ui,id);if(strcmp(w->text,text)){du_set_text(w,text);du_invalidate(&a->ui,w->box);}
}
static void show(struct app *a)
{
    char text[512];struct mp_selection *s=&a->selection;
    label(a,TITLE,a->display_path[0]?acc_basename(a->display_path):a->path[0]?acc_basename(a->path):s->kind==MP_CD?_("Audio CD"):_("Media Player"));
    if(s->scale==MP_FRAMES)snprintf(text,sizeof(text),_("Frame %u / %u"),s->position,s->length?s->length-1:0);
    else if(s->scale==MP_TRACKS)snprintf(text,sizeof(text),_("Track %u / %u"),a->reply.track,a->reply.tracks);
    else snprintf(text,sizeof(text),"%u:%02u.%03u",a->reply.milliseconds/60000,a->reply.milliseconds/1000%60,a->reply.milliseconds%1000);
    label(a,POSITION,text);
    snprintf(text,sizeof(text),a->reply.has_video?_("Selection: %u to %u frames"):_("Selection: %u to %u ms"),s->in,s->out);label(a,SELECTION,text);
    struct du_widget *seek=du_get(&a->ui,SEEK);
    seek->hi=10000;seek->disabled=!s->length || a->busy;
    if(a->ui.capture<0)seek->value=s->length>1?(int)((uint64_t)s->position*10000/(s->length-1)):0;
    if(s->scale==MP_TRACKS && a->reply.tracks>1 && a->ui.capture<0)
        seek->value=(int)((uint64_t)(a->reply.track?a->reply.track-1:0)*10000/(a->reply.tracks-1));
    du_invalidate(&a->ui,(struct du_rect){seek->box.x,seek->box.y,seek->box.w,seek->box.h+5});
    a->file[0].flags=a->busy?DU_ITEM_DISABLED:0;
    a->file[1].flags=a->edit[0].flags=(a->busy || s->kind==MP_CD || !s->length)?DU_ITEM_DISABLED:0;
    int controls[]={PLAY,PAUSE,STOP,MARK_IN,MARK_OUT,BACK,FORWARD};
    for(unsigned i=0;i<sizeof(controls)/sizeof(controls[0]);i++){
        struct du_widget *w=du_get(&a->ui,controls[i]);int disabled=a->busy || !s->length;
        if(w->disabled!=disabled){w->disabled=(uint8_t)disabled;du_invalidate(&a->ui,w->box);}
    }
    a->scale[FRAMES-TIME].flags=!a->reply.has_video?DU_ITEM_DISABLED:0;
    a->scale[TRACKS-TIME].flags=s->kind!=MP_CD?DU_ITEM_DISABLED:0;
    a->options[0].flags=s->rewind?DU_ITEM_CHECKED:0;a->options[1].flags=s->repeat?DU_ITEM_CHECKED:0;
    if(a->error){
        if(s->kind==MP_CD)snprintf(text,sizeof(text),_("CD audio unavailable: drive, disc or driver does not support this operation (error %d)."),a->error);
        else snprintf(text,sizeof(text),_("Media operation failed (error %d)."),a->error);
    }else{const char *state=a->busy?_("Working..."):a->reply.mode==MP_PLAYING?_("Playing"):a->reply.mode==MP_PAUSED?_("Paused"):_("Stopped");
        snprintf(text,sizeof(text),a->reply.has_video?_("%s - video in its own window"):"%s",state);}
    label(a,STATUS,text);
}
static int send(struct app *a,unsigned op,uint32_t value)
{
    if(a->busy)return -EBUSY;
    struct mp_request q={.version=1,.serial=++a->serial,.operation=op,.kind=a->selection.kind,
        .position=value,.end=a->selection.out};
    if(op==MP_OPEN)strcpy(q.path,a->path);
    int e=mp_runtime_send(a->runtime,&q);
    if(!e){a->pending=q;a->busy=1;}
    a->error=e;show(a);return e;
}
static void play(struct app *a)
{
    uint32_t p=a->selection.position;
    if(p<a->selection.in || p>=a->selection.out)p=a->selection.in;
    (void)send(a,MP_PLAY,p);
}
/* One retired extraction is enough for the single outstanding OPEN. Keep
 * it until the broker confirms close; an uncertain close blocks replacement. */
static int retired_cleanup(struct app *a,int released)
{
    if(!a->retired_path[0])return 0;if(released)a->retired_safe=1;
    if(!a->retired_safe)return -EBUSY;
    if(unlink(a->retired_path) && errno!=ENOENT)return -errno;
    a->retired_path[0]=0;a->retired_safe=0;return 0;
}
static void open_cd(struct app *a)
{
    if(a->busy)return;int e=retired_cleanup(a,0);
    struct mp_request q={.version=1,.serial=++a->serial,.operation=MP_OPEN,.kind=MP_CD};
    if(!e)e=mp_runtime_send(a->runtime,&q);
    if(e){a->error=e;show(a);return;}
    if(a->embedded_path[0]){strcpy(a->retired_path,a->embedded_path);a->retired_safe=0;a->embedded_path[0]=0;}
    a->path[0]=a->display_path[0]=0;a->embedded_pending=0;a->selection.kind=MP_CD;
    a->autoplay=0;a->pending=q;a->busy=1;a->error=0;show(a);
}
static void open_path(struct app *a,const char *path)
{
    /* --embedded transfers one closed staging file, including failed loads. */
    int consume=a->consume_embedded;a->consume_embedded=0;
    if(a->busy){if(consume && path)unlink(path);a->error=-EBUSY;show(a);return;}
    if(!path || path[0]!='/' || strlen(path)>=sizeof(a->path)){
        if(consume && path)unlink(path);a->error=-ENAMETOOLONG;show(a);return;
    }
    void *raw=NULL;uint32_t n=0;struct du_media_view v;
    int e=du_media_read(path,&raw,&n),object=!e && !du_media_parse(raw,n,&v);
    if(consume){unlink(path);if(e || !object){free(raw);a->error=e?e:-EINVAL;show(a);return;}}
    e=retired_cleanup(a,0);if(e){free(raw);a->error=e;show(a);return;}
    char extracted[MP_PATH]={0},display[MP_PATH];unsigned kind=MP_WAVE;const char *actual=path;
    if(object){
        e=du_media_temp(v.media,v.bytes,extracted,sizeof(extracted));
        if(e){free(raw);a->error=e;show(a);return;}
        kind=v.kind;actual=extracted;
        snprintf(display,sizeof(display),"%s",v.source[0]?v.source:_("Sound Recording"));
    }else{
        const char *ext=strrchr(path,'.');
        if(ext && (!strcasecmp(ext,".mid") || !strcasecmp(ext,".rmi")))kind=MP_MIDI;
        else if(ext && (!strcasecmp(ext,".avi") || !strcasecmp(ext,".mpg") || !strcasecmp(ext,".mpeg") || !strcasecmp(ext,".mov") || !strcasecmp(ext,".qt") || !strcasecmp(ext,".m1v") || !strcasecmp(ext,".mpa") || !strcasecmp(ext,".mp1") || !strcasecmp(ext,".mp2") || !strcasecmp(ext,".mp3")))kind=MP_AVI;
        snprintf(display,sizeof(display),"%s",path);
    }
    /* The broker replaces its session only after queue admission. Keep the
     * current extraction and selection intact when admission is rejected. */
    struct mp_request q={.version=1,.serial=++a->serial,.operation=MP_OPEN,.kind=kind,.end=a->selection.out};
    memcpy(q.path,actual,strlen(actual)+1);e=mp_runtime_send(a->runtime,&q);
    if(e){if(extracted[0])unlink(extracted);free(raw);a->error=e;show(a);return;}
    if(a->embedded_path[0] && strcmp(a->embedded_path,actual)){strcpy(a->retired_path,a->embedded_path);a->retired_safe=0;}
    if(object)strcpy(a->embedded_path,extracted);
    else if(strcmp(a->embedded_path,actual))a->embedded_path[0]=0;
    memmove(a->path,actual,strlen(actual)+1);strcpy(a->display_path,display);
    a->embedded_pending=object;if(object){a->embedded_in=v.in;a->embedded_out=v.out;}
    a->selection.kind=kind;a->autoplay=1;a->pending=q;a->busy=1;a->error=0;free(raw);show(a);
}
static void copy(struct app *a)
{
    void *raw=NULL,*object=NULL;uint32_t bytes=0,n=0;
    int e=du_media_read(a->path,&raw,&bytes);
    if(!e)e=du_media_pack(a->selection.kind,a->selection.in,a->selection.out,a->selection.scale,a->display_path,raw,bytes,&object,&n);
    if(!e)e=du_media_copy(object,n);
    free(raw);free(object);a->error=e;show(a);
}

static void layout(struct du_ui *u,void *ctx)
{
    (void)ctx;int w=u->canvas.width,h=u->canvas.height;
    du_get(u,TITLE)->box=(struct du_rect){12,32,w-24,22};
    du_get(u,POSITION)->box=(struct du_rect){12,58,w-24,22};
    du_get(u,SEEK)->box=(struct du_rect){12,86,w-24,24};
    du_get(u,SELECTION)->box=(struct du_rect){12,116,w-24,22};
    int ids[]={BACK,PLAY,PAUSE,STOP,FORWARD};
    for(unsigned i=0;i<5;i++)du_get(u,ids[i])->box=(struct du_rect){12+(int)i*88,150,84,26};
    du_get(u,MARK_IN)->box=(struct du_rect){12,190,132,26};
    du_get(u,MARK_OUT)->box=(struct du_rect){156,190,132,26};
    du_get(u,STATUS)->box=(struct du_rect){0,h-24,w,24};
}
static void paint(struct du_ui *u,void *ctx)
{
    struct app *a=ctx;struct mp_selection *s=&a->selection;
    struct du_rect box=du_get(u,SEEK)->box;int width=box.w-14;
    du_fill(&u->canvas,(struct du_rect){box.x+7,box.y+box.h,width,4},DU_SHADOW);
    if(s->length>1){
        int left=(int)((uint64_t)s->in*(unsigned)width/(s->length-1));
        int right=(int)((uint64_t)s->out*(unsigned)width/(s->length-1));
        du_fill(&u->canvas,(struct du_rect){box.x+7+left,box.y+box.h,right-left+1,4},DU_ACCENT);
    }
}
static void event(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct app *a=ctx;
    if(e->type==DU_EV_TICK && e->id==POLL){if(!a->busy)(void)send(a,MP_STATUS,0);return;}
    if(e->type==DU_EV_DIALOG && e->id==DIALOG && !e->index && e->text && *e->text){open_path(a,e->text);return;}
    if(e->type==DU_EV_DROPFILES){char path[MP_PATH];if(du_drop_file(0,path,sizeof(path))>0)open_path(a,path);return;}
    if(e->type==DU_EV_CHANGE && e->id==SEEK){
        if(!a->busy){
            unsigned value=(unsigned)du_get(u,SEEK)->value;
            if(a->selection.scale==MP_TRACKS && a->reply.tracks)
                (void)send(a,MP_TRACK,1+(uint32_t)((uint64_t)value*(a->reply.tracks-1)/10000));
            else (void)send(a,MP_SEEK,mp_pixel_position(a->selection.length,value,10001));
        }
        return;
    }
    if(e->type!=DU_EV_ACTIVATE)return;
    switch(e->id){
    case OPEN:du_file_dialog(u,DIALOG,0,_("Open media file"),"/Documents","",du_posix_lister,0);break;
    case DEVICE_WAVE:case DEVICE_MIDI:case DEVICE_AVI:
        du_file_dialog(u,DIALOG,0,_("Open media file"),"/Documents","",du_posix_lister,0);break;
    case DEVICE_CD:
        open_cd(a);break;
    case PLAY:play(a);break;
    case PAUSE:(void)send(a,MP_PAUSE,0);break;
    case STOP:(void)send(a,MP_STOP,0);break;
    case MARK_IN:case MARK_OUT:a->error=mp_mark(&a->selection,e->id==MARK_OUT);show(a);break;
    case BACK:case FORWARD:
        if(a->selection.scale==MP_TRACKS){
            uint32_t track=a->reply.track;if(e->id==FORWARD && track<a->reply.tracks)track++;else if(e->id==BACK && track>1)track--;
            (void)send(a,MP_TRACK,track);
        }else{
            uint32_t p=a->selection.position,step=a->reply.has_video?1:1000;
            p=e->id==BACK?(p>step?p-step:0):(a->selection.length && step<a->selection.length-p?p+step:a->selection.length?a->selection.length-1:0);
            (void)send(a,MP_SEEK,p);
        }break;
    case TIME:case FRAMES:case TRACKS:a->selection.scale=(uint32_t)(e->id-TIME);show(a);break;
    case REWIND:a->selection.rewind^=1;show(a);break;
    case REPEAT:a->selection.repeat^=1;show(a);break;
    case COPY:copy(a);break;
    case EXIT:a->closing=1;du_window_close(&a->window);break;
    }
}
static void idle(void *ctx)
{
    struct app *a=ctx;struct mp_reply r;if(!mp_runtime_read(a->runtime,&r))return;
    unsigned op=a->pending.operation,was=a->reply.mode;
    a->busy=0;a->reply=r;a->error=(int)r.error;
    if(op==MP_OPEN){int cleanup=retired_cleanup(a,r.old_closed!=0);if(cleanup && !a->error)a->error=cleanup;}
    if(!r.error){
        if(op==MP_OPEN){mp_selection_open(&a->selection,r.kind,r.length);a->selection.in=r.start;
            if(a->embedded_pending){
                if(a->embedded_in>=r.start && a->embedded_in<=a->selection.out)a->selection.in=a->embedded_in;
                if(a->embedded_out>=a->selection.in && a->embedded_out<=a->selection.out)a->selection.out=a->embedded_out;
                a->embedded_pending=0;
            }
        }
        a->selection.position=r.position;
    }
    du_timer_stop(&a->ui,POLL);
    if(!r.error && r.mode==MP_PLAYING)du_timer_start(&a->ui,POLL,100000000,1);
    show(a);
    if(!a->error && op==MP_OPEN && a->autoplay){a->autoplay=0;play(a);}
    else if(!r.error && was==MP_PLAYING && r.mode==MP_STOPPED && op==MP_STATUS){
        if(a->selection.repeat)(void)send(a,MP_PLAY,a->selection.in);
        else if(a->selection.rewind)(void)send(a,MP_SEEK,a->selection.in);
    }else if(!r.error && op==MP_STOP && a->selection.rewind)(void)send(a,MP_SEEK,a->selection.in);
}
int main(int argc,char **argv)
{
    int channel,test,consume=0;const char *path;
    const char *transfer=NULL;
    for(int i=1;i<argc;i++)if(!strncmp(argv[i],"--embedded=",11)){
        const char *next=argv[i]+11;
        if(transfer){unlink(transfer);if(strcmp(transfer,next))unlink(next);return 2;}
        argv[i]+=11;transfer=argv[i];consume=1;
    }
    if(acc_args(argc,argv,"mplayer",&channel,&test,&path) || (transfer && path!=transfer)){if(transfer)unlink(transfer);return 2;}
    struct app *a=calloc(1,sizeof(*a));if(!a){if(transfer)unlink(transfer);return 1;}
    int w,h;acc_window_size(520,290,&w,&h);
    if(du_window_open_resizable(&a->window,&a->ui,channel,w,h,_("Media Player"),480,270)){if(transfer)unlink(transfer);free(a);return 1;}
    a->runtime=mp_runtime_start(wake,a);
    if(!a->runtime){if(transfer)unlink(transfer);du_window_destroy(&a->window);free(a);return 1;}
    a->file[0]=(struct du_menu_item){C_("menu:mplayer-file","&Open..."),OPEN,0x18,DU_CTRL,0};
    a->file[1]=(struct du_menu_item){C_("menu:mplayer-file","&Copy Object"),COPY,0x2e,DU_CTRL,0};a->file[2]=(struct du_menu_item){C_("menu:mplayer-file","E&xit"),EXIT,0,0,0};
    const char *devices[]={C_("menu:mplayer-device","&Wave Audio..."),C_("menu:mplayer-device","&MIDI Sequencer..."),C_("menu:mplayer-device","&AVI Video..."),C_("menu:mplayer-device","&CD Audio")};
    const char *scales[]={C_("menu:mplayer-scale","&Time"),C_("menu:mplayer-scale","&Frames"),C_("menu:mplayer-scale","&Tracks")};
    for(unsigned i=0;i<4;i++)a->device[i]=(struct du_menu_item){devices[i],DEVICE_WAVE+(int)i,0,0,0};
    for(unsigned i=0;i<3;i++)a->scale[i]=(struct du_menu_item){scales[i],TIME+(int)i,0,0,0};
    a->options[0]=(struct du_menu_item){C_("menu:mplayer-options","Auto &rewind"),REWIND,0,0,0};a->options[1]=(struct du_menu_item){C_("menu:mplayer-options","Auto re&peat"),REPEAT,0,0,0};
    a->edit[0]=(struct du_menu_item){C_("menu:mplayer-edit","&Copy Object"),COPY,0x2e,DU_CTRL,0};
    a->menus[0]=(struct du_menu){C_("menu:mplayer-bar","&File"),a->file,3};a->menus[1]=(struct du_menu){C_("menu:mplayer-bar","&Edit"),a->edit,1};
    a->menus[2]=(struct du_menu){C_("menu:mplayer-bar","&Device"),a->device,4};a->menus[3]=(struct du_menu){C_("menu:mplayer-bar","&Scale"),a->scale,3};a->menus[4]=(struct du_menu){C_("menu:mplayer-bar","&Options"),a->options,2};
    a->ui.menus=a->menus;a->ui.menu_count=5;a->ui.event=event;a->ui.layout=layout;a->ui.paint=paint;a->ui.user=a;
    struct du_rect zero={0};
    du_add(&a->ui,DU_LABEL,TITLE,zero,"");du_add(&a->ui,DU_LABEL,POSITION,zero,"");du_add(&a->ui,DU_LABEL,SELECTION,zero,"");
    struct du_widget *seek=du_add(&a->ui,DU_TRACKBAR,SEEK,zero,"");du_trackbar_set(seek,0,1,0,1,10,0);
    const char *buttons[]={"<",C_("dialog:mplayer","&Play"),C_("dialog:mplayer","Pa&use"),C_("dialog:mplayer","&Stop"),">",C_("dialog:mplayer","Mark &In"),C_("dialog:mplayer","Mark &Out")};
    int ids[]={BACK,PLAY,PAUSE,STOP,FORWARD,MARK_IN,MARK_OUT};
    for(unsigned i=0;i<7;i++)du_add(&a->ui,DU_BUTTON,ids[i],zero,buttons[i]);
    du_add(&a->ui,DU_STATUS,STATUS,zero,"");layout(&a->ui,a);show(a);
    du_window_accept_files(&a->window,1);
    if(test)du_window_move(&a->window,24,48);
    a->consume_embedded=consume;
    if(path)open_path(a,path);
    int result=du_run(&a->window,idle,a);
    mp_runtime_destroy(a->runtime);(void)retired_cleanup(a,1);if(a->embedded_path[0])unlink(a->embedded_path);du_window_destroy(&a->window);free(a);return result<0?1:0;
}
