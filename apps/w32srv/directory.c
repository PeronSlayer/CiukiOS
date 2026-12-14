/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "registry.h"
#include "../../sdk/win32/include/w32/window_handles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct atom { struct atom *next; uint32_t id,pid,refs; char *name; };
struct window { struct window *next; struct w32r_window value; char *title; };
struct clip_data { struct clip_data *next; uint32_t format,bytes; uint8_t data[]; };
/* Windows 98 atoms are memory objects. Cache writes preserve them over a
 * w32srv process crash; the two-second checkpoint is not a per-atom barrier.
 * Journal records carry complete changed state, never window records.
 * fx-w32fix: nothing on a request's path truncates a file. On FAT an
 * O_TRUNC of a non-empty file publishes with device barriers (fat.c
 * replace: data, entry, chain release, FSInfo; 3-6 flushes on the host
 * replay tests/host/fs/test_w32srv_atoms.c), so the journal reset after
 * every checkpoint made the first atom after it wait on the disk, and on
 * image a7530f8447db02dc every one of user32's ten class atoms did. The
 * journal now stays append-only across checkpoints (replay skips records at
 * or below the loaded checkpoint) and a checkpoint empties it only past
 * WR_JOURNAL_COMPACT; an existing slot is rewritten in place (slot_bytes:
 * the size each slot file is known to have, 0 when absent or unknown). */
struct directory { uint32_t clip_pid,clip_tid,clip_window,clip_owner,clip_owner_pid,clip_viewer; struct clip_data *clip; struct atom *atoms; struct window *windows; uint32_t next_atom; uint64_t sequence, checkpoint, dirty_since; unsigned slot, dirty; size_t bytes, journal_bytes, slot_bytes[2]; };
static uint32_t rd(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(i*8));}
void wr_directory_free(struct wr_server *s)
{
    struct directory *d=s->directory;if(!d)return;
    while(d->clip){struct clip_data *c=d->clip;d->clip=c->next;free(c);}
    while(d->atoms){struct atom *a=d->atoms;d->atoms=a->next;free(a->name);free(a);}
    while(d->windows){struct window *w=d->windows;d->windows=w->next;free(w->title);free(w);}free(d);s->directory=NULL;
}
static uint32_t save(struct wr_server *s)
{
    struct directory *d=s->directory;size_t n=56;unsigned ac=0,wc=0;
    if(d->sequence>=UINT64_MAX-1)return 1016;
    for(struct atom *a=d->atoms;a;a=a->next){n+=16+strlen(a->name)+1;ac++;}
    for(struct window *w=d->windows;w;w=w->next){n+=28+strlen(w->title)+1;wc++;}
    if(n>W32R_TEXT)return 8;
    uint8_t *b=calloc(1,n);if(!b)return 8;memcpy(b,"CRS1",4);put(b+4,1);
    uint64_t seq=++d->sequence;put(b+12,(uint32_t)seq);put(b+16,(uint32_t)(seq>>32));put(b+20,(uint32_t)n-40);
    put(b+40,s->reserved_id);put(b+44,d->next_atom);put(b+48,ac);put(b+52,wc);uint8_t *p=b+56;
    for(struct atom *a=d->atoms;a;a=a->next){uint32_t len=(uint32_t)strlen(a->name)+1;put(p,a->id);put(p+4,a->pid);put(p+8,a->refs);put(p+12,len);memcpy(p+16,a->name,len);p+=16+len;}
    for(struct window *w=d->windows;w;w=w->next){uint32_t len=(uint32_t)strlen(w->title)+1;memcpy(p,&w->value,24);/* checkpoint: no owner */put(p+24,len);memcpy(p+28,w->title,len);p+=28+len;}
    put(b+24,wr_crc(b+40,n-40));put(b+28,wr_crc(b,28));
    unsigned slot=d->checkpoint?1-d->slot:0;char name[24];snprintf(name,sizeof(name),"SERVICE.CRS.%u",slot);
    uint8_t marker[4];put(marker,0x43524731);
    /* fx-w32fix: the same write, sync, marker, sync order; an existing slot
     * is overwritten in place (its marker is cleared by the first write, as
     * the truncation did) and parse() reads only the declared length. A
     * failed in-place write forgets the size: the retry creates the file. */
    int written;
    if(d->slot_bytes[slot]){
        written=s->io.patch(s->io.opaque,name,0,b,n);
        if(written)d->slot_bytes[slot]=0;else if(n>d->slot_bytes[slot])d->slot_bytes[slot]=n;
    }else{
        written=s->io.write(s->io.opaque,name,b,n);
        if(!written)d->slot_bytes[slot]=n;
    }
    int ok=!written&&!s->io.sync(s->io.opaque,name)&&!s->io.patch(s->io.opaque,name,32,marker,4)&&!s->io.sync(s->io.opaque,name);
    free(b);if(!ok){s->io.log(s->io.opaque,"[win32] registry directory-commit-failed");return 1016;}
    d->slot=slot;d->checkpoint=seq;d->dirty=0;
    /* fx-w32fix: compaction after the checkpoint is durable, at most once per
     * WR_JOURNAL_COMPACT bytes of journal. A failed truncation leaves an
     * unknown file: journal_bytes 0 makes the next delta rewrite it whole. */
    if(d->journal_bytes>=WR_JOURNAL_COMPACT){(void)s->io.write(s->io.opaque,"SERVICE.CRD",marker,0);d->journal_bytes=0;}
    return 0;
}
static void touch(struct wr_server *s)
{struct directory *d=s->directory;if(!d->dirty)d->dirty_since=s->now;d->dirty=1;}
/* CRD1: length, sequence, reserved HWND, next atom, changed atom (or 0),
 * PID, refs (0 deletes), name length, CRC, checkpoint base; a zero sentinel
 * ends the journal. A base-zero journal also recovers a failed first checkpoint.
 * patch may extend the file. A short/failed tail cannot hide prior records.
 * Capacity is bounded by the same limit as a checkpoint. Never compact here:
 * a full journal refuses the change until the lazy checkpoint has run.
 * fx-w32fix: records of several checkpoint epochs follow each other (their
 * sequence numbers still rise); write is used only for an absent or emptied
 * journal, so no request truncates a non-empty file. */
