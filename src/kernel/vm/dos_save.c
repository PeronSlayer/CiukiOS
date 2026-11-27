/* Immutable, ordered sector transactions. Wire integers are little endian.
 * A torn or unflushed tail never replaces the last validated frontier.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_save.h"
#define SAVE_BUFFER_SECTORS 3584u
#define SAVE_BUFFER_HIGH 3072u
#define SAVE_BUFFER_SLOT 0x80000000u
#define SAVE_FROZEN_SLOT 0x40000000u
#define SAVE_SLOT_MASK (SAVE_BUFFER_SLOT|SAVE_FROZEN_SLOT)
struct dos_save_buffer {
    struct sha256_ctx prefix;
    uint32_t start,count,previous,hashed;
    struct sha256_ctx result;
    bool seal;
    uint8_t *data[SAVE_BUFFER_SECTORS/8u];
    uint32_t *lba[(SAVE_BUFFER_SECTORS+1023u)/1024u];
};
_Static_assert(sizeof(struct dos_save_buffer)<=4096,"journal buffer head is one page");
static void *buffer_page(struct dos_save *s) {
    void *p=s->alloc ? s->alloc(s->memory) : fs_page_alloc();
    if (p) { memset(p,0,4096); s->buffer_pages++; }
    return p;
}
static void buffer_free_page(struct dos_save *s,void *p) {
    if (!p) return;
    if (s->release) s->release(s->memory,p); else fs_page_free(p);
    s->buffer_pages--;
}
static void buffer_release(struct dos_save *s,struct dos_save_buffer *b) {
    if (!b) return;
    for (unsigned i=0;i<SAVE_BUFFER_SECTORS/8u;i++) { buffer_free_page(s,b->data[i]); if (!(i%8u)) fs_service(); }
    for (unsigned i=0;i<(SAVE_BUFFER_SECTORS+1023u)/1024u;i++) buffer_free_page(s,b->lba[i]);
    buffer_free_page(s,b);
}
void dos_save_buffer_enable(struct dos_save *s) { if (s->append) s->buffering=true; }
bool dos_save_buffer_pressure(const struct dos_save *s) {
    unsigned pending=__atomic_load_n(&s->pending,__ATOMIC_ACQUIRE);
    unsigned need=__atomic_load_n(&s->admission_need,__ATOMIC_ACQUIRE);
    return s->buffering && (pending>=SAVE_BUFFER_HIGH || (pending && need && (need>SAVE_BUFFER_SECTORS-64u || pending>SAVE_BUFFER_SECTORS-64u-need)));
}
unsigned dos_save_frozen_sectors(const struct dos_save *s) { return s->frozen ? s->frozen->count : 0; }
static uint8_t *buffer_data(struct dos_save_buffer *b,unsigned i) { return b->data[i/8u]+i%8u*512u; }
static uint32_t buffer_lba(struct dos_save_buffer *b,unsigned i) { return b->lba[i/1024u][i%1024u]; }
static void save_digest(const struct sha256_ctx *hash, uint8_t digest[32])
{ struct sha256_ctx copy=*hash; sha256_final(&copy,digest); }
static void save_check(uint8_t *block)
{ sha256(block,480,block+480); }
static bool save_valid(const uint8_t *block)
{ uint8_t hash[32]; sha256(block,480,hash); return !memcmp(hash,block+480,32); }
static void save_header(uint8_t header[512],const struct dos_save_identity *id,uint32_t sectors)
{
    memset(header,0,512); memcpy(header,"CSAVE01",8); fs_wr32(header+8,1); fs_wr32(header+12,id->game);
    fs_wr32(header+16,id->kernel); fs_wr32(header+20,sectors);
    memcpy(header+24,"DFV2-FAT16-1",12); memcpy(header+64,id->base,65); save_check(header);
}
struct save_frontier {
    struct sha256_ctx hash;
    uint32_t committed;
    bool sealed, data;
};
/* The same commit-chain validator serves replay and the read-only empty
 * probe. The probe may stop at the first committed sector: written current
 * journals always win, regardless of any subsequent torn tail. */
