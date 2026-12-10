/* SPDX-License-Identifier: MIT
 * Byte-encoded desktop v3 binding, testable without a kernel or framebuffer. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include "surface.h"
#include "responsive.h"
/* Standalone transport fixtures do not link the browser chrome. */
extern void ciuki_chrome_launch_result(const struct desk_packet *) __attribute__((weak));
extern void ciuki_chrome_notify_event(const struct desk_packet *) __attribute__((weak));   /* fx-notify */
#include "apps/libdeskui/keymap.h"
#include "apps/desktop/input_text.h"
#include "third_party/pixman/pixman-region32.c"
static void lag_presented(struct ciuki_browser_surface *s);   /* browser area round 4 */

struct ciuki_web_geometry ciuki_web_component;
int ciuki_browser_web_argument(const char *text)
{
    struct ciuki_web_geometry g={0};unsigned *fields[]={&g.slot,&g.x,&g.y,&g.width,&g.height};
    const char *p=text;
    for(unsigned i=0;i<5;i++) {
        if(*p<'0' || *p>'9') return -1;
        unsigned n=0;
        while(*p>='0' && *p<='9') { if(n>4096) return -1;n=n*10+(unsigned)(*p++-'0'); }
        *fields[i]=n;
        if(i<4) { if(*p++!=',')return -1; } else if(*p)return -1;
    }
    if(g.slot<1 || g.slot>4 || g.x>4096 || g.y>4096 || g.width<300 || g.width>1024 || g.height<200 || g.height>768) return -1;
    ciuki_web_component=g;return 0;
}
static void damage_release(struct ciuki_browser_surface *s)
{
    if(s->damage_region) { pixman_region32_fini(s->damage_region);free(s->damage_region);s->damage_region=NULL; }
}

