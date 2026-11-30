#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* SPDX-License-Identifier: MIT */
#include "clipboard.h"
#include "../libdeskui/clipstore.h"
#include <ciuki/surface.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
static pthread_once_t lock_once=PTHREAD_ONCE_INIT;
static pthread_mutex_t lock;
static int lock_error;
static void init_lock(void)
{
    pthread_mutexattr_t attr;
    lock_error=pthread_mutexattr_init(&attr); if (lock_error) return;
    lock_error=pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE);
    if (!lock_error) lock_error=pthread_mutex_init(&lock,&attr);
    pthread_mutexattr_destroy(&attr);
}
static int enter(void)
{ int e=pthread_once(&lock_once,init_lock); return e ? e : lock_error ? lock_error : pthread_mutex_lock(&lock); }
struct clip_pending {
    struct desk_clip_wire reply, get;
    void *data, *display_data;
    struct desk_clip_wire display;
    unsigned display_owner;
    uint32_t display_token, display_serial;
    uint64_t deadline;
    int ready, watch;
    int waiting, wait_sent;   /* fx-explorerperf round 4: the GET waits for an asynchronous render (no deadline); WAIT sent */
    unsigned events, render, get_render;
    uint32_t destroy_token;
};
struct desk_clipboard {
    struct clip_store store;
    struct clip_pending clients[DESK_CLIENTS];
    uint32_t display_serial;
    int capture_pending;
    uint64_t capture_deadline;
    uint32_t capture_token;
    struct clip_pending local;
    int local_status;
    unsigned local_owner;
    uint32_t local_token, local_sequence;
};
static struct desk_clipboard *state(struct desktop *d)
{
    if (!d->clipboard) { d->clipboard=calloc(1,sizeof(*d->clipboard)); if (d->clipboard) clip_init(&d->clipboard->store); }
    return d->clipboard;
}
static void notify(struct desk_clipboard *s)
{
    if (!s->store.dirty) return;
    for (int i=0;i<DESK_CLIENTS;i++) if (s->clients[i].watch) s->clients[i].events|=1u<<DESK_CLIP_CHANGED;
    s->store.dirty=0;
}
static int request(struct desktop *d, uint32_t id, struct desk_clip_wire *w, const void *data, struct desk_clip_wire *r, void **out)
{
    struct desk_clipboard *s=state(d); if (!s) return -ENOMEM;
    unsigned old=s->store.owner; uint32_t token=s->store.token;
    int e=clip_request(&s->store,id,w,data,r,out);
    if (!e && w->op==DESK_CLIP_EMPTY && old && old<=DESK_CLIENTS) {
        struct clip_pending *p=&s->clients[old-1]; p->events|=1u<<DESK_CLIP_DESTROY; p->destroy_token=token;
    }
    if ((w->op==DESK_CLIP_CLOSE && !s->store.opener) || (!e && (w->flags&DESK_CLIP_RENDERED)) || w->op==DESK_CLIP_RELEASE) notify(s);
    return e;
}
int desk_clip_local(void *ctx, struct desk_clip_wire *w, const void *data, struct desk_clip_wire *r, void **out)
{
    int e=enter(); if (e) return -e;
    struct desktop *d=ctx;
    if (w->op==DESK_CLIP_PUT && (w->format==1 || w->format==7 || w->format==13)) {
        struct desk_clipboard *s=state(d);
        if (s) s->store.locale=d->sh.cfg.keyboard==CFG_KEYS_IT ? 0x410 : 0x409;
    }
    struct desk_clipboard *s=state(d);
    if(s && w->op==DESK_CLIP_CLOSE && s->local.deadline) {
        *r=(struct desk_clip_wire){.serial=w->serial,.op=w->op,.kind=DESK_CLIP_REPLY,.sequence=s->store.sequence};
        *out=NULL;e=0; /* hold the opener until the asynchronous read ends */
    } else e=request(d,DESK_CLIENTS+1,w,data,r,out);
    if(s && e==-EAGAIN && w->op==DESK_CLIP_GET && s->store.owner && s->store.owner<=DESK_CLIENTS) {
        s->local.get=*w;s->local.deadline=d->now_ns+DESK_CLIP_RENDER_NS;
        s->local_owner=s->store.owner;s->local_token=s->store.token;s->local_status=1;
        s->clients[s->local_owner-1].render=s->local.get_render=r->format;
    }
    pthread_mutex_unlock(&lock); return e;
}
static void local_finish(struct desktop *d,int status)
{
    struct desk_clipboard *s=d->clipboard;
    if(s->local.deadline) {
        struct desk_clip_wire w={.op=DESK_CLIP_CLOSE},r;void *out=NULL;
        request(d,DESK_CLIENTS+1,&w,NULL,&r,&out);free(out);
    }
    s->local.deadline=0;s->local_status=status;s->local_sequence=s->store.sequence;
}
int desk_clip_local_status(struct desktop *d)
{
    int e=enter();if(e)return -e;
    struct desk_clipboard *s=d->clipboard;
    int status=s ? s->local_status : 0;
    if(s && status==2 && (s->store.owner!=s->local_owner || s->store.token!=s->local_token || s->store.sequence!=s->local_sequence))status=-ESTALE;
    pthread_mutex_unlock(&lock);return status;
}
void desk_clip_local_cancel(struct desktop *d)
{
    if(!enter()) {if(d->clipboard)local_finish(d,0);pthread_mutex_unlock(&lock);}
}
static void clip_receive_locked(struct desktop *d, int i, const struct ciuki_message *m, const struct desk_packet *p)
{
    struct desk_clipboard *s=state(d);
    if (!s) { for (unsigned k=0;k<m->fd_count;k++) d->ops.close(m->fds[k]); desk_drop_client(d,i); return; }
    s->store.locale=d->sh.cfg.keyboard==CFG_KEYS_IT ? 0x410 : 0x409;
    struct clip_pending *pending=&s->clients[i];
    int render_call=pending->deadline && pending->get.op==DESK_CLIP_GET && s->store.owner==(unsigned)i+1 &&
        ((p->clip.op==DESK_CLIP_PUT && (p->clip.flags&DESK_CLIP_RENDERED)) || p->clip.op==DESK_CLIP_REGISTER ||
         p->clip.op==DESK_CLIP_NAME || p->clip.op==DESK_CLIP_QUERY);
    if ((pending->ready || pending->deadline) && !render_call) { for (unsigned k=0;k<m->fd_count;k++) d->ops.close(m->fds[k]); desk_drop_client(d,i); return; }
    void *data=NULL; int error=0;
    if (m->fd_count) {
        struct ciuki_surface_info info={0};
        if (d->ops.info(m->fds[0],&info) || !desk_surface_valid(&info) || p->clip.bytes>info.allocation_bytes) error=-EINVAL;
        else {
            void *map=d->ops.map(m->fds[0],PROT_READ);
            if (!map || map==MAP_FAILED) error=-ENOMEM;
            else { data=malloc(p->clip.bytes); if (!data) error=-ENOMEM; else memcpy(data,map,p->clip.bytes); d->ops.unmap(map,info.allocation_bytes); }
        }
        d->ops.close(m->fds[0]);
    }
    struct desk_clip_wire w=p->clip;
    if (render_call) {
        struct desk_clip_wire r={.serial=w.serial,.op=w.op,.kind=DESK_CLIP_REPLY,.result=error}; void *out=NULL;
        if (!error) (void)request(d,i+1,&w,data,&r,&out);
        struct ciuki_message reply;
        if (!desk_clip_message(&reply,d->clients[i].version,0,&r,-1)) desk_queue(d,i,&reply);
        free(out); free(data); return;
    }
    if (!error && w.op==DESK_CLIP_DISPLAY) {
        int available=0;
        for (unsigned k=0;k<s->store.count;k++) if (s->store.items[k].format==0x80) available=1;
        unsigned owner=s->store.owner;
        if (!available || !owner || owner>DESK_CLIENTS || owner==(unsigned)i+1 || (w.token && w.token!=s->store.token)) error=-ENOENT;
        else if (s->clients[owner-1].display.serial) error=-EBUSY;
        else {
            struct clip_pending *to=&s->clients[owner-1];
            if (!++s->display_serial) ++s->display_serial;
            pending->display_serial=s->display_serial;
            to->display=(struct desk_clip_wire){.kind=DESK_CLIP_DISPLAY_EVENT,.op=w.op,.serial=s->display_serial,
                .token=(unsigned)i+1,.format=w.format,.bytes=w.bytes,.sequence=s->store.sequence};
            to->display_data=data;
            pending->get=w; pending->deadline=d->now_ns+DESK_CLIP_RENDER_NS;
            pending->display_owner=owner; pending->display_token=s->store.token;
            return;
        }
    }
    if (!error && w.op==DESK_CLIP_DISPLAY_REPLY) {
        if (w.token>DESK_CLIENTS) error=-EINVAL;
        else {
            struct clip_pending *to=&s->clients[w.token-1];
            if (!to->deadline || to->get.op!=DESK_CLIP_DISPLAY || to->display_serial!=w.flags ||
                to->display_owner!=(unsigned)i+1 || s->store.owner!=(unsigned)i+1 ||
                to->display_token!=s->store.token || to->get.format!=w.format) error=-ESRCH;
            else {
                to->reply=(struct desk_clip_wire){.kind=DESK_CLIP_REPLY,.op=DESK_CLIP_DISPLAY,
                    .serial=to->get.serial,.format=w.format,.bytes=w.bytes,.sequence=s->store.sequence};
                to->data=data; data=NULL; to->deadline=0; to->ready=1;
            }
        }
        pending->reply=(struct desk_clip_wire){.kind=DESK_CLIP_REPLY,.op=w.op,.serial=w.serial,.result=error};
        pending->ready=1; free(data); return;
    }
    if (!error) error=request(d,i+1,&w,data,&pending->reply,&pending->data);
    else pending->reply=(struct desk_clip_wire){.serial=w.serial,.kind=DESK_CLIP_REPLY,.op=w.op,.result=error,.sequence=s->store.sequence};
    free(data);
    if (error==-EAGAIN && w.op==DESK_CLIP_GET && s->store.owner && s->store.owner<=DESK_CLIENTS) {
        pending->get=w; pending->deadline=d->now_ns+DESK_CLIP_RENDER_NS;
        struct clip_pending *owner=&s->clients[s->store.owner-1]; owner->render=pending->get_render=pending->reply.format;
    } else pending->ready=1;
    if (!error && w.op==DESK_CLIP_WATCH) { pending->watch=w.flags; pending->reply.bytes=!!w.flags; }
}
static int send_event(struct desktop *d, int i, struct desk_clip_wire *w, const void *data)
{
    struct desk_client *c=&d->clients[i];
    if (c->tx_count || c->v3_over_count) return 0;
    struct ciuki_message m; int fd=-1;
    if (w->bytes && (w->op==DESK_CLIP_GET || w->op==DESK_CLIP_DISPLAY || w->kind==DESK_CLIP_DISPLAY_EVENT) && !w->result) {
        uint32_t width,height; desk_clip_dims(w->bytes,&width,&height);
        fd=ciuki_surface_create(width,height,CIUKI_SURFACE_XRGB8888);
        if (fd<0) return 0;
        struct ciuki_surface_info info;
        if (d->ops.info(fd,&info)) { d->ops.close(fd); return 0; }
        void *map=d->ops.map(fd,PROT_READ|PROT_WRITE);
        if (!map || map==MAP_FAILED) { d->ops.close(fd); return 0; }
        memcpy(map,data,w->bytes); d->ops.unmap(map,info.allocation_bytes);
    }
    if (desk_clip_message(&m,c->version,0,w,fd)) { if (fd>=0) d->ops.close(fd); return 0; }
    if (c->version==DESK_SHELL_VERSION) m.data[2]=c->minor;
    int result=d->ops.send(c->channel,&m,DONTWAIT|CIUKI_CHANNEL_NOTIFY);  /* an answer, none awaited */
    if (fd>=0) d->ops.close(fd);
    if (result<0 && errno!=EAGAIN && errno!=EINTR) desk_drop_client(d,i);
    return result>=0;
}
static int clip_capture_locked(struct desktop *, int);
static void clip_tick_locked(struct desktop *d)
{
    struct desk_clipboard *s=d->clipboard; if (!s) return;
    if(s->local.deadline) {
        if(s->store.owner!=s->local_owner || s->store.token!=s->local_token || d->now_ns>=s->local.deadline)
            local_finish(d,-ETIMEDOUT);
        else {
            struct desk_clip_wire r;void *data=NULL;
            int e=request(d,DESK_CLIENTS+1,&s->local.get,NULL,&r,&data);free(data);
            if(e==-EAGAIN && (r.flags&DESK_CLIP_RENDERING)) s->local.deadline=UINT64_MAX;   /* fx-explorerperf round 4: the owner renders: wait for it */
            if(e==-EAGAIN) {
                if(r.format!=s->local.get_render) {
                    s->local.get_render=r.format;s->clients[s->local_owner-1].render=r.format;
                }
            } else local_finish(d,e ? e : 2);
        }
    }
    if (s->capture_pending) {
        if (d->v3_lease_state!=1 || d->v3_lease_tuple.token!=s->capture_token || d->now_ns>=s->capture_deadline)
            s->capture_pending=0;
        else {
            int e=clip_capture_locked(d,0);
            if (e!=-EAGAIN) s->capture_pending=0;
        }
    }
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct clip_pending *p=&s->clients[i];
        if (d->clients[i].channel<0 || d->clients[i].v3_peer) continue;
        if (p->deadline && p->get.op==DESK_CLIP_DISPLAY) {
            if (d->now_ns>=p->deadline || s->store.owner!=p->display_owner || s->store.token!=p->display_token) {
                p->reply=(struct desk_clip_wire){.kind=DESK_CLIP_REPLY,.op=DESK_CLIP_DISPLAY,.serial=p->get.serial,.result=-ETIMEDOUT};
                p->deadline=0; p->ready=1;
            }
        }
        if (p->deadline && p->get.op!=DESK_CLIP_DISPLAY) {
            int e=clip_request(&s->store,i+1,&p->get,NULL,&p->reply,&p->data);
            if (e==-EAGAIN && p->reply.format!=p->get_render && s->store.owner && s->store.owner<=DESK_CLIENTS) {
                p->get_render=p->reply.format; s->clients[s->store.owner-1].render=p->reply.format;
            }
            /* fx-explorerperf round 4: the owner answered RENDERING (a shell data object extracting files): the GET waits
             * for its data with no limit of ours, as GetClipboardData and IDataObject::GetData wait for the owner; a
             * decline or the owner's end (clip_disconnect drops its promises) answers it. The requester is told once
             * (WAIT), so it lifts its own reply limit. */
            if (e==-EAGAIN && (p->reply.flags&DESK_CLIP_RENDERING) && !p->waiting) { p->waiting=1; p->wait_sent=0; }
            if (e!=-EAGAIN || (d->now_ns>=p->deadline && !p->waiting)) {
                if (e==-EAGAIN) p->reply.result=-ETIMEDOUT;
                p->deadline=0; p->ready=1; p->waiting=0;
            }
        }
        if (p->waiting && !p->wait_sent && p->deadline) {
            struct desk_clip_wire event={.kind=DESK_CLIP_WAIT,.op=DESK_CLIP_GET,.serial=p->get.serial,.format=p->get.format,
                                         .token=s->store.token,.sequence=s->store.sequence};
            if (send_event(d,i,&event,NULL)) p->wait_sent=1;
        }
        if (p->events&(1u<<DESK_CLIP_DESTROY)) {
            struct desk_clip_wire event={.kind=DESK_CLIP_DESTROY,.token=p->destroy_token,.sequence=s->store.sequence};
            if (send_event(d,i,&event,NULL)) p->events&=~(1u<<DESK_CLIP_DESTROY);
            else continue;
        }
        if (p->ready && send_event(d,i,&p->reply,p->data)) { free(p->data); p->data=NULL; p->ready=0; }
        if (p->display.serial && send_event(d,i,&p->display,p->display_data)) {
            free(p->display_data); p->display_data=NULL; p->display=(struct desk_clip_wire){0};
        }
        if (p->render) {
            struct desk_clip_wire event={.kind=DESK_CLIP_RENDER,.format=p->render,.token=s->store.token,.sequence=s->store.sequence};
            if (send_event(d,i,&event,NULL)) p->render=0;
        }
        for (unsigned kind=DESK_CLIP_CHANGED;kind<=DESK_CLIP_CHANGED;kind++) if (p->events&(1u<<kind)) {
            struct desk_clip_wire event={.kind=kind,.token=s->store.token,.sequence=s->store.sequence};
            if (send_event(d,i,&event,NULL)) p->events&=~(1u<<kind);
        }
    }
}
static void clip_drop_locked(struct desktop *d, int i)
{
    if (!d->clipboard || d->clients[i].v3_peer) return;
    free(d->clipboard->clients[i].data); free(d->clipboard->clients[i].display_data); memset(&d->clipboard->clients[i],0,sizeof(d->clipboard->clients[i]));
    clip_disconnect(&d->clipboard->store,i+1); notify(d->clipboard);
}
static void clip_destroy_locked(struct desktop *d)
{
    if (!d->clipboard) return;
    for (int i=0;i<DESK_CLIENTS;i++) { free(d->clipboard->clients[i].data); free(d->clipboard->clients[i].display_data); }
    clip_destroy(&d->clipboard->store); free(d->clipboard); d->clipboard=NULL;
}
extern int desk_w32_capture(struct desktop *, uint32_t **, unsigned *, unsigned *) __attribute__((weak));
static int clip_capture_locked(struct desktop *d, int active)
{
    void *data=NULL; uint32_t n; int e;
    if (d->v3_lease_state) {
        uint32_t *pixels=NULL; unsigned width,height;
        if (!desk_w32_capture) return -ENOSYS;
        e=desk_w32_capture(d,&pixels,&width,&height); if (e) return e;
        e=clip_dib_encode(pixels,width,width,height,&data,&n); free(pixels);
    } else {
        struct desk_box box={0,0,d->width,d->height};
        if (active) { if (d->focus<0) return -ENOENT; box=desk_outer(&d->clients[d->focus]); }
        if (box.x<0) { box.w+=box.x; box.x=0; } if (box.y<0) { box.h+=box.y; box.y=0; }
        if (box.x+box.w>(int)d->width) box.w=d->width-box.x;
        if (box.y+box.h>(int)d->height) box.h=d->height-box.y;
        if (box.w<=0 || box.h<=0 || !d->pixels) return -EINVAL;
        e=clip_dib_encode(d->pixels+(size_t)box.y*d->width+box.x,d->width,box.w,box.h,&data,&n);
    }
    if (e) return e;
    struct desk_clip_wire w={.serial=1,.op=DESK_CLIP_OPEN},r; void *out=NULL;
    e=desk_clip_local(d,&w,NULL,&r,&out);
    if (!e) {
        w.op=DESK_CLIP_EMPTY; e=desk_clip_local(d,&w,NULL,&r,&out);
        if (!e) { w.op=DESK_CLIP_PUT; w.format=DESK_CF_DIB; w.bytes=n; e=desk_clip_local(d,&w,data,&r,&out); }
        w=(struct desk_clip_wire){.serial=1,.op=DESK_CLIP_CLOSE}; desk_clip_local(d,&w,NULL,&r,&out);
    }
    free(data); return e;
}