static int save_scan(const struct dos_save_io *io,uint32_t sectors,const uint8_t header[512],
                     uint32_t size,struct save_frontier *frontier,bool probe)
{
    uint8_t block[512],data[512];
    int e=io->read(io->arg,0,block,512); if (e) return e;
    if (memcmp(header,block,512)) return DOS_SAVE_MISMATCH;
    struct sha256_ctx hash; sha256_init(&hash); sha256_update(&hash,header,512);
    bool data_seen=false;
    for (uint32_t at=512;at<=size-512u;) {
        e=io->read(io->arg,at,block,512); if (e) return e;
        if (!save_valid(block) || fs_rd32(block+8)!=at) break;
        if (!memcmp(block,"CSDAT01",8)) {
            if (size-at<1024 || fs_rd32(block+12)>=sectors) break;
            e=io->read(io->arg,at+512,data,512); if (e) return e;
            uint8_t digest[32]; sha256(data,512,digest);
            if (memcmp(digest,block+32,32)) break;
            sha256_update(&hash,block,512); sha256_update(&hash,data,512); at+=1024;
            data_seen=true;
        } else if (!memcmp(block,"CSCOM01",8)) {
            uint8_t digest[32]; save_digest(&hash,digest);
            if (fs_rd32(block+12)!=frontier->committed || fs_rd32(block+16)>1 || memcmp(digest,block+32,32)) break;
            sha256_update(&hash,block,512); at+=512;
            frontier->hash=hash; frontier->committed=at;
            frontier->sealed=fs_rd32(block+16)!=0; frontier->data=data_seen;
            if (probe && data_seen) return 0;
        } else break;
        fs_service();
    }
    return frontier->committed ? 0 : DOS_SAVE_MISMATCH;
}
int dos_save_has_data(const struct dos_save_io *io,const struct dos_save_identity *id,uint32_t size,bool *has_data)
{
    *has_data=true; /* Refusal/corruption must never qualify a journal as empty. */
    if (size<1024 || id->kernel>2) return DOS_SAVE_MISMATCH;
    uint8_t header[512]; int e=io->read(io->arg,0,header,512); if (e) return e;
    uint32_t sectors=fs_rd32(header+20);
    if (sectors<DOS_SAVE_SECTORS || sectors>DOS_SAVE_MAX_SECTORS ||
        size>(id->game==DOS_SAVE_DESKTOP ? sectors*1024u : DOS_SAVE_QUOTA)) return DOS_SAVE_MISMATCH;
    save_header(header,id,sectors);
    struct save_frontier frontier={0};
    e=save_scan(io,sectors,header,size,&frontier,true);
    if (!e) *has_data=frontier.data;
    return e;
}
static int save_failed(struct dos_save *s,int e)
{
    /* Space can be freed without replacing the media. Keep an immutable
     * batch/frontier available for retry instead of revoking the session. */
    if (e==-FS_ENOSPC) { s->full=true; return e; }
    if (!fs_error_device(e)) return e;
    s->failed=true; s->readonly=true;
    return e;
}
static int save_io(struct dos_save *s,uint32_t offset,void *data,unsigned bytes,bool write)
{
    int e=write ? s->io.write(s->io.arg,offset,data,bytes) : s->io.read(s->io.arg,offset,data,bytes);
    if (e && write) return save_failed(s,e);
    if (!e && write) s->full=false;
    return e;
}
/* Subtraction checks keep malformed BPB/MBR values from wrapping sector
 * arithmetic. */