static uint32_t delta(struct wr_server *s,const struct atom *a)
{
    struct directory *d=s->directory;
    uint32_t len=a?(uint32_t)strlen(a->name)+1:0, n=52+len;
    if(d->sequence>=UINT64_MAX-1 || n+4>W32R_TEXT-d->journal_bytes)return 8;
    uint8_t b[56+W32R_NAME];memset(b,0,n+4);memcpy(b,"CRD1",4);put(b+4,n);
    uint64_t seq=++d->sequence;put(b+8,(uint32_t)seq);put(b+12,(uint32_t)(seq>>32));
    put(b+16,s->reserved_id);put(b+20,d->next_atom);
    if(a){put(b+24,a->id);put(b+28,a->pid);put(b+32,a->refs);put(b+36,len);memcpy(b+52,a->name,len);}
    put(b+44,(uint32_t)d->checkpoint);put(b+48,(uint32_t)(d->checkpoint>>32));
    put(b+40,wr_crc(b+52,len)^wr_crc(b,40)^wr_crc(b+44,8));
    int e=d->journal_bytes?s->io.patch(s->io.opaque,"SERVICE.CRD",d->journal_bytes,b,n+4):
                             s->io.write(s->io.opaque,"SERVICE.CRD",b,n+4);
    if(e)return 1016;
    d->journal_bytes+=n;touch(s);return 0;
}
static int replay(struct wr_server *s,int require_journal)
{
    struct directory *d=s->directory;uint8_t *b=NULL;size_t n=0,at=0;
    int status=s->io.read(s->io.opaque,"SERVICE.CRD",&b,&n);
    if(status<0)return 0;if(!status)return !require_journal;
    uint64_t checkpoint=d->sequence,previous=0;
    while(n-at>=52 && !memcmp(b+at,"CRD1",4)){
        const uint8_t *p=b+at;uint32_t size=rd(p+4),len=rd(p+36);
        uint64_t seq=(uint64_t)rd(p+8)|((uint64_t)rd(p+12)<<32);
        uint64_t base=(uint64_t)rd(p+44)|((uint64_t)rd(p+48)<<32);
        if(!at && base>checkpoint){free(b);return 0;}
        if(len>W32R_NAME || size!=52+len || size>n-at || !seq || seq==UINT64_MAX || seq<=previous ||
           rd(p+40)!=(wr_crc(p+52,len)^wr_crc(p,40)^wr_crc(p+44,8)))break;
        uint32_t reserved=rd(p+16),next=rd(p+20),id=rd(p+24),pid=rd(p+28),refs=rd(p+32);
        if(!reserved || reserved>0x7ffff000u || next<0xc000 || next>0x10000 ||
           (id && (id<0xc000 || id>=next || !len || p[size-1] || memchr(p+52,0,len-1) || !wr_name((const char *)p+52))) ||
           (!id && (len || pid || refs)))break;
        previous=seq;at+=size;
        if(seq<=checkpoint)continue;
        if(reserved<s->reserved_id || next<d->next_atom){free(b);return 0;}
        struct atom **link=&d->atoms;while(*link && (*link)->id!=id)link=&(*link)->next;
        struct atom *a=*link;
        if(id){
            if(a && (a->pid!=pid || strcmp(a->name,(const char *)p+52))){free(b);return 0;}
            if(!a && refs){
                for(struct atom *q=d->atoms;q;q=q->next)if(q->pid==pid && wr_equal(q->name,(const char *)p+52)){free(b);return 0;}
                if(16+len>W32R_TEXT-d->bytes){free(b);return 0;}
                a=calloc(1,sizeof(*a));if(!a){free(b);return 0;}
                a->name=strdup((const char *)p+52);if(!a->name){free(a);free(b);return 0;}
                a->id=id;a->pid=pid;*link=a;d->bytes+=16+len;
            }
            if(a){a->refs=refs;if(!refs){*link=a->next;d->bytes-=16+len;free(a->name);free(a);}}
        }
        s->reserved_id=reserved;d->next_atom=next;d->sequence=seq;touch(s);
    }
    d->journal_bytes=at;s->next_id=s->reserved_id;free(b);return !require_journal || at>0;
}
/* fx-w32fix round 2 (lead decision 1): the checkpoint is due 2000 ms after
 * the first unsaved change, postponed while requests keep arriving (until
 * WR_DIRECTORY_QUIET ms after the last one), and never later than
 * WR_DIRECTORY_CAP ms after the first change. A burst of atom/window requests
 * (user32's class registration, an installer's dialogs) thus never stalls on
 * the checkpoint's two fsyncs every 2 s; at most once per WR_DIRECTORY_CAP. */
