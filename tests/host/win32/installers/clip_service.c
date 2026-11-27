/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L   /* clock_gettime under -std=c17 */
#endif
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
/* fx-bc-w32q round 3: the desktop clipboard for H1 programs. The store is the
 * one the image's desktop uses (apps/libdeskui/clipstore.c behind
 * apps/desktop/clipboard.c): IN is the program's V3 CLIPBOARD message
 * (u32 length, the message bytes) followed by the bytes of its attached
 * surface; OUT is the desktop's CLIPBOARD_EVENT reply (u32 length, bytes)
 * followed by the data a GET returns. One store per service, shared by every
 * process of the run as the single desktop's is.
 *
 * Delayed rendering, as apps/desktop/clipboard.c does it: a GET of a format
 * the owner promised (SetClipboardData(format, NULL)) returns EAGAIN with
 * the format to render; when the caller is the owner (H1 has one desktop
 * client per process) the service answers 11 with the desktop's
 * CLIPBOARD_EVENT RENDER for the owner window instead of the reply. The
 * adapter delivers it (USER sends WM_RENDERFORMAT), keeps the GET pending
 * and repeats it after the owner's RENDERED put. A repeat that still finds
 * the same format promised (the owner did not render it) gets the EAGAIN
 * reply, the H1 form of the desktop's render deadline.
 *
 * fx-bc-w32q round 4: another process's promise is rendered too, as the
 * desktop does it across programs (clip_tick_locked: the owner gets the
 * RENDER event, the waiting GET is repeated until the format is there or
 * DESK_CLIP_RENDER_NS passes, then -ETIMEDOUT). The service marks the
 * owner's render and answers the requester 997 (pending, no reply); the
 * owner's adapter collects the RENDER event with a poll (an empty request:
 * u32 length 0), and the requester's adapter repeats its GET. */
#include "../../../../apps/libdeskui/clipstore.h"
/* The guest ABI header names CLOCKS_PER_SEC too; the host's wins here. */
#undef CLOCKS_PER_SEC
#include <time.h>
static struct clip_store h1_clip; static int h1_clip_ready;
static uint32_t render_serial, render_format, render_pid;
static uint32_t remote_owner, remote_format;   /* a RENDER the owner process has not collected yet */
static uint32_t asked_pid, asked_serial, asked_format;   /* the waiting GET it was raised for (desktop: get_render) */
static uint64_t asked_ns;   /* when that GET first waited: DESK_CLIP_RENDER_NS later it times out */
static uint64_t clip_now_ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;}
uint32_t installer_service_clip(void *ctx,uint32_t pid,const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){
    (void)ctx;*used=0;
    if(!h1_clip_ready){clip_init(&h1_clip);h1_clip_ready=1;}
    const uint8_t *b=in;uint32_t length;
    if(n<4)return 87;memcpy(&length,b,4);
    if(!length && n==4){   /* poll: this process's pending RENDER event */
        if(!remote_owner || remote_owner!=pid || h1_clip.owner!=pid)return 0;
        struct desk_clip_wire ev={.kind=DESK_CLIP_RENDER,.format=remote_format,.token=h1_clip.token,.sequence=h1_clip.sequence};
        struct ciuki_message event;
        if(desk_clip_message(&event,DESK_V3_VERSION,0,&ev,-1)||4+event.length>cap)return 87;
        remote_owner=remote_format=0;
        memcpy(out,&event.length,4);memcpy((uint8_t *)out+4,event.data,event.length);
        *used=4+event.length;return 11;
    }
    struct ciuki_message m;memset(&m,0,sizeof(m));
    if(length<16 || length>sizeof(m.data) || n<4+length)return 87;
    m.length=length;memcpy(m.data,b+4,length);
    const uint8_t *data=n>4+length ? b+4+length : NULL;
    if(data){m.fd_count=1;m.fds[0]=3;}
    struct desk_packet p;
    if(!desk_parse(&m,1,NULL,&p) || p.opcode!=DESK_V3_CLIPBOARD)return 87;
    /* Only a request with a surface carries data; a GET names the size it
     * can take in bytes without an attachment. */
    if(data && p.clip.bytes>n-4-length)return 87;
    struct desk_clip_wire r={.serial=p.clip.serial,.op=p.clip.op,.kind=DESK_CLIP_REPLY};void *copy=NULL;
    int e=clip_request(&h1_clip,pid,&p.clip,data,&r,&copy);
    if(e==-EAGAIN && p.clip.op==DESK_CLIP_GET && h1_clip.owner==pid &&
       !(render_pid==pid && render_serial==p.clip.serial && render_format==r.format)){
        struct desk_clip_wire ev={.kind=DESK_CLIP_RENDER,.format=r.format,.token=h1_clip.token,.sequence=h1_clip.sequence};
        struct ciuki_message event;
        if(desk_clip_message(&event,DESK_V3_VERSION,0,&ev,-1)||4+event.length>cap){free(copy);return 87;}
        render_pid=pid;render_serial=p.clip.serial;render_format=r.format;
        memcpy(out,&event.length,4);memcpy((uint8_t *)out+4,event.data,event.length);
        *used=4+event.length;free(copy);return 11;
    }
    if(e==-EAGAIN && p.clip.op==DESK_CLIP_GET && h1_clip.owner && h1_clip.owner!=pid){
        /* Once per waiting GET and format, as the desktop's get_render. */
        if(asked_pid!=pid || asked_serial!=p.clip.serial){asked_ns=clip_now_ns();asked_format=0;}
        if(asked_pid!=pid || asked_serial!=p.clip.serial || asked_format!=r.format){
            asked_pid=pid;asked_serial=p.clip.serial;asked_format=r.format;
            remote_owner=h1_clip.owner;remote_format=r.format;
        }
        if(clip_now_ns()-asked_ns<DESK_CLIP_RENDER_NS){free(copy);return 997;}   /* the requester repeats its GET */
        e=-ETIMEDOUT;asked_pid=asked_serial=asked_format=0;   /* the owner never rendered it */
    }
    if(p.clip.op==DESK_CLIP_GET && asked_pid==pid && asked_serial==p.clip.serial)asked_pid=asked_serial=asked_format=0;
    if(p.clip.op==DESK_CLIP_GET && render_pid==pid && render_serial==p.clip.serial)render_pid=render_serial=render_format=0;
    if(e){r.result=e;r.bytes=0;}
    r.serial=p.clip.serial;r.op=p.clip.op;r.kind=DESK_CLIP_REPLY;
    if(p.clip.op==DESK_CLIP_WATCH && !e)r.bytes=!!p.clip.flags;
    struct ciuki_message reply;
    uint32_t extra=copy && !e ? r.bytes : 0;
    /* A data reply names its surface; the adapter attaches the real one
     * (apps/desktop/clipboard.c send_event creates it before encoding). */
    if(desk_clip_message(&reply,DESK_V3_VERSION,0,&r,extra ? 3 : -1)){free(copy);return 87;}
    if(4+reply.length+extra>cap){free(copy);return 122;}
    memcpy(out,&reply.length,4);memcpy((uint8_t *)out+4,reply.data,reply.length);
    if(extra)memcpy((uint8_t *)out+4+reply.length,copy,extra);
    *used=4+reply.length+extra;free(copy);return 0;
}