static void drop(struct ciuki_browser_surface *s,struct ciuki_browser_storage *b)
{
    if (b->map) s->ops.unmap(b->map,b->info.allocation_bytes);
    if (b->fd>=0) s->ops.transport.close(b->fd);
    free(b->back); memset(b,0,sizeof(*b)); b->fd=-1;
}
static int allocate(struct ciuki_browser_surface *s,struct ciuki_browser_storage *b,int w,int h)
{
    /* fx-resize round 2: an embedded view (Help, Mail) follows its host's pane up to CIUKI_HELP_VIEW_MAX. */
    int max_w=ciuki_browser_embedded()?CIUKI_HELP_VIEW_MAX:1024, max_h=ciuki_browser_embedded()?CIUKI_HELP_VIEW_MAX:768;
    if(w<(ciuki_browser_embedded()?1:300) || w>max_w || h<(ciuki_browser_embedded()?1:200+CIUKI_BROWSER_TOP+CIUKI_BROWSER_STATUS) || h>max_h) { errno=EINVAL; return -1; }
    memset(b,0,sizeof(*b)); b->fd=-1;
    b->fd=s->ops.create(w,h,CIUKI_SURFACE_XRGB8888);
    if(b->fd<0) return -1;
    b->info.size=sizeof(b->info);
    if(s->ops.transport.info(b->fd,&b->info) || !desk_surface_valid(&b->info) ||
       b->info.width!=(unsigned)w || b->info.height!=(unsigned)h) goto fail;
    b->map=s->ops.map(b->fd,PROT_READ|PROT_WRITE);
    if(b->map==MAP_FAILED) b->map=NULL;
    if(!b->map) goto fail;
    b->back=calloc(1,b->info.allocation_bytes);
    if(!b->back) goto fail;
    return 0;
fail:
    drop(s,b); return -1;
}
int ciuki_browser_open(struct ciuki_browser_surface *s,const struct ciuki_browser_ops *ops,int channel,int w,int h)
{
    memset(s,0,sizeof(*s)); s->ops=*ops;
    s->current.fd=s->pending.fd=-1; s->connection.channel=channel;
    s->window=1; s->generation=1;
    if(allocate(s,&s->current,w,h)) goto fail;
    if(du3_connect(&s->connection,channel,&s->ops.transport)) goto fail;
    uint8_t b[100]={0}; const char *title="NetSurf - CiukiOS";char component_title[32]; /* l10n-ignore */
    if(ciuki_browser_web()) { snprintf(component_title,sizeof(component_title),"Desktop Web %u",ciuki_web_component.slot);title=component_title; } /* l10n-ignore */
    desk_put32(b,ciuki_browser_web() ? DESK_V3_POPUP|DESK_V3_DESKTOP : DESK_V3_OVERLAPPED);
    desk_put32(b+12,ciuki_browser_web() ? ciuki_web_component.x : 40);
    desk_put32(b+16,ciuki_browser_web() ? ciuki_web_component.y : 40);
    desk_put32(b+20,w); desk_put32(b+24,h); desk_put32(b+28,1);
    desk_put32(b+32,strlen(title)); memcpy(b+36,title,strlen(title));
    s->create_request=du3_request(&s->connection,DESK_CREATE_WINDOW,s->window,s->generation,b,36+strlen(title),s->current.fd);
    if(!s->create_request) goto fail;
    return 0;
fail:
    ciuki_browser_mark_closed(s,"surface-open-failed",errno);
    ciuki_browser_close(s); return -1;
}
void ciuki_browser_mark_closed(struct ciuki_browser_surface *s,const char *reason,int detail)
{
    if(!s->closed && !s->close_reason) { s->close_reason=reason; s->close_detail=detail; }
    s->closed=true;
}
void ciuki_browser_close(struct ciuki_browser_surface *s)
{
    damage_release(s);
    if(s->ready && !s->connection.disconnected)
        du3_request(&s->connection,DESK_CLOSE,s->window,s->generation,NULL,0,-1);
    drop(s,&s->pending); drop(s,&s->current);
    if(s->connection.channel>=0) s->ops.transport.close(s->connection.channel);
    s->connection.channel=-1; s->connection.disconnected=1;
    ciuki_browser_mark_closed(s,"surface-closed",0);
}
void ciuki_browser_damage(struct ciuki_browser_surface *s,nsfb_bbox_t b)
{
    int w=s->current.info.width,h=s->current.info.height;
    if(b.x0<0)b.x0=0; if(b.y0<0)b.y0=0;
    if(b.x1>w)b.x1=w; if(b.y1>h)b.y1=h;
    if(b.x1<=b.x0 || b.y1<=b.y0)return;
    if(!s->dirty) {
        s->damage=b;damage_release(s);
        s->damage_region=malloc(sizeof(pixman_region32_t));
        if(s->damage_region)pixman_region32_init(s->damage_region);
    }
    else {
        if(b.x0<s->damage.x0)s->damage.x0=b.x0; if(b.y0<s->damage.y0)s->damage.y0=b.y0;
        if(b.x1>s->damage.x1)s->damage.x1=b.x1; if(b.y1>s->damage.y1)s->damage.y1=b.y1;
    }
    if(s->damage_region && !pixman_region32_union_rect(s->damage_region,s->damage_region,
        b.x0,b.y0,(unsigned)(b.x1-b.x0),(unsigned)(b.y1-b.y0)))damage_release(s);
    s->dirty=true;
}
int ciuki_browser_cursor(struct ciuki_browser_surface *s,unsigned shape)
{
    if(!s || !s->ready || s->closed) { errno=EAGAIN;return -1; }
    if(shape>=DESK_CURSOR_COUNT) { errno=EINVAL;return -1; }
    if(s->cursor_valid && s->cursor_shape==shape)return 0;
    /* Bitmap index and visibility remain zero: the system cursor is visible.
     * Remember only accepted sends, so EAGAIN retries on the next UI turn. */
    uint8_t b[12]={0};desk_put32(b,shape);
    if(!du3_request(&s->connection,DESK_SET_CURSOR,s->window,s->generation,b,sizeof(b),-1))return -1;
    s->cursor_shape=shape;s->cursor_valid=true;return 0;
}
/* fx-nsperf (T23 trial 2ca3b0b6, "pages render at 1-2 fps"): f2-98b sent
 * one DAMAGE per changed pixel run, joining runs only when adjacent rows had
 * the same x range. Text changes on almost every row in many short runs: a
 * 100-pixel wheel step on a text page sent 7,700-24,000 messages. Each is a
 * channel send, a desktop read, damage bookkeeping and a RESULT; the channel
 * holds 64 messages and the desktop reads 16 of a client per service turn,
 * so a refused send also restarted the comparison of the whole region.
 * The host frame bench (framebench.c) models that frame at 0.75-2.3 s on
 * the T23.
 *
 * Now rows are compared with memcmp and a changed row copies only its first
 * to last changed pixel. Changed rows closer than CIUKI_PRESENT_GAP rows form
 * one band, sent as one DAMAGE of the band's bounding box: everything else
 * inside that box is already equal, so the desktop reads the same pixels it
 * did before. A rectangle sends at most CIUKI_PRESENT_BANDS bands (the last
 * absorbs the rest), so a frame is a handful of messages, not thousands. An
 * unchanged frame still sends nothing and separate damage rectangles stay
 * separate (f2-98b). */