static uint64_t due(const struct wr_server *s,const struct directory *d)
{return wr_lazy_due(d->dirty_since,s->request_at);}   /* fx-w32fix round 3: shared with the hives (registry.h) */
uint32_t wr_directory_commit(struct wr_server *s,int force)
{
    struct directory *d=s->directory;if(!d||!d->dirty)return 0;
    if(!force&&s->now<due(s,d))return 0;
    uint32_t e=save(s);
    if(e&&!force)d->dirty_since=s->now; /* fx-acc4: retried at the interval, never a zero-time loop */
    return e;
}
uint64_t wr_directory_deadline(struct wr_server *s)
{struct directory *d=s->directory;return d&&d->dirty?due(s,d):UINT64_MAX;}
static int parse(struct wr_server *s,const uint8_t *b,size_t n)
{
    /* fx-w32fix: a slot rewritten in place may be longer than its record;
     * the CRC-checked declared length is the record, later bytes are stale. */
    if(n<56||n>W32R_TEXT||memcmp(b,"CRS1",4)||rd(b+4)!=1||rd(b+8)||rd(b+36)||rd(b+20)<16||rd(b+20)>n-40)return 0;
    n=40+(size_t)rd(b+20);
    if(rd(b+32)!=0x43524731||rd(b+24)!=wr_crc(b+40,n-40)||rd(b+28)!=wr_crc(b,28))return 0;
    uint64_t seq=(uint64_t)rd(b+12)|((uint64_t)rd(b+16)<<32);if(!seq||seq==UINT64_MAX)return 0;
    uint32_t reserved=rd(b+40),next=rd(b+44),ac=rd(b+48),wc=rd(b+52);
    if(!reserved||reserved>0x7ffff000u||next<0xc000||next>0x10000||ac>16384||wc>4096)return 0;
    struct directory *d=calloc(1,sizeof(*d));if(!d)return 0;s->directory=d;d->sequence=d->checkpoint=seq;d->next_atom=next;
    const uint8_t *p=b+56,*end=b+n;
    for(uint32_t i=0;i<ac;i++){
        if((size_t)(end-p)<16)return 0;
        uint32_t id=rd(p),pid=rd(p+4),refs=rd(p+8),len=rd(p+12);
        if(id<0xc000||id>=next||!refs||!len||len>W32R_NAME||len>(size_t)(end-p)-16||p[16+len-1]||memchr(p+16,0,len-1)||!wr_name((const char *)p+16))return 0;
        for(struct atom *a=d->atoms;a;a=a->next)if(a->id==id||(a->pid==pid&&wr_equal(a->name,(const char *)p+16)))return 0;
        struct atom *a=calloc(1,sizeof(*a));if(!a)return 0;a->name=strdup((const char *)p+16);if(!a->name){free(a);return 0;}
        a->id=id;a->pid=pid;a->refs=refs;a->next=d->atoms;d->atoms=a;p+=16+len;
    }
    for(uint32_t i=0;i<wc;i++){
        if((size_t)(end-p)<28)return 0;uint32_t len=rd(p+24);
        if(!len||len>W32R_NAME||len>(size_t)(end-p)-28||p[28+len-1]||memchr(p+28,0,len-1)||!wr_name((const char *)p+28))return 0;
        struct window *w=calloc(1,sizeof(*w));if(!w)return 0;memcpy(&w->value,p,24);
        if(!w->value.hwnd||w->value.hwnd>=reserved||!w->value.pid||!w->value.tid){free(w);return 0;}
        for(struct window *q=d->windows;q;q=q->next)if(q->value.hwnd==w->value.hwnd){free(w);return 0;}
        w->title=strdup((const char *)p+28);if(!w->title){free(w);return 0;}w->next=d->windows;d->windows=w;p+=28+len;
    }
    if(p!=end)return 0;d->bytes=n;s->reserved_id=reserved;s->next_id=reserved;return 1;
}
int wr_directory_init(struct wr_server *s)
{
    /* upd13c: two whole servers exceed the SDK's 4096-byte frame limit (see wr_load_hive). */
    struct wr_server *c=calloc(2,sizeof(*c));if(!c)return 0;int status[2],ok[2]={0,0};size_t sizes[2]={0,0};
    for(unsigned i=0;i<2;i++){
        char name[24];snprintf(name,sizeof(name),"SERVICE.CRS.%u",i);uint8_t *b=NULL;size_t n=0;
        status[i]=s->io.read(s->io.opaque,name,&b,&n);if(status[i]>0){ok[i]=parse(&c[i],b,n);sizes[i]=n;}free(b);
    }
    if(status[0]<0||status[1]<0){wr_directory_free(&c[0]);wr_directory_free(&c[1]);free(c);return 0;}
    int chosen=ok[1]&&(!ok[0]||((struct directory *)c[1].directory)->sequence>((struct directory *)c[0].directory)->sequence)?1:ok[0]?0:-1;
    if((status[0]&&!ok[0])||(status[1]&&!ok[1]))s->io.log(s->io.opaque,"[win32] registry directory-invalid-slot fallback");
    if(chosen<0){
        wr_directory_free(&c[0]);wr_directory_free(&c[1]);free(c);
        struct directory *d=calloc(1,sizeof(*d));if(!d)return 0;s->directory=d;d->next_atom=0xc000;d->bytes=56;s->next_id=s->reserved_id=1;
        d->slot_bytes[0]=sizes[0];d->slot_bytes[1]=sizes[1];   /* fx-w32fix: rewritten in place */
        return replay(s,status[0]||status[1]);
    }
    s->directory=c[chosen].directory;c[chosen].directory=NULL;s->reserved_id=c[chosen].reserved_id;s->next_id=s->reserved_id;
    struct directory *d=s->directory;d->slot=(unsigned)chosen;d->slot_bytes[0]=sizes[0];d->slot_bytes[1]=sizes[1];
    wr_directory_free(&c[0]);wr_directory_free(&c[1]);free(c);return replay(s,0);
}
uint32_t wr_new_id(struct wr_server *s)
{
    if(s->secured)return s->next_id<0x7fffffffu?++s->next_id:0;
    if(s->next_id>=s->reserved_id){
        if(s->reserved_id>0x7fffebffu)return 0;uint32_t old=s->reserved_id;s->reserved_id+=1024;
        if(delta(s,NULL)){s->reserved_id=old;return 0;}
    }
    return s->next_id++;
}
static uint32_t integer_atom(const char *s)
{
    if(*s!='#')return 0;uint32_t n=0;s++;if(!*s)return 0;
    for(;*s;s++){if(*s<'0'||*s>'9'||n>=0xc000)return 0;n=n*10+(unsigned)(*s-'0');}return n&&n<0xc000?n:0;
}
static uint32_t directory_tree(struct wr_server *,uint32_t,const struct w32r_request *,const char *,const void *,struct w32r_reply *,uint8_t *);
uint32_t wr_directory_call(struct wr_server *s,uint32_t pid,const struct w32r_request *r,const char *name,const void *data,struct w32r_reply *out,uint8_t *bytes)
{
    struct directory *d=s->directory;
    if(r->op==W32R_WINDOW_PLACE||r->op==W32R_WINDOW_CHILDREN)return directory_tree(s,pid,r,name,data,out,bytes);
    if(r->op==W32R_USER_CLEANUP){
        if(r->key||r->type||r->flags||r->access||r->data_bytes)return 87;
        if(!r->index)return wr_directory_exit(s,pid);
        if(d->clip_pid==pid&&d->clip_tid==r->index)d->clip_pid=d->clip_tid=d->clip_window=0;
        for(;;){struct window *w=d->windows;while(w&&(w->value.pid!=pid||w->value.tid!=r->index))w=w->next;if(!w)break;
            struct w32r_request free_request={.op=W32R_WINDOW_FREE,.key=w->value.hwnd};
            uint32_t e=wr_directory_call(s,pid,&free_request,"",NULL,out,bytes);if(e)return e;}
        return 0;
    }
    if(r->op>=W32R_CLIP_OPEN&&r->op<=W32R_CLIP_CHAIN){
        /* G5: clipboard bytes live only in the desktop. Keep this service's
         * Win32 thread lock and viewer chain, but reject the retired data API. */
        if(r->op==W32R_CLIP_GET||r->op==W32R_CLIP_SET||r->op==W32R_CLIP_EMPTY||r->op==W32R_CLIP_QUERY)return 120;
        /* fx-hlrun: count reports the window that has the clipboard open
         * (GetOpenClipboardWindow); type is the first viewer. */
        out->key=d->clip_owner;out->type=d->clip_viewer;out->count=d->clip_window;
        if(r->op==W32R_CLIP_OPEN){
            if(d->clip_pid)return 5;
            if(!r->index)return 87;
            if(r->key){struct window *w=d->windows;while(w&&w->value.hwnd!=r->key)w=w->next;if(!w||w->value.pid!=pid)return 1400;}
            d->clip_pid=pid;d->clip_tid=r->index;d->clip_window=r->key;return 0;
        }
        if(r->op==W32R_CLIP_OWNER)return 0;
        if(r->op==W32R_CLIP_VIEWER){
            struct window *w=d->windows;while(w&&w->value.hwnd!=r->key)w=w->next;
            if(!w||w->value.pid!=pid)return 1400;out->key=d->clip_viewer;d->clip_viewer=r->key;return 0;
        }
        if(r->op==W32R_CLIP_CHAIN){if(d->clip_viewer==r->key)d->clip_viewer=r->flags;return 0;}
        if(r->op==W32R_CLIP_QUERY){for(struct clip_data *c=d->clip;c;c=c->next)if(c->format==r->type){out->disposition=1;break;}return 0;}
        if(d->clip_pid!=pid||d->clip_tid!=r->index)return 1418;
        if(r->op==W32R_CLIP_CLOSE){d->clip_pid=d->clip_tid=d->clip_window=0;return 0;}
        if(r->op==W32R_CLIP_EMPTY){
            out->disposition=d->clip_owner;while(d->clip){struct clip_data *c=d->clip;d->clip=c->next;free(c);}
            d->clip_owner=d->clip_window;d->clip_owner_pid=pid;out->key=d->clip_owner;return 0;
        }
        if(r->op==W32R_CLIP_GET){for(struct clip_data *c=d->clip;c;c=c->next)if(c->format==r->type){memcpy(bytes,c->data,c->bytes);out->data_bytes=c->bytes;return 0;}return 6;}
        if(r->op==W32R_CLIP_SET){
            if(d->clip_owner_pid!=pid||!d->clip_owner)return 5;
            if(r->type!=1&&r->type!=2&&r->type!=7&&r->type!=8&&r->type!=13)return 120;
            struct clip_data *copy=malloc(sizeof(*copy)+r->data_bytes);if(!copy)return 8;
            copy->format=r->type;copy->bytes=r->data_bytes;memcpy(copy->data,data,r->data_bytes);
            struct clip_data **at=&d->clip;while(*at&&(*at)->format!=r->type)at=&(*at)->next;
            if(*at){struct clip_data *old=*at;copy->next=old->next;free(old);}else copy->next=NULL;*at=copy;return 0;
        }
        return 120;
    }
    if(r->op>=W32R_ATOM_ADD&&r->op<=W32R_ATOM_NAME){
        if(r->index>1)return 87;uint32_t scope=r->index?pid:0;
        uint32_t integer=(r->op==W32R_ATOM_ADD||r->op==W32R_ATOM_FIND)?integer_atom(name):r->key;
        if(integer&&integer<0xc000){
            out->key=integer;
            if(r->op==W32R_ATOM_NAME){int n=snprintf((char *)bytes,W32R_NAME,"#%u",integer);out->data_bytes=(uint32_t)n+1;}
            return 0;
        }
        struct atom **at=&d->atoms;
        while(*at&&((*at)->pid!=scope||((r->op==W32R_ATOM_ADD||r->op==W32R_ATOM_FIND)?!wr_equal((*at)->name,name):(*at)->id!=r->key)))at=&(*at)->next;
        struct atom *a=*at;
        if(r->op==W32R_ATOM_ADD){
            if(!*name)return 87;
            if(a){if(a->refs==UINT32_MAX)return 8;a->refs++;uint32_t e=delta(s,a);if(e)a->refs--;else out->key=a->id;return e;}
            size_t cost=16+strlen(name)+1;
            if(d->next_atom>65535||cost>W32R_TEXT-d->bytes)return 8;a=calloc(1,sizeof(*a));if(!a)return 8;a->name=strdup(name);if(!a->name){free(a);return 8;}
            a->id=d->next_atom++;a->pid=scope;a->refs=1;a->next=d->atoms;d->atoms=a;d->bytes+=cost;
            uint32_t e=delta(s,a);if(e){d->bytes-=cost;d->atoms=a->next;d->next_atom--;free(a->name);free(a);}else out->key=a->id;return e;
        }
        if(!a)return 6;
        if(r->op==W32R_ATOM_DELETE){
            size_t cost=16+strlen(a->name)+1;
            a->refs--;if(!a->refs){*at=a->next;d->bytes-=cost;}uint32_t e=delta(s,a);
            if(e){a->refs++;if(a->refs==1){*at=a;d->bytes+=cost;}}else if(!a->refs){free(a->name);free(a);}return e;
        }
        out->key=a->id;if(r->op==W32R_ATOM_NAME){out->data_bytes=(uint32_t)strlen(a->name)+1;memcpy(bytes,a->name,out->data_bytes);}return 0;
    }
    if(r->op==W32R_WINDOW_ALLOC){
        if(!r->index || (r->key && r->key!=0xfffffffdu))return 87;
        size_t cost=28+strlen(name)+1;if(cost>W32R_TEXT-d->bytes)return 8;
        unsigned count=0;for(struct window *w=d->windows;w;w=w->next)count++;if(count>=4096)return 8;
        struct window *w=calloc(1,sizeof(*w));if(!w)return 8;w->title=strdup(name);if(!w->title){free(w);return 8;}
        w->value=(struct w32r_window){.pid=pid,.tid=r->index,.parent=r->key,.class_atom=r->type,.flags=r->flags};
        /* fx-w32first: the request may carry the window's whole initial
         * record (hwnd 0; parent, owner, class and style as USER keeps them),
         * as Wine 10.0's create_window request carries parent, owner, style
         * and class (dlls/win32u/window.c create_window_handle): the window
         * needs no WINDOW_SET right after its creation. Checked as SET. */
        if(r->data_bytes){
            struct w32r_window v;
            if(r->data_bytes!=sizeof(v)){free(w->title);free(w);return 87;}
            memcpy(&v,data,sizeof(v));
            if(v.hwnd||v.pid!=pid||v.tid!=r->index||v.class_atom!=r->type||v.flags!=r->flags||(r->key&&v.parent!=r->key)){free(w->title);free(w);return 87;}
            if(v.parent && v.parent!=(uint32_t)(uintptr_t)HWND_MESSAGE){
                struct window *p=d->windows;while(p&&p->value.hwnd!=v.parent)p=p->next;
                if(!p){free(w->title);free(w);return 1400;}
            }
            w->value=v;
        }
        w->value.hwnd=wr_new_id(s);if(!w->value.hwnd){free(w->title);free(w);return 1016;}
        w->next=d->windows;d->windows=w;d->bytes+=cost;touch(s);out->key=w->value.hwnd;return 0; /* fx-acc4: lazy checkpoint */
    }
    struct window **at=&d->windows;
    if(r->op==W32R_WINDOW_ENUM){uint32_t i=0;while(*at){if((r->flags&1||!(*at)->value.parent)&&i++==r->index)break;at=&(*at)->next;}}
    else while(*at&&(*at)->value.hwnd!=r->key)at=&(*at)->next;
    struct window *w=*at;if(!w)return r->op==W32R_WINDOW_ENUM?259:1400;
    if(r->op==W32R_WINDOW_GET||r->op==W32R_WINDOW_ENUM){
        const size_t record=sizeof(w->value);
        out->key=w->value.hwnd;out->data_bytes=(uint32_t)(record+strlen(w->title)+1);memcpy(bytes,&w->value,record);memcpy(bytes+record,w->title,strlen(w->title)+1);return 0;
    }
    if(r->op==W32R_WINDOW_CLASS){
        for(struct atom *a=d->atoms;a;a=a->next)if(a->id==w->value.class_atom&&(!a->pid||a->pid==w->value.pid)){out->data_bytes=(uint32_t)strlen(a->name)+1;memcpy(bytes,a->name,out->data_bytes);return 0;}return 1411;
    }
    if(w->value.pid!=pid)return 5;
    if(r->op==W32R_WINDOW_FREE){
        if(d->clip_window==w->value.hwnd)d->clip_pid=d->clip_tid=d->clip_window=0;
        if(d->clip_owner==w->value.hwnd)d->clip_owner=d->clip_owner_pid=0;
        if(d->clip_viewer==w->value.hwnd)d->clip_viewer=0;
        *at=w->next;d->bytes-=28+strlen(w->title)+1;free(w->title);free(w);touch(s);return 0;
    }
    if(r->op==W32R_WINDOW_SET){
        struct w32r_window v;const size_t record=sizeof(v);
        if(r->data_bytes<record+1||r->data_bytes>record+W32R_NAME)return 87;
        memcpy(&v,data,record);const char *title=(const char *)data+record;
        if(v.hwnd!=w->value.hwnd||v.pid!=pid||!v.tid||title[r->data_bytes-record-1]||memchr(title,0,r->data_bytes-record-1)||!wr_name(title)||v.parent==v.hwnd||v.owner==v.hwnd)return 87;
        /* fx-wormsauto: the owner is informational (GW_OWNER); an owner already
         * freed while its owned windows are torn down is not an error. */
        /* HWND_MESSAGE is a synthetic parent, never another process's handle. */
        if(v.parent && v.parent!=(uint32_t)(uintptr_t)HWND_MESSAGE){struct window *p=d->windows;while(p&&p->value.hwnd!=v.parent)p=p->next;if(!p)return 1400;
            for(unsigned i=0;p&&p->value.parent&&i<=4096;i++){if(p->value.parent==v.hwnd)return 87;uint32_t id=p->value.parent;p=d->windows;while(p&&p->value.hwnd!=id)p=p->next;}}
        /* fx-netshare-io: an identical record is not a change; it must not
         * arm the 2 s directory checkpoint (write + two syncs). fx-xprocwin:
         * nor does a change of what the checkpoint does not keep (the owner,
         * the extended style, the identifier, the rectangles). */
        int persisted=memcmp(&v,&w->value,24)||strcmp(title,w->title);
        if(!persisted&&!memcmp(&v,&w->value,sizeof(v)))return 0;
        if(!persisted){w->value=v;return 0;}
        size_t bytes=d->bytes-strlen(w->title)+strlen(title);if(bytes>W32R_TEXT)return 8;
        char *copy=strdup(title);if(!copy)return 8;d->bytes=bytes;free(w->title);w->title=copy;w->value=v;touch(s);return 0;
    }
    return 120;
}
/* fx-xprocwin: the class name of a record's class atom ("" when unnamed). */
static const char *class_name(const struct directory *d,const struct w32r_window *v)
{
    for(const struct atom *a=d->atoms;a;a=a->next)if(a->id==v->class_atom&&(!a->pid||a->pid==v->pid))return a->name;
    return "";
}
/* fx-xprocwin: USER's stacking order of siblings (windows.c list): topmost
 * first, then the higher z. */
