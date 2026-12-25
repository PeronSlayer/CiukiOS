/* SPDX-License-Identifier: MIT. CF_HDROP + Preferred DropEffect. */
#include "model.h"
#include "../libdeskui/clipboard.h"
#include "../libdeskui/clipstore.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static int windows_path(const char *in, char *out)
{
    if (!in || in[0]!='/' || strlen(in)>=FM_PATH-4 || strchr(in,'\r') || strchr(in,'\n')) return -EINVAL;
    char drive='C';
    if (!strncmp(in,"/mnt/",5) && in[5] && (!in[6] || in[6]=='/')) {
        drive=in[5]; if (drive>='a' && drive<='z') drive-=32;
        if (drive<'A' || drive>'Z' || drive=='C') return -EINVAL;
        in+=6;
    }
    out[0]=drive; out[1]=':'; out[2]='\\'; unsigned n=3;
    if (*in=='/') in++;
    for (;*in;in++) out[n++]=*in=='/' ? '\\' : *in;
    out[n]=0; return 0;
}
static int native_path(char *s, char *out)
{
    if (!s[0] || s[1]!=':' || (s[2]!='\\' && s[2]!='/')) return -EINVAL;
    char drive=s[0]; if (drive>='a' && drive<='z') drive-=32;
    if (drive<'A' || drive>'Z') return -EINVAL;
    unsigned n=0; if (drive!='C') { memcpy(out,"/mnt/",5); out[5]=drive+32; n=6; }
    for (s+=2;*s;s++) { if (n+1>=FM_PATH || *s=='\r' || *s=='\n') return -EINVAL; out[n++]=*s=='\\' ? '/' : *s; }
    out[n]=0; return 0;
}
/* The DROPFILES block (CF_HDROP) of m->clipboard: *out (owned by the caller) and its *bytes. */
static int hdrop_build(const struct fm_model *m, unsigned char **out, unsigned *bytes)
{
    /* fx-bigfolders: CF_HDROP has no item count (DROPFILES: a double-null-terminated list); the buffer doubles, so
     * Select All of a 50,000-item folder is not 50,000 reallocations of a growing block. */
    size_t capacity=4096; unsigned char *data=calloc(1,capacity); if (!data) return -ENOMEM;
    unsigned n=20; int e=0;
    for (unsigned i=0;i<m->clipboard_count;i++) {
        char path[FM_PATH]; void *wide=NULL; uint32_t bytes;
        e=windows_path(m->clipboard[i],path); if (e) break;
        e=clip_text_encode(path,strlen(path),&wide,&bytes); if (e) break;
        if (bytes>DESK_CLIP_ITEM_MAX-n-2) { free(wide); e=-ENOMEM; break; }
        if ((size_t)n+bytes+2>capacity) {
            while ((size_t)n+bytes+2>capacity) capacity*=2;
            void *next=realloc(data,capacity); if (!next) { free(wide); e=-ENOMEM; break; }
            data=next;
        }
        memcpy(data+n,wide,bytes); n+=bytes; free(wide);
    }
    if (e) { free(data); return e; }
    desk_put32(data,20); desk_put32(data+16,1); data[n]=data[n+1]=0;
    *out=data; *bytes=n+2; return 0;
}
/* token: 0 writes unconditionally; otherwise the clipboard sequence this model's promise left, and the write happens
 * only while the clipboard still holds it (DESK_CLIP_EMPTY with a token is atomic: -EAGAIN once anything changed). */