#define CIUKI_PRESENT_GAP 16
#define CIUKI_PRESENT_BANDS 8
#define CIUKI_PRESENT_RECTS 16
static int send_damage(struct ciuki_browser_surface *s,nsfb_bbox_t b)
{
    uint8_t wire[16]; desk_put32(wire,b.x0); desk_put32(wire+4,b.y0);
    desk_put32(wire+8,b.x1-b.x0); desk_put32(wire+12,b.y1-b.y0);
    uint32_t request=du3_request(&s->connection,DESK_DAMAGE,s->window,s->generation,wire,16,-1);
    if(!request) { s->retry_damage=b;s->retry_present=true;s->stats.refused++;return -1; }
    s->retry_present=false;s->stats.messages++;s->stats.damage_px+=(uint64_t)(b.x1-b.x0)*(uint64_t)(b.y1-b.y0);
    /* RESULT acknowledges queuing only. As in libdeskui, drawing stays in
     * back; changed pixels are copied just before DAMAGE, without a
     * consumption wait. The compositor may read during this copy (accepted
     * intra-frame tearing). */
    return 0;
}
/* Published areas leave the region, so a present resumed after a refused
 * send compares only what is left: the rectangles already presented and the
 * top rows of the one that was refused. */
struct present_done { nsfb_bbox_t box[CIUKI_PRESENT_RECTS+1]; unsigned count; };
static void done_add(struct present_done *d,nsfb_bbox_t b)
{ if(d->count<sizeof(d->box)/sizeof(*d->box) && b.x1>b.x0 && b.y1>b.y0)d->box[d->count++]=b; }
/* *done_y: the rows above it are equal in map and back and their bands sent. */
static int present_area(struct ciuki_browser_surface *s,nsfb_bbox_t bounds,int *done_y)
{
    unsigned stride=s->current.info.stride/4;
    size_t width=(size_t)(bounds.x1-bounds.x0);
    nsfb_bbox_t band={0};
    bool open=false;unsigned bands=0;int last=0;
    *done_y=bounds.y0;
    for(int y=bounds.y0;y<bounds.y1;y++) {
        uint32_t *map=s->current.map+(size_t)y*stride,*back=s->current.back+(size_t)y*stride;
        if(!memcmp(map+bounds.x0,back+bounds.x0,width*4)) {
            s->stats.compared_px+=width;
            if(open && y-last>CIUKI_PRESENT_GAP && bands+1<CIUKI_PRESENT_BANDS) {
                open=false;bands++;
                if(send_damage(s,band))return -1;
                *done_y=band.y1;
            }
            continue;
        }
        int x0=bounds.x0,x1=bounds.x1;
        while(map[x0]==back[x0])x0++;
        while(map[x1-1]==back[x1-1])x1--;
        s->stats.compared_px+=(uint64_t)(x0-bounds.x0)+(uint64_t)(bounds.x1-x1)+1;
        memcpy(map+x0,back+x0,(size_t)(x1-x0)*4);
        s->stats.copied_px+=(uint64_t)(x1-x0);
        if(!open) { band=(nsfb_bbox_t){x0,y,x1,y+1};open=true; }
        else {
            if(x0<band.x0)band.x0=x0;
            if(x1>band.x1)band.x1=x1;
            band.y1=y+1;
        }
        last=y;
    }
    if(open && send_damage(s,band))return -1;
    *done_y=bounds.y1;
    return 0;
}
/* fx-deskaccel round 3: a pan copy as DESK_SCROLL (apps/desktop/protocol.h),
 * the ScrollWindowEx hint: the desktop moves the pixels it already shows
 * with a screen-to-screen copy instead of composing the whole viewport
 * again (Windows 98: ScrollWindowEx is a screen-to-screen BitBlt in the
 * display driver; X11 CopyArea). back already holds the moved pixels
 * (libnsfb's generic copy). The same copy is replayed on the shared map
 * before the message, so the rows compare equal below and are not
 * damaged again; the desktop proves every row it copies against the map.
 * A refused send leaves the moved rows to the retried DAMAGE; scrolls the
 * turn cannot hold (more than CIUKI_BROWSER_SCROLLS) are only damage. */
/* fx-nsresponsive round 2: the moved rows are not damage. The map will be
 * moved exactly as back was (present_scrolls), so after the move back and
 * the map differ only where they differed at the source: the pending
 * damage inside the source moves with the pixels; the pending damage the
 * move overwrote is gone. The desktop damages the scrolled rectangle itself
 * (client.c DESK_SCROLL) and proves the copy. Before, every pan compared
 * the whole moved area (about 340,000 pixels of an 800x526 view, 4 ms on
 * the T23 model per frame, twelve frames per smooth wheel detent). A pan
 * that cannot be sent (overflow, out of bounds) damages every unsent
 * rectangle, as before. */