int dos_save_base_layout(int (*read)(void *,uint32_t,uint32_t,void *),void *ctx,
                         uint32_t stored,uint8_t *b,uint32_t *start_out,uint32_t *total_out)
{
    if (!stored || stored>DOS_SAVE_MAX_SECTORS) return -FS_EINVAL;
    int e=read(ctx,0,1,b); if (e) return e;
    if (fs_rd16(b+510)!=0xaa55) return -FS_EINVAL;
    uint32_t start=0, count=0;
    if (fs_rd16(b+11)!=512) {
        for (unsigned i=0;i<4;i++) {
            const uint8_t *p=b+446+i*16;
            if (!p[4] && !p[0] && !fs_rd32(p+8) && !fs_rd32(p+12)) continue;
            if (start || (p[0]!=0 && p[0]!=0x80) ||
                (p[4]!=4 && p[4]!=6 && p[4]!=0x0e)) return -FS_EINVAL;
            start=fs_rd32(p+8); count=fs_rd32(p+12);
            if (!start || start>=stored || start>=DOS_SAVE_MAX_SECTORS ||
                !count || count>DOS_SAVE_MAX_SECTORS-start) return -FS_EINVAL;
        }
        if (!start) return -FS_EINVAL;
        e=read(ctx,start,1,b); if (e) return e;
    }
    uint32_t total=fs_rd16(b+19);
    if (!total) total=fs_rd32(b+32);
    if (fs_rd16(b+510)!=0xaa55 || fs_rd16(b+11)!=512 || !total ||
        total>DOS_SAVE_MAX_SECTORS-start || (count && total!=count) ||
        stored>start+total) return -FS_EINVAL;
    *start_out=start; *total_out=total; return 0;
}
static uint32_t *save_slot(struct dos_save *s,uint32_t lba,bool create)
{
    FS_WORK(FS_WORK_INDEX,true,1);
    if (lba>=s->sectors) return 0;
    unsigned page=lba/1024u;
    if (!s->index[page] && create) {
        s->index[page]=s->alloc ? s->alloc(s->memory) : fs_page_alloc();
        if (s->index[page]) { memset(s->index[page],0,4096); s->index_pages++; }
    }
    return s->index[page] ? s->index[page]+lba%1024u : 0;
}
void dos_save_release(struct dos_save *s)
{
    buffer_release(s,s->buffer); buffer_release(s,s->frozen);
    s->buffer=s->frozen=0; s->writing=false; s->held_sectors=0;
    for (unsigned i=0;i<DOS_SAVE_MAX_SECTORS/1024u;i++) if (s->index[i]) {
        if (s->release) s->release(s->memory,s->index[i]); else fs_page_free(s->index[i]);
        s->index[i]=0; s->index_pages--; fs_service();
    }
}
/* Generate the existing CSDAT01 wire records, coalescing only uncommitted
 * versions. An interrupted append retries the identical immutable batch at
 * the same offsets. No committed sector or hash prefix is rewritten. */
static void buffer_read(void *arg,uint32_t at,void *out,unsigned n) {
    struct dos_save_buffer *b=arg;
    while (n) {
        unsigned block=at/512u,offset=at%512u,step=512u-offset;
        if (step>n) step=n;
        uint8_t header[512]={0}; const uint8_t *source=header;
        if (block<b->count*2u) {
            unsigned i=block/2u;
            if (block&1) source=buffer_data(b,i);
            else {
                FS_WORK(FS_WORK_SAVE_HEADER,true,1);
                memcpy(header,"CSDAT01",8); fs_wr32(header+8,b->start+i*1024u);
                fs_wr32(header+12,buffer_lba(b,i)); sha256(buffer_data(b,i),512,header+32); save_check(header);
                FS_WORK(FS_WORK_SAVE_HASH,true,512+480);
                /* The normal appender visits headers in order. Hash each
                 * immutable record here instead of regenerating it later.
                 * Repeated/partial/out-of-order reads cannot double hash;
                 * writeback fills any missing prefix after append. */
                if (i==b->hashed) {
                    sha256_update(&b->result,header,512);
                    sha256_update(&b->result,buffer_data(b,i),512);
                    b->hashed++;
                    FS_WORK(FS_WORK_SAVE_HASH,true,1024);
                }
            }
        }
        memcpy(out,source+offset,step); out=(uint8_t *)out+step; at+=step; n-=step;
    }
}
/* Freeze only under the private FAT writer turn, after mirror repair. The
 * marker is reserved now so newer records never reuse its offset. A failed
 * attempt keeps this same batch, prefix and marker for byte-identical retry. */
int dos_save_freeze(struct dos_save *s,bool seal) {
    if (!s->buffering) return -FS_EINVAL;
    if (s->failed) return -FS_EIO;
    if (s->writing) return -FS_EAGAIN;
    if (s->closing && s->close_records && !seal) return -FS_EBUSY;
    if (!s->frozen) {
        if (!s->pending && s->committed && (!seal || s->sealed)) return 0;
        if (s->end>s->quota-512u) return save_failed(s,-FS_ENOSPC);
        struct dos_save_buffer *b=s->buffer;
        if (!b) { b=buffer_page(s); if (!b) return -FS_ENOMEM; b->start=s->end; }
        if (s->closing) {
            if (!s->close_markers || s->end>s->close_end-512u) {
                if (!s->buffer) buffer_release(s,b);
                return -FS_ENOSPC;
            }
            s->close_markers--;
        }
        b->prefix=s->hash; b->previous=s->committed; b->seal=seal;
        b->result=b->prefix; b->hashed=0;
        for (unsigned i=0;i<b->count;i++) {
            uint32_t *slot=save_slot(s,buffer_lba(b,i),false);
            *slot=SAVE_FROZEN_SLOT|i;
        }
        s->frozen=b; s->buffer=0; s->end+=512u;
    }
    s->writing=true; return 0;
}
/* No shared mutable journal fields are written here, including error flags.
 * The provider publishes all results when it reacquires its short gate. */