static int clipboard_write(struct fm_model *m, uint32_t token)
{
    unsigned char *data=NULL; unsigned n=0; int e=hdrop_build(m,&data,&n);
    if (e) return e;
    int format=0;
    if (!e) { format=du_clip_register(DESK_CLIP_PREFERRED_DROPEFFECT); if (format<0) e=format; }
    if (!e) e=du_clip_open();
    if (!e) {
        if (token) { e=du_clip_empty_if(token); if (e==-EAGAIN) e=-ESTALE; }
        else e=du_clip_empty();
        if (!e && m->clipboard_count) {
            e=du_clip_put(DESK_CF_HDROP,data,n);
            unsigned char effect[4]; desk_put32(effect,m->cut ? 2 : 5);
            if (!e) e=du_clip_put(format,effect,4);
        }
        struct desk_clip_wire close_request={.op=DESK_CLIP_CLOSE},reply; void *unused=NULL;
        int closed=du_clip_call(&close_request,NULL,&reply,&unused); free(unused);
        if (!e) e=closed;
        if (!e) m->clipboard_sequence=reply.sequence;
    }
    free(data); return e;
}
int fm_system_clipboard_save(struct fm_model *m)
{
    m->clipboard_pending=0; m->clipboard_promise=0; m->clipboard_render_asked=0; m->clipboard_finish=0;   /* a newer copy */
    return clipboard_write(m,0);
}
/* fx-explorerperf round 3: delayed rendering (model.h fm_clipboard_promise); the files are published by the copy
 * itself when it ends (fm_clipboard_publish).
 * Round 4 (lead decision 2: follow Windows): a program that asks for the promised CF_HDROP itself (GetClipboardData
 * with WM_RENDERFORMAT, or IDataObject::GetData of the data object OleGetClipboard returns: Microsoft Learn,
 * WM_RENDERFORMAT, IDataObject::GetData, OleGetClipboard) gets the files when they are ready. Its render request is
 * answered DESK_CLIP_RENDERING (du_clip_render_later): the desktop and the reader's runtime then wait without a
 * limit of their own; the promise's owner ending withdraws it (the desktop drops a gone owner's delayed formats). */
static void promise_producer(void *ctx, unsigned event, unsigned format)
{
    struct fm_model *m=ctx;
    if (!m || event!=DESK_CLIP_RENDER || format!=DESK_CF_HDROP || !m->clipboard_promise) return;
    if (!du_clip_render_later(DESK_CF_HDROP)) m->clipboard_render_asked=1;
}
int fm_system_clipboard_promise(struct fm_model *m, uint32_t token)
{
    int marker=du_clip_register(FM_CLIP_PENDING); if (marker<0) return marker;
    int effect=du_clip_register(DESK_CLIP_PREFERRED_DROPEFFECT); if (effect<0) return effect;
    du_clip_producer_bind(promise_producer,m);
    m->clipboard_render_asked=0; m->clipboard_finish=0;
    int e=du_clip_open(); if (e) return e;
    e=du_clip_empty();
    if (!e) e=du_clip_delay(DESK_CF_HDROP);
    unsigned char b[4];
    /* DROPEFFECT_COPY | DROPEFFECT_LINK, as a Copy's; fx-explorerperf round 5: DROPEFFECT_MOVE for a Cut out of a compressed folder */
    if (!e) { desk_put32(b,m->clipboard_promise_move ? 2 : 5); e=du_clip_put(effect,b,4); }
    if (!e) { desk_put32(b,token); e=du_clip_put(marker,b,4); }
    struct desk_clip_wire close_request={.op=DESK_CLIP_CLOSE},reply; void *unused=NULL;
    int closed=du_clip_call(&close_request,NULL,&reply,&unused); free(unused);
    if (!e) e=closed;
    if (!e) { fm_clipboard_clear(m); m->clipboard_pending=1; m->clipboard_promise=m->clipboard_sequence=reply.sequence; }
    return e;
}
/* round 4: the clipboard is held open (by the reader waiting for these files, as during WM_RENDERFORMAT, or by another
 * program for a moment): the files (or, for a withdrawal, the decline) are rendered into the promise without opening
 * it, and the marker goes later (fm_system_clipboard_finish). -ESTALE: the promise is no longer on the clipboard. */