static void scroll_damage_move(struct ciuki_browser_surface *s,nsfb_bbox_t dest,nsfb_bbox_t source,int dx,int dy)
{
    if(!s->dirty)return;
    if(!s->damage_region) { ciuki_browser_damage(s,dest);return; }
    pixman_region32_t moved;
    pixman_region32_init_rect(&moved,source.x0,source.y0,(unsigned)(source.x1-source.x0),(unsigned)(source.y1-source.y0));
    bool ok=pixman_region32_intersect(&moved,&moved,s->damage_region);
    if(ok) {
        pixman_region32_translate(&moved,dx,dy);
        pixman_region32_t gone;
        pixman_region32_init_rect(&gone,dest.x0,dest.y0,(unsigned)(dest.x1-dest.x0),(unsigned)(dest.y1-dest.y0));
        ok=pixman_region32_subtract(s->damage_region,s->damage_region,&gone) &&
           pixman_region32_union(s->damage_region,s->damage_region,&moved);
        pixman_region32_fini(&gone);
    }
    pixman_region32_fini(&moved);
    /* On allocation failure: the bounds (old behaviour) plus the moved rows. */
    if(!ok) { damage_release(s);ciuki_browser_damage(s,dest); }
}
static void scroll_unsent(struct ciuki_browser_surface *s)
{
    for(unsigned i=0;i<s->scroll_count;i++)ciuki_browser_damage(s,s->scrolls[i].dest);
    s->scroll_count=0;
}
void ciuki_browser_scroll(struct ciuki_browser_surface *s,nsfb_bbox_t dest,int dx,int dy)
{
    if(!s || (!dx && !dy))return;
    int w=s->current.info.width,h=s->current.info.height;
    nsfb_bbox_t source={dest.x0-dx,dest.y0-dy,dest.x1-dx,dest.y1-dy};
    if(s->scroll_overflow || s->scroll_count==CIUKI_BROWSER_SCROLLS || dest.x0<0 || dest.y0<0 ||
       dest.x1>w || dest.y1>h || dest.x1<=dest.x0 || dest.y1<=dest.y0 ||
       source.x0<0 || source.y0<0 || source.x1>w || source.y1>h) {
        scroll_unsent(s);ciuki_browser_damage(s,dest);s->scroll_overflow=true;return;
    }
    scroll_damage_move(s,dest,source,dx,dy);
    if(!s->dirty) {
        /* Nothing else to present: an empty region carries the scroll. */
        damage_release(s);s->damage=(nsfb_bbox_t){0,0,0,0};
        s->damage_region=malloc(sizeof(pixman_region32_t));
        if(s->damage_region)pixman_region32_init(s->damage_region);
        s->dirty=true;
    }
    s->scrolls[s->scroll_count++]=(struct ciuki_browser_scroll){dest,dx,dy};
}
static int present_scrolls(struct ciuki_browser_surface *s)
{
    unsigned stride=s->current.info.stride/4;
    while(s->scroll_count && !s->scroll_overflow) {
        struct ciuki_browser_scroll c=s->scrolls[0];
        size_t width=(size_t)(c.dest.x1-c.dest.x0);
        for(int n=0;n<c.dest.y1-c.dest.y0;n++) {
            int y=c.dy>0 ? c.dest.y1-1-n : c.dest.y0+n;
            memmove(s->current.map+(size_t)y*stride+c.dest.x0,
                    s->current.map+(size_t)(y-c.dy)*stride+c.dest.x0-c.dx,width*4);
        }
        s->scroll_count--;
        memmove(s->scrolls,s->scrolls+1,s->scroll_count*sizeof(*s->scrolls));
        uint8_t wire[DESK_SCROLL_BYTES];
        desk_put32(wire,(uint32_t)c.dest.x0); desk_put32(wire+4,(uint32_t)c.dest.y0);
        desk_put32(wire+8,(uint32_t)width); desk_put32(wire+12,(uint32_t)(c.dest.y1-c.dest.y0));
        desk_put32(wire+16,(uint32_t)c.dx); desk_put32(wire+20,(uint32_t)c.dy);
        if(!du3_request(&s->connection,DESK_SCROLL,s->window,s->generation,wire,sizeof(wire),-1)) {
            /* The map moved without its message: the moved rows are damage.
             * fx-nsresponsive round 2: the scrolls after it are not replayed
             * on the map at all now; their rectangles are damage too. */
            s->retry_damage=c.dest;s->retry_present=true;s->stats.refused++;
            scroll_unsent(s);s->scroll_overflow=false;return -1;
        }
        s->stats.scrolls++;s->stats.messages++;s->stats.scroll_px+=(uint64_t)width*(uint64_t)(c.dest.y1-c.dest.y0);
    }
    s->scroll_count=0;s->scroll_overflow=false;
    return 0;
}
static void present_resume(struct ciuki_browser_surface *s,const struct present_done *done)
{
    if(!s->damage_region)return;
    for(unsigned i=0;i<done->count;i++) {
        pixman_region32_t box;
        pixman_region32_init_rect(&box,done->box[i].x0,done->box[i].y0,
            (unsigned)(done->box[i].x1-done->box[i].x0),(unsigned)(done->box[i].y1-done->box[i].y0));
        pixman_region32_subtract(s->damage_region,s->damage_region,&box);
        pixman_region32_fini(&box);
    }
}
int ciuki_browser_present(struct ciuki_browser_surface *s)
{
    /* round 4: nothing changed on the screen: the handled input is shown */
    if(s->ready && !s->dirty && !s->swap_request)lag_presented(s);
    if(!s->ready || !s->dirty || s->swap_request)return 0;
    s->stats.presents++;
    if(s->retry_present && send_damage(s,s->retry_damage))return -1;
    if(present_scrolls(s) && send_damage(s,s->retry_damage))return -1;   /* fx-deskaccel round 3 */
    struct present_done done={.count=0};int done_y;
    if(s->damage_region) {
        int count;const pixman_box32_t *boxes=pixman_region32_rectangles(s->damage_region,&count);
        const pixman_box32_t *e=pixman_region32_extents(s->damage_region);
        /* Many scattered updates: one pass over their extents; unchanged
         * rows cost a memcmp and bands still split distant changes. */
        if(count>CIUKI_PRESENT_RECTS) { boxes=e;count=1; }
        for(int i=0;i<count;i++) {
            nsfb_bbox_t b={boxes[i].x1,boxes[i].y1,boxes[i].x2,boxes[i].y2};
            if(present_area(s,b,&done_y)) {
                done_add(&done,(nsfb_bbox_t){b.x0,b.y0,b.x1,done_y});
                present_resume(s,&done);return -1;
            }
            done_add(&done,b);
        }
    } else if(present_area(s,s->damage,&done_y))return -1; /* bounded ENOMEM recovery */
    damage_release(s);s->dirty=false;lag_presented(s);return 0;
}
/* fx-nsperf: libnsfb calls update for every redrawn widget box and for the
 * pan copy, several times per frame. The damage is collected here and
 * presented once per UI turn (nsfb_surface.c input), as a Windows 98
 * application accumulates its update region until WM_PAINT. */