static int above(const struct w32r_window *a,const struct w32r_window *b)
{
    int at=!!(a->exstyle&8u),bt=!!(b->exstyle&8u); /* WS_EX_TOPMOST */
    return at!=bt?at>bt:a->z>b->z;
}
/* fx-xprocwin: PARENT's children in order (top-level windows: directory
 * order; a window's children: above), each followed by its own descendants
 * when DESCEND (depth first, as EnumChildWindows walks them: Wine 10.0
 * user32/win.c WIN_EnumChildWindows). */
static uint32_t collect(const struct directory *d,uint32_t parent,struct window **list,uint32_t n,uint32_t cap,int descend,unsigned depth)
{
    uint32_t first=n;
    for(struct window *w=d->windows;w&&n<cap;w=w->next){
        if(w->value.parent!=parent)continue;
        uint32_t at=n++;
        /* stable: a later sibling goes after the ones it is not above */
        if(parent)while(at>first&&above(&w->value,&list[at-1]->value)){list[at]=list[at-1];at--;}
        list[at]=w;
    }
    if(!descend||depth>=64)return n;
    uint32_t level=n-first;
    if(!level)return n;
    struct window **mine=malloc(level*sizeof(*mine));if(!mine)return n;
    memcpy(mine,list+first,level*sizeof(*mine));n=first;
    for(uint32_t i=0;i<level&&n<cap;i++){list[n++]=mine[i];n=collect(d,mine[i]->value.hwnd,list,n,cap,1,depth+1);}
    free(mine);return n;
}
static uint32_t directory_tree(struct wr_server *s,uint32_t pid,const struct w32r_request *r,const char *name,const void *data,struct w32r_reply *out,uint8_t *bytes)
{
    struct directory *d=s->directory;
    if(r->op==W32R_WINDOW_PLACE){
        const size_t one=sizeof(struct w32r_window_place);
        if(*name||r->key||r->index||r->type||r->flags||!r->data_bytes||r->data_bytes%one||r->data_bytes/one>W32R_PLACE_MAX)return 87;
        const uint8_t *p=data;uint32_t n=r->data_bytes/(uint32_t)one;
        for(uint32_t i=0;i<n;i++){
            struct w32r_window_place v;memcpy(&v,p+i*one,one);
            struct window *w=d->windows;while(w&&w->value.hwnd!=v.hwnd)w=w->next;
            if(!w||!v.hwnd)return 1400;
            if(w->value.pid!=pid)return 5;
        }
        for(uint32_t i=0;i<n;i++){
            struct w32r_window_place v;memcpy(&v,p+i*one,one);
            struct window *w=d->windows;while(w->value.hwnd!=v.hwnd)w=w->next;
            w->value.window_left=v.window_left;w->value.window_top=v.window_top;
            w->value.window_right=v.window_right;w->value.window_bottom=v.window_bottom;
            w->value.client_left=v.client_left;w->value.client_top=v.client_top;
            w->value.client_right=v.client_right;w->value.client_bottom=v.client_bottom;
            w->value.z=v.z;
        }
        out->count=n;return 0;
    }
    /* W32R_WINDOW_CHILDREN */
    if(*name||r->type||(r->flags&~1u)||r->data_bytes)return 87;
    uint32_t parent=r->key;
    if(parent&&parent!=0xfffffffdu){struct window *p=d->windows;while(p&&p->value.hwnd!=parent)p=p->next;if(!p)return 1400;}
    uint32_t all=0;
    for(struct window *w=d->windows;w;w=w->next)all++;
    out->type=0;out->count=0;out->data_bytes=0;
    if(!all)return 0;
    struct window **list=malloc(all*sizeof(*list));if(!list)return 8;
    uint32_t n=collect(d,parent,list,0,all,r->flags&1u,0);
    out->type=n;
    size_t used=0;
    for(uint32_t i=r->index;i<n;i++){
        const struct w32r_window *v=&list[i]->value;const char *klass=class_name(d,v);
        size_t title=strlen(list[i]->title)+1,cls=strlen(klass)+1,size=sizeof(*v)+title+cls;
        if(used+size>W32R_DATA)break;
        memcpy(bytes+used,v,sizeof(*v));memcpy(bytes+used+sizeof(*v),list[i]->title,title);
        memcpy(bytes+used+sizeof(*v)+title,klass,cls);used+=size;out->count++;
    }
    free(list);out->data_bytes=(uint32_t)used;return 0;
}
uint32_t wr_directory_exit(struct wr_server *s,uint32_t pid)
{
    struct directory *d=s->directory;
    if(d->clip_pid==pid)d->clip_pid=d->clip_tid=d->clip_window=0;
    if(d->clip_owner_pid==pid)d->clip_owner=d->clip_owner_pid=0;
    for(struct window *w=d->windows;w;w=w->next)if(w->value.pid==pid&&w->value.hwnd==d->clip_viewer)d->clip_viewer=0;
    /* Windows stay lazy; local atom deletions journal only their changed state. */
    for(;;){struct window *w=d->windows;while(w&&w->value.pid!=pid)w=w->next;if(!w)break;
        struct w32r_request r={.op=W32R_WINDOW_FREE,.key=w->value.hwnd};struct w32r_reply out={0};uint8_t b[1];
        uint32_t e=wr_directory_call(s,pid,&r,"",NULL,&out,b);if(e)return e;}
    for(;;){struct atom *a=d->atoms;while(a&&a->pid!=pid)a=a->next;if(!a)break;
        uint32_t refs=a->refs;a->refs=1;struct w32r_request r={.op=W32R_ATOM_DELETE,.index=1,.key=a->id};struct w32r_reply out={0};uint8_t b[1];
        uint32_t e=wr_directory_call(s,pid,&r,"",NULL,&out,b);if(e){a->refs=refs;return e;}}
    return 0;
}
/* The first server of a new desktop lifetime must discard old process
 * identities before accepting clients: a cold boot can reuse native PIDs.
 * Supervised restarts within that desktop preserve/reconcile them instead. */
