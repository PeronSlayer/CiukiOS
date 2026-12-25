/* SPDX-License-Identifier: MIT
 * libnsfb surface glue; no PS/2, display grant, lease, or networking access. */
#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <ciuki/channel.h>
#include <ciuki/surface.h>
#include "libnsfb.h"
#include "libnsfb_plot.h"
#include "libnsfb_event.h"
#include "nsfb.h"
#include "surface.h"
#include "plot.h"
#include "ciuki_port/surface.h"
#include "ciuki_port/budget.h"
#include "ciuki_port/responsive.h"
#include "ciuki_port/logline.h"
#include "apps/libdeskui/clipboard.h"

extern void ciuki_chrome_caret_packet(const struct desk_packet *) __attribute__((weak));
extern int ciuki_chrome_caret_timeout(int) __attribute__((weak));
/* fx-nsresponsive: the blocking wait is not part of a turn (responsive.c);
 * weak, so the surface library links into host tests without the frontend. */
extern void ciuki_turn_mark(enum ciuki_turn_phase) __attribute__((weak));
extern bool (*ciuki_turn_reader)(void) __attribute__((weak));
extern bool (*ciuki_turn_yield)(unsigned *,bool *) __attribute__((weak));
/* Browser area round 4 (responsive.h): the frontend's scroll of the last
 * frame and its markers; weak, the surface links into host tests alone. */
extern bool (*ciuki_frontend_post_marker)(int,int) __attribute__((weak));
extern int ciuki_chrome_yield_cancels(const struct ciuki_browser_surface *,const struct desk_packet *,struct ciuki_cancel_scan *) __attribute__((weak));
extern void ciuki_chrome_cancel_scan_begin(const struct ciuki_browser_surface *,struct ciuki_cancel_scan *) __attribute__((weak));
/* fx-nsresponsive round 2: the front end's pans (gui.c fb_pan, patch 0061). */
extern void ciuki_pan_stats(uint64_t *pans,uint64_t *sticky_pans,uint64_t *sticky_px,uint64_t *repaints) __attribute__((weak));
/* fx-nsresponsive round 2: what reached the desktop while the browser was in
 * use, at most every 5 s and 120 times: "[netsurf] present", for the T23
 * record (scrolling sends DESK_SCROLL plus the exposed strip; a page pan is
 * never a full view of DAMAGE unless repaints= counts it). */