int ciuki_browser_update(struct ciuki_browser_surface *s,nsfb_bbox_t b)
{
    /* fx-nsresponsive round 2: libnsfb's copy updates its destination; the
     * Ciuki copy (nsfb_surface.c) reports the move with ciuki_browser_scroll. */
    if(s->in_copy)return 0;
    ciuki_browser_damage(s,b);return 0;
}
static void resize_request(struct ciuki_browser_surface *s)
{
    if(s->swap_request || !s->configure || !s->ready)return;
    if(allocate(s,&s->pending,s->want_width,s->want_height))return;
    uint8_t b[12]; desk_put32(b,s->want_width); desk_put32(b+4,s->want_height); desk_put32(b+8,s->configure);
    s->swap_request=du3_request(&s->connection,DESK_V3_RESIZE,s->window,s->generation,b,12,s->pending.fd);
    if(!s->swap_request)drop(s,&s->pending);
    else s->configure=0;
}
static bool pointer_motion(const struct desk_packet *p)
{ return p->opcode==DESK_MOTION && p->event.type==CIUKI_INPUT_MOTION; }
static bool input_packet(const struct desk_packet *p)
{ return p->opcode==DESK_KEY || p->opcode==DESK_BUTTON || p->opcode==DESK_MOTION; }
static struct desk_packet *held_at(struct ciuki_browser_surface *s,unsigned i)
{ return &s->held[(s->held_head+i)%CIUKI_BROWSER_HELD]; }
bool ciuki_browser_held_room(const struct ciuki_browser_surface *s)
{
    if(s->held_count<CIUKI_BROWSER_HELD)return true;
    for(unsigned i=0;i<s->held_count;i++)
        if(input_packet(&s->held[(s->held_head+i)%CIUKI_BROWSER_HELD]))return true;
    return false;
}
/* fx-11: the top-level document may lay out for 10 s (lead decision
 * 2026-10-23). The pump must keep reading for that long, or the desktop's
 * queue for this client fills and a client that reads nothing for 5 s with
 * a full queue is dropped (apps/desktop/client.c, f2-91). So a full ring
 * loses input, never the browser or a control packet: input is dropped and
 * counted (keys and buttons are released after the layout, like a focus
 * loss); a PING, CONFIGURE, CLOSE or RESULT replaces the newest held input. */
bool ciuki_browser_hold(struct ciuki_browser_surface *s,const struct desk_packet *p)
{
    if(s->held_count && pointer_motion(p)) {
        struct desk_packet *last=held_at(s,s->held_count-1);
        if(pointer_motion(last)) { *last=*p; return true; }
    }
    if(s->held_count==CIUKI_BROWSER_HELD) {
        if(input_packet(p)) { s->overflows++; s->held_resync=true; return true; }
        unsigned i=s->held_count;
        while(i && !input_packet(held_at(s,i-1)))i--;
        if(!i)return false;
        for(unsigned j=i;j<s->held_count;j++)*held_at(s,j-1)=*held_at(s,j);
        s->held_count--; s->overflows++; s->held_resync=true;
    }
    *held_at(s,s->held_count++)=*p;
    return true;
}
bool ciuki_browser_unhold(struct ciuki_browser_surface *s,struct desk_packet *out)
{
    if(!s->held_count)return false;
    *out=s->held[s->held_head]; s->held_head=(s->held_head+1)%CIUKI_BROWSER_HELD; s->held_count--;
    return true;
}
/* Browser area round 3: the yield turn looks at the oldest held packet
 * before taking it, and answers a held PING out of order. */