uint32_t wr_clients_reset(struct wr_server *s)
{
    return wr_reconcile(s,NULL,NULL);
}
uint32_t wr_reconcile(struct wr_server *s,int (*alive)(void *,uint32_t),void *opaque)
{
    /* Startup only, before the endpoint is registered. Partition in memory,
     * then commit once regardless of the number of stale owners/objects.
     * NULL means a fresh desktop: all process identities are from an old boot.
     * The reservation and atom counters never move backwards. */
    struct directory *d=s->directory;
    struct atom *removed_atoms=NULL,**a=&d->atoms;
    struct window *removed_windows=NULL,**w=&d->windows;
    uint32_t error=0;size_t old_bytes=d->bytes;
    uint32_t live[WR_LIVE];unsigned count=0;
    while(*a){
        int state=!(*a)->pid?1:alive?alive(opaque,(*a)->pid):0;
        if(state<0){error=1016;goto rollback;}
        if(!state){struct atom *old=*a;*a=old->next;old->next=removed_atoms;removed_atoms=old;d->bytes-=16+strlen(old->name)+1;}
        else{
            if((*a)->pid && wr_equal((*a)->name,WR_CLIENT_MARKER)){
                unsigned i=0;while(i<count && live[i]!=(*a)->pid)i++;
                if(i==count){if(count==WR_LIVE){error=8;goto rollback;}live[count++]=(*a)->pid;}
            }
            a=&(*a)->next;
        }
    }
    while(*w){
        int state=alive?alive(opaque,(*w)->value.pid):0;
        if(state<0){error=1016;goto rollback;}
        if(!state){struct window *old=*w;*w=old->next;old->next=removed_windows;removed_windows=old;d->bytes-=28+strlen(old->title)+1;}
        else w=&(*w)->next;
    }
    if(removed_atoms || removed_windows){error=save(s);if(error)goto rollback;}
    while(removed_atoms){struct atom *old=removed_atoms;removed_atoms=old->next;free(old->name);free(old);}
    while(removed_windows){
        struct window *old=removed_windows;removed_windows=old->next;
        if(d->clip_viewer==old->value.hwnd)d->clip_viewer=0;
        if(d->clip_owner==old->value.hwnd)d->clip_owner=d->clip_owner_pid=0;
        if(d->clip_window==old->value.hwnd)d->clip_pid=d->clip_tid=d->clip_window=0;
        free(old->title);free(old);
    }
    if(!alive){
        d->clip_pid=d->clip_tid=d->clip_window=d->clip_owner=d->clip_owner_pid=d->clip_viewer=0;
        while(d->clip){struct clip_data *old=d->clip;d->clip=old->next;free(old);}
    }
    memcpy(s->live,live,count*sizeof(*live));s->live_count=count;
    return 0;
rollback:
    d->bytes=old_bytes;
    /* Startup aborts on failure; retain ownership so destroy frees everything. */
    while(removed_atoms){struct atom *old=removed_atoms;removed_atoms=old->next;old->next=d->atoms;d->atoms=old;}
    while(removed_windows){struct window *old=removed_windows;removed_windows=old->next;old->next=d->windows;d->windows=old;}
    return error;
}