static void present_record(const struct ciuki_browser_surface *s)
{
    static struct ciuki_present_stats last;
    static uint64_t last_ms,pans0,sticky0,sticky_px0,repaints0;
    static unsigned records;
    struct timespec t;
    if(records>=120 || s->stats.presents==last.presents || clock_gettime(CLOCK_MONOTONIC,&t))return;
    uint64_t ms=(uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
    if(!last_ms) { last_ms=ms;last=s->stats;return; }
    if(ms-last_ms<5000)return;
    uint64_t pans=0,sticky=0,sticky_px=0,repaints=0;
    if(ciuki_pan_stats)ciuki_pan_stats(&pans,&sticky,&sticky_px,&repaints);
    const struct ciuki_present_stats *n=&s->stats;
    ciuki_log_line("[netsurf] present window_ms=%llu presents=%llu scrolls=%llu scroll_px=%llu damage_messages=%llu damage_px=%llu "
        "compared_px=%llu copied_px=%llu refused=%llu pans=%llu sticky_pans=%llu sticky_px=%llu full_repaints=%llu view=%ux%u",
        (unsigned long long)(ms-last_ms),(unsigned long long)(n->presents-last.presents),(unsigned long long)(n->scrolls-last.scrolls),
        (unsigned long long)(n->scroll_px-last.scroll_px),(unsigned long long)(n->messages-n->scrolls-(last.messages-last.scrolls)),
        (unsigned long long)(n->damage_px-last.damage_px),(unsigned long long)(n->compared_px-last.compared_px),
        (unsigned long long)(n->copied_px-last.copied_px),(unsigned long long)(n->refused-last.refused),
        (unsigned long long)(pans-pans0),(unsigned long long)(sticky-sticky0),(unsigned long long)(sticky_px-sticky_px0),
        (unsigned long long)(repaints-repaints0),s->current.info.width,s->current.info.height);
    last=*n;last_ms=ms;pans0=pans;sticky0=sticky;sticky_px0=sticky_px;repaints0=repaints;records++;
}
static bool clip_waiting;
static uint64_t clip_now(void)
{
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;
    return (uint64_t)ts.tv_sec*1000000000u+ts.tv_nsec;
}

/* G5 v3 clipboard RPCs belong to the connection (window/generation zero).
 * Keep unrelated input for the next UI turn, without recursive callbacks. */
static int clipboard_rpc(void *ctx,struct desk_clip_wire *w,const void *data,
                         struct desk_clip_wire *reply,void **out)
{
    struct ciuki_browser_surface *s=ctx;
    if(clip_waiting)return -EBUSY;
    if(s->closed || s->connection.disconnected)return -EPIPE;
    *out=NULL;
    int fd=-1,error=0,done=0;
    if(w->bytes) {
        uint32_t width,height;
        desk_clip_dims(w->bytes,&width,&height);
        fd=s->ops.create(width,height,CIUKI_SURFACE_XRGB8888);
        if(fd<0)return -errno;
        struct ciuki_surface_info info;
        if(s->ops.transport.info(fd,&info) || !desk_surface_valid(&info) || w->bytes>info.allocation_bytes)error=-EIO;
        else {
            void *map=s->ops.map(fd,PROT_READ|PROT_WRITE);
            if(!map || map==MAP_FAILED)error=-ENOMEM;
            else { memcpy(map,data,w->bytes);s->ops.unmap(map,info.allocation_bytes); }
        }
    }
    struct ciuki_message m;
    if(!error)error=desk_clip_message(&m,DESK_V3_VERSION,1,w,fd);
    /* fx-explorerperf round 5: a GET may wait for an owner's render (DESK_CLIP_RENDER_NS, Windows' 30 s) */
    uint64_t now=clip_now(),deadline=now+(w->op==DESK_CLIP_GET || w->op==DESK_CLIP_DISPLAY ? DESK_CLIP_GET_REPLY_NS : DESK_CLIP_REPLY_NS);
    if(!now)error=-EIO;
    clip_waiting=true;
    while(!error && s->ops.transport.send(s->connection.channel,&m,DONTWAIT)) {
        if(errno!=EAGAIN && errno!=EINTR) { error=-errno;break; }
        now=clip_now();if(!now || now>=deadline) { error=-ETIMEDOUT;break; }
        struct pollfd p={s->connection.channel,POLLOUT,0};poll(&p,1,10);
    }
    if(fd>=0)s->ops.transport.close(fd);
    while(!error && !done && !s->closed) {
        now=clip_now();if(!now || now>=deadline) { error=-ETIMEDOUT;break; }
        struct desk_packet p;
        int got=du3_next(&s->connection,&p);
        if(got<0 && (errno==EAGAIN || errno==EINTR)) {
            struct pollfd wait={s->connection.channel,POLLIN,0};poll(&wait,1,10);continue;
        }
        if(got!=1) { ciuki_browser_mark_closed(s,"clipboard-channel",got?errno:0);error=-EIO;break; }
        if(p.opcode==DESK_V3_CLIPBOARD_EVENT) {
            du_clip_observe(p.clip.sequence);
            /* fx-explorerperf round 4: the owner renders asynchronously: wait for it without the 3 s limit */
            if(p.clip.kind==DESK_CLIP_WAIT && p.clip.serial==w->serial)deadline=UINT64_MAX;
            if(p.clip.kind==DESK_CLIP_REPLY && p.clip.serial==w->serial) {
                *reply=p.clip;done=1;error=reply->result;
                if(reply->op!=w->op)error=-EIO;
                if(!error && w->op==DESK_CLIP_GET && reply->bytes) {
                    struct ciuki_surface_info info;
                    if(p.clipboard_fd<0 || s->ops.transport.info(p.clipboard_fd,&info) ||
                       !desk_surface_valid(&info) || reply->bytes>info.allocation_bytes)error=-EIO;
                    else {
                        void *map=s->ops.map(p.clipboard_fd,PROT_READ);
                        if(!map || map==MAP_FAILED)error=-ENOMEM;
                        else {
                            *out=malloc(reply->bytes);
                            if(!*out)error=-ENOMEM;else memcpy(*out,map,reply->bytes);
                            s->ops.unmap(map,info.allocation_bytes);
                        }
                    }
                }
            }
            if(p.clipboard_fd>=0)s->ops.transport.close(p.clipboard_fd);
        } else if(p.window_id==s->window && p.generation==s->generation) {
            if(p.opcode==DESK_PING) {
                if(du3_ui_progress(&s->connection,s->window,s->generation,p.serial))error=-EIO;
            } else if(!ciuki_browser_hold(s,&p))error=-ENOMEM;
        }
    }
    if(!error && !done)error=-EIO;
    clip_waiting=false;
    return error;
}

struct ciuki_browser_surface *ciuki_browser_active;
int ciuki_browser_channel=-1;
/* The native fetcher supplies its sockets, DNS completion and real expiry. */
int (*ciuki_browser_wait)(int,int);
/* The next packet for this window from the desktop channel; channel loss is
 * recorded as the close reason. EAGAIN/EINTR: nothing to read now. */
static bool receive(struct ciuki_browser_surface *s,struct desk_packet *p)
{
    for(unsigned foreign=0;foreign<CIUKI_BROWSER_DRAIN;foreign++) {
        int r=du3_next(&s->connection,p);
        if(r<=0) {
            if(r==0)ciuki_browser_mark_closed(s,"channel-eof",0);
            else if(errno!=EAGAIN && errno!=EINTR)ciuki_browser_mark_closed(s,"channel-error",errno);
            return false;
        }
        if(p->opcode==DESK_V3_CLIPBOARD_EVENT) {
            du_clip_observe(p->clip.sequence);
            if(p->clipboard_fd>=0)s->ops.transport.close(p->clipboard_fd);
            continue;
        }
        if(p->window_id==s->window && p->generation==s->generation)return true;
    }
    return false;
}
/* f6-20 keepalive: called (rate-limited) from long layouts and paints on the
 * UI thread. Read the channel so the desktop's queue for this client never
 * fills, but process nothing: PONG stays a UI-turn acknowledgement. */
static void pump(void)
{
    struct ciuki_browser_surface *s=ciuki_browser_active;
    if(!s || s->in_input || s->closed)return;
    struct desk_packet p;
    s->pumps++;
    /* fx-11: drain the whole channel; with room, a hold never refuses. */
    while(ciuki_browser_held_room(s) && receive(s,&p))
        if(!ciuki_browser_hold(s,&p))break;
}
/* fx-nsresponsive round 4: the slice points' channel read (responsive.h);
 * none inside the surface's own input dispatch. */
static bool slice_read(void)
{
    struct ciuki_browser_surface *s=ciuki_browser_active;
    if(!s || s->in_input || s->closed)return false;
    pump();
    return true;
}
/* Browser area round 3: the yield turn inside a layout pass or between paint
 * bands (responsive.h). PING is answered out of order; held input is handed
 * to the chrome from the oldest packet on while the chrome can take it
 * without running a command (ciuki_chrome_yield_safe); page input it routes
 * is only queued (ciuki_browser_input). The first packet it cannot take
 * stops the hand-over until the next main-loop turn drains the ring, so the
 * order of input is kept. */
static bool yield_blocked;
/* Browser area round 4 (responsive.h): a page wheel or scroll-bar packet the
 * frontend takes at once in a yield turn (the last frame moves); false when
 * it goes the normal way (queued for the page). Motion is always also
 * queued: the page tracks the pointer after the operation. */
static bool async_take(struct ciuki_browser_surface *s,const struct desk_packet *p)
{
    const struct ciuki_input_event *e=&p->event;
    int top=CIUKI_BROWSER_TOP,bottom=(int)s->current.info.height-CIUKI_BROWSER_STATUS;
    if(e->type==CIUKI_INPUT_WHEEL) {
        /* a page drag in progress keeps its order; outside the page: the chrome's */
        if(s->buttons || s->mouse_y<top || s->mouse_y>=bottom || !ciuki_frontend_yield_wheel || !e->value)return false;
        if(!ciuki_frontend_yield_wheel(s->mouse_x,s->mouse_y-top,e->value))return false;
        ciuki_browser_input_handled(s,e->monotonic_ns,true);
        return true;
    }
    if(e->type==CIUKI_INPUT_HWHEEL) {
        /* browser area round 5: the horizontal wheel (fx-usbhid, > 0 right) too */
        if(s->buttons || s->mouse_y<top || s->mouse_y>=bottom || !ciuki_frontend_yield_hwheel || !e->value)return false;
        if(!ciuki_frontend_yield_hwheel(s->mouse_x,s->mouse_y-top,e->value))return false;
        ciuki_browser_input_handled(s,e->monotonic_ns,true);
        return true;
    }
    if(!ciuki_frontend_yield_pointer)return false;
    if(e->type==CIUKI_INPUT_MOTION) {
        (void)ciuki_frontend_yield_pointer(0,e->value,e->value2-top);
        return false;
    }
    if(e->type!=CIUKI_INPUT_BUTTON || e->code!=1)return false;
    if(e->value && (s->buttons || s->mouse_y<top || s->mouse_y>=bottom))return false;
    if(!ciuki_frontend_yield_pointer(e->value?1:2,s->mouse_x,s->mouse_y-top))return false;
    /* the bar's release then reaches it after the operation too (surface.c
     * passes only releases of buttons it saw pressed) */
    if(e->value)s->buttons|=1u<<1; else s->buttons&=~(1u<<1);
    ciuki_browser_input_handled(s,e->monotonic_ns,true);
    return true;
}
/* Browser area round 4: a held command that leaves or stops the page asks the
 * running operation to end at its next slice point (responsive.h). */
/* Round 5 (every command cancels): every held packet is classified, in
 * order, with the pointer and modifiers the packets before it leave. The
 * commands run in that order after the operation: the layout pass is cut
 * only when none of them reads the layout (the selection, a page field,
 * printing) and no page click waits before them. */
static void cancel_scan(struct ciuki_browser_surface *s)
{
    if(!ciuki_turn_cancel_request)return;
    const struct desk_packet *p;
    struct ciuki_cancel_scan st={.x=s->mouse_x,.y=s->mouse_y,.pressed=-1};
    if(ciuki_chrome_cancel_scan_begin)ciuki_chrome_cancel_scan_begin(s,&st);
    bool command=false,layout=true;
    for(unsigned i=0;(p=ciuki_browser_held_at(s,i));i++) {
        int kind=p->opcode==DESK_CLOSE_REQUEST?CIUKI_CHROME_CANCEL_ALL:
            ciuki_chrome_yield_cancels?ciuki_chrome_yield_cancels(s,p,&st):CIUKI_CHROME_CANCEL_NONE;
        if(kind==CIUKI_CHROME_CANCEL_NONE)continue;
        command=true;
        if(kind==CIUKI_CHROME_CANCEL_KEEP_LAYOUT)layout=false;
    }
    if(command)ciuki_turn_cancel_request(layout && !ciuki_browser_queued_clicks(s));
}
static bool post_marker(int dx,int dy)
{
    struct ciuki_browser_surface *s=ciuki_browser_active;
    return s && ciuki_browser_post_marker(s,dx,dy);
}
static bool yield_turn(unsigned *packets,bool *held)
{
    struct ciuki_browser_surface *s=ciuki_browser_active;
    *packets=0;*held=false;
    if(!s || s->in_input || s->closed || !s->ready || ciuki_chrome_reentered())return false;
    pump();
    struct desk_packet p;
    unsigned handled=0;
    while(ciuki_browser_held_take(s,DESK_PING,&p)) { s->ping=p.serial;handled++; }
    s->in_input=true;
    const struct desk_packet *next;
    while(!yield_blocked && handled<CIUKI_BROWSER_DRAIN && (next=ciuki_browser_held_peek(s))) {
        bool input=next->opcode==DESK_KEY || next->opcode==DESK_MOTION || next->opcode==DESK_BUTTON;
        if(!input || !ciuki_chrome_yield_safe(s,next)) { yield_blocked=true;break; }
        (void)ciuki_browser_unhold(s,&p);
        ciuki_browser_packet(s,&p);
        if(ciuki_chrome_caret_packet)ciuki_chrome_caret_packet(&p);
        if(!async_take(s,&p)) {
            unsigned queued=s->count;
            ciuki_chrome_dispatch(s,&p.event);
            /* the chrome took it: its frame is this turn's */
            if(s->count==queued)ciuki_browser_input_handled(s,p.event.monotonic_ns,false);
        }
        handled++;
    }
    s->in_input=false;
    if(s->held_count)cancel_scan(s);
    ciuki_chrome_yield_render();
    ciuki_browser_present(s);present_record(s);
    if(s->ping && !du3_ui_progress(&s->connection,s->window,s->generation,s->ping))s->ping=0;
    *packets=handled;*held=s->held_count!=0;
    return handled!=0;
}
static int defaults(nsfb_t *fb)
{ fb->width=ciuki_browser_web() ? (int)ciuki_web_component.width : 800;fb->height=ciuki_browser_web() ? (int)ciuki_web_component.height : 542;fb->format=NSFB_FMT_XRGB8888;select_plotters(fb);return 0; }
/* fx-deskaccel round 3: libnsfb's generic copy (plot/generic.c copy, the
 * pan of fb_pan in frontends/framebuffer/gui.c) moves pixels within back;
 * the Ciuki surface learns the translation to send DESK_SCROLL. */
static nsfb_plotfn_copy_t *generic_copy;
static bool ciuki_copy(nsfb_t *fb,nsfb_bbox_t *src,nsfb_bbox_t *dst)
{
    struct ciuki_browser_surface *s=fb->surface_priv;
    /* fx-nsresponsive round 2: the generic copy's update of the destination
     * is not damage; the move is (ciuki_browser_scroll). */
    if(s && src && dst)s->in_copy=true;
    bool copied=generic_copy && generic_copy(fb,src,dst);
    if(s)s->in_copy=false;
    if(!copied) { if(s && dst)ciuki_browser_update(s,(nsfb_bbox_t){dst->x0,dst->y0+CIUKI_BROWSER_TOP,dst->x1,dst->y1+CIUKI_BROWSER_TOP});return false; }
    if(s && src && dst) {
        nsfb_bbox_t d={dst->x0,dst->y0+CIUKI_BROWSER_TOP,dst->x1,dst->y1+CIUKI_BROWSER_TOP};
        ciuki_browser_scroll(s,d,dst->x0-src->x0,dst->y0-src->y0);
    }
    return true;
}
static void bind_surface(nsfb_t *fb,struct ciuki_browser_surface *s)
{
    fb->width=s->current.info.width;
    fb->height=s->current.info.height-CIUKI_BROWSER_TOP-CIUKI_BROWSER_STATUS;
    fb->ptr=(uint8_t *)s->current.back+CIUKI_BROWSER_TOP*s->current.info.stride;
    fb->linelen=s->current.info.stride; fb->format=NSFB_FMT_XRGB8888;
    select_plotters(fb); fb->clip=(nsfb_bbox_t){0,0,fb->width,fb->height};
    if(fb->plotter_fns && fb->plotter_fns->copy!=ciuki_copy) { generic_copy=fb->plotter_fns->copy;fb->plotter_fns->copy=ciuki_copy; }
}
static int initialise(nsfb_t *fb)
{
    if(ciuki_browser_active)return -1;
    if(ciuki_browser_web()) { fb->width=(int)ciuki_web_component.width;fb->height=(int)ciuki_web_component.height; }
    if(ciuki_browser_embedded()) { fb->width=(int)ciuki_help_width;fb->height=(int)ciuki_help_height; }
    /* f6-19: a launch without --channel-fd (Programs menu, desktop icon, Run,
     * ShellExecute before the program record granted it) still owns the
     * desktop channel the launcher mapped at fd 3; a non-channel fd fails HELLO. */
    int channel=ciuki_browser_channel>=0 ? ciuki_browser_channel : CIUKI_BROWSER_CHANNEL_FD;
    struct ciuki_browser_surface *s=calloc(1,sizeof(*s));
    if(!s)return -1;
    const struct ciuki_browser_ops ops={
        .transport={ciuki_channel_send,ciuki_help_next ? ciuki_help_next : ciuki_channel_recv,ciuki_surface_info,close},
        .create=ciuki_surface_create,.map=ciuki_surface_map,.unmap=munmap};
    if(ciuki_browser_open(s,&ops,channel,fb->width,fb->height+CIUKI_BROWSER_TOP+CIUKI_BROWSER_STATUS)) { free(s);return -1; }
    fb->surface_priv=ciuki_browser_active=s; bind_surface(fb,s);
    du_clip_bind(clipboard_rpc,s);
    ciuki_chrome_init(s);ciuki_ui_pump=pump;if(&ciuki_turn_reader)ciuki_turn_reader=slice_read;
    if(&ciuki_turn_yield)ciuki_turn_yield=yield_turn;
    if(&ciuki_frontend_post_marker)ciuki_frontend_post_marker=post_marker;
    yield_blocked=false;return 0;
}
static int finalise(nsfb_t *fb)
{
    struct ciuki_browser_surface *s=fb->surface_priv;
    ciuki_ui_pump=NULL;if(&ciuki_turn_reader)ciuki_turn_reader=NULL;
    if(&ciuki_turn_yield)ciuki_turn_yield=NULL;
    if(&ciuki_frontend_post_marker)ciuki_frontend_post_marker=NULL;
    du_clip_bind(NULL,NULL);
    if(s) { ciuki_chrome_release();ciuki_browser_close(s);free(s); }
    ciuki_browser_active=NULL;fb->ptr=NULL;fb->surface_priv=NULL;return 0;
}
static int geometry(nsfb_t *fb,int w,int h,enum nsfb_format_e format)
{
    (void)format;
    if(fb->surface_priv) { bind_surface(fb,fb->surface_priv);return 0; }
    if(w>0)fb->width=w; if(h>0)fb->height=h;
    if(fb->width<(ciuki_browser_embedded()?1:300) || fb->width>(ciuki_browser_embedded()?CIUKI_HELP_VIEW_MAX:1024) ||
       fb->height<(ciuki_browser_embedded()?1:200) || fb->height>(ciuki_browser_embedded()?CIUKI_HELP_VIEW_MAX:710))return -1;   /* fx-resize round 2 */
    fb->format=NSFB_FMT_XRGB8888;select_plotters(fb);fb->linelen=fb->width*4;return 0;
}
static bool input(nsfb_t *fb,nsfb_event_t *event,int timeout)
{
    if(ciuki_help_turn)ciuki_help_turn();
    struct ciuki_browser_surface *s=fb->surface_priv;
    if(!s)return false;
    /* A main-loop turn drains the held ring in order: yield turns resume. */
    yield_blocked=false;
    if(ciuki_browser_event(s,event))return true;
    /* f6-20: drain the channel, held packets first, instead of one input
     * packet per UI turn: a slow turn (the T23) with the pointer moving over
     * the window otherwise fell behind until the desktop's 64-message queue
     * for this v3 client filled and the desktop dropped the client (the
     * browser then quit on channel EOF). Motion is coalesced in the queue. */
    s->in_input=true;
    for(unsigned turns=0;turns<CIUKI_BROWSER_DRAIN;turns++) {
        struct desk_packet p;
        if(!ciuki_browser_unhold(s,&p) && !receive(s,&p))break;
        ciuki_browser_packet(s,&p);
        if(ciuki_chrome_caret_packet)ciuki_chrome_caret_packet(&p);
        if(p.opcode==DESK_KEY || p.opcode==DESK_MOTION || p.opcode==DESK_BUTTON) {
            unsigned queued=s->count;
            ciuki_chrome_dispatch(s,&p.event);
            if(s->count==queued)ciuki_browser_input_handled(s,p.event.monotonic_ns,false);
        } else if((p.opcode==DESK_V3_ACTIVATE && !p.focused) || p.opcode==DESK_V3_POINTER_STATE)ciuki_chrome_release();
    }
    s->in_input=false;
    /* Browser area round 4: the held commands ran (or are queued in order
     * for the frontend): a cancel request has done its work. */
    if(ciuki_turn_cancel_clear)ciuki_turn_cancel_clear();
    /* fx-11: input dropped by a full hold ring during a long layout may have
     * contained key or button releases: resynchronise like a focus loss. */
    if(s->held_resync && !s->held_count) { s->held_resync=false; ciuki_browser_release(s); }
    if(s->resized) {
        bind_surface(fb,s);s->resized=false;ciuki_chrome_resize();
        event->type=NSFB_EVENT_RESIZE;event->value.resize.w=fb->width;event->value.resize.h=fb->height;return true;
    }
    ciuki_chrome_render();ciuki_browser_present(s);present_record(s);
    /* Only this UI turn can acknowledge liveness. */
    if(s->ping && !du3_ui_progress(&s->connection,s->window,s->generation,s->ping))s->ping=0;
    if(s->closed) { event->type=NSFB_EVENT_CONTROL;event->value.controlcode=NSFB_CONTROL_QUIT;return true; }
    if(ciuki_browser_event(s,event))return true;
    if(ciuki_chrome_caret_timeout)timeout=ciuki_chrome_caret_timeout(timeout);
    if(timeout) {
        int r;
        if(ciuki_turn_mark)ciuki_turn_mark(CIUKI_TURN_WAIT);
        if(ciuki_browser_wait)r=ciuki_browser_wait(s->connection.channel,timeout);
        else { struct pollfd fd={s->connection.channel,POLLIN,0};r=poll(&fd,1,timeout); }
        if(ciuki_turn_mark)ciuki_turn_mark(CIUKI_TURN_INPUT);
        if(r<0 && errno!=EINTR)ciuki_browser_mark_closed(s,"event-wait",errno);
    }
    return false;
}
static int claim(nsfb_t *fb,nsfb_bbox_t *box) { (void)fb;(void)box;return 0; }
static int update(nsfb_t *fb,nsfb_bbox_t *box)
{
    struct ciuki_browser_surface *s=fb->surface_priv;if(!s)return -1;
    nsfb_bbox_t b=box?*box:(nsfb_bbox_t){0,0,fb->width,fb->height};
    b.y0+=CIUKI_BROWSER_TOP;b.y1+=CIUKI_BROWSER_TOP;
    return ciuki_browser_update(s,b);
}
static int cursor(nsfb_t *fb,struct nsfb_cursor_s *value) { (void)fb;(void)value;return 0; }
static const nsfb_surface_rtns_t routines={.defaults=defaults,.initialise=initialise,.finalise=finalise,
    .geometry=geometry,.input=input,.claim=claim,.update=update,.cursor=cursor};
NSFB_SURFACE_DEF(ciuki,NSFB_SURFACE_CIUKI,&routines)