static int render_held(struct fm_model *m, uint32_t token, int withdraw)
{
    uint32_t sequence=token; int e=0;
    if (!withdraw) {
        unsigned char *data=NULL; unsigned n=0; e=hdrop_build(m,&data,&n);
        if (!e) e=du_clip_render_put(DESK_CF_HDROP,data,n,&sequence);
        free(data);
    } else if (m->clipboard_render_asked) e=du_clip_render_put(DESK_CF_HDROP,NULL,0,&sequence);   /* the reader gets no files */
    if (e==-EPERM || e==-EINVAL) return -ESTALE;   /* another owner, or no promised format any more */
    if (e) return e;
    m->clipboard_finish=sequence; m->clipboard_finish_withdraw=withdraw; m->clipboard_render_asked=0;
    return 0;
}
int fm_system_clipboard_publish(struct fm_model *m)
{
    uint32_t token=m->clipboard_promise; m->clipboard_promise=0;
    if (!token) return -ESTALE;
    int e=clipboard_write(m,token);
    if (e==-EBUSY) e=render_held(m,token,0);
    if (!e) { m->clipboard_pending=0; if (!m->clipboard_finish) m->clipboard_render_asked=0; }
    return e;
}
int fm_system_clipboard_withdraw(struct fm_model *m)
{
    uint32_t token=m->clipboard_promise; m->clipboard_promise=0; m->clipboard_pending=0;
    fm_clipboard_clear(m);
    if (!token) return -ESTALE;
    int e=clipboard_write(m,token);   /* no item: the clipboard is emptied */
    if (e==-EBUSY) e=render_held(m,token,1);
    if (!m->clipboard_finish) m->clipboard_render_asked=0;
    return e;
}
int fm_system_clipboard_finish(struct fm_model *m)
{
    uint32_t token=m->clipboard_finish; if (!token) return 0;
    if (m->clipboard_finish_withdraw) fm_clipboard_clear(m);
    int e=clipboard_write(m,token);
    if (e==-EBUSY) return e;
    m->clipboard_finish=0; m->clipboard_finish_withdraw=0;
    if (e==-EAGAIN || e==-ESTALE) e=0;   /* another copy replaced it meanwhile: nothing of ours is left */
    return e;
}
int fm_system_clipboard_load(struct fm_model *m)
{
    struct desk_clip_wire query; int e=du_clip_query(&query); if (e) return e;
    /* fx-extractprogress: the periodic poll costs this one query while nothing changed. The desktop's
     * clipboard sequence is never 0 once used (clipstore.c), so an equal sequence is the content this model
     * already holds; a full load is about seven round trips to the desktop (register, open, get x2, query, close). */
    if (query.sequence==m->clipboard_sequence) return m->clipboard_pending ? -EINPROGRESS : 0;
    if (m->clipboard_promise && query.sequence!=m->clipboard_promise) m->clipboard_promise=0;   /* another copy replaced it */
    int present=0; for (unsigned i=0;i<query.count;i++) if (query.formats[i]==DESK_CF_HDROP) present=1;
    if (!present) { fm_clipboard_clear(m); m->clipboard_pending=0; m->clipboard_sequence=query.sequence; return 0; }
    /* fx-explorerperf round 3: a promise of an owner still connected (the desktop drops a disconnected owner's
     * delayed formats): the files are still being extracted; no GET, which would wait for a render. */
    if (query.bytes&DESK_CLIP_OWNER) {
        int marker=du_clip_register(FM_CLIP_PENDING); if (marker<0) return marker;
        for (unsigned i=0;i<query.count;i++) if (query.formats[i]==(unsigned)marker) {
            fm_clipboard_clear(m); m->clipboard_pending=1; m->clipboard_sequence=query.sequence; return -EINPROGRESS;
        }
    }
    int effect=du_clip_register(DESK_CLIP_PREFERRED_DROPEFFECT); if (effect<0) return effect;
    e=du_clip_open(); if (e) return e;
    struct fm_model *next=calloc(1,sizeof(*next));
    void *data=NULL,*move=NULL; uint32_t bytes=0,moves=0;
    if (!next) e=-ENOMEM;
    if (!e) e=du_clip_get(DESK_CF_HDROP,&data,&bytes);
    if (!e) {
        const unsigned char *b=data; unsigned offset=bytes>=20 ? desk_get32(b) : 0;
        unsigned step=bytes>=20 && desk_get32(b+16) ? 2 : 1;
        if (offset<20 || offset>bytes || bytes-offset<2*step || (step==2 && ((offset|bytes)&1))) e=-EINVAL;
        unsigned pos=offset, held=0; int terminated=0;
        while (!e && pos+step<=bytes) {
            if (!b[pos] && (step==1 || !b[pos+1])) { terminated=1; break; }
            unsigned start=pos;
            while (pos+step<=bytes && (b[pos] || (step==2 && b[pos+1]))) pos+=step;
            if (pos+step>bytes || next->clipboard_count==FM_LISTING_MAX) { e=-EINVAL; break; }
            char *name=NULL;
            if (step==2) e=clip_text_decode(b+start,pos-start+2,&name);
            else {
                /* ANSI HDROP uses Windows-1252. Convert through the same core. */
                struct clip_store *store=malloc(sizeof(*store)); if (!store) { e=-ENOMEM; break; } clip_init(store); struct desk_clip_wire w={.op=DESK_CLIP_OPEN},r; void *out=NULL;
                clip_request(store,1,&w,NULL,&r,&out); w.op=DESK_CLIP_EMPTY; clip_request(store,1,&w,NULL,&r,&out);
                w=(struct desk_clip_wire){.op=DESK_CLIP_PUT,.format=1,.bytes=pos-start+1}; e=clip_request(store,1,&w,b+start,&r,&out);
                if (!e) { w=(struct desk_clip_wire){.op=DESK_CLIP_GET,.format=13}; e=clip_request(store,1,&w,NULL,&r,&out); if (!e) e=clip_text_decode(out,r.bytes,&name); }
                free(out); clip_destroy(store); free(store);
            }
            char path[FM_PATH]; if (!e) e=native_path(name,path); free(name);
            if (e) break;
            if (next->clipboard_count==held) {   /* fx-bigfolders: doubling */
                unsigned grown=held ? held*2 : 32; char **paths=realloc(next->clipboard,(size_t)grown*sizeof(*paths)); if (!paths) { e=-ENOMEM; break; }
                next->clipboard=paths; held=grown;
            }
            char **paths=next->clipboard; paths[next->clipboard_count]=malloc(strlen(path)+1); if (!paths[next->clipboard_count]) { e=-ENOMEM; break; }
            strcpy(paths[next->clipboard_count++],path); pos+=step;
        }
        if (!e && (!terminated || !next->clipboard_count)) e=-EINVAL;
    }
    if (!e && !du_clip_get(effect,&move,&moves) && moves==4) next->cut=!!(desk_get32(move)&2);
    struct desk_clip_wire r; if (!e && !(e=du_clip_query(&r))) next->clipboard_sequence=r.sequence;
    int closed=du_clip_close(); if (!e) e=closed;
    if (!e) { fm_clipboard_clear(m); m->clipboard=next->clipboard; m->clipboard_count=next->clipboard_count; m->cut=next->cut; m->clipboard_sequence=next->clipboard_sequence; m->clipboard_pending=0; next->clipboard=NULL; next->clipboard_count=0; }
    if (next) { fm_clipboard_clear(next); free(next); }
    free(data); free(move); return e;
}
int fm_system_clipboard_consume(struct fm_model *m)
{
    int e=du_clip_open(); if (e) return e;
    struct desk_clip_wire query; e=du_clip_query(&query);
    if (!e && m->cut && query.sequence==m->clipboard_sequence) {
        struct desk_clip_wire request={.op=DESK_CLIP_EMPTY,.token=m->clipboard_sequence},reply; void *unused=NULL;
        e=du_clip_call(&request,NULL,&reply,&unused); free(unused);
        if (e==-EAGAIN) e=0; /* a delayed owner rendered after the query */
    }
    int closed=du_clip_close(); if (!e) e=closed;
    fm_clipboard_clear(m); return e;
}