int dos_save_writeback(struct dos_save *s) {
    struct dos_save_buffer *b=s->frozen; if (!b) return 0;
    FS_WORK(FS_WORK_COMMIT_BEGIN,true,b->count);
    int e=0;
    if (b->count) e=s->append(s,b->start,b->count*1024u+512u,buffer_read,b);
    for (unsigned i=b->hashed;!e && i<b->count;i++) {
        uint8_t header[512]; buffer_read(b,i*1024u,header,512);
        fs_service();
    }
    struct sha256_ctx hash=b->result;
    uint8_t marker[512]={0}; memcpy(marker,"CSCOM01",8);
    uint32_t at=b->start+b->count*1024u;
    fs_wr32(marker+8,at); fs_wr32(marker+12,b->previous);
    fs_wr32(marker+16,b->seal ? 1u : 0u); save_digest(&hash,marker+32); save_check(marker);
    if (!e) e=s->io.flush(s->io.arg);
    if (!e) e=s->io.write(s->io.arg,at,marker,512);
    if (!e) e=s->io.flush(s->io.arg);
    if (!e) { sha256_update(&hash,marker,512); b->result=hash; }
    FS_WORK(FS_WORK_COMMIT_END,true,b->count);
    return e;
}
int dos_save_retire(struct dos_save *s,int e) {
    struct dos_save_buffer *b=s->frozen;
    if (!e && b) {
        for (unsigned i=0;i<b->count;i++) {
            uint32_t *slot=save_slot(s,buffer_lba(b,i),false);
            if (*slot==(SAVE_FROZEN_SLOT|i)) *slot=b->start+i*1024u+512u;
        }
        s->hash=b->result; s->committed=b->start+b->count*1024u+512u;
        __atomic_sub_fetch(&s->pending,b->count,__ATOMIC_RELEASE);
        s->committed_sectors+=b->count;
        if (b->count) {
            __atomic_add_fetch(&s->progress,1,__ATOMIC_RELEASE);
            if (s->progressed) s->progressed(s->progress_arg);
        }
        s->sealed=b->seal && !s->buffer;
        s->full=(uint64_t)s->end+2048u+(uint64_t)s->close_sectors*1024u>s->quota;
        s->frozen=0; buffer_release(s,b);
    }
    s->writing=false;
    return e ? save_failed(s,e) : 0;
}
static int save_commit(struct dos_save *s,bool seal)
{
    if (s->failed) return -FS_EIO;
    if (s->closing && s->close_records && !seal) return -FS_EBUSY;
    if (!s->pending && s->committed && (!seal || s->sealed)) return 0;
    if (s->end>s->quota-512u) return save_failed(s,-FS_ENOSPC);
    if (s->closing && (!s->close_markers || s->end>s->close_end-512u)) return -FS_ENOSPC;
    /* Both barriers matter: a valid marker cannot precede its data. */
    int e=s->io.flush(s->io.arg);
    uint8_t block[512]={0}; memcpy(block,"CSCOM01",8);
    fs_wr32(block+8,s->end); fs_wr32(block+12,s->committed);
    fs_wr32(block+16,seal ? 1u : 0u); save_digest(&s->hash,block+32); save_check(block);
    if (!e) e=save_io(s,s->end,block,sizeof(block),true);
    if (!e) e=s->io.flush(s->io.arg);
    if (e) return save_failed(s,e);
    sha256_update(&s->hash,block,sizeof(block));
    if (s->closing) s->close_markers--;
    s->end+=512; s->committed=s->end;
    s->committed_sectors+=s->pending;
    bool advanced=s->pending!=0;
    if (advanced) __atomic_add_fetch(&s->progress,1,__ATOMIC_RELEASE);
    __atomic_store_n(&s->pending,0,__ATOMIC_RELEASE); s->sealed=seal;
    s->full=(uint64_t)s->end+2048u+(uint64_t)s->close_sectors*1024u>s->quota;
    if (advanced && s->progressed) s->progressed(s->progress_arg);
    return 0;
}
/* A journal owns a complete durable operation, including both barriers.
 * Preserve task identity and VM cancellation, but never inherit a DOS
 * caller's nearly exhausted two-second admission deadline. An existing
 * storage scope already owns the whole operation's remaining budget. */