void desk_clip_receive(struct desktop *d,int i,const struct ciuki_message *m,const struct desk_packet *p)
{ if (enter()) { for (unsigned k=0;k<m->fd_count;k++) d->ops.close(m->fds[k]); return; } clip_receive_locked(d,i,m,p); pthread_mutex_unlock(&lock); }
uint64_t desk_clip_wake(const struct desktop *d,uint64_t now)
{
    if (enter()) return UINT64_MAX;
    const struct desk_clipboard *s=d->clipboard;
    uint64_t wake=UINT64_MAX;
    if(s && s->local.deadline) {
        wake=now+10000000ull; /* retry a render event blocked by channel pressure */
        if(s->local.deadline<wake)wake=s->local.deadline;
    }
    if (s && s->capture_pending) {
        uint64_t capture_wake=now+10000000ull;
        if(capture_wake<wake)wake=capture_wake;
        if (s->capture_deadline<wake) wake=s->capture_deadline;
    }
    pthread_mutex_unlock(&lock); return wake;
}
void desk_clip_tick(struct desktop *d)
{ if (!enter()) { clip_tick_locked(d); pthread_mutex_unlock(&lock); } }
void desk_clip_drop(struct desktop *d,int i)
{ if (!enter()) { clip_drop_locked(d,i); pthread_mutex_unlock(&lock); } }
void desk_clip_destroy(struct desktop *d)
{ if (!enter()) { clip_destroy_locked(d); pthread_mutex_unlock(&lock); } }
int desk_clip_capture(struct desktop *d,int active)
{
    /* fx-doswin3 round 3: a DOS window presented straight from its surface
     * left older pixels in the RAM frame; one composed frame first (outside
     * the clipboard lock: it is the ordinary redraw). */
    if (!d->v3_lease_state && desk_direct_settle) desk_direct_settle(d);
    int e=enter(); if (e) return -e;
    if (d->clipboard) d->clipboard->capture_pending=0;
    e=clip_capture_locked(d,active); pthread_mutex_unlock(&lock); return e;
}

