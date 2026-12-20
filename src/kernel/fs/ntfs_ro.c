/* Independent Ciuki NTFS read parser and write engine. Layout/behavior
 * references and decisions: docs/design/f4-acceptance.md (reads),
 * docs/validation/fx-bc-ntfsw.md and docs/validation/fx-ntfswrite.md
 * (writes). The only imported code is the LZNT1 chunk codec in
 * ntfs_lznt.inc (fx-ntfswrite round 2, ported from Linux v6.12.118
 * fs/ntfs3/lznt.c, GPL-2.0; its notice is in that file).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/ntfs_ro.h>
#include <ciuki/ntfs_rw.h>
#include <stdbool.h>

#define REC_MAX 4096u
#define INDEX_MAX 16384u
#define LIST_MAX 16384u
#define ATTR_MAX 256u
/* fx-usbstick round 2: a directory's index blocks are tracked in up to
 * VISITED_PAGES bitmap pages taken on demand and kept for the mount (32
 * pages: 1,048,576 index blocks, 4 GiB of $I30 at 4 KiB blocks), so a
 * directory lists whatever its size; the walk needs no entry cap (each block
 * is entered once, positions only advance). */
#define VISITED_PAGES 32u
#define BLOCK_MAX (VISITED_PAGES * 4096u * 8u)
#define ENTRY_MAX 65536u
#define DEPTH_MAX 16u
#define LOG_MAX (64u*1024u*1024u)
#define LOG_RECOVERY (-1001)
#define LOG_HIBERNATED (-1002)
#define REF_MASK UINT64_C(0x0000ffffffffffff)
#define SPARSE UINT64_MAX
#define IO (-NTFS_RO_EIO)
#define UNSUP (-NTFS_RO_EOPNOTSUPP)
#define TRY(x) do { int err_ = (x); if (err_) return err_; } while (0)

struct run { uint64_t vcn, lcn, length; };
/* Round 3: a stream holds RUN_INLINE runs inline; longer run lists continue
 * in 4 KiB pages taken on demand from the mount's page source and kept by
 * this stream slot until unmount, as is the page of a resident value. A
 * stream is never copied by value (stream_assign copies into the target's
 * own pages) and never lives on the stack.
 * fx-ntfswrite round 3: no run limit. The first RUN_NEAR pages (1,036 runs,
 * the former RUN_MAX of 1,024 and its rounding) are kept as before; further
 * pages ("far" pages, paged mounts only) hang from a directory of directory
 * pages (RUN_DIR page pointers each), so a run list grows with the memory
 * the page source grants: up to its budget (ntfs_ro_pages.budget, the
 * kernel's fs_ro_page_budget(), as directory snapshots) or, without one,
 * until it has no page left (ENOMEM). The classic workspace keeps its fixed
 * arena and refuses a stream past the near pages (EOPNOTSUPP, as before).
 * Far pages of every scratch stream go back to the page source at the next
 * public call (streams_settle). The same storage holds the engine's other
 * growable tables (records an operation created or must clean up), each
 * entry a triple. */
#define RUN_INLINE 16u
#define RUN_PAGE_RUNS (4096u/(uint32_t)sizeof(struct run))
#define RUN_NEAR 6u
#define RUN_DIR (4096u/(uint32_t)sizeof(void *))
struct stream {
    uint64_t size, initialized, coverage, allocated;
    uint32_t count, resident, present;
    uint16_t flags; uint8_t cunit;    /* attribute flags (resident ones too) and compression unit of the first extent */
    struct run inl[RUN_INLINE];
    struct run *page[RUN_NEAR];
    struct run ***far;                /* round 3: directory pages of the far run pages */
    uint32_t far_have;                /* far run pages held (their directories follow from it) */
    uint8_t *value;                   /* REC_MAX bytes, resident streams only */
};
#define UPCASE_BYTES 131072u
#define UPCASE_PAGES (UPCASE_BYTES/4096u)
#define HELD_MAX 448u /* fx-ntfswrite round 2: compression buffers and five more streams; round 3: five more streams, a record, two list chunks */
struct frame { uint64_t vcn; uint32_t pos, descended; };
#define ENTRY_MAX_BYTES 600u /* index entry: 16 + 66 + 255*2 = 592, rounded to 8, + subnode VCN */
#define SD_MAX 16384u
#define GROW_MAX 16u
/* fx-ntfswrite round 3: an attribute list is written up to Windows' own
 * limit, 256 KiB ("A file's attribute list has a hard limit of how large it
 * can grow", Microsoft, The Four Stages of NTFS File Growth, Part 2;
 * STATUS_FILE_SYSTEM_LIMITATION, KB 967351): EFBIG past it. Any size is
 * read. The list being built lives in LCHUNK pieces (the page source gives
 * nothing larger), entries never straddling two. */
#define LIST_LIMIT (256u*1024u)
#define LCHUNK 16384u
#define LCHUNKS (LIST_LIMIT/LCHUNK+2u)
#define LORDER (LIST_LIMIT/32u+256u)  /* entries: 32 bytes at least */
#define RW_RANGES 8u
/* fx-ntfswrite: the $I30 bitmap of the edited directory, up to 131,072
 * index blocks (512 MiB of $INDEX_ALLOCATION at 4 KiB blocks); was 4096
 * bytes (32,768 blocks). */
#define IXBITS_MAX 16384u
#define PENDING_MAX 16u
#define UNDO_RUNS 64u
#define GONE_MAX 4u
struct ixpos { uint64_t vcn; uint32_t pos; };
struct ntfs_ro {
    ntfs_ro_read_blocks read;
    void *opaque;
    uint64_t sectors, clusters, mft_lcn, mirror_lcn, root_ref;
    uint32_t sector, cluster, sector_shift, cluster_shift, record_size, index_size;
    bool mounted;
    bool read_failed; /* the device failed a read (blocks), not the format */
    struct stream mft, data, allocation, bitmap, alist;
    /* Round 3: buffers come from the page source (ntfs_ro_pages) or, for the
     * classic entry points, from the arena at the end of the workspace. */
    struct ntfs_ro_pages pages;
    uint8_t *arena; size_t arena_left;
    struct { void *p; uint32_t bytes; } held[HELD_MAX];
    uint32_t held_count;
    uint8_t *record, *extension, *list, *root, *index, *sector_buf;
    uint8_t *upcase[UPCASE_PAGES];
    uint8_t *visited[VISITED_PAGES]; /* index-block bitmap pages of the current walk */
    struct frame frames[DEPTH_MAX];
    struct ntfs_ro_entry entry;
    /* ---- write engine (fx-bc-ntfsw); zero-sized use when read-only ---- */
    ntfs_rw_write_blocks write;
    ntfs_rw_flush flush;
    bool writable, dirty_set, free_known;
    uint64_t now, volume_ref, free_clusters, data_hint, mft_zone_end;
    uint32_t mirror_records, pending_count;
    uint64_t pending[PENDING_MAX];     /* records whose index copies need sync */
    /* round 3: the valid data length (initialized size) an append reached
     * before a barrier made it durable (0: none), and whether clusters were
     * preallocated past the data; published and trimmed by pending_sync. */
    uint64_t pending_vdl[PENDING_MAX];
    uint8_t pending_prealloc[PENDING_MAX];
    bool exact;                        /* no preallocation (ntfs_rw_preallocate) */
    bool convert;                      /* round 3: a compression change (cw_commit keeps the write time) */
    struct stream lcnbmp, mftbmp;      /* $Bitmap data, $MFT:$Bitmap */
    struct stream ix_alloc, scratch;   /* $INDEX_ALLOCATION of the edited directory, temp */
    struct stream work, work2;         /* operation streams (never on the stack) */
    uint8_t *dirrec, *filerec, *auxrec, *tmp;
    uint8_t *block2, *staging, *io, bits[512];
    uint8_t *sd, *sd2, *rootsave;
    uint8_t promote[ENTRY_MAX_BYTES+8]; /* median entry of a split (staging is the store buffer) */
    uint8_t *left;                      /* left half of a split, stored last */
    /* attribute lists and extension records (fx-bc-ntfsw phase 2) */
    uint8_t *extrec, *oldrec, *listbuf, *oldlist;
    uint8_t *verrec; uint64_t verref;   /* round 3: the record lentry_live read last */
    uint8_t *mftext[2];                 /* $MFT extension extents being grown (mft_extend may run inside a spill) */
    struct stream liststream, oldliststream, mftw1, mftw2, freeacc, ix_bmp, movestream;
    /* fx-ntfswrite: extension records an index growth spilled its $I30
     * allocation or bitmap to (ix_nr_commit), freed by ix_grow when the
     * directory record that would list them is never stored. */
    uint64_t growrefs[GROW_MAX]; uint32_t grow_count; bool grow_overflow;
    /* fx-ntfswrite round 3: the records an operation wrote (newv: entry i's
     * vcn is the reference, newref_count entries), the attribute instances
     * its list cleanup removes (cleanv: vcn the record, lcn the attribute
     * name, length type | instance << 32 | mode << 48; cleanup.count
     * entries) and the records its journal allocated (undov, undo.recs
     * entries) are triples in streams: no limit (NEWREF_MAX, EXT_MAX and
     * UNDO_RECS were 8, 128 and 32). */
    struct stream newv, cleanv, undov, recv;
    uint32_t newref_count;
    struct { bool pending, free_list; uint32_t count; } cleanup;
    /* fx-ntfswrite round 3: the entries of a list being built (lraw, no
     * entry straddling two chunks), their sorted order (lorder: chunk << 16
     * | offset), both in LCHUNK chunks taken on demand and returned at the
     * end of the build beyond the first; lentry holds one entry the list
     * view assembles. */
    uint8_t *lraw[LCHUNKS], *lorder[(LORDER*4u+LCHUNK-1u)/LCHUNK];
    uint32_t lraw_n, lorder_n;
    uint8_t lentry[ENTRY_MAX_BYTES];
    /* the $I30 bitmap of the directory being edited, wherever it lives */
    uint8_t *ixbits;
    uint32_t ixbits_len, ixbits_kind; bool ixbits_dirty; uint64_t ixbits_dir;
    /* fx-ntfswrite: the record holding the $INDEX_ROOT of the directory in
     * dirrec when an attribute list moved it out of the base (0: the base),
     * that record (rootrec) and a buffer for its on-disk image (rootio). */
    uint64_t rootref;
    uint8_t *rootrec, *rootio;
    /* Review fixes 2: what a namespace operation allocated before its commit
     * point (clusters, MFT records), the file record as it was, and the
     * index entries it removed, so a failure undoes it (undo_rollback,
     * names_restore). While a journal is open, list cleanups wait. */
    struct { uint32_t state, runs, recs; bool overflow; uint64_t lcn[UNDO_RUNS], len[UNDO_RUNS]; } undo;
    uint8_t *undorec;
    uint32_t gone_count; bool gone_overflow;
    uint64_t gone_rec[GONE_MAX]; uint16_t gone_id[GONE_MAX]; /* where each removed FILE_NAME was (0: base) */
    bool keep_dirty;                    /* a failure left work for chkdsk: unmount keeps the dirty flag */
    uint64_t reserve;                   /* clusters a later step of the operation needs (names_reserve) */
    uint32_t root_stores;               /* directory records stored by ix_commit_root (ix_grow) */
    struct ixpos path[DEPTH_MAX];
    uint32_t depth;
    /* fx-ntfswrite round 2: compressed streams (LZNT1). One compression unit
     * uncompressed (cu_unc) and compressed (cu_cmp) in 16 KiB pieces, a
     * contiguous chunk buffer (cu_stage) and the compressor's hash table,
     * taken on first use; the unit ntfs_ro_pread last decompressed for file
     * cu_owner (cu_cached_*). A compressed write notes the clusters it
     * allocated (cnew: freed if its record is never stored) and the ones it
     * replaced (cfree: freed once the record is durable); cmerge and cunit
     * are scratch for one unit's runs. */
    uint8_t *cu_unc[4], *cu_cmp[4], *cu_stage; uint16_t *cu_hash;
    uint64_t cu_owner, cu_cached_owner, cu_cached_unit; bool cu_cached;
    struct stream cnew, cfree, cmerge, cunit;
    /* fx-ntfswrite round 2: $Secure:$SDS while a descriptor is entered, and
     * the index being edited ($I30 of a directory, $SII or $SDH of $Secure):
     * its attribute name and the one whose bitmap ixbits holds. */
    struct stream sds;
    const char *ixan, *ixbits_an;
    /* fx-ntfswrite round 3: far run pages held by every stream (against the
     * page source's budget); the data stream ntfs_ro_pread last built (rdata,
     * for file rd_ref) stays valid until a write operation changes the
     * volume (generation), so reading a file of many extents walks its
     * extension records once, not once per call. */
    uint32_t far_total;
    uint64_t generation, rd_ref, rd_generation; bool rd_valid;
    struct ntfs_ro_node rd_node;
    struct stream rdata;
};

static uint16_t u16(const uint8_t *p) { return p[0] | (uint16_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p+2) << 16; }
static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p+4) << 32; }
static void copy(void *d, const void *s, size_t n)
{ uint8_t *a=d; const uint8_t *b=s; while (n--) *a++=*b++; }
static void zero(void *d, size_t n) { uint8_t *p=d; while (n--) *p++=0; }
static bool equal(const void *a, const void *b, size_t n)
{ const uint8_t *p=a,*q=b; while (n--) if (*p++ != *q++) return false; return true; }
static bool power(uint32_t n) { return n && !(n & (n-1)); }
static uint32_t shift(uint32_t n) { uint32_t s=0; while (n > 1) { n >>= 1; s++; } return s; }
static bool range(uint64_t off, uint64_t len, uint64_t end)
{ return off <= end && len <= end-off; }

/* ---- round 3: memory ------------------------------------------------
 * Requests are 4 KiB pages, or INDEX_MAX/LIST_MAX/SD_MAX buffers (at most
 * 16 KiB, four pages). With a page source they come from it and return to it
 * at unmount; the classic entry points carve them from the workspace arena. */
static void *mem_take(struct ntfs_ro *v, uint32_t bytes)
{
    void *p=0;
    if (v->pages.alloc) {
        if (v->held_count==HELD_MAX) return 0;
        p=v->pages.alloc(v->pages.ctx,bytes);
        if (p) { v->held[v->held_count].p=p; v->held[v->held_count++].bytes=bytes; }
    } else {
        uint32_t need=(bytes+63u)&~63u;
        if (v->arena_left<need) return 0;
        p=v->arena; v->arena+=need; v->arena_left-=need;
    }
    if (p) { uint8_t *b=p; for (uint32_t i=0;i<bytes;i++) b[i]=0; }
    return p;
}
static void streams_release(struct ntfs_ro *v);
static void lchunks_release(struct ntfs_ro *v);
/* Every page and buffer of the mount goes back to the page source. */
static void mem_release_all(struct ntfs_ro *v)
{
    streams_release(v); lchunks_release(v);
    for (uint32_t i=v->held_count;i>0;i--)
        if (v->pages.release) v->pages.release(v->pages.ctx,v->held[i-1].p,v->held[i-1].bytes);
    v->held_count=0;
}
/* fx-ntfswrite round 3: a page outside the held table (far run pages, their
 * directories, list chunks), from a paged mount's source only, within its
 * budget for far pages; returned by far_put. */
static void *far_take(struct ntfs_ro *v, uint32_t bytes, bool budgeted)
{
    if (!v->pages.alloc) return 0;
    if (budgeted && v->pages.budget && v->far_total>=v->pages.budget(v->pages.ctx)) return 0;
    uint8_t *p=v->pages.alloc(v->pages.ctx,bytes);
    if (!p) return 0;
    for (uint32_t i=0;i<bytes;i++) p[i]=0;
    if (budgeted) v->far_total++;
    return p;
}
static void far_put(struct ntfs_ro *v, void *p, uint32_t bytes, bool budgeted)
{
    if (!p) return;
    if (v->pages.release) v->pages.release(v->pages.ctx,p,bytes);
    if (budgeted && v->far_total) v->far_total--;
}
/* The walk's index-block bitmap: bytes [0, bytes) zeroed, pages taken on
 * demand (ENOMEM when the page source has none). */
static int visited_prepare(struct ntfs_ro *v, uint64_t bytes)
{
    uint64_t pages=(bytes+4095u)/4096u;
    if (pages>VISITED_PAGES) return -NTFS_RO_EOPNOTSUPP;
    for (uint64_t k=0;k<pages;k++) {
        if (!v->visited[k] && !(v->visited[k]=mem_take(v,4096))) return -NTFS_RO_ENOMEM;
        zero(v->visited[k],4096);
    }
    return 0;
}
static uint8_t *visited_byte(const struct ntfs_ro *v, uint64_t i) { return &v->visited[i/4096u][i%4096u]; }
static uint16_t upc(const struct ntfs_ro *v, uint16_t c)
{ const uint8_t *p=v->upcase[c>>11]+((uint32_t)(c&2047u)<<1); return (uint16_t)(p[0]|p[1]<<8); }
static struct run *run_at(const struct stream *s, uint32_t i)
{
    if (i<RUN_INLINE) return (struct run *)&s->inl[i];
    i-=RUN_INLINE;
    uint32_t pg=i/RUN_PAGE_RUNS, k=i%RUN_PAGE_RUNS;
    if (pg<RUN_NEAR) return &s->page[pg][k];
    pg-=RUN_NEAR;
    return &s->far[pg/RUN_DIR][pg%RUN_DIR][k];
}
/* Room for count runs, pages taken on demand: the near pages from the
 * workspace's memory, far ones from the page source (ENOMEM when it has
 * none or its budget is spent; EOPNOTSUPP in the classic workspace). */
static int run_room(struct ntfs_ro *v, struct stream *s, uint32_t count)
{
    if (count<=RUN_INLINE) return 0;
    uint32_t need=(count-RUN_INLINE-1)/RUN_PAGE_RUNS+1;
    for (uint32_t k=0;k<need && k<RUN_NEAR;k++) if (!s->page[k] && !(s->page[k]=mem_take(v,4096))) return -NTFS_RO_ENOMEM;
    if (need<=RUN_NEAR) return 0;
    if (!v->pages.alloc) return -NTFS_RO_EOPNOTSUPP;
    uint32_t far=need-RUN_NEAR;
    if (far>RUN_DIR*RUN_DIR) return -NTFS_RO_ENOMEM;
    if (!s->far && !(s->far=far_take(v,4096,true))) return -NTFS_RO_ENOMEM;
    while (s->far_have<far) {
        uint32_t k=s->far_have; struct run *page=0;
        bool fresh=!s->far[k/RUN_DIR];
        if (fresh) s->far[k/RUN_DIR]=far_take(v,4096,true);
        if (s->far[k/RUN_DIR]) page=far_take(v,4096,true);
        if (!page) {
            /* Nothing is kept that holds no run page (no leak on ENOMEM). */
            if (fresh && s->far[k/RUN_DIR]) { far_put(v,s->far[k/RUN_DIR],4096,true); s->far[k/RUN_DIR]=0; }
            if (!s->far_have) { far_put(v,s->far,4096,true); s->far=0; }
            return -NTFS_RO_ENOMEM;
        }
        s->far[k/RUN_DIR][k%RUN_DIR]=page; s->far_have++;
    }
    return 0;
}
/* Far pages beyond those count runs need go back to the page source. */
static void run_trim(struct ntfs_ro *v, struct stream *s, uint32_t count)
{
    uint32_t keep=0;
    if (count>RUN_INLINE) { uint32_t need=(count-RUN_INLINE-1)/RUN_PAGE_RUNS+1; keep=need>RUN_NEAR ? need-RUN_NEAR : 0; }
    if (!s->far || keep>=s->far_have) return;
    while (s->far_have>keep) {
        uint32_t k=--s->far_have;
        far_put(v,s->far[k/RUN_DIR][k%RUN_DIR],4096,true); s->far[k/RUN_DIR][k%RUN_DIR]=0;
        if (!(k%RUN_DIR)) { far_put(v,s->far[k/RUN_DIR],4096,true); s->far[k/RUN_DIR]=0; }
    }
    if (!keep) { far_put(v,s->far,4096,true); s->far=0; }
}
static int run_push(struct ntfs_ro *v, struct stream *s, struct run r)
{
    int e=run_room(v,s,s->count+1); if (e) return e;
    *run_at(s,s->count++)=r; return 0;
}
/* Resets a stream, keeping its pages for reuse. */
static void stream_clear(struct stream *s)
{
    struct run *pages[RUN_NEAR], ***far=s->far; uint32_t far_have=s->far_have; uint8_t *value=s->value;
    for (uint32_t k=0;k<RUN_NEAR;k++) pages[k]=s->page[k];
    uint8_t *b=(uint8_t *)s; for (size_t i=0;i<sizeof(*s);i++) b[i]=0;
    for (uint32_t k=0;k<RUN_NEAR;k++) s->page[k]=pages[k];
    s->far=far; s->far_have=far_have; s->value=value;
}
/* Triples (records, cleanup items) in a stream used as a table. */
static int vec_set(struct ntfs_ro *v, struct stream *t, uint32_t i, uint64_t a, uint64_t b, uint64_t c)
{
    TRY(run_room(v,t,i+1));
    *run_at(t,i)=(struct run){a,b,c}; return 0;
}
static int stream_value(struct ntfs_ro *v, struct stream *s)
{ return s->value || (s->value=mem_take(v,REC_MAX)) ? 0 : -NTFS_RO_ENOMEM; }
/* dst becomes a copy of src in dst's own pages. */
static int stream_assign(struct ntfs_ro *v, struct stream *dst, const struct stream *src)
{
    if (dst==src) return 0;
    int e=run_room(v,dst,src->count); if (e) return e;
    if (src->resident && (e=stream_value(v,dst))) return e;
    dst->size=src->size; dst->initialized=src->initialized; dst->coverage=src->coverage; dst->allocated=src->allocated;
    dst->count=src->count; dst->resident=src->resident; dst->present=src->present; dst->flags=src->flags; dst->cunit=src->cunit;
    for (uint32_t i=0;i<src->count;i++) *run_at(dst,i)=*run_at(src,i);
    if (src->resident) { for (uint64_t i=0;i<src->size;i++) dst->value[i]=src->value[i]; }
    return 0;
}
/* fx-ntfswrite round 3: every stream of the mount. The first four outlive a
 * call ($MFT, $Bitmap, $MFT:$Bitmap and the read cache); the $I30 streams
 * may stay live with an edited index bitmap; the others are scratch. */
#define STREAMS 28u
#define STREAMS_KEPT 4u
#define STREAMS_INDEX 2u
static void streams_of(struct ntfs_ro *v, struct stream **o)
{
    struct stream *list[STREAMS]={&v->mft,&v->lcnbmp,&v->mftbmp,&v->rdata,&v->ix_alloc,&v->ix_bmp,
        &v->data,&v->allocation,&v->bitmap,&v->alist,&v->scratch,&v->work,&v->work2,&v->liststream,
        &v->oldliststream,&v->mftw1,&v->mftw2,&v->freeacc,&v->movestream,&v->cnew,&v->cfree,&v->cmerge,
        &v->cunit,&v->sds,&v->newv,&v->cleanv,&v->undov,&v->recv};
    for (uint32_t i=0;i<STREAMS;i++) o[i]=list[i];
}
/* At each public call: scratch streams are emptied and give their far
 * pages back; the others keep only what their runs need. */
static void streams_settle(struct ntfs_ro *v)
{
    struct stream *all[STREAMS]; streams_of(v,all);
    for (uint32_t i=0;i<STREAMS;i++) {
        if (i>=STREAMS_KEPT+STREAMS_INDEX) stream_clear(all[i]);
        run_trim(v,all[i],all[i]->count);
    }
}
static void streams_release(struct ntfs_ro *v)
{
    struct stream *all[STREAMS]; streams_of(v,all);
    for (uint32_t i=0;i<STREAMS;i++) run_trim(v,all[i],0);
}
/* Chunk i of a list-building pool: the first from the workspace (kept), the
 * others from the page source, returned when the build ends (lchunks_trim);
 * none past max or in the classic workspace (EOPNOTSUPP for the caller). */
static uint8_t *lchunk(struct ntfs_ro *v, uint8_t **pool, uint32_t *n, uint32_t max, uint32_t i)
{
    while (*n<=i) {
        if (*n>=max) return 0;
        uint8_t *c=*n ? far_take(v,LCHUNK,false) : mem_take(v,LCHUNK);
        if (!c) return 0;
        pool[(*n)++]=c;
    }
    return pool[i];
}
static void lchunks_trim(struct ntfs_ro *v)
{
    while (v->lraw_n>1) { v->lraw_n--; far_put(v,v->lraw[v->lraw_n],LCHUNK,false); v->lraw[v->lraw_n]=0; }
    while (v->lorder_n>1) { v->lorder_n--; far_put(v,v->lorder[v->lorder_n],LCHUNK,false); v->lorder[v->lorder_n]=0; }
}
static void lchunks_release(struct ntfs_ro *v) { lchunks_trim(v); }static int blocks(struct ntfs_ro *v, uint64_t lba, uint32_t n, void *buf)
{
    if (!n || !range(lba,n,v->sectors)) return IO;
    if (v->read(v->opaque,lba,n,buf)) { v->read_failed=true; return IO; }
    return 0;
}
static int disk_bytes(struct ntfs_ro *v, uint64_t off, uint8_t *buf, size_t n)
{
    if (!range(off,n,v->sectors << v->sector_shift)) return IO;
    while (n) {
        uint32_t within=(uint32_t)(off & (v->sector-1));
        uint32_t take=v->sector-within;
        if (take > n) take=(uint32_t)n;
        if (!within && take==v->sector) TRY(blocks(v,off >> v->sector_shift,1,buf));
        else {
            TRY(blocks(v,off >> v->sector_shift,1,v->sector_buf));
            copy(buf,v->sector_buf+within,take);
        }
        off+=take; buf+=take; n-=take;
    }
    return 0;
}
/* NTFS multi-sector transfer protection uses 512-byte strides even when
 * the device's logical sector is larger. All trailers are checked first. */
static int fixup(uint8_t *p, uint32_t size, const char *magic)
{
    if (!equal(p,magic,4) || size < 512 || size % 512) return IO;
    uint32_t off=u16(p+4), count=u16(p+6);
    uint32_t minimum=equal(magic,"FILE",4) ? 42 : equal(magic,"INDX",4) ? 40 : 30;
    if (count != size/512+1 || off < minimum || off & 1 || !range(off,count*2,512-2)) return IO;
    uint16_t mark=u16(p+off);
    if (!mark || mark==0xffff) return IO;
    for (uint32_t i=1;i<count;i++) if (u16(p+i*512-2)!=mark) return IO;
    for (uint32_t i=1;i<count;i++) copy(p+i*512-2,p+off+i*2,2);
    return 0;
}
static int record_header(struct ntfs_ro *v, uint8_t *p, uint64_t ref, bool check_seq)
{
    TRY(fixup(p,v->record_size,"FILE"));
    uint32_t used=u32(p+24), attrs=u16(p+20);
    if (!(u16(p+22)&1) || !u16(p+16) || used > v->record_size ||
        u32(p+28)!=v->record_size || attrs < 42 || attrs & 7 ||
        attrs < u16(p+4)+u16(p+6)*2u || !range(attrs,4,used)) return IO;
    if (check_seq && u16(p+16)!=(uint16_t)(ref >> 48)) return IO;
    if (u16(p+4)>=48 && u32(p+44)!=(uint32_t)(ref&REF_MASK)) return IO;
    return 0;
}
static int packed_read(struct ntfs_ro *v, const struct stream *s, uint64_t off, uint8_t *p, size_t n);
static const struct run *run_find(const struct stream *s, uint64_t vcn);
static int stream_read(struct ntfs_ro *v, const struct stream *s, uint64_t off,
                       void *buf, size_t n)
{
    uint8_t *p=buf;
    if (!s->present || !range(off,n,s->size)) return IO;
    if (s->resident) { copy(p,s->value+(size_t)off,n); return 0; }
    if (s->flags&1) return packed_read(v,s,off,p,n); /* fx-ntfswrite round 2: LZNT1 */
    while (n) {
        if (off >= s->initialized) { zero(p,n); return 0; }
        uint64_t vcn=off >> v->cluster_shift;
        const struct run *r=run_find(s,vcn); /* fx-ntfswrite round 3: binary search */
        if (!r) return IO;
        uint64_t within=off & (v->cluster-1);
        uint64_t available=((r->length-(vcn-r->vcn)) << v->cluster_shift)-within;
        if (available > s->initialized-off) available=s->initialized-off;
        size_t take=n; if (available < take) take=(size_t)available;
        if (!take) return IO;
        if (r->lcn==SPARSE) zero(p,take);
        else TRY(disk_bytes(v,((r->lcn+vcn-r->vcn) << v->cluster_shift)+within,p,take));
        off+=take; p+=take; n-=take;
    }
    return 0;
}
/* ---- fx-ntfswrite round 2: compressed streams (LZNT1) ----------------
 * A compressed $DATA is cut into compression units of 16 clusters (64 KiB
 * at 4 KiB clusters). Each unit is a hole (zeros), its data as is in all 16
 * clusters, or an LZNT1 stream of 4 KiB chunks in its first clusters
 * followed by a hole (libntfs-3g 2026.9.28 compress.c; Linux v6.12.118
 * fs/ntfs3/frecord.c ni_read_frame/ni_write_frame). A unit is handled in
 * 16 KiB pieces (the page source gives no larger buffer); an LZNT1 chunk
 * never crosses a 4 KiB boundary of the uncompressed unit, so only
 * compressed chunks that straddle two pieces are staged. */
#include "ntfs_lznt.inc"
#define CU_PIECE 16384u
#define CU_PIECES 4u /* 16 clusters of at most 4 KiB */
enum { CU_SPARSE, CU_RAW, CU_PACKED };
static uint8_t *cu_at(uint8_t *const *p, uint32_t off) { return p[off/CU_PIECE]+off%CU_PIECE; }
static void cu_get(uint8_t *const *p, uint32_t off, uint8_t *out, uint32_t n)
{
    while (n) {
        uint32_t take=CU_PIECE-off%CU_PIECE; if (take>n) take=n;
        copy(out,cu_at(p,off),take); off+=take; out+=take; n-=take;
    }
}
static void cu_put(uint8_t *const *p, uint32_t off, const uint8_t *in, uint32_t n)
{
    while (n) {
        uint32_t take=CU_PIECE-off%CU_PIECE; if (take>n) take=n;
        copy(cu_at(p,off),in,take); off+=take; in+=take; n-=take;
    }
}
static void cu_zero(uint8_t *const *p, uint32_t off, uint32_t n)
{
    while (n) {
        uint32_t take=CU_PIECE-off%CU_PIECE; if (take>n) take=n;
        zero(cu_at(p,off),take); off+=take; n-=take;
    }
}
static bool cu_is_zero(uint8_t *const *p, uint32_t n)
{
    for (uint32_t off=0;off<n;off++) if (*cu_at(p,off)) return false;
    return true;
}
/* The unit buffers, taken on first use (the hash table only for writes). */
static int cu_buffers(struct ntfs_ro *v, bool compress)
{
    uint32_t pieces=((v->cluster<<4)+CU_PIECE-1)/CU_PIECE;
    if (pieces>CU_PIECES) return UNSUP;
    for (uint32_t k=0;k<pieces;k++) {
        if (!v->cu_unc[k] && !(v->cu_unc[k]=mem_take(v,CU_PIECE))) return -NTFS_RO_ENOMEM;
        if (!v->cu_cmp[k] && !(v->cu_cmp[k]=mem_take(v,CU_PIECE))) return -NTFS_RO_ENOMEM;
    }
    if (!v->cu_stage && !(v->cu_stage=mem_take(v,CU_PIECE))) return -NTFS_RO_ENOMEM;
    if (compress && !v->cu_hash && !(v->cu_hash=mem_take(v,4u*LZNT_CHUNK))) return -NTFS_RO_ENOMEM;
    return 0;
}
/* The index of the run holding VCN vcn (runs are in VCN order), or
 * UINT32_MAX. */
static uint32_t run_index(const struct stream *s, uint64_t vcn)
{
    uint32_t lo=0, hi=s->count;
    while (lo<hi) {
        uint32_t mid=lo+(hi-lo)/2; const struct run *r=run_at(s,mid);
        if (vcn<r->vcn) hi=mid;
        else if (vcn-r->vcn>=r->length) lo=mid+1;
        else return mid;
    }
    return UINT32_MAX;
}
static const struct run *run_find(const struct stream *s, uint64_t vcn)
{ uint32_t i=run_index(s,vcn); return i==UINT32_MAX ? 0 : run_at(s,i); }
/* Allocated bytes of s as they are on disk (holes read as zeros), whatever
 * its compression and initialized size; the range must be allocated. */
static int stream_raw(struct ntfs_ro *v, const struct stream *s, uint64_t off, uint8_t *p, uint32_t n)
{
    while (n) {
        const struct run *r=run_find(s,off >> v->cluster_shift);
        if (!r) return IO;
        uint64_t vcn=off >> v->cluster_shift, within=off & (v->cluster-1);
        uint64_t avail=((r->length-(vcn-r->vcn)) << v->cluster_shift)-within;
        uint32_t take=n<avail ? n : (uint32_t)avail;
        if (r->lcn==SPARSE) zero(p,take);
        else TRY(disk_bytes(v,((r->lcn+vcn-r->vcn) << v->cluster_shift)+within,p,take));
        off+=take; p+=take; n-=take;
    }
    return 0;
}
/* The layout of the unit at VCN uv (k clusters), as libntfs-3g 2026.9.28
 * compress.c reads it (ntfs_compressed_attr_pread: a unit whose first
 * cluster is a hole is sparse; ntfs_is_cb_compressed: a hole further on
 * makes it compressed) with Linux v6.12.118 fs/ntfs3/attrib.c
 * attr_is_frame_compressed's checks (real clusters after a hole are an
 * error; a unit the end of the allocation cuts short without a hole holds
 * its data as is). *real: its clusters before the first hole. */
static int cu_layout(const struct stream *s, uint64_t uv, uint32_t k, uint32_t *kind, uint32_t *real)
{
    uint32_t holes=0; *real=0; *kind=CU_SPARSE;
    for (uint64_t vcn=uv;vcn<uv+k && vcn<s->coverage;) {
        const struct run *r=run_find(s,vcn); if (!r) return IO;
        uint64_t n=r->vcn+r->length-vcn; if (n>uv+k-vcn) n=uv+k-vcn;
        if (r->lcn==SPARSE) { if (!*real) return 0; holes+=(uint32_t)n; }
        else { if (holes) return IO; *real+=(uint32_t)n; }
        vcn+=n;
    }
    if (*real) *kind=holes ? CU_PACKED : CU_RAW;
    return 0;
}
/* Decompresses the clen bytes in v->cu_cmp into the u bytes of v->cu_unc,
 * chunk by chunk as Linux decompress_lznt frames them: size 3 + the low 12
 * bits of the header, bit 15 set for an LZNT1 chunk, clear for 4096 bytes
 * as they are; a zero header or fewer than two bytes left ends the unit;
 * whatever a chunk does not fill reads as zeros. */
static int cu_unpack(struct ntfs_ro *v, uint32_t clen, uint32_t u)
{
    uint32_t pos=0;
    for (uint32_t k=0;k<u/LZNT_CHUNK;k++) {
        uint8_t *out=cu_at(v->cu_unc,k*LZNT_CHUNK); uint32_t got=0;
        if (pos+2<=clen) {
            uint8_t hb[2]; cu_get(v->cu_cmp,pos,hb,2);
            uint32_t hdr=u16(hb);
            if (!hdr) pos=clen;
            else {
                uint32_t use=3+(hdr&0xfffu);
                if (pos+use>clen) return IO;
                const uint8_t *c=cu_at(v->cu_cmp,pos);
                if (pos/CU_PIECE!=(pos+use-1)/CU_PIECE) { cu_get(v->cu_cmp,pos,v->cu_stage,use); c=v->cu_stage; }
                if (hdr&0x8000u) {
                    int32_t n=lznt_decompress_chunk(out,c+2,c+use);
                    if (n<0) return IO;
                    got=(uint32_t)n;
                } else {
                    if (use<2+LZNT_CHUNK) return IO;
                    copy(out,c+2,LZNT_CHUNK); got=LZNT_CHUNK;
                }
                pos+=use;
            }
        }
        zero(out+got,LZNT_CHUNK-got);
    }
    return 0;
}
/* Unit u of compressed stream s, uncompressed, into v->cu_unc: holes and
 * bytes past the initialized size read as zeros. */
static int cu_load(struct ntfs_ro *v, const struct stream *s, uint64_t u)
{
    uint32_t k=1u<<s->cunit, unit=v->cluster<<s->cunit, kind, real;
    uint64_t uv=u<<s->cunit, start=uv << v->cluster_shift;
    v->cu_cached=false;
    TRY(cu_layout(s,uv,k,&kind,&real));
    uint32_t have=real << v->cluster_shift;
    if (kind==CU_SPARSE || start>=s->initialized) { cu_zero(v->cu_unc,0,unit); return 0; }
    uint8_t **dst=kind==CU_RAW ? v->cu_unc : v->cu_cmp;
    for (uint32_t off=0;off<have;) {
        uint32_t take=CU_PIECE-off%CU_PIECE; if (take>have-off) take=have-off;
        TRY(stream_raw(v,s,start+off,cu_at(dst,off),take)); off+=take;
    }
    if (kind==CU_RAW) cu_zero(v->cu_unc,have,unit-have);
    else TRY(cu_unpack(v,have,unit));
    if (s->initialized-start<unit) cu_zero(v->cu_unc,(uint32_t)(s->initialized-start),unit-(uint32_t)(s->initialized-start));
    return 0;
}
/* Reads of a compressed stream; ntfs_ro_pread keeps its file's last unit
 * (cu_owner), every write operation forgets it (rw_enter). */
static int packed_read(struct ntfs_ro *v, const struct stream *s, uint64_t off, uint8_t *p, size_t n)
{
    if (s->cunit!=4 || v->cluster>4096) return UNSUP;
    TRY(cu_buffers(v,false));
    uint32_t unit=v->cluster<<s->cunit;
    while (n) {
        uint64_t u=off/unit; uint32_t within=(uint32_t)(off%unit), take=unit-within;
        if (take>n) take=(uint32_t)n;
        if (!v->cu_owner || !v->cu_cached || v->cu_cached_owner!=v->cu_owner || v->cu_cached_unit!=u) {
            TRY(cu_load(v,s,u));
            if (v->cu_owner) { v->cu_cached=true; v->cu_cached_owner=v->cu_owner; v->cu_cached_unit=u; }
        }
        cu_get(v->cu_unc,within,p,take);
        off+=take; p+=take; n-=take;
    }
    return 0;
}
static int record_read(struct ntfs_ro *v, uint64_t ref, uint8_t *p, bool check_seq)
{
    uint64_t number=ref & REF_MASK;
    if (number > UINT64_MAX/v->record_size) return IO;
    TRY(stream_read(v,&v->mft,number*v->record_size,p,v->record_size));
    return record_header(v,p,ref,check_seq);
}

/* Validate the whole attribute envelope before any value is interpreted. */
static int attribute(const uint8_t *p, uint32_t used, uint32_t off, const uint8_t **out)
{
    if (!range(off,4,used)) return IO;
    if (u32(p+off)==0xffffffff) { *out=0; return 0; }
    if (!range(off,24,used)) return IO;
    const uint8_t *a=p+off;
    uint32_t len=u32(a+4), head=a[8] ? 64 : 24;
    if (a[8]>1 || len<head || len&7 || !range(off,len,used)) return IO;
    uint32_t name=u16(a+10), names=a[9]*2u;
    if (names && (name<head || name&1 || !range(name,names,len))) return IO;
    if (a[8]) {
        uint32_t ro=u16(a+32);
        if (ro<head || ro>=len || (names && ro<name+names)) return IO;
    } else {
        uint32_t vo=u16(a+20), vl=u32(a+16);
        if (vo<head || !range(vo,vl,len) || (names && vo<name+names)) return IO;
    }
    *out=a; return 0;
}
static bool named(const uint8_t *a, const char *name)
{
    uint32_t i=0;
    while (name[i]) i++;
    if (i!=a[9]) return false;
    for (uint32_t j=0;j<i;j++) if (u16(a+u16(a+10)+j*2)!=(uint8_t)name[j]) return false;
    return true;
}
static int find_attr(const uint8_t *p, uint32_t type, const char *name,
                     uint16_t id, bool by_id, const uint8_t **found)
{
    uint32_t used=u32(p+24), off=u16(p+20); *found=0;
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(p,used,off,&a));
        if (!a) return 0;
        if (u32(a)==type && named(a,name) && (!by_id || u16(a+14)==id)) {
            if (*found) return IO;
            *found=a;
        }
        off+=u32(a+4);
    }
    return UNSUP;
}
static uint64_t packed(const uint8_t *p, uint32_t n)
{ uint64_t x=0; for (uint32_t i=0;i<n;i++) x |= (uint64_t)p[i] << (8*i); return x; }
static int segment(struct ntfs_ro *v, struct stream *s, const uint8_t *a)
{
    uint16_t flags=u16(a+12);
    /* fx-ntfswrite round 2: LZNT1 compression (method 1, ATTR_IS_COMPRESSED)
     * is read and written; other methods, encryption (0x4000) and reserved
     * bits are not (EOPNOTSUPP). Windows and libntfs-3g (attrib.c
     * ntfs_attr_add) flag a compressed file's resident $DATA, and a
     * compressed folder's $INDEX_ROOT, with 0x0001 too: on anything but
     * $DATA the flag only records the folder's state and is ignored. */
    if (flags & ~0x8001u) return UNSUP;
    if (u32(a)!=0x80) flags&=(uint16_t)~1u;
    if (!a[8]) {
        if (s->present || (flags&~1u)) return IO;
        s->size=s->initialized=u32(a+16); s->resident=s->present=1; s->flags=flags;
        if (s->size > REC_MAX) return UNSUP;
        TRY(stream_value(v,s));
        copy(s->value,a+u16(a+20),(size_t)s->size); return 0;
    }
    uint64_t first=u64(a+16), last=u64(a+24);
    /* ntfs-3g records c_unit=4 for ordinary sparse streams too; this is
     * not compression when ATTR_FLAG_COMPRESSED is clear. A compressed
     * stream uses units of 16 clusters of at most 4 KiB (Windows' limit;
     * Linux v6.12.118 fs/ntfs3 NTFS_LZNT_CUNIT and NTFS_LZNT_MAX_CLUSTER,
     * libntfs-3g MAX_COMPRESSION_CLUSTER_SIZE); the unit is read from the
     * first extent. */
    if (flags&1) { if (!first && (a[34]!=4 || v->cluster>4096)) return UNSUP; if (a[34] && a[34]!=4) return UNSUP; }
    else if (a[34] && (!(flags&0x8000) || a[34]!=4)) return UNSUP;
    if (s->resident || first!=s->coverage) return IO;
    if (!s->present) {
        if (first) return IO;
        s->size=u64(a+48); s->initialized=u64(a+56); s->allocated=u64(a+40); s->flags=flags; s->cunit=a[34];
        if (s->size>INT64_MAX || s->initialized>s->size || s->allocated & (v->cluster-1)) return IO;
        if (!(flags&0x8000) && s->size>s->allocated) return IO;
        s->present=1;
    }
    if (last==UINT64_MAX && !first && !s->size && !s->allocated) return 0;
    if (last<first || last>=((uint64_t)INT64_MAX >> v->cluster_shift)) return IO;
    uint32_t pos=u16(a+32), end=u32(a+4);
    uint64_t vcn=first, prev=0;
    bool terminated=false;
    while (pos<end) {
        uint8_t h=a[pos++]; if (!h) { terminated=true; break; }
        uint32_t ln=h&15, dn=h>>4;
        if (!ln || ln>8 || dn>8 || !range(pos,ln+dn,end)) return IO;
        /* Run lengths are signed (ntfs-3g ntfs_mapping_pairs_decompress,
         * Windows): a set top bit is a corrupt, negative length. */
        if (a[pos+ln-1]&0x80) return IO;
        uint64_t len=packed(a+pos,ln); pos+=ln;
        if (!len || !range(vcn,len,last+1)) return IO;
        uint64_t lcn=SPARSE;
        if (dn) {
            uint64_t delta=packed(a+pos,dn);
            if (a[pos+dn-1]&0x80) {
                if (dn<8) delta |= UINT64_MAX << (dn*8);
                uint64_t magnitude=~delta+1;
                if (magnitude>prev) return IO;
                lcn=prev-magnitude;
            } else {
                if (delta>UINT64_MAX-prev) return IO;
                lcn=prev+delta;
            }
            if (!range(lcn,len,v->clusters)) return IO;
            prev=lcn;
        } else if (!(flags&0x8001)) return IO; /* holes: sparse or compressed streams */
        pos+=dn;
        TRY(run_push(v,s,(struct run){vcn,lcn,len})); vcn+=len;
    }
    if (!terminated || vcn!=last+1) return IO;
    s->coverage=vcn;
    return 0;
}
static int finish_stream(struct ntfs_ro *v, const struct stream *s)
{
    if (!s->present) return -NTFS_RO_ENOENT;
    if (!s->resident && (s->coverage < ((s->size+v->cluster-1) >> v->cluster_shift) ||
        (s->coverage << v->cluster_shift)!=s->allocated)) return IO;
    return 0;
}

/* ---- fx-ntfswrite round 3: attribute lists of any size ---------------
 * A list is read through a view: a resident value in place, a non-resident
 * one through a window of LIST_MAX bytes refilled from its stream as the
 * entries are visited, so no list is too long to read (the former limit was
 * one 16 KiB buffer, about 500 extents). An entry (at most 26 + 255 * 2
 * bytes, rounded to 8) always lies wholly in the window. */
struct lview { const uint8_t *flat; const struct stream *s; uint8_t *win; uint64_t len, wbase; uint32_t wlen; };
static int lview_fill(struct ntfs_ro *v, struct lview *l, uint64_t off)
{
    uint64_t n=l->len-off; if (n>LIST_MAX) n=LIST_MAX;
    TRY(stream_read(v,l->s,off,l->win,(size_t)n));
    l->wbase=off; l->wlen=(uint32_t)n; return 0;
}
/* The validated entry at off; *out stays valid until the next call. */
static int lview_at(struct ntfs_ro *v, struct lview *l, uint64_t off, const uint8_t **out)
{
    if (!range(off,26,l->len)) return IO;
    const uint8_t *e;
    if (l->flat) e=l->flat+off;
    else {
        if (off<l->wbase || off+26>l->wbase+l->wlen) TRY(lview_fill(v,l,off));
        e=l->win+(off-l->wbase);
        uint32_t el=u16(e+4);
        if (el>=26 && range(off,el,l->len) && off+el>l->wbase+l->wlen) { TRY(lview_fill(v,l,off)); e=l->win; }
    }
    uint32_t el=u16(e+4), nl=e[6], no=e[7];
    if (el<26 || el&7 || !range(off,el,l->len) || (nl && (no<26 || !range(no,nl*2u,el)))) return IO;
    *out=e; return 0;
}
static bool lentry_named(const uint8_t *e, uint32_t type, const char *name)
{
    if (u32(e)!=type) return false;
    uint32_t nl=0; while (name[nl]) nl++;
    if (e[6]!=nl) return false;
    for (uint32_t i=0;i<nl;i++) if (u16(e+e[7]+i*2)!=(uint8_t)name[i]) return false;
    return true;
}
static int build_stream(struct ntfs_ro *v, uint64_t ref, uint32_t type,
                        const char *name, struct stream *s)
{
    stream_clear(s);
    TRY(record_read(v,ref,v->record,true));
    if (u64(v->record+32)) return IO; /* public nodes must be base records */
    const uint8_t *list;
    TRY(find_attr(v->record,0x20,"",0,false,&list));
    if (!list) {
        uint32_t off=u16(v->record+20), used=u32(v->record+24);
        for (uint32_t i=0;i<ATTR_MAX;i++) {
            const uint8_t *a; TRY(attribute(v->record,used,off,&a));
            if (!a) return finish_stream(v,s);
            if (u32(a)==type && named(a,name)) TRY(segment(v,s,a));
            off+=u32(a+4);
        }
        return UNSUP;
    }
    if (s==&v->alist) return UNSUP;
    stream_clear(&v->alist); TRY(segment(v,&v->alist,list));
    TRY(finish_stream(v,&v->alist));
    if (v->alist.initialized!=v->alist.size) return UNSUP;
    /* fx-ntfswrite round 3: the list is streamed, every extent counted (no
     * 512-entry or 128-extent limit); entries advance by at least 32 bytes. */
    struct lview l={0,&v->alist,v->list,v->alist.size,0,0};
    for (uint64_t off=0;off<l.len;) {
        const uint8_t *le; TRY(lview_at(v,&l,off,&le));
        uint32_t len=u16(le+4);
        if (lentry_named(le,type,name)) {
            uint64_t ext=u64(le+16), lowest=u64(le+8); uint16_t id=u16(le+24);
            uint8_t *p=v->extension;
            TRY(record_read(v,ext,p,true));
            if (ext==ref) { if (u64(p+32)) return IO; }
            else {
                if (u64(p+32)!=ref) return IO;
                const uint8_t *nested; TRY(find_attr(p,0x20,"",0,false,&nested));
                if (nested) return IO;
            }
            const uint8_t *a; TRY(find_attr(p,type,name,id,true,&a));
            if (!a || (a[8] ? u64(a+16) : 0)!=lowest) return IO;
            TRY(segment(v,s,a));
            /* $MFT extension records can live in a later extent described
             * by an earlier list entry. Grow the proved bootstrap prefix
             * before reading the next reference, never guessing an LCN. */
            if (!(ref&REF_MASK) && type==0x80 && !name[0]) TRY(stream_assign(v,&v->mft,s));
        }
        off+=len;
    }
    return finish_stream(v,s);
}

static void vdl_patch(const struct ntfs_ro *, uint64_t, struct stream *);
/* The node of ref; a file's $DATA is built into d. */
static int node_info_into(struct ntfs_ro *v, uint64_t ref, struct ntfs_ro_node *n, struct stream *d)
{
    TRY(record_read(v,ref,v->record,true));
    if (u64(v->record+32)) return IO;
    uint32_t off=u16(v->record+20), used=u32(v->record+24);
    bool directory=(u16(v->record+22)&2)!=0, ended=false;
    uint64_t created=0,accessed=0,written=0; uint32_t attributes=0;
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(v->record,used,off,&a));
        if (!a) { ended=true; break; }
        if (u32(a)==0xc0) return UNSUP;
        if (u32(a)==0x10) {
            if (a[8] || u32(a+16)<36) return IO;
            const uint8_t *info=a+u16(a+20);
            created=u64(info); written=u64(info+8); accessed=u64(info+24);
            uint32_t flags=u32(info+32); attributes=flags;
            /* fx-ntfswrite round 2: compressed files (0x800) are read.
             * fx-ntfsreparse (review L10): NTFS encrypts only $DATA, so a
             * folder with "Encrypt contents" (0x4000 on a directory: what
             * its new files inherit on Windows) is listed and entered. */
            if ((flags&0x400) || ((flags&0x4000) && !directory)) return UNSUP;
        }
        off+=u32(a+4);
    }
    if (!ended) return UNSUP;
    uint64_t size=0, allocated=0;
    if (!directory) {
        TRY(build_stream(v,ref,0x80,"",d)); size=d->size;
        if (v->writable) vdl_patch(v,ref,d); /* round 3: appends not yet published */
        /* fx-ntfswrite round 3: the size on disk Windows shows: a resident
         * value takes none, a compressed or sparse stream its real
         * clusters, any other its allocation. */
        if (!d->resident && (d->flags&0x8001)) {
            for (uint32_t i=0;i<d->count;i++) if (run_at(d,i)->lcn!=SPARSE) allocated+=run_at(d,i)->length << v->cluster_shift;
        } else if (!d->resident) allocated=d->allocated;
    }
    *n=(struct ntfs_ro_node){.reference=ref,.size=size,.directory=directory,.attributes=attributes,
        .create_time=created,.access_time=accessed,.write_time=written,.allocated=allocated}; return 0;
}
static int node_info(struct ntfs_ro *v, uint64_t ref, struct ntfs_ro_node *n) { return node_info_into(v,ref,n,&v->data); }
/* fx-ntfsreparse (review L9): what a name operation reports of an object
 * whose content is not opened (an EFS-encrypted file, a reparse point):
 * $STANDARD_INFORMATION's times and flags and the unnamed $DATA's size, the
 * base record only (as node_info_into), no stream content read. */
static int entry_info(struct ntfs_ro *v, uint64_t ref, struct ntfs_ro_node *n)
{
    TRY(record_read(v,ref,v->record,true));
    if (u64(v->record+32)) return IO;
    uint32_t off=u16(v->record+20), used=u32(v->record+24);
    bool directory=(u16(v->record+22)&2)!=0, info=false, sized=false;
    uint64_t created=0,accessed=0,written=0,size=0; uint32_t attributes=0;
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(v->record,used,off,&a));
        if (!a) break;
        if (u32(a)==0x10) {
            if (a[8] || u32(a+16)<36) return IO;
            const uint8_t *si=a+u16(a+20);
            created=u64(si); written=u64(si+8); accessed=u64(si+24); attributes=u32(si+32); info=true;
        }
        /* The size from the unnamed $DATA's header (its first extent when
         * non-resident), encrypted or not: its content is not read. */
        if (u32(a)==0x80 && !a[9] && !directory) {
            if (!a[8]) { size=u32(a+16); sized=true; }
            else if (!u64(a+16) && u32(a+4)>=56) { size=u64(a+48); sized=true; }
        }
        off+=u32(a+4);
    }
    if (!info) return IO;
    if (!directory && !sized) {
        /* $DATA described in an extension record (an attribute list). */
        int e=build_stream(v,ref,0x80,"",&v->scratch);
        if (!e) size=v->scratch.size;
        stream_clear(&v->scratch);
        if (e && e!=-NTFS_RO_ENOENT && e!=UNSUP) return e;
    }
    *n=(struct ntfs_ro_node){.reference=ref,.size=size,.directory=directory,.attributes=attributes,
        .create_time=created,.access_time=accessed,.write_time=written}; return 0;
}
/* fx-ntfswrite round 3: the public read calls go through a one-node cache:
 * the node and its $DATA run list (rdata) stay valid until a write
 * operation starts (generation). */
static int node_cached(struct ntfs_ro *v, uint64_t ref, struct ntfs_ro_node *n)
{
    if (v->rd_valid && v->rd_ref==ref && v->rd_generation==v->generation) { *n=v->rd_node; return 0; }
    v->rd_valid=false;
    TRY(node_info_into(v,ref,n,&v->rdata));
    v->rd_valid=true; v->rd_ref=ref; v->rd_generation=v->generation; v->rd_node=*n;
    return 0;
}

static int utf8_name(const uint8_t *p, uint32_t units, char *out)
{
    uint32_t j=0;
    for (uint32_t i=0;i<units;i++) {
        uint32_t c=u16(p+i*2);
        if (!c || c=='/' || c=='\\') return IO;
        if (c>=0xd800 && c<=0xdbff) {
            if (++i>=units) return IO;
            uint32_t lo=u16(p+i*2); if (lo<0xdc00 || lo>0xdfff) return IO;
            c=0x10000+((c-0xd800)<<10)+lo-0xdc00;
        } else if (c>=0xdc00 && c<=0xdfff) return IO;
        if (c<0x80) out[j++]=(char)c;
        else if (c<0x800) { out[j++]=(char)(0xc0|(c>>6)); out[j++]=(char)(0x80|(c&63)); }
        else if (c<0x10000) {
            out[j++]=(char)(0xe0|(c>>12)); out[j++]=(char)(0x80|((c>>6)&63)); out[j++]=(char)(0x80|(c&63));
        } else {
            out[j++]=(char)(0xf0|(c>>18)); out[j++]=(char)(0x80|((c>>12)&63));
            out[j++]=(char)(0x80|((c>>6)&63)); out[j++]=(char)(0x80|(c&63));
        }
    }
    out[j]=0; return 0;
}
static int component(const char *name, uint16_t *out, uint32_t *units)
{
    const uint8_t *p=(const uint8_t *)name; uint32_t n=0, bytes=0;
    while (*p) {
        if (++bytes>1020) return -NTFS_RO_ENAMETOOLONG;
        uint32_t c=*p++, need=0, min=0;
        if (c>=0xc2 && c<=0xdf) { c&=31; need=1; min=0x80; }
        else if (c>=0xe0 && c<=0xef) { c&=15; need=2; min=0x800; }
        else if (c>=0xf0 && c<=0xf4) { c&=7; need=3; min=0x10000; }
        else if (c>=0x80) return -NTFS_RO_EILSEQ;
        for (uint32_t i=0;i<need;i++) {
            if ((*p&0xc0)!=0x80) return -NTFS_RO_EILSEQ;
            c=(c<<6)|(*p++&63); bytes++;
        }
        if (c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return -NTFS_RO_EILSEQ;
        if (c==':') return UNSUP;
        if (c=='/' || c=='\\') return -NTFS_RO_EINVAL;
        if (n+(c>=0x10000 ? 2u : 1u)>255) return -NTFS_RO_ENAMETOOLONG;
        if (c>=0x10000) { c-=0x10000; out[n++]=(uint16_t)(0xd800+(c>>10)); out[n++]=(uint16_t)(0xdc00+(c&1023)); }
        else out[n++]=(uint16_t)c;
    }
    if (!n) return -NTFS_RO_EINVAL;
    *units=n; return 0;
}

static int index_header(const uint8_t *h, uint32_t bytes, uint32_t *start, uint32_t *end)
{
    if (bytes<16) return IO;
    *start=u32(h); *end=u32(h+4);
    if (*start<16 || *start&7 || *end<*start || *end&7 ||
        u32(h+8)>bytes || *end>u32(h+8) || u32(h+12)>1 || !range(*start,16,*end)) return IO;
    return 0;
}
static int directory_walk(struct ntfs_ro *v, uint64_t ref, ntfs_ro_emit emit, void *opaque)
{
    TRY(record_read(v,ref,v->record,true));
    if (!(u16(v->record+22)&2)) return -NTFS_RO_ENOTDIR;
    TRY(build_stream(v,ref,0x90,"$I30",&v->data));
    if (!v->data.resident || v->data.size<32 || v->data.size>REC_MAX) return IO;
    uint32_t root_size=(uint32_t)v->data.size;
    copy(v->root,v->data.value,root_size);
    if (u32(v->root)!=0x30 || u32(v->root+4)!=1 || u32(v->root+8)!=v->index_size) return IO;
    uint32_t unit=v->index_size<v->cluster ? 512 : v->cluster;
    if ((uint32_t)v->root[12]*unit!=v->index_size) return IO;
    int alloc=build_stream(v,ref,0xa0,"$I30",&v->allocation);
    int bitmap=build_stream(v,ref,0xb0,"$I30",&v->bitmap);
    if (alloc && alloc!=-NTFS_RO_ENOENT) return alloc;
    if (bitmap && bitmap!=-NTFS_RO_ENOENT) return bitmap;
    if (!!alloc!=!!bitmap || (v->root[28] && alloc)) return IO;
    uint64_t block_count=0;
    if (!alloc) {
        if (v->allocation.resident || v->allocation.size & (v->index_size-1)) return IO;
        block_count=v->allocation.size >> shift(v->index_size);
        if (block_count>BLOCK_MAX || v->bitmap.size>(BLOCK_MAX/8)) return UNSUP;
        /* fx-usbstick round 2: the $I30 bitmap may be initialized short of
         * its data size (libntfs-3g leaves 985 of 992 bytes on a 70,000-entry
         * folder): bytes past it read as zero (stream_read), as NTFS defines
         * them. The index blocks themselves must be initialized. */
        if (v->bitmap.size*8<block_count || v->bitmap.initialized>v->bitmap.size ||
            v->allocation.initialized!=v->allocation.size) return IO;
    }
    if (!alloc) {
        uint64_t map=v->bitmap.size>(block_count+7)/8 ? v->bitmap.size : (block_count+7)/8;
        TRY(visited_prepare(v,map));
    }
    v->frames[0]=(struct frame){UINT64_MAX,0,0};
    uint32_t depth=0, visited=0;
    for (;;) {
        struct frame *f=&v->frames[depth];
        uint8_t *h; uint32_t bytes;
        if (!depth) { h=v->root+16; bytes=root_size-16; }
        else {
            uint64_t off=f->vcn << shift(unit);
            TRY(stream_read(v,&v->allocation,off,v->index,v->index_size));
            TRY(fixup(v->index,v->index_size,"INDX"));
            if (u64(v->index+16)!=f->vcn) return IO;
            h=v->index+24; bytes=v->index_size-24;
        }
        uint32_t start,end; TRY(index_header(h,bytes,&start,&end));
        if (depth && start+24 < u16(v->index+4)+u16(v->index+6)*2u) return IO;
        if (!f->pos) f->pos=start;
        if (!range(f->pos,16,end)) return IO;
        const uint8_t *e=h+f->pos;
        uint32_t len=u16(e+8), key=u16(e+10), flags=u16(e+12);
        if (len<16 || len&7 || !range(f->pos,len,end) || flags&~3u ||
            len<16+((flags&1)?8u:0u) || key>len-16-((flags&1)?8u:0u) ||
            ((flags&1)!=0)!=(u32(h+12)!=0)) return IO;
        if ((flags&1) && !f->descended) {
            if (alloc || depth+1>=DEPTH_MAX) return alloc ? IO : UNSUP;
            uint64_t child=u64(e+len-8);
            if (child>UINT64_MAX/unit) return IO;
            uint64_t off=child*unit;
            if (off & (v->index_size-1)) return IO;
            uint64_t bit=off >> shift(v->index_size);
            if (bit>=block_count) return IO;
            uint8_t b; TRY(stream_read(v,&v->bitmap,bit>>3,&b,1));
            uint8_t *seen=visited_byte(v,bit>>3);
            if (!(b&(1u<<(bit&7))) || *seen&(1u<<(bit&7))) return IO;
            *seen |= (uint8_t)(1u<<(bit&7));
            if (++visited>BLOCK_MAX) return UNSUP;
            f->descended=1; v->frames[++depth]=(struct frame){child,0,0}; continue;
        }
        if (flags&2) {
            if (key || f->pos+len!=end) return IO;
            if (!depth) break;
            depth--; continue;
        }
        if (key<66) return IO;
        const uint8_t *fn=e+16; uint32_t units=fn[64];
        if (!units || fn[65]>3 || 66+units*2!=key || u64(fn)!=ref) return IO;
        uint64_t node_ref=u64(e);
        /* Sequence checking is mandatory even for unsupported content. */
        TRY(record_read(v,node_ref,v->record,true));
        if (u64(v->record+32)) return IO;
        v->entry.reference=node_ref; v->entry.size=u64(fn+48);
        v->entry.directory=(u16(v->record+22)&2)!=0; v->entry.name_space=fn[65];
        v->entry.file_attributes=u32(fn+56);
        TRY(utf8_name(fn+66,units,v->entry.name));
        if (emit) { int err=emit(opaque,&v->entry); if (err) return err<0 ? err : -NTFS_RO_EINVAL; }
        f->pos+=len; f->descended=0;
    }
    if (!bitmap) {
        /* Every reachable block is allocated (checked on descent) and padding
         * bits are clear. An allocated but unreachable block is tolerated: a
         * power cut between a writer's bitmap update and the parent that
         * points to the new block leaves exactly that (fx-bc-ntfsw), its
         * entries are not part of the tree (Windows reads by the tree too)
         * and chkdsk frees it. */
        for (uint64_t i=0;i<v->bitmap.size;i++) {
            uint8_t b; TRY(stream_read(v,&v->bitmap,i,&b,1));
            uint8_t pad=0;
            for (uint32_t k=0;k<8;k++) if (i*8+k>=block_count) pad|=(uint8_t)(1u<<k);
            if ((*visited_byte(v,i)&~b) || (b&pad)) return IO;
        }
    }
    return 0;
}

struct lookup_state { struct ntfs_ro *v; const uint16_t *name; uint32_t units; uint64_t ref; };
static int lookup_emit(void *opaque, const struct ntfs_ro_entry *e)
{
    struct lookup_state *s=opaque;
    uint16_t name[255]; uint32_t units;
    TRY(component(e->name,name,&units));
    if (units!=s->units) return 0;
    for (uint32_t i=0;i<units;i++)
        if (upc(s->v,name[i])!=upc(s->v,s->name[i])) return 0;
    if (s->ref && s->ref!=e->reference) return IO; /* ambiguous collation */
    s->ref=e->reference; return 0;
}
static int lookup_ref(struct ntfs_ro *v, uint64_t dir, const char *name, uint64_t *ref)
{
    uint16_t units[255]; uint32_t count;
    TRY(component(name,units,&count));
    struct lookup_state state={v,units,count,0};
    TRY(directory_walk(v,dir,lookup_emit,&state));
    if (!state.ref) return -NTFS_RO_ENOENT;
    *ref=state.ref; return 0;
}

static int log_clean(struct ntfs_ro *v)
{
    TRY(record_read(v,2,v->record,false));
    uint64_t ref=2 | (uint64_t)u16(v->record+16)<<48;
    TRY(build_stream(v,ref,0x80,"",&v->data));
    if (v->data.size<8192 || v->data.initialized<v->data.size) return IO;
    /* mkntfs creates a deliberately empty log (all FF). Otherwise require
     * both supported restart pages to prove clean; never select a salvage copy. */
    TRY(stream_read(v,&v->data,0,v->index,4096));
    bool empty=true; for (uint32_t i=0;i<4096;i++) if (v->index[i]!=0xff) empty=false;
    if (empty) {
        if (v->data.size>LOG_MAX) return UNSUP;
        for (uint64_t off=4096;off<v->data.size;off+=4096) {
            size_t n=v->data.size-off<4096 ? (size_t)(v->data.size-off) : 4096;
            TRY(stream_read(v,&v->data,off,v->index,n));
            for (size_t i=0;i<n;i++) if (v->index[i]!=0xff) return IO;
        }
        return 0;
    }
    uint32_t page=u32(v->index+16);
    if (!power(page) || page<512 || page>INDEX_MAX) return UNSUP;
    for (uint32_t i=0;i<2;i++) {
        TRY(stream_read(v,&v->data,(uint64_t)i*page,v->index,page));
        TRY(fixup(v->index,page,"RSTR"));
        uint32_t ro=u16(v->index+24);
        /* Version 2.0 can retain Windows cached metadata (fast restart).
         * No read-only mount is exposed while that ownership is unresolved. */
        if (u16(v->index+28)==2 && !u16(v->index+26)) return LOG_HIBERNATED;
        if (u32(v->index+16)!=page || u32(v->index+20)!=page ||
            u16(v->index+28)!=1 || u16(v->index+26)>1 || ro<32 || ro&7 ||
            !range(ro,64,page) || u16(v->index+ro+20)<64 ||
            !range(ro,u16(v->index+ro+20),page)) return IO;
        if (u16(v->index+ro+12)!=0xffff && !(u16(v->index+ro+14)&2)) return LOG_RECOVERY;
    }
    return 0;
}

/* ======================= write engine (fx-bc-ntfsw) ======================= */
/* Policy and sources: docs/validation/fx-bc-ntfsw.md. Every write goes to
 * the callback in volume-relative sectors; flush() marks ordering points.
 * Ordering invariant: data and bitmap bytes are durable before the record
 * (runlist/size) that references them; a record is durable before the index
 * entry that names it; an index entry is removed before its record is freed.
 * A crash therefore leaves at most leaked clusters/records or an orphan
 * record, which chkdsk reclaims, never stale or torn existing data. */
#define ENOSPC_ (-NTFS_RW_ENOSPC)
#define EEXIST_ (-NTFS_RW_EEXIST)
#define EROFS_ (-NTFS_RW_EROFS)
#define ENOTEMPTY_ (-NTFS_RW_ENOTEMPTY)
#define ROOT_VCN UINT64_MAX
#define MFT_GROW 16u
#define MFT_RESERVED 24u
#define ATTR_FLAGS_UNWRITABLE 0xc2ffu /* compressed, encrypted, sparse, reserved */
/* The $STANDARD_INFORMATION flags a $FILE_NAME duplicates: read-only,
 * hidden, system, archive, and (fx-ntfswrite round 2) sparse and compressed,
 * which libntfs-3g inode.c ntfs_inode_sync_file_name copies with the rest of
 * FILE_ATTR_VALID_FLAGS; a renamed compressed file kept only the first four.
 * fx-ntfsbeta: all of FILE_ATTR_VALID_FLAGS (libntfs-3g 2026.9.28 layout.h
 * 0x47fb7: also temporary, reparse point, offline, not content indexed,
 * encrypted), as ntfs_inode_sync_file_name and dir.c ntfs_link_i copy them;
 * a renamed reparse point or EFS-encrypted file lost those two flags in its
 * names, so a directory listing no longer showed what it was. */
#define FN_DUP_FLAGS 0x47fb7u

static void put16(uint8_t *p, uint16_t x) { p[0]=(uint8_t)x; p[1]=(uint8_t)(x>>8); }
static void put32(uint8_t *p, uint32_t x) { put16(p,(uint16_t)x); put16(p+2,(uint16_t)(x>>16)); }
static void put64(uint8_t *p, uint64_t x) { put32(p,(uint32_t)x); put32(p+4,(uint32_t)(x>>32)); }
static uint32_t align8(uint32_t n) { return (n+7u)&~7u; }

static int wblocks(struct ntfs_ro *v, uint64_t lba, uint32_t n, const void *buf)
{
    if (!v->writable) return EROFS_;
    if (!n || !range(lba,n,v->sectors)) return IO;
    return v->write(v->opaque,lba,n,buf) ? IO : 0;
}
static int wflush(struct ntfs_ro *v) { return v->flush && v->flush(v->opaque) ? IO : 0; }
static int disk_write(struct ntfs_ro *v, uint64_t off, const uint8_t *buf, size_t n)
{
    if (!range(off,n,v->sectors << v->sector_shift)) return IO;
    while (n) {
        uint32_t within=(uint32_t)(off & (v->sector-1)), take=v->sector-within;
        if (take > n) take=(uint32_t)n;
        if (!within && take==v->sector) {
            /* Whole sectors go out in one request: a multi-sector record or
             * index block is one write for the device (and the power-cut model). */
            uint64_t whole=n >> v->sector_shift; if (whole>128) whole=128;
            take=(uint32_t)(whole << v->sector_shift);
            TRY(wblocks(v,off >> v->sector_shift,(uint32_t)whole,buf));
        } else {
            TRY(blocks(v,off >> v->sector_shift,1,v->io));
            copy(v->io+within,buf,take);
            TRY(wblocks(v,off >> v->sector_shift,1,v->io));
        }
        off+=take; buf+=take; n-=take;
    }
    return 0;
}
static int stream_locate(struct ntfs_ro *v, const struct stream *s, uint64_t off, uint64_t *phys, uint64_t *avail)
{
    uint64_t vcn=off >> v->cluster_shift;
    const struct run *r=run_find(s,vcn);
    if (!r) return IO;
    if (r->lcn==SPARSE) return UNSUP;
    uint64_t within=off & (v->cluster-1);
    *phys=((r->lcn+vcn-r->vcn) << v->cluster_shift)+within;
    *avail=((r->length-(vcn-r->vcn)) << v->cluster_shift)-within;
    return 0;
}
/* Writes within the allocated clusters; sizes are the caller's business. */
static int stream_write(struct ntfs_ro *v, const struct stream *s, uint64_t off, const void *buf, size_t n)
{
    const uint8_t *p=buf;
    if (s->resident || !range(off,n,s->coverage << v->cluster_shift)) return IO;
    while (n) {
        uint64_t phys,avail; TRY(stream_locate(v,s,off,&phys,&avail));
        size_t take=n; if (avail<take) take=(size_t)avail;
        TRY(disk_write(v,phys,p,take));
        off+=take; p+=take; n-=take;
    }
    return 0;
}
/* Zeroes allocated bytes; sparse runs already read as zeros and stay holes. */
static int stream_zero(struct ntfs_ro *v, const struct stream *s, uint64_t off, uint64_t n)
{
    zero(v->block2,(size_t)INDEX_MAX);
    while (n) {
        uint64_t vcn=off >> v->cluster_shift, run_end; bool hole;
        const struct run *r=run_find(s,vcn);
        if (!r) return IO;
        hole=r->lcn==SPARSE; run_end=(r->vcn+r->length) << v->cluster_shift;
        uint64_t span=run_end-off; if (span>n) span=n;
        if (hole) { off+=span; n-=span; continue; }
        size_t take=span<(size_t)INDEX_MAX ? (size_t)span : (size_t)INDEX_MAX;
        TRY(stream_write(v,s,off,v->block2,take)); off+=take; n-=take;
    }
    return 0;
}
static int stream_of(struct ntfs_ro *v, struct stream *s, const uint8_t *a)
{ stream_clear(s); TRY(segment(v,s,a)); return finish_stream(v,s); }

/* Protect a FILE/INDX image for writing: new update sequence number, the
 * trailers of every 512-byte stride saved into the array. The in-memory
 * image keeps the new USN so consecutive stores differ on the media. */
static int fixup_apply(uint8_t *p, uint32_t size, uint16_t *usn_out)
{
    uint32_t off=u16(p+4), count=u16(p+6);
    if (count!=size/512+1 || !range(off,count*2,size)) return IO;
    uint16_t usn=(uint16_t)(u16(p+off)+1); if (!usn || usn==0xffff) usn=1;
    put16(p+off,usn);
    for (uint32_t i=1;i<count;i++) { copy(p+off+i*2,p+i*512-2,2); put16(p+i*512-2,usn); }
    *usn_out=usn; return 0;
}
/* Records below mirror_records also go to $MFTMirr. The copy normally
 * follows the record; mirror_first reverses that for the unmount that clears
 * the dirty flag, so a cut between the two writes leaves $MFT still dirty
 * (chkdsk then repairs the copy) instead of a clean $MFT beside a stale copy. */
static int record_store_ordered(struct ntfs_ro *v, uint64_t number, uint8_t *rec, bool mirror_first, bool barrier)
{
    uint16_t usn;
    copy(v->staging,rec,v->record_size);
    TRY(fixup_apply(v->staging,v->record_size,&usn));
    put16(rec+u16(rec+4),usn);
    if (number>=v->mft.size/v->record_size) return IO;
    bool mirrored=number<v->mirror_records;
    uint64_t copy_at=(v->mirror_lcn << v->cluster_shift)+number*v->record_size;
    if (mirrored && mirror_first) { TRY(disk_write(v,copy_at,v->staging,v->record_size)); if (barrier) TRY(wflush(v)); }
    TRY(stream_write(v,&v->mft,number*v->record_size,v->staging,v->record_size));
    if (mirrored && !mirror_first) { if (barrier) TRY(wflush(v)); TRY(disk_write(v,copy_at,v->staging,v->record_size)); }
    return 0;
}
static int record_store(struct ntfs_ro *v, uint64_t number, uint8_t *rec)
{ return record_store_ordered(v,number,rec,false,false); }
static void record_format(struct ntfs_ro *v, uint8_t *r, uint64_t number, uint16_t seq, uint16_t flags)
{
    uint32_t usa_count=v->record_size/512+1, attrs=align8(48+usa_count*2);
    zero(r,v->record_size);
    copy(r,"FILE",4); put16(r+4,48); put16(r+6,(uint16_t)usa_count);
    put16(r+16,seq); put16(r+18,0); put16(r+20,(uint16_t)attrs); put16(r+22,flags);
    put32(r+24,attrs+8); put32(r+28,v->record_size); put64(r+32,0);
    put16(r+40,0); put16(r+42,0); put32(r+44,(uint32_t)number); put16(r+48,1);
    put32(r+attrs,0xffffffff);
}

/* ---- attribute editing inside one base record ---- */
static int rec_make_room(struct ntfs_ro *v, uint8_t *r, uint32_t off, int32_t delta)
{
    uint32_t used=u32(r+24);
    if (off>used) return IO;
    if (delta>0) {
        if ((uint32_t)delta > v->record_size-used) return ENOSPC_;
        for (uint32_t i=used;i>off;i--) r[i-1+(uint32_t)delta]=r[i-1];
        zero(r+off,(uint32_t)delta);
    } else if (delta<0) {
        uint32_t d=(uint32_t)(-delta); if (d>used-off) return IO;
        copy(r+off,r+off+d,used-off-d); zero(r+used-d,d);
    }
    put32(r+24,(uint32_t)((int32_t)used+delta));
    return 0;
}
static int rec_resize_attr(struct ntfs_ro *v, uint8_t *r, uint32_t off, uint32_t new_len)
{
    uint32_t old=u32(r+off+4);
    if (new_len>old) TRY(rec_make_room(v,r,off+old,(int32_t)(new_len-old)));
    else if (new_len<old) TRY(rec_make_room(v,r,off+new_len,-(int32_t)(old-new_len)));
    put32(r+off+4,new_len); return 0;
}
static int rec_remove_attr(struct ntfs_ro *v, uint8_t *r, uint32_t off)
{ return rec_make_room(v,r,off,-(int32_t)u32(r+off+4)); }
static int attr_name_cmp(struct ntfs_ro *v, const uint8_t *a, const char *name)
{
    uint32_t an=a[9], bn=0; while (name[bn]) bn++;
    uint32_t n=an<bn ? an : bn;
    for (uint32_t i=0;i<n;i++) {
        uint16_t x=upc(v,u16(a+u16(a+10)+i*2)), y=upc(v,(uint8_t)name[i]);
        if (x!=y) return x<y ? -1 : 1;
    }
    return an<bn ? -1 : an>bn ? 1 : 0;
}
/* Insertion offset keeping the record ordered by type, then upcased name. */
static int attr_slot(struct ntfs_ro *v, const uint8_t *r, uint32_t type, const char *name, uint32_t *slot)
{
    uint32_t used=u32(r+24), off=u16(r+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(r,used,off,&a));
        if (!a) { *slot=off; return 0; }
        uint32_t t=u32(a);
        if (t>type || (t==type && attr_name_cmp(v,a,name)>0)) { *slot=off; return 0; }
        off+=u32(a+4);
    }
    return UNSUP;
}
/* fx-ntfswrite round 3: an attribute instance unused in record r for the
 * attribute being added at offset self (Linux v6.12.118 fs/ntfs3/record.c
 * mi_new_attt_id): the record's counter while it is below 0x7fff, else the
 * lowest instance no attribute uses, the counter moving past the highest.
 * A list rebuilt at every append re-adds its attribute each time; the
 * counter alone (round 2) would wrap to an instance in use after 65,536. */
static uint16_t attr_new_id(uint8_t *r, uint32_t self)
{
    uint16_t id=u16(r+40);
    if (id<0x7fffu) { put16(r+40,(uint16_t)(id+1)); return id; }
    uint32_t free_id=0, max_id=0;
    for (bool again=true;again;) {
        again=false;
        uint32_t used=u32(r+24), pos=u16(r+20);
        for (uint32_t i=0;i<ATTR_MAX;i++) {
            const uint8_t *a; if (attribute(r,used,pos,&a) || !a) break;
            if (pos!=self) {
                uint32_t t=u16(a+14);
                if (t==free_id) { free_id++; again=true; }
                if (t>max_id) max_id=t;
            }
            pos+=u32(a+4);
        }
    }
    put16(r+40,(uint16_t)(max_id+1));
    return (uint16_t)free_id;
}
static int attr_add_resident(struct ntfs_ro *v, uint8_t *r, uint32_t type, const char *name,
                             const void *value, uint32_t vlen, uint8_t resident_flags, uint32_t *out_off)
{
    uint32_t nl=0; while (name[nl]) nl++;
    uint32_t voff=align8(24+nl*2), len=align8(voff+vlen), slot;
    TRY(attr_slot(v,r,type,name,&slot));
    TRY(rec_make_room(v,r,slot,(int32_t)len));
    uint8_t *a=r+slot;
    put32(a,type); put32(a+4,len); a[8]=0; a[9]=(uint8_t)nl; put16(a+10,24); put16(a+12,0);
    put32(a+16,vlen); put16(a+20,(uint16_t)voff); a[22]=resident_flags; a[23]=0;
    put16(a+14,attr_new_id(r,slot)); a=r+slot;
    for (uint32_t i=0;i<nl;i++) put16(a+24+i*2,(uint8_t)name[i]);
    if (vlen) copy(a+voff,value,vlen);
    if (out_off) *out_off=slot;
    return 0;
}
static int attr_set_value(struct ntfs_ro *v, uint8_t *r, uint32_t off, const void *value, uint32_t vlen)
{
    uint8_t *a=r+off; uint32_t voff=u16(a+20);
    if (a[8]) return IO;
    TRY(rec_resize_attr(v,r,off,align8(voff+vlen)));
    a=r+off; put32(a+16,vlen); if (vlen) copy(a+voff,value,vlen);
    zero(a+voff+vlen,align8(voff+vlen)-voff-vlen);
    return 0;
}
/* Mapping pairs of the VCNs [lo,hi) of s, LCN deltas from 0 (every extent
 * starts its own array). Lengths and deltas use the minimum signed width.
 * fx-ntfswrite round 3: a span, not a run range: the runs at either end are
 * cut at lo and hi (an extent boundary may fall inside a run, as ntfs-3g
 * ntfs_mapping_pairs_build cuts at its stop VCN), and as many runs are
 * encoded as fit in cap: *stop is the VCN reached (hi when all fit).
 * Returns the bytes used including the terminator, 0 when not even the
 * terminator (or, with whole, everything) fits. */
static uint32_t encode_span(const struct stream *s, uint64_t lo, uint64_t hi, uint8_t *out, uint32_t cap,
                            uint64_t *stop, bool whole)
{
    uint32_t pos=0; uint64_t prev=0, vcn=lo;
    uint32_t i=lo<hi ? run_index(s,lo) : 0;
    if (lo<hi && i==UINT32_MAX) return 0;
    while (vcn<hi) {
        const struct run *r=run_at(s,i);
        uint64_t end=r->vcn+r->length; if (end>hi) end=hi;
        /* Lengths are signed like the deltas (ntfs-3g and Windows reject a
         * length whose top bit is set): 0xcc clusters takes two bytes. */
        uint64_t len=end-vcn, lcn=r->lcn==SPARSE ? SPARSE : r->lcn+(vcn-r->vcn); int64_t delta=0; uint32_t ln=1, dn=0;
        while (ln<8 && len>=(UINT64_C(1)<<(ln*8-1))) ln++;
        if (lcn!=SPARSE) {
            delta=(int64_t)(lcn-prev); dn=1;
            while (dn<8) {
                int64_t h=((int64_t)1<<(dn*8-1))-1, l=-h-1;
                if (delta>=l && delta<=h) break;
                dn++;
            }
        }
        if (pos+1+ln+dn+1>cap) { if (whole) return 0; break; }
        if (lcn!=SPARSE) prev=lcn;
        out[pos++]=(uint8_t)(ln|(dn<<4));
        for (uint32_t k=0;k<ln;k++) out[pos++]=(uint8_t)(len>>(8*k));
        for (uint32_t k=0;k<dn;k++) out[pos++]=(uint8_t)((uint64_t)delta>>(8*k));
        vcn=end; i++;
    }
    if (pos+1>cap) return 0;
    out[pos++]=0; *stop=vcn; return pos;
}
/* Header of a non-resident attribute: 64 bytes, 72 for a compressed or
 * sparse one (the compressed size follows), the name after it (ntfs-3g
 * layout.h ATTR_RECORD; Linux ntfs3 ntfs.h ATTRIB). */
#define NR_FLAGS_LONG 0x80ffu
static uint32_t nr_header(uint16_t flags) { return (flags&NR_FLAGS_LONG) ? 72u : 64u; }
static uint64_t nr_compressed(struct ntfs_ro *v, const struct stream *s)
{
    uint64_t n=0;
    for (uint32_t i=0;i<s->count;i++) if ((*run_at(s,i)).lcn!=SPARSE) n+=(*run_at(s,i)).length;
    return n << v->cluster_shift;
}
/* Rewrites the attribute at r+off (type, name and instance kept) as the
 * extent of VCNs [lo,end) of s (fx-ntfswrite round 3: a span; lo==end only
 * for the empty extent at VCN 0). Sizes live only in the extent at VCN 0.
 * Nothing changes when the encoded extent does not fit (ENOSPC). */
static int attr_put_span(struct ntfs_ro *v, uint8_t *r, uint32_t off, const struct stream *s,
                         uint64_t lo, uint64_t end, uint16_t flags, uint8_t cunit)
{
    uint8_t *a=r+off; uint32_t nl=a[9]; uint16_t name[16];
    if (nl>16) return UNSUP;
    for (uint32_t i=0;i<nl;i++) name[i]=u16(a+u16(a+10)+i*2);
    uint32_t hdr=nr_header(flags), mp=align8(hdr+nl*2);
    uint32_t room=v->record_size-u32(r+24)+u32(a+4);
    if (room<mp+1) return ENOSPC_;
    uint64_t stop; uint32_t n=encode_span(s,lo,end,v->block2,room-mp,&stop,true);
    if (!n) return ENOSPC_;
    uint32_t len=align8(mp+n);
    TRY(rec_resize_attr(v,r,off,len));
    a=r+off;
    uint64_t hi=lo<end ? end-1 : UINT64_MAX;
    a[8]=1; put16(a+10,(uint16_t)hdr); put16(a+12,flags);
    put64(a+16,lo); put64(a+24,hi); put16(a+32,(uint16_t)mp); a[34]=cunit; zero(a+35,5);
    if (!lo) { put64(a+40,s->allocated); put64(a+48,s->size); put64(a+56,s->initialized); }
    else zero(a+40,24);
    if (hdr==72) put64(a+64,lo ? 0 : nr_compressed(v,s));
    for (uint32_t i=0;i<nl;i++) put16(a+hdr+i*2,name[i]);
    zero(a+hdr+nl*2,mp-hdr-nl*2);
    copy(a+mp,v->block2,n); zero(a+mp+n,len-mp-n);
    return 0;
}
/* Rewrites the non-resident attribute at off from the whole stream. */
static int attr_set_nonresident(struct ntfs_ro *v, uint8_t *r, uint32_t off, const struct stream *s, uint16_t flags)
{ return attr_put_span(v,r,off,s,0,s->coverage,flags,r[off+8] ? r[off+34] : 0); }
/* Adds the extent of VCNs [lo,end) of s as a new attribute (record order kept). */
static int attr_add_span(struct ntfs_ro *v, uint8_t *r, uint32_t type, const char *name, const struct stream *s,
                         uint64_t lo, uint64_t end, uint16_t flags, uint8_t cunit, uint32_t *out_off)
{
    uint32_t nl=0; while (name[nl]) nl++;
    uint32_t hdr=nr_header(flags), mp=align8(hdr+nl*2), slot;
    uint32_t free_bytes=v->record_size-u32(r+24);
    if (free_bytes<mp+8) return ENOSPC_;
    uint64_t stop; if (!encode_span(s,lo,end,v->block2,free_bytes-mp,&stop,true)) return ENOSPC_;
    TRY(attr_slot(v,r,type,name,&slot));
    TRY(rec_make_room(v,r,slot,(int32_t)mp));
    uint8_t *a=r+slot;
    put32(a,type); put32(a+4,mp); a[8]=1; a[9]=(uint8_t)nl; put16(a+10,(uint16_t)hdr);
    for (uint32_t i=0;i<nl;i++) put16(a+hdr+i*2,(uint8_t)name[i]);
    put16(a+32,(uint16_t)mp);
    put16(a+14,attr_new_id(r,slot));
    if (out_off) *out_off=slot;
    int e=attr_put_span(v,r,slot,s,lo,end,flags,cunit);
    if (e) rec_remove_attr(v,r,slot);
    return e;
}
static int attr_add_nonresident(struct ntfs_ro *v, uint8_t *r, uint32_t type, const char *name,
                                const struct stream *s, uint32_t *out_off)
{ return attr_add_span(v,r,type,name,s,0,s->coverage,0,0,out_off); }
/* Only base records are edited directly; an attribute list is allowed (its
 * extension records are rewritten through nr_commit and list_build). */
static int rec_writable(const uint8_t *r)
{ return u64(r+32) ? UNSUP : 0; }
static int rec_attr(const uint8_t *r, uint32_t type, const char *name, uint32_t *off)
{
    const uint8_t *a; TRY(find_attr(r,type,name,0,false,&a));
    if (!a) return -NTFS_RO_ENOENT;
    *off=(uint32_t)(a-r); return 0;
}

/* ---- bitmaps, cluster and MFT record allocation ---- */
static int bitmap_rmw(struct ntfs_ro *v, const struct stream *bm, uint64_t first, uint64_t count, bool set)
{
    while (count) {
        uint64_t chunk=(first>>3)&~(uint64_t)511;
        if (chunk>=bm->initialized) return IO;
        uint32_t n=512; if (chunk+n>bm->initialized) n=(uint32_t)(bm->initialized-chunk);
        TRY(stream_read(v,bm,chunk,v->bits,n));
        while (count && (first>>3)<chunk+n) {
            uint32_t i=(uint32_t)((first>>3)-chunk); uint8_t m=(uint8_t)(1u<<(first&7));
            if (set) v->bits[i]|=m; else v->bits[i]&=(uint8_t)~m;
            first++; count--;
        }
        TRY(stream_write(v,bm,chunk,v->bits,n));
    }
    return 0;
}
/* First free run at or after start and below limit; *got <= want. */
static int bitmap_scan(struct ntfs_ro *v, uint64_t start, uint64_t limit, uint64_t want, uint64_t *lcn, uint64_t *got)
{
    const struct stream *bm=&v->lcnbmp; uint64_t c=start, chunk=UINT64_MAX; uint32_t n=0;
    *got=0; *lcn=0;
    if (limit>v->clusters) limit=v->clusters;
    while (c<limit) {
        uint64_t byte=c>>3, need=byte&~(uint64_t)511;
        if (need!=chunk) {
            chunk=need; if (chunk>=bm->initialized) break;
            n=512; if (chunk+n>bm->initialized) n=(uint32_t)(bm->initialized-chunk);
            TRY(stream_read(v,bm,chunk,v->bits,n));
        }
        uint32_t i=(uint32_t)(byte-chunk); if (i>=n) break;
        uint8_t b=v->bits[i];
        if (!*got) {
            if (b==0xff) { c=(byte+1)<<3; continue; }
            if (b&(1u<<(c&7))) { c++; continue; }
            *lcn=c; *got=1; c++;
            if (*got>=want) break; /* a one-cluster request takes one cluster */
            continue;
        }
        if (b&(1u<<(c&7))) break;
        if (++*got>=want) break;
        c++;
    }
    return *got ? 0 : ENOSPC_;
}
/* ---- review fixes 2: the undo journal of a namespace operation ----
 * Between undo_begin and its commit point every cluster run and MFT record
 * allocated for the operation is noted (not $MFT's own growth, which stays:
 * the MFT is larger, nothing references the new records). A failure before
 * the commit frees them and puts the file record back (undo_rollback);
 * after the commit (UNDO_FROZEN) allocations are the index's own. */
enum { UNDO_OFF, UNDO_RECORD, UNDO_FROZEN };
static int undo_note(struct ntfs_ro *v, uint64_t lcn, uint64_t len)
{
    if (v->undo.runs && v->undo.lcn[v->undo.runs-1]+v->undo.len[v->undo.runs-1]==lcn) { v->undo.len[v->undo.runs-1]+=len; return 0; }
    if (v->undo.runs==UNDO_RUNS) return UNSUP; /* refused before anything is allocated */
    v->undo.lcn[v->undo.runs]=lcn; v->undo.len[v->undo.runs++]=len; return 0;
}
/* Clusters freed again within the operation leave the journal. */
static void undo_forget(struct ntfs_ro *v, uint64_t lcn, uint64_t len)
{
    if (v->undo.state==UNDO_OFF) return;
    for (uint32_t i=0;i<v->undo.runs;) {
        uint64_t a=v->undo.lcn[i], b=a+v->undo.len[i], lo=lcn>a ? lcn : a, hi=lcn+len<b ? lcn+len : b;
        if (lo>=hi) { i++; continue; }
        if (lo>a && hi<b) {
            if (v->undo.runs==UNDO_RUNS) { v->undo.overflow=true; return; }
            v->undo.lcn[v->undo.runs]=hi; v->undo.len[v->undo.runs++]=b-hi; v->undo.len[i]=lo-a; i++;
        } else if (lo>a) { v->undo.len[i]=lo-a; i++; }
        else if (hi<b) { v->undo.lcn[i]=hi; v->undo.len[i]=b-hi; i++; }
        else { v->undo.lcn[i]=v->undo.lcn[v->undo.runs-1]; v->undo.len[i]=v->undo.len[v->undo.runs-1]; v->undo.runs--; }
    }
}
static int free_run_bits(struct ntfs_ro *v, uint64_t lcn, uint64_t len)
{
    int e=bitmap_rmw(v,&v->lcnbmp,lcn,len,false);
    if (!e && v->free_known) v->free_clusters+=len;
    if (!e) undo_forget(v,lcn,len);
    return e;
}
/* The free cluster count (counted once per mount, then kept up to date). */
static int free_count(struct ntfs_ro *v, uint64_t *out)
{
    if (!v->free_known) {
        uint64_t free=0;
        for (uint64_t chunk=0;chunk<v->lcnbmp.initialized;chunk+=512) {
            uint32_t n=512; if (chunk+n>v->lcnbmp.initialized) n=(uint32_t)(v->lcnbmp.initialized-chunk);
            TRY(stream_read(v,&v->lcnbmp,chunk,v->bits,n));
            for (uint32_t i=0;i<n;i++) {
                uint64_t base=(chunk+i)*8; if (base>=v->clusters) break;
                uint8_t b=v->bits[i];
                for (uint32_t k=0;k<8 && base+k<v->clusters;k++) if (!(b&(1u<<k))) free++;
            }
        }
        v->free_clusters=free; v->free_known=true;
    }
    *out=v->free_clusters; return 0;
}
/* Adds count clusters to s (bitmap bits set and written). User data stays
 * out of the MFT zone until the rest of the volume is full. */
static int alloc_clusters(struct ntfs_ro *v, struct stream *s, uint64_t count, bool mft_zone)
{
    if (v->reserve) {
        /* Review fixes 2: clusters held for a later step of the operation. */
        uint64_t free; TRY(free_count(v,&free));
        if (free<count || free-count<v->reserve) return ENOSPC_;
    }
    uint32_t old_count=s->count; uint64_t old_len=s->count ? (*run_at(s,s->count-1)).length : 0;
    uint64_t old_cov=s->coverage, old_alloc=s->allocated, added=0;
    uint64_t hint=mft_zone ? (s->count ? (*run_at(s,s->count-1)).lcn+(*run_at(s,s->count-1)).length : v->mft_lcn) : v->data_hint;
    if (hint>=v->clusters) hint=mft_zone ? v->mft_lcn : v->mft_zone_end;
    uint64_t zones[3][2]={{hint,v->clusters},{v->mft_zone_end,hint},{0,v->mft_zone_end}};
    if (mft_zone) { zones[1][0]=0; zones[1][1]=hint; zones[2][0]=zones[2][1]=0; }
    int e=0;
    for (uint32_t z=0;z<3 && added<count;z++) {
        uint64_t c=zones[z][0], lim=zones[z][1];
        while (added<count && c<lim) {
            uint64_t lcn,got; e=bitmap_scan(v,c,lim,count-added,&lcn,&got);
            if (e==ENOSPC_) { e=0; break; }
            if (e) goto fail;
            if (v->undo.state==UNDO_RECORD && !mft_zone) { e=undo_note(v,lcn,got); if (e) goto fail; }
            /* Review fixes 2: the bits first; a failed write clears what it
             * may have set, and the free count changes only with the bits. */
            e=bitmap_rmw(v,&v->lcnbmp,lcn,got,true);
            if (e) { bitmap_rmw(v,&v->lcnbmp,lcn,got,false); undo_forget(v,lcn,got); goto fail; }
            if (v->free_known) v->free_clusters-=got;
            struct run *last=s->count ? run_at(s,s->count-1) : 0;
            if (last && last->lcn!=SPARSE && last->lcn+last->length==lcn) last->length+=got;
            else {
                /* More fragments than a stream holds: refused, documented limit. */
                e=run_push(v,s,(struct run){s->coverage,lcn,got});
                if (e) { free_run_bits(v,lcn,got); goto fail; }
            }
            s->coverage+=got; s->allocated+=got << v->cluster_shift; added+=got; c=lcn+got;
        }
    }
    if (added<count) { e=ENOSPC_; goto fail; }
    if (!mft_zone) v->data_hint=(*run_at(s,s->count-1)).lcn+(*run_at(s,s->count-1)).length;
    return 0;
fail:
    for (uint32_t i=old_count;i<s->count;i++) free_run_bits(v,(*run_at(s,i)).lcn,(*run_at(s,i)).length);
    if (old_count && (*run_at(s,old_count-1)).length>old_len) {
        struct run *r=run_at(s,old_count-1);
        free_run_bits(v,r->lcn+old_len,r->length-old_len); r->length=old_len;
    }
    s->count=old_count; s->coverage=old_cov; s->allocated=old_alloc;
    return e;
}
/* Frees the clusters of s from VCN keep on, shrinking the stream. */
static int free_clusters(struct ntfs_ro *v, struct stream *s, uint64_t keep)
{
    for (uint32_t i=s->count;i>0;i--) {
        struct run *r=run_at(s,i-1);
        if (r->vcn+r->length<=keep) break;
        uint64_t from=r->vcn<keep ? keep-r->vcn : 0;
        if (r->lcn!=SPARSE) TRY(free_run_bits(v,r->lcn+from,r->length-from));
        if (from) r->length=from; else s->count=i-1;
    }
    s->coverage=keep; s->allocated=keep << v->cluster_shift;
    return 0;
}

/* Review fix 1. $MFT's $DATA and $BITMAP may continue in extension records
 * listed by record 0's $ATTRIBUTE_LIST (Windows keeps the first extent in
 * record 0). Growth rewrites the last extent with the new runs (its lowest
 * VCN, so every list entry, is unchanged) and the sizes of the first one.
 * The images are prepared in memory; nothing is stored here. *ext is the
 * extension record that holds the last extent (0: record 0). */
static int list_current(struct ntfs_ro *v, const uint8_t *rec, struct lview *l, bool *nonres);
static int list_extent(struct ntfs_ro *v, const uint8_t *base, uint32_t type, bool last, uint64_t *ref, uint16_t *id,
                       uint64_t *lowest)
{
    struct lview l; TRY(list_current(v,base,&l,0));
    bool found=false;
    for (uint64_t off=0,next;off<l.len;off=next) {
        const uint8_t *e; TRY(lview_at(v,&l,off,&e)); next=off+u16(e+4);
        if (u32(e)!=type || e[6]) continue;
        uint64_t lo=u64(e+8);
        if (!found || (last ? lo>*lowest : lo<*lowest)) { *lowest=lo; *ref=u64(e+16); *id=u16(e+24); found=true; }
    }
    return found ? 0 : IO;
}
static int mft_extent_prepare(struct ntfs_ro *v, uint8_t *base, uint32_t type, const struct stream *s,
                              uint8_t *ext, uint64_t *ext_ref)
{
    *ext_ref=0;
    const uint8_t *listattr; TRY(find_attr(base,0x20,"",0,false,&listattr));
    if (!listattr) { uint32_t off; TRY(rec_attr(base,type,"",&off)); return attr_set_nonresident(v,base,off,s,0); }
    uint64_t ref, lowest; uint16_t id; TRY(list_extent(v,base,type,true,&ref,&id,&lowest));
    uint8_t *rec=base;
    if (ref&REF_MASK) { TRY(record_read(v,ref,ext,true)); rec=ext; *ext_ref=ref; }
    const uint8_t *a; TRY(find_attr(rec,type,"",id,true,&a)); if (!a || !a[8] || u64(a+16)!=lowest) return IO;
    if (lowest>=s->coverage) return IO;
    TRY(attr_put_span(v,rec,(uint32_t)(a-rec),s,lowest,s->coverage,0,0));
    if (lowest) {
        /* The first extent, in record 0, carries the sizes. */
        uint64_t fref, flo; uint16_t fid; TRY(list_extent(v,base,type,false,&fref,&fid,&flo));
        if (flo || (fref&REF_MASK)) return UNSUP;
        const uint8_t *f; TRY(find_attr(base,type,"",fid,true,&f)); if (!f || !f[8] || u64(f+16)) return IO;
        uint8_t *w=base+(f-base);
        put64(w+40,s->allocated); put64(w+48,s->size); put64(w+56,s->initialized);
    }
    return 0;
}
static int mft_extend(struct ntfs_ro *v)
{
    uint64_t records=v->mft.size/v->record_size;
    uint32_t per_cluster=v->cluster>v->record_size ? v->cluster/v->record_size : 1;
    uint32_t grow=MFT_GROW>per_cluster ? MFT_GROW : per_cluster;
    uint64_t bytes=(uint64_t)grow*v->record_size, clusters=(bytes+v->cluster-1) >> v->cluster_shift;
    TRY(record_read(v,0,v->auxrec,false)); TRY(rec_writable(v->auxrec));
    /* $MFT:$Bitmap first: it must cover the new records. */
    uint64_t need_bits=((records+grow+63)/64)*8;
    TRY(stream_assign(v,&v->mftw1,&v->mftbmp));
    uint64_t bmp_cov=v->mftw1.coverage, mft_cov=v->mft.coverage;
    bool bitmap_grew=false; int e=0;
    if (need_bits>v->mftw1.initialized) {
        if (need_bits>v->mftw1.allocated) {
            uint64_t extra=(need_bits-v->mftw1.allocated+v->cluster-1) >> v->cluster_shift;
            TRY(alloc_clusters(v,&v->mftw1,extra,true));
        }
        e=stream_zero(v,&v->mftw1,v->mftw1.initialized,need_bits-v->mftw1.initialized);
        v->mftw1.initialized=v->mftw1.size=need_bits; bitmap_grew=true;
    }
    if (!e) e=stream_assign(v,&v->mftw2,&v->mft);
    if (!e) e=alloc_clusters(v,&v->mftw2,clusters,true);
    if (e) { if (v->mftw1.coverage>bmp_cov) free_clusters(v,&v->mftw1,bmp_cov); return e; }
    v->mftw2.size=v->mftw2.initialized=(records+grow)*v->record_size;
    /* Every record image is prepared before anything is written: a layout
     * that cannot take the new runs refuses with nothing changed. */
    uint64_t data_ext=0, bmp_ext=0;
    e=mft_extent_prepare(v,v->auxrec,0x80,&v->mftw2,v->mftext[0],&data_ext);
    if (!e && bitmap_grew) e=mft_extent_prepare(v,v->auxrec,0xb0,&v->mftw1,v->mftext[1],&bmp_ext);
    if (!e && data_ext && bmp_ext && (data_ext&REF_MASK)==(bmp_ext&REF_MASK)) e=UNSUP; /* one image per record */
    for (uint32_t i=0;!e && i<grow;i++) {
        uint16_t usn; record_format(v,v->block2,records+i,1,0);
        e=fixup_apply(v->block2,v->record_size,&usn);
        if (!e) e=stream_write(v,&v->mftw2,(records+i)*v->record_size,v->block2,v->record_size);
    }
    if (!e) e=wflush(v); /* the new records and both bitmaps before any mapping */
    if (e) {
        if (v->mftw2.coverage>mft_cov) free_clusters(v,&v->mftw2,mft_cov);
        if (v->mftw1.coverage>bmp_cov) free_clusters(v,&v->mftw1,bmp_cov);
        return e;
    }
    /* fx-ntfswrite: record 0's $FILE_NAME (and the root's index entry that
     * duplicates it) keeps the sizes mkntfs or format wrote, as libntfs-3g
     * 2026.9.28 mft.c ntfs_mft_data_extend_allocation (only the $DATA
     * attribute's sizes change) and Linux v6.12.118 fs/ntfs3/fsntfs.c
     * ntfs_extend_mft (frecord.c ni_write_inode skips ni_update_parent for
     * every metafile) do. Round 2 rewrote the record's copy only, so it no
     * longer matched the root's index entry (a chkdsk "minor" fix). */
    /* Extension extents first, then record 0 with the sizes (a cut between
     * leaves runs past the recorded size: chkdsk trims; the volume is dirty). */
    if (data_ext) TRY(record_store(v,data_ext&REF_MASK,v->mftext[0]));
    if (bmp_ext) TRY(record_store(v,bmp_ext&REF_MASK,v->mftext[1]));
    TRY(record_store(v,0,v->auxrec));
    TRY(stream_assign(v,&v->mft,&v->mftw2)); TRY(stream_assign(v,&v->mftbmp,&v->mftw1));
    return 0;
}
static int mft_alloc(struct ntfs_ro *v, uint64_t *number, uint16_t *seq)
{
    uint64_t records=v->mft.size/v->record_size, bits=v->mftbmp.initialized*8, found=UINT64_MAX;
    if (bits>records) bits=records;
    for (uint64_t n=MFT_RESERVED;n<bits && found==UINT64_MAX;) {
        uint64_t chunk=(n>>3)&~(uint64_t)511; uint32_t len=512;
        if (chunk+len>v->mftbmp.initialized) len=(uint32_t)(v->mftbmp.initialized-chunk);
        TRY(stream_read(v,&v->mftbmp,chunk,v->bits,len));
        for (;n<bits && (n>>3)<chunk+len;n++)
            if (!(v->bits[(n>>3)-chunk]&(1u<<(n&7)))) { found=n; break; }
    }
    if (found==UINT64_MAX) { TRY(mft_extend(v)); found=records; }
    /* Probed in extrec: the callers' base records (filerec, dirrec) stay intact. */
    TRY(stream_read(v,&v->mft,found*v->record_size,v->extrec,v->record_size));
    uint16_t old=0;
    if (equal(v->extrec,"FILE",4) && !fixup(v->extrec,v->record_size,"FILE")) {
        if (u16(v->extrec+22)&1) return IO; /* bitmap says free, record says in use */
        old=u16(v->extrec+16);
    }
    *seq=old ? old : 1; *number=found;
    /* fx-ntfswrite round 3: the journal's record table grows (room first). */
    if (v->undo.state==UNDO_RECORD) TRY(run_room(v,&v->undov,v->undo.recs+1));
    int e=bitmap_rmw(v,&v->mftbmp,found,1,true);
    if (e) { bitmap_rmw(v,&v->mftbmp,found,1,false); return e; }
    if (v->undo.state==UNDO_RECORD) run_at(&v->undov,v->undo.recs++)->vcn=found|(uint64_t)*seq<<48;
    return 0;
}
/* The sequence number mft_release gives a record it takes out of use. */
static uint16_t seq_after(uint16_t seq) { seq=(uint16_t)(seq+1); return seq==0xffff ? 1 : seq; }
/* *gone: the record left use on disk (only its bitmap bit may remain). */
static int mft_release(struct ntfs_ro *v, uint64_t number, uint8_t *rec, bool *gone)
{
    uint16_t seq=seq_after(u16(rec+16));
    put16(rec+16,seq); put16(rec+22,(uint16_t)(u16(rec+22)&~1u));
    TRY(record_store(v,number,rec)); *gone=true;
    TRY(bitmap_rmw(v,&v->mftbmp,number,1,false));
    for (uint32_t i=0;v->undo.state!=UNDO_OFF && i<v->undo.recs;i++)
        if ((run_at(&v->undov,i)->vcn&REF_MASK)==number) { run_at(&v->undov,i)->vcn=run_at(&v->undov,v->undo.recs-1)->vcn; v->undo.recs--; i--; }
    return 0;
}
static int mft_free(struct ntfs_ro *v, uint64_t number, uint8_t *rec) { bool gone; return mft_release(v,number,rec,&gone); }
/* Opens the journal of an operation on the file in v->filerec. */
static void undo_begin(struct ntfs_ro *v)
{
    zero(&v->undo,sizeof(v->undo)); v->undo.state=UNDO_RECORD;
    copy(v->undorec,v->filerec,v->record_size);
}
/* Undoes an operation that failed before its commit point, or whose commit
 * is being taken back: the file record as it was (restore: its reference,
 * when a changed image may have been stored), durable first, then the
 * records and clusters it no longer references are freed. The list
 * cleanups of the abandoned base are dropped (the old extension records
 * are the ones the restored base lists). Anything left undone marks the
 * volume for chkdsk. */
/* Frees what the journal noted, records then clusters, behind a barrier,
 * and closes it (fx-ntfswrite: also the local journal of ix_root_move). */
static int undo_free(struct ntfs_ro *v, int first)
{
    uint32_t recs=v->undo.recs, runs=v->undo.runs; bool overflow=v->undo.overflow;
    v->undo.state=UNDO_OFF;
    for (uint32_t i=recs;!first && i>0;i--) {
        uint64_t r=run_at(&v->undov,i-1)->vcn;
        /* Stored in use: freed as a record; never stored: only its bit. */
        first=record_read(v,r,v->oldrec,true) ? bitmap_rmw(v,&v->mftbmp,r&REF_MASK,1,false) : mft_free(v,r&REF_MASK,v->oldrec);
    }
    for (uint32_t i=0;!first && i<runs;i++) first=free_run_bits(v,v->undo.lcn[i],v->undo.len[i]);
    if (!first) first=wflush(v);
    zero(&v->undo,sizeof(v->undo));
    if (first || overflow) v->keep_dirty=true;
    return first;
}
static int undo_rollback(struct ntfs_ro *v, uint64_t restore)
{
    int first=0;
    v->undo.state=UNDO_OFF;
    zero(&v->cleanup,sizeof(v->cleanup)); v->newref_count=0;
    if (restore) {
        copy(v->filerec,v->undorec,v->record_size);
        first=record_store(v,restore&REF_MASK,v->filerec);
        if (!first) first=wflush(v);
    }
    return undo_free(v,first);
}

/* ---- attribute lists and extension records (fx-bc-ntfsw phase 2) ----
 * Layout written (Windows/ntfs-3g): the base record keeps $STANDARD_
 * INFORMATION, $ATTRIBUTE_LIST, the names and the resident attributes; a
 * non-resident attribute that no longer fits, or any one of a file that
 * already has a list, is written as extents in fresh extension records
 * (base reference set, one extent per record). The list is derived data:
 * list_build rebuilds it from the records themselves, sorted by type, name
 * and lowest VCN (resident in the base when it fits, else non-resident).
 * Crash order: new extension records (and a new non-resident list) are
 * durable before the base record that lists them; the stale extents in old
 * extension records are stripped, and emptied records freed, only after the
 * base is durable (base_store). Clusters are shared by old and new extents
 * and are never freed by that cleanup. */
/* The current list of rec as a view (fx-ntfswrite round 3: any length): a
 * resident value in place, a non-resident one through v->oldlist. */
static int list_current(struct ntfs_ro *v, const uint8_t *rec, struct lview *l, bool *nonres)
{
    const uint8_t *a; TRY(find_attr(rec,0x20,"",0,false,&a));
    zero(l,sizeof(*l)); if (nonres) *nonres=false;
    if (!a) return 0;
    if (!a[8]) { l->flat=a+u16(a+20); l->len=u32(a+16); return 0; }
    TRY(stream_of(v,&v->oldliststream,a));
    if (v->oldliststream.initialized<v->oldliststream.size) return UNSUP;
    l->s=&v->oldliststream; l->win=v->oldlist; l->len=v->oldliststream.size;
    if (nonres) *nonres=true;
    return 0;
}
/* fx-ntfswrite: the record holding attribute type/name (its extent at VCN
 * 0) according to the list of base record base. */
static int list_find(struct ntfs_ro *v, const uint8_t *base, uint32_t type, const char *name, uint64_t *ref)
{
    struct lview l; TRY(list_current(v,base,&l,0));
    for (uint64_t off=0,next;off<l.len;off=next) {
        const uint8_t *e; TRY(lview_at(v,&l,off,&e)); next=off+u16(e+4);
        if (lentry_named(e,type,name) && !u64(e+8)) { *ref=u64(e+16); return 0; }
    }
    return -NTFS_RO_ENOENT;
}
/* ---- fx-ntfswrite round 3: list rebuilds of any size ------------------
 * A rebuild collects the entries (the base's own attributes, the old list's
 * entries for other records, the attributes of the records this operation
 * wrote) into LCHUNK chunks, sorts them (heap sort, by type, upcased name,
 * lowest VCN as before) and writes the sorted list resident or in fresh
 * clusters through a LIST_MAX staging buffer. What the old list loses is
 * described by a drop: every extent of one attribute (all), or the extents
 * of one attribute meeting one of up to RW_RANGES VCN ranges (an incremental
 * rewrite, nr_spill). */
/* last: the last VCN of the attribute's last listed extent as it is on
 * disk (its list entry alone cannot say; UINT64_MAX: unknown or dropped). */
struct ldrop { uint32_t type; const char *name; bool all; uint32_t n; uint64_t lo[RW_RANGES], hi[RW_RANGES], last; };
static bool ldrop_hits(const struct ldrop *d, uint64_t lo, uint64_t hi)
{
    if (d->all) return true;
    for (uint32_t i=0;i<d->n;i++) if (lo<=d->hi[i] && d->lo[i]<=hi) return true;
    return false;
}
/* Ranges arrive in VCN order: adjacent or overlapping ones merge; past
 * RW_RANGES the last one grows over the gap (extents in it are rewritten
 * unchanged: correct, only more work). */
static void ldrop_add(struct ldrop *d, uint64_t lo, uint64_t hi)
{
    if (d->n && (d->hi[d->n-1]==UINT64_MAX || lo<=d->hi[d->n-1]+1 || d->n==RW_RANGES)) {
        if (hi>d->hi[d->n-1]) d->hi[d->n-1]=hi;
        return;
    }
    d->lo[d->n]=lo; d->hi[d->n++]=hi;
}
struct lbuild { uint32_t n, chunk, off; uint64_t bytes; };
static uint8_t *lraw_at(struct ntfs_ro *v, uint32_t pos) { return v->lraw[pos>>16]+(pos&0xffffu); }
static uint32_t *lorder_at(struct ntfs_ro *v, uint32_t i)
{ return (uint32_t *)v->lorder[i/(LCHUNK/4u)]+i%(LCHUNK/4u); }
static int lchunk_err(const struct ntfs_ro *v) { return v->pages.alloc ? -NTFS_RO_ENOMEM : UNSUP; }
/* Appends one entry (el bytes at e) to the build. */
static int lbuild_add(struct ntfs_ro *v, struct lbuild *b, const uint8_t *e, uint32_t el)
{
    if (b->bytes+el>LIST_LIMIT || b->n>=LORDER) return -NTFS_RW_EFBIG;
    if (b->off+el>LCHUNK) { b->chunk++; b->off=0; }
    uint8_t *c=lchunk(v,v->lraw,&v->lraw_n,LCHUNKS,b->chunk);
    if (!c) return lchunk_err(v);
    if (!lchunk(v,v->lorder,&v->lorder_n,(uint32_t)(sizeof(v->lorder)/sizeof(v->lorder[0])),b->n/(LCHUNK/4u))) return lchunk_err(v);
    copy(c+b->off,e,el);
    *lorder_at(v,b->n++)=b->chunk<<16|b->off;
    b->off+=el; b->bytes+=el;
    return 0;
}
static uint32_t list_entry_len(uint32_t nl) { return align8(26+nl*2); }
static int list_entry_add(struct ntfs_ro *v, struct lbuild *b, const uint8_t *a, uint64_t ref)
{
    uint32_t nl=a[9], len=list_entry_len(nl);
    uint8_t *e=v->lentry; zero(e,len);
    put32(e,u32(a)); put16(e+4,(uint16_t)len); e[6]=(uint8_t)nl; e[7]=26;
    put64(e+8,a[8] ? u64(a+16) : 0); put64(e+16,ref); put16(e+24,u16(a+14));
    for (uint32_t i=0;i<nl;i++) put16(e+26+i*2,u16(a+u16(a+10)+i*2));
    return lbuild_add(v,b,e,len);
}
/* Adds every attribute of rec (except the list itself) as entries. */
static int list_entries_of(struct ntfs_ro *v, struct lbuild *b, const uint8_t *rec, uint64_t ref)
{
    uint32_t end=u32(rec+24), pos=u16(rec+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(rec,end,pos,&a)); if (!a) return 0;
        if (u32(a)!=0x20) TRY(list_entry_add(v,b,a,ref));
        pos+=u32(a+4);
    }
    return UNSUP;
}
static int entry_cmp(struct ntfs_ro *v, const uint8_t *x, const uint8_t *y)
{
    if (u32(x)!=u32(y)) return u32(x)<u32(y) ? -1 : 1;
    uint32_t n=x[6]<y[6] ? x[6] : y[6];
    for (uint32_t i=0;i<n;i++) {
        uint16_t p=upc(v,u16(x+x[7]+i*2)), q=upc(v,u16(y+y[7]+i*2));
        if (p!=q) return p<q ? -1 : 1;
    }
    if (x[6]!=y[6]) return x[6]<y[6] ? -1 : 1;
    return u64(x+8)<u64(y+8) ? -1 : u64(x+8)>u64(y+8) ? 1 : 0;
}
static bool lorder_less(struct ntfs_ro *v, uint32_t i, uint32_t j)
{ return entry_cmp(v,lraw_at(v,*lorder_at(v,i)),lraw_at(v,*lorder_at(v,j)))<0; }
static void lorder_swap(struct ntfs_ro *v, uint32_t i, uint32_t j)
{ uint32_t t=*lorder_at(v,i); *lorder_at(v,i)=*lorder_at(v,j); *lorder_at(v,j)=t; }
static void lorder_sift(struct ntfs_ro *v, uint32_t root, uint32_t n)
{
    for (;;) {
        uint32_t big=root, l=2*root+1, r=l+1;
        if (l<n && lorder_less(v,big,l)) big=l;
        if (r<n && lorder_less(v,big,r)) big=r;
        if (big==root) return;
        lorder_swap(v,root,big); root=big;
    }
}
static void lorder_sort(struct ntfs_ro *v, uint32_t n)
{
    for (uint32_t i=n/2;i>0;i--) lorder_sift(v,i-1,n);
    for (uint32_t i=n;i>1;i--) { lorder_swap(v,0,i-1); lorder_sift(v,0,i-1); }
}
/* Bytes [off, off+n) of the sorted list into out (n <= LIST_MAX). */
static void lbuild_copy(struct ntfs_ro *v, const struct lbuild *b, uint64_t off, uint8_t *out, uint32_t n)
{
    uint64_t at=0;
    for (uint32_t i=0;i<b->n && n;i++) {
        const uint8_t *e=lraw_at(v,*lorder_at(v,i)); uint32_t el=u16(e+4);
        if (at+el<=off) { at+=el; continue; }
        uint32_t from=off>at ? (uint32_t)(off-at) : 0, take=el-from; if (take>n) take=n;
        copy(out,e+from,take); out+=take; n-=take; off+=take; at+=el;
    }
}
/* Schedules the removal of an attribute instance (all: every attribute
 * type/name) from extension record ref, once the base is durable. */
static int cleanup_add(struct ntfs_ro *v, uint64_t ref, uint32_t type, const char *name, uint16_t id, bool all)
{
    TRY(vec_set(v,&v->cleanv,v->cleanup.count,ref,(uint64_t)(uintptr_t)name,
                type|(uint64_t)id<<32|(uint64_t)(all ? 1 : 0)<<48));
    v->cleanup.count++; v->cleanup.pending=true; return 0;
}
/* Rebuilds the list of base record rec from rec itself, the old list's
 * entries for other records except what d drops (scheduled for removal
 * from their records) and v->newv. Removes the list when every attribute is
 * back in the base. */
/* fx-ntfswrite round 3: whether the record an old list entry names still
 * holds that attribute instance (same type, name, instance and lowest VCN).
 * The list is derived data: a $FILE_NAME names_unlink stripped from an
 * extension record is no longer listed, and a record left with no attribute
 * at all is freed by the list cleanup (round 2 re-derived every entry from
 * the records, which bounded the records a list could name). v->verrec
 * keeps the record read last. */
static int lentry_live(struct ntfs_ro *v, const uint8_t *x, uint64_t base, bool *live)
{
    uint64_t ref=u64(x+16); *live=false;
    if (v->verref!=ref) { v->verref=0; TRY(record_read(v,ref,v->verrec,true)); v->verref=ref; }
    if (u64(v->verrec+32)!=base) return IO;
    uint32_t used=u32(v->verrec+24), pos=u16(v->verrec+20); bool any=false;
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(v->verrec,used,pos,&a)); if (!a) break;
        any=true; pos+=u32(a+4);
        if (u32(a)!=u32(x) || u16(a+14)!=u16(x+24) || a[9]!=x[6] || (a[8] ? u64(a+16) : 0)!=u64(x+8)) continue;
        bool same=true;
        for (uint32_t k=0;k<a[9] && same;k++) same=u16(a+u16(a+10)+k*2)==u16(x+x[7]+k*2);
        if (same) { *live=true; return 0; }
    }
    return any ? 0 : cleanup_add(v,ref,0,"",0,false);
}
static int list_build_once(struct ntfs_ro *v, uint8_t *rec, uint64_t base, const struct ldrop *d)
{
    struct lview l; bool old_nonres; TRY(list_current(v,rec,&l,&old_nonres));
    v->verref=0;
    struct lbuild b={0,0,0,0};
    uint32_t marks=v->cleanup.count; bool pending=v->cleanup.pending;
    int e=list_entries_of(v,&b,rec,base);
    uint32_t base_n=b.n;
    /* The old list: an extent's last VCN is the next extent's first one
     * less one, so each entry of d's attribute waits for the next. */
    bool held=false; uint64_t hlo=0;
    for (uint64_t off=0,next;!e && off<l.len;off=next) {
        const uint8_t *x; e=lview_at(v,&l,off,&x); if (e) break;
        next=off+u16(x+4);
        bool mine=d && lentry_named(x,d->type,d->name);
        if (mine && held) {
            const uint8_t *h=v->lentry+ENTRY_MAX_BYTES/2; uint64_t lo=u64(x+8);
            if (lo<=hlo) { e=IO; break; }
            e=ldrop_hits(d,hlo,lo-1) ? cleanup_add(v,u64(h+16),d->type,d->name,u16(h+24),false) : lbuild_add(v,&b,h,u16(h+4));
            held=false; if (e) break;
        }
        if ((u64(x+16)&REF_MASK)==(base&REF_MASK)) {
            /* The base's own entries come from rec; it may hold an extent. */
            if (mine) { held=false; hlo=u64(x+8); }
            continue;
        }
        if (mine) {
            if (d->all) { e=cleanup_add(v,u64(x+16),d->type,d->name,u16(x+24),true); continue; }
            /* Kept aside: the window may move before its end is known. */
            copy(v->lentry+ENTRY_MAX_BYTES/2,x,u16(x+4)); held=true; hlo=u64(x+8);
            continue;
        }
        bool live; e=lentry_live(v,x,base,&live);
        if (!e && live) e=lbuild_add(v,&b,x,u16(x+4));
    }
    if (!e && held) {
        const uint8_t *h=v->lentry+ENTRY_MAX_BYTES/2;
        e=ldrop_hits(d,hlo,d->last) ? cleanup_add(v,u64(h+16),d->type,d->name,u16(h+24),false) : lbuild_add(v,&b,h,u16(h+4));
    }
    for (uint32_t i=0;!e && i<v->newref_count;i++) {
        uint64_t r=run_at(&v->newv,i)->vcn;
        e=record_read(v,r,v->oldrec,true);
        if (!e) e=list_entries_of(v,&b,v->oldrec,r);
    }
    if (e) { v->cleanup.count=marks; v->cleanup.pending=pending; lchunks_trim(v); return e; }
    lorder_sort(v,b.n);
    uint32_t len=(uint32_t)b.bytes;
    /* Room first (nothing changes on ENOSPC): the old list's space is reused. */
    const uint8_t *a; e=find_attr(rec,0x20,"",0,false,&a);
    uint32_t avail=e ? 0 : v->record_size-u32(rec+24)+(a ? u32(a+4) : 0);
    if (!e && b.n!=base_n && align8(24+len)>avail && 88>avail) e=ENOSPC_;
    if (e) { v->cleanup.count=marks; v->cleanup.pending=pending; lchunks_trim(v); return e; }
    if (a) {
        if (old_nonres) {
            /* The durable list is freed after the new base is durable; a list
             * made earlier in this operation was never referenced on disk. */
            if (v->cleanup.free_list) e=free_clusters(v,&v->oldliststream,0);
            else { e=stream_assign(v,&v->liststream,&v->oldliststream); v->cleanup.free_list=true; v->cleanup.pending=true; }
        }
        if (!e) e=rec_remove_attr(v,rec,(uint32_t)(a-rec));
    }
    if (e || b.n==base_n) { lchunks_trim(v); return e; } /* everything is in the base again: no list */
    if (len<=LIST_MAX) {
        lbuild_copy(v,&b,0,v->listbuf,len);
        e=attr_add_resident(v,rec,0x20,"",v->listbuf,len,0,0);
        if (e!=ENOSPC_) { lchunks_trim(v); return e; }
    }
    /* Too large for the base: a non-resident list in fresh clusters. */
    stream_clear(&v->freeacc); v->freeacc.present=1;
    e=alloc_clusters(v,&v->freeacc,(len+v->cluster-1) >> v->cluster_shift,false);
    if (e) { lchunks_trim(v); return e; }
    for (uint64_t off=0;!e && off<len;) {
        uint32_t take=len-off<LIST_MAX ? (uint32_t)(len-off) : LIST_MAX;
        lbuild_copy(v,&b,off,v->listbuf,take);
        e=stream_write(v,&v->freeacc,off,v->listbuf,take); off+=take;
    }
    lchunks_trim(v);
    if (!e && (len & (v->cluster-1))) e=stream_zero(v,&v->freeacc,len,v->freeacc.allocated-len);
    if (!e) { v->freeacc.size=v->freeacc.initialized=len; e=wflush(v); }
    if (!e) e=attr_add_nonresident(v,rec,0x20,"",&v->freeacc,0);
    if (e) free_clusters(v,&v->freeacc,0);
    return e;
}
static int ext_write_span(struct ntfs_ro *v, uint64_t base, uint32_t type, const char *name,
                          const struct stream *s, uint64_t lo, uint64_t end, uint16_t flags, uint8_t cunit);
/* A base record with no room for its list moves one complete non-resident
 * attribute (a descriptor, $DATA, an index allocation) to an extension
 * record, as Windows does when a base record fills. */
static int move_one_out(struct ntfs_ro *v, uint8_t *rec, uint64_t base)
{
    uint32_t used=u32(rec+24), pos=u16(rec+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(rec,used,pos,&a)); if (!a) break;
        uint32_t off=pos; pos+=u32(a+4);
        if (!a[8] || u32(a)==0x20 || u64(a+16) || a[9]>16) continue;
        if (stream_of(v,&v->movestream,a)) continue; /* an extent of a longer attribute */
        char name[17]; bool ascii=true;
        for (uint32_t k=0;k<a[9];k++) { uint16_t c=u16(a+u16(a+10)+k*2); if (!c || c>=0x80) ascii=false; name[k]=(char)c; }
        if (!ascii) continue;
        name[a[9]]=0;
        uint32_t type=u32(a); uint16_t flags=u16(a+12); uint8_t cunit=a[34];
        TRY(ext_write_span(v,base,type,name,&v->movestream,0,v->movestream.coverage,flags,cunit));
        TRY(wflush(v));
        return rec_remove_attr(v,rec,off);
    }
    /* Then the largest FILE_NAME (names may live in extension records;
     * ntfs-3g and Windows place them there in full records). */
    uint32_t best=0, best_len=0; used=u32(rec+24); pos=u16(rec+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(rec,used,pos,&a)); if (!a) break;
        if (u32(a)==0x30 && !a[8] && u32(a+4)>best_len) { best=pos; best_len=u32(a+4); }
        pos+=u32(a+4);
    }
    if (!best_len) return ENOSPC_;
    TRY(run_room(v,&v->newv,v->newref_count+1));
    uint64_t number; uint16_t seq; TRY(mft_alloc(v,&number,&seq));
    record_format(v,v->extrec,number,seq,1); put64(v->extrec+32,base); put16(v->extrec+18,0);
    uint32_t slot=u16(v->extrec+20);
    int e=rec_make_room(v,v->extrec,slot,(int32_t)best_len);
    if (!e) {
        copy(v->extrec+slot,rec+best,best_len);
        uint16_t id=u16(v->extrec+40); put16(v->extrec+slot+14,id); put16(v->extrec+40,(uint16_t)(id+1));
        e=record_store(v,number,v->extrec);
    }
    if (e) { bitmap_rmw(v,&v->mftbmp,number,1,false); return e; }
    run_at(&v->newv,v->newref_count++)->vcn=number|(uint64_t)seq<<48;
    TRY(wflush(v));
    return rec_remove_attr(v,rec,best);
}
static int list_build(struct ntfs_ro *v, uint8_t *rec, uint64_t base, const struct ldrop *d)
{
    for (uint32_t round=0;;round++) {
        int e=list_build_once(v,rec,base,d);
        if (e!=ENOSPC_ || round==8) return e;
        TRY(move_one_out(v,rec,base));
    }
}
static int record_raw(struct ntfs_ro *v, uint64_t number, uint8_t *p);
/* Strips from rec the attribute instance id of type/name, or (all) every
 * attribute type/name. */
static int rec_strip(struct ntfs_ro *v, uint8_t *rec, uint32_t type, const char *name, uint16_t id, bool all)
{
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        uint32_t used=u32(rec+24), pos=u16(rec+20); bool found=false;
        for (uint32_t k=0;k<ATTR_MAX;k++) {
            const uint8_t *a; TRY(attribute(rec,used,pos,&a)); if (!a) break;
            if (u32(a)==type && named(a,name) && (all || u16(a+14)==id)) { TRY(rec_remove_attr(v,rec,pos)); found=true; break; }
            pos+=u32(a+4);
        }
        if (!found || !all) return 0;
    }
    return 0;
}
/* After the base record is durable: stale extents leave old extension
 * records (emptied ones are freed) and an old non-resident list's clusters
 * are released. The items of one record are applied in one store; a record
 * an earlier item already freed (one past the listed sequence, not in use)
 * is skipped. */
static int list_cleanup(struct ntfs_ro *v)
{
    int first=0;
    for (uint32_t i=0;i<v->cleanup.count;) {
        uint64_t ref=run_at(&v->cleanv,i)->vcn; uint32_t j=i;
        int e=record_read(v,ref,v->oldrec,true);
        if (e && !record_raw(v,ref&REF_MASK,v->oldrec) && !(u16(v->oldrec+22)&1) &&
            u16(v->oldrec+16)==seq_after((uint16_t)(ref>>48))) { while (j<v->cleanup.count && run_at(&v->cleanv,j)->vcn==ref) j++; i=j; continue; }
        for (;j<v->cleanup.count && run_at(&v->cleanv,j)->vcn==ref;j++) {
            const struct run *c=run_at(&v->cleanv,j);
            if (!e) e=rec_strip(v,v->oldrec,(uint32_t)c->length,(const char *)(uintptr_t)c->lcn,(uint16_t)(c->length>>32),(c->length>>48)&1);
        }
        if (!e) e=u32(v->oldrec+u16(v->oldrec+20))==0xffffffffu ? mft_free(v,ref&REF_MASK,v->oldrec)
                                                                 : record_store(v,ref&REF_MASK,v->oldrec);
        if (e && !first) first=e;
        i=j;
    }
    if (v->cleanup.free_list) { int e=free_clusters(v,&v->liststream,0); if (e && !first) first=e; }
    zero(&v->cleanup,sizeof(v->cleanup));
    return first;
}
/* Stores a base record; a pending list cleanup follows once it is durable. */
static int base_store(struct ntfs_ro *v, uint64_t number, uint8_t *rec)
{
    TRY(record_store(v,number,rec));
    if (!v->cleanup.pending || v->undo.state!=UNDO_OFF) return 0; /* an open journal may still restore the old base */
    TRY(wflush(v));
    return list_cleanup(v);
}
/* A base record whose attribute set changed (names added or removed): its
 * list, if any, follows. */
static int list_touch(struct ntfs_ro *v, uint8_t *rec, uint64_t base)
{
    const uint8_t *a; TRY(find_attr(rec,0x20,"",0,false,&a));
    if (!a) return 0;
    v->newref_count=0;
    return list_build(v,rec,base,0);
}
/* Writes the VCNs [lo,end) of stream s of attribute type/name as extents in
 * fresh extension records of base, one extent per record, each as full as
 * it can be (fx-ntfswrite round 3: spans; an extent at VCN 0 even when
 * empty), appended to v->newv. */
static int ext_write_span(struct ntfs_ro *v, uint64_t base, uint32_t type, const char *name,
                          const struct stream *s, uint64_t lo, uint64_t end, uint16_t flags, uint8_t cunit)
{
    if (lo>=end && lo) return 0;
    uint32_t nl=0; while (name[nl]) nl++;
    uint64_t at=lo;
    do {
        TRY(run_room(v,&v->newv,v->newref_count+1));
        uint64_t number; uint16_t seq; TRY(mft_alloc(v,&number,&seq));
        record_format(v,v->extrec,number,seq,1); put64(v->extrec+32,base); put16(v->extrec+18,0);
        uint32_t mp=align8(nr_header(flags)+nl*2), cap=v->record_size-u32(v->extrec+24)-mp;
        uint64_t stop=at; int e=0;
        if (!encode_span(s,at,end,v->block2,cap,&stop,false) || (stop==at && at<end)) e=UNSUP;
        if (!e) e=attr_add_span(v,v->extrec,type,name,s,at,stop,flags,cunit,0);
        if (!e) e=record_store(v,number,v->extrec);
        if (e) { bitmap_rmw(v,&v->mftbmp,number,1,false); return e; }
        run_at(&v->newv,v->newref_count++)->vcn=number|(uint64_t)seq<<48;
        at=stop;
    } while (at<end);
    return 0;
}
/* The records ext_write_span would write for [lo,end): nothing is written. */
static int ext_count(struct ntfs_ro *v, const struct stream *s, uint64_t lo, uint64_t end, uint32_t nl, uint16_t flags,
                     uint64_t *count)
{
    *count=0;
    if (lo>=end && lo) return 0;
    uint32_t attrs=align8(48+(v->record_size/512+1)*2);
    uint32_t mp=align8(nr_header(flags)+nl*2), cap=v->record_size-(attrs+8)-mp;
    uint64_t at=lo;
    do {
        uint64_t stop=at;
        if (!encode_span(s,at,end,v->block2,cap,&stop,false) || (stop==at && at<end)) return UNSUP;
        (*count)++; at=stop;
    } while (at<end);
    return 0;
}
/* fx-ntfswrite round 3: whether extent a holds exactly the runs s has for
 * its VCNs (the attribute's own mapping pairs, decoded as segment does). */
static int runs_same(const uint8_t *a, const struct stream *s, bool *same)
{
    uint64_t vcn=u64(a+16), last=u64(a+24), prev=0;
    uint32_t pos=u16(a+32), end=u32(a+4);
    *same=false;
    if (pos<64 || pos>=end || last<vcn) return IO;
    uint32_t i=run_index(s,vcn);
    if (i==UINT32_MAX) return 0;
    while (pos<end) {
        uint8_t h=a[pos++]; if (!h) { *same=vcn==last+1; return 0; }
        uint32_t ln=h&15, dn=h>>4;
        if (!ln || ln>8 || dn>8 || !range(pos,ln+dn,end) || (a[pos+ln-1]&0x80)) return IO;
        uint64_t len=packed(a+pos,ln); pos+=ln;
        if (!len || !range(vcn,len,last+1)) return IO;
        uint64_t lcn=SPARSE;
        if (dn) {
            uint64_t delta=packed(a+pos,dn);
            if (a[pos+dn-1]&0x80) {
                if (dn<8) delta|=UINT64_MAX<<(dn*8);
                uint64_t magnitude=~delta+1; if (magnitude>prev) return IO;
                lcn=prev-magnitude;
            } else { if (delta>UINT64_MAX-prev) return IO; lcn=prev+delta; }
            prev=lcn;
        }
        pos+=dn;
        for (uint64_t at=vcn;at<vcn+len;) {
            if (i>=s->count) return 0;
            const struct run *r=run_at(s,i);
            if (at<r->vcn || at-r->vcn>=r->length) return 0;
            uint64_t take=r->vcn+r->length-at; if (take>vcn+len-at) take=vcn+len-at;
            if (lcn==SPARSE ? r->lcn!=SPARSE : (r->lcn==SPARSE || r->lcn+(at-r->vcn)!=lcn+(at-vcn))) return 0;
            at+=take; if (at==r->vcn+r->length) i++;
        }
        vcn+=len;
    }
    return IO; /* no terminator */
}
/* fx-ntfswrite round 3: an incremental rewrite of a listed attribute (ntfs-3g
 * 2026.9.28 attrib.c ntfs_attr_update_mapping_pairs rewrites the extents
 * from the first changed VCN on and keeps those before it; Linux v6.12.118
 * fs/ntfs3 attr_set_size/mi_pack_runs repack only the records whose runs
 * changed). Every extent of type/name the list names is compared with s
 * (runs_same): the one at VCN 0 always goes (it carries the sizes), every
 * other that changed goes, the rest stay where they are, untouched. The
 * replaced VCN ranges (d) are written to fresh extension records (copy on
 * write, as the whole attribute was before) and the base's list is rebuilt
 * with the kept extents and the new ones; a crash before the base is
 * stored leaves the old extents listed (the new records leak), after it the
 * old instances are stripped by the list cleanup. A file of any number of
 * runs is written at the cost of the extents a write touches. drop_bytes:
 * the list bytes the replaced extents' entries take. Extents the base
 * itself holds that are replaced are removed from rec here. */
static int nr_plan(struct ntfs_ro *v, uint8_t *rec, uint64_t base, uint32_t type, const char *name,
                   const struct stream *s, uint16_t flags, uint8_t cunit, struct ldrop *d, uint64_t *drop_bytes)
{
    struct lview l; TRY(list_current(v,rec,&l,0));
    zero(d,sizeof(*d)); d->type=type; d->name=name; d->last=UINT64_MAX; *drop_bytes=0;
    bool have=false; uint64_t plo=0, pref=0; uint16_t pid=0;
    for (uint64_t off=0,next;;off=next) {
        const uint8_t *e=0; bool end=off>=l.len;
        if (!end) { TRY(lview_at(v,&l,off,&e)); next=off+u16(e+4); if (!lentry_named(e,type,name)) continue; }
        else next=off;
        if (have) {
            uint64_t hi_list=end ? UINT64_MAX : u64(e+8)-1;
            if (!end && u64(e+8)<=plo) return IO;
            uint64_t nlo=end ? 0 : u64(e+8), nref=end ? 0 : u64(e+16); uint16_t nid=end ? 0 : u16(e+24);
            /* The record of the held extent (the view's window is not touched). */
            const uint8_t *rr=rec;
            if ((pref&REF_MASK)!=(base&REF_MASK)) {
                TRY(record_read(v,pref,v->extrec,true));
                if (u64(v->extrec+32)!=base) return IO;
                rr=v->extrec;
            }
            /* An instance the caller already took out of the base (a value
             * made non-resident) or a resident one (in an extension record:
             * data_ext_out) is replaced whole. */
            const uint8_t *a; TRY(find_attr(rr,type,name,pid,true,&a));
            bool same=false; uint64_t hi=hi_list;
            if (a && a[8]) {
                if (u64(a+16)!=plo) return IO;
                hi=u64(a+24);
                if (!end && hi!=hi_list) return IO;
                if (plo && u16(a+12)==flags && a[34]==cunit && hi!=UINT64_MAX && hi<s->coverage) TRY(runs_same(a,s,&same));
            } else if (a && plo) return IO;
            /* The last extent of a stream that grew past it is rewritten
             * with the new runs (packed as full as a record allows), as
             * ntfs-3g refills the last extent's record: never one record
             * per append. */
            if (end && hi+1<s->coverage) same=false;
            if (!same) ldrop_add(d,plo,end ? UINT64_MAX : hi);
            if (end) d->last=hi;
            plo=nlo; pref=nref; pid=nid;
        }
        if (end) break;
        have=true; plo=u64(e+8); pref=u64(e+16); pid=u16(e+24);
    }
    if (!have) ldrop_add(d,0,UINT64_MAX); /* not listed yet: written whole */
    /* The final ranges decide (merged ranges may cover unchanged extents):
     * the list bytes replaced, and the base's own replaced extents, which
     * leave rec here (list_build takes the base's entries from rec). */
    uint16_t base_ids[8]; uint32_t nbase=0;
    have=false;
    uint32_t hel=0;
    for (uint64_t off=0,next;;off=next) {
        const uint8_t *e=0; bool end=off>=l.len;
        if (!end) { TRY(lview_at(v,&l,off,&e)); next=off+u16(e+4); if (!lentry_named(e,type,name)) continue; }
        if (have && ldrop_hits(d,plo,end ? d->last : u64(e+8)-1)) {
            *drop_bytes+=hel;
            if ((pref&REF_MASK)==(base&REF_MASK)) { if (nbase==8) return UNSUP; base_ids[nbase++]=pid; }
        }
        if (end) break;
        have=true; plo=u64(e+8); hel=u16(e+4); pref=u64(e+16); pid=u16(e+24);
    }
    for (uint32_t i=0;i<nbase;i++) TRY(rec_strip(v,rec,type,name,base_ids[i],false));
    return 0;
}
static int nr_spill(struct ntfs_ro *v, uint8_t *rec, uint64_t base, uint32_t type, const char *name,
                    const struct stream *s, uint16_t flags, uint8_t cunit);
/* Writes the non-resident attribute type/name of the file whose base record
 * is rec (in memory, stored by the caller with base_store) from stream s. */
static int nr_commit(struct ntfs_ro *v, uint8_t *rec, uint64_t base, uint32_t type, const char *name,
                     const struct stream *s, uint16_t flags, uint8_t cunit)
{
    const uint8_t *list; TRY(find_attr(rec,0x20,"",0,false,&list));
    uint32_t off; int missing=rec_attr(rec,type,name,&off);
    if (missing && missing!=-NTFS_RO_ENOENT) return missing;
    if (!list) {
        int e=missing ? attr_add_span(v,rec,type,name,s,0,s->coverage,flags,cunit,0)
                      : attr_put_span(v,rec,off,s,0,s->coverage,flags,cunit);
        if (e!=ENOSPC_) return e;
    }
    return nr_spill(v,rec,base,type,name,s,flags,cunit);
}
/* Extension records: the attribute's extents go to fresh records, durable
 * before the base lists them. Without a list the whole attribute leaves
 * the base; with one, only the extents that changed are rewritten (nr_plan).
 * A list Windows could not hold (LIST_LIMIT) is refused with EFBIG before
 * anything is written. */
static int nr_spill(struct ntfs_ro *v, uint8_t *rec, uint64_t base, uint32_t type, const char *name,
                    const struct stream *s, uint16_t flags, uint8_t cunit)
{
    const uint8_t *list; TRY(find_attr(rec,0x20,"",0,false,&list));
    struct ldrop d;
    v->newref_count=0;
    if (!list) {
        uint32_t off; int missing=rec_attr(rec,type,name,&off);
        if (missing && missing!=-NTFS_RO_ENOENT) return missing;
        if (!missing) TRY(rec_remove_attr(v,rec,off));
        zero(&d,sizeof(d)); d.type=type; d.name=name; d.all=true; d.last=UINT64_MAX;
        TRY(ext_write_span(v,base,type,name,s,0,s->coverage,flags,cunit));
        TRY(wflush(v));
        return list_build(v,rec,base,&d);
    }
    uint64_t drop_bytes; TRY(nr_plan(v,rec,base,type,name,s,flags,cunit,&d,&drop_bytes));
    uint32_t nl=0; while (name[nl]) nl++;
    uint64_t records=0;
    for (uint32_t i=0;i<d.n;i++) {
        uint64_t end=d.hi[i]==UINT64_MAX || d.hi[i]+1>s->coverage ? s->coverage : d.hi[i]+1, k;
        if (d.lo[i]>end) end=d.lo[i];
        TRY(ext_count(v,s,d.lo[i],end,nl,flags,&k)); records+=k;
    }
    const uint8_t *la; TRY(find_attr(rec,0x20,"",0,false,&la));
    uint64_t old=la[8] ? u64(la+48) : u32(la+16);
    if (old-drop_bytes+records*list_entry_len(nl)>LIST_LIMIT) return -NTFS_RW_EFBIG;
    for (uint32_t i=0;i<d.n;i++) {
        uint64_t end=d.hi[i]==UINT64_MAX || d.hi[i]+1>s->coverage ? s->coverage : d.hi[i]+1;
        if (d.lo[i]>end) end=d.lo[i];
        TRY(ext_write_span(v,base,type,name,s,d.lo[i],end,flags,cunit));
    }
    TRY(wflush(v));
    return list_build(v,rec,base,&d);
}

/* ---- volume dirty flag and clock ---- */
static int volume_flag(struct ntfs_ro *v, bool dirty)
{
    TRY(record_read(v,v->volume_ref,v->auxrec,true));
    uint32_t off; TRY(rec_attr(v->auxrec,0x70,"",&off));
    uint8_t *a=v->auxrec+off; if (a[8] || u32(a+16)<12) return IO;
    uint8_t *info=a+u16(a+20); uint16_t flags=u16(info+10);
    if (dirty) flags|=1; else flags&=(uint16_t)~1u;
    put16(info+10,flags);
    /* Review fix 5: a barrier between the two copies, in both directions:
     * setting, the primary goes first; clearing, the copy goes first. Either
     * cut leaves $MFT dirty beside a different copy, which chkdsk repairs. */
    TRY(record_store_ordered(v,3,v->auxrec,!dirty,true));
    return wflush(v);
}
/* Empties $LogFile (every byte 0xFF), as ntfs-3g's ntfs_logfile_reset and
 * the Linux ntfs/ntfs3 drivers do before their first write: Windows then
 * finds no restart area, starts a new journal and never replays records
 * that predate these unjournaled changes. The mount already proved the old
 * journal clean. A log that is already empty (mkntfs, ntfs-3g, an earlier
 * CiukiOS mount) was verified to be 0xFF throughout and is left alone. */
static int log_reset(struct ntfs_ro *v)
{
    TRY(record_read(v,2,v->auxrec,false));
    TRY(build_stream(v,2|(uint64_t)u16(v->auxrec+16)<<48,0x80,"",&v->scratch));
    if (v->scratch.resident || v->scratch.initialized<v->scratch.size || v->scratch.size<8192) return IO;
    TRY(stream_read(v,&v->scratch,0,v->block2,4096));
    bool empty=true; for (uint32_t i=0;i<4096;i++) if (v->block2[i]!=0xff) empty=false;
    if (empty) return 0;
    for (uint32_t i=0;i<(size_t)INDEX_MAX;i++) v->block2[i]=0xff;
    for (uint64_t off=0;off<v->scratch.size;) {
        size_t take=v->scratch.size-off<(size_t)INDEX_MAX ? (size_t)(v->scratch.size-off) : (size_t)INDEX_MAX;
        TRY(stream_write(v,&v->scratch,off,v->block2,take)); off+=take;
    }
    return wflush(v);
}
/* First mutation of a mount: the dirty flag is durable first (any later
 * crash leaves a volume Windows checks with chkdsk), then the journal is
 * emptied, then the caller's writes follow. */
static int ensure_dirty(struct ntfs_ro *v)
{
    if (v->dirty_set) return 0;
    /* Review fixes 2: a failed set (primary written, copy not) is taken back:
     * the mount found the volume clean. */
    int e=volume_flag(v,true);
    if (e) { volume_flag(v,false); return e; }
    v->dirty_set=true;
    return log_reset(v);
}

/* ---- $I30 index engine (B+ tree over INDEX_ROOT + INDEX_ALLOCATION) ---- */
/* fx-ntfswrite: $INDEX_ROOT is edited in the record that holds it. An
 * attribute list may have moved it out of the base: libntfs-3g (2026.9.28,
 * libntfs-3g/index.c ntfs_ir_reparent) moves the root to an extension record
 * when the base has no room left for it, and Linux v6.12.118
 * fs/ntfs3/index.c indx_get_root/indx_insert_into_root resize the root in
 * whichever record (mft_inode) ni_find_attr returns. v->rootref names that
 * record (0: the base, v->dirrec); v->rootrec holds it. The base keeps
 * $STANDARD_INFORMATION, the list, the bitmap bits and the allocation runs
 * it already held; $INDEX_ALLOCATION and $BITMAP are loaded through the list
 * (their first extent may stay in the base and the rest continue in
 * extension records, as Windows and ntfs-3g write long runlists). */
/* fx-ntfswrite round 2: the engine edits view indexes too ($Secure's $SII
 * and $SDH, libntfs-3g index.c ntfs_ie_add for entersecurity_indexes): an
 * is the index's attribute name, keylen 0 for $I30 (FILE_NAME keys,
 * COLLATION_FILE_NAME), 4 for $SII (COLLATION_NTOFS_ULONG), 8 for $SDH
 * (COLLATION_NTOFS_SECURITY_HASH: hash, then id) and, fx-ntfsbeta, 12 for
 * $Extend\$Reparse:$R and 16 for $Extend\$ObjId:$O (COLLATION_NTOFS_ULONGS);
 * view entries carry their data after the key (data offset and length at
 * the entry's start). */
static const char IX_I30[]="$I30", IX_SII[]="$SII", IX_SDH[]="$SDH", IX_O[]="$O", IX_R[]="$R";
struct ix { struct ntfs_ro *v; uint64_t ref; uint32_t root, unit; bool large; const char *an; uint32_t keylen; };
static uint8_t *ix_rec(const struct ix *x) { return x->v->rootref ? x->v->rootrec : x->v->dirrec; }
static int list_find(struct ntfs_ro *v, const uint8_t *base, uint32_t type, const char *name, uint64_t *ref);
static int ix_refresh(struct ix *x)
{
    struct ntfs_ro *v=x->v; uint32_t off; uint8_t *rec=ix_rec(x);
    int found=rec_attr(rec,0x90,x->an,&x->root);
    if (found==-NTFS_RO_ENOENT) return IO; /* ix_open located it */
    TRY(found);
    const uint8_t *a=rec+x->root; if (a[8] || u32(a+16)<32) return IO;
    const uint8_t *rv=a+u16(a+20);
    /* fx-ntfsbeta: 12- and 16-byte keys are $Extend's $R and $O,
     * COLLATION_NTOFS_ULONGS (0x13). */
    uint32_t type=x->keylen ? 0 : 0x30, rule=!x->keylen ? 1 : x->keylen==4 ? 0x10 : x->keylen==8 ? 0x12 : 0x13;
    if (u32(rv)!=type || u32(rv+4)!=rule || u32(rv+8)!=v->index_size) return IO;
    x->large=(rv[16+12]&1)!=0;
    /* Without a list, $INDEX_ALLOCATION in the base is re-read from it.
     * With one, it stays as ix_open loaded it through the list (or as
     * nr_commit, which then always writes it to extension records, left it). */
    const uint8_t *list; TRY(find_attr(v->dirrec,0x20,"",0,false,&list));
    if (!list && !rec_attr(v->dirrec,0xa0,x->an,&off)) {
        if (v->dirrec[off+8]!=1) return IO;
        TRY(stream_of(v,&v->ix_alloc,v->dirrec+off));
    }
    if (v->ix_alloc.present && (v->ix_alloc.resident || v->ix_alloc.size & (v->index_size-1) ||
                                v->ix_alloc.initialized!=v->ix_alloc.size)) return IO;
    if (x->large && !v->ix_alloc.present) return IO;
    return 0;
}
enum { BITS_NONE, BITS_BASE, BITS_NONRES, BITS_EXT };
/* The $I30 bitmap of the directory, wherever it lives (resident in the base,
 * non-resident, or resident in an extension record), into v->ixbits. */
static int ix_bits_load(struct ix *x)
{
    struct ntfs_ro *v=x->v; uint32_t off;
    if (v->ixbits_dirty && v->ixbits_dir==x->ref && v->ixbits_an==x->an) return 0;
    v->ixbits_dir=x->ref; v->ixbits_an=x->an; v->ixbits_dirty=false; v->ixbits_len=0; v->ixbits_kind=BITS_NONE;
    const uint8_t *list; TRY(find_attr(v->dirrec,0x20,"",0,false,&list));
    if (!rec_attr(v->dirrec,0xb0,x->an,&off) && (!v->dirrec[off+8] || !list)) {
        const uint8_t *a=v->dirrec+off;
        if (!a[8]) {
            uint32_t len=u32(a+16); if (len>IXBITS_MAX) return UNSUP;
            copy(v->ixbits,a+u16(a+20),len); v->ixbits_len=len; v->ixbits_kind=BITS_BASE; return 0;
        }
        TRY(stream_of(v,&v->ix_bmp,a));
    } else {
        /* Through the list: an extension record, or extents of a
         * non-resident bitmap that continue past the base. */
        int e=build_stream(v,x->ref,0xb0,x->an,&v->ix_bmp);
        if (e==-NTFS_RO_ENOENT) return 0;
        TRY(e);
        if (v->ix_bmp.resident) {
            if (v->ix_bmp.size>IXBITS_MAX) return UNSUP;
            copy(v->ixbits,v->ix_bmp.value,(size_t)v->ix_bmp.size);
            v->ixbits_len=(uint32_t)v->ix_bmp.size; v->ixbits_kind=BITS_EXT; return 0;
        }
    }
    if (v->ix_bmp.size>IXBITS_MAX) return UNSUP;
    TRY(stream_read(v,&v->ix_bmp,0,v->ixbits,(size_t)v->ix_bmp.size));
    v->ixbits_len=(uint32_t)v->ix_bmp.size; v->ixbits_kind=BITS_NONRES; return 0;
}
static int ix_open_index(struct ntfs_ro *v, struct ix *x, uint64_t dir_ref, const char *an, uint32_t keylen)
{
    zero(x,sizeof(*x)); x->v=v; x->ref=dir_ref; x->an=an; x->keylen=keylen;
    if (v->ixbits_dirty && (v->ixbits_dir!=dir_ref || v->ixbits_an!=an)) return IO; /* never drop another index's bits */
    v->rootref=0; v->ixan=an;
    TRY(record_read(v,dir_ref,v->dirrec,true));
    if (!keylen && !(u16(v->dirrec+22)&2)) return -NTFS_RO_ENOTDIR;
    TRY(rec_writable(v->dirrec));
    x->unit=v->index_size<v->cluster ? 512 : v->cluster;
    stream_clear(&v->ix_alloc);
    const uint8_t *list; uint32_t off; TRY(find_attr(v->dirrec,0x20,"",0,false,&list));
    if (list) {
        int e=build_stream(v,dir_ref,0xa0,an,&v->ix_alloc);
        if (e==-NTFS_RO_ENOENT) stream_clear(&v->ix_alloc); else TRY(e);
        if (rec_attr(v->dirrec,0x90,an,&off)) {
            uint64_t where; TRY(list_find(v,v->dirrec,0x90,an,&where));
            TRY(record_read(v,where,v->rootrec,true));
            if (u64(v->rootrec+32)!=dir_ref) return IO;
            v->rootref=where;
        }
    }
    TRY(ix_refresh(x));
    return ix_bits_load(x);
}
static int ix_open(struct ntfs_ro *v, struct ix *x, uint64_t dir_ref) { return ix_open_index(v,x,dir_ref,IX_I30,0); }
/* Reloads the directory's records after a failed commit left the images in
 * memory unreliable. */
static int ix_reload(struct ix *x)
{
    struct ntfs_ro *v=x->v;
    TRY(record_read(v,x->ref,v->dirrec,true));
    if (v->rootref) TRY(record_read(v,v->rootref,v->rootrec,true));
    return ix_refresh(x);
}
static uint8_t *ix_root_header(struct ix *x)
{ uint8_t *a=ix_rec(x)+x->root; return a+u16(a+20)+16; }
/* Loads a node: root header (in its record) or an INDX block (into v->index). */
static int ix_load(struct ix *x, uint64_t vcn, uint8_t **h, uint32_t *start, uint32_t *end)
{
    struct ntfs_ro *v=x->v;
    if (vcn==ROOT_VCN) {
        *h=ix_root_header(x);
        uint32_t bytes=u32(ix_rec(x)+x->root+16)-16;
        TRY(index_header(*h,bytes,start,end)); return 0;
    }
    if (!v->ix_alloc.present || vcn>UINT64_MAX/x->unit) return IO;
    uint64_t off=vcn*x->unit; if (off & (v->index_size-1)) return IO;
    TRY(stream_read(v,&v->ix_alloc,off,v->index,v->index_size));
    TRY(fixup(v->index,v->index_size,"INDX"));
    if (u64(v->index+16)!=vcn) return IO;
    *h=v->index+24; TRY(index_header(*h,v->index_size-24,start,end));
    if (*start+24 < u16(v->index+4)+u16(v->index+6)*2u) return IO;
    return 0;
}
static int ix_store_block(struct ix *x, uint8_t *block)
{
    struct ntfs_ro *v=x->v; uint16_t usn;
    copy(v->staging,block,v->index_size);
    TRY(fixup_apply(v->staging,v->index_size,&usn));
    put16(block+u16(block+4),usn);
    return stream_write(v,&v->ix_alloc,u64(block+16)*x->unit,v->staging,v->index_size);
}
/* Root bookkeeping: allocated_size follows index_length, the attribute
 * value follows the header (16 + allocated_size). */
static int ix_root_fit(struct ix *x)
{
    struct ntfs_ro *v=x->v; uint8_t *h=ix_root_header(x), *rec=ix_rec(x); uint32_t len=u32(h+4);
    put32(h+8,len);
    uint8_t *a=rec+x->root; uint32_t voff=u16(a+20);
    TRY(rec_resize_attr(v,rec,x->root,align8(voff+16+len)));
    a=rec+x->root; put32(a+16,16+len);
    zero(a+voff+16+len,align8(voff+16+len)-voff-16-len);
    return ix_refresh(x);
}
static int ix_root_room(struct ix *x, uint32_t *room)
{
    struct ntfs_ro *v=x->v; uint8_t *h=ix_root_header(x);
    uint32_t used=u32(ix_rec(x)+24), spare=v->record_size-used;
    *room=(u32(h+8)-u32(h+4))+(spare>8 ? spare-8 : 0); return 0;
}
/* Stores the extension record that holds the root: its current on-disk
 * image with this root, since the record's other attributes may have
 * changed meanwhile (a list cleanup strips stale extents from the records
 * it no longer lists). The only concurrent changes are removals, so the
 * root always fits. */
static int root_store(struct ntfs_ro *v)
{
    if (!v->rootref) return 0;
    uint32_t mine, off; TRY(rec_attr(v->rootrec,0x90,v->ixan,&mine));
    const uint8_t *a=v->rootrec+mine; uint32_t len=u32(a+4);
    TRY(record_read(v,v->rootref,v->rootio,true));
    if (u64(v->rootio+32)!=u64(v->rootrec+32)) return IO;
    TRY(rec_attr(v->rootio,0x90,v->ixan,&off));
    TRY(rec_resize_attr(v,v->rootio,off,len));
    copy(v->rootio+off,a,len);
    TRY(record_store(v,v->rootref&REF_MASK,v->rootio));
    copy(v->rootrec,v->rootio,v->record_size);
    return 0;
}
/* Ordering points of structural index changes (docs/validation/fx-bc-ntfsw.md,
 * "Crash ordering"). The directory record (root, $I30 bitmap, allocation
 * runs) is stored behind a flush, so every block it references is durable
 * first; a node is committed with a flush after it. */
static int ix_bits_store(struct ntfs_ro *v, uint64_t dir);
static int ix_commit_root(struct ix *x)
{
    struct ntfs_ro *v=x->v;
    TRY(ix_root_fit(x)); TRY(ix_bits_store(v,x->ref)); TRY(ix_refresh(x)); TRY(wflush(v));
    TRY(base_store(v,x->ref&REF_MASK,v->dirrec)); v->root_stores++;
    if (!v->rootref) return wflush(v);
    /* fx-ntfswrite: a root in an extension record follows the base, which
     * maps every block the root may now point to (bitmap bits and runs); a
     * block is unmapped only after the node that pointed to it was
     * committed, so this order never leaves a root pointing outside the
     * allocation. */
    TRY(wflush(v)); TRY(root_store(v)); TRY(ix_refresh(x));
    return wflush(v);
}
static int ix_commit(struct ix *x, uint64_t vcn)
{
    if (vcn==ROOT_VCN) return ix_commit_root(x);
    TRY(ix_store_block(x,x->v->index)); return wflush(x->v);
}
/* Inserts n bytes at pos of the node loaded by ix_load (*h). The root grows
 * its attribute; a block must already have room. */
static int ix_insert_bytes(struct ix *x, uint64_t vcn, uint8_t **h, uint32_t pos, const uint8_t *bytes, uint32_t n)
{
    struct ntfs_ro *v=x->v; uint32_t end=u32(*h+4);
    if (pos>end) return IO;
    uint32_t allocated=u32(*h+8);
    if (vcn==ROOT_VCN && end+n>allocated) {
        uint32_t grow=end+n-allocated; uint8_t *rec=ix_rec(x);
        uint8_t *a=rec+x->root; uint32_t voff=u16(a+20), vl=u32(a+16);
        TRY(rec_resize_attr(v,rec,x->root,align8(voff+vl+grow)));
        a=rec+x->root; put32(a+16,vl+grow);
        TRY(ix_refresh(x)); *h=ix_root_header(x); put32(*h+8,allocated+grow);
    } else if (end+n>allocated) return IO;
    uint8_t *p=*h;
    for (uint32_t i=end;i>pos;i--) p[i-1+n]=p[i-1];
    copy(p+pos,bytes,n); put32(p+4,end+n); return 0;
}
static int ix_collate(struct ntfs_ro *v, const uint16_t *a, uint32_t an, const uint8_t *b, uint32_t bn)
{
    uint32_t n=an<bn ? an : bn;
    for (uint32_t i=0;i<n;i++) {
        uint16_t x=upc(v,a[i]), y=upc(v,u16(b+i*2));
        if (x!=y) return x<y ? -1 : 1;
    }
    return an<bn ? -1 : an>bn ? 1 : 0;
}
static int ix_entry_check(const struct ix *x, const uint8_t *h, uint32_t pos, uint32_t end, uint32_t *len, uint32_t *flags)
{
    if (!range(pos,16,end)) return IO;
    const uint8_t *e=h+pos; *len=u16(e+8); *flags=u16(e+12); uint32_t key=u16(e+10);
    uint32_t vcn=(*flags&1) ? 8u : 0u;
    if (*len<16 || *len&7 || !range(pos,*len,end) || *flags&~3u || *len<16+vcn || key>*len-16-vcn) return IO;
    if (*flags&2) return 0;
    if (x->keylen) {
        /* A view entry: its key, then its data (data offset and length). */
        if (key!=x->keylen || u16(e)<16+key || !range(u16(e),u16(e+2),*len-vcn)) return IO;
        return 0;
    }
    if (key<66 || 66+2u*e[16+64]!=key) return IO;
    return 0;
}
/* A view index key (keylen bytes at key) against entry e, by its collation:
 * one ascending le32 ($SII, COLLATION_NTOFS_ULONG), hash then id ($SDH,
 * COLLATION_NTOFS_SECURITY_HASH) and, fx-ntfsbeta, the le32 sequence of
 * COLLATION_NTOFS_ULONGS ($O: the GUID as four le32; $R: tag, then the file
 * reference as two le32), all the same comparison (libntfs-3g 2026.9.28
 * collate.c ntfs_collate_ntofs_ulong/_security_hash/_ulongs). */
static int ix_viewcmp(const struct ix *x, const uint8_t *key, const uint8_t *e)
{
    for (uint32_t i=0;i<x->keylen;i+=4) {
        uint32_t a=u32(key+i), b=u32(e+16+i);
        if (a!=b) return a<b ? -1 : 1;
    }
    return 0;
}
/* Descends to the node holding name or its insertion point. path[0..depth]
 * are (vcn,pos); the node at depth stays loaded. */
static int ix_find(struct ix *x, const uint16_t *name, uint32_t units, bool *found)
{
    struct ntfs_ro *v=x->v; uint64_t vcn=ROOT_VCN; v->depth=0; *found=false;
    for (;;) {
        uint8_t *h; uint32_t start,end; TRY(ix_load(x,vcn,&h,&start,&end));
        uint32_t pos=start; bool descend=false;
        for (uint32_t i=0;i<ENTRY_MAX;i++) {
            uint32_t len,flags; TRY(ix_entry_check(x,h,pos,end,&len,&flags));
            const uint8_t *e=h+pos;
            int c=(flags&2) ? -1 : x->keylen ? ix_viewcmp(x,(const uint8_t *)name,e) : ix_collate(v,name,units,e+16+66,e[16+64]);
            if (c==0) { v->path[v->depth]=(struct ixpos){vcn,pos}; *found=true; return 0; }
            if (c<0) {
                v->path[v->depth]=(struct ixpos){vcn,pos};
                if (flags&1) { vcn=u64(e+len-8); descend=true; }
                break;
            }
            pos+=len;
        }
        if (!descend) return 0;
        if (++v->depth>=DEPTH_MAX) return UNSUP;
    }
}
/* fx-ntfswrite: the $I30 allocation or bitmap of directory dir written
 * through nr_commit; the extension records a spill creates (nr_spill,
 * list_build's move_one_out) are noted for ix_grow, whatever the result. */
static int ix_nr_commit(struct ntfs_ro *v, uint64_t dir, uint32_t type, const struct stream *s)
{
    v->newref_count=0;
    int e=nr_commit(v,v->dirrec,dir,type,v->ixan,s,0,0);
    for (uint32_t i=0;i<v->newref_count;i++) {
        if (v->grow_count==GROW_MAX) { v->grow_overflow=true; break; }
        v->growrefs[v->grow_count++]=run_at(&v->newv,i)->vcn;
    }
    return e;
}
/* Allocates an INDX block: a free $I30 bitmap bit, else the allocation grows. */
static int ix_block_alloc(struct ix *x, uint64_t *vcn)
{
    struct ntfs_ro *v=x->v;
    uint64_t total=v->ix_alloc.present ? v->ix_alloc.size/v->index_size : 0;
    if (total>v->ixbits_len*8ull) return IO;
    for (uint64_t i=0;i<total;i++) if (!(v->ixbits[i>>3]&(1u<<(i&7)))) {
        v->ixbits[i>>3]|=(uint8_t)(1u<<(i&7)); v->ixbits_dirty=true;
        *vcn=i*(v->index_size/x->unit); return 0;
    }
    if (total==v->ixbits_len*8ull) {
        if (v->ixbits_len+8>IXBITS_MAX) return UNSUP;
        zero(v->ixbits+v->ixbits_len,8); v->ixbits_len+=8; v->ixbits_dirty=true;
    }
    uint64_t clusters=v->index_size>v->cluster ? v->index_size/v->cluster : 1;
    uint64_t old_cov=v->ix_alloc.coverage;
    if (!v->ix_alloc.present) { stream_clear(&v->ix_alloc); v->ix_alloc.present=1; }
    TRY(alloc_clusters(v,&v->ix_alloc,clusters,false));
    v->ix_alloc.size=v->ix_alloc.initialized=v->ix_alloc.allocated;
    int e=ix_nr_commit(v,x->ref,0xa0,&v->ix_alloc);
    if (e) { free_clusters(v,&v->ix_alloc,old_cov); return e; }
    TRY(ix_refresh(x));
    v->ixbits[total>>3]|=(uint8_t)(1u<<(total&7)); v->ixbits_dirty=true;
    *vcn=total*(v->index_size/x->unit); return 0;
}
/* Writes the edited $I30 bitmap back. A resident bitmap that no longer fits
 * its record becomes non-resident (one cluster, grown in place later), as
 * Windows does; a bitmap resident in an extension record moves the same way. */
static int ix_bits_store(struct ntfs_ro *v, uint64_t dir)
{
    if (!v->ixbits_dirty || v->ixbits_dir!=dir || v->ixbits_an!=v->ixan) return 0;
    uint32_t len=v->ixbits_len, off; int e;
    if (v->ixbits_kind==BITS_BASE) {
        TRY(rec_attr(v->dirrec,0xb0,v->ixan,&off));
        e=attr_set_value(v,v->dirrec,off,v->ixbits,len);
        if (e!=ENOSPC_) { if (!e) v->ixbits_dirty=false; return e; }
    }
    if (v->ixbits_kind==BITS_NONE) {
        e=attr_add_resident(v,v->dirrec,0xb0,v->ixan,v->ixbits,len,0,0);
        if (!e) { v->ixbits_kind=BITS_BASE; v->ixbits_dirty=false; return list_touch(v,v->dirrec,dir); }
        if (e!=ENOSPC_) return e;
    }
    if (v->ixbits_kind!=BITS_NONRES) {
        stream_clear(&v->ix_bmp); v->ix_bmp.present=1;
        TRY(alloc_clusters(v,&v->ix_bmp,(len+v->cluster-1) >> v->cluster_shift,false));
        TRY(stream_write(v,&v->ix_bmp,0,v->ixbits,len));
        if (v->ix_bmp.allocated>len) TRY(stream_zero(v,&v->ix_bmp,len,v->ix_bmp.allocated-len));
        v->ix_bmp.size=v->ix_bmp.initialized=len;
        TRY(wflush(v));
        if (v->ixbits_kind==BITS_BASE) { TRY(rec_attr(v->dirrec,0xb0,v->ixan,&off)); TRY(rec_remove_attr(v,v->dirrec,off)); }
        v->ixbits_kind=BITS_NONRES;
        TRY(ix_nr_commit(v,dir,0xb0,&v->ix_bmp));
        v->ixbits_dirty=false; return 0;
    }
    uint64_t old_cov=v->ix_bmp.coverage;
    if (len>v->ix_bmp.allocated) {
        TRY(alloc_clusters(v,&v->ix_bmp,(len-v->ix_bmp.allocated+v->cluster-1) >> v->cluster_shift,false));
        e=stream_zero(v,&v->ix_bmp,old_cov << v->cluster_shift,v->ix_bmp.allocated-(old_cov << v->cluster_shift));
        if (e) { free_clusters(v,&v->ix_bmp,old_cov); return e; }
    }
    TRY(stream_write(v,&v->ix_bmp,0,v->ixbits,len));
    /* fx-usbstick round 2: a bitmap initialized short of its size (see
     * directory_walk) is committed fully initialized, or the bits written
     * past the old initialized size would read back as zero. */
    if (len!=v->ix_bmp.size || v->ix_bmp.coverage!=old_cov || v->ix_bmp.initialized!=len) {
        v->ix_bmp.size=v->ix_bmp.initialized=len;
        TRY(wflush(v));
        TRY(ix_nr_commit(v,dir,0xb0,&v->ix_bmp));
    }
    v->ixbits_dirty=false; return 0;
}
static void ix_block_init(struct ix *x, uint8_t *block, uint64_t vcn, bool node)
{
    struct ntfs_ro *v=x->v; uint32_t usa_count=v->index_size/512+1, entries=align8(40+usa_count*2)-24;
    zero(block,v->index_size);
    copy(block,"INDX",4); put16(block+4,40); put16(block+6,(uint16_t)usa_count); put64(block+8,0); put64(block+16,vcn);
    put32(block+24,entries); put32(block+28,entries); put32(block+32,v->index_size-24); block[36]=node ? 1 : 0;
    put16(block+40,1);
}
/* fx-ntfswrite: libntfs-3g index.c ntfs_ir_reparent, "When there is no
 * space to build a non-resident index, we may have to move the root to an
 * extent" (ntfs_inode_add_attrlist when the base has no list yet, then
 * ntfs_attr_record_move_away). The root, as it is in memory, goes to a
 * fresh extension record, durable before the base lists it; the base is
 * stored with its rebuilt list; the old copy then leaves its extension
 * record (list cleanup; a root in the base left with the base itself). A
 * failure before the base is stored frees every record and cluster the
 * move allocated and leaves the root where it was. */
static int ix_root_move(struct ix *x)
{
    struct ntfs_ro *v=x->v; uint8_t *src=ix_rec(x), *n=v->rootio;
    uint32_t alen=u32(src+x->root+4); bool was_base=!v->rootref, stored=false;
    /* Outside an operation's journal, a local one notes every record and
     * cluster the move allocates (the root's record, a record list_build
     * moves a name or an attribute to, a non-resident list), so a failure
     * before the base is stored frees them all. Inside one, the
     * operation's rollback does. */
    bool local=v->undo.state==UNDO_OFF;
    if (local) { zero(&v->undo,sizeof(v->undo)); v->undo.state=UNDO_RECORD; }
    uint64_t number; uint16_t seq; int e=mft_alloc(v,&number,&seq);
    if (e) { if (local) undo_free(v,0); return e; }
    record_format(v,n,number,seq,1); put64(n+32,x->ref); put16(n+18,0);
    uint32_t slot=u16(n+20);
    e=rec_make_room(v,n,slot,(int32_t)alen);
    if (!e) {
        copy(n+slot,src+x->root,alen);
        uint16_t id=u16(n+40); put16(n+slot+14,id); put16(n+40,(uint16_t)(id+1));
        e=record_store(v,number,n); stored=!e;
    }
    if (!e) e=wflush(v);
    uint32_t marks=v->cleanup.count; bool free_list=v->cleanup.free_list, pending=v->cleanup.pending;
    if (!e) {
        /* The old root leaves its extension record (every instance of the
         * index's $INDEX_ROOT there), or the base with the base itself. */
        struct ldrop d; zero(&d,sizeof(d)); d.type=0x90; d.name=v->ixan; d.all=true; d.last=UINT64_MAX;
        v->newref_count=0; e=vec_set(v,&v->newv,0,number|(uint64_t)seq<<48,0,0);
        if (!e) v->newref_count=1;
        if (!e && was_base) e=rec_remove_attr(v,v->dirrec,x->root);
        if (!e) e=list_build(v,v->dirrec,x->ref,was_base ? 0 : &d);
        v->newref_count=0;
        if (!e) e=record_store(v,x->ref&REF_MASK,v->dirrec);
    }
    if (e) {
        /* The base on disk still holds (or lists) the old root. */
        v->cleanup.count=marks; v->cleanup.free_list=free_list; v->cleanup.pending=pending; v->newref_count=0;
        if (local) undo_free(v,0);
        else {
            if (stored) { if (!record_read(v,number|(uint64_t)seq<<48,n,true)) mft_free(v,number,n); }
            else bitmap_rmw(v,&v->mftbmp,number,1,false);
            if (v->undo.state==UNDO_FROZEN) v->keep_dirty=true; /* records list_build made stay */
        }
        if (ix_reload(x)) v->keep_dirty=true;
        return e;
    }
    if (local) zero(&v->undo,sizeof(v->undo)); /* the base lists them all: committed */
    v->rootref=number|(uint64_t)seq<<48; copy(v->rootrec,n,v->record_size);
    TRY(wflush(v));
    if (v->cleanup.pending && v->undo.state==UNDO_OFF) TRY(list_cleanup(v));
    return ix_refresh(x);
}
/* Moves every root entry to a new block; the root becomes END->block. */
static int ix_reparent_do(struct ix *x)
{
    /* Root entries move to a new block. The root shrinks to END first, so
     * a full record has room for $INDEX_ALLOCATION and $BITMAP (ntfs-3g
     * ntfs_ir_reparent moves the entries out before growing the index). */
    struct ntfs_ro *v=x->v;
    uint8_t *h=ix_root_header(x); uint32_t start,end; TRY(index_header(h,u32(ix_rec(x)+x->root+16)-16,&start,&end));
    bool node=(h[12]&1)!=0; uint32_t n=end-start;
    uint32_t bstart=align8(40+(v->index_size/512+1)*2)-24;
    if (n>(size_t)REC_MAX || bstart+n>v->index_size-24) return IO;
    copy(v->rootsave,h+start,n);
    /* The END entry with its subnode pointer (24 bytes) can be larger than
     * an empty root's END (16): grow the attribute before writing it. */
    if (start+24>u32(h+8)) {
        uint32_t grow=start+24-u32(h+8);
        uint8_t *rec=ix_rec(x), *a=rec+x->root; uint32_t voff=u16(a+20), vl=u32(a+16);
        int e=rec_resize_attr(v,rec,x->root,align8(voff+vl+grow));
        if (e==ENOSPC_) {
            /* fx-ntfswrite: no room for the subnode pointer in this record:
             * the root moves to an extension record first (ntfs-3g). */
            TRY(ix_root_move(x));
            rec=ix_rec(x); a=rec+x->root; voff=u16(a+20); vl=u32(a+16);
            e=rec_resize_attr(v,rec,x->root,align8(voff+vl+grow));
        }
        TRY(e);
        a=rec+x->root; put32(a+16,vl+grow);
        h=ix_root_header(x); put32(h+8,start+24);
    }
    /* LARGE_INDEX is set once $INDEX_ALLOCATION exists (ix_refresh checks it). */
    uint8_t *e=h+start; zero(e,24); put16(e+8,24); put16(e+12,3); put32(h+4,start+24); h[12]=v->ix_alloc.present ? 1 : 0;
    TRY(ix_root_fit(x));
    /* A first block: ix_block_alloc creates $INDEX_ALLOCATION (nr_commit)
     * and the bitmap (written by ix_bits_store at the commit). */
    uint64_t vcn; TRY(ix_block_alloc(x,&vcn));
    ix_block_init(x,v->block2,vcn,node);
    if (u32(v->block2+24)!=bstart) return IO;
    copy(v->block2+24+bstart,v->rootsave,n); put32(v->block2+28,bstart+n);
    TRY(ix_store_block(x,v->block2));
    h=ix_root_header(x); put64(h+start+16,vcn); h[12]=1;
    return ix_commit_root(x);
}
/* Review fixes 2: a split whose parent or left block could not be stored
 * is taken back (the old block still holds every key): the parent loses
 * the promoted entry and points to the old block again, the new block's
 * bit is cleared. Its clusters stay in $INDEX_ALLOCATION (free blocks). */
static int ix_unsplit(struct ix *x, uint64_t pvcn, uint32_t ppos, uint32_t plen, uint32_t qlen, uint64_t vcn,
                      uint64_t new_vcn, bool parent)
{
    struct ntfs_ro *v=x->v; uint8_t *h; uint32_t s,e;
    TRY(ix_reload(x));
    if (parent) {
        TRY(ix_load(x,pvcn,&h,&s,&e));
        if (ppos+plen+qlen>e || u64(h+ppos+plen+qlen-8)!=new_vcn) return IO;
        copy(h+ppos,h+ppos+plen,e-ppos-plen); zero(h+e-plen,plen); put32(h+4,e-plen);
        put64(h+ppos+qlen-8,vcn);
        TRY(ix_commit(x,pvcn));
    }
    uint64_t bit=new_vcn/(v->index_size/x->unit);
    if (bit>=v->ixbits_len*8ull) return IO;
    v->ixbits[bit>>3]&=(uint8_t)~(1u<<(bit&7)); v->ixbits_dirty=true;
    return ix_commit_root(x);
}
/* Splits the block at path[depth], promoting its median into the parent,
 * which has room by construction (ix_prepare). Crash order: the new right
 * block, then the directory record that allocates it, then the parent that
 * points to it, and only then the truncated left block. A crash in between
 * leaves duplicate keys (every name still found by a lookup, chkdsk rebuilds
 * the index), never a lost name. */
static int ix_split_do(struct ix *x, uint32_t depth)
{
    struct ntfs_ro *v=x->v; if (!depth) return IO;
    uint64_t vcn=v->path[depth].vcn;
    uint8_t *h; uint32_t start,end; TRY(ix_load(x,vcn,&h,&start,&end));
    bool node=(h[12]&1)!=0;
    uint32_t count=0, pos=start, offs[2]={0,0};
    for (;;) { uint32_t len,flags; TRY(ix_entry_check(x,h,pos,end,&len,&flags)); if (flags&2) break; count++; pos+=len; }
    if (count<2) return UNSUP;
    uint32_t median=count/2, idx=0; pos=start;
    for (;;) { uint32_t len,flags; TRY(ix_entry_check(x,h,pos,end,&len,&flags)); if (idx==median) { offs[0]=pos; offs[1]=pos+len; break; } idx++; pos+=len; }
    const uint8_t *m=h+offs[0]; uint32_t mlen=u16(m+8), mbody=mlen-(node ? 8u : 0u);
    uint64_t mchild=node ? u64(m+mlen-8) : 0;
    /* Promoted entry: the median key (and a view entry's data: the whole
     * entry but its subnode pointer), pointing to the left (old) block. */
    uint32_t plen=align8(mbody)+8;
    if (plen>sizeof(v->promote)) return IO;
    zero(v->promote,plen); copy(v->promote,m,mbody); put16(v->promote+8,(uint16_t)plen); put16(v->promote+12,1); put64(v->promote+plen-8,vcn);
    /* Left block: entries before the median, then END keeping the median's
     * child. Kept aside: v->index is reused for the parent. */
    copy(v->left,v->index,v->index_size);
    uint8_t *lh=v->left+24, *e=lh+offs[0]; uint32_t elen=node ? 24u : 16u;
    zero(e,elen); put16(e+8,(uint16_t)elen); put16(e+12,(uint16_t)(node ? 3 : 2)); if (node) put64(e+16,mchild);
    put32(lh+4,offs[0]+elen); zero(lh+offs[0]+elen,(v->index_size-24)-(offs[0]+elen));
    uint64_t new_vcn; TRY(ix_block_alloc(x,&new_vcn));
    /* Right block: entries after the median through END (v->index intact). */
    ix_block_init(x,v->block2,new_vcn,node);
    uint32_t bstart=u32(v->block2+24), tail=end-offs[1];
    if (bstart+tail>v->index_size-24) return IO;
    copy(v->block2+24+bstart,h+offs[1],tail); put32(v->block2+28,bstart+tail);
    TRY(ix_store_block(x,v->block2));
    TRY(ix_commit_root(x));
    /* Parent: the promoted entry goes before the pointer to the old block,
     * and that pointer moves to the new block. */
    uint64_t pvcn=v->path[depth-1].vcn; uint32_t ppos=v->path[depth-1].pos;
    uint8_t *ph; uint32_t pstart,pend; TRY(ix_load(x,pvcn,&ph,&pstart,&pend));
    uint32_t qlen,qflags; TRY(ix_entry_check(x,ph,ppos,pend,&qlen,&qflags));
    if (!(qflags&1) || u64(ph+ppos+qlen-8)!=vcn) return IO;
    TRY(ix_insert_bytes(x,pvcn,&ph,ppos,v->promote,plen));
    put64(ph+ppos+plen+qlen-8,new_vcn);
    int r=ix_commit(x,pvcn);
    bool parent=!r;
    if (!r) r=ix_store_block(x,v->left);
    if (r) ix_unsplit(x,pvcn,ppos,plen,qlen,vcn,new_vcn,parent);
    return r;
}
/* Review fixes 2: a split or reparent that fails before the directory
 * record that maps its new block is stored frees the block's clusters
 * (nothing on disk references them). fx-ntfswrite: and the extension
 * records its allocation or bitmap spilled to (a directory record already
 * full, or with its root in an extension record), with the list cleanups
 * that rebuild scheduled; the directory's records are read again. */
static int ix_grow(struct ix *x, uint32_t depth)
{
    struct ntfs_ro *v=x->v; uint64_t cov=v->ix_alloc.present ? v->ix_alloc.coverage : 0; uint32_t stores=v->root_stores;
    uint32_t marks=v->cleanup.count; bool free_list=v->cleanup.free_list, pending=v->cleanup.pending;
    v->grow_count=0; v->grow_overflow=false;
    int e=depth ? ix_split_do(x,depth) : ix_reparent_do(x);
    if (e && v->root_stores==stores) {
        if (v->ix_alloc.present && v->ix_alloc.coverage>cov) free_clusters(v,&v->ix_alloc,cov);
        v->ixbits_dirty=false;
        for (uint32_t i=v->grow_count;i>0;i--) {
            uint64_t r=v->growrefs[i-1];
            /* Stored in use: freed as a record; never stored: only its bit. */
            int f=record_read(v,r,v->oldrec,true) ? bitmap_rmw(v,&v->mftbmp,r&REF_MASK,1,false) : mft_free(v,r&REF_MASK,v->oldrec);
            if (f) v->keep_dirty=true;
        }
        if (v->grow_overflow) v->keep_dirty=true;
        if (v->cleanup.count>=marks) { v->cleanup.count=marks; v->cleanup.free_list=free_list; v->cleanup.pending=pending; }
        if (v->grow_count && ix_reload(x)) v->keep_dirty=true;
    }
    v->grow_count=0;
    return e;
}
/* Makes room for `need` bytes in the node at the end of name's search path.
 * Bottom-up, the chain of nodes that would overflow is found (a full node
 * splits and promotes at most ENTRY_MAX_BYTES into its parent); its topmost
 * member is split first (the root by moving its entries into a new block,
 * which grows the tree by one level), then the path is searched again.
 * Every round either finishes or splits, so the loop terminates. */
static int ix_prepare(struct ix *x, const uint16_t *name, uint32_t units, uint32_t need)
{
    struct ntfs_ro *v=x->v;
    for (uint32_t attempt=0;attempt<4*DEPTH_MAX;attempt++) {
        bool found; TRY(ix_find(x,name,units,&found));
        uint32_t depth=v->depth, top=UINT32_MAX, want=need;
        for (uint32_t d=depth+1;d>0;d--) {
            uint64_t vcn=v->path[d-1].vcn; uint32_t room;
            if (vcn==ROOT_VCN) TRY(ix_root_room(x,&room));
            else { uint8_t *h; uint32_t s,e; TRY(ix_load(x,vcn,&h,&s,&e)); room=u32(h+8)-u32(h+4); }
            if (room>=want) break;
            top=d-1; want=ENTRY_MAX_BYTES;
        }
        if (top==UINT32_MAX) return 0;
        TRY(ix_grow(x,top));
    }
    return UNSUP;
}
/* Inserts a complete leaf entry; EEXIST if the name is present. */
static int ix_add(struct ix *x, const uint8_t *entry)
{
    struct ntfs_ro *v=x->v; const uint8_t *fn=entry+16; uint16_t name[255]; uint32_t units=x->keylen ? 0 : fn[64];
    if (x->keylen) copy(name,entry+16,x->keylen); /* a view key, compared as bytes */
    for (uint32_t i=0;i<units;i++) name[i]=u16(fn+66+i*2);
    uint32_t elen=u16(entry+8);
    bool found; TRY(ix_find(x,name,units,&found)); if (found) return EEXIST_;
    TRY(ix_prepare(x,name,units,elen));
    TRY(ix_find(x,name,units,&found)); if (found) return IO;
    uint64_t vcn=v->path[v->depth].vcn; uint32_t pos=v->path[v->depth].pos;
    uint8_t *h; uint32_t start,end; TRY(ix_load(x,vcn,&h,&start,&end));
    TRY(ix_insert_bytes(x,vcn,&h,pos,entry,elen));
    if (vcn==ROOT_VCN) return ix_root_fit(x);
    return ix_store_block(x,v->index);
}
static int ix_delete_at(struct ix *x, uint64_t vcn, uint32_t pos, bool *empty)
{
    struct ntfs_ro *v=x->v; uint8_t *h; uint32_t start,end; TRY(ix_load(x,vcn,&h,&start,&end));
    uint32_t len,flags; TRY(ix_entry_check(x,h,pos,end,&len,&flags)); if (flags&2) return IO;
    copy(h+pos,h+pos+len,end-pos-len); zero(h+end-len,len); put32(h+4,end-len);
    *empty=(end-len)==start+16 || (end-len)==start+24;
    if (vcn==ROOT_VCN) return ix_root_fit(x);
    return ix_store_block(x,v->index);
}
/* Moves the key of entry kpos of node pvcn down to a leaf: the leftmost
 * leaf under the following entry (right=false; the key's own child is the
 * emptied leaf), or the rightmost leaf under the key's own child (right=true;
 * the END entry after it points to the emptied leaf and takes over the key's
 * child). The leaf copy is durable before the parent changes, so a crash
 * leaves the key twice, never missing. Without room in that leaf the parent
 * changes first and the key is re-added through ix_add (ntfs-3g order). */
static int ix_move_down(struct ix *x, uint64_t pvcn, uint32_t kpos, bool right)
{
    struct ntfs_ro *v=x->v; uint8_t *h; uint32_t start,end,klen,kflags;
    TRY(ix_load(x,pvcn,&h,&start,&end));
    TRY(ix_entry_check(x,h,kpos,end,&klen,&kflags)); if ((kflags&3)!=1) return IO;
    uint32_t body=klen-8, elen=align8(body); /* the entry without its subnode pointer */
    zero(v->sd2,elen); copy(v->sd2,h+kpos,body); put16(v->sd2+8,(uint16_t)elen); put16(v->sd2+12,0);
    uint32_t nlen,nflags; TRY(ix_entry_check(x,h,kpos+klen,end,&nlen,&nflags)); if (!(nflags&1)) return IO;
    uint64_t kchild=u64(h+kpos+klen-8), c=right ? kchild : u64(h+kpos+klen+nlen-8);
    bool moved=false;
    for (uint32_t d=0;d<DEPTH_MAX;d++) {
        uint8_t *th; uint32_t ts,te; TRY(ix_load(x,c,&th,&ts,&te));
        uint32_t pos=ts, len,flags;
        if (right) for (;;) { TRY(ix_entry_check(x,th,pos,te,&len,&flags)); if (flags&2) break; pos+=len; }
        else TRY(ix_entry_check(x,th,pos,te,&len,&flags));
        if (flags&1) { c=u64(th+pos+len-8); continue; }
        if (u32(th+8)-u32(th+4)>=elen) {
            TRY(ix_insert_bytes(x,c,&th,pos,v->sd2,elen));
            TRY(ix_commit(x,c)); moved=true;
        }
        break;
    }
    TRY(ix_load(x,pvcn,&h,&start,&end));
    if (right) put64(h+kpos+klen+nlen-8,kchild);
    copy(h+kpos,h+kpos+klen,end-kpos-klen); zero(h+end-klen,klen); put32(h+4,end-klen);
    TRY(ix_commit(x,pvcn));
    return moved ? 0 : ix_add(x,v->sd2);
}
/* The block at path[depth] holds only END: unlink it from its parent, then
 * free it (its $I30 bitmap bit is cleared after the parent no longer points
 * to it; the directory record that carries the bit is stored after). */
static int ix_rm_leaf(struct ix *x, uint32_t depth)
{
    struct ntfs_ro *v=x->v; if (!depth) return 0;
    uint64_t vcn=v->path[depth].vcn, pvcn=v->path[depth-1].vcn; uint32_t ppos=v->path[depth-1].pos;
    uint64_t bit=vcn/(v->index_size/x->unit);
    uint8_t *h; uint32_t start,end; TRY(ix_load(x,pvcn,&h,&start,&end));
    uint32_t qlen,qflags; TRY(ix_entry_check(x,h,ppos,end,&qlen,&qflags));
    if (!(qflags&1) || u64(h+ppos+qlen-8)!=vcn) return IO;
    bool parent_emptied=false;
    if (!(qflags&2)) TRY(ix_move_down(x,pvcn,ppos,false));
    else if (ppos>start) {
        uint32_t prev=start, plen,pflags;
        for (;;) { TRY(ix_entry_check(x,h,prev,end,&plen,&pflags)); if (prev+plen==ppos) break; prev+=plen; }
        TRY(ix_move_down(x,pvcn,prev,true));
    } else {
        /* Only END remains: the parent becomes an empty leaf. */
        put16(h+ppos+8,16); put16(h+ppos+12,2); zero(h+ppos+16,8); put32(h+4,ppos+16); h[12]=0;
        TRY(ix_commit(x,pvcn)); parent_emptied=pvcn!=ROOT_VCN;
    }
    if (bit>=v->ixbits_len*8ull) return IO;
    v->ixbits[bit>>3]&=(uint8_t)~(1u<<(bit&7)); v->ixbits_dirty=true;
    return parent_emptied ? ix_rm_leaf(x,depth-1) : 0;
}
static int ix_remove(struct ix *x, const uint16_t *name, uint32_t units)
{
    struct ntfs_ro *v=x->v; bool found;
    TRY(ix_find(x,name,units,&found)); if (!found) return -NTFS_RO_ENOENT;
    {
        /* An internal entry is replaced by its successor, which may be longer. */
        uint8_t *h; uint32_t start,end,len,flags; TRY(ix_load(x,v->path[v->depth].vcn,&h,&start,&end));
        TRY(ix_entry_check(x,h,v->path[v->depth].pos,end,&len,&flags));
        if (flags&1) TRY(ix_prepare(x,name,units,ENTRY_MAX_BYTES));
    }
    TRY(ix_find(x,name,units,&found)); if (!found) return IO;
    uint32_t depth=v->depth; uint64_t vcn=v->path[depth].vcn; uint32_t pos=v->path[depth].pos;
    uint8_t *h; uint32_t start,end; TRY(ix_load(x,vcn,&h,&start,&end));
    uint32_t len,flags; TRY(ix_entry_check(x,h,pos,end,&len,&flags));
    if (!(flags&1)) {
        bool empty; TRY(ix_delete_at(x,vcn,pos,&empty));
        return empty && vcn!=ROOT_VCN ? ix_rm_leaf(x,depth) : 0;
    }
    /* Internal entry: its successor (leftmost leaf entry of the following
     * entry's subtree) replaces it first, then leaves its leaf; a crash in
     * between leaves the successor twice, never missing. */
    uint64_t child=u64(h+pos+len-8); uint32_t npos=pos+len;
    uint32_t nlen,nflags; TRY(ix_entry_check(x,h,npos,end,&nlen,&nflags));
    uint64_t c=u64(h+npos+nlen-8); uint32_t d=depth; v->path[d].pos=npos;
    for (;;) {
        if (++d>=DEPTH_MAX) return UNSUP;
        uint8_t *lh; uint32_t ls,le; TRY(ix_load(x,c,&lh,&ls,&le));
        uint32_t fl,ff; TRY(ix_entry_check(x,lh,ls,le,&fl,&ff));
        v->path[d]=(struct ixpos){c,ls};
        if ((ff&3)==2) return IO; /* an empty leaf; END with a subnode descends */
        if (ff&1) { c=u64(lh+ls+fl-8); continue; }
        uint32_t slen=align8(fl)+8; /* the leaf entry, a subnode pointer added */
        zero(v->sd2,slen); copy(v->sd2,lh+ls,fl); put16(v->sd2+8,(uint16_t)slen); put16(v->sd2+12,1); put64(v->sd2+slen-8,child);
        TRY(ix_load(x,vcn,&h,&start,&end));
        TRY(ix_entry_check(x,h,pos,end,&len,&flags));
        if (len>sizeof(v->promote)) return IO;
        copy(v->promote,h+pos,len); /* review fixes 2: the key, until its successor left the leaf */
        copy(h+pos,h+pos+len,end-pos-len); zero(h+end-len,len); put32(h+4,end-len);
        TRY(ix_insert_bytes(x,vcn,&h,pos,v->sd2,slen));
        v->path[depth].pos=pos+slen; /* the successor's subtree pointer moved */
        TRY(ix_commit(x,vcn));
        bool empty; int e=ix_delete_at(x,c,ls,&empty);
        if (e) {
            /* The leaf still holds the successor: the key goes back in place
             * of its copy (same node, room prepared), nothing duplicated. */
            if (!ix_load(x,vcn,&h,&start,&end) && !ix_entry_check(x,h,pos,end,&len,&flags) && len==slen) {
                copy(h+pos,h+pos+len,end-pos-len); zero(h+end-len,len); put32(h+4,end-len);
                if (!ix_insert_bytes(x,vcn,&h,pos,v->promote,u16(v->promote+8))) ix_commit(x,vcn);
            }
            return e;
        }
        return empty ? ix_rm_leaf(x,d) : 0;
    }
}
/* Copies the FILE_NAME duplicate (times, sizes, flags) into the index entry. */
static int ix_update(struct ix *x, const uint8_t *fn)
{
    struct ntfs_ro *v=x->v; uint16_t name[255]; uint32_t units=fn[64];
    for (uint32_t i=0;i<units;i++) name[i]=u16(fn+66+i*2);
    bool found; TRY(ix_find(x,name,units,&found)); if (!found) return -NTFS_RO_ENOENT;
    uint64_t vcn=v->path[v->depth].vcn; uint32_t pos=v->path[v->depth].pos;
    uint8_t *h; uint32_t start,end; TRY(ix_load(x,vcn,&h,&start,&end));
    copy(h+pos+16+8,fn+8,52);
    if (vcn==ROOT_VCN) return 0;
    return ix_store_block(x,v->index);
}
static int count_emit(void *o, const struct ntfs_ro_entry *e) { (void)e; (*(uint32_t *)o)++; return 0; }
/* The read walker validates the whole tree and emits every name. */
static int ix_empty(struct ntfs_ro *v, uint64_t ref, bool *empty)
{ uint32_t n=0; TRY(directory_walk(v,ref,count_emit,&n)); *empty=!n; return 0; }

/* ---- names and security descriptors ---- */
static uint32_t filename_build(uint8_t *fn, uint64_t parent, uint64_t t, uint64_t alloc, uint64_t size,
                               uint32_t flags, const uint16_t *name, uint32_t units, uint8_t ns)
{
    zero(fn,66+units*2); put64(fn,parent);
    put64(fn+8,t); put64(fn+16,t); put64(fn+24,t); put64(fn+32,t);
    put64(fn+40,alloc); put64(fn+48,size); put32(fn+56,flags); put32(fn+60,0);
    fn[64]=(uint8_t)units; fn[65]=ns;
    for (uint32_t i=0;i<units;i++) put16(fn+66+i*2,name[i]);
    return 66+units*2;
}
static uint32_t entry_build(uint8_t *e, uint64_t ref, const uint8_t *fn, uint32_t fnlen)
{
    uint32_t len=align8(16+fnlen); zero(e,len);
    put64(e,ref); put16(e+8,(uint16_t)len); put16(e+10,(uint16_t)fnlen); copy(e+16,fn,fnlen);
    return len;
}
static bool dos_char(uint16_t c)
{
    if (c>=0x80 || c<=' ' || c==127) return false;
    const char *bad="\"*+,/:;<=>?[\\]|.";
    for (;*bad;bad++) if (c==(uint8_t)*bad) return false;
    return true;
}
/* A long name whose upper-cased form is a valid DOS 8.3 name is stored once
 * as WIN32_AND_DOS (3), keeping its case (ntfs-3g dir.c set_dos_name: the
 * names "collapse" when their upper-cased characters are equal). Any other
 * name is WIN32 (1) and gets a generated DOS (2) alias (short_generate). */
static uint8_t name_space(const uint16_t *name, uint32_t units)
{
    uint32_t base=0, ext=0; bool dot=false;
    for (uint32_t i=0;i<units;i++) {
        uint16_t c=name[i];
        if (c=='.') { if (dot || !base) return 1; dot=true; continue; }
        if (!dos_char(c)) return 1;
        if (dot) { if (++ext>3) return 1; } else if (++base>8) return 1;
    }
    return (base && (!dot || ext)) ? 3 : 1;
}
/* ---- generated 8.3 aliases (Windows XP default: on) ----
 * RtlGenerate8dot3Name as Windows NT/XP runs it for NTFS (the ReactOS
 * implementation, sdk/lib/rtl/dos8dot3.c, reproduces Windows' output; Wine
 * only stubs it). Extended characters are not allowed (the NTFS default of
 * NtfsAllowExtendedCharacterIn8dot3Name), so only characters 21h-7Eh other
 * than '.' are kept; RtlpShortIllegals ones become '_', a-z upper case.
 * Base: the first 6 kept characters before the last '.'; extension: '.' and
 * up to 3 kept characters after it. A base of 2 characters or fewer gets the
 * 4 hex digits of the long name's checksum at once; otherwise candidates are
 * ~1..~4, then base[2..5] becomes the checksum (least significant digit
 * first, as Windows writes it) and the index restarts at ~1. The first
 * candidate no name of the directory collates with (the $I30 index,
 * $UpCase) wins. Vectors from the ReactOS code: tests/host/test_ntfs_rw.py. */
static const uint32_t short_illegal[4]={0xFFFFFFFFu,0xFC009C04u,0x38000000u,0x10000000u};
static bool short_kept(uint16_t c) { return c>' ' && c!='.' && c<127; }
static uint16_t short_map(uint16_t c)
{
    if (c<128 && (short_illegal[c/32]>>(c%32)&1u)) return '_';
    return c>='a' && c<='z' ? (uint16_t)(c-32) : c;
}
/* RtlpGetCheckSum: 16-bit arithmetic over the UTF-16 units of the long name. */
static uint16_t short_checksum(const uint16_t *name, uint32_t units)
{
    if (!units) return 0;
    if (units==1) return name[0];
    uint16_t hash=(uint16_t)((name[0]<<8)+name[1]);
    if (units==2) return hash;
    uint16_t saved=hash;
    for (uint32_t done=2;done<units;done+=2) {
        hash=(uint16_t)((hash<<7)+name[done]);
        hash=(uint16_t)((saved>>1)+(hash<<8));
        if (done+1<units) hash=(uint16_t)(hash+name[done+1]);
        saved=hash;
    }
    return hash;
}
static void short_hex(uint16_t *out, uint16_t sum)
{
    for (uint32_t k=0;k<4;k++) { uint32_t d=sum&15u; out[k]=(uint16_t)(d>9 ? 'A'+d-10 : '0'+d); sum>>=4; }
}
static int ix_find(struct ix *x, const uint16_t *name, uint32_t units, bool *found);
static int short_generate(struct ix *x, const uint16_t *name, uint32_t units, uint16_t out[12], uint32_t *out_units)
{
    uint16_t base[8], ext[4]; uint32_t nb=0, ne=0, dot=units;
    for (uint32_t i=0;i<units;i++) if (name[i]=='.') dot=i;
    for (uint32_t i=0;i<dot && nb<6;i++) if (short_kept(name[i])) base[nb++]=short_map(name[i]);
    if (dot<units) {
        ext[ne++]='.';
        for (uint32_t i=dot;i<units && ne<4;i++) if (short_kept(name[i])) ext[ne++]=short_map(name[i]);
        if (ne==1) ne=0; /* a bare '.' would make an invalid DOS name */
    }
    bool inserted=false;
    if (nb<=2) { short_hex(base+nb,short_checksum(name,units)); nb+=4; inserted=true; }
    for (uint32_t index=1;;index++) {
        if (index>4 && !inserted) { short_hex(base+2,short_checksum(name,units)); nb=6; inserted=true; index=1; }
        char digits[8]; uint32_t nd=0;
        for (uint32_t i=index;i;i/=10) digits[nd++]=(char)('0'+i%10);
        if (nb+1+nd>8) return EEXIST_; /* no 8.3 base left: Windows fails the create the same way */
        uint32_t n=0;
        for (uint32_t k=0;k<nb;k++) out[n++]=base[k];
        out[n++]='~'; while (nd) out[n++]=(uint16_t)digits[--nd];
        for (uint32_t k=0;k<ne;k++) out[n++]=ext[k];
        bool found; TRY(ix_find(x,out,n,&found));
        if (!found) { *out_units=n; return 0; }
    }
}
static uint32_t sd_hash(const uint8_t *p, uint32_t len)
{
    uint32_t h=0;
    for (uint32_t i=0;i+4<=len;i+=4) h=u32(p+i)+((h<<3)|(h>>29));
    return h;
}
static bool sid_ok(const uint8_t *p, uint32_t off, uint32_t len, uint32_t *size)
{
    if (!range(off,8,len)) return false;
    uint32_t n=p[off+1]; if (p[off]!=1 || n>15 || !range(off,8+4*n,len)) return false;
    *size=8+4*n; return true;
}
static bool sid_is(const uint8_t *s, uint32_t size, uint8_t authority, uint32_t sub)
{ return size==12 && s[7]==authority && !s[2] && !s[3] && !s[4] && !s[5] && !s[6] && u32(s+8)==sub; }
static uint32_t map_generic(uint32_t m)
{
    uint32_t r=m&0x0fffffffu;
    if (m&0x80000000u) r|=0x120089u;
    if (m&0x40000000u) r|=0x120116u;
    if (m&0x20000000u) r|=0x1200a0u;
    if (m&0x10000000u) r|=0x1f01ffu;
    return r;
}
static int ace_emit(uint8_t *out, uint32_t cap, uint32_t *used, uint8_t type, uint8_t flags, uint32_t mask,
                    const uint8_t *sid, uint32_t ssz)
{
    if (*used+8+ssz>cap) return UNSUP;
    uint8_t *a=out+*used; a[0]=type; a[1]=flags; put16(a+2,(uint16_t)(8+ssz)); put32(a+4,mask); copy(a+8,sid,ssz);
    *used+=8+ssz; return 0;
}
/* Microsoft "ACE Inheritance Rules": effective ACEs for files from OI, for
 * directories from CI (inheritable unless NO_PROPAGATE); OI-only gives a
 * directory an inherit-only ACE; generic rights and CREATOR SIDs map in
 * effective ACEs and stay in inherit-only ACEs; INHERITED_ACE marks all. */
static int acl_inherit(struct ntfs_ro *v, uint32_t sd_len, uint32_t acl, bool is_dir,
                       const uint8_t *owner, uint32_t osz, const uint8_t *group, uint32_t gsz,
                       uint8_t *out, uint32_t cap, uint32_t *out_len)
{
    const uint8_t *sd=v->sd;
    if (!range(acl,8,sd_len)) return IO;
    uint32_t size=u16(sd+acl+2), count=u16(sd+acl+4);
    if (size<8 || !range(acl,size,sd_len)) return IO;
    uint32_t pos=acl+8, end=acl+size, used=8, n=0;
    for (uint32_t i=0;i<count;i++) {
        if (!range(pos,8,end)) return IO;
        const uint8_t *ace=sd+pos; uint32_t asz=u16(ace+2);
        if (asz<8 || !range(pos,asz,end)) return IO;
        uint8_t type=ace[0], flags=ace[1];
        if (type<=3) {
            uint32_t ssz; if (!sid_ok(sd,pos+8,pos+asz,&ssz)) return IO;
            const uint8_t *sid=ace+8; uint32_t mask=u32(ace+4);
            bool oi=flags&1, ci=flags&2, np=flags&4, effective=false, inherit_only=false;
            uint8_t ef=0x10, iof=0;
            bool generic=(mask&0xf0000000u) || sid_is(sid,ssz,3,0) || sid_is(sid,ssz,3,1);
            if (!is_dir) effective=oi;
            else if (ci) {
                effective=true;
                if (!np) { if (generic) { inherit_only=true; iof=(uint8_t)(0x18|(flags&3)); } else ef|=(uint8_t)(flags&3); }
            } else if (oi && !np) { inherit_only=true; iof=0x19; }
            if (effective) {
                const uint8_t *s=sid; uint32_t sz=ssz;
                if (sid_is(sid,ssz,3,0) && owner) { s=owner; sz=osz; }
                else if (sid_is(sid,ssz,3,1) && group) { s=group; sz=gsz; }
                TRY(ace_emit(out,cap,&used,type,ef,map_generic(mask),s,sz)); n++;
            }
            if (inherit_only) { TRY(ace_emit(out,cap,&used,type,iof,mask,sid,ssz)); n++; }
        }
        pos+=asz;
    }
    out[0]=sd[acl] ? sd[acl] : 2; out[1]=0; put16(out+2,(uint16_t)used); put16(out+4,(uint16_t)n); put16(out+6,0);
    *out_len=used; return 0;
}
static int sd_inherit(struct ntfs_ro *v, uint32_t sd_len, bool is_dir, uint32_t *out_len)
{
    const uint8_t *sd=v->sd; if (sd_len<20 || sd[0]!=1) return IO;
    uint16_t control=u16(sd+2); uint32_t owner=u32(sd+4), group=u32(sd+8), sacl=u32(sd+12), dacl=u32(sd+16);
    uint32_t osz=0,gsz=0;
    if (owner && !sid_ok(sd,owner,sd_len,&osz)) return IO;
    if (group && !sid_ok(sd,group,sd_len,&gsz)) return IO;
    uint8_t *o=v->sd2; zero(o,20); o[0]=1; uint32_t pos=20; uint16_t ctl=(uint16_t)(0x8000|(control&0x300));
    const uint8_t *os=owner ? sd+owner : 0, *gs=group ? sd+group : 0;
    if ((control&4) && dacl) {
        uint32_t n; TRY(acl_inherit(v,sd_len,dacl,is_dir,os,osz,gs,gsz,o+pos,SD_MAX-pos,&n));
        if (n>8) { put32(o+16,pos); pos+=n; ctl|=4; }
    }
    if ((control&0x10) && sacl) {
        uint32_t n; TRY(acl_inherit(v,sd_len,sacl,is_dir,os,osz,gs,gsz,o+pos,SD_MAX-pos,&n));
        if (n>8) { put32(o+12,pos); pos+=n; ctl|=0x10; }
    }
    if (owner) { if (pos+osz>SD_MAX) return UNSUP; copy(o+pos,os,osz); put32(o+4,pos); pos+=osz; }
    if (group) { if (pos+gsz>SD_MAX) return UNSUP; copy(o+pos,gs,gsz); put32(o+8,pos); pos+=gsz; }
    put16(o+2,ctl); *out_len=pos; return 0;
}
/* Everyone full control, owner/group Administrators: the descriptor
 * ntfs-3g assigns when no inheritance source exists. */
static uint32_t sd_default(uint8_t *o)
{
    static const uint8_t admins[16]={1,2,0,0,0,0,0,5,0x20,0,0,0,0x20,2,0,0};
    static const uint8_t world[12]={1,1,0,0,0,0,0,1,0,0,0,0};
    zero(o,80); o[0]=1; put16(o+2,0x8004); put32(o+4,20); put32(o+8,36); put32(o+16,52);
    copy(o+20,admins,16); copy(o+36,admins,16);
    o[52]=2; put16(o+54,28); put16(o+56,1);
    o[60]=0; o[61]=3; put16(o+62,20); put32(o+64,0x1f01ff); copy(o+68,world,12);
    return 80;
}
/* fx-ntfswrite: $Secure lookups through its two view indexes, as
 * libntfs-3g (2026.9.28) security.c does: retrievesecurityattr finds a
 * security id in $SII (key: the id, COLLATION_NTOFS_ULONG);
 * setsecurityattr finds the descriptors with a given hash in $SDH (key:
 * hash then id, COLLATION_NTOFS_SECURITY_HASH) and compares each whole
 * descriptor in $SDS. Entry data (struct SII/SDH, layout.h): hash, id,
 * 64-bit $SDS offset and length of the 20-byte header plus descriptor.
 * Replaces round 2's linear $SDS scan, which gave up after 1 MiB or 4096
 * entries (a parent's descriptor further on became the default one).
 * Read-only; uses the reader's walk buffers (v->root, v->index, v->frames)
 * and streams (v->bitmap for the root, v->allocation, v->scratch for $SDS). */
struct secix { uint64_t ref; uint32_t root_len, block, unit; bool alloc; };
static int sec_open(struct ntfs_ro *v, struct secix *s, const char *name)
{
    TRY(record_read(v,9,v->auxrec,false));
    s->ref=9|(uint64_t)u16(v->auxrec+16)<<48;
    TRY(build_stream(v,s->ref,0x90,name,&v->bitmap));
    if (!v->bitmap.resident || v->bitmap.size<32 || v->bitmap.size>REC_MAX) return IO;
    s->root_len=(uint32_t)v->bitmap.size; copy(v->root,v->bitmap.value,s->root_len);
    s->block=u32(v->root+8);
    if (u32(v->root)!=0 || !power(s->block) || s->block<512 || s->block>INDEX_MAX) return IO;
    s->unit=s->block<v->cluster ? 512 : v->cluster;
    int e=build_stream(v,s->ref,0xa0,name,&v->allocation);
    if (e && e!=-NTFS_RO_ENOENT) return e;
    s->alloc=!e;
    if (s->alloc && (v->allocation.resident || v->allocation.initialized!=v->allocation.size)) return IO;
    return build_stream(v,s->ref,0x80,"$SDS",&v->scratch);
}
static int sec_node(struct ntfs_ro *v, const struct secix *s, uint64_t vcn, uint8_t **h, uint32_t *start, uint32_t *end)
{
    if (vcn==ROOT_VCN) { *h=v->root+16; return index_header(*h,s->root_len-16,start,end); }
    if (!s->alloc || vcn>UINT64_MAX/s->unit) return IO;
    uint64_t off=vcn*s->unit; if (off & (s->block-1) || !range(off,s->block,v->allocation.size)) return IO;
    TRY(stream_read(v,&v->allocation,off,v->index,s->block));
    TRY(fixup(v->index,s->block,"INDX"));
    if (u64(v->index+16)!=vcn) return IO;
    *h=v->index+24; return index_header(*h,s->block-24,start,end);
}
/* A view index entry at pos: header, key of keylen bytes, data (20 bytes
 * at least), the subnode VCN last when flags has 1. */
static int sec_entry(const uint8_t *h, uint32_t pos, uint32_t end, uint32_t keylen, uint32_t *len, uint32_t *flags)
{
    if (!range(pos,16,end)) return IO;
    const uint8_t *e=h+pos; *len=u16(e+8); *flags=u16(e+12);
    uint32_t vcn=(*flags&1) ? 8u : 0u;
    if (*len<16+vcn || *len&7 || !range(pos,*len,end) || *flags&~3u) return IO;
    if (*flags&2) return 0;
    if (u16(e+10)!=keylen || *len<16+keylen+vcn || u16(e+2)<20 || !range(u16(e),u16(e+2),*len-vcn)) return IO;
    return 0;
}
/* The $SDS bytes of the descriptor an entry's data names, into out. */
static int sec_read(struct ntfs_ro *v, const uint8_t *e, uint8_t *out, uint32_t *len)
{
    const uint8_t *d=e+u16(e); uint64_t off=u64(d+8); uint32_t n=u32(d+16);
    if (n<20+20 || n-20>SD_MAX || off>UINT64_MAX-n || !range(off,n,v->scratch.initialized)) return IO;
    uint8_t head[20]; TRY(stream_read(v,&v->scratch,off,head,20));
    if (u32(head+4)!=u32(d+4) || u32(head+16)!=n) return IO;
    TRY(stream_read(v,&v->scratch,off+20,out,n-20)); *len=n-20; return 0;
}
/* The descriptor of security id `id` into v->sd (ENOENT: no such id). */
static int sii_lookup(struct ntfs_ro *v, uint32_t id, uint32_t *len)
{
    struct secix s; TRY(sec_open(v,&s,"$SII"));
    uint64_t vcn=ROOT_VCN;
    for (uint32_t depth=0;depth<DEPTH_MAX;depth++) {
        uint8_t *h; uint32_t start,end; TRY(sec_node(v,&s,vcn,&h,&start,&end));
        uint32_t pos=start, elen, flags; bool down=false;
        for (uint32_t i=0;i<ENTRY_MAX;i++) {
            TRY(sec_entry(h,pos,end,4,&elen,&flags));
            const uint8_t *e=h+pos;
            uint32_t key=(flags&2) ? 0 : u32(e+16);
            if (!(flags&2) && key<id) { pos+=elen; continue; }
            if (!(flags&2) && key==id) return sec_read(v,e,v->sd,len);
            if (!(flags&1)) return -NTFS_RO_ENOENT;
            vcn=u64(e+elen-8); down=true; break;
        }
        if (!down) return IO;
    }
    return IO;
}
/* The security id of a descriptor equal to want (want_len bytes) already in
 * $Secure: every $SDH entry with its hash, in key order, has its $SDS bytes
 * compared (hash collisions are legal). ENOENT when there is none. The
 * in-order walk skips each subtree whose keys all sort before the hash. */
static int sdh_lookup(struct ntfs_ro *v, const uint8_t *want, uint32_t want_len, uint32_t *id)
{
    uint32_t hash=sd_hash(want,want_len);
    struct secix s; TRY(sec_open(v,&s,"$SDH"));
    v->frames[0]=(struct frame){ROOT_VCN,0,0};
    uint32_t depth=0;
    for (uint32_t steps=0;steps<(1u<<24);steps++) {
        struct frame *f=&v->frames[depth];
        uint8_t *h; uint32_t start,end; TRY(sec_node(v,&s,f->vcn,&h,&start,&end));
        if (!f->pos) f->pos=start;
        uint32_t elen, flags; TRY(sec_entry(h,f->pos,end,8,&elen,&flags));
        const uint8_t *e=h+f->pos;
        if (!(flags&2) && u32(e+16)<hash) { f->pos+=elen; f->descended=0; continue; }
        if ((flags&1) && !f->descended) {
            if (depth+1>=DEPTH_MAX) return IO;
            f->descended=1; v->frames[++depth]=(struct frame){u64(e+elen-8),0,0}; continue;
        }
        if (flags&2) { if (!depth) return -NTFS_RO_ENOENT; depth--; continue; }
        if (u32(e+16)>hash) return -NTFS_RO_ENOENT;
        uint32_t n; uint32_t cand=u32(e+20);
        if (u32(e+u16(e)+16)==want_len+20) {
            TRY(sec_read(v,e,v->sd,&n));
            if (n==want_len && equal(v->sd,want,want_len)) { *id=cand; return 0; }
        }
        f->pos+=elen; f->descended=0;
    }
    return IO;
}
/* The parent's descriptor: its $SECURITY_DESCRIPTOR attribute (in the base
 * or, through the list, an extension record), else its security_id through
 * $SII, else the default. */
static int sd_parent(struct ntfs_ro *v, uint64_t dir, const uint8_t *dirrec, uint32_t *len)
{
    const uint8_t *a, *list; TRY(find_attr(dirrec,0x50,"",0,false,&a)); TRY(find_attr(dirrec,0x20,"",0,false,&list));
    if (a && !a[8]) { uint32_t n=u32(a+16); if (n>SD_MAX) return UNSUP; copy(v->sd,a+u16(a+20),n); *len=n; return 0; }
    if (a || list) {
        int e=build_stream(v,dir,0x50,"",&v->work);
        if (!e) {
            if (v->work.size>SD_MAX || v->work.initialized<v->work.size) return UNSUP;
            if (v->work.resident) copy(v->sd,v->work.value,(size_t)v->work.size);
            else TRY(stream_read(v,&v->work,0,v->sd,(size_t)v->work.size));
            *len=(uint32_t)v->work.size; return 0;
        }
        if (e!=-NTFS_RO_ENOENT) return e;
    }
    TRY(find_attr(dirrec,0x10,"",0,false,&a));
    if (a && !a[8] && u32(a+16)>=72) {
        uint32_t id=u32(a+u16(a+20)+52);
        if (id) {
            int e=sii_lookup(v,id,len);
            if (!e) return 0;
            if (e!=-NTFS_RO_ENOENT) return e;
        }
    }
    *len=sd_default(v->sd); return 0;
}

/* ---- fx-ntfswrite round 2: new descriptors enter $Secure ----------------
 * As libntfs-3g 2026.9.28 security.c entersecurityattr: the new security id
 * follows the last $SII key (FIRST_SECURITY_ID 0x100 for an empty index);
 * the $SDS offset follows that entry rounded to 16 bytes (ALIGN_SDS_ENTRY)
 * and moves to the next 256 KiB block pair when the entry would end in the
 * odd block, which holds the mirror copies (ALIGN_SDS_BLOCK); the entry (a
 * 20-byte SECURITY_DESCRIPTOR_HEADER: hash, id, offset, length; then the
 * descriptor) is written there and 256 KiB further, the bytes between
 * zeroed (entersecurity_stuff, entersecurity_data), and $SDS's size becomes
 * the end of the mirror copy (ntfs_attr_shrink_size, "Windows uses this to
 * determine where the next attribute will be written"). Then the $SII
 * entry (key: the id), then the $SDH entry (key: hash and id; data padded
 * with 0x00490049 as Windows does) (entersecurity_indexes). Crash order:
 * the $SDS bytes, then $SDS's size, are durable before $SII names them;
 * $SII before $SDH (an id is found only through $SDH, so it is never handed
 * out before $SII has it); $SDH before any file record carries the id. A
 * failure entering either index takes back what reached it, $SDH first
 * (sec_unenter; libntfs-3g leaves it); a cut leaves at most an $SII entry
 * without its $SDH entry, an unused descriptor chkdsk removes. $SDS bytes past the last entry are unused (the
 * next descriptor overwrites them, as libntfs-3g notes). One deviation: the
 * 16-byte alignment gap is cleared only within a block, so moving to a new
 * block pair never writes into the previous mirror block. */
#define SDS_BLOCK 0x40000u
/* The last (largest) $SII key with its $SDS offset and entry length; id 0
 * for an empty index. The rightmost path holds it: the last entry of the
 * deepest node that has one. */
static int sii_last(struct ntfs_ro *v, uint32_t *id, uint64_t *off, uint32_t *size)
{
    struct secix s; TRY(sec_open(v,&s,"$SII"));
    *id=0; *off=0; *size=0;
    uint64_t vcn=ROOT_VCN;
    for (uint32_t depth=0;depth<DEPTH_MAX;depth++) {
        uint8_t *h; uint32_t start,end; TRY(sec_node(v,&s,vcn,&h,&start,&end));
        uint32_t pos=start, elen=0, flags=0, i=0;
        for (;;) {
            if (++i>ENTRY_MAX) return IO;
            TRY(sec_entry(h,pos,end,4,&elen,&flags));
            if (flags&2) break;
            const uint8_t *e=h+pos, *d=e+u16(e);
            if (u32(d+4)!=u32(e+16)) return IO;
            *id=u32(e+16); *off=u64(d+8); *size=u32(d+16);
            pos+=elen;
        }
        if (!(flags&1)) return 0;
        vcn=u64(h+pos+elen-8);
    }
    return IO;
}
/* $Secure's record after an index change: the index bitmap, the record,
 * a root in an extension record, each durable in turn (fx-ntfsbeta: also
 * $Extend's $ObjId and $Reparse, view_unindex). */
static int sec_store(struct ntfs_ro *v, uint64_t ref)
{
    TRY(ix_bits_store(v,ref)); TRY(wflush(v));
    TRY(base_store(v,ref&REF_MASK,v->dirrec)); TRY(root_store(v));
    return wflush(v);
}
static int sec_index(struct ntfs_ro *v, uint64_t ref, const char *an, uint32_t keylen, const uint8_t *entry)
{
    struct ix x; int e=ix_open_index(v,&x,ref,an,keylen);
    if (!e) e=ix_add(&x,entry);
    if (!e) e=sec_store(v,ref);
    if (e) v->ixbits_dirty=false;
    return e;
}
/* Takes back the index entries of a descriptor whose entry failed: an entry
 * inserted into an index block is durable before the record store that
 * failed. $SDH first, so that an id is never found there without its $SII
 * entry; what cannot be taken back is left for chkdsk (an $SII entry alone
 * is an unused descriptor). */
static void sec_unenter(struct ntfs_ro *v, uint64_t ref, uint32_t hash, uint32_t id)
{
    uint16_t key[4]; struct ix x;
    put32((uint8_t *)key,hash); put32((uint8_t *)key+4,id);
    v->ixbits_dirty=false;
    int r=ix_open_index(v,&x,ref,IX_SDH,8);
    if (!r) { r=ix_remove(&x,key,0); if (!r) r=sec_store(v,ref); else if (r==-NTFS_RO_ENOENT) r=0; }
    if (!r) {
        put32((uint8_t *)key,id);
        r=ix_open_index(v,&x,ref,IX_SII,4);
        if (!r) { r=ix_remove(&x,key,0); if (!r) r=sec_store(v,ref); else if (r==-NTFS_RO_ENOENT) r=0; }
    }
    if (r) { v->ixbits_dirty=false; v->keep_dirty=true; }
}
/* ---- fx-ntfsbeta: $Extend\$ObjId and $Extend\$Reparse on delete ---------
 * Windows 2000/XP index every object id (the Distributed Link Tracking
 * service gives one to each file a shortcut points to) in $Extend\$ObjId:$O
 * and every reparse point (junctions, volume mount points) in
 * $Extend\$Reparse:$R. An entry left behind by a deleted file names a
 * record no longer in use: an index error for chkdsk.
 * Both references take the entries out when the last name goes:
 * libntfs-3g 2026.9.28 dir.c ntfs_delete (ntfs_delete_reparse_index,
 * ntfs_delete_object_id_index: object_id.c remove_object_id_index keyed by
 * the attribute's GUID; reparse.c remove_reparse_index keyed by tag and file
 * reference) and Linux v6.12 fs/ntfs3 frecord.c ni_delete_all
 * (ntfs_remove_reparse, ntfs_objid_remove). Keys (ntfs-3g layout.h,
 * OBJECT_ID_INDEX_KEY and REPARSE_INDEX_KEY; ntfs3 ntfs.h): $O the 16-byte
 * GUID, data the file reference and the three birth GUIDs; $R the le32 tag
 * then the 8-byte reference with its sequence number, no data. The keys are
 * read while the file is whole; the entries leave after the record and its
 * clusters (ntfs-3g removes them just before freeing the clusters and the
 * record; like it, a failure here does not stop the delete: the
 * reference no longer names a record in use, the volume stays dirty and
 * chkdsk removes the entry). */
struct xkeys { uint8_t oid[16]; uint32_t tag; bool oid_set, tag_set; };
static int xkeys_read(struct ntfs_ro *v, uint64_t ref, struct xkeys *k)
{
    static const uint32_t types[2]={0x40,0xc0};
    zero(k,sizeof(*k));
    for (uint32_t i=0;i<2;i++) {
        int e=build_stream(v,ref,types[i],"",&v->scratch);
        if (e==-NTFS_RO_ENOENT) continue;
        TRY(e);
        uint8_t b[16];
        if (!i && v->scratch.size>=16) { TRY(stream_read(v,&v->scratch,0,b,16)); copy(k->oid,b,16); k->oid_set=true; }
        if (i && v->scratch.size>=8) { TRY(stream_read(v,&v->scratch,0,b,4)); k->tag=u32(b); k->tag_set=true; }
    }
    stream_clear(&v->scratch);
    return 0;
}
/* The reference of $Extend\name; ENOENT when the volume has none. */
static int extend_child(struct ntfs_ro *v, const char *name, uint64_t *ref)
{
    TRY(record_read(v,11,v->record,false));
    if ((u16(v->record+22)&3)!=3) return -NTFS_RO_ENOENT;
    return lookup_ref(v,11|(uint64_t)u16(v->record+16)<<48,name,ref);
}
/* Takes the entry with key out of view index an of $Extend\file, when it
 * names record ref (data_ref: the entry's data starts with the reference,
 * $O; otherwise the key holds it, $R). An entry that is absent or names
 * another record is left alone. */
static int view_unindex(struct ntfs_ro *v, const char *file, const char *an, uint32_t keylen, const uint8_t *key,
                        uint64_t ref, bool data_ref)
{
    uint64_t iref; int e=extend_child(v,file,&iref);
    if (e==-NTFS_RO_ENOENT) return 0;
    TRY(e);
    uint16_t k[8]; copy(k,key,keylen);
    struct ix x; e=ix_open_index(v,&x,iref,an,keylen);
    if (!e && data_ref) {
        bool found; e=ix_find(&x,k,0,&found);
        uint8_t *h; uint32_t start,end,len,flags;
        if (!e && !found) e=-NTFS_RO_ENOENT;
        if (!e) e=ix_load(&x,v->path[v->depth].vcn,&h,&start,&end);
        if (!e) e=ix_entry_check(&x,h,v->path[v->depth].pos,end,&len,&flags);
        if (!e) {
            const uint8_t *ent=h+v->path[v->depth].pos;
            if (u16(ent+2)<8 || (u64(ent+u16(ent))&REF_MASK)!=(ref&REF_MASK)) e=-NTFS_RO_ENOENT;
        }
    }
    if (!e) e=ix_remove(&x,k,0);
    if (!e) e=sec_store(v,iref);
    if (e) v->ixbits_dirty=false;
    return e==-NTFS_RO_ENOENT ? 0 : e;
}
static int xkeys_unindex(struct ntfs_ro *v, uint64_t ref, const struct xkeys *k)
{
    int first=0;
    if (k->tag_set) {
        uint8_t key[12]; put32(key,k->tag); put64(key+4,ref);
        first=view_unindex(v,"$Reparse",IX_R,12,key,ref,false);
    }
    if (k->oid_set) {
        int e=view_unindex(v,"$ObjId",IX_O,16,k->oid,ref,true);
        if (e && !first) first=e;
    }
    return first;
}
/* Enters the descriptor in v->sd2 (len bytes); *out_id is its new id. Uses
 * v->filerec for $Secure's record and every index buffer. */
static int sec_enter(struct ntfs_ro *v, uint32_t len, uint32_t *out_id)
{
    uint32_t last, lsize; uint64_t loff;
    TRY(sii_last(v,&last,&loff,&lsize));
    if (last==UINT32_MAX || len<20 || len>SD_MAX) return UNSUP;
    uint32_t id=last ? last+1 : 0x100u, full=20+len, gap=0; uint64_t offs=0;
    if (last) { gap=(uint32_t)(0u-lsize)&15u; offs=loff+lsize+gap; }
    if ((offs+full-1)&SDS_BLOCK) { offs=((offs+full-1)|(SDS_BLOCK-1))+1; gap=0; }
    uint64_t end=offs+SDS_BLOCK+full;
    uint32_t hash=sd_hash(v->sd2,len);
    TRY(record_read(v,9,v->filerec,false));
    uint64_t ref=9|(uint64_t)u16(v->filerec+16)<<48;
    TRY(build_stream(v,ref,0x80,"$SDS",&v->sds));
    if (v->sds.resident || v->sds.flags || v->sds.initialized>v->sds.size) return UNSUP;
    uint64_t old_init=v->sds.initialized, old_cov=v->sds.coverage;
    int e=0;
    if (end>v->sds.allocated) TRY(alloc_clusters(v,&v->sds,(end-v->sds.allocated+v->cluster-1) >> v->cluster_shift,false));
    if (end>old_init) e=stream_zero(v,&v->sds,old_init,end-old_init);
    uint8_t head[36]; zero(head,sizeof(head));
    put32(head+gap,hash); put32(head+gap+4,id); put64(head+gap+8,offs); put32(head+gap+16,full);
    for (uint32_t c=0;!e && c<2;c++) {
        uint64_t at=offs+(uint64_t)c*SDS_BLOCK;
        e=stream_write(v,&v->sds,at-gap,head,gap+20);
        if (!e) e=stream_write(v,&v->sds,at+20,v->sd2,len);
    }
    if (!e) e=wflush(v);
    if (!e) {
        v->sds.size=v->sds.initialized=end;
        undo_begin(v);
        e=nr_commit(v,v->filerec,ref,0x80,"$SDS",&v->sds,v->sds.flags,v->sds.cunit);
        if (!e) e=base_store(v,9,v->filerec);
        if (e) undo_rollback(v,0);
        else zero(&v->undo,sizeof(v->undo));
    }
    if (e) { if (v->sds.coverage>old_cov) free_clusters(v,&v->sds,old_cov); return e; }
    e=wflush(v);
    if (!e && v->cleanup.pending) e=list_cleanup(v);
    if (e) { v->keep_dirty=true; return e; }
    uint8_t ent[48]; zero(ent,sizeof(ent));
    put16(ent,20); put16(ent+2,20); put16(ent+8,40); put16(ent+10,4); put32(ent+16,id);
    put32(ent+20,hash); put32(ent+24,id); put64(ent+28,offs); put32(ent+36,full);
    e=sec_index(v,ref,IX_SII,4,ent);
    if (!e) {
        zero(ent,sizeof(ent));
        put16(ent,24); put16(ent+2,20); put16(ent+8,48); put16(ent+10,8); put32(ent+16,hash); put32(ent+20,id);
        put32(ent+24,hash); put32(ent+28,id); put64(ent+32,offs); put32(ent+40,full); put32(ent+44,0x00490049u);
        e=sec_index(v,ref,IX_SDH,8,ent);
    }
    if (e) sec_unenter(v,ref,hash,id);
    else *out_id=id;
    return e;
}

/* ---- deferred index duplicates ($FILE_NAME copies) ---- */
static int data_sizes(struct ntfs_ro *v, uint64_t ref, const uint8_t *rec, uint64_t *alloc, uint64_t *size);
static int list_records(struct ntfs_ro *v, const uint8_t *rec, uint64_t base, uint32_t type, uint32_t *count);
static uint64_t list_record(struct ntfs_ro *v, uint32_t i);
/* Refreshes the duplicated information of every FILE_NAME of rec (times,
 * sizes, flags) and of its index entries; true when rec changed. */
static int names_refresh(struct ntfs_ro *v, uint8_t *rec, uint64_t ref, const uint8_t *info,
                         uint64_t alloc, uint64_t size)
{
    uint32_t used=u32(rec+24), pos=u16(rec+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(rec,used,pos,&a)); if (!a) break;
        pos+=u32(a+4);
        if (u32(a)!=0x30 || a[8]) continue;
        uint8_t *fn=rec+(a-rec)+u16(a+20);
        uint64_t parent=u64(fn);
        /* fx-ntfswrite: the root's name in itself (".") is a metafile
         * name: neither it nor its index entry is refreshed (Linux v6.12.118
         * fs/ntfs3/frecord.c ni_write_inode: no ni_update_parent for
         * metafiles), so the two copies stay equal; round 2 refreshed the
         * record's copy only. */
        if ((parent&REF_MASK)==(ref&REF_MASK)) continue;
        copy(fn+8,info,32); put64(fn+40,alloc); put64(fn+48,size);
        put32(fn+56,(u32(info+32)&FN_DUP_FLAGS)|(u32(fn+56)&~FN_DUP_FLAGS));
        struct ix x; TRY(ix_open(v,&x,parent));
        int e=ix_update(&x,fn); if (e && e!=-NTFS_RO_ENOENT) return e;
        if (!e) TRY(v->rootref ? root_store(v) : record_store(v,parent&REF_MASK,v->dirrec));
    }
    return 0;
}
static int names_sync(struct ntfs_ro *v, uint64_t ref)
{
    TRY(record_read(v,ref,v->filerec,true)); TRY(rec_writable(v->filerec));
    uint32_t si; TRY(rec_attr(v->filerec,0x10,"",&si));
    uint8_t info[36]; copy(info,v->filerec+si+u16(v->filerec+si+20),36);
    uint64_t alloc=0,size=0;
    if (!(u16(v->filerec+22)&2)) TRY(data_sizes(v,ref,v->filerec,&alloc,&size));
    TRY(names_refresh(v,v->filerec,ref,info,alloc,size));
    uint32_t count; TRY(list_records(v,v->filerec,ref,0x30,&count));
    for (uint32_t i=0;i<count;i++) {
        uint64_t r=list_record(v,i);
        TRY(record_read(v,r,v->oldrec,true));
        TRY(names_refresh(v,v->oldrec,ref,info,alloc,size));
        TRY(record_store(v,r&REF_MASK,v->oldrec));
    }
    return record_store(v,ref&REF_MASK,v->filerec);
}
/* ---- round 3: Windows ValidDataLength semantics for appends ----
 * An append that needs no new clusters is not a barrier: the record keeps
 * the durable valid data length (initialized size), the data size grows,
 * and this mount reads the real length from the pending list. The next
 * ordering point (pending_sync: sync, unmount, a namespace change, a full
 * list) issues one barrier for all pending files, then publishes each real
 * length and trims clusters preallocated past the data. A power cut before
 * that leaves the new size reading zeros past the durable length, never
 * stale cluster contents (Windows: ValidDataLength; Linux ntfs3: i_valid). */
static uint64_t vdl_lookup(const struct ntfs_ro *v, uint64_t ref)
{
    for (uint32_t i=0;i<v->pending_count;i++)
        if ((v->pending[i]&REF_MASK)==(ref&REF_MASK)) return v->pending_vdl[i];
    return 0;
}
static void vdl_patch(const struct ntfs_ro *v, uint64_t ref, struct stream *s)
{
    uint64_t vdl=vdl_lookup(v,ref);
    if (vdl>s->initialized) s->initialized=vdl<s->size ? vdl : s->size;
}
static void vdl_clear(struct ntfs_ro *v, uint64_t ref)
{
    for (uint32_t i=0;i<v->pending_count;i++)
        if ((v->pending[i]&REF_MASK)==(ref&REF_MASK)) v->pending_vdl[i]=0;
}
/* Publishes a pending valid data length (the caller's barrier made the data
 * durable) and releases preallocated clusters: the record first, then, after
 * a barrier, the $Bitmap bits (a crash leaks clusters, never reuses them). */
static int stream_cut(struct stream *s, uint64_t keep, uint32_t shift);
static int data_finish(struct ntfs_ro *v, uint64_t ref, uint64_t vdl, bool prealloc)
{
    if (!vdl && !prealloc) return 0;
    TRY(record_read(v,ref,v->filerec,true));
    if (u16(v->filerec+22)&2) return 0;
    TRY(build_stream(v,ref,0x80,"",&v->work));
    if (!v->work.present || v->work.resident) return 0;
    uint64_t keep=(v->work.size+v->cluster-1) >> v->cluster_shift;
    bool trim=prealloc && !(v->work.flags&0x80ffu) && v->work.coverage>keep; /* round 3: never a compressed stream (whole units) */
    bool publish=vdl>v->work.initialized;
    if (!trim && !publish) return 0;
    if (publish) v->work.initialized=vdl<v->work.size ? vdl : v->work.size;
    if (trim) { TRY(stream_assign(v,&v->work2,&v->work)); stream_cut(&v->work,keep,v->cluster_shift); }
    TRY(nr_commit(v,v->filerec,ref,0x80,"",&v->work,v->work.flags,v->work.cunit));
    TRY(base_store(v,ref&REF_MASK,v->filerec));
    if (trim) { TRY(wflush(v)); TRY(free_clusters(v,&v->work2,keep)); }
    return 0;
}
static int pending_sync(struct ntfs_ro *v)
{
    int first=0;
    bool barrier=false;
    for (uint32_t i=0;i<v->pending_count;i++) if (v->pending_vdl[i]) barrier=true;
    if (barrier) TRY(wflush(v)); /* one barrier for every pending append */
    while (v->pending_count) {
        uint32_t i=--v->pending_count; uint64_t ref=v->pending[i];
        uint64_t vdl=v->pending_vdl[i]; bool prealloc=v->pending_prealloc[i]!=0;
        v->pending_vdl[i]=0; v->pending_prealloc[i]=0;
        int e=data_finish(v,ref,vdl,prealloc);
        if (!e) e=names_sync(v,ref);
        if (e && !first) first=e;
    }
    return first;
}
static int pending_add(struct ntfs_ro *v, uint64_t ref)
{
    for (uint32_t i=0;i<v->pending_count;i++) if (v->pending[i]==ref) return 0;
    if (v->pending_count==PENDING_MAX) TRY(pending_sync(v));
    v->pending_vdl[v->pending_count]=0; v->pending_prealloc[v->pending_count]=0;
    v->pending[v->pending_count++]=ref; return 0;
}
static int pending_note(struct ntfs_ro *v, uint64_t ref, uint64_t vdl, bool prealloc)
{
    TRY(pending_add(v,ref));
    for (uint32_t i=0;i<v->pending_count;i++) if (v->pending[i]==ref) {
        if (vdl>v->pending_vdl[i] || !vdl) v->pending_vdl[i]=vdl;
        if (prealloc) v->pending_prealloc[i]=1;
    }
    return 0;
}

/* Round 3 memory. The workspace itself (ntfs_ro_core_size) holds the state,
 * stream headers with RUN_INLINE runs, and small tables. Everything else is
 * requested from the page source: 4 KiB pages ($UpCase in 32 of them, record
 * buffers, run-list continuations, resident values) and a few 16 KiB buffers
 * (index blocks, attribute lists, security descriptors). The classic entry
 * points (no page source) carve the same requests from an arena that follows
 * the state in the workspace; their sizes are the worst cases below. */
#define CORE_BYTES ((sizeof(struct ntfs_ro)+63u)&~(size_t)63u)
#define RO_STREAMS 6u    /* mft, data, allocation, bitmap, alist; round 3: rdata */
#define ALL_STREAMS STREAMS /* fx-ntfswrite round 2: + cnew, cfree, cmerge, cunit, sds; round 3: + rdata, newv, cleanv, undov, recv */
/* + one index-block bitmap page (fx-usbstick round 2: directories up to
 * 32,768 index blocks in the arena; larger ones need the page source);
 * fx-ntfswrite round 2: + a compression unit twice and a chunk buffer
 * (reads of compressed files), + the compressor's hash table (writes). */
#define RO_ARENA ((3u*4096u+LIST_MAX+INDEX_MAX+4096u+UPCASE_BYTES)+RO_STREAMS*(RUN_NEAR+1u)*4096u+16384u+4096u+ \
                  (2u*CU_PIECES+1u)*CU_PIECE)
#define RW_ARENA (RO_ARENA+14u*4096u+3u*INDEX_MAX+2u*SD_MAX+2u*LIST_MAX+IXBITS_MAX+4u*LZNT_CHUNK+2u*LCHUNK+ \
                  (ALL_STREAMS-RO_STREAMS)*(RUN_NEAR+1u)*4096u)
size_t ntfs_ro_core_size(void) { return CORE_BYTES; }
size_t ntfs_ro_workspace_size(void) { return CORE_BYTES+RO_ARENA; }
static int mount_impl(void *workspace, size_t bytes, const struct ntfs_ro_pages *pages,
                      ntfs_ro_read_blocks read, void *opaque,
                      uint32_t sector, uint64_t sectors, struct ntfs_ro **out,
                      enum ntfs_ro_reason *reason)
{
    if (out) *out=0;
    if (reason) *reason=NTFS_RO_INVALID;
    if (!out || !workspace || (uintptr_t)workspace % _Alignof(struct ntfs_ro) || !read ||
        !power(sector) || sector<512 || sector>4096 || !sectors || sectors>INT64_MAX/sector)
        return -NTFS_RO_EINVAL;
    if (bytes<CORE_BYTES || (pages && (!pages->alloc || !pages->release))) return -NTFS_RO_ENOMEM;
    struct ntfs_ro *v=workspace; zero(v,sizeof(*v));
    if (pages) v->pages=*pages;
    else { v->arena=(uint8_t *)workspace+CORE_BYTES; v->arena_left=bytes-CORE_BYTES; }
    v->read=read; v->opaque=opaque; v->sector=sector; v->sector_shift=shift(sector); v->sectors=sectors;
    if (!(v->record=mem_take(v,REC_MAX)) || !(v->extension=mem_take(v,REC_MAX)) || !(v->root=mem_take(v,REC_MAX)) ||
        !(v->sector_buf=mem_take(v,4096)) || !(v->list=mem_take(v,LIST_MAX)) || !(v->index=mem_take(v,INDEX_MAX)))
        return -NTFS_RO_ENOMEM;
    int err=blocks(v,0,1,v->sector_buf); if (err) return err;
    const uint8_t *b=v->sector_buf;
    if (!equal(b+3,"NTFS    ",8) || u16(b+510)!=0xaa55 || u16(b+11)!=sector ||
        !power(b[13]) || (uint32_t)b[13]*sector>65536 ||
        u16(b+14) || b[16] || u16(b+17) || u16(b+19) || u16(b+22) || u32(b+32)) return IO;
    uint64_t advertised=u64(b+40);
    if (!advertised || advertised>sectors) return IO;
    v->sectors=advertised; v->cluster=b[13]*sector; v->cluster_shift=shift(v->cluster);
    v->clusters=advertised >> shift(b[13]);
    v->mft_lcn=u64(b+48); v->mirror_lcn=u64(b+56);
    if (v->mft_lcn>=v->clusters || v->mirror_lcn>=v->clusters) return IO;
    uint8_t rs=b[64], is=b[68];
    if (!rs || !is || (rs>=128 && (256u-rs)>30) || (is>=128 && (256u-is)>30)) return IO;
    v->record_size=rs<128 ? rs*v->cluster : 1u << (256u-rs);
    v->index_size=is<128 ? is*v->cluster : 1u << (256u-is);
    if (!power(v->record_size) || !power(v->index_size) || v->record_size<512 || v->index_size<512) return IO;
    if (v->record_size>REC_MAX || v->index_size>INDEX_MAX) { if (reason) *reason=NTFS_RO_UNSUPPORTED; return UNSUP; }
    err=disk_bytes(v,v->mft_lcn << v->cluster_shift,v->record,v->record_size);
    if (!err) err=record_header(v,v->record,0,false);
    if (err) return err;
    uint64_t mft_ref=(uint64_t)u16(v->record+16)<<48;
    const uint8_t *a;
    err=find_attr(v->record,0x80,"",0,false,&a);
    if (err || !a || !a[8] || u64(a+16)) return err ? err : IO;
    err=segment(v,&v->mft,a); if (err) return err;
    /* Bootstrap extensions using only the already mapped MFT prefix. */
    err=build_stream(v,mft_ref,0x80,"",&v->data);
    if (err) return err;
    TRY(stream_assign(v,&v->mft,&v->data));
    if (v->mft.resident || v->mft.initialized!=v->mft.size) return IO;
    err=record_read(v,3,v->record,false); if (err) return err;
    err=find_attr(v->record,0x70,"",0,false,&a);
    if (err || !a || a[8] || u32(a+16)<12) return err ? err : IO;
    const uint8_t *info=a+u16(a+20);
    if (info[8]!=3 || info[9]>1) { if (reason) *reason=NTFS_RO_UNSUPPORTED; return UNSUP; }
    uint16_t flags=u16(info+10);
    /* fx-ntfsbeta round 2: as libntfs-3g 2026.9.28 volume.c ntfs_device_mount
     * (the $LogFile and hiberfil.sys checks gate only read-write mounts, and
     * NTFS_MNT_MAY_RDONLY falls back to read-only when they fail), a volume
     * whose journal needs replay or is unreadable as a journal, which Windows
     * hibernated or kept in its cache (restart area version 2.0, fast
     * boot), or whose flags ask for chkdsk mounts read-only with that
     * reason; rw_mount refuses every reason but NTFS_RO_OK. Reading needs no
     * replay: the journal is never applied (Linux ntfs3 fslog.c log_replay
     * does), so a read sees the metadata as last written to disk. A device
     * read error stays a refusal. Precedence of the reported reason:
     * hibernated, then recovery required, then dirty. */
    enum ntfs_ro_reason why=(flags&1) ? NTFS_RO_DIRTY : NTFS_RO_OK;
    if (flags&~9u) why=NTFS_RO_RECOVERY_REQUIRED;
    v->read_failed=false;
    err=log_clean(v);
    if (err==-NTFS_RO_ENOMEM || (err && v->read_failed)) return err;
    if (err==LOG_HIBERNATED) why=NTFS_RO_HIBERNATED;
    else if (err==UNSUP && why!=NTFS_RO_RECOVERY_REQUIRED) why=NTFS_RO_UNSUPPORTED; /* log geometry */
    else if (err) why=NTFS_RO_RECOVERY_REQUIRED;
    /* fx-ntfslogmerge: a journal to replay (or a hibernated Windows) also
     * names the refusal when a later check fails on the metadata it left
     * behind (the root index of a crash image before its replay): rw_mount
     * reports RECOVERY_REQUIRED, so ntfs_fs.c replays the log, as Linux
     * v6.12 fs/ntfs3/super.c ntfs_fill_super does before it loads $UpCase,
     * $Bitmap and the root directory. A device read error stays INVALID
     * (ro_mount). */
    if (reason && (why==NTFS_RO_RECOVERY_REQUIRED || why==NTFS_RO_HIBERNATED)) *reason=why;
    /* Never repair/fallback to the mirror; verify its first base record.
     * fx-ntfslogmerge: after the journal check, so that a replay cut
     * between its $MFT write and its $MFTMirr update is refused as
     * RECOVERY_REQUIRED and replayed again (the replay rewrites $MFTMirr;
     * Linux v6.12 ntfs_fill_super reads $MFTMirr only for its size before
     * ntfs_loadlog_and_replay). With a clean journal a mismatch is still
     * malformed, as libntfs-3g ntfs_device_mount refuses it. */
    err=disk_bytes(v,v->mirror_lcn << v->cluster_shift,v->extension,v->record_size);
    if (!err) err=record_header(v,v->extension,mft_ref,true);
    if (err) return err;
    err=record_read(v,0,v->record,false); if (err) return err;
    if (!equal(v->record,v->extension,u32(v->record+24))) return IO;
    err=record_read(v,10,v->record,false); if (err) return err;
    uint64_t up_ref=10 | (uint64_t)u16(v->record+16)<<48;
    err=build_stream(v,up_ref,0x80,"",&v->data);
    if (err || v->data.size!=UPCASE_BYTES || v->data.initialized!=v->data.size) return err ? err : IO;
    for (uint32_t k=0;k<UPCASE_PAGES;k++) {
        if (!(v->upcase[k]=mem_take(v,4096))) return -NTFS_RO_ENOMEM;
        err=stream_read(v,&v->data,(uint64_t)k*4096,v->upcase[k],4096); if (err) return err;
    }
    for (uint32_t i=0;i<65536;i++) {
        uint16_t upper=upc(v,(uint16_t)i);
        if (upc(v,upper)!=upper) return IO;
    }
    err=record_read(v,5,v->record,false); if (err) return err;
    v->root_ref=5 | (uint64_t)u16(v->record+16)<<48;
    err=directory_walk(v,v->root_ref,0,0); if (err) return err;
    uint64_t hiber;
    err=lookup_ref(v,v->root_ref,"hiberfil.sys",&hiber);
    if (err && err!=-NTFS_RO_ENOENT) return err;
    if (!err) {
        /* A short, unreadable or non-zero header counts as hibernated:
         * stricter than libntfs-3g ntfs_volume_check_hiberfile, which needs
         * the full header and refuses the "hibr"/"HIBR" magic. */
        v->read_failed=false;
        err=build_stream(v,hiber,0x80,"",&v->data);
        if (!err) err=v->data.size<4096 ? IO : stream_read(v,&v->data,0,v->index,4096);
        if (err==-NTFS_RO_ENOMEM || (err && v->read_failed)) return err;
        for (uint32_t i=0;!err && i<4096;i++) if (v->index[i]) err=IO;
        if (err) why=NTFS_RO_HIBERNATED;
    }
    v->mounted=true; *out=v; if (reason) *reason=why; return 0;
}
static int ro_mount(void *workspace, size_t bytes, const struct ntfs_ro_pages *pages, ntfs_ro_read_blocks read,
                    void *opaque, uint32_t sector, uint64_t sectors, struct ntfs_ro **out, enum ntfs_ro_reason *reason)
{
    int err=mount_impl(workspace,bytes,pages,read,opaque,sector,sectors,out,reason);
    if (err==UNSUP && reason) *reason=NTFS_RO_UNSUPPORTED;
    if (err==-NTFS_RO_ENOMEM && reason) *reason=NTFS_RO_INVALID;
    /* A reason other than INVALID on a failure comes from past the journal
     * check, where mount_impl has initialised the workspace. */
    if (err && reason && *reason!=NTFS_RO_INVALID && *reason!=NTFS_RO_UNSUPPORTED &&
        ((struct ntfs_ro *)workspace)->read_failed) *reason=NTFS_RO_INVALID;
    if (err && workspace && bytes>=CORE_BYTES && (!pages || (pages->alloc && pages->release)))
        mem_release_all((struct ntfs_ro *)workspace);
    return err;
}
int ntfs_ro_mount(void *workspace, size_t bytes, ntfs_ro_read_blocks read, void *opaque,
                  uint32_t sector, uint64_t sectors, struct ntfs_ro **out,
                  enum ntfs_ro_reason *reason)
{ return ro_mount(workspace,bytes,0,read,opaque,sector,sectors,out,reason); }
int ntfs_ro_mount_paged(void *workspace, size_t bytes, const struct ntfs_ro_pages *pages, ntfs_ro_read_blocks read,
                        void *opaque, uint32_t sector, uint64_t sectors, struct ntfs_ro **out,
                        enum ntfs_ro_reason *reason)
{ return pages ? ro_mount(workspace,bytes,pages,read,opaque,sector,sectors,out,reason) : -NTFS_RO_EINVAL; }
void ntfs_ro_unmount(struct ntfs_ro *v) { if (v) { v->mounted=false; mem_release_all(v); } }
int ntfs_ro_space(struct ntfs_ro *v, uint32_t *cluster_bytes,
                  uint64_t *total_clusters, uint64_t *free_clusters)
{
    if (!v || !v->mounted || !cluster_bytes || !total_clusters || !free_clusters)
        return -NTFS_RO_EINVAL;
    streams_settle(v);
    TRY(record_read(v,6,v->record,false));
    uint64_t ref=6 | (uint64_t)u16(v->record+16)<<48;
    TRY(build_stream(v,ref,0x80,"",&v->data));
    uint64_t bytes=(v->clusters+7)/8, free=0;
    if (v->data.size<bytes || v->data.initialized<bytes) return IO;
    uint8_t bitmap[512];
    for (uint64_t offset=0;offset<bytes;) {
        uint32_t n=bytes-offset>512 ? 512 : (uint32_t)(bytes-offset);
        TRY(stream_read(v,&v->data,offset,bitmap,n));
        for (uint32_t i=0;i<n;i++) {
            uint64_t first=(offset+i)*8;
            unsigned bits=v->clusters-first<8 ? (unsigned)(v->clusters-first) : 8;
            for (unsigned bit=0;bit<bits;bit++) free+=!(bitmap[i]&(1u<<bit));
        }
        offset+=n;
    }
    *cluster_bytes=v->cluster; *total_clusters=v->clusters; *free_clusters=free;
    return 0;
}
/* fx-ntfsbeta: the volume label, $VOLUME_NAME (0x60) of $Volume (record 3):
 * resident UTF-16, no terminator, at most 0x100 bytes (libntfs-3g 2026.9.28
 * volume.c ntfs_volume_rename refuses longer ones with ERANGE; Windows'
 * format and label commands take 32 characters). out (cap bytes, cap >= 1)
 * receives it in UTF-8, cut at a whole character; an unpaired surrogate or
 * a control character reads as '?'. A volume without the attribute has an
 * empty label (mkntfs without -L). */
int ntfs_ro_label(struct ntfs_ro *v, char *out, size_t cap)
{
    if (!v || !v->mounted || !out || !cap) return -NTFS_RO_EINVAL;
    out[0]=0; streams_settle(v);
    TRY(record_read(v,3,v->record,false));
    const uint8_t *a; TRY(find_attr(v->record,0x60,"",0,false,&a));
    if (!a) return 0;
    uint32_t len=u32(a+16), off=u16(a+20);
    if (a[8] || len&1 || len>0x100 || off+len>u32(a+4)) return IO;
    const uint8_t *p=a+off; size_t j=0;
    if (len>NTFS_RO_LABEL_UNITS*2) { /* Windows' VPB, at a whole character */
        len=NTFS_RO_LABEL_UNITS*2;
        if (u16(p+len-2)>=0xd800 && u16(p+len-2)<=0xdbff) len-=2;
    }
    for (uint32_t i=0;i<len/2;i++) {
        uint32_t c=u16(p+i*2);
        if (c>=0xd800 && c<=0xdbff && i+1<len/2 && u16(p+i*2+2)>=0xdc00 && u16(p+i*2+2)<=0xdfff)
            c=0x10000+((c-0xd800)<<10)+u16(p+(++i)*2)-0xdc00;
        else if ((c>=0xd800 && c<=0xdfff) || c<0x20 || c==0x7f) c='?';
        size_t need=c<0x80 ? 1 : c<0x800 ? 2 : c<0x10000 ? 3 : 4;
        if (j+need>=cap) break;
        if (need==1) out[j++]=(char)c;
        else if (need==2) { out[j++]=(char)(0xc0|(c>>6)); out[j++]=(char)(0x80|(c&63)); }
        else if (need==3) { out[j++]=(char)(0xe0|(c>>12)); out[j++]=(char)(0x80|((c>>6)&63)); out[j++]=(char)(0x80|(c&63)); }
        else {
            out[j++]=(char)(0xf0|(c>>18)); out[j++]=(char)(0x80|((c>>12)&63));
            out[j++]=(char)(0x80|((c>>6)&63)); out[j++]=(char)(0x80|(c&63));
        }
    }
    out[j]=0; return 0;
}
int ntfs_ro_root(struct ntfs_ro *v, struct ntfs_ro_node *out)
{ if (!v || !v->mounted || !out) return -NTFS_RO_EINVAL; streams_settle(v); return node_cached(v,v->root_ref,out); }
int ntfs_ro_open(struct ntfs_ro *v, uint64_t ref, struct ntfs_ro_node *out)
{ if (!v || !v->mounted || !out) return -NTFS_RO_EINVAL; streams_settle(v); return node_cached(v,ref,out); }
int ntfs_ro_entry(struct ntfs_ro *v, uint64_t ref, struct ntfs_ro_node *out)
{ if (!v || !v->mounted || !out) return -NTFS_RO_EINVAL; streams_settle(v); return entry_info(v,ref,out); }
int ntfs_ro_list(struct ntfs_ro *v, const struct ntfs_ro_node *dir, ntfs_ro_emit emit, void *opaque)
{
    if (!v || !v->mounted || !dir || !emit) return -NTFS_RO_EINVAL;
    streams_settle(v);
    return directory_walk(v,dir->reference,emit,opaque);
}
int ntfs_ro_lookup(struct ntfs_ro *v, const struct ntfs_ro_node *dir,
                   const char *name, struct ntfs_ro_node *out)
{
    if (!v || !v->mounted || !dir || !name || !out) return -NTFS_RO_EINVAL;
    streams_settle(v);
    uint64_t ref; TRY(lookup_ref(v,dir->reference,name,&ref));
    int e=node_cached(v,ref,out);
    if (e==UNSUP) out->reference=ref; /* fx-ntfsbeta: the name exists; its node is not opened */
    return e;
}
/* fx-ntfsreparse: the value of ref's $REPARSE_POINT (type 0xC0, unnamed),
 * resident or not, in the base record or an extension record its
 * $ATTRIBUTE_LIST names (build_stream). Windows bounds reparse data,
 * header and tag included, to 16 KiB (Microsoft Learn "Reparse Points":
 * "Reparse point data, including the tag and optional GUID, cannot exceed
 * 16 kilobytes"; ntfs3 reparse.max_size, ntfs-3g valid_reparse_data). A
 * value below the 8-byte header, above that bound or above cap is EIO /
 * EINVAL; a node without the attribute is ENOENT. */
int ntfs_ro_reparse(struct ntfs_ro *v, uint64_t ref, void *buf, size_t cap, size_t *length)
{
    if (length) *length=0;
    if (!v || !v->mounted || !buf || !length) return -NTFS_RO_EINVAL;
    streams_settle(v);
    TRY(build_stream(v,ref,0xc0,"",&v->data));
    /* Data no reparse point can hold is not interpreted (ntfs-3g reparse.c
     * valid_reparse_data refuses it too); the entry stays unopened. */
    if (v->data.size<8 || v->data.size>NTFS_RO_REPARSE_MAX) return UNSUP;
    if (v->data.size>cap) return -NTFS_RO_EINVAL;
    if (!v->data.resident && v->data.initialized<v->data.size) return UNSUP;
    TRY(stream_read(v,&v->data,0,buf,(size_t)v->data.size));
    *length=(size_t)v->data.size; return 0;
}
int ntfs_ro_pread(struct ntfs_ro *v, const struct ntfs_ro_node *n, uint64_t off,
                  void *buf, size_t size, size_t *read)
{
    if (read) *read=0;
    if (!v || !v->mounted || !n || !read || (!buf && size) || size>1048576) return -NTFS_RO_EINVAL;
    streams_settle(v);
    struct ntfs_ro_node actual; TRY(node_cached(v,n->reference,&actual));
    if (actual.directory) return -NTFS_RO_EISDIR;
    if (off>=actual.size || !size) return 0;
    if (size>actual.size-off) size=(size_t)(actual.size-off);
    v->cu_owner=n->reference; /* fx-ntfswrite round 2: its last decompressed unit is kept */
    int e=stream_read(v,&v->rdata,off,buf,size);
    v->cu_owner=0; TRY(e);
    *read=size; return 0;
}

/* ======================= public write API (fx-bc-ntfsw) ======================= */
/* fx-ntfswrite: list cleanups belong to the operation that scheduled them
 * (each runs them once its base record is durable); one that failed before
 * its base was stored must never strip a later operation's extension
 * records, so every write operation starts with none pending. */
static void rw_enter(struct ntfs_ro *v)
{
    zero(&v->cleanup,sizeof(v->cleanup)); v->newref_count=0; v->cu_cached=false; v->convert=false;
    /* fx-ntfswrite round 3: the read cache is stale from here on; scratch
     * streams and list chunks of the last call go back to the page source. */
    v->generation++; v->rd_valid=false; stream_clear(&v->rdata); streams_settle(v); lchunks_trim(v);
}
#define RW_CHECK(v) do { if (!(v) || !(v)->mounted) return -NTFS_RO_EINVAL; if (!(v)->writable) return EROFS_; rw_enter(v); } while (0)
#define DATA_UNWRITABLE 0xc0ffu /* compressed, encrypted or sparse stream */

static int file_open_rw(struct ntfs_ro *v, uint64_t ref)
{ TRY(record_read(v,ref,v->filerec,true)); return rec_writable(v->filerec); }
/* Encrypted streams stay read-only for writing: their bytes on disk are not
 * the file's data (libntfs-3g refuses them without efs_raw). EROFS (the
 * volume is writable, this content is not), checked before anything is
 * written. fx-ntfswrite round 2: LZNT1-compressed streams are written
 * (compression method 1); another method is refused the same way. */
#define DATA_ENCODED 0x40feu
static int data_writable(struct ntfs_ro *v)
{
    uint32_t off;
    if (!rec_attr(v->filerec,0x10,"",&off) && (u32(v->filerec+off+u16(v->filerec+off+20)+32)&0x4000)) return EROFS_;
    if (!rec_attr(v->filerec,0x80,"",&off) && (u16(v->filerec+off+12)&DATA_ENCODED)) return EROFS_;
    return 0;
}
/* The size fields a FILE_NAME duplicates, wherever $DATA lives, read from
 * the header of its extent at VCN 0 (no runlist parse, so compressed and
 * encrypted streams too). fx-ntfswrite: Linux v6.12.118 fs/ntfs3/frecord.c
 * ni_update_parent duplicates the total (allocated clusters) size of a
 * sparse or compressed stream, its allocated size otherwise, and a resident
 * value's size rounded to 8. */
static int data_sizes(struct ntfs_ro *v, uint64_t ref, const uint8_t *rec, uint64_t *alloc, uint64_t *size)
{
    *alloc=*size=0; uint32_t off; const uint8_t *a=0;
    if (!rec_attr(rec,0x80,"",&off) && (!rec[off+8] || !u64(rec+off+16))) a=rec+off;
    else {
        const uint8_t *list; TRY(find_attr(rec,0x20,"",0,false,&list));
        if (!list) return 0;
        uint64_t where; int e=list_find(v,rec,0x80,"",&where);
        if (e==-NTFS_RO_ENOENT) return 0;
        TRY(e);
        TRY(record_read(v,where,v->extension,true));
        if ((where&REF_MASK)!=(ref&REF_MASK) && u64(v->extension+32)!=ref) return IO;
        const uint8_t *b; TRY(find_attr(v->extension,0x80,"",0,false,&b));
        if (!b || (b[8] && u64(b+16))) return IO;
        a=b;
    }
    if (!a[8]) { *size=u32(a+16); *alloc=align8((uint32_t)*size); return 0; }
    *size=u64(a+48);
    *alloc=(u16(a+12)&NR_FLAGS_LONG) && u16(a+32)>=72 ? u64(a+64) : u64(a+40);
    return 0;
}
/* Appends a sparse run of count clusters at the end of s. */
static int stream_hole(struct ntfs_ro *v, struct stream *s, uint64_t count)
{
    if (!count) return 0;
    struct run *last=s->count ? run_at(s,s->count-1) : 0;
    if (last && last->lcn==SPARSE) last->length+=count;
    else TRY(run_push(v,s,(struct run){s->coverage,SPARSE,count}));
    s->coverage+=count; s->allocated+=count << v->cluster_shift; return 0;
}
/* Sparse clusters [c0,c1) of s get real clusters (Windows allocates sparse
 * data on write); the bytes of new clusters outside [wfrom,wto) are zeroed.
 * Uses v->work2 as scratch. */
static int stream_fill(struct ntfs_ro *v, struct stream *s, uint64_t c0, uint64_t c1, uint64_t wfrom, uint64_t wto,
                       bool *filled)
{
    /* fx-ntfswrite round 3: from the run holding c0 (binary search). */
    uint32_t first=c0<s->coverage ? run_index(s,c0) : s->count;
    for (uint32_t i=first==UINT32_MAX ? 0 : first;i<s->count;i++) {
        struct run r=(*run_at(s,i));
        if (r.vcn>=c1) break;
        if (r.lcn!=SPARSE || r.vcn+r.length<=c0) continue;
        uint64_t a=r.vcn<c0 ? c0 : r.vcn, b=r.vcn+r.length>c1 ? c1 : r.vcn+r.length;
        struct stream *t=&v->work2; stream_clear(t);
        TRY(alloc_clusters(v,t,b-a,false));
        *filled=true; /* a hole became clusters: the runlist changed even if its length did not */
        uint32_t pieces=(a>r.vcn)+t->count+(b<r.vcn+r.length);
        { int e=run_room(v,s,s->count-1+pieces); if (e) { free_clusters(v,t,0); return e; } }
        for (uint32_t k=s->count;k>i+1;k--) *run_at(s,k-1+pieces-1)=*run_at(s,k-1);
        uint32_t at=i;
        if (a>r.vcn) *run_at(s,at++)=(struct run){r.vcn,SPARSE,a-r.vcn};
        for (uint32_t k=0;k<t->count;k++) { struct run q=*run_at(t,k); *run_at(s,at++)=(struct run){a+q.vcn,q.lcn,q.length}; }
        if (b<r.vcn+r.length) *run_at(s,at++)=(struct run){b,SPARSE,r.vcn+r.length-b};
        s->count+=pieces-1;
        uint64_t lo=a << v->cluster_shift, hi=b << v->cluster_shift;
        if (lo<wfrom) TRY(stream_zero(v,s,lo,(wfrom<hi ? wfrom : hi)-lo));
        if (wto<hi) { uint64_t from=wto>lo ? wto : lo; TRY(stream_zero(v,s,from,hi-from)); }
        i=at-1;
    }
    return 0;
}
static void si_touch(struct ntfs_ro *v, uint8_t *rec, bool written)
{
    uint32_t off; if (rec_attr(rec,0x10,"",&off)) return;
    uint8_t *info=rec+off+u16(rec+off+20);
    if (written) { put64(info+8,v->now); put64(info+24,v->now); }
    put64(info+16,v->now);
}
static int stream_cut(struct stream *s, uint64_t keep, uint32_t shift)
{
    for (uint32_t i=s->count;i>0;i--) {
        struct run *r=run_at(s,i-1);
        if (r->vcn+r->length<=keep) break;
        if (r->vcn<keep) r->length=keep-r->vcn; else s->count=i-1;
    }
    s->coverage=keep; s->allocated=keep << shift; return 0;
}
/* INDX blocks written by the index engine are durable before the record
 * that references them (bitmap bits, runlist, root entries). */
static int dir_touch_store(struct ntfs_ro *v, uint64_t dir)
{
    if (v->rootref && (u64(v->rootrec+32)&REF_MASK)!=(dir&REF_MASK)) return IO;
    si_touch(v,v->dirrec,true); TRY(ix_bits_store(v,dir)); TRY(wflush(v));
    TRY(base_store(v,dir&REF_MASK,v->dirrec));
    /* fx-ntfswrite: a root in an extension record (entries added or removed
     * since the last commit; structural changes went through ix_commit_root). */
    return root_store(v);
}

size_t ntfs_rw_workspace_size(void) { return CORE_BYTES+RW_ARENA; }
bool ntfs_rw_writable(const struct ntfs_ro *v) { return v && v->mounted && v->writable; }
void ntfs_rw_clock(struct ntfs_ro *v, uint64_t now) { if (v) v->now=now; }
void ntfs_rw_preallocate(struct ntfs_ro *v, bool on) { if (v) v->exact=!on; }

static int rw_mount(void *workspace, size_t bytes, const struct ntfs_ro_pages *pages, ntfs_ro_read_blocks read,
                    ntfs_rw_write_blocks write, ntfs_rw_flush flush, void *opaque, uint32_t sector,
                    uint64_t sectors, uint64_t now, struct ntfs_ro **out, enum ntfs_ro_reason *reason);
int ntfs_rw_mount(void *workspace, size_t bytes, ntfs_ro_read_blocks read, ntfs_rw_write_blocks write,
                  ntfs_rw_flush flush, void *opaque, uint32_t sector, uint64_t sectors, uint64_t now,
                  struct ntfs_ro **out, enum ntfs_ro_reason *reason)
{ return rw_mount(workspace,bytes,0,read,write,flush,opaque,sector,sectors,now,out,reason); }
int ntfs_rw_mount_paged(void *workspace, size_t bytes, const struct ntfs_ro_pages *pages, ntfs_ro_read_blocks read,
                        ntfs_rw_write_blocks write, ntfs_rw_flush flush, void *opaque, uint32_t sector,
                        uint64_t sectors, uint64_t now, struct ntfs_ro **out, enum ntfs_ro_reason *reason)
{ return pages ? rw_mount(workspace,bytes,pages,read,write,flush,opaque,sector,sectors,now,out,reason) : -NTFS_RO_EINVAL; }
static int rw_mount(void *workspace, size_t bytes, const struct ntfs_ro_pages *pages, ntfs_ro_read_blocks read,
                    ntfs_rw_write_blocks write, ntfs_rw_flush flush, void *opaque, uint32_t sector,
                    uint64_t sectors, uint64_t now, struct ntfs_ro **out, enum ntfs_ro_reason *reason)
{
    enum ntfs_ro_reason why=NTFS_RO_INVALID;
    if (reason) *reason=why;
    if (!write || !out) return -NTFS_RO_EINVAL;
    int e=ro_mount(workspace,bytes,pages,read,opaque,sector,sectors,out,&why);
    if (reason) *reason=why;
    if (e) return e;
    struct ntfs_ro *v=*out;
    /* chkdsk pending, journal to replay or hibernated: never write. */
    if (why!=NTFS_RO_OK) { v->mounted=false; mem_release_all(v); *out=0; return IO; }
    if (!(v->dirrec=mem_take(v,REC_MAX)) || !(v->filerec=mem_take(v,REC_MAX)) || !(v->auxrec=mem_take(v,REC_MAX)) ||
        !(v->tmp=mem_take(v,REC_MAX)) || !(v->rootsave=mem_take(v,REC_MAX)) || !(v->extrec=mem_take(v,REC_MAX)) ||
        !(v->oldrec=mem_take(v,REC_MAX)) || !(v->io=mem_take(v,4096)) || !(v->block2=mem_take(v,INDEX_MAX)) ||
        !(v->staging=mem_take(v,INDEX_MAX)) || !(v->left=mem_take(v,INDEX_MAX)) || !(v->sd=mem_take(v,SD_MAX)) ||
        !(v->sd2=mem_take(v,SD_MAX)) || !(v->listbuf=mem_take(v,LIST_MAX)) || !(v->oldlist=mem_take(v,LIST_MAX)) ||
        !(v->ixbits=mem_take(v,IXBITS_MAX)) || !(v->mftext[0]=mem_take(v,REC_MAX)) || !(v->mftext[1]=mem_take(v,REC_MAX)) ||
        !(v->undorec=mem_take(v,REC_MAX)) || !(v->rootrec=mem_take(v,REC_MAX)) || !(v->rootio=mem_take(v,REC_MAX)) ||
        !(v->verrec=mem_take(v,REC_MAX))) {
        v->mounted=false; mem_release_all(v); *out=0; if (reason) *reason=NTFS_RO_INVALID; return -NTFS_RO_ENOMEM;
    }
    v->write=write; v->flush=flush; v->now=now;
    e=record_read(v,6,v->record,false);
    if (!e) e=build_stream(v,6|(uint64_t)u16(v->record+16)<<48,0x80,"",&v->data);
    if (!e && (v->data.resident || v->data.initialized!=v->data.size || v->data.size*8<v->clusters)) e=IO;
    if (!e) e=stream_assign(v,&v->lcnbmp,&v->data);
    if (!e) e=record_read(v,0,v->record,false);
    if (!e) e=build_stream(v,(uint64_t)u16(v->record+16)<<48,0xb0,"",&v->data);
    if (!e && (v->data.resident || v->data.initialized>v->data.size)) e=IO;
    if (!e) e=stream_assign(v,&v->mftbmp,&v->data);
    if (!e) e=record_read(v,1,v->record,false);
    if (!e) e=build_stream(v,1|(uint64_t)u16(v->record+16)<<48,0x80,"",&v->data);
    if (!e && (v->data.resident || !v->data.count || (*run_at(&v->data,0)).lcn!=v->mirror_lcn ||
               v->data.size<v->record_size || v->data.size>16u*v->record_size)) e=IO;
    if (!e) {
        v->mirror_records=(uint32_t)(v->data.size/v->record_size);
        e=record_read(v,3,v->record,false);
    }
    if (!e) {
        v->volume_ref=3|(uint64_t)u16(v->record+16)<<48;
        v->mft_zone_end=v->mft_lcn+v->clusters/8; if (v->mft_zone_end>v->clusters) v->mft_zone_end=v->clusters;
        v->data_hint=v->mft_zone_end; v->writable=true;
        if (reason) *reason=NTFS_RO_OK;
        return 0;
    }
    v->mounted=false; mem_release_all(v); *out=0;
    if (reason) *reason=e==UNSUP ? NTFS_RO_UNSUPPORTED : NTFS_RO_INVALID;
    return e;
}
int ntfs_rw_unmount(struct ntfs_ro *v)
{
    if (!v || !v->mounted) return -NTFS_RO_EINVAL;
    int e=0;
    if (v->writable) {
        e=pending_sync(v);
        if (!e) e=wflush(v);
        if (!e && v->dirty_set && !v->keep_dirty) { e=volume_flag(v,false); if (!e) v->dirty_set=false; }
    }
    v->writable=false; v->mounted=false; mem_release_all(v);
    return e;
}
int ntfs_rw_sync(struct ntfs_ro *v)
{
    RW_CHECK(v);
    TRY(pending_sync(v)); return wflush(v);
}
/* fx-usbstick round 2: the volume-level sync of Linux v6.12
 * fs/ntfs3/super.c ntfs_sync_fs (ntfs_set_state(sbi, NTFS_DIRTY_CLEAR) once
 * everything is written): the volume is left clean, so a removable volume
 * pulled after the quick-removal sync needs no chkdsk. ensure_dirty sets the
 * flag again, durable, before the next change (its log_reset then finds the
 * journal already empty). A failure that left work for chkdsk keeps it. */
int ntfs_rw_sync_volume(struct ntfs_ro *v)
{
    TRY(ntfs_rw_sync(v));
    if (v->dirty_set && !v->keep_dirty) { TRY(volume_flag(v,false)); v->dirty_set=false; }
    return 0;
}
int ntfs_rw_free_space(struct ntfs_ro *v, uint64_t *free_bytes, uint32_t *cluster_bytes)
{
    if (!v || !v->mounted || !free_bytes || !cluster_bytes) return -NTFS_RO_EINVAL;
    *cluster_bytes=v->cluster; *free_bytes=0;
    if (!v->writable) return EROFS_;
    uint64_t free; TRY(free_count(v,&free));
    *free_bytes=free << v->cluster_shift; return 0;
}

/* Stores v->filerec after its names changed: the attribute list follows. */
static int file_store(struct ntfs_ro *v, uint64_t ref)
{ TRY(list_touch(v,v->filerec,ref)); return base_store(v,ref&REF_MASK,v->filerec); }
/* fx-ntfswrite round 3: the distinct extension records the list of base
 * record rec names (only those listing an attribute of type when type is
 * set), sorted by record number, into v->recv (*count entries): no limit
 * (name_records kept 128 in v->extrefs and its callers 16). Two entries
 * naming one record with different sequence numbers are damage. */
static bool rec_before(const struct stream *t, uint32_t i, uint32_t j)
{
    uint64_t a=run_at(t,i)->vcn, b=run_at(t,j)->vcn;
    return (a&REF_MASK)!=(b&REF_MASK) ? (a&REF_MASK)<(b&REF_MASK) : a<b;
}
static void rec_swap(struct stream *t, uint32_t i, uint32_t j)
{ struct run x=*run_at(t,i); *run_at(t,i)=*run_at(t,j); *run_at(t,j)=x; }
static void rec_sift(struct stream *t, uint32_t root, uint32_t n)
{
    for (;;) {
        uint32_t big=root, l=2*root+1, r=l+1;
        if (l<n && rec_before(t,big,l)) big=l;
        if (r<n && rec_before(t,big,r)) big=r;
        if (big==root) return;
        rec_swap(t,root,big); root=big;
    }
}
static int list_records(struct ntfs_ro *v, const uint8_t *rec, uint64_t base, uint32_t type, uint32_t *count)
{
    struct lview l; uint32_t n=0; *count=0;
    TRY(list_current(v,rec,&l,0));
    stream_clear(&v->recv);
    for (uint64_t off=0,next;off<l.len;off=next) {
        const uint8_t *e; TRY(lview_at(v,&l,off,&e)); next=off+u16(e+4);
        uint64_t r=u64(e+16);
        if ((type && u32(e)!=type) || (r&REF_MASK)==(base&REF_MASK)) continue;
        if (n && run_at(&v->recv,n-1)->vcn==r) continue; /* consecutive entries of one record */
        TRY(vec_set(v,&v->recv,n,r,0,0)); n++;
    }
    struct stream *t=&v->recv;
    for (uint32_t i=n/2;i>0;i--) rec_sift(t,i-1,n);
    for (uint32_t i=n;i>1;i--) { rec_swap(t,0,i-1); rec_sift(t,0,i-1); }
    uint32_t k=0;
    for (uint32_t i=0;i<n;i++) {
        uint64_t r=run_at(t,i)->vcn;
        if (k && (run_at(t,k-1)->vcn&REF_MASK)==(r&REF_MASK)) { if (run_at(t,k-1)->vcn!=r) return IO; continue; }
        run_at(t,k++)->vcn=r;
    }
    *count=k; return 0;
}
static uint64_t list_record(struct ntfs_ro *v, uint32_t i) { return run_at(&v->recv,i)->vcn; }
/* The FILE_NAMEs of one link: the long name and, for a WIN32 name, its
 * generated DOS alias, as complete index entries (v->sd+1024, v->sd+3072);
 * each entry's key is the FILE_NAME the record gets. */
struct link { uint32_t count; uint8_t *entry[2]; };
static const uint8_t *link_name(const struct link *l, uint32_t i) { return l->entry[i]+16; }
static bool fn_same(const uint8_t *a, const uint8_t *b)
{ return (u64(a)&REF_MASK)==(u64(b)&REF_MASK) && a[64]==b[64] && a[65]==b[65] && equal(a+66,b+66,a[64]*2u); }
static bool link_has(const struct link *l, const uint8_t *fn)
{
    for (uint32_t i=0;l && i<l->count;i++) if (fn_same(link_name(l,i),fn)) return true;
    return false;
}
static uint32_t fn_units(const uint8_t *fn, uint16_t name[255])
{ for (uint32_t k=0;k<fn[64];k++) name[k]=u16(fn+66+k*2); return fn[64]; }
/* Review fixes 2: the index entries a namespace operation removed stay at
 * v->sd+5120 until it completes, so a failure can put them back.
 * fx-ntfsbeta: each 1024-byte slot also keeps, at GONE_DUP, the duplicated
 * information (times, sizes, flags, reparse tag: FILE_NAME bytes 8-63) of
 * the index entry as it was, with GONE_DUP+56 set when it was captured: the
 * index copy is the one Windows and libntfs-3g keep current, the record's
 * $FILE_NAME may lag, so an entry put back carries what the index held. */
#define GONE_DUP 960u
static void names_gone(struct ntfs_ro *v, uint64_t ref, uint64_t where, uint16_t id, const uint8_t *fn, uint32_t len)
{
    if (v->gone_count==GONE_MAX) { v->gone_overflow=true; return; }
    v->gone_rec[v->gone_count]=where; v->gone_id[v->gone_count]=id;
    uint8_t *slot=v->sd+5120+v->gone_count++*1024u;
    entry_build(slot,ref,fn,len); slot[GONE_DUP+56]=0;
}
/* Removes the index entry of FILE_NAME fn when it names file ref; slot
 * (a names_gone slot or 0) receives the entry's duplicated information. */
static int ix_remove_ref(struct ix *x, const uint8_t *fn, uint64_t ref, uint8_t *slot)
{
    struct ntfs_ro *v=x->v; uint16_t nm[255]; uint32_t n=fn_units(fn,nm); bool found;
    TRY(ix_find(x,nm,n,&found)); if (!found) return -NTFS_RO_ENOENT;
    uint8_t *h; uint32_t s,e; TRY(ix_load(x,v->path[v->depth].vcn,&h,&s,&e));
    if ((u64(h+v->path[v->depth].pos)&REF_MASK)!=(ref&REF_MASK)) return -NTFS_RO_ENOENT;
    if (slot) {
        uint32_t len,flags; TRY(ix_entry_check(x,h,v->path[v->depth].pos,e,&len,&flags));
        copy(slot+GONE_DUP,h+v->path[v->depth].pos+16+8,56); slot[GONE_DUP+56]=1;
    }
    return ix_remove(x,nm,n);
}
/* One record's names of a link in dir: probe (any match, pair) or strip.
 * only: exactly the names of that link (a link being taken back, which may
 * not have reached the index); keep: names never touched. */
static int names_pass(struct ntfs_ro *v, struct ix *x, uint8_t *rec, uint64_t where, uint64_t ref, uint64_t dir, const uint16_t *name,
                      uint32_t units, const struct link *keep, const struct link *only, bool strip, bool pair, bool *any,
                      bool *paired, uint32_t *links, bool *changed)
{
    for (uint32_t pass=0;pass<ATTR_MAX;pass++) {
        uint32_t used=u32(rec+24), pos=u16(rec+20); bool again=false;
        for (uint32_t i=0;i<ATTR_MAX && !again;i++) {
            const uint8_t *a; TRY(attribute(rec,used,pos,&a)); if (!a) break;
            if (u32(a)==0x30 && !a[8] && !link_has(keep,a+u16(a+20))) {
                const uint8_t *fn=a+u16(a+20); bool here=(u64(fn)&REF_MASK)==(dir&REF_MASK);
                bool same=only ? link_has(only,fn) : here && !ix_collate(v,name,units,fn+66,fn[64]);
                if (!strip && same) { *any=true; if (fn[65]==1 || fn[65]==2) *paired=true; }
                if (strip && (same || (!only && pair && here && (fn[65]==1 || fn[65]==2)))) {
                    /* A FILE_NAME without its index entry is damage: never drop
                     * it silently. Kept first: a removal that fails halfway may
                     * already have taken the entry out (names_restore). */
                    uint32_t mark=v->gone_count;
                    names_gone(v,ref,where,u16(a+14),fn,u32(a+16));
                    int e=ix_remove_ref(x,fn,ref,v->gone_count>mark ? v->sd+5120+mark*1024u : 0);
                    if (e==-NTFS_RO_ENOENT && !only) return IO;
                    if (e && e!=-NTFS_RO_ENOENT) return e;
                    if (e) v->gone_count=mark; /* never indexed: nothing to put back */
                    (*links)++; /* every $FILE_NAME is counted in the record's link count */
                    TRY(rec_remove_attr(v,rec,(uint32_t)(a-rec))); *changed=true; again=true; continue;
                }
            }
            pos+=u32(a+4);
        }
        if (!again) return 0;
    }
    return UNSUP;
}
/* The FILE_NAMEs of one link in directory dir, in the base record and in
 * extension records: every name that collates with name and, when one of
 * them belongs to a WIN32/DOS pair (namespace 1 or 2), the other half of the
 * pair, so removing or renaming through either the long name or its 8.3
 * alias drops both (only: exactly the names of that link instead). Each
 * leaves the index, then its record (extension records are stored here;
 * v->filerec by the caller, list rebuilt). *links counts every removed
 * $FILE_NAME (aliases too: the record's link count counts them, review fix
 * 2); the removed index entries are kept (names_gone). */
static int names_unlink(struct ntfs_ro *v, struct ix *x, uint64_t dir, const uint16_t *name,
                        uint32_t units, const struct link *keep, const struct link *only, uint32_t *links)
{
    *links=0; bool any=false, pair=false, changed=false; uint32_t count;
    uint64_t ref=(uint64_t)u32(v->filerec+44)|(uint64_t)u16(v->filerec+16)<<48;
    v->gone_count=0; v->gone_overflow=false;
    TRY(names_pass(v,x,v->filerec,0,ref,dir,name,units,keep,only,false,false,&any,&pair,links,&changed));
    TRY(list_records(v,v->filerec,ref,0x30,&count));
    for (uint32_t i=0;i<count;i++) {
        uint64_t r=list_record(v,i);
        TRY(record_read(v,r,v->oldrec,true));
        TRY(names_pass(v,x,v->oldrec,r,ref,dir,name,units,keep,only,false,false,&any,&pair,links,&changed));
    }
    if (!any) return 0;
    TRY(names_pass(v,x,v->filerec,0,ref,dir,name,units,keep,only,true,pair,&any,&pair,links,&changed));
    for (uint32_t i=0;i<count;i++) {
        uint64_t r=list_record(v,i); changed=false;
        TRY(record_read(v,r,v->oldrec,true));
        TRY(names_pass(v,x,v->oldrec,r,ref,dir,name,units,keep,only,true,pair,&any,&pair,links,&changed));
        if (changed) TRY(record_store(v,r&REF_MASK,v->oldrec));
    }
    return 0;
}
/* The FILE_NAMEs of the file (v->filerec and its extension records):
 * mode 0 copies into out the one in dir that collates with name, mode 1 the
 * one in dir with namespace ns, mode 2 finds one equal to out and, when
 * edit is set, rewrites it in place with edit (same length) and stores its
 * record. */
static int name_visit(struct ntfs_ro *v, uint8_t *rec, uint64_t dir, const uint16_t *name, uint32_t units, uint8_t ns,
                      uint32_t mode, uint8_t *out, const uint8_t *edit, bool *found)
{
    uint32_t used=u32(rec+24), pos=u16(rec+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; TRY(attribute(rec,used,pos,&a)); if (!a) return 0;
        if (u32(a)==0x30 && !a[8]) {
            uint8_t *fn=rec+pos+u16(a+20); bool here=(u64(fn)&REF_MASK)==(dir&REF_MASK);
            if (mode==2 ? fn_same(fn,out) : here && (mode ? fn[65]==ns : !ix_collate(v,name,units,fn+66,fn[64]))) {
                if (mode<2) copy(out,fn,66+fn[64]*2u);
                else if (edit) copy(fn,edit,66+edit[64]*2u);
                *found=true; return 0;
            }
        }
        pos+=u32(a+4);
    }
    return UNSUP;
}
static int name_find(struct ntfs_ro *v, uint64_t dir, const uint16_t *name, uint32_t units, uint8_t ns, uint32_t mode,
                     uint8_t *out, const uint8_t *edit, bool *found)
{
    uint64_t ref=(uint64_t)u32(v->filerec+44)|(uint64_t)u16(v->filerec+16)<<48; uint32_t count;
    *found=false;
    TRY(name_visit(v,v->filerec,dir,name,units,ns,mode,out,edit,found));
    if (*found) return edit ? base_store(v,ref&REF_MASK,v->filerec) : 0;
    TRY(list_records(v,v->filerec,ref,0x30,&count));
    for (uint32_t i=0;i<count;i++) {
        uint64_t r=list_record(v,i);
        TRY(record_read(v,r,v->oldrec,true));
        TRY(name_visit(v,v->oldrec,dir,name,units,ns,mode,out,edit,found));
        if (*found) return edit ? record_store(v,r&REF_MASK,v->oldrec) : 0;
    }
    return 0;
}
/* Puts back what names_unlink removed: a FILE_NAME already stripped from
 * its extension record returns there with its old instance (the base, not
 * stored, still lists it), then every missing index entry. *lost counts
 * names that cannot return. */
static int names_restore(struct ntfs_ro *v, struct ix *x, uint32_t *lost)
{
    *lost=v->gone_overflow ? 1 : 0;
    for (uint32_t i=0;i<v->gone_count;i++) {
        uint8_t *e=v->sd+5120+i*1024u; bool held, found; uint16_t nm[255];
        TRY(name_find(v,0,0,0,0,2,e+16,0,&held));
        if (!held && v->gone_rec[i]) {
            uint32_t off; uint64_t r=v->gone_rec[i];
            TRY(record_read(v,r,v->oldrec,true));
            int k=attr_add_resident(v,v->oldrec,0x30,"",e+16,u16(e+10),1,&off);
            if (!k) { put16(v->oldrec+off+14,v->gone_id[i]); k=record_store(v,r&REF_MASK,v->oldrec); }
            if (!k) k=wflush(v);
            held=!k;
        }
        if (!held) { (*lost)++; continue; }
        uint32_t n=fn_units(e+16,nm);
        TRY(ix_find(x,nm,n,&found));
        if (e[GONE_DUP+56]) copy(e+16+8,e+GONE_DUP,56); /* fx-ntfsbeta: as the index held it */
        if (!found) TRY(ix_add(x,e));
    }
    return 0;
}
/* A failed unlink of names in dir: the removed entries come back. */
static int names_undo(struct ntfs_ro *v, uint64_t ref, uint64_t dir, int e)
{
    struct ix x; uint32_t lost=0; v->ixbits_dirty=false;
    int r=file_open_rw(v,ref);
    if (!r) r=ix_open(v,&x,dir);
    if (!r) r=names_restore(v,&x,&lost);
    if (!r) r=dir_touch_store(v,dir);
    if (!r) r=wflush(v);
    if (r || lost) { v->ixbits_dirty=false; v->keep_dirty=true; }
    return e;
}
/* A full base record (common on volumes ntfs-3g or Windows filled) makes
 * room for new names by moving its non-resident $DATA to extension records. */
static int base_room(struct ntfs_ro *v, uint64_t ref, uint32_t need)
{
    if (v->record_size-u32(v->filerec+24)>=need) return 0;
    uint32_t off;
    if (rec_attr(v->filerec,0x80,"",&off) || !v->filerec[off+8]) return 0; /* nothing to move: ENOSPC follows */
    TRY(build_stream(v,ref,0x80,"",&v->scratch));
    return nr_spill(v,v->filerec,ref,0x80,"",&v->scratch,v->scratch.flags,v->scratch.cunit);
}
/* Review fix 4: a resident attribute moves to clusters (Windows makes a
 * stream non-resident when its record fills). The record is changed in
 * memory; the clusters are in the operation's journal. */
static int cw_apply(struct ntfs_ro *v, uint64_t ref, struct stream *s, uint64_t off, const uint8_t *buf, size_t n,
                    const uint8_t *res, uint32_t rl);
static int cw_release(struct ntfs_ro *v, struct stream *l);
static int attr_evict(struct ntfs_ro *v, uint64_t ref, uint32_t type)
{
    uint32_t doff; if (rec_attr(v->filerec,type,"",&doff) || v->filerec[doff+8]) return 0;
    uint8_t *a=v->filerec+doff; uint32_t vl=u32(a+16);
    if (!vl || u32(a+4)<=80) return 0; /* a non-resident header would not be smaller */
    copy(v->sd2,a+u16(a+20),vl);
    stream_clear(&v->work); v->work.present=1;
    uint16_t flags=u16(a+12); int e;
    if (type==0x80 && (flags&1) && v->cluster<=4096) {
        /* fx-ntfswrite round 2: a compressed file's value stays compressed
         * (every cluster of v->work is new: freed below on failure). */
        v->work.flags=flags; v->work.cunit=4;
        stream_clear(&v->cnew); stream_clear(&v->cfree);
        e=cw_apply(v,ref,&v->work,0,v->sd2,vl,0,0);
        if (e) { cw_release(v,&v->cnew); stream_clear(&v->cfree); return e; }
        stream_clear(&v->cnew); stream_clear(&v->cfree);
    } else {
        flags=0;
        TRY(alloc_clusters(v,&v->work,(vl+v->cluster-1) >> v->cluster_shift,false));
        e=stream_write(v,&v->work,0,v->sd2,vl);
        if (!e) v->work.size=v->work.initialized=vl;
    }
    if (!e) e=wflush(v);  /* data before the record */
    if (!e) e=rec_remove_attr(v,v->filerec,doff);
    if (!e) e=nr_commit(v,v->filerec,ref,type,"",&v->work,flags,v->work.cunit);
    if (e) { free_clusters(v,&v->work,0); return e; }
    return 0;
}
/* Builds the entries of a new link of ref named units in dir (nothing
 * changes). x is open on dir (the alias must not collate with its names);
 * tag is the reparse tag of a reparse point (rename_tag), else 0. */
static int names_build(struct ntfs_ro *v, struct ix *x, uint64_t dir, uint64_t ref, const uint16_t *units,
                       uint32_t count, uint32_t flags, uint64_t alloc, uint64_t size, uint32_t tag, struct link *l)
{
    uint8_t ns=name_space(units,count); uint16_t alias[12]; uint32_t an=0;
    l->count=0;
    if (ns==1) TRY(short_generate(x,units,count,alias,&an));
    uint8_t *fn=v->sd; uint32_t len=filename_build(fn,dir,v->now,alloc,size,flags,units,count,ns);
    put32(fn+60,tag);
    l->entry[0]=v->sd+1024; entry_build(l->entry[0],ref,fn,len); l->count=1;
    if (!an) return 0;
    len=filename_build(fn,dir,v->now,alloc,size,flags,alias,an,2); put32(fn+60,tag);
    l->entry[1]=v->sd+3072; entry_build(l->entry[1],ref,fn,len); l->count=2;
    return 0;
}
/* Review fixes 2: room in the directory index for every entry of l before
 * anything else changes; the splits keep the tree valid and stay. */
static int names_prepare(struct ix *x, const struct link *l, uint64_t reserve)
{
    uint32_t need=0; int e=0;
    for (uint32_t i=0;i<l->count;i++) need+=u16(l->entry[i]+8);
    x->v->reserve=reserve;
    for (uint32_t i=0;!e && i<l->count;i++) { uint16_t nm[255]; uint32_t n=fn_units(link_name(l,i),nm); e=ix_prepare(x,nm,n,need); }
    x->v->reserve=0;
    return e;
}
/* The clusters names_attach may take for l in v->filerec: the resident
 * $DATA and descriptor moved out, and room for the list when it is (or may
 * become) non-resident. names_prepare leaves them free. */
static uint64_t names_reserve(struct ntfs_ro *v, const struct link *l)
{
    const uint8_t *list=0; uint32_t need=0, gain=0; uint64_t clusters=0;
    find_attr(v->filerec,0x20,"",0,false,&list);
    for (uint32_t i=0;i<l->count;i++) need+=align8(24+u16(l->entry[i]+10))+(list ? list_entry_len(0) : 0);
    uint32_t room=v->record_size-u32(v->filerec+24);
    if (room>=need) return 0;
    static const uint32_t types[2]={0x80,0x50};
    for (uint32_t i=0;i<2;i++) {
        uint32_t off; if (rec_attr(v->filerec,types[i],"",&off) || v->filerec[off+8]) continue;
        uint32_t vl=u32(v->filerec+off+16), len=u32(v->filerec+off+4);
        if (vl && len>80) { clusters+=(vl+v->cluster-1) >> v->cluster_shift; gain+=len-80; }
    }
    if (list && list[8]) clusters+=(u64(list+48)+l->count*list_entry_len(0)+v->cluster-1) >> v->cluster_shift;
    else if (room+gain<need) clusters+=1; /* a new or grown list that ends up non-resident */
    return clusters;
}
/* Adds the FILE_NAMEs of l to the file in v->filerec (in memory; an
 * extension record is stored). Without room in the base record: a resident
 * $DATA, then a resident descriptor, move to clusters (Windows makes a
 * stream non-resident when its record fills); with an attribute list,
 * non-resident $DATA moves to extension records (base_room); then the
 * names go to a fresh extension record under a new or rebuilt list, as
 * ntfs-3g's ntfs_attr_add places an attribute the base cannot hold. No name
 * of the file is removed to make room. */
static int names_attach(struct ntfs_ro *v, uint64_t ref, const struct link *l)
{
    uint32_t need=0;
    for (uint32_t i=0;i<l->count;i++) need+=align8(24+u16(l->entry[i]+10));
    uint8_t *rec=v->filerec; uint64_t number=0; uint16_t seq=0;
    for (uint32_t step=0;;step++) {
        const uint8_t *list; TRY(find_attr(v->filerec,0x20,"",0,false,&list));
        uint32_t want=need+(list && !list[8] ? l->count*list_entry_len(0) : 0);
        if (v->record_size-u32(v->filerec+24)>=want) break;
        if (step==0) TRY(attr_evict(v,ref,0x80));
        else if (step==1) TRY(attr_evict(v,ref,0x50));
        else if (step==2) { if (list) TRY(base_room(v,ref,want)); }
        else {
            record_format(v,v->extrec,0,1,1);
            if (v->record_size-u32(v->extrec+24)<need) return ENOSPC_;
            TRY(mft_alloc(v,&number,&seq));
            record_format(v,v->extrec,number,seq,1); put64(v->extrec+32,ref); put16(v->extrec+18,0);
            rec=v->extrec; break;
        }
    }
    for (uint32_t i=0;i<l->count;i++) TRY(attr_add_resident(v,rec,0x30,"",link_name(l,i),u16(l->entry[i]+10),1,0));
    v->newref_count=0;
    if (number) {
        TRY(record_store(v,number,v->extrec)); TRY(wflush(v)); /* durable before the list names it */
        TRY(vec_set(v,&v->newv,0,number|(uint64_t)seq<<48,0,0)); v->newref_count=1;
    }
    const uint8_t *list; TRY(find_attr(v->filerec,0x20,"",0,false,&list));
    if (list || number) TRY(list_build(v,v->filerec,ref,0));
    v->newref_count=0;
    put16(v->filerec+18,(uint16_t)(u16(v->filerec+18)+l->count));
    return 0;
}
static int names_index(struct ix *x, const struct link *l, uint32_t *added)
{
    *added=0;
    for (uint32_t i=0;i<l->count;i++) { TRY(ix_add(x,l->entry[i])); (*added)++; }
    return 0;
}
/* The commit of a new link (link first, ntfs-3g ntfs_link_i): the record
 * that holds the names is durable (e: how storing it went), then the index
 * entries go in. A failure takes everything back: the entries added leave
 * the index, the journal is rolled back (restore: the base whose old image
 * returns; 0 for a new record, which is freed). */
static int link_finish(struct ntfs_ro *v, uint64_t ref, uint64_t dir, const struct link *l, uint64_t restore, int e,
                       bool hold)
{
    v->undo.state=UNDO_FROZEN;
    struct ix x; uint32_t added=0;
    if (!e) e=ix_open(v,&x,dir);
    if (!e) e=names_index(&x,l,&added);
    if (!e) e=dir_touch_store(v,dir);
    if (!e) e=wflush(v);
    if (!e && hold) return 0; /* the caller's next step may still take it back (rename) */
    if (!e) { zero(&v->undo,sizeof(v->undo)); return v->cleanup.pending ? list_cleanup(v) : 0; }
    v->ixbits_dirty=false;
    int r=0;
    if (added) {
        r=ix_open(v,&x,dir);
        for (uint32_t i=added;!r && i>0;i--) { r=ix_remove_ref(&x,link_name(l,i-1),ref,0); if (r==-NTFS_RO_ENOENT) r=0; }
        if (!r) r=dir_touch_store(v,dir);
        if (!r) r=wflush(v);
    }
    if (r) {
        /* Entries naming the record may remain: the record stays as stored. */
        v->ixbits_dirty=false; zero(&v->undo,sizeof(v->undo)); v->keep_dirty=true;
        if (v->cleanup.pending) list_cleanup(v);
        return e;
    }
    undo_rollback(v,restore);
    return e;
}
/* A new link of the existing file in v->filerec (entries prepared); the
 * journal stays open (frozen) for the rename that follows. */
static int link_add(struct ntfs_ro *v, uint64_t ref, uint64_t dir, const struct link *l)
{
    undo_begin(v);
    int e=names_attach(v,ref,l); bool stored=false;
    if (!e) { si_touch(v,v->filerec,false); stored=true; e=base_store(v,ref&REF_MASK,v->filerec); }
    if (!e) e=wflush(v);
    return link_finish(v,ref,dir,l,stored ? ref : 0,e,true);
}
/* file_store under the journal: a list it rebuilds is taken back when the
 * record cannot be stored; once stored, a failed flush leaves it to chkdsk. */
static int file_store_undo(struct ntfs_ro *v, uint64_t ref, bool *stored)
{
    undo_begin(v); *stored=false;
    int e=file_store(v,ref);
    if (e) { undo_rollback(v,0); return e; }
    zero(&v->undo,sizeof(v->undo)); *stored=true;
    e=wflush(v);
    if (!e && v->cleanup.pending) e=list_cleanup(v);
    if (e) v->keep_dirty=true;
    return e;
}

/* ---- fx-ntfswrite round 2: writing compressed streams ----------------
 * A write changes whole compression units, each decided as Linux v6.12.118
 * fs/ntfs3/frecord.c ni_write_frame and libntfs-3g 2026.9.28 compress.c
 * ntfs_comp_set decide: a unit whose bytes are all zero becomes a hole; one
 * whose LZNT1 stream (with its two-byte terminator) saves at least one
 * cluster is stored compressed in the clusters it needs, the last one
 * zero-filled, followed by a hole; any other is stored as it is in all its
 * clusters. Power-cut safety as the rest of the engine (the FAT path's
 * guarantee): a unit stored as it is that stays so is rewritten in place,
 * only the bytes the write changes; every other unit goes to fresh clusters
 * (copy on write: the references rewrite a compressed unit in place, where a
 * cut would leave a stream that no longer decompresses, losing bytes outside
 * the write), durable with their $Bitmap bits before the record that maps
 * them; the clusters they replace are freed only once that record is
 * durable. A cut leaves the old or the new unit, and at most leaked
 * clusters. The valid data length keeps Windows' meaning: bytes from it to
 * the write are zeros (the units they touch are rewritten, those wholly
 * inside become holes). */
#define CW_BATCH 256u
/* Appends a run to m, merged with the last one when it continues it. */
static int cw_push(struct ntfs_ro *v, struct stream *m, uint64_t vcn, uint64_t lcn, uint64_t len)
{
    if (!len) return 0;
    struct run *last=m->count ? run_at(m,m->count-1) : 0;
    if (last && last->vcn+last->length==vcn &&
        ((last->lcn==SPARSE && lcn==SPARSE) || (last->lcn!=SPARSE && lcn!=SPARSE && last->lcn+last->length==lcn))) {
        last->length+=len; return 0;
    }
    return run_push(v,m,(struct run){vcn,lcn,len});
}
/* Notes clusters [lcn, lcn+len) in the list l (cnew or cfree). */
static int cw_note(struct ntfs_ro *v, struct stream *l, uint64_t lcn, uint64_t len)
{ TRY(cw_push(v,l,l->coverage,lcn,len)); l->coverage+=len; return 0; }
/* Frees the clusters a list noted (a failure leaves them for chkdsk). */
static int cw_release(struct ntfs_ro *v, struct stream *l)
{
    int first=0;
    for (uint32_t i=0;i<l->count;i++) { int e=free_run_bits(v,(*run_at(l,i)).lcn,(*run_at(l,i)).length); if (e && !first) first=e; }
    stream_clear(l);
    return first;
}
/* The unit at VCN uv (k clusters) of s becomes the runs of t (its first
 * clusters, VCNs from 0) followed by a hole; the real clusters it held are
 * noted in cfree. fx-ntfswrite round 3: only the runs meeting the unit and
 * their two neighbours (to merge with) are rebuilt, the rest move as a
 * block: a unit costs the same in a file of any number of runs (round 2
 * rebuilt the whole run list for every unit). */
static int cw_splice(struct ntfs_ro *v, struct stream *s, uint64_t uv, uint32_t k, const struct stream *t)
{
    uint64_t hi=uv+k;
    if (s->coverage<hi) TRY(stream_hole(v,s,hi-s->coverage));
    uint32_t i0=run_index(s,uv), i1=run_index(s,hi-1);
    if (i0==UINT32_MAX || i1==UINT32_MAX) return IO;
    uint32_t a0=i0 ? i0-1 : 0, a1=i1+1<s->count ? i1+1 : i1;
    struct stream *m=&v->cmerge; stream_clear(m);
    for (uint32_t i=a0;i<=a1;i++) {
        struct run r=*run_at(s,i); uint64_t re=r.vcn+r.length;
        if (r.vcn<uv) TRY(cw_push(v,m,r.vcn,r.lcn,(re<uv ? re : uv)-r.vcn));
        if (re>uv && r.vcn<hi && r.lcn!=SPARSE) {
            uint64_t a=r.vcn>uv ? r.vcn : uv, b=re<hi ? re : hi;
            TRY(cw_note(v,&v->cfree,r.lcn+(a-r.vcn),b-a));
        }
    }
    uint64_t used=0;
    for (uint32_t i=0;i<t->count;i++) {
        const struct run *r=run_at(t,i);
        TRY(cw_push(v,m,uv+r->vcn,r->lcn,r->length)); used+=r->length;
    }
    TRY(cw_push(v,m,uv+used,SPARSE,k-used));
    for (uint32_t i=a0;i<=a1;i++) {
        struct run r=*run_at(s,i); uint64_t re=r.vcn+r.length;
        if (re<=hi) continue;
        uint64_t a=r.vcn>hi ? r.vcn : hi;
        TRY(cw_push(v,m,a,r.lcn==SPARSE ? SPARSE : r.lcn+(a-r.vcn),re-a));
    }
    uint32_t old=a1-a0+1, nw=m->count, count=s->count-old+nw;
    TRY(run_room(v,s,count));
    if (nw>old) for (uint32_t i=s->count;i>a1+1;i--) *run_at(s,i-1+nw-old)=*run_at(s,i-1);
    else if (nw<old) for (uint32_t i=a1+1;i<s->count;i++) *run_at(s,i-(old-nw))=*run_at(s,i);
    for (uint32_t i=0;i<nw;i++) *run_at(s,a0+i)=*run_at(m,i);
    s->count=count;
    return 0;
}
/* Stores the unit at VCN uv as nc clusters of the pieces p (0: a hole) in
 * fresh clusters; they are noted in cnew. */
static int cw_store(struct ntfs_ro *v, struct stream *s, uint64_t uv, uint32_t k, uint32_t nc, uint8_t *const *p)
{
    struct stream *t=&v->cunit; stream_clear(t); t->present=1;
    if (nc) {
        TRY(alloc_clusters(v,t,nc,false));
        uint32_t bytes=nc << v->cluster_shift;
        int e=run_room(v,&v->cnew,v->cnew.count+t->count); /* noting below cannot fail */
        for (uint32_t off=0;!e && off<bytes;) {
            uint32_t take=CU_PIECE-off%CU_PIECE; if (take>bytes-off) take=bytes-off;
            e=stream_write(v,t,off,cu_at(p,off),take); off+=take;
        }
        if (e) { free_clusters(v,t,0); return e; }
        for (uint32_t i=0;i<t->count;i++) TRY(cw_note(v,&v->cnew,(*run_at(t,i)).lcn,(*run_at(t,i)).length));
    }
    return cw_splice(v,s,uv,k,t);
}
/* Compresses the first ulen bytes (whole chunks) of v->cu_unc into
 * v->cu_cmp: the stream's length with its terminator, or 0 when it would
 * exceed limit (libntfs-3g ntfs_comp_set: "fail if all the clusters (or
 * more) are needed"). */
static uint32_t cu_pack(struct ntfs_ro *v, uint32_t ulen, uint32_t limit)
{
    struct lznt c; c.hash=v->cu_hash;
    for (uint32_t i=0;i<2u*LZNT_CHUNK;i++) c.hash[i]=0xffffu;
    uint32_t pos=0;
    for (uint32_t off=0;off<ulen;off+=LZNT_CHUNK) {
        bool z; uint32_t n=lznt_compress_chunk(&c,cu_at(v->cu_unc,off),off,v->cu_stage,&z);
        if (pos+n+2>limit) return 0;
        cu_put(v->cu_cmp,pos,v->cu_stage,n); pos+=n;
    }
    cu_zero(v->cu_cmp,pos,2); /* the terminator */
    return pos+2;
}
/* The record of file ref with the new runs and sizes of s: the new units
 * and their $Bitmap bits are durable first; under the undo journal (an
 * attribute list rebuilt, extension records); then the replaced clusters
 * are freed. Before the record is stored a failure frees the new clusters;
 * after, it leaves leaks for chkdsk. */
static int cw_commit(struct ntfs_ro *v, uint64_t ref, struct stream *s)
{
    int e=wflush(v);
    if (!e) {
        undo_begin(v);
        e=nr_commit(v,v->filerec,ref,0x80,"",s,s->flags,s->cunit);
        if (!e) { si_touch(v,v->filerec,!v->convert); e=base_store(v,ref&REF_MASK,v->filerec); }
        if (e) undo_rollback(v,0); else zero(&v->undo,sizeof(v->undo));
    }
    if (e) { cw_release(v,&v->cnew); stream_clear(&v->cfree); return e; }
    stream_clear(&v->cnew);
    e=wflush(v);
    if (!e && v->cleanup.pending) e=list_cleanup(v);
    if (!e) e=cw_release(v,&v->cfree);
    if (e) { stream_clear(&v->cfree); v->keep_dirty=true; }
    return e;
}
/* Writes n bytes of buf at off into compressed stream s (in memory; the
 * caller commits). res/rl: the resident value an empty s replaces (the
 * old content of unit 0). Committed in batches only when the bytes to
 * zero below the write span more units than a batch holds. */
static int cw_apply(struct ntfs_ro *v, uint64_t ref, struct stream *s, uint64_t off, const uint8_t *buf, size_t n,
                    const uint8_t *res, uint32_t rl)
{
    if (!n) return 0;
    TRY(cu_buffers(v,true));
    uint32_t k=1u<<s->cunit, unit=v->cluster<<s->cunit;
    uint64_t end=off+n, size=s->size, newsize=end>size ? end : size;
    uint64_t g=off<s->initialized ? off : s->initialized; /* [g,off) becomes zeros */
    for (uint64_t u=g/unit;u<=(end-1)/unit;u++) {
        uint64_t us=u*unit, ue=us+unit, uv=u<<s->cunit;
        uint32_t kind, real; TRY(cu_layout(s,uv,k,&kind,&real));
        if (ue<=off && us>=g) {
            /* Wholly inside the bytes to zero: a hole. */
            if (kind==CU_SPARSE || (res && !u)) continue;
            TRY(cw_store(v,s,uv,k,0,0));
            if (v->cfree.count>CW_BATCH || v->cnew.count>CW_BATCH) {
                uint64_t valid=ue<size ? ue : size;
                if (valid>s->initialized) s->initialized=valid;
                TRY(cw_commit(v,ref,s));
            }
            continue;
        }
        uint64_t zl=g>us ? g : us, zh=off<ue ? off : ue, dl=off>us ? off : us, dh=end<ue ? end : ue;
        uint64_t vend=newsize<ue ? newsize : ue;
        if (res && !u) { cu_zero(v->cu_unc,0,unit); cu_put(v->cu_unc,0,res,rl); }
        else if (g<=us && end>=vend) cu_zero(v->cu_unc,0,unit); /* every valid byte is rewritten */
        else TRY(cu_load(v,s,u));
        if (zh>zl) cu_zero(v->cu_unc,(uint32_t)(zl-us),(uint32_t)(zh-zl));
        if (dh>dl) cu_put(v->cu_unc,(uint32_t)(dl-us),buf+(dl-off),(uint32_t)(dh-dl));
        uint32_t valid=(uint32_t)(vend-us);
        if (valid<unit) cu_zero(v->cu_unc,valid,unit-valid);
        if (cu_is_zero(v->cu_unc,valid)) {
            if (kind!=CU_SPARSE || s->coverage<uv+k) TRY(cw_store(v,s,uv,k,0,0));
            continue;
        }
        uint32_t clen=cu_pack(v,(valid+LZNT_CHUNK-1)&~(LZNT_CHUNK-1),unit-v->cluster);
        if (clen) {
            uint32_t nc=(clen+v->cluster-1) >> v->cluster_shift;
            cu_zero(v->cu_cmp,clen,(nc << v->cluster_shift)-clen);
            TRY(cw_store(v,s,uv,k,nc,v->cu_cmp));
        } else if (kind==CU_RAW && real==k) {
            /* As it is, and stays so: the changed bytes in place. */
            uint64_t lo=zl<dl ? zl : dl, hi=dh>zh ? dh : zh;
            for (uint64_t at=lo;at<hi;) {
                uint32_t rel=(uint32_t)(at-us), take=CU_PIECE-rel%CU_PIECE;
                if (take>hi-at) take=(uint32_t)(hi-at);
                TRY(stream_write(v,s,at,cu_at(v->cu_unc,rel),take)); at+=take;
            }
        } else TRY(cw_store(v,s,uv,k,k,v->cu_unc));
    }
    /* The allocation covers whole units up to the new size. */
    uint64_t cover=((newsize+unit-1)/unit) << s->cunit;
    if (s->coverage<cover) TRY(stream_hole(v,s,cover-s->coverage));
    s->size=newsize;
    if (end>s->initialized) s->initialized=end;
    return 0;
}
/* A write of n bytes at off to the compressed $DATA s of file ref (v->filerec
 * holds its base record), committed; grow: a size to extend to with holes
 * afterwards (a truncate converting a resident value). */
static int cw_pwrite(struct ntfs_ro *v, uint64_t ref, struct stream *s, uint64_t off, const uint8_t *buf, size_t n,
                     const uint8_t *res, uint32_t rl, uint64_t grow)
{
    stream_clear(&v->cnew); stream_clear(&v->cfree);
    int e=cw_apply(v,ref,s,off,buf,n,res,rl);
    if (!e && grow>s->size) {
        uint32_t unit=v->cluster<<s->cunit; uint64_t cover=((grow+unit-1)/unit) << s->cunit;
        if (s->coverage<cover) e=stream_hole(v,s,cover-s->coverage);
        s->size=grow;
    }
    if (e) { cw_release(v,&v->cnew); stream_clear(&v->cfree); return e; }
    return cw_commit(v,ref,s);
}

/* fx-ntfswrite: a resident $DATA in an extension record (libntfs-3g
 * inode.c ntfs_inode_free_space moves any attribute after the names out of
 * a full base; Windows does the same). It is edited in the record that holds
 * it, as libntfs-3g attrib.c ntfs_resident_attr_resize resizes it in
 * ctx->mrec, whichever record of the inode that is: value (vlen bytes) is
 * the new complete value; ENOSPC when it does not fit there. One record
 * store changes the value: the old or the new one survives a power cut. */
static int data_ext_set(struct ntfs_ro *v, uint64_t ref, const uint8_t *value, uint32_t vlen)
{
    uint64_t where; TRY(list_find(v,v->filerec,0x80,"",&where));
    if ((where&REF_MASK)==(ref&REF_MASK)) return IO;
    TRY(record_read(v,where,v->extrec,true));
    if (u64(v->extrec+32)!=ref) return IO;
    uint32_t off; TRY(rec_attr(v->extrec,0x80,"",&off));
    if (v->extrec[off+8]) return IO;
    TRY(attr_set_value(v,v->extrec,off,value,vlen)); /* ENOSPC: nothing stored */
    /* The base (its times) first, then the one store that changes the
     * value: a failure of either leaves the old value, and no error is
     * reported once the new one is stored. */
    si_touch(v,v->filerec,true);
    TRY(record_store(v,ref&REF_MASK,v->filerec));
    return record_store(v,where&REF_MASK,v->extrec);
}
/* Otherwise it becomes non-resident like a base one (ntfs-3g
 * ntfs_attr_make_non_resident): the old value (old, ol bytes) and the new
 * bytes in fresh clusters, durable first; then its extents go to fresh
 * extension records listed by the base (nr_spill), and the resident copy
 * leaves its record once the base is stored (list cleanup). The base store
 * is the commit point: before it the undo journal frees the new extension
 * records and the clusters, and the old resident value stays in place. */
static int data_ext_out(struct ntfs_ro *v, uint64_t ref, const uint8_t *old, uint32_t ol, uint64_t size,
                        uint64_t off, const void *buf, size_t n, uint16_t flags)
{
    stream_clear(&v->work); v->work.present=1;
    uint64_t end=off+n>size ? off+n : size;
    int e=0;
    if ((flags&1) && v->cluster<=4096) {
        /* fx-ntfswrite round 2: a compressed file's value becomes
         * compressed units (the old value, then the write; a truncate
         * extends with holes). Every cluster of v->work is new. */
        v->work.flags=flags; v->work.cunit=4;
        stream_clear(&v->cnew); stream_clear(&v->cfree);
        if (n) { v->work.size=v->work.initialized=ol; e=cw_apply(v,ref,&v->work,off,buf,n,old,ol); }
        else e=cw_apply(v,ref,&v->work,0,old,ol,0,0);
        if (!e && end>v->work.size) {
            uint32_t unit=v->cluster<<4; uint64_t cover=((end+unit-1)/unit) << 4;
            if (v->work.coverage<cover) e=stream_hole(v,&v->work,cover-v->work.coverage);
            v->work.size=end;
        }
        if (!e) e=wflush(v);
        if (e) { cw_release(v,&v->cnew); stream_clear(&v->cfree); return e; }
        stream_clear(&v->cnew); stream_clear(&v->cfree);
    } else {
        flags=0;
        e=alloc_clusters(v,&v->work,(end+v->cluster-1) >> v->cluster_shift,false);
        if (e) return e;
        uint64_t keep=ol<end ? ol : end;
        e=keep ? stream_write(v,&v->work,0,old,(size_t)keep) : 0;
        uint64_t valid=keep;
        if (!e && n) {
            if (off>valid) e=stream_zero(v,&v->work,valid,off-valid);
            if (!e) e=stream_write(v,&v->work,off,buf,n);
            if (!e && off+n>valid) valid=off+n;
        }
        if (!e) { v->work.size=end; v->work.initialized=valid; e=wflush(v); }
    }
    if (e) { free_clusters(v,&v->work,0); return e; }
    undo_begin(v);
    e=nr_spill(v,v->filerec,ref,0x80,"",&v->work,flags,v->work.cunit);
    if (!e) { si_touch(v,v->filerec,true); e=record_store(v,ref&REF_MASK,v->filerec); }
    if (e) { undo_rollback(v,0); free_clusters(v,&v->work,0); return e; }
    zero(&v->undo,sizeof(v->undo));
    e=wflush(v);
    if (!e && v->cleanup.pending) e=list_cleanup(v);
    if (e) v->keep_dirty=true; /* committed: a stale resident copy is chkdsk's */
    return e;
}

int ntfs_rw_create(struct ntfs_ro *v, const struct ntfs_ro_node *dir, const char *name,
                   uint32_t attributes, bool is_dir, struct ntfs_ro_node *out)
{
    RW_CHECK(v); if (!dir || !name) return -NTFS_RO_EINVAL;
    uint16_t units[255]; uint32_t count; TRY(component(name,units,&count));
    TRY(pending_sync(v));
    struct ntfs_ro_node d; TRY(node_info(v,dir->reference,&d));
    if (!d.directory) return -NTFS_RO_ENOTDIR;
    struct ix x; TRY(ix_open(v,&x,dir->reference));
    bool found; TRY(ix_find(&x,units,count,&found)); if (found) return EEXIST_;
    uint32_t plen,clen,secid=0;
    TRY(sd_parent(v,dir->reference,v->dirrec,&plen)); TRY(sd_inherit(v,plen,is_dir,&clen));
    int e=sdh_lookup(v,v->sd2,clen,&secid);
    if (e && e!=-NTFS_RO_ENOENT) return e;
    if (e) secid=0;
    TRY(ensure_dirty(v));
    if (!secid) {
        /* fx-ntfswrite round 2: a descriptor not yet in $Secure enters it
         * (libntfs-3g, Windows); only a $Secure this engine cannot extend
         * (an unsupported layout, no room) leaves the file its own
         * $SECURITY_DESCRIPTOR, as before. The parent's index state is
         * opened again afterwards, and the descriptor recomputed for that
         * fallback ($Secure's editing used the buffers). */
        e=sec_enter(v,clen,&secid);
        if (e && e!=UNSUP && e!=ENOSPC_) return e;
        if (e) secid=0;
        TRY(ix_open(v,&x,dir->reference));
        if (!secid) { TRY(sd_parent(v,dir->reference,v->dirrec,&plen)); TRY(sd_inherit(v,plen,is_dir,&clen)); }
    }
    uint32_t flags=attributes&NTFS_RW_ATTR_MASK;
    /* fx-ntfswrite round 2: in a compressed folder new files and folders
     * are compressed, Windows' default and libntfs-3g's (dir.c
     * __ntfs_create; not for clusters over 4 KiB,
     * MAX_COMPRESSION_CLUSTER_SIZE): FILE_ATTRIBUTE_COMPRESSED in
     * $STANDARD_INFORMATION and the names, ATTR_IS_COMPRESSED on the empty
     * $DATA or the folder's $INDEX_ROOT (attrib.c ntfs_attr_add). */
    bool packed=(d.attributes&0x800u) && v->cluster<=4096;
    if (packed) flags|=0x800u;
    /* Review fixes 2: the names and their index room first (the record
     * number is filled in below), then the record under the journal. */
    struct link l; TRY(names_build(v,&x,dir->reference,0,units,count,flags|(is_dir ? 0x10000000u : 0),0,0,0,&l));
    uint32_t sdh=sd_hash(v->sd2,clen);
    TRY(names_prepare(&x,&l,0));
    if (sd_hash(v->sd2,clen)!=sdh) {
        /* A split rebuilt the directory's attribute list in v->sd2: the
         * descriptor again (it reuses v->sd), then the names. */
        TRY(ix_open(v,&x,dir->reference));
        TRY(sd_parent(v,dir->reference,v->dirrec,&plen)); TRY(sd_inherit(v,plen,is_dir,&clen));
        TRY(names_build(v,&x,dir->reference,0,units,count,flags|(is_dir ? 0x10000000u : 0),0,0,0,&l));
    }
    undo_begin(v);
    uint64_t number; uint16_t seq; uint32_t doff=0; e=mft_alloc(v,&number,&seq);
    uint64_t ref=e ? 0 : number|(uint64_t)seq<<48;
    for (uint32_t i=0;i<l.count;i++) put64(l.entry[i],ref);
    if (!e) {
        record_format(v,v->filerec,number,seq,(uint16_t)(1|(is_dir ? 2 : 0)));
        put16(v->filerec+18,0); /* set from the names added (names_attach) */
        uint8_t si[72]; zero(si,sizeof(si));
        put64(si,v->now); put64(si+8,v->now); put64(si+16,v->now); put64(si+24,v->now); put32(si+32,flags);
        if (secid) put32(si+52,secid);
        e=attr_add_resident(v,v->filerec,0x10,"",si,secid ? 72 : 48,0,0);
    }
    /* Review fix 2: the record's link count is the number of $FILE_NAME
     * attributes, the 8.3 alias included, as Windows and ntfs-3g count it
     * (Linux fs/ntfs3 keeps that count apart from i_nlink). */
    if (!e) e=names_attach(v,ref,&l);
    if (!e) {
        if (is_dir) {
            uint8_t ir[48]; zero(ir,sizeof(ir));
            put32(ir,0x30); put32(ir+4,1); put32(ir+8,v->index_size); ir[12]=(uint8_t)(v->index_size/x.unit);
            put32(ir+16,16); put32(ir+20,32); put32(ir+24,32); put16(ir+32+8,16); put16(ir+32+12,2);
            e=attr_add_resident(v,v->filerec,0x90,"$I30",ir,48,0,&doff);
        } else e=attr_add_resident(v,v->filerec,0x80,"",0,0,0,&doff);
        if (!e && packed) put16(v->filerec+doff+12,1);
    }
    /* The descriptor last: when the names and the index root leave no room
     * for it in the record, it goes to clusters (always valid on NTFS 3.x). */
    if (!e && !secid) {
        e=attr_add_resident(v,v->filerec,0x50,"",v->sd2,clen,0,0);
        if (e==ENOSPC_) {
            stream_clear(&v->work);
            e=alloc_clusters(v,&v->work,(clen+v->cluster-1) >> v->cluster_shift,false);
            if (!e) e=stream_write(v,&v->work,0,v->sd2,clen);
            if (!e) { v->work.size=v->work.initialized=clen; e=wflush(v); }
            if (!e) e=attr_add_nonresident(v,v->filerec,0x50,"",&v->work,0);
        }
    }
    if (!e) e=record_store(v,number,v->filerec);
    if (!e) e=wflush(v);
    /* The index entries, or (failure) the record and its clusters freed. */
    TRY(link_finish(v,ref,dir->reference,&l,0,e,false));
    if (out) *out=(struct ntfs_ro_node){.reference=ref,.size=0,.directory=is_dir,.attributes=flags,
        .create_time=v->now,.access_time=v->now,.write_time=v->now};
    return 0;
}

int ntfs_rw_pwrite(struct ntfs_ro *v, const struct ntfs_ro_node *n, uint64_t off,
                   const void *buf, size_t len, size_t *written)
{
    if (written) *written=0;
    RW_CHECK(v); if (!n || !written || (!buf && len) || len>1048576) return -NTFS_RO_EINVAL;
    TRY(file_open_rw(v,n->reference));
    if (u16(v->filerec+22)&2) return -NTFS_RO_EISDIR;
    TRY(data_writable(v));
    struct ntfs_ro_node actual; TRY(node_info(v,n->reference,&actual));
    if (!len) return 0;
    if (off>(uint64_t)INT64_MAX-len) return -NTFS_RW_EFBIG;
    uint32_t doff; int missing=rec_attr(v->filerec,0x80,"",&doff);
    if (missing && missing!=-NTFS_RO_ENOENT) return missing;
    TRY(ensure_dirty(v));
    uint64_t end=off+len, vdl_note=0; bool prealloc=false; int e;
    if (!missing && !v->filerec[doff+8]) {
        uint8_t *a=v->filerec+doff; uint32_t vl=u32(a+16);
        if (end<=v->record_size) {
            copy(v->tmp,a+u16(a+20),vl); if (off>vl) zero(v->tmp+vl,(size_t)(off-vl));
            copy(v->tmp+off,buf,len);
            e=attr_set_value(v,v->filerec,doff,v->tmp,end>vl ? (uint32_t)end : vl);
            if (!e) goto done;
            if (e!=ENOSPC_) return e;
        }
        /* Resident value becomes a non-resident stream: data first, then the record. */
        copy(v->sd2,a+u16(a+20),vl);
        if ((u16(a+12)&1) && v->cluster<=4096) {
            /* fx-ntfswrite round 2: a compressed file's value becomes
             * compressed units (Linux ni_write_frame: attr_make_nonresident). */
            stream_clear(&v->work); v->work.present=1; v->work.flags=u16(a+12); v->work.cunit=4;
            v->work.size=v->work.initialized=vl;
            TRY(rec_remove_attr(v,v->filerec,doff));
            TRY(cw_pwrite(v,n->reference,&v->work,off,buf,len,v->sd2,vl,0));
            TRY(pending_note(v,n->reference,0,false));
            *written=len; return 0;
        }
        stream_clear(&v->work); v->work.present=1;
        TRY(alloc_clusters(v,&v->work,(end+v->cluster-1) >> v->cluster_shift,false));
        e=vl ? stream_write(v,&v->work,0,v->sd2,vl) : 0;
        if (!e && off>vl) e=stream_zero(v,&v->work,vl,off-vl);
        if (!e) e=stream_write(v,&v->work,off,buf,len);
        uint64_t tail=end>vl ? end : vl;
        if (!e) { v->work.size=v->work.initialized=tail; e=wflush(v); }
        if (!e) e=rec_remove_attr(v,v->filerec,doff);
        if (!e) e=nr_commit(v,v->filerec,n->reference,0x80,"",&v->work,0,0);
        if (e) { free_clusters(v,&v->work,0); return e; }
    } else {
        TRY(build_stream(v,n->reference,0x80,"",&v->work));
        if (v->work.resident) {
            /* fx-ntfswrite: resident $DATA in an extension record. */
            uint32_t vl=(uint32_t)v->work.size; uint16_t rflags=v->work.flags;
            copy(v->sd2,v->work.value,vl); e=ENOSPC_;
            if (end<=v->record_size) {
                copy(v->tmp,v->sd2,vl); if (off>vl) zero(v->tmp+vl,(size_t)(off-vl));
                copy(v->tmp+off,buf,len);
                e=data_ext_set(v,n->reference,v->tmp,end>vl ? (uint32_t)end : vl);
                if (e && e!=ENOSPC_) return e;
            }
            if (e) TRY(data_ext_out(v,n->reference,v->sd2,vl,vl,off,buf,len,rflags));
            TRY(pending_note(v,n->reference,0,false));
            *written=len; return 0;
        }
        if (v->work.flags&1) {
            /* fx-ntfswrite round 2: a compressed stream, unit by unit. */
            TRY(cw_pwrite(v,n->reference,&v->work,off,buf,len,0,0,0));
            TRY(pending_note(v,n->reference,0,false));
            *written=len; return 0;
        }
        uint16_t flags=v->work.flags; uint8_t cunit=v->work.cunit; bool sparse=(flags&0x8000)!=0;
        uint64_t durable=v->work.initialized;  /* as stored: published only behind a barrier */
        vdl_patch(v,n->reference,&v->work);    /* the valid data length this mount has written */
        uint64_t old_cov=v->work.coverage, need=(end+v->cluster-1) >> v->cluster_shift, first=off >> v->cluster_shift;
        uint32_t runs_before=v->work.count; bool filled=false;
        e=0;
        if (need>old_cov) {
            /* Sparse files keep the gap a hole, as Windows does. */
            if (sparse && first>old_cov) e=stream_hole(v,&v->work,first-old_cov);
            if (!e && need>v->work.coverage) {
                /* Round 3: extend in steps of 1/8 of the file (64 KiB to 1 MiB) so
                 * that small appends reach a barrier once per step, not once per
                 * cluster; the excess is trimmed at the next ordering point. */
                uint64_t want=need;
                if (!sparse && !v->exact) {
                    uint64_t extra=end/8; if (extra<65536) extra=65536; if (extra>1048576) extra=1048576;
                    uint64_t step=(end+extra+v->cluster-1) >> v->cluster_shift; if (step>want) want=step;
                }
                e=alloc_clusters(v,&v->work,want-v->work.coverage,false);
                if (e==ENOSPC_ && want>need) e=alloc_clusters(v,&v->work,need-v->work.coverage,false);
                if (!e && v->work.coverage>need) prealloc=true;
            }
        }
        if (!e && sparse) e=stream_fill(v,&v->work,first,need,off,end,&filled);
        /* Review fix 3: a complete hole replaced by one allocated run keeps the
         * run count; the fill itself marks the change. */
        bool runs_changed=filled || v->work.count!=runs_before || v->work.coverage!=old_cov;
        if (!e && off>v->work.initialized) e=stream_zero(v,&v->work,v->work.initialized,off-v->work.initialized);
        if (!e) e=stream_write(v,&v->work,off,buf,len);
        uint64_t real=v->work.initialized>end ? v->work.initialized : end;
        if (!e && (runs_changed || end>v->work.size || real>durable)) {
            if (end>v->work.size) v->work.size=end;
            if (runs_changed) {
                /* New clusters: $Bitmap and the data written so far are durable
                 * before the record that references them; the real valid data
                 * length is published with it. */
                v->work.initialized=real; vdl_note=0;
                e=wflush(v);
            } else { v->work.initialized=durable; vdl_note=real; }
            if (!e) e=nr_commit(v,v->filerec,n->reference,0x80,"",&v->work,flags,cunit);
        }
        if (e) { free_clusters(v,&v->work,old_cov); return e; }
        if (!vdl_note) vdl_clear(v,n->reference);
    }
done:
    si_touch(v,v->filerec,true);
    TRY(base_store(v,n->reference&REF_MASK,v->filerec));
    TRY(pending_note(v,n->reference,vdl_note,prealloc));
    *written=len; return 0;
}

int ntfs_rw_truncate(struct ntfs_ro *v, const struct ntfs_ro_node *n, uint64_t size)
{
    RW_CHECK(v); if (!n || size>(uint64_t)INT64_MAX) return -NTFS_RO_EINVAL;
    TRY(file_open_rw(v,n->reference));
    if (u16(v->filerec+22)&2) return -NTFS_RO_EISDIR;
    TRY(data_writable(v));
    struct ntfs_ro_node actual; TRY(node_info(v,n->reference,&actual));
    uint32_t doff; int missing=rec_attr(v->filerec,0x80,"",&doff);
    if (missing && missing!=-NTFS_RO_ENOENT) return missing;
    TRY(ensure_dirty(v));
    int e;
    if (!missing && !v->filerec[doff+8]) {
        uint8_t *a=v->filerec+doff; uint32_t vl=u32(a+16);
        if (size<=v->record_size) {
            copy(v->tmp,a+u16(a+20),vl); if (size>vl) zero(v->tmp+vl,(size_t)(size-vl));
            e=attr_set_value(v,v->filerec,doff,v->tmp,(uint32_t)size);
            if (!e) goto done;
            if (e!=ENOSPC_) return e;
        }
        copy(v->sd2,a+u16(a+20),vl);
        if ((u16(a+12)&1) && v->cluster<=4096) {
            /* fx-ntfswrite round 2: compressed units, then holes to the size. */
            stream_clear(&v->work); v->work.present=1; v->work.flags=u16(a+12); v->work.cunit=4;
            TRY(rec_remove_attr(v,v->filerec,doff));
            TRY(cw_pwrite(v,n->reference,&v->work,0,v->sd2,vl,0,0,size));
            return pending_add(v,n->reference);
        }
        stream_clear(&v->work); v->work.present=1;
        TRY(alloc_clusters(v,&v->work,(size+v->cluster-1) >> v->cluster_shift,false));
        e=vl ? stream_write(v,&v->work,0,v->sd2,vl) : 0;
        if (!e) { v->work.size=size; v->work.initialized=vl; e=wflush(v); }
        if (!e) e=rec_remove_attr(v,v->filerec,doff);
        if (!e) e=nr_commit(v,v->filerec,n->reference,0x80,"",&v->work,0,0);
        if (e) { free_clusters(v,&v->work,0); return e; }
    } else {
        TRY(build_stream(v,n->reference,0x80,"",&v->work));
        if (v->work.resident) {
            /* fx-ntfswrite: resident $DATA in an extension record. */
            uint32_t vl=(uint32_t)v->work.size; uint16_t rflags=v->work.flags;
            copy(v->sd2,v->work.value,vl); e=ENOSPC_;
            if (size<=v->record_size) {
                copy(v->tmp,v->sd2,vl); if (size>vl) zero(v->tmp+vl,(size_t)(size-vl));
                e=data_ext_set(v,n->reference,v->tmp,(uint32_t)size);
                if (e && e!=ENOSPC_) return e;
            }
            if (e) TRY(data_ext_out(v,n->reference,v->sd2,vl,size,0,0,0,rflags));
            return pending_add(v,n->reference);
        }
        if (vdl_lookup(v,n->reference)>v->work.initialized) {
            /* Round 3: appends not yet published are made durable first. */
            TRY(wflush(v)); vdl_patch(v,n->reference,&v->work); vdl_clear(v,n->reference);
        }
        uint16_t flags=v->work.flags; uint8_t cunit=v->work.cunit;
        uint64_t old_cov=v->work.coverage, need=(size+v->cluster-1) >> v->cluster_shift;
        /* fx-ntfswrite round 2: a compressed stream keeps whole compression
         * units (libntfs-3g attrib.c ntfs_non_resident_attr_shrink: the
         * first free VCN is rounded up to a unit) and grows by holes; the
         * unit the new end cuts stays as it is, its bytes past the valid
         * data length read as zeros. */
        if (flags&1) { uint64_t k=(uint64_t)1 << cunit; need=(need+k-1)&~(k-1); }
        if (need>old_cov) {
            /* Growing a sparse or compressed file adds a hole (SetEndOfFile on Windows). */
            if (flags&0x8001) TRY(stream_hole(v,&v->work,need-old_cov));
            else TRY(alloc_clusters(v,&v->work,need-old_cov,false));
            v->work.size=size;
            e=wflush(v);
            if (!e) e=nr_commit(v,v->filerec,n->reference,0x80,"",&v->work,flags,cunit);
            if (e) { free_clusters(v,&v->work,old_cov); return e; }
        } else {
            /* Record first (runs cut, sizes), then the bitmap: a crash leaks
             * clusters, never references freed ones. */
            TRY(stream_assign(v,&v->work2,&v->work));
            stream_cut(&v->work,need,v->cluster_shift);
            v->work.size=size; if (v->work.initialized>size) v->work.initialized=size;
            TRY(nr_commit(v,v->filerec,n->reference,0x80,"",&v->work,flags,cunit));
            si_touch(v,v->filerec,true);
            TRY(base_store(v,n->reference&REF_MASK,v->filerec));
            TRY(wflush(v));
            TRY(free_clusters(v,&v->work2,need));
            TRY(pending_add(v,n->reference));
            return 0;
        }
    }
done:
    si_touch(v,v->filerec,true);
    TRY(base_store(v,n->reference&REF_MASK,v->filerec));
    return pending_add(v,n->reference);
}

/* fx-ntfswrite: frees the clusters of one non-resident attribute extent,
 * whatever its type, name or flags. Compressed and encrypted streams keep
 * ordinary mapping pairs (libntfs-3g runlist.c
 * ntfs_mapping_pairs_decompress; Linux v6.12.118 fs/ntfs3/run.c
 * run_unpack), so they are freed like any other, and the pairs are decoded
 * as they are read: a stream of any number of fragments is freed (no run
 * table). Callers free clusters only once no record in use references them.
 * Keeps going after an error; returns the first. */
static int extent_free(struct ntfs_ro *v, const uint8_t *a)
{
    if (!a[8]) return 0;
    uint64_t vcn=u64(a+16), last=u64(a+24), prev=0;
    if (last==UINT64_MAX && !vcn) return 0; /* an empty stream */
    uint32_t pos=u16(a+32), end=u32(a+4); int first=0;
    if (pos<64 || pos>=end || last<vcn) return IO;
    while (pos<end) {
        uint8_t h=a[pos++]; if (!h) return first;
        uint32_t ln=h&15, dn=h>>4;
        if (!ln || ln>8 || dn>8 || !range(pos,ln+dn,end) || (a[pos+ln-1]&0x80)) return first ? first : IO;
        uint64_t len=packed(a+pos,ln); pos+=ln;
        if (!len || !range(vcn,len,last+1)) return first ? first : IO;
        if (dn) {
            uint64_t delta=packed(a+pos,dn), lcn;
            if (a[pos+dn-1]&0x80) {
                if (dn<8) delta|=UINT64_MAX<<(dn*8);
                uint64_t magnitude=~delta+1; if (magnitude>prev) return first ? first : IO;
                lcn=prev-magnitude;
            } else { if (delta>UINT64_MAX-prev) return first ? first : IO; lcn=prev+delta; }
            if (!range(lcn,len,v->clusters)) return first ? first : IO;
            int e=free_run_bits(v,lcn,len); if (e && !first) first=e;
            prev=lcn;
        }
        pos+=dn; vcn+=len;
    }
    return first ? first : IO; /* no terminator */
}
/* A record image whatever its in-use flag and sequence (a record this
 * operation has just released keeps its attributes until it is reused). */
static int record_raw(struct ntfs_ro *v, uint64_t number, uint8_t *p)
{
    if (number>UINT64_MAX/v->record_size) return IO;
    TRY(stream_read(v,&v->mft,number*v->record_size,p,v->record_size));
    TRY(fixup(p,v->record_size,"FILE"));
    uint32_t used=u32(p+24), attrs=u16(p+20);
    if (used>v->record_size || u32(p+28)!=v->record_size || attrs<42 || attrs&7 || !range(attrs,4,used)) return IO;
    if (u16(p+4)>=48 && u32(p+44)!=(uint32_t)number) return IO;
    return 0;
}
/* Frees the clusters of every non-resident attribute extent in record
 * image rec (first: the first error, kept going after). */
static int extents_free_all(struct ntfs_ro *v, const uint8_t *rec, int *first)
{
    uint32_t used=u32(rec+24), pos=u16(rec+20);
    for (uint32_t i=0;i<ATTR_MAX;i++) {
        const uint8_t *a; int e=attribute(rec,used,pos,&a);
        if (e) { if (!*first) *first=e; return 0; }
        if (!a) return 0;
        e=extent_free(v,a); if (e && !*first) *first=e;
        pos+=u32(a+4);
    }
    return 0;
}
/* The last name of a file with an attribute list is gone. The base record
 * leaves use, then every extension record its list names, then (after a
 * barrier) the clusters of the non-resident list and of every listed
 * extent, decoded from the released images: a crash leaks clusters or
 * records, never frees clusters a record in use references (chkdsk
 * reclaims the leaks). No limit on extents or fragments; any attribute
 * name or flags (fx-ntfswrite; the round-2 version gathered whole streams
 * by ASCII name into a 1024-run table and refused the rest). */
static int remove_listed(struct ntfs_ro *v, uint64_t ref, bool *gone)
{
    /* fx-ntfswrite round 3: the list's records are collected (and the list
     * validated) first, into v->recv, distinct and sorted: no list is too
     * long and nothing below reads the list again. Once the base has left
     * use (the commit point) the extension records follow even if its
     * bitmap bit could not be cleared (a leak chkdsk reclaims). */
    uint32_t count; TRY(list_records(v,v->filerec,ref,0,&count));
    int first=mft_release(v,ref&REF_MASK,v->filerec,gone);
    if (first && !*gone) return first;
    for (uint32_t i=0;i<count;i++) {
        uint64_t r=list_record(v,i);
        int e=record_raw(v,r&REF_MASK,v->oldrec);
        if (!e && u64(v->oldrec+32)!=ref) e=IO;
        if (!e && (u16(v->oldrec+22)&1)) e=u16(v->oldrec+16)==(uint16_t)(r>>48) ? mft_free(v,r&REF_MASK,v->oldrec) : IO;
        if (e && !first) first=e;
    }
    { int e=wflush(v); if (e) return e; }
    /* The base image as released: names_unlink already stripped the
     * removed $FILE_NAMEs from it in memory, so its list may name
     * attributes it no longer holds; every attribute it still holds is
     * freed, the non-resident list included. */
    TRY(extents_free_all(v,v->filerec,&first));
    /* Each extension record once, as this operation released it: its
     * sequence number one past the list's. */
    for (uint32_t i=0;i<count;i++) {
        uint64_t r=list_record(v,i);
        int e=record_raw(v,r&REF_MASK,v->oldrec);
        if (!e && (u64(v->oldrec+32)!=ref || (u16(v->oldrec+22)&1) || u16(v->oldrec+16)!=seq_after((uint16_t)(r>>48)))) e=IO;
        if (e) { if (!first) first=e; continue; }
        TRY(extents_free_all(v,v->oldrec,&first));
    }
    return first;
}
int ntfs_rw_remove(struct ntfs_ro *v, const struct ntfs_ro_node *dir, const char *name)
{
    RW_CHECK(v); if (!dir || !name) return -NTFS_RO_EINVAL;
    uint16_t units[255]; uint32_t count; TRY(component(name,units,&count));
    TRY(pending_sync(v));
    uint64_t ref; TRY(lookup_ref(v,dir->reference,name,&ref));
    TRY(file_open_rw(v,ref));
    bool is_dir=(u16(v->filerec+22)&2)!=0;
    if (is_dir) { bool empty; TRY(ix_empty(v,ref,&empty)); if (!empty) return ENOTEMPTY_; }
    /* fx-ntfsbeta: the $O and $R keys, while the file is whole. */
    struct xkeys xk; TRY(xkeys_read(v,ref,&xk));
    TRY(file_open_rw(v,ref));
    TRY(ensure_dirty(v));
    struct ix x; TRY(ix_open(v,&x,dir->reference));
    /* Review fixes 2: until the record leaves use (or, with links left, is
     * stored), a failure puts the removed index entries back. */
    uint32_t removed; int e=names_unlink(v,&x,dir->reference,units,count,0,0,&removed);
    if (!e && !removed) return -NTFS_RO_ENOENT;
    if (!e) e=dir_touch_store(v,dir->reference);
    if (!e) e=wflush(v);
    uint16_t links=u16(v->filerec+18);
    if (!e && links>removed) {
        put16(v->filerec+18,(uint16_t)(links-removed)); si_touch(v,v->filerec,false);
        bool stored; e=file_store_undo(v,ref,&stored);
        return e && !stored ? names_undo(v,ref,dir->reference,e) : e;
    }
    if (e) return names_undo(v,ref,dir->reference,e);
    const uint8_t *list; bool gone=false;
    e=find_attr(v->filerec,0x20,"",0,false,&list);
    if (!e && list) e=remove_listed(v,ref,&gone);
    else if (!e) {
        /* The record leaves use durably before its clusters are freed
         * (fx-ntfswrite: a barrier between, as remove_listed has), and every
         * non-resident attribute is freed whatever its flags or name. */
        e=mft_release(v,ref&REF_MASK,v->filerec,&gone);
        if (!e) e=wflush(v);
        uint32_t used=u32(v->filerec+24), pos=u16(v->filerec+20); bool released=!e;
        for (uint32_t i=0;released && i<ATTR_MAX;i++) {
            const uint8_t *a; if (attribute(v->filerec,used,pos,&a) || !a) break;
            int r=extent_free(v,a); if (r && !e) e=r;
            pos+=u32(a+4);
        }
    }
    if (e && !gone) return names_undo(v,ref,dir->reference,e);
    if (gone && (xk.oid_set || xk.tag_set)) {
        /* fx-ntfsbeta: the file is gone; its $Extend index entries follow
         * (after a failure, the bits of the failed index edit are dropped
         * as sec_unenter does). */
        if (e) v->ixbits_dirty=false;
        int r=xkeys_unindex(v,ref,&xk); if (r && !e) e=r;
    }
    if (e) v->keep_dirty=true; /* the file is gone; what it held is chkdsk's to reclaim */
    return e;
}

static int dir_contains(struct ntfs_ro *v, uint64_t ancestor, uint64_t dir)
{
    uint64_t cur=dir;
    for (uint32_t i=0;i<64;i++) {
        if ((cur&REF_MASK)==(ancestor&REF_MASK)) return 1;
        if ((cur&REF_MASK)==5) return 0;
        TRY(record_read(v,cur,v->auxrec,true));
        uint32_t used=u32(v->auxrec+24), pos=u16(v->auxrec+20); uint64_t parent=0;
        for (uint32_t k=0;k<ATTR_MAX;k++) {
            const uint8_t *a; TRY(attribute(v->auxrec,used,pos,&a)); if (!a) break;
            if (u32(a)==0x30 && !a[8]) { parent=u64(a+u16(a+20)); break; }
            pos+=u32(a+4);
        }
        if (!parent) {
            /* The name may live in an extension record. */
            uint32_t count; TRY(list_records(v,v->auxrec,cur,0x30,&count));
            for (uint32_t k=0;k<count && !parent;k++) {
                TRY(record_read(v,list_record(v,k),v->oldrec,true));
                const uint8_t *a; TRY(find_attr(v->oldrec,0x30,"",0,false,&a));
                if (a && !a[8]) parent=u64(a+u16(a+20));
            }
        }
        if (!parent || (parent&REF_MASK)==(cur&REF_MASK)) return IO;
        cur=parent;
    }
    return UNSUP;
}
/* Review fixes 2: a case change (or a rename to the link's own 8.3 alias):
 * the new name collates with a name of the same link, so both cannot be in
 * the index at once. The colliding FILE_NAME is rewritten in place, in its
 * record and then in its index entry (same length, same collation, so the
 * entry keeps its place): a cut leaves either case, both found by lookups.
 * Renamed to its alias, the alias becomes the WIN32_AND_DOS name and the
 * long name goes afterwards, as an unlink would remove it. A failure puts
 * every step back. found is the FILE_NAME colliding with to (v->sd), from
 * the one named by from (v->sd+1024). */
static int ix_rekey(struct ix *x, const uint8_t *old, const uint8_t *fn, uint64_t ref)
{
    struct ntfs_ro *v=x->v; uint16_t nm[255]; uint32_t n=fn_units(old,nm); bool found;
    TRY(ix_find(x,nm,n,&found)); if (!found) return IO;
    uint64_t vcn=v->path[v->depth].vcn; uint8_t *h; uint32_t s,e; TRY(ix_load(x,vcn,&h,&s,&e));
    uint8_t *ent=h+v->path[v->depth].pos;
    if ((u64(ent)&REF_MASK)!=(ref&REF_MASK) || u16(ent+10)!=66u+old[64]*2u || fn[64]!=old[64]) return IO;
    copy(ent+16+64,fn+64,2u+fn[64]*2u);
    return ix_commit(x,vcn);
}
static int rename_case(struct ntfs_ro *v, uint64_t ref, uint64_t dir, const uint16_t *fu, uint32_t fc,
                       const uint16_t *tu, uint32_t tc)
{
    uint8_t *found=v->sd, *from=v->sd+1024, *to=v->sd+2048; bool hit;
    TRY(name_find(v,dir,tu,tc,0,0,found,0,&hit)); if (!hit) return IO;
    TRY(name_find(v,dir,fu,fc,0,0,from,0,&hit)); if (!hit) return IO;
    struct link drop={0,{v->sd+3072,0}};
    bool pair=(found[65]==1 && from[65]==2) || (found[65]==2 && from[65]==1);
    if (!fn_same(found,from) && !pair) return EEXIST_; /* another link of the same file */
    if (found[65]==2) {
        /* The alias is the new name: its WIN32 partner leaves after. */
        uint8_t *partner=v->sd+4096; TRY(name_find(v,dir,0,0,1,1,partner,0,&hit));
        if (hit) { entry_build(drop.entry[0],ref,partner,66u+partner[64]*2u); drop.count=1; }
    }
    copy(to,found,66u+found[64]*2u); to[65]=found[65]==2 ? 3 : found[65];
    for (uint32_t i=0;i<tc;i++) put16(to+66+i*2,tu[i]);
    si_touch(v,v->filerec,false);
    int e=name_find(v,0,0,0,0,2,found,to,&hit); if (!e && !hit) e=IO;
    if (!e) e=wflush(v);
    if (e) { file_open_rw(v,ref); name_find(v,0,0,0,0,2,to,found,&hit); wflush(v); return e; }
    struct ix x; uint32_t removed=0;
    e=ix_open(v,&x,dir);
    if (!e) e=ix_rekey(&x,found,to,ref);
    if (!e) e=dir_touch_store(v,dir);
    if (!e) e=wflush(v);
    if (!e && drop.count) {
        e=ix_open(v,&x,dir);
        if (!e) e=names_unlink(v,&x,dir,0,0,0,&drop,&removed);
        if (!e) e=dir_touch_store(v,dir);
        bool stored=false;
        if (!e) { uint16_t c=u16(v->filerec+18); put16(v->filerec+18,(uint16_t)(c>removed ? c-removed : 1)); e=file_store_undo(v,ref,&stored); }
        if (e && stored) return e; /* done; the cleanup failed (keep_dirty) */
        if (e) names_undo(v,ref,dir,e);
    }
    if (!e) return 0;
    /* Back to the old name: the index entry (whichever case it has), then the record. */
    v->ixbits_dirty=false;
    int r=file_open_rw(v,ref);
    if (!r) r=ix_open(v,&x,dir);
    if (!r) { r=ix_rekey(&x,to,found,ref); if (r==IO) r=0; }
    if (!r) r=wflush(v);
    if (!r) { r=name_find(v,0,0,0,0,2,to,found,&hit); if (!r && !hit) r=IO; }
    if (!r) r=wflush(v);
    if (r) { v->ixbits_dirty=false; v->keep_dirty=true; }
    return e;
}
/* Review fixes 2: the old link of a renamed file could not be removed, so
 * the whole rename is taken back: the new entries leave the index, the
 * record image from before the rename returns and the journal frees what
 * was made for room (link_add kept it open), then the old entries that left
 * the index come back. An old name already stripped from an extension
 * record cannot return: the volume is marked for chkdsk and the file stays
 * reachable under its remaining names. */
static void rename_undo(struct ntfs_ro *v, uint64_t ref, uint64_t from, uint64_t to, const struct link *l)
{
    struct ix x; uint32_t lost=0;
    v->ixbits_dirty=false; v->undo.state=UNDO_FROZEN;
    int e=ix_open(v,&x,to);
    for (uint32_t i=l->count;!e && i>0;i--) { e=ix_remove_ref(&x,link_name(l,i-1),ref,0); if (e==-NTFS_RO_ENOENT) e=0; }
    if (!e) e=dir_touch_store(v,to);
    if (!e) e=wflush(v);
    if (e) {
        /* New entries may remain: the stored record keeps its new names. */
        zero(&v->undo,sizeof(v->undo)); zero(&v->cleanup,sizeof(v->cleanup));
        v->ixbits_dirty=false; v->keep_dirty=true; return;
    }
    uint32_t gone=v->gone_count; bool over=v->gone_overflow;
    e=undo_rollback(v,ref);
    v->gone_count=gone; v->gone_overflow=over;
    if (!e) e=file_open_rw(v,ref);
    if (!e) e=ix_open(v,&x,from);
    if (!e) e=names_restore(v,&x,&lost);
    if (!e) e=dir_touch_store(v,from);
    if (!e) e=wflush(v);
    if (e || lost) { v->ixbits_dirty=false; v->keep_dirty=true; }
}
/* fx-ntfsbeta: the reparse tag a reparse point's $FILE_NAME carries at
 * offset 60 (FILE_NAME_ATTR reparse_point_tag; libntfs-3g inode.c
 * ntfs_inode_sync_file_name and Windows fill it, Linux v6.12 fs/ntfs3
 * ni_update_parent leaves it 0, "TODO: Fill reparse info"). fx-ntfsreparse
 * (review L6): read from $REPARSE_POINT wherever it lives, resident or not,
 * in the base record or an extension (xkeys_read, as the delete reads it for
 * $Extend\$Reparse), so a renamed junction whose reparse data went
 * non-resident keeps its tag in its names. v->filerec is reloaded. */
static int rename_tag(struct ntfs_ro *v, uint64_t ref, uint32_t flags, uint32_t *tag)
{
    *tag=0;
    if (!(flags&0x400)) return 0;
    struct xkeys xk; TRY(xkeys_read(v,ref,&xk));
    if (xk.tag_set) *tag=xk.tag;
    return file_open_rw(v,ref);
}
int ntfs_rw_rename(struct ntfs_ro *v, const struct ntfs_ro_node *from_dir, const char *from,
                   const struct ntfs_ro_node *to_dir, const char *to)
{
    RW_CHECK(v); if (!from_dir || !from || !to_dir || !to) return -NTFS_RO_EINVAL;
    uint16_t fu[255], tu[255]; uint32_t fc,tc; TRY(component(from,fu,&fc)); TRY(component(to,tu,&tc));
    TRY(pending_sync(v));
    uint64_t ref; TRY(lookup_ref(v,from_dir->reference,from,&ref));
    TRY(file_open_rw(v,ref));
    uint64_t fd=from_dir->reference, td=to_dir->reference;
    bool is_dir=(u16(v->filerec+22)&2)!=0, same_dir=(fd&REF_MASK)==(td&REF_MASK);
    if (is_dir && !same_dir) { int c=dir_contains(v,ref,td); if (c<0) return c; if (c) return -NTFS_RO_EINVAL; }
    struct ix x; TRY(ix_open(v,&x,td));
    bool found; TRY(ix_find(&x,tu,tc,&found));
    if (found) {
        uint8_t *h; uint32_t s,e2; TRY(ix_load(&x,v->path[v->depth].vcn,&h,&s,&e2));
        if (!same_dir || (u64(h+v->path[v->depth].pos)&REF_MASK)!=(ref&REF_MASK)) return EEXIST_;
        if (tc==fc) { bool same=true; for (uint32_t i=0;i<tc;i++) if (fu[i]!=tu[i]) same=false; if (same) return 0; }
        TRY(ensure_dirty(v));
        TRY(file_open_rw(v,ref));
        return rename_case(v,ref,fd,fu,fc,tu,tc);
    }
    TRY(ensure_dirty(v));
    /* The new name: sizes from the data attribute, flags from $STANDARD_INFORMATION. */
    uint64_t alloc=0,size=0; uint32_t off, flags=0;
    if (!rec_attr(v->filerec,0x10,"",&off)) flags=u32(v->filerec+off+u16(v->filerec+off+20)+32)&FN_DUP_FLAGS;
    uint32_t tag; TRY(rename_tag(v,ref,flags,&tag));
    if (!is_dir) TRY(data_sizes(v,ref,v->filerec,&alloc,&size));
    /* Review fixes 2: link first, then unlink (ntfs-3g ntfs_fuse_rename):
     * the new names get their index room, then the record and the index
     * entries (link_add, taken back entirely on failure); only a complete
     * new link lets the old one go. */
    struct link l; TRY(names_build(v,&x,td,ref,tu,tc,flags|(is_dir ? 0x10000000u : 0),alloc,size,tag,&l));
    TRY(names_prepare(&x,&l,names_reserve(v,&l)));
    TRY(file_open_rw(v,ref));
    TRY(link_add(v,ref,td,&l));
    /* The old link goes under the same journal: its record store may
     * rebuild the list (allocations noted again), and a failure anywhere
     * takes the rename back to the record image from before it. */
    uint32_t removed=0;
    int e=ix_open(v,&x,fd);
    if (!e) e=names_unlink(v,&x,fd,fu,fc,&l,0,&removed);
    if (!e && !removed) e=IO;
    if (!e) e=dir_touch_store(v,fd);
    if (!e) e=wflush(v);
    if (!e) {
        uint16_t c=u16(v->filerec+18); put16(v->filerec+18,(uint16_t)(c>removed ? c-removed : 1));
        si_touch(v,v->filerec,false);
        v->undo.state=UNDO_RECORD;
        e=file_store(v,ref);
    }
    if (e) { rename_undo(v,ref,fd,td,&l); return e; }
    zero(&v->undo,sizeof(v->undo));
    e=wflush(v);
    if (!e && v->cleanup.pending) e=list_cleanup(v);
    if (e) v->keep_dirty=true;
    return e;
}

int ntfs_rw_set_attributes(struct ntfs_ro *v, const struct ntfs_ro_node *n, uint32_t attributes)
{
    RW_CHECK(v); if (!n) return -NTFS_RO_EINVAL;
    TRY(file_open_rw(v,n->reference));
    uint32_t off; TRY(rec_attr(v->filerec,0x10,"",&off));
    uint8_t *info=v->filerec+off+u16(v->filerec+off+20);
    put32(info+32,(u32(info+32)&~NTFS_RW_ATTR_MASK)|(attributes&NTFS_RW_ATTR_MASK));
    TRY(ensure_dirty(v));
    si_touch(v,v->filerec,false);
    TRY(record_store(v,n->reference&REF_MASK,v->filerec));
    return pending_add(v,n->reference);
}
/* fx-ntfsbeta round 2: the volume label, $VOLUME_NAME (0x60) of $Volume:
 * resident UTF-16LE without a terminator, at most 0x100 bytes ($AttrDef;
 * libntfs-3g 2026.9.28 volume.c ntfs_volume_rename, ERANGE past it; Linux
 * v6.12 fs/ntfs3 fsntfs.c ntfs_set_label, NTFS_LABEL_MAX_LENGTH). Both keep
 * the attribute, zero-length for no label, and add it when absent, so this
 * does too. Windows accepts at most 32 characters (Microsoft's LABEL reference;
 * SetVolumeLabel; MAXIMUM_VOLUME_LABEL_LENGTH of the VPB): the caller
 * enforces that, the engine the on-disk bound. The dirty flag is durable
 * first; record 3 and its $MFTMirr copy are written with a barrier between
 * them, as the dirty flag itself is (volume_flag). */
int ntfs_rw_set_label(struct ntfs_ro *v, const uint16_t *units, uint32_t count)
{
    RW_CHECK(v); if (count>NTFS_RW_LABEL_UNITS || (count && !units)) return -NTFS_RO_EINVAL;
    uint8_t value[NTFS_RW_LABEL_UNITS*2];
    for (uint32_t i=0;i<count;i++) put16(value+i*2,units[i]);
    TRY(ensure_dirty(v));
    TRY(record_read(v,v->volume_ref,v->auxrec,true));
    const uint8_t *list; TRY(find_attr(v->auxrec,0x20,"",0,false,&list));
    if (list) return UNSUP; /* $Volume never has an attribute list (Windows, mkntfs) */
    uint32_t off; int e=rec_attr(v->auxrec,0x60,"",&off);
    if (e==-NTFS_RO_ENOENT) TRY(attr_add_resident(v,v->auxrec,0x60,"",value,count*2,0,&off));
    else {
        TRY(e);
        const uint8_t *a=v->auxrec+off;
        if (a[8] || u16(a+20)<24 || u16(a+20)>u32(a+4)) return IO; /* must be resident (ntfs-3g) */
        TRY(attr_set_value(v,v->auxrec,off,value,count*2));
    }
    TRY(record_store_ordered(v,3,v->auxrec,false,true));
    return wflush(v);
}
/* ---- fx-ntfswrite round 3: compressing and uncompressing in place -----
 * What Windows does for FSCTL_SET_COMPRESSION (COMPACT /C and /U, the
 * Compress attribute in a file's Properties): a folder only changes its
 * FILE_ATTRIBUTE_COMPRESSED and the ATTR_IS_COMPRESSED flag of its $I30
 * $INDEX_ROOT, so files created in it afterwards are compressed (libntfs-3g
 * 2026.9.28 security.c ntfs_set_ntfs_attrib; Linux v6.12.118 fs/ntfs3
 * frecord.c ni_set_compress for directories); a file's existing data is
 * converted. Both references change a file's compression only while it is
 * empty (Linux ni_new_attr_flags: "one can change sparsed/compressed only
 * for empty files"; libntfs-3g does not offer it); Windows converts the
 * data, so the engine does it with its own power-cut-safe primitives:
 *   compress: (1) every compression unit becomes wholly allocated or wholly
 *   a hole (a sparse file's partly allocated units are filled with zeros,
 *   the last unit is completed), then the attribute is flagged compressed
 *   (cunit 16 clusters, FILE_ATTRIBUTE_COMPRESSED set) in one base-record
 *   commit: every unit then reads as stored as it is, so the file reads the
 *   same before and after; (2) unit by unit, as the compressed write path
 *   decides (cw_*: zeros become holes, a unit whose LZNT1 stream saves a
 *   cluster is stored compressed in fresh clusters, the old ones freed after
 *   the record), committed in batches.
 *   uncompress: (1) every unit not already stored as it is is written as
 *   it is in sixteen fresh clusters, in batches, the attribute still
 *   compressed; (2) one commit clears the flags and cuts the allocation to
 *   the data. A cut at any point leaves the old or the new form of each
 *   unit, a readable file with the same bytes, and at most leaked clusters;
 *   COMPACT /F (force) runs step 2 of a compression again over a file
 *   already flagged, finishing one a cut interrupted.
 * fx-ntfswrite round 4, holes (lead decision 1). FSCTL_SET_COMPRESSION does
 * not change a stream's sparse state ([MS-FSA] v20250909 2.1.5.10.30 sets
 * only IsCompressed and FILE_ATTRIBUTE_COMPRESSED; round 3 cleared the
 * sparse flags): a sparse file keeps FILE_ATTRIBUTE_SPARSE_FILE and its
 * $DATA ATTR_IS_SPARSE while compressed. Uncompressing: a file that is not
 * sparse gets every hole allocated as zeros (a stream that is not sparse is
 * fully allocated: 2.1.5.10.38 FSCTL_SET_SPARSE allocates every unallocated
 * extent when IsSparse becomes FALSE, 2.1.5.10.22 reports a non-sparse
 * stream wholly allocated); a sparse one keeps its holes, and units past the
 * valid data length become holes (2.1.5.10.30: "If Open.Stream.IsSparse is
 * TRUE, the object store SHOULD free any allocated compression
 * unit-aligned extents beyond Open.Stream.ValidDataLength"); it ends as an
 * ordinary sparse stream (ATTR_IS_SPARSE, compression unit 16 clusters as
 * Windows records it: libntfs-3g attrib.c ntfs_attr_update_meta).
 * Steps (round 4, ntfs_rw_set_compression_step): step 2 of a compression
 * and step 1 of an uncompression run over a bounded range of units per call;
 * between calls the file is a consistent compressed stream (each unit stored
 * compressed, as it is, or a hole), so stopping there is a cancel.
 * The file's write time is kept (only the change time moves), as
 * Explorer shows a compressed file's date unchanged. Encrypted files, other
 * compression methods and clusters over 4 KiB (Windows cannot compress
 * there either) are refused with EOPNOTSUPP. */
static int cz_si(struct ntfs_ro *v, uint32_t set, uint32_t clear)
{
    uint32_t off; TRY(rec_attr(v->filerec,0x10,"",&off));
    uint8_t *info=v->filerec+off+u16(v->filerec+off+20);
    put32(info+32,(u32(info+32)&~clear)|set);
    si_touch(v,v->filerec,false);
    return 0;
}
/* Step 2 of a compression (on) or step 1 of an uncompression (off), over
 * units [u0,u1); sparse (off only): holes stay, units past the valid data
 * length become holes. */
static int cz_units(struct ntfs_ro *v, uint64_t ref, struct stream *s, bool on, bool sparse, uint64_t u0, uint64_t u1)
{
    TRY(cu_buffers(v,true));
    uint32_t k=1u<<s->cunit, unit=v->cluster<<s->cunit; int e=0;
    stream_clear(&v->cnew); stream_clear(&v->cfree);
    for (uint64_t u=u0;!e && u<u1;u++) {
        uint64_t uv=u<<s->cunit, us=u*unit; uint32_t kind, real;
        e=cu_layout(s,uv,k,&kind,&real); if (e) break;
        if (!on) {
            if (sparse && (kind==CU_SPARSE || us>=s->initialized)) {
                if (kind!=CU_SPARSE) e=cw_store(v,s,uv,k,0,0);
            } else if (kind==CU_RAW && real==k) continue;
            else {
                e=cu_load(v,s,u);
                if (!e) e=cw_store(v,s,uv,k,k,v->cu_unc);
            }
        } else {
            if (kind!=CU_RAW) continue; /* holes and compressed units stay */
            if (us>=s->size || us>=s->initialized) e=cw_store(v,s,uv,k,0,0); /* zeros: a hole */
            else {
                e=cu_load(v,s,u);
                uint64_t vend=s->size<us+unit ? s->size : us+unit; uint32_t valid=(uint32_t)(vend-us);
                if (!e && valid<unit) cu_zero(v->cu_unc,valid,unit-valid);
                if (!e && cu_is_zero(v->cu_unc,valid)) e=cw_store(v,s,uv,k,0,0);
                else if (!e) {
                    uint32_t clen=cu_pack(v,(valid+LZNT_CHUNK-1)&~(LZNT_CHUNK-1),unit-v->cluster);
                    if (clen) {
                        uint32_t nc=(clen+v->cluster-1) >> v->cluster_shift;
                        cu_zero(v->cu_cmp,clen,(nc << v->cluster_shift)-clen);
                        e=cw_store(v,s,uv,k,nc,v->cu_cmp);
                    } else if (real<k) e=cw_store(v,s,uv,k,k,v->cu_unc); /* a short unit becomes whole */
                }
            }
        }
        if (!e && (v->cfree.count>CW_BATCH || v->cnew.count>CW_BATCH)) { e=cw_commit(v,ref,s); if (e) return e; }
    }
    if (e) { cw_release(v,&v->cnew); stream_clear(&v->cfree); return e; }
    return v->cnew.count || v->cfree.count ? cw_commit(v,ref,s) : 0;
}
/* One base-record commit of s (and the file's flags) under the journal;
 * old: the stream as it was, whose clusters past keep are freed after. */
static int cz_commit(struct ntfs_ro *v, uint64_t ref, struct stream *s, uint32_t set, uint32_t clear,
                     const struct stream *old, uint64_t keep)
{
    int e=wflush(v);
    if (!e) e=nr_commit(v,v->filerec,ref,0x80,"",s,s->flags,s->cunit);
    if (!e) e=cz_si(v,set,clear);
    if (!e) e=base_store(v,ref&REF_MASK,v->filerec);
    if (e) { undo_rollback(v,0); return e; }
    zero(&v->undo,sizeof(v->undo));
    e=wflush(v);
    if (!e && v->cleanup.pending) e=list_cleanup(v);
    if (!e && old) e=free_clusters(v,(struct stream *)old,keep);
    if (e) v->keep_dirty=true;
    return e;
}
/* The flags of a resident $DATA in an extension record. */
static int data_ext_flags(struct ntfs_ro *v, uint64_t ref, uint16_t flags)
{
    uint64_t where; TRY(list_find(v,v->filerec,0x80,"",&where));
    if ((where&REF_MASK)==(ref&REF_MASK)) return IO;
    TRY(record_read(v,where,v->extrec,true));
    if (u64(v->extrec+32)!=ref) return IO;
    uint32_t off; TRY(rec_attr(v->extrec,0x80,"",&off));
    if (v->extrec[off+8]) return IO;
    put16(v->extrec+off+12,flags);
    return record_store(v,where&REF_MASK,v->extrec);
}
static int cz_folder(struct ntfs_ro *v, uint64_t ref, bool on)
{
    /* The $I30 root, wherever it lives (round 1: an extension record). */
    struct ix x; TRY(ix_open(v,&x,ref));
    uint8_t *rec=v->rootref ? v->rootrec : v->dirrec; uint32_t off;
    TRY(rec_attr(rec,0x90,IX_I30,&off));
    put16(rec+off+12,(uint16_t)((u16(rec+off+12)&~0x00ffu)|(on ? 1u : 0u)));
    if (v->rootref) { TRY(root_store(v)); TRY(wflush(v)); }
    /* The folder's own record: its flags (the base holds them). */
    copy(v->filerec,v->dirrec,v->record_size);
    TRY(cz_si(v,on ? 0x800u : 0,on ? 0 : 0x800u));
    return record_store(v,ref&REF_MASK,v->filerec);
}
/* The units [u0,u1) a step from byte position covers (budget 0: all). */
static void cz_range(const struct stream *s, uint32_t unit, uint64_t position, uint32_t budget,
                     uint64_t *u0, uint64_t *u1, uint64_t *units)
{
    uint64_t k=(uint64_t)1 << s->cunit;
    *units=(s->coverage+k-1) >> s->cunit;
    *u0=position/unit; if (*u0>*units) *u0=*units;
    *u1=budget && *units-*u0>budget ? *u0+budget : *units;
}
int ntfs_rw_set_compression_step(struct ntfs_ro *v, const struct ntfs_ro_node *n, bool on, bool force,
                                 struct ntfs_rw_cstep *st)
{
    RW_CHECK(v); if (!n || !st) return -NTFS_RO_EINVAL;
    uint64_t from=st->position; uint32_t budget=st->units;
    st->done=0; st->total=0;
    TRY(pending_sync(v));
    uint64_t ref=n->reference;
    TRY(file_open_rw(v,ref));
    uint32_t si; TRY(rec_attr(v->filerec,0x10,"",&si));
    uint32_t fa=u32(v->filerec+si+u16(v->filerec+si+20)+32);
    if ((fa&0x4000) || v->cluster>4096) return UNSUP;
    TRY(ensure_dirty(v));
    v->convert=true;
    if (u16(v->filerec+22)&2) {
        st->done=1; st->position=0;
        if (!force && !(fa&0x800)==!on) return 0;
        TRY(cz_folder(v,ref,on));
        return pending_add(v,ref);
    }
    /* Round 4: the sparse state is kept (MS-FSA 2.1.5.10.30). */
    uint32_t doff; int missing=rec_attr(v->filerec,0x80,"",&doff);
    if (missing && missing!=-NTFS_RO_ENOENT) return missing;
    if (!missing && !v->filerec[doff+8]) {
        /* A resident value keeps the flag (as round 2 creates it). */
        uint16_t f=u16(v->filerec+doff+12);
        if (f&0xfffeu) return UNSUP;
        put16(v->filerec+doff+12,on ? 1 : 0);
        TRY(cz_si(v,on ? 0x800u : 0,on ? 0 : 0x800u));
        TRY(record_store(v,ref&REF_MASK,v->filerec));
        st->done=1; st->position=0;
        return pending_add(v,ref);
    }
    int e=build_stream(v,ref,0x80,"",&v->work);
    if (e==-NTFS_RO_ENOENT) {
        /* No $DATA (Windows always has one): the flags alone. */
        TRY(cz_si(v,on ? 0x800u : 0,on ? 0 : 0x800u));
        TRY(record_store(v,ref&REF_MASK,v->filerec));
        st->done=1; st->position=0;
        return pending_add(v,ref);
    }
    TRY(e);
    struct stream *s=&v->work;
    if (s->flags&0x40feu) return UNSUP;
    if (s->resident) {
        if (s->flags&0xfffeu) return UNSUP;
        TRY(data_ext_flags(v,ref,on ? 1 : 0));
        TRY(cz_si(v,on ? 0x800u : 0,on ? 0 : 0x800u));
        TRY(record_store(v,ref&REF_MASK,v->filerec));
        st->done=1; st->position=0;
        return pending_add(v,ref);
    }
    if (vdl_lookup(v,ref)>s->initialized) {
        /* Appends not yet published are made durable first. */
        TRY(wflush(v)); vdl_patch(v,ref,s); vdl_clear(v,ref);
    }
    bool packed=(s->flags&1)!=0, unflagged=!(fa&0x800);
    uint32_t unit=v->cluster << 4; uint64_t u0, u1, units;
    if (on) {
        if (!packed) {
            /* Step 1: whole units, then the flag, in one commit; a step
             * position from an earlier conversion no longer applies. */
            undo_begin(v);
            uint64_t k=16, cover=(s->coverage+k-1)&~(k-1);
            bool sparse=(s->flags&0x8000)!=0;
            if (cover>s->coverage) e=sparse ? stream_hole(v,s,cover-s->coverage) : alloc_clusters(v,s,cover-s->coverage,false);
            /* Partly allocated units (a sparse file's) are filled with zeros. */
            for (uint64_t uv=0;!e && uv<cover;uv+=k) {
                uint32_t real=0, holes=0;
                for (uint64_t vcn=uv;vcn<uv+k;) {
                    const struct run *r=run_find(s,vcn); if (!r) { e=IO; break; }
                    uint64_t c=r->vcn+r->length-vcn; if (c>uv+k-vcn) c=uv+k-vcn;
                    if (r->lcn==SPARSE) holes+=(uint32_t)c; else real+=(uint32_t)c;
                    vcn+=c;
                }
                bool filled=false;
                if (!e && real && holes) e=stream_fill(v,s,uv,uv+k,0,0,&filled);
            }
            if (e) { undo_rollback(v,0); return e; }
            s->flags=(uint16_t)(s->flags|1u); s->cunit=4;
            TRY(cz_commit(v,ref,s,0x800u,0,0,0));
            from=0;
        } else if (!force && !from) { st->done=1; st->position=0; return pending_add(v,ref); }
        /* Step 2, over this call's units. */
        cz_range(s,unit,from,budget,&u0,&u1,&units);
        st->total=units*unit;
        TRY(cz_units(v,ref,s,true,false,u0,u1));
        st->position=u1*unit;
        if (u1<units) return pending_add(v,ref);
        if (packed && unflagged) { TRY(file_open_rw(v,ref)); TRY(cz_si(v,0x800u,0)); TRY(record_store(v,ref&REF_MASK,v->filerec)); }
        st->done=1;
        return pending_add(v,ref);
    }
    if (!packed) {
        if (!unflagged) { TRY(cz_si(v,0,0x800u)); TRY(record_store(v,ref&REF_MASK,v->filerec)); }
        st->done=1; st->position=0;
        return pending_add(v,ref);
    }
    bool sparse=(s->flags&0x8000) || (fa&0x200);
    cz_range(s,unit,from,budget,&u0,&u1,&units);
    st->total=units*unit;
    TRY(cz_units(v,ref,s,false,sparse,u0,u1));
    st->position=u1*unit;
    if (u1<units) return pending_add(v,ref);
    /* The last step: units a write compressed again between the steps (the
     * namespace lock is released between them) are converted too. */
    if (u0) TRY(cz_units(v,ref,s,false,sparse,0,u0));
    /* Step 2: the flags cleared and the allocation cut to the data. */
    uint64_t keep=(s->size+v->cluster-1) >> v->cluster_shift;
    TRY(stream_assign(v,&v->work2,s));
    if (s->coverage>keep) stream_cut(s,keep,v->cluster_shift);
    if (sparse) { s->flags=(uint16_t)((s->flags&~0x00ffu)|0x8000u); s->cunit=4; }
    else { s->flags=(uint16_t)(s->flags&~0x80ffu); s->cunit=0; }
    undo_begin(v);
    TRY(cz_commit(v,ref,s,sparse ? 0x200u : 0,0x800u,&v->work2,keep));
    st->done=1;
    return pending_add(v,ref);
}
int ntfs_rw_set_compression(struct ntfs_ro *v, const struct ntfs_ro_node *n, bool on, bool force)
{
    struct ntfs_rw_cstep st={0};
    return ntfs_rw_set_compression_step(v,n,on,force,&st);
}
int ntfs_rw_set_times(struct ntfs_ro *v, const struct ntfs_ro_node *n, uint64_t create_time,
                      uint64_t access_time, uint64_t write_time)
{
    RW_CHECK(v); if (!n) return -NTFS_RO_EINVAL;
    TRY(file_open_rw(v,n->reference));
    uint32_t off; TRY(rec_attr(v->filerec,0x10,"",&off));
    uint8_t *info=v->filerec+off+u16(v->filerec+off+20);
    if (create_time) put64(info,create_time);
    if (write_time) put64(info+8,write_time);
    if (access_time) put64(info+24,access_time);
    TRY(ensure_dirty(v));
    si_touch(v,v->filerec,false);
    TRY(record_store(v,n->reference&REF_MASK,v->filerec));
    return pending_add(v,n->reference);
}