static void save_request_enter(struct fs_request_scope *scope,struct vfs_request *request)
{
    const struct vfs_request *caller=fs_request_current();
    if (caller) {
        *request=*caller;
        if (!caller->storage) request->deadline=request->now(request->arg)+DOS_SAVE_IO_BUDGET_US;
        request->deadline_at=0;
        request->storage=true;
    }
    fs_request_enter(scope,caller ? request : 0);
}
int dos_save_commit(struct dos_save *s,bool seal)
{
    struct fs_request_scope scope; struct vfs_request request;
    save_request_enter(&scope,&request);
    int e=0;
    if (!s->buffering) e=save_commit(s,seal);
    else do {
        e=dos_save_freeze(s,seal);
        if (e || !s->frozen) break;
        e=dos_save_retire(s,dos_save_writeback(s));
        /* A retained unsealed attempt must finish unchanged before a seal. */
    } while (!e && (s->pending || (seal && !s->sealed)));
    fs_request_leave(&scope); return e;
}
int dos_save_open(struct dos_save *s,const struct dos_save_io *io,
                  const struct dos_save_identity *id,uint32_t size)
{
    if (s->buffer || s->frozen || s->writing) return -FS_EBUSY;
    for (unsigned i=0;i<DOS_SAVE_MAX_SECTORS/1024u;i++) if (s->index[i]) return -FS_EBUSY;
    /* Buffering belongs to the current backing provider. Reopening a
     * released object must not retain another provider's append callback. */
    s->buffering=false; s->append=0; s->reserve=0; s->capacity_end=0; s->admission_need=s->close_sectors=s->held_sectors=0;
    s->closing=s->close_records=false; s->close_end=s->close_markers=0;
    s->io=*io; s->end=s->committed=s->rows=s->pending=s->recovered_bytes=0;
    s->progress=s->committed_sectors=0;
    s->progressed=0; s->progress_arg=0;
    s->index_pages=0;
    s->readonly=s->failed=s->sealed=s->full=false;
    if (!s->sectors) s->sectors=DOS_SAVE_SECTORS;
    if (s->sectors<DOS_SAVE_SECTORS || s->sectors>DOS_SAVE_MAX_SECTORS) return -FS_EINVAL;
    /* fx-dosc's one 1 KiB record per private-disk sector (Base: exactly
     * DOS_SAVE_DESKTOP_QUOTA). */
    uint32_t bound=id->game==DOS_SAVE_DESKTOP ? s->sectors*1024u : DOS_SAVE_QUOTA;
    if (!s->quota) s->quota=bound;
    if (s->quota<2048 || s->quota>bound || id->kernel>2) return -FS_EINVAL;
    uint8_t header[512],block[512];
    save_header(header,id,s->sectors);
    sha256_init(&s->hash);
    if (!size) {
        int e=save_io(s,0,header,512,true); if (e) return e;
        sha256_update(&s->hash,header,512); s->end=512;
        return dos_save_commit(s,true);
    }
    if (size<1024 || size>s->quota) return DOS_SAVE_MISMATCH;
    /* Validate the complete chain first. No tentative index is published. */
    struct save_frontier frontier={0};
    int e=save_scan(io,s->sectors,header,size,&frontier,false); if (e) return e;
    s->hash=frontier.hash; s->end=s->committed=frontier.committed; s->sealed=frontier.sealed;
    s->recovered_bytes=size-s->committed;
    /* Replay only records covered by a validated commit. */
    for (uint32_t at=512;at<s->committed;) {
        e=save_io(s,at,block,512,false); if (e) goto fail;
        if (!memcmp(block,"CSDAT01",8)) {
            uint32_t *slot=save_slot(s,fs_rd32(block+12),true);
            if (!slot) { e=-FS_ENOMEM; goto fail; }
            if (!*slot) s->rows++;
            *slot=at+512; at+=1024;
        } else at+=512;
        fs_service();
    }
    /* Resize only after validation/replay succeeded. Keep the committed prefix. */
    if (size!=s->committed) { e=s->io.resize(s->io.arg,s->committed); if (e) goto fail; }
    return 0;
fail:
    dos_save_release(s); return e;
}
bool dos_save_present(const struct dos_save *s,uint32_t lba)
{
    if (lba>=s->sectors) return false;
    const uint32_t *page=s->index[lba/1024u];
    return page && page[lba%1024u];
}
int dos_save_read(struct dos_save *s,uint32_t lba,void *data)
{
    if (lba>=s->sectors) return -FS_EINVAL;
    uint32_t *slot=save_slot(s,lba,false);
    if (slot && (*slot&SAVE_SLOT_MASK)) {
        struct dos_save_buffer *b=(*slot&SAVE_BUFFER_SLOT) ? s->buffer : s->frozen;
        memcpy(data,buffer_data(b,*slot&~SAVE_SLOT_MASK),512); return 0;
    }
    return slot && *slot ? save_io(s,*slot,data,512,false) : -FS_ENOENT;
}
int dos_save_begin_close(struct dos_save *s) {
    if (s->closing) return 0;
    if (s->held_sectors) return -FS_EBUSY;
    /* Ordinary admission has already promised these bytes. A frozen batch
     * owns its marker in end; no retry may reserve or consume it again. */
    bool initial=s->buffering ? (s->buffer && s->buffer->count) || (!s->committed && !s->frozen) :
        s->pending!=0 || !s->committed;
    unsigned markers=initial ? 2u : 1u;
    uint64_t end=(uint64_t)s->end+(uint64_t)s->close_sectors*1024u+(uint64_t)markers*512u;
    if (end>s->quota) return -FS_ENOSPC;
    s->close_end=(uint32_t)end; s->close_markers=markers; s->close_records=false; s->closing=true;
    return 0;
}
static bool active_marker(const struct dos_save *s) {
    return s->buffering ? (s->buffer && s->buffer->count) || (!s->committed && !s->frozen) :
        s->pending!=0 || !s->committed;
}
/* Frozen records and their marker already belong to end. An active batch
 * owns one marker; each future credited record can require another drain.
 * Freezing transfers the active marker into end without renewing it. The
 * final seal also covers the clean flags. Ordinary new records need an
 * active marker even when the journal currently has no active batch. */