int desk_clip_key(struct desktop *d,int code,int down,int alt)
{
    if (code!=CIUKI_KEY_PRINTSCREEN && code!=0x54) return 0;
    if (down!=1) return 1;
    int e=desk_clip_capture(d,alt);
    if (e==-EAGAIN && d->v3_lease_state==1) {
        int lock_status=enter(); if (lock_status) return -lock_status;
        struct desk_clipboard *s=state(d);
        if (s) { s->capture_pending=1; s->capture_token=d->v3_lease_tuple.token; s->capture_deadline=d->now_ns+1000000000ull; e=0; }
        pthread_mutex_unlock(&lock);
    }
    return e ? e : 1;
}
/* fx-w98audit: whether the clipboard holds a format (the desktop menu greys
 * Paste and Paste Shortcut without CF_HDROP, as Windows 98's shell does). */
int desk_clip_has_format(struct desktop *d, unsigned format)
{
    if (enter()) return -1;
    int found=0; struct desk_clipboard *s=d->clipboard;
    for (unsigned k=0;s && k<s->store.count;k++) if (s->store.items[k].format==format) found=1;
    pthread_mutex_unlock(&lock); return found;
}

/* Read-only self-test observation: no OPEN/GET, render callback or ownership
 * change. Records contain format numbers and owner PID, never contents. */