const struct desk_packet *ciuki_browser_held_peek(const struct ciuki_browser_surface *s)
{ return s->held_count?&s->held[s->held_head]:NULL; }
const struct desk_packet *ciuki_browser_held_at(const struct ciuki_browser_surface *s,unsigned i)
{ return i<s->held_count?&s->held[(s->held_head+i)%CIUKI_BROWSER_HELD]:NULL; }
bool ciuki_browser_held_take(struct ciuki_browser_surface *s,unsigned opcode,struct desk_packet *out)
{
    for(unsigned i=0;i<s->held_count;i++) {
        if(held_at(s,i)->opcode!=opcode)continue;
        *out=*held_at(s,i);
        for(unsigned j=i+1;j<s->held_count;j++)*held_at(s,j-1)=*held_at(s,j);
        s->held_count--;
        return true;
    }
    return false;
}
static void push_at(struct ciuki_browser_surface *s,nsfb_event_t e,uint64_t ns)
{
    /* f6-20: pointer motion replaces a trailing queued motion, so a UI turn
     * that drains the whole channel never fills the queue with positions
     * (round 4: the older input time stays, the lag is the oldest input's). */
    if(e.type==NSFB_EVENT_MOVE_ABSOLUTE && s->count) {
        unsigned at=(s->head+s->count-1)%CIUKI_BROWSER_EVENTS;
        nsfb_event_t *last=&s->events[at];
        if(last->type==NSFB_EVENT_MOVE_ABSOLUTE) { *last=e; if(!s->event_ns[at])s->event_ns[at]=ns; return; }
    }
    if(s->count==CIUKI_BROWSER_EVENTS) {
        /* f6-20: a UI thread that fell behind (a long local layout on the
         * T23) loses queued input, never the browser: drop the queue and
         * resynchronise like a focus loss (key-ups, then CANCEL). The held
         * keys plus CANCEL (at most 0x202 events) always fit again. Round 4:
         * the scroll markers in it are gone too. */
        s->overflows++; s->head=s->count=0;
        if(ciuki_frontend_marker_reset)ciuki_frontend_marker_reset();
        ciuki_browser_release(s); return;
    }
    unsigned at=(s->head+s->count++)%CIUKI_BROWSER_EVENTS;
    s->events[at]=e;s->event_ns[at]=ns;
}
static void push(struct ciuki_browser_surface *s,nsfb_event_t e) { push_at(s,e,0); }
bool ciuki_browser_event(struct ciuki_browser_surface *s,nsfb_event_t *out)
{
    if(!s->count)return false;
    uint64_t ns=s->event_ns[s->head];
    *out=s->events[s->head]; s->head=(s->head+1)%CIUKI_BROWSER_EVENTS; s->count--;
    /* Browser area round 4: the frontend takes it now; its present ends the lag */
    enum nsfb_key_code_e k=out->value.keycode;
    bool wheel=(out->type==NSFB_EVENT_KEY_DOWN || out->type==NSFB_EVENT_KEY_UP) &&
        (k==NSFB_KEY_MOUSE_4 || k==NSFB_KEY_MOUSE_5 || k==NSFB_KEY_MOUSE_6 || k==NSFB_KEY_MOUSE_7);
    ciuki_browser_input_handled(s,ns,wheel);
    return true;
}
bool ciuki_browser_post_marker(struct ciuki_browser_surface *s,int dx,int dy)
{
    if(!s->count)return false;
    nsfb_event_t e={.type=NSFB_EVENT_CIUKI_SCROLLED};
    e.value.vector.x=dx;e.value.vector.y=dy;
    unsigned overflows=s->overflows;
    push(s,e);
    return s->overflows==overflows;
}
bool ciuki_browser_queued_clicks(const struct ciuki_browser_surface *s)
{
    for(unsigned i=0;i<s->count;i++) {
        const nsfb_event_t *e=&s->events[(s->head+i)%CIUKI_BROWSER_EVENTS];
        if((e->type==NSFB_EVENT_KEY_DOWN || e->type==NSFB_EVENT_KEY_UP) &&
           e->value.keycode>=NSFB_KEY_MOUSE_1 && e->value.keycode<=NSFB_KEY_MOUSE_3)return true;
    }
    return false;
}
struct ciuki_browser_lag_stats ciuki_browser_lag;
void ciuki_browser_input_handled(struct ciuki_browser_surface *s,uint64_t event_ns,bool scroll)
{
    if(!event_ns)return;
    if(!s->lag_since || event_ns<s->lag_since)s->lag_since=event_ns;
    if(scroll)s->lag_scroll=true;
}
static void lag_presented(struct ciuki_browser_surface *s)
{
    if(!s->lag_since)return;
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return;
    uint64_t now=(uint64_t)t.tv_sec*1000000000u+(uint64_t)t.tv_nsec;
    uint64_t lag=now>s->lag_since?now-s->lag_since:0;
    struct ciuki_browser_lag_stats *l=&ciuki_browser_lag;
    l->samples++;
    if(lag>l->max_ns)l->max_ns=lag;
    if(lag>CIUKI_BROWSER_FRAME_NS)l->over_frame++;
    if(s->lag_scroll) {
        l->scroll_samples++;
        if(lag>l->scroll_max_ns)l->scroll_max_ns=lag;
        if(lag>CIUKI_BROWSER_FRAME_NS)l->scroll_over_frame++;
    }
    s->lag_since=0;s->lag_scroll=false;
}
static unsigned key(unsigned code)
{
    switch(code) {
    case 0x1:return NSFB_KEY_ESCAPE; case 0xe:return NSFB_KEY_BACKSPACE;
    case 0xf:return NSFB_KEY_TAB; case 0x1c:return NSFB_KEY_RETURN;
    case 0x2a:return NSFB_KEY_LSHIFT; case 0x36:return NSFB_KEY_RSHIFT;
    case 0x1d:return NSFB_KEY_LCTRL; case 0x11d:return NSFB_KEY_RCTRL;
    case 0x38:return NSFB_KEY_LALT; case 0x138:return NSFB_KEY_RALT;
    case 0x147:return NSFB_KEY_HOME; case 0x148:return NSFB_KEY_UP;
    case 0x149:return NSFB_KEY_PAGEUP; case 0x14b:return NSFB_KEY_LEFT;
    case 0x14d:return NSFB_KEY_RIGHT; case 0x14f:return NSFB_KEY_END;
    case 0x150:return NSFB_KEY_DOWN; case 0x151:return NSFB_KEY_PAGEDOWN;
    case 0x152:return NSFB_KEY_INSERT; case 0x153:return NSFB_KEY_DELETE;
    default:return 0;
    }
}
void ciuki_browser_input(struct ciuki_browser_surface *s,const struct ciuki_input_event *in)
{
    nsfb_event_t e={0};
    switch(in->type) {
    case CIUKI_INPUT_RESYNC: ciuki_browser_release(s);return;
    case CIUKI_INPUT_TEXT:
        /* Hardware TEXT follows every make, including command chords.
         * Ctrl commands are already delivered as keys to fbtk. AltGr and
         * committed Unicode (no key edge) still own printable input. */
        if(!ciuki_input_committed(in->source,in->sequence,in->generation) && !s->keys[0x138] &&
           (s->keys[0x1d] || s->keys[0x11d] || s->keys[0x38]))return;
        if(in->code<32 || in->code>0x10ffff || (in->code>=0xd800 && in->code<=0xdfff))return;
        e.type=NSFB_EVENT_TEXT; e.value.keycode=in->code; push_at(s,e,in->monotonic_ns);return;
    case CIUKI_INPUT_KEY: {
        if(in->code<0 || in->code>0x200)return;
        unsigned code=key(in->code);
        /* Only genuine Ctrl commands need printable key codes; AltGr
         * supplies its layout character exclusively through TEXT. */
        if(!code && !s->keys[0x138] && !s->keys[0x38] &&
           (s->keys[0x1d] || s->keys[0x11d])) code=du_keymap(DU_LAYOUT_US,in->code,0);
        if(!in->value)code=s->keys[in->code];
        s->keys[in->code]=in->value?code:0;
        if(!code)return;
        e.type=in->value?NSFB_EVENT_KEY_DOWN:NSFB_EVENT_KEY_UP; e.value.keycode=code; push_at(s,e,in->monotonic_ns);return;
    }
    case CIUKI_INPUT_MOTION:
        s->mouse_x=in->value; s->mouse_y=in->value2;
        if(!s->buttons && (s->mouse_y<CIUKI_BROWSER_TOP || s->mouse_y>=(int)s->current.info.height-CIUKI_BROWSER_STATUS))return;
        e.type=NSFB_EVENT_MOVE_ABSOLUTE; e.value.vector.x=s->mouse_x;
        e.value.vector.y=s->mouse_y-CIUKI_BROWSER_TOP; push_at(s,e,in->monotonic_ns);return;
    case CIUKI_INPUT_BUTTON:
        if(in->code<1 || in->code>3)return;
        if(!in->value && !(s->buttons&(1u<<in->code)))return;
        if(in->value && (s->mouse_y<CIUKI_BROWSER_TOP || s->mouse_y>=(int)s->current.info.height-CIUKI_BROWSER_STATUS))return;
        if(in->value)s->buttons|=1u<<in->code; else s->buttons&=~(1u<<in->code);
        e.type=in->value?NSFB_EVENT_KEY_DOWN:NSFB_EVENT_KEY_UP;
        e.value.keycode=in->code==1?NSFB_KEY_MOUSE_1:in->code==2?NSFB_KEY_MOUSE_3:NSFB_KEY_MOUSE_2;
        push_at(s,e,in->monotonic_ns);return;
    case CIUKI_INPUT_WHEEL:
        if(s->mouse_y<CIUKI_BROWSER_TOP || s->mouse_y>=(int)s->current.info.height-CIUKI_BROWSER_STATUS)return;
        e.type=NSFB_EVENT_KEY_DOWN; e.value.keycode=in->value>0?NSFB_KEY_MOUSE_4:NSFB_KEY_MOUSE_5;
        /* Preserve detents, with a bounded queue even for hostile values. */
        int64_t detents=in->value;
        if(detents<0)detents=-detents;
        if(detents>(CIUKI_BROWSER_EVENTS-s->count)/2)detents=(CIUKI_BROWSER_EVENTS-s->count)/2;
        while(detents--) { e.type=NSFB_EVENT_KEY_DOWN;push_at(s,e,in->monotonic_ns);e.type=NSFB_EVENT_KEY_UP;push(s,e); } return;
    case CIUKI_INPUT_HWHEEL: {
        /* fx-usbhid: a USB mouse's horizontal wheel; buttons 6/7 (patch 0034). */
        if(s->mouse_y<CIUKI_BROWSER_TOP || s->mouse_y>=(int)s->current.info.height-CIUKI_BROWSER_STATUS)return;
        e.value.keycode=in->value>0?NSFB_KEY_MOUSE_7:NSFB_KEY_MOUSE_6;
        int64_t steps=in->value<0 ? -(int64_t)in->value : in->value;
        if(steps>(CIUKI_BROWSER_EVENTS-s->count)/2)steps=(CIUKI_BROWSER_EVENTS-s->count)/2;
        while(steps--) { e.type=NSFB_EVENT_KEY_DOWN;push_at(s,e,in->monotonic_ns);e.type=NSFB_EVENT_KEY_UP;push(s,e); } return;
    }
    default:return;
    }
}
void ciuki_browser_release(struct ciuki_browser_surface *s)
{
    for(unsigned k=0;k<0x201;k++)if(s->keys[k]) {
        push(s,(nsfb_event_t){.type=NSFB_EVENT_KEY_UP,.value.keycode=s->keys[k]}); s->keys[k]=0;
    }
    /* Mouse-up means click to fbtk. Loss of focus/capture cancels instead. */
    push(s,(nsfb_event_t){.type=NSFB_EVENT_CONTROL,.value.controlcode=NSFB_CONTROL_CANCEL});
    s->buttons=0;
}
int ciuki_browser_packet(struct ciuki_browser_surface *s,const struct desk_packet *p)
{
    if(p->window_id!=s->window || p->generation!=s->generation)return 0;
    if(p->opcode==DESK_V3_RESULT) {
        if(ciuki_chrome_launch_result)ciuki_chrome_launch_result(p);
        if(p->request==s->create_request && p->index==DESK_CREATE_WINDOW) {
            s->create_request=0; if(p->result) { ciuki_browser_mark_closed(s,"window-refused",p->result); return -1; }
            s->ready=true;
            ciuki_browser_damage(s,(nsfb_bbox_t){0,0,s->current.info.width,s->current.info.height});
        } else if(p->request==s->swap_request && p->index==DESK_V3_RESIZE) {
            s->swap_request=0;
            if(!p->result) {
                drop(s,&s->current); s->current=s->pending; memset(&s->pending,0,sizeof(s->pending));s->pending.fd=-1;
                damage_release(s);s->resized=true; s->dirty=false; s->retry_present=false;
            } else drop(s,&s->pending);
        }
    } else if(p->opcode==DESK_CONFIGURE) {
        if(!s->last_configure || (int32_t)(p->serial-s->last_configure)>0) {
            s->last_configure=s->configure=p->serial; s->want_width=p->width; s->want_height=p->height;
        }
    } else if(p->opcode==DESK_NOTIFY_EVENT) { if(ciuki_chrome_notify_event)ciuki_chrome_notify_event(p); }   /* fx-notify */
    else if(p->opcode==DESK_PING) s->ping=p->serial;
    else if(p->opcode==DESK_CLOSE_REQUEST)ciuki_browser_mark_closed(s,"desktop-close-request",0);
    else if(p->opcode==DESK_CLOSED)ciuki_browser_mark_closed(s,"desktop-closed",0);
    else if(p->opcode==DESK_V3_ACTIVATE && !p->focused)ciuki_browser_release(s);
    else if(p->opcode==DESK_V3_POINTER_STATE && !(p->flags&DESK_V3_CAPTURE)) {
        /* Losing pointer capture is not a keyboard stream cut. */
        push(s,(nsfb_event_t){.type=NSFB_EVENT_CONTROL,.value.controlcode=NSFB_CONTROL_CANCEL});
        s->buttons=0;
    }
    resize_request(s);return 0;
}