static uint64_t promised_end(const struct dos_save *s,uint64_t held,unsigned ordinary) {
    unsigned active=active_marker(s) || ordinary ? 1u : 0u;
    return (uint64_t)s->end+(held+ordinary+s->close_sectors)*1024u+
        (held+active+1u)*512u;
}
static int reserve_held(struct dos_save *s,uint64_t need) {
    if (need>s->quota) return save_failed(s,-FS_ENOSPC);
    if (s->reserve && need>s->capacity_end) {
        uint32_t target=(uint32_t)((need+65535u)&~65535ull);
        if (target>s->quota) target=s->quota;
        int e=s->reserve(s,target);
        if (e==-FS_ENOSPC && target!=need) { target=(uint32_t)need; e=s->reserve(s,target); }
        if (e) return save_failed(s,e);
        s->capacity_end=target;
    }
    return 0;
}
int dos_save_hold(struct dos_save *s,unsigned *credit,unsigned sectors) {
    if (sectors>*credit) {
        if (s->readonly || s->closing) return -FS_EROFS;
        uint64_t held=(uint64_t)s->held_sectors+sectors-*credit;
        int e=reserve_held(s,promised_end(s,held,0));
        if (e) return e;
    }
    s->held_sectors-=*credit; s->held_sectors+=sectors; *credit=sectors;
    return 0;
}
int dos_save_admit_credit(struct dos_save *s,unsigned sectors,const unsigned *credit) {
    if (s->readonly) return -FS_EROFS;
    const struct vfs_request *r=fs_request_current();
    unsigned limit=r && r->storage ? SAVE_BUFFER_SECTORS : SAVE_BUFFER_SECTORS-64u;
    if (s->buffering && (sectors>limit || s->pending>limit-sectors)) {
        __atomic_store_n(&s->admission_need,sectors,__ATOMIC_RELEASE);
        FS_WORK(FS_WORK_CAPACITY,true,1); return -FS_EAGAIN;
    }
    if (s->closing) {
        /* Spend the fixed promise, rather than asking for two fresh future
         * markers after the initial commit has already consumed one. */
        uint64_t need=(uint64_t)s->end+(uint64_t)s->close_sectors*1024u+
            (uint64_t)s->close_markers*512u;
        return sectors>s->close_sectors || need>s->close_end ? -FS_ENOSPC : 0;
    }
    unsigned ordinary=credit && *credit>=sectors ? 0 : sectors-(credit ? *credit : 0);
    uint64_t need=promised_end(s,s->held_sectors,ordinary);
    int e=reserve_held(s,need); if (e) return e;
    __atomic_store_n(&s->admission_need,0,__ATOMIC_RELEASE);
    s->full=false; return 0;
}
int dos_save_admit(struct dos_save *s,unsigned sectors) { return dos_save_admit_credit(s,sectors,0); }
static int save_write(struct dos_save *s,uint32_t lba,const void *data,unsigned *credit)
{
    if (lba>=s->sectors) return -FS_EINVAL;
    if (s->readonly) return -FS_EROFS;
    uint32_t *previous=save_slot(s,lba,false);
    if (s->buffering && previous && (*previous&SAVE_BUFFER_SLOT)) {
        memcpy(buffer_data(s->buffer,*previous&~SAVE_BUFFER_SLOT),data,512); return 0;
    }
    /* Reserve a data commit and the orderly-close seal. Quota rejection
     * issues no data write and can never prevent sealing a full session. */
    int admission=dos_save_admit_credit(s,1,credit); if (admission) return admission;
    uint32_t *slot=save_slot(s,lba,true); if (!slot) return -FS_ENOMEM;
    if (s->buffering) {
        if (!s->buffer) {
            s->buffer=buffer_page(s); if (!s->buffer) return -FS_ENOMEM;
            s->buffer->start=s->end;
        }
        struct dos_save_buffer *b=s->buffer; unsigned i=b->count;
        /* Keep repair capacity even if a large truncate/gap write exhausts
         * this request's ordinary capacity halfway through a publication. */
        const struct vfs_request *r=fs_request_current();
        unsigned limit=r && r->storage ? SAVE_BUFFER_SECTORS : SAVE_BUFFER_SECTORS-64u;
        if (s->pending>=limit) {
            FS_WORK(FS_WORK_CAPACITY,true,1);
            return -FS_EAGAIN;
        }
        if (!b->data[i/8u]) b->data[i/8u]=buffer_page(s);
        if (!b->lba[i/1024u]) b->lba[i/1024u]=buffer_page(s);
        if (!b->data[i/8u] || !b->lba[i/1024u]) return -FS_ENOMEM;
        memcpy(buffer_data(b,i),data,512); b->lba[i/1024u][i%1024u]=lba;
        if (!*slot) s->rows++;
        *slot=SAVE_BUFFER_SLOT|i; b->count++; s->end+=1024; __atomic_add_fetch(&s->pending,1,__ATOMIC_RELEASE); s->sealed=false;
        if (credit && *credit) { (*credit)--; s->held_sectors--; }
        if (s->closing) { s->close_sectors--; s->close_records=true; }
        return 0;
    }
    uint8_t block[512]={0}; memcpy(block,"CSDAT01",8);
    fs_wr32(block+8,s->end); fs_wr32(block+12,lba); sha256(data,512,block+32); save_check(block);
    int e=save_io(s,s->end,block,512,true);
    if (!e) e=save_io(s,s->end+512,(void *)data,512,true);
    if (e) return e;
    sha256_update(&s->hash,block,512); sha256_update(&s->hash,data,512);
    if (!*slot) s->rows++;
    *slot=s->end+512; s->end+=1024; s->pending++; s->sealed=false;
    if (credit && *credit) { (*credit)--; s->held_sectors--; }
    if (s->closing) { s->close_sectors--; s->close_records=true; }
    return 0;
}
int dos_save_write_credit(struct dos_save *s,uint32_t lba,const void *data,unsigned *credit)
{
    if (s->buffering) return save_write(s,lba,data,credit); /* RAM admission, no durability wait */
    struct fs_request_scope scope; struct vfs_request request;
    save_request_enter(&scope,&request);
    int e=save_write(s,lba,data,credit);
    fs_request_leave(&scope); return e;
}

int dos_save_write(struct dos_save *s,uint32_t lba,const void *data) { return dos_save_write_credit(s,lba,data,0); }