int desk_clip_observe(struct desktop *d,void *out,unsigned cap,unsigned *bytes)
{
    int e=enter();if(e)return -e;
    const struct desk_clipboard *s=d->clipboard;
    unsigned count=s ? s->store.count:0,owner=s ? s->store.owner:0;
    unsigned pid=owner && owner<=DESK_CLIENTS ? d->clients[owner-1].pid:0;
    if(cap<8+count*4) {pthread_mutex_unlock(&lock);return -ENOSPC;}
    uint8_t *p=out;desk_put32(p,pid);desk_put32(p+4,count);
    /* One fprintf per record (fx-acc1): the format list is built first, at
     * most DESK_CLIP_FORMATS_MAX entries of ",4294967295". */
    char list[DESK_CLIP_FORMATS_MAX*11u+1u];size_t used=0;list[0]=0;
    for(unsigned i=0;i<count;i++) {
        unsigned format=s->store.items[i].format;desk_put32(p+8+4*i,format);
        int n=snprintf(list+used,sizeof list-used,"%s%u",i?",":"",format);
        if(n>0 && (size_t)n<sizeof list-used) used+=(size_t)n;
    }
    fprintf(stderr,"[desktop] areatest clipboard owner=%u formats=%s\n",pid,list);*bytes=8+count*4;
    pthread_mutex_unlock(&lock);return 0;
}
