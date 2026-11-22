/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick: the Linux services under the unmodified Linux v6.12.118 exFAT
 * driver (third_party/linux-exfat/fs/exfat) and the port operations of
 * exfat_bridge.h. Semantics follow the Linux v6.12.118 originals named in each
 * section (fs/buffer.c, fs/mpage.c, fs/inode.c, fs/attr.c, fs/super.c,
 * fs/libfs.c, fs/sync.c, mm/filemap.c, kernel/time); the differences are
 * listed in include/ciuki_exfat_linux.h and build/codex/usbstick-exfat-notes.md.
 *
 * Every port operation drives the driver's own entry points as the Linux
 * VFS does: file_system_type.init_fs_context + fs_context get_tree (mount),
 * inode_operations lookup/create/mkdir/unlink/rmdir/rename/setattr,
 * file_operations iterate_shared/read_iter/write_iter/unlocked_ioctl,
 * super_operations statfs/sync_fs, and kill_sb. The only driver internals
 * the port reads directly are the inode position (ei->dir, ei->entry) for
 * node ids, the volume label entry and the boot sector checks of the probe. */
#include <linux/fs.h>
#include <linux/buffer_head.h>
#include <linux/nls.h>
#include "exfat_raw.h"
#include "exfat_fs.h"
#include "exfat_bridge.h"

struct timezone sys_tz;
struct user_namespace init_user_ns;
struct mnt_idmap nop_mnt_idmap;
static struct fs_struct port_fs = { 0022 };
struct task_struct exfat_lx_current_task = { &port_fs };

/* ---- memory (mm/slab_common.c, mm/util.c) -------------------------------- */
struct block { size_t size; size_t pad; }; /* keeps 8-byte payload alignment */
void *kmalloc(size_t n, gfp_t g)
{
    (void)g;
    if (n > (size_t)-1 - sizeof(struct block)) return NULL;
    struct block *b = exfat_platform_alloc(n + sizeof(*b));
    if (!b) return NULL;
    b->size = n;
    return b + 1;
}
void *kzalloc(size_t n, gfp_t g) { return kmalloc(n, g); } /* platform memory is zeroed */
void kfree(const void *p)
{
    if (!p) return;
    struct block *b = (struct block *)p - 1;
    exfat_platform_free(b, b->size + sizeof(*b));
}
void *kmalloc_array(size_t n, size_t s, gfp_t g) { return s && n > (size_t)-1 / s ? NULL : kmalloc(n * s, g); }
void *kvmalloc_array(size_t n, size_t s, gfp_t g) { return kmalloc_array(n, s, g); }
void *kvcalloc(size_t n, size_t s, gfp_t g) { return kmalloc_array(n, s, g); }
void kvfree(const void *p) { kfree(p); }
struct kmem_cache { unsigned int size; void (*ctor)(void *); };
struct kmem_cache *kmem_cache_create(const char *name, unsigned int size, unsigned int align, unsigned int flags,
                                     void (*ctor)(void *))
{
    (void)name; (void)align; (void)flags;
    struct kmem_cache *c = kmalloc(sizeof(*c), GFP_KERNEL);
    if (c) { c->size = size; c->ctor = ctor; }
    return c;
}
/* Linux constructs an object once per slab lifetime and expects frees to
 * return it constructed; fresh memory is constructed on every allocation. */
void *kmem_cache_alloc(struct kmem_cache *c, gfp_t g)
{
    void *p = kmalloc(c->size, g);
    if (p && c->ctor) c->ctor(p);
    return p;
}
void kmem_cache_free(struct kmem_cache *c, void *p) { (void)c; kfree(p); }
void kmem_cache_destroy(struct kmem_cache *c) { kfree(c); }

/* ---- library (lib/string.c, lib/vsprintf.c) ------------------------------ */
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
void *memchr_inv(const void *s, int c, size_t n)
{
    const u8 *p = s;
    for (size_t i = 0; i < n; i++) if (p[i] != (u8)c) return (void *)(p + i);
    return NULL;
}
static u32 random_state;
u32 get_random_u32(void)
{
    if (!random_state) random_state = (u32)exfat_platform_filetime() | 1u;
    random_state ^= random_state << 13; random_state ^= random_state >> 17; random_state ^= random_state << 5;
    return random_state;
}
struct out { char *p; size_t left; };
static void put(struct out *o, char c) { if (o->left > 1) { *o->p++ = c; o->left--; } }
static void put_number(struct out *o, unsigned long long v, unsigned base, bool upper, bool negative, int width,
                       bool zero, bool left)
{
    char digits[24]; int n = 0;
    do { unsigned d = (unsigned)(v % base); digits[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); v /= base; }
    while (v);
    int total = n + (negative ? 1 : 0);
    if (!left && !zero) while (width-- > total) put(o, ' ');
    if (negative) put(o, '-');
    if (!left && zero) while (width-- > total) put(o, '0');
    while (n) put(o, digits[--n]);
    if (left) while (width-- > total) put(o, ' ');
}
static void format(struct out *o, const char *fmt, va_list ap);
static void format_va(struct out *o, const struct va_format *vaf)
{
    va_list copy;
    va_copy(copy, *vaf->va);
    format(o, vaf->fmt, copy);
    va_end(copy);
}
static void format(struct out *o, const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(o, *fmt); continue; }
        bool zero = false, left = false; int width = 0, precision = -1, length = 0;
        for (fmt++; *fmt == '0' || *fmt == '-' || *fmt == '+' || *fmt == ' ' || *fmt == '#'; fmt++) {
            if (*fmt == '0') zero = true;
            if (*fmt == '-') left = true;
        }
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++; precision = 0;
            if (*fmt == '*') { precision = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') precision = precision * 10 + (*fmt++ - '0');
        }
        for (;; fmt++) {
            if (*fmt == 'h') length = length < 0 ? -2 : -1;
            else if (*fmt == 'l') length++;
            else if (*fmt == 'z' || *fmt == 't') length = sizeof(size_t) == sizeof(long long) ? 2 : 1;
            else break;
        }
        switch (*fmt) {
        case 'd': case 'i': {
            long long v = length >= 2 ? va_arg(ap, long long) : length == 1 ? va_arg(ap, long) : va_arg(ap, int);
            put_number(o, v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v, 10, false, v < 0, width, zero, left);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            unsigned long long v = length >= 2 ? va_arg(ap, unsigned long long) : length == 1 ? va_arg(ap, unsigned long)
                                                                                           : va_arg(ap, unsigned int);
            if (length == -1) v = (unsigned short)v;
            if (length == -2) v = (unsigned char)v;
            put_number(o, v, *fmt == 'u' ? 10 : *fmt == 'o' ? 8 : 16, *fmt == 'X', false, width, zero, left);
            break;
        }
        case 'c': put(o, (char)va_arg(ap, int)); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = 0; while (s[n] && (precision < 0 || n < precision)) n++;
            if (!left) for (int w = width; w > n; w--) put(o, ' ');
            for (int i = 0; i < n; i++) put(o, s[i]);
            if (left) for (int w = width; w > n; w--) put(o, ' ');
            break;
        }
        case 'p': {
            void *ptr = va_arg(ap, void *);
            if (fmt[1] == 'V') { fmt++; format_va(o, ptr); break; }
            put(o, '0'); put(o, 'x');
            put_number(o, (unsigned long long)(uintptr_t)ptr, 16, false, false, 0, false, false);
            break;
        }
        case '%': put(o, '%'); break;
        case 0: return;
        default: put(o, '%'); put(o, *fmt); break;
        }
    }
}
static void log_va(const char *fmt, va_list ap)
{
    char line[256]; struct out o = { line, sizeof(line) };
    if (fmt[0] == '<' && fmt[1] && fmt[2] == '>') fmt += 3; /* KERN_* level */
    format(&o, fmt, ap);
    *o.p = 0;
    size_t n = strlen(line);
    if (n && line[n - 1] == '\n') line[n - 1] = 0;
    exfat_platform_log(line);
}
int printk(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); log_va(fmt, ap); va_end(ap);
    return 0;
}
void panic(const char *fmt, ...)
{
    char line[256]; struct out o = { line, sizeof(line) }; va_list ap;
    va_start(ap, fmt); format(&o, fmt, ap); va_end(ap);
    *o.p = 0;
    exfat_platform_panic(line);
}
void exfat_lx_warn(const char *file, int line) { printk(KERN_WARNING "exfat port: WARN_ON at %s:%d", file, line); }
void exfat_lx_assert_held(const int *locked) { if (!*locked) panic("exfat port: lock not held"); }
/* One thread at a time (the VFS namespace lock): a mutex taken twice would
 * deadlock Linux, so it is a port defect. */
void mutex_lock(struct mutex *m) { if (m->locked) panic("exfat port: recursive mutex_lock"); m->locked = 1; }
void mutex_unlock(struct mutex *m) { if (!m->locked) panic("exfat port: mutex_unlock of a free mutex"); m->locked = 0; }
void seq_printf(struct seq_file *m, const char *fmt, ...)
{
    if (!m || !m->buf || m->count >= m->size) return;
    struct out o = { m->buf + m->count, m->size - m->count }; va_list ap;
    va_start(ap, fmt); format(&o, fmt, ap); va_end(ap);
    *o.p = 0; m->count = (size_t)(o.p - m->buf);
}
void seq_puts(struct seq_file *m, const char *s) { seq_printf(m, "%s", s); }

/* ---- time (kernel/time/time.c, kernel/time/timeconv.c) ------------------- */
time64_t mktime64(unsigned int year0, unsigned int mon0, unsigned int day, unsigned int hour, unsigned int min,
                  unsigned int sec)
{
    unsigned int mon = mon0, year = year0;
    if (0 >= (int)(mon -= 2)) { mon += 12; year -= 1; } /* 1..12 -> 11,12,1..10: Feb last */
    return ((((time64_t)(year / 4 - year / 100 + year / 400 + 367 * mon / 12 + day) + year * 365 - 719499) * 24 + hour) * 60 +
            min) * 60 + sec;
}
/* Proleptic Gregorian civil date of a day count (days from 1970-01-01). */
void time64_to_tm(time64_t totalsecs, int offset, struct tm *r)
{
    time64_t t = totalsecs + offset, days = t / 86400, rem = t % 86400;
    if (rem < 0) { rem += 86400; days--; }
    r->tm_hour = (int)(rem / 3600); rem %= 3600;
    r->tm_min = (int)(rem / 60); r->tm_sec = (int)(rem % 60);
    r->tm_wday = (int)((4 + days) % 7); if (r->tm_wday < 0) r->tm_wday += 7;
    time64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    time64_t y = (time64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    r->tm_mday = (int)d; r->tm_mon = (int)m - 1; r->tm_year = (long)(y - 1900);
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    static const unsigned short before[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    r->tm_yday = before[m - 1] + (int)d - 1 + (leap && m > 2);
}
#define FILETIME_UNIX_DIFF 11644473600LL
static struct timespec64 filetime_ts(u64 ft)
{
    struct timespec64 ts = { (time64_t)(ft / 10000000u) - FILETIME_UNIX_DIFF, (long)(ft % 10000000u) * 100 };
    return ts;
}
static u64 ts_filetime(struct timespec64 ts)
{
    if (ts.tv_sec + FILETIME_UNIX_DIFF < 0) return 0;
    return (u64)(ts.tv_sec + FILETIME_UNIX_DIFF) * 10000000u + (u64)ts.tv_nsec / 100u;
}
/* fs/inode.c timestamp_truncate: granularity and the volume's range. */
static struct timespec64 timestamp_truncate(struct timespec64 t, struct inode *inode)
{
    struct super_block *sb = inode->i_sb;
    if (t.tv_sec < sb->s_time_min) { t.tv_sec = sb->s_time_min; t.tv_nsec = 0; }
    if (t.tv_sec > sb->s_time_max) { t.tv_sec = sb->s_time_max; t.tv_nsec = 0; }
    if (sb->s_time_gran == NSEC_PER_SEC) t.tv_nsec = 0;
    else if (sb->s_time_gran > 1) t.tv_nsec -= t.tv_nsec % sb->s_time_gran;
    return t;
}
struct timespec64 current_time(struct inode *inode) { return timestamp_truncate(filetime_ts(exfat_platform_filetime()), inode); }
struct timespec64 inode_set_ctime_current(struct inode *inode) { return inode_set_ctime_to_ts(inode, current_time(inode)); }
struct timespec64 simple_inode_init_ts(struct inode *inode)
{
    struct timespec64 ts = inode_set_ctime_current(inode);
    inode_set_atime_to_ts(inode, ts);
    inode_set_mtime_to_ts(inode, ts);
    return ts;
}

/* ---- per-mount state ----------------------------------------------------- */
#define BH_HASH_BITS 6
#define BH_HASH (1u << BH_HASH_BITS)
#define RA_PAGES 16u   /* read window: 64 KiB, one cache_read_run */
#define RELEASED_MAX 64u /* released buffers kept within one operation */
#define ID_CACHE 32u
#define DIR_LINKS 64u
struct id_slot { u64 id; struct inode *inode; u32 age; };
struct dir_link { unsigned int clu; u64 id; }; /* a directory's first cluster and its node id */
struct bh_page { struct list_head link; void *free; unsigned short used, cap; };
#define BH_PAGE_HEAD 64u
#define BH_RECORD ((unsigned)((sizeof(struct buffer_head) + 63u) & ~63u))
struct exfat_port {
    struct super_block sb;
    struct block_device bdev;
    struct fs_context fc;
    struct dentry *root;
    void *host;
    u64 sectors;
    unsigned spb_shift;          /* log2(block size / 512) */
    bool writable;               /* mounted read-write */
    int io_error;                /* first device error of the operation */
    unsigned long next_ino;
    /* buffer heads: block table and the pages they live in */
    struct hlist_head bh_hash[BH_HASH];
    unsigned bh_live;
    struct list_head released;   /* referenced by nobody, kept until op_end */
    unsigned released_count;
    struct list_head bh_pages;   /* pages with a free chunk */
    unsigned chunk, per_page;    /* per_page 0: record from kmalloc, data page */
    /* temporary folios over one contiguous run (read window, write page) */
    char *arena;
    unsigned arena_pages;
    struct folio folios[RA_PAGES];
    struct folio *window[RA_PAGES];
    /* node id -> inode references (bounded, least recently used out) */
    struct id_slot ids[ID_CACHE];
    u32 clock;
    /* directories resolved recently: the ancestry walk of rename */
    struct dir_link links[DIR_LINKS];
    unsigned next_link;
    char label[48];
};
static struct exfat_port *port_of(struct super_block *sb) { return sb->s_bdev->port; }
static void note_error(struct exfat_port *p, int e) { if (e && !p->io_error) p->io_error = e; }

/* ---- buffer heads (fs/buffer.c) ------------------------------------------ */
static void bh_geometry(struct exfat_port *p)
{
    unsigned bs = (unsigned)p->sb.s_blocksize;
    p->chunk = BH_RECORD + bs;
    p->per_page = p->chunk <= PAGE_SIZE - BH_PAGE_HEAD ? (unsigned)((PAGE_SIZE - BH_PAGE_HEAD) / p->chunk) : 0;
}
static struct buffer_head *bh_alloc(struct exfat_port *p)
{
    struct buffer_head *bh;
    if (!p->per_page) {
        bh = kzalloc(sizeof(*bh), GFP_NOFS);
        if (!bh) return NULL;
        bh->b_data = exfat_platform_page();
        if (!bh->b_data) { kfree(bh); return NULL; }
    } else {
        struct bh_page *pg;
        if (list_empty(&p->bh_pages)) {
            pg = exfat_platform_page();
            if (!pg) return NULL;
            INIT_LIST_HEAD(&pg->link); pg->cap = (unsigned short)p->per_page; pg->used = 0; pg->free = NULL;
            for (unsigned i = p->per_page; i > 0; i--) {
                void *c = (char *)pg + BH_PAGE_HEAD + (size_t)(i - 1) * p->chunk;
                *(void **)c = pg->free; pg->free = c;
            }
            list_add(&pg->link, &p->bh_pages);
        }
        pg = list_first_entry(&p->bh_pages, struct bh_page, link);
        bh = pg->free; pg->free = *(void **)bh;
        if (++pg->used == pg->cap) list_del_init(&pg->link);
        memset(bh, 0, p->chunk);
        bh->b_data = (char *)bh + BH_RECORD;
    }
    p->bh_live++;
    return bh;
}
static void bh_release(struct exfat_port *p, struct buffer_head *bh)
{
    p->bh_live--;
    if (!p->per_page) { exfat_platform_page_free(bh->b_data); kfree(bh); return; }
    struct bh_page *pg = (struct bh_page *)((uintptr_t)bh & ~(uintptr_t)(PAGE_SIZE - 1));
    if (pg->used == pg->cap) list_add(&pg->link, &p->bh_pages);
    *(void **)bh = pg->free; pg->free = bh;
    if (!--pg->used) { list_del(&pg->link); exfat_platform_page_free(pg); }
}
static unsigned bh_bucket(sector_t block) { return hash_32((u32)block ^ (u32)(block >> 32), BH_HASH_BITS); }
static struct buffer_head *bh_find(struct exfat_port *p, sector_t block)
{
    struct buffer_head *bh;
    hlist_for_each_entry(bh, &p->bh_hash[bh_bucket(block)], b_hash) if (bh->b_blocknr == block) return bh;
    return NULL;
}
static int block_io(struct exfat_port *p, bool write, sector_t block, unsigned blocks, void *data, bool metadata)
{
    u64 sector = (u64)block << p->spb_shift, count = (u64)blocks << p->spb_shift;
    if (sector >= p->sectors || count > p->sectors - sector) return -EIO;
    if (write && !p->writable) { printk(KERN_ERR "exFAT-fs: write refused on a read-only mount (block %llu)", block); return -EROFS; }
    int e = write ? exfat_platform_write(p->host, sector, (u32)count, data)
                  : exfat_platform_read(p->host, sector, (u32)count, data, metadata);
    note_error(p, e);
    return e ? -EIO : 0;
}
static int bh_write(struct exfat_port *p, struct buffer_head *bh)
{
    int e = block_io(p, true, bh->b_blocknr, 1, bh->b_data, false);
    if (e) { set_buffer_write_io_error(bh); clear_buffer_uptodate(bh); return e; }
    clear_buffer_dirty(bh);
    return 0;
}
/* A buffer nobody references stays on the released list (its bytes still
 * those of the shared cache) until op_end, a data write over its block or
 * the list's bound; a new reference takes it back. */
static void bh_revive(struct exfat_port *p, struct buffer_head *bh)
{
    if (!bh->b_count.counter) { list_del_init(&bh->b_lru); p->released_count--; }
    bh->b_count.counter++;
}
static void bh_drop(struct exfat_port *p, struct buffer_head *bh);
static void bh_forget_released(struct exfat_port *p, struct buffer_head *bh)
{
    list_del_init(&bh->b_lru); p->released_count--;
    bh_drop(p, bh);
}
static void released_free(struct exfat_port *p)
{
    while (!list_empty(&p->released)) bh_forget_released(p, list_first_entry(&p->released, struct buffer_head, b_lru));
}
static struct buffer_head *getblk(struct super_block *sb, sector_t block, bool *fresh)
{
    struct exfat_port *p = port_of(sb);
    struct buffer_head *bh = bh_find(p, block);
    *fresh = false;
    if (bh) { bh_revive(p, bh); return bh; }
    bh = bh_alloc(p);
    if (!bh) return NULL;
    bh->b_blocknr = block; bh->b_size = sb->s_blocksize; bh->b_bdev = sb->s_bdev; bh->b_count.counter = 1;
    bh->b_cached = 1; INIT_LIST_HEAD(&bh->b_lru);
    hlist_add_head(&bh->b_hash, &p->bh_hash[bh_bucket(block)]);
    *fresh = true;
    return bh;
}
static void bh_drop(struct exfat_port *p, struct buffer_head *bh) { hlist_del_init(&bh->b_hash); bh_release(p, bh); }
struct buffer_head *__bread(struct super_block *sb, sector_t block)
{
    struct exfat_port *p = port_of(sb); bool fresh;
    struct buffer_head *bh = getblk(sb, block, &fresh);
    if (!bh || buffer_uptodate(bh)) return bh;
    if (block_io(p, false, block, 1, bh->b_data, true)) {
        if (!--bh->b_count.counter) bh_drop(p, bh);
        return NULL;
    }
    set_buffer_uptodate(bh);
    return bh;
}
struct buffer_head *sb_getblk(struct super_block *sb, sector_t block) { bool fresh; return getblk(sb, block, &fresh); }
struct buffer_head *sb_find_get_block(struct super_block *sb, sector_t block)
{
    struct exfat_port *p = port_of(sb);
    struct buffer_head *bh = bh_find(p, block);
    if (bh) bh_revive(p, bh);
    return bh;
}
/* exfat_platform_read already asks the shared cache for metadata read-ahead. */
void sb_breadahead(struct super_block *sb, sector_t block) { (void)sb; (void)block; }
void __brelse(struct buffer_head *bh)
{
    if (!bh->b_cached) return; /* a folio's own buffer */
    struct exfat_port *p = bh->b_bdev->port;
    if (bh->b_count.counter <= 0) { WARN_ON(1); return; }
    if (--bh->b_count.counter) return;
    if (buffer_dirty(bh) && bh_write(p, bh)) { bh_drop(p, bh); return; } /* the error stays in io_error */
    list_add_tail(&bh->b_lru, &p->released);
    if (++p->released_count > RELEASED_MAX)
        bh_forget_released(p, list_first_entry(&p->released, struct buffer_head, b_lru));
}
/* The bytes no longer match the shared cache: never kept. */
void __bforget(struct buffer_head *bh)
{
    clear_buffer_dirty(bh);
    if (!bh->b_cached) return;
    struct exfat_port *p = bh->b_bdev->port;
    if (bh->b_count.counter <= 0) { WARN_ON(1); return; }
    if (!--bh->b_count.counter) bh_drop(p, bh);
}
void mark_buffer_dirty(struct buffer_head *bh) { set_buffer_dirty(bh); }
int sync_dirty_buffer(struct buffer_head *bh)
{
    if (!bh->b_cached || !buffer_dirty(bh)) return 0;
    return bh_write(bh->b_bdev->port, bh);
}
void write_dirty_buffer(struct buffer_head *bh, blk_opf_t op_flags) { (void)op_flags; sync_dirty_buffer(bh); }
/* REQ_PREFLUSH: everything written before is stable first; REQ_FUA: this
 * buffer is stable on return (exfat_set_vol_flags, the VolumeDirty bit). */
int __sync_dirty_buffer(struct buffer_head *bh, blk_opf_t op_flags)
{
    struct exfat_port *p = bh->b_bdev->port; int e = 0;
    if ((op_flags & REQ_PREFLUSH) && p->writable && (e = exfat_platform_flush(p->host))) { note_error(p, e); return -EIO; }
    if ((e = sync_dirty_buffer(bh))) return e;
    if ((op_flags & REQ_FUA) && p->writable && (e = exfat_platform_flush(p->host))) { note_error(p, e); return -EIO; }
    return 0;
}
int bh_read(struct buffer_head *bh, blk_opf_t op_flags)
{
    (void)op_flags;
    if (buffer_uptodate(bh)) return 1;
    struct exfat_port *p = bh->b_bdev->port;
    unsigned blocks = (unsigned)(bh->b_size >> p->sb.s_blocksize_bits);
    if (block_io(p, false, bh->b_blocknr, blocks ? blocks : 1, bh->b_data, false)) return -EIO;
    set_buffer_uptodate(bh);
    return 0;
}
void map_bh(struct buffer_head *bh, struct super_block *sb, sector_t block)
{
    set_buffer_mapped(bh); bh->b_bdev = sb->s_bdev; bh->b_blocknr = block; bh->b_size = sb->s_blocksize;
}
int sb_set_blocksize(struct super_block *sb, int size)
{
    struct exfat_port *p = port_of(sb);
    if (size < 512 || size > 4096 || !is_power_of_2((unsigned long)size)) return 0;
    if (size < (int)bdev_logical_block_size(sb->s_bdev)) return 0;
    released_free(p);
    if (p->bh_live) { printk(KERN_ERR "exFAT-fs: block size change with %u live buffers", p->bh_live); return 0; }
    sb->s_blocksize = (unsigned long)size;
    sb->s_blocksize_bits = (unsigned char)__builtin_ctz((unsigned)size);
    p->spb_shift = sb->s_blocksize_bits - SECTOR_SHIFT;
    bh_geometry(p);
    return size;
}
int sb_min_blocksize(struct super_block *sb, int size)
{
    int minsize = (int)bdev_logical_block_size(sb->s_bdev);
    return sb_set_blocksize(sb, size < minsize ? minsize : size);
}
static int flush_buffers(struct exfat_port *p)
{
    int first = 0;
    for (unsigned i = 0; i < BH_HASH; i++) {
        struct buffer_head *bh;
        hlist_for_each_entry(bh, &p->bh_hash[i], b_hash)
            if (buffer_dirty(bh)) { int e = bh_write(p, bh); if (e && !first) first = e; }
    }
    return first;
}
int sync_blockdev_nowait(struct block_device *b) { return flush_buffers(b->port); }
int sync_blockdev(struct block_device *b)
{
    struct exfat_port *p = b->port;
    int e = flush_buffers(p);
    if (p->writable) { int f = exfat_platform_flush(p->host); if (f) { note_error(p, f); if (!e) e = -EIO; } }
    return e;
}
int sync_blockdev_range(struct block_device *b, loff_t lstart, loff_t lend) { (void)lstart; (void)lend; return sync_blockdev(b); }
int blkdev_issue_flush(struct block_device *b)
{
    struct exfat_port *p = b->port;
    int e = p->writable ? exfat_platform_flush(p->host) : 0;
    note_error(p, e);
    return e ? -EIO : 0;
}

/* ---- temporary folios (mm/filemap.c, fs/buffer.c, fs/mpage.c) ----------- */
/* Zero-filled on every use, so a folio never carries stale bytes (Linux
 * v6.12.118 zeroes new buffers and post-EOF bytes itself: stable commits
 * "exfat: fix the new buffer was not zeroed before writing" and "exfat: zero
 * out post-EOF page cache on file extension"; the port keeps zeroing). */
static struct folio *folio_take(struct exfat_port *p, unsigned slot, pgoff_t index, struct address_space *mapping)
{
    struct folio *f = &p->folios[slot];
    f->data = p->arena + (size_t)slot * PAGE_SIZE;
    memset(f->data, 0, PAGE_SIZE);
    f->index = index; f->mapping = mapping; f->flags = 0; f->nr_bhs = 0;
    return f;
}
/* fs/buffer.c folio_create_buffers (create_empty_buffers): one buffer per
 * block, linked through b_this_page; folio_buffers() then finds them. */
static void folio_create_buffers(struct folio *f, struct inode *inode)
{
    unsigned bs = 1u << inode->i_blkbits, n = (unsigned)(PAGE_SIZE / bs);
    for (unsigned i = 0; i < n; i++) {
        struct buffer_head *bh = &f->bhs[i];
        memset(bh, 0, sizeof(*bh));
        bh->b_folio = f; bh->b_data = f->data + (size_t)i * bs; bh->b_size = bs; bh->b_bdev = inode->i_sb->s_bdev;
        bh->b_this_page = &f->bhs[(i + 1) % n];
    }
    f->nr_bhs = n;
}
/* folio_put of a written folio: its dirty buffers go to the shared cache in
 * runs of consecutive blocks (there is no page cache to keep them). */
static int folio_write_out(struct exfat_port *p, struct folio *f)
{
    int first = 0;
    for (unsigned i = 0; i < f->nr_bhs;) {
        struct buffer_head *bh = &f->bhs[i];
        if (!buffer_dirty(bh) || !buffer_mapped(bh)) { i++; continue; }
        unsigned n = 1;
        while (i + n < f->nr_bhs && buffer_dirty(&f->bhs[i + n]) && buffer_mapped(&f->bhs[i + n]) &&
               f->bhs[i + n].b_blocknr == bh->b_blocknr + n) n++;
        int e = block_io(p, true, bh->b_blocknr, n, bh->b_data, false);
        if (e && !first) first = e;
        for (unsigned k = 0; k < n; k++) {
            clear_buffer_dirty(&f->bhs[i + k]);
            /* a cluster that held directory entries earlier in the operation */
            struct buffer_head *old = bh_find(p, bh->b_blocknr + k);
            if (old && !old->b_count.counter) bh_forget_released(p, old);
            else if (old) WARN_ON(1);
        }
        i += n;
    }
    return first;
}
void folio_zero_new_buffers(struct folio *folio, size_t from, size_t to)
{
    size_t block_start = 0;
    for (unsigned i = 0; i < folio->nr_bhs; i++) {
        struct buffer_head *bh = &folio->bhs[i];
        size_t block_end = block_start + bh->b_size;
        if (buffer_new(bh) && block_end > from && block_start < to) {
            if (!folio_test_uptodate(folio)) {
                folio_zero_segment(folio, max(from, block_start), min(to, block_end));
                set_buffer_uptodate(bh);
            }
            clear_buffer_new(bh);
            mark_buffer_dirty(bh);
        }
        block_start = block_end;
    }
}
/* fs/buffer.c __block_write_begin_int + block_write_begin. */
int block_write_begin(struct address_space *mapping, loff_t pos, unsigned len, struct folio **foliop, get_block_t *get_block)
{
    struct inode *inode = mapping->host;
    struct exfat_port *p = port_of(inode->i_sb);
    struct folio *f = folio_take(p, 0, (pgoff_t)(pos >> PAGE_SHIFT), mapping);
    folio_create_buffers(f, inode);
    unsigned bs = 1u << inode->i_blkbits, from = (unsigned)(pos & (PAGE_SIZE - 1)), to = from + len;
    sector_t block = (sector_t)f->index << (PAGE_SHIFT - inode->i_blkbits);
    int err = 0;
    for (unsigned i = 0, block_start = 0; i < f->nr_bhs; i++, block++, block_start += bs) {
        struct buffer_head *bh = &f->bhs[i];
        unsigned block_end = block_start + bs;
        if (block_end <= from || block_start >= to) continue;
        clear_buffer_new(bh);
        if (!buffer_mapped(bh)) {
            err = get_block(inode, block, bh, 1);
            if (err) break;
            if (buffer_new(bh)) {
                if (block_end > to || block_start < from) folio_zero_segments(f, to, block_end, block_start, from);
                continue;
            }
        }
        if (!buffer_uptodate(bh) && !buffer_delay(bh) && !buffer_unwritten(bh) && (block_start < from || block_end > to)) {
            if (bh_read(bh, 0) < 0) { err = -EIO; break; }
        }
    }
    if (err) { folio_zero_new_buffers(f, from, to); return err; }
    *foliop = f;
    return 0;
}
/* fs/buffer.c block_write_end + __block_commit_write + generic_write_end;
 * the commit writes the folio out (a device error returns -EIO and leaves
 * i_size alone, so exfat_write_failed trims the allocation). */
int generic_write_end(struct file *file, struct address_space *mapping, loff_t pos, unsigned len, unsigned copied,
                      struct folio *folio, void *fsdata)
{
    (void)file; (void)fsdata;
    struct inode *inode = mapping->host;
    struct exfat_port *p = port_of(inode->i_sb);
    size_t start = (size_t)(pos - folio_pos(folio));
    if (copied < len) {
        if (!folio_test_uptodate(folio)) copied = 0;
        folio_zero_new_buffers(folio, start + copied, start + len);
    }
    size_t block_start = 0, from = start, to = start + copied;
    bool partial = false;
    for (unsigned i = 0; i < folio->nr_bhs; i++) {
        struct buffer_head *bh = &folio->bhs[i];
        size_t block_end = block_start + bh->b_size;
        if (block_end <= from || block_start >= to) { if (!buffer_uptodate(bh)) partial = true; }
        else { set_buffer_uptodate(bh); mark_buffer_dirty(bh); }
        clear_buffer_new(bh);
        block_start = block_end;
    }
    if (!partial) folio_mark_uptodate(folio);
    if (folio_write_out(p, folio)) return -EIO;
    if (pos + copied > inode->i_size) { i_size_write(inode, pos + copied); mark_inode_dirty(inode); }
    return (int)copied;
}
/* fs/buffer.c block_truncate_page: zero the tail of the block holding from. */
int block_truncate_page(struct address_space *mapping, loff_t from, get_block_t *get_block)
{
    struct inode *inode = mapping->host;
    struct exfat_port *p = port_of(inode->i_sb);
    unsigned bs = 1u << inode->i_blkbits, offset = (unsigned)(from & (PAGE_SIZE - 1)), length = offset & (bs - 1);
    if (!length) return 0;
    length = bs - length;
    struct folio *f = folio_take(p, 0, (pgoff_t)(from >> PAGE_SHIFT), mapping);
    folio_create_buffers(f, inode);
    struct buffer_head *bh = &f->bhs[offset >> inode->i_blkbits];
    int err = get_block(inode, (sector_t)(from >> inode->i_blkbits), bh, 0);
    if (err || !buffer_mapped(bh)) return err; /* a hole: nothing to do */
    if (!buffer_uptodate(bh) && !buffer_delay(bh) && !buffer_unwritten(bh)) {
        err = bh_read(bh, 0);
        if (err < 0) return err;
    }
    folio_zero_range(f, offset, length);
    mark_buffer_dirty(bh);
    return folio_write_out(p, f) ? -EIO : 0;
}
sector_t generic_block_bmap(struct address_space *mapping, sector_t block, get_block_t *get_block)
{
    struct inode *inode = mapping->host;
    struct buffer_head tmp = { 0 };
    tmp.b_size = 1u << inode->i_blkbits;
    get_block(inode, block, &tmp, 0);
    return buffer_mapped(&tmp) ? tmp.b_blocknr : 0;
}
/* fs/mpage.c, block by block (as block_read_full_folio): mapped blocks are
 * read in runs; a block get_block filled itself (exfat's partially valid
 * block) stays; holes and blocks past EOF are zero. */
static int read_run(struct exfat_port *p, sector_t phys, unsigned n, char *dst)
{
    return n ? block_io(p, false, phys, n, dst, false) : 0;
}
/* fs/buffer.c block_read_full_folio (Linux v6.12.118): the folio gets its
 * buffers, get_block maps each unmapped one (exfat_get_block reads and
 * zero-fills a partially valid block itself through the folio's buffer),
 * holes and blocks past EOF are zeroed, the rest are read. */
static int block_read_full_folio(struct folio *folio, get_block_t *get_block)
{
    struct inode *inode = folio->mapping->host;
    unsigned bs = 1u << inode->i_blkbits;
    sector_t block = (sector_t)folio->index << (PAGE_SHIFT - inode->i_blkbits);
    sector_t last = (sector_t)((i_size_read(inode) + bs - 1) >> inode->i_blkbits);
    bool page_error = false;
    memset(folio->data, 0, PAGE_SIZE);
    folio_create_buffers(folio, inode);
    for (unsigned i = 0; i < folio->nr_bhs; i++, block++) {
        struct buffer_head *bh = &folio->bhs[i];
        if (buffer_uptodate(bh)) continue;
        if (!buffer_mapped(bh)) {
            int err = 0;
            if (block < last) { err = get_block(inode, block, bh, 0); if (err) page_error = true; }
            if (!buffer_mapped(bh)) {
                folio_zero_range(folio, (size_t)i * bs, bs);
                if (!err) set_buffer_uptodate(bh);
                continue;
            }
            if (buffer_uptodate(bh)) continue; /* get_block read it synchronously */
        }
        if (bh_read(bh, 0) < 0) page_error = true;
    }
    if (page_error) return -EIO;
    folio_mark_uptodate(folio);
    return 0;
}
int mpage_read_folio(struct folio *folio, get_block_t *get_block)
{
    struct inode *inode = folio->mapping->host;
    struct exfat_port *p = port_of(inode->i_sb);
    unsigned bs = 1u << inode->i_blkbits, n = (unsigned)(PAGE_SIZE / bs), run = 0;
    sector_t block = (sector_t)folio->index << (PAGE_SHIFT - inode->i_blkbits), phys = 0;
    sector_t last = (sector_t)((i_size_read(inode) + bs - 1) >> inode->i_blkbits);
    char *dst = NULL;
    for (unsigned i = 0; i < n; i++, block++) {
        char *b = folio->data + (size_t)i * bs;
        struct buffer_head bh = { 0 };
        if (block < last) {
            bh.b_size = bs; bh.b_folio = folio; bh.b_data = b; bh.b_bdev = inode->i_sb->s_bdev;
            /* fs/mpage.c do_mpage_readpage: a get_block failure (exfat's
             * -EAGAIN for a partially valid block of a folio without
             * buffers, 6.12.y "exfat: fix random stack corruption after
             * get_block") is "confused": the whole folio is read again by
             * block_read_full_folio. */
            if (get_block(inode, block, &bh, 0)) return block_read_full_folio(folio, get_block);
        }
        if (buffer_mapped(&bh) && !buffer_uptodate(&bh)) {
            if (run && phys + run == bh.b_blocknr) { run++; continue; }
            if (read_run(p, phys, run, dst)) return -EIO;
            phys = bh.b_blocknr; dst = b; run = 1;
            continue;
        }
        if (read_run(p, phys, run, dst)) return -EIO;
        run = 0;
        if (!buffer_uptodate(&bh)) memset(b, 0, bs);
    }
    if (read_run(p, phys, run, dst)) return -EIO;
    folio_mark_uptodate(folio);
    return 0;
}
/* fs/mpage.c mpage_readahead over the window's contiguous folios: one
 * get_block per extent, one read per run of consecutive blocks. A folio is
 * uptodate only when all its blocks were handled; the rest fall back to
 * read_folio (as filemap_read does). */
void mpage_readahead(struct readahead_control *rac, get_block_t *get_block)
{
    struct inode *inode = rac->mapping->host;
    struct exfat_port *p = port_of(inode->i_sb);
    unsigned bits = inode->i_blkbits, bpp = 1u << (PAGE_SHIFT - bits);
    sector_t first = (sector_t)rac->_index << (PAGE_SHIFT - bits), block = first;
    sector_t end = first + (sector_t)rac->_nr_pages * bpp;
    sector_t last = (sector_t)((i_size_read(inode) + (1u << bits) - 1) >> bits);
    char *base = rac->folios[0]->data;
    if (end > last) end = last;
    while (block < end) {
        struct folio *f = rac->folios[(block - first) / bpp];
        size_t off = (size_t)(block - first) << bits;
        struct buffer_head bh = { 0 };
        bh.b_size = (size_t)(end - block) << bits; bh.b_folio = f; bh.b_data = base + off; bh.b_bdev = inode->i_sb->s_bdev;
        if (get_block(inode, block, &bh, 0)) break;
        sector_t n = bh.b_size >> bits;
        if (!n || buffer_uptodate(&bh)) n = 1;
        if (n > end - block) n = end - block;
        if (buffer_mapped(&bh) && !buffer_uptodate(&bh)) { if (read_run(p, bh.b_blocknr, (unsigned)n, base + off)) break; }
        else if (!buffer_uptodate(&bh)) memset(base + off, 0, (size_t)n << bits);
        block += n;
    }
    /* Blocks past EOF are already zero (folio_take). */
    sector_t done_pages = block >= end ? rac->_nr_pages : (block - first) / bpp;
    for (sector_t k = 0; k < done_pages; k++) folio_mark_uptodate(rac->folios[k]);
}
int mpage_writepages(struct address_space *m, struct writeback_control *wbc, get_block_t *get_block)
{ (void)m; (void)wbc; (void)get_block; return 0; } /* no dirty page cache */
ssize_t blockdev_direct_IO(struct kiocb *k, struct inode *i, struct iov_iter *it, get_block_t *g)
{ (void)k; (void)i; (void)it; (void)g; return -EINVAL; }
bool block_dirty_folio(struct address_space *m, struct folio *f) { (void)m; (void)f; return false; }
void block_invalidate_folio(struct folio *f, size_t offset, size_t length) { (void)f; (void)offset; (void)length; }
int buffer_migrate_folio(struct address_space *m, struct folio *d, struct folio *s, int mode)
{ (void)m; (void)d; (void)s; (void)mode; return -EINVAL; }

/* ---- read/write iterators (mm/filemap.c, lib/iov_iter.c) ----------------- */
void iov_iter_revert(struct iov_iter *i, size_t bytes) { i->done -= bytes; i->count += bytes; }
size_t iov_iter_zero(size_t bytes, struct iov_iter *i)
{
    if (bytes > i->count) bytes = i->count;
    memset(i->base + i->done, 0, bytes);
    i->done += bytes; i->count -= bytes;
    return bytes;
}
static size_t iter_copy_to(struct iov_iter *i, const void *src, size_t n)
{
    if (n > i->count) n = i->count;
    memcpy(i->base + i->done, src, n); i->done += n; i->count -= n;
    return n;
}
static size_t iter_copy_from(void *dst, struct iov_iter *i, size_t n)
{
    if (n > i->count) n = i->count;
    memcpy(dst, i->base + i->done, n); i->done += n; i->count -= n;
    return n;
}
ssize_t generic_file_read_iter(struct kiocb *iocb, struct iov_iter *iter)
{
    struct file *file = iocb->ki_filp;
    struct inode *inode = file_inode(file);
    struct address_space *mapping = inode->i_mapping;
    struct exfat_port *p = port_of(inode->i_sb);
    loff_t pos = iocb->ki_pos;
    ssize_t done = 0; int err = 0;
    if (!iov_iter_count(iter)) return 0;
    if (pos < 0) return -EINVAL;
    while (iov_iter_count(iter)) {
        loff_t isize = i_size_read(inode);
        if (pos >= isize) break;
        loff_t stop = pos + (loff_t)iov_iter_count(iter) < isize ? pos + (loff_t)iov_iter_count(iter) : isize;
        pgoff_t first = (pgoff_t)(pos >> PAGE_SHIFT), last = (pgoff_t)((stop - 1) >> PAGE_SHIFT);
        unsigned npages = last - first + 1 < p->arena_pages ? (unsigned)(last - first + 1) : p->arena_pages;
        for (unsigned k = 0; k < npages; k++) p->window[k] = folio_take(p, k, first + k, mapping);
        struct readahead_control rac = { file, mapping, first, npages, p->window };
        if (mapping->a_ops->readahead) mapping->a_ops->readahead(&rac);
        for (unsigned k = 0; k < npages && !err; k++)
            if (!folio_test_uptodate(p->window[k])) err = mapping->a_ops->read_folio(file, p->window[k]);
        if (err) break;
        for (unsigned k = 0; k < npages && pos < stop; k++) {
            size_t off = (size_t)(pos & (PAGE_SIZE - 1)), n = PAGE_SIZE - off;
            if ((loff_t)n > stop - pos) n = (size_t)(stop - pos);
            iter_copy_to(iter, p->window[k]->data + off, n);
            pos += (loff_t)n; done += (ssize_t)n;
        }
        exfat_platform_service();
    }
    iocb->ki_pos = pos;
    file_accessed(file);
    return done ? done : err;
}
ssize_t generic_write_checks(struct kiocb *iocb, struct iov_iter *from)
{
    struct inode *inode = file_inode(iocb->ki_filp);
    if (!iov_iter_count(from)) return 0;
    if (iocb->ki_flags & IOCB_APPEND) iocb->ki_pos = i_size_read(inode);
    loff_t max_size = inode->i_sb->s_maxbytes;
    if (iocb->ki_pos < 0) return -EINVAL;
    if (iocb->ki_pos >= max_size) return -EFBIG;
    if ((loff_t)from->count > max_size - iocb->ki_pos) from->count = (size_t)(max_size - iocb->ki_pos);
    return (ssize_t)iov_iter_count(from);
}
/* fs/inode.c file_update_time. */
static int file_update_time(struct file *file)
{
    struct inode *inode = file_inode(file);
    struct timespec64 now = current_time(inode), m = inode_get_mtime(inode), c = inode_get_ctime(inode);
    if (timespec64_equal(&m, &now) && timespec64_equal(&c, &now)) return 0;
    inode_set_ctime_to_ts(inode, now);
    inode_set_mtime_to_ts(inode, now);
    mark_inode_dirty(inode);
    return 0;
}
static ssize_t generic_perform_write(struct kiocb *iocb, struct iov_iter *i)
{
    struct file *file = iocb->ki_filp;
    struct address_space *mapping = file->f_mapping;
    const struct address_space_operations *a_ops = mapping->a_ops;
    loff_t pos = iocb->ki_pos;
    ssize_t written = 0; long status = 0;
    do {
        struct folio *folio; void *fsdata = NULL;
        size_t offset = (size_t)(pos & (PAGE_SIZE - 1)), bytes = min((size_t)(PAGE_SIZE - offset), iov_iter_count(i));
        status = a_ops->write_begin(file, mapping, pos, (unsigned)bytes, &folio, &fsdata);
        if (status < 0) break;
        size_t copied = iter_copy_from(folio->data + offset, i, bytes);
        status = a_ops->write_end(file, mapping, pos, (unsigned)bytes, (unsigned)copied, folio, fsdata);
        if (status != (long)copied) {
            iov_iter_revert(i, copied - (size_t)max(status, 0L));
            if (status < 0) break;
        }
        exfat_platform_service();
        if (!status) { status = -EIO; break; } /* kernel buffers never copy short */
        pos += status; written += status;
    } while (iov_iter_count(i));
    if (!written) return status;
    iocb->ki_pos += written;
    return written;
}
ssize_t __generic_file_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
    int e = file_update_time(iocb->ki_filp);
    if (e) return e;
    if (iocb->ki_flags & IOCB_DIRECT) return -EINVAL;
    return generic_perform_write(iocb, from);
}
int vfs_fsync_range(struct file *file, loff_t start, loff_t end, int datasync)
{ return file->f_op->fsync ? file->f_op->fsync(file, start, end, datasync) : -EINVAL; }
int __generic_file_fsync(struct file *file, loff_t start, loff_t end, int datasync)
{
    (void)start; (void)end; (void)datasync;
    return write_inode_now(file->f_mapping->host, 1);
}
loff_t generic_file_llseek(struct file *f, loff_t offset, int whence) { (void)f; (void)offset; (void)whence; return -ESPIPE; }
ssize_t generic_read_dir(struct file *f, char *b, size_t n, loff_t *pos) { (void)f; (void)b; (void)n; (void)pos; return -EISDIR; }
ssize_t filemap_splice_read(struct file *f, loff_t *pos, struct pipe_inode_info *pi, size_t len, unsigned int fl)
{ (void)f; (void)pos; (void)pi; (void)len; (void)fl; return -EINVAL; }
ssize_t iter_file_splice_write(struct pipe_inode_info *pi, struct file *f, loff_t *pos, size_t len, unsigned int fl)
{ (void)pi; (void)f; (void)pos; (void)len; (void)fl; return -EINVAL; }
vm_fault_t filemap_fault(struct vm_fault *v) { (void)v; return VM_FAULT_SIGBUS; }
vm_fault_t filemap_map_pages(struct vm_fault *v, pgoff_t s, pgoff_t e) { (void)v; (void)s; (void)e; return 0; }
vm_fault_t filemap_page_mkwrite(struct vm_fault *v) { (void)v; return VM_FAULT_SIGBUS; }

/* ---- inodes (fs/inode.c, fs/attr.c, fs/libfs.c, fs/stat.c) ---------------- */
static const struct address_space_operations empty_aops;
static const struct inode_operations empty_iops;
static const struct file_operations no_open_fops;
void inode_init_once(struct inode *inode)
{
    memset(inode, 0, sizeof(*inode));
    INIT_LIST_HEAD(&inode->i_sb_list);
    INIT_HLIST_NODE(&inode->i_hash);
}
void *alloc_inode_sb(struct super_block *sb, struct kmem_cache *cache, gfp_t gfp) { (void)sb; return kmem_cache_alloc(cache, gfp); }
struct inode *new_inode(struct super_block *sb)
{
    struct inode *inode = sb->s_op->alloc_inode(sb);
    if (!inode) return NULL;
    inode->i_sb = sb; inode->i_blkbits = sb->s_blocksize_bits; inode->i_flags = 0; inode->i_count.counter = 1;
    inode->i_op = &empty_iops; inode->i_fop = &no_open_fops; inode->i_ino = 0; inode->i_nlink = 1;
    inode->i_uid = GLOBAL_ROOT_UID; inode->i_gid = GLOBAL_ROOT_GID; inode->i_size = 0; inode->i_blocks = 0;
    inode->i_generation = 0; inode->i_state = 0; inode->i_version = 0;
    inode->i_data.host = inode; inode->i_data.a_ops = &empty_aops; inode->i_data.nrpages = 0;
    inode->i_mapping = &inode->i_data;
    list_add(&inode->i_sb_list, &sb->s_inodes);
    return inode;
}
void mark_inode_dirty(struct inode *inode) { inode->i_state |= I_DIRTY; }
int write_inode_now(struct inode *inode, int sync)
{
    if (!(inode->i_state & I_DIRTY_ALL)) return 0;
    inode->i_state &= ~(unsigned long)I_DIRTY_ALL;
    struct writeback_control wbc = { sync ? WB_SYNC_ALL : WB_SYNC_NONE, 1 };
    return inode->i_sb->s_op->write_inode ? inode->i_sb->s_op->write_inode(inode, &wbc) : 0;
}
/* No inode LRU: the last reference evicts (fs/inode.c iput_final with the
 * super block going down: a dirty linked inode is written first). */
void iput(struct inode *inode)
{
    if (!inode) return;
    if (inode->i_count.counter <= 0) { WARN_ON(1); return; }
    if (--inode->i_count.counter) return;
    const struct super_operations *op = inode->i_sb->s_op;
    if (inode->i_nlink && (inode->i_state & I_DIRTY_ALL)) {
        inode->i_state |= I_WILL_FREE;
        int e = write_inode_now(inode, 1);
        if (e) note_error(port_of(inode->i_sb), e);
        inode->i_state &= ~(unsigned long)I_WILL_FREE;
    }
    inode->i_state |= I_FREEING;
    list_del_init(&inode->i_sb_list);
    if (op->evict_inode) op->evict_inode(inode);
    else clear_inode(inode);
    if (op->free_inode) op->free_inode(inode);
}
struct inode *igrab(struct inode *inode)
{
    if (inode->i_state & (I_FREEING | I_WILL_FREE)) return NULL;
    inode->i_count.counter++;
    return inode;
}
unsigned long iunique(struct super_block *sb, unsigned long max_reserved)
{
    struct exfat_port *p = port_of(sb);
    if (p->next_ino <= max_reserved) p->next_ino = max_reserved + 1;
    return p->next_ino++;
}
void insert_inode_hash(struct inode *inode) { (void)inode; } /* lookups by i_ino are not used */
void clear_inode(struct inode *inode) { inode->i_state = I_FREEING | I_CLEAR; }
int inode_newsize_ok(const struct inode *inode, loff_t offset)
{
    if (offset < 0) return -EINVAL;
    if (inode->i_size < offset && offset > inode->i_sb->s_maxbytes) return -EFBIG;
    return 0;
}
void truncate_setsize(struct inode *inode, loff_t newsize) { i_size_write(inode, newsize); truncate_pagecache(inode, newsize); }
int setattr_prepare(struct mnt_idmap *idmap, struct dentry *dentry, struct iattr *attr)
{
    (void)idmap;
    if (attr->ia_valid & ATTR_SIZE) return inode_newsize_ok(d_inode(dentry), attr->ia_size);
    return 0; /* one owner with every capability */
}
void setattr_copy(struct mnt_idmap *idmap, struct inode *inode, const struct iattr *attr)
{
    (void)idmap;
    unsigned int v = attr->ia_valid;
    if (v & ATTR_UID) inode->i_uid = attr->ia_uid;
    if (v & ATTR_GID) inode->i_gid = attr->ia_gid;
    if (v & ATTR_ATIME) inode_set_atime_to_ts(inode, attr->ia_atime);
    if (v & ATTR_MTIME) inode_set_mtime_to_ts(inode, attr->ia_mtime);
    if (v & ATTR_CTIME) inode_set_ctime_to_ts(inode, attr->ia_ctime);
    if (v & ATTR_MODE) inode->i_mode = attr->ia_mode;
}
void generic_fillattr(struct mnt_idmap *idmap, u32 mask, struct inode *inode, struct kstat *st)
{
    (void)idmap; (void)mask;
    st->mode = inode->i_mode; st->nlink = inode->i_nlink; st->uid = inode->i_uid; st->gid = inode->i_gid;
    st->ino = inode->i_ino; st->size = inode->i_size; st->atime = inode->__i_atime; st->mtime = inode->__i_mtime;
    st->ctime = inode->__i_ctime; st->blocks = inode->i_blocks; st->blksize = 1u << inode->i_blkbits;
}
/* fs/attr.c notify_change: the time preparation before ->setattr. */
static int notify_change(struct dentry *dentry, struct iattr *attr)
{
    struct inode *inode = d_inode(dentry);
    struct timespec64 now = current_time(inode);
    attr->ia_ctime = now;
    if (!(attr->ia_valid & ATTR_ATIME_SET)) attr->ia_atime = now; else attr->ia_atime = timestamp_truncate(attr->ia_atime, inode);
    if (!(attr->ia_valid & ATTR_MTIME_SET)) attr->ia_mtime = now; else attr->ia_mtime = timestamp_truncate(attr->ia_mtime, inode);
    return inode->i_op->setattr ? inode->i_op->setattr(&nop_mnt_idmap, dentry, attr) : -EOPNOTSUPP;
}

/* ---- dentries (fs/dcache.c, fs/libfs.c) ----------------------------------- */
struct dentry *d_splice_alias(struct inode *inode, struct dentry *dentry)
{
    if (IS_ERR(inode)) return ERR_CAST(inode);
    if (inode) dentry->d_inode = inode;
    return NULL;
}
struct dentry *d_find_alias(struct inode *inode) { (void)inode; return NULL; } /* no dcache */
void d_instantiate(struct dentry *dentry, struct inode *inode) { dentry->d_inode = inode; }
struct dentry *d_make_root(struct inode *inode)
{
    if (!inode) return NULL;
    struct dentry *d = kzalloc(sizeof(*d), GFP_KERNEL);
    if (!d) { iput(inode); return NULL; }
    static const unsigned char slash[] = "/";
    d->d_flags = DCACHE_PORT_ALLOCATED; d->d_parent = d; d->d_inode = inode; d->d_sb = inode->i_sb; d->d_count = 1;
    d->d_name.name = slash; d->d_name.len = 1;
    return d;
}
struct dentry *dget(struct dentry *d) { if (d) d->d_count++; return d; }
void dput(struct dentry *d)
{
    if (!d || !(d->d_flags & DCACHE_PORT_ALLOCATED)) return; /* call-argument dentries */
    if (--d->d_count) return;
    iput(d->d_inode);
    kfree(d);
}
void simple_rename_timestamp(struct inode *old_dir, struct dentry *old_dentry, struct inode *new_dir, struct dentry *new_dentry)
{
    struct inode *newino = d_inode(new_dentry);
    inode_set_mtime_to_ts(old_dir, inode_set_ctime_current(old_dir));
    if (new_dir != old_dir) inode_set_mtime_to_ts(new_dir, inode_set_ctime_current(new_dir));
    inode_set_ctime_current(d_inode(old_dentry));
    if (newino) inode_set_ctime_current(newino);
}

/* ---- super blocks (fs/super.c, fs/sync.c, fs/fs_parser.c) ------------------ */
static struct file_system_type *registered;
int register_filesystem(struct file_system_type *fs) { if (registered) return -EBUSY; registered = fs; return 0; }
int unregister_filesystem(struct file_system_type *fs) { if (registered != fs) return -EINVAL; registered = NULL; return 0; }
int fs_parse(struct fs_context *fc, const struct fs_parameter_spec *desc, struct fs_parameter *param, struct fs_parse_result *r)
{ (void)fc; (void)desc; (void)param; (void)r; return -ENOPARAM; } /* the port passes no mount options */
#define PARAM_TYPE(name) int name(struct fs_context *fc, const struct fs_parameter_spec *s, struct fs_parameter *pa, \
                                  struct fs_parse_result *r) { (void)fc; (void)s; (void)pa; (void)r; return -EINVAL; }
PARAM_TYPE(fs_param_is_bool) PARAM_TYPE(fs_param_is_u32) PARAM_TYPE(fs_param_is_s32) PARAM_TYPE(fs_param_is_u64)
PARAM_TYPE(fs_param_is_enum) PARAM_TYPE(fs_param_is_string) PARAM_TYPE(fs_param_is_blob) PARAM_TYPE(fs_param_is_fd)
PARAM_TYPE(fs_param_is_uid) PARAM_TYPE(fs_param_is_gid)
/* fs/sync.c sync_filesystem. */
int sync_filesystem(struct super_block *sb)
{
    struct exfat_port *p = port_of(sb);
    if (sb_rdonly(sb)) return 0;
    struct inode *inode;
    list_for_each_entry(inode, &sb->s_inodes, i_sb_list)
        if (!(inode->i_state & (I_FREEING | I_WILL_FREE))) note_error(p, write_inode_now(inode, 0));
    int e = sb->s_op->sync_fs ? sb->s_op->sync_fs(sb, 0) : 0;
    if (e) return e;
    sync_blockdev_nowait(sb->s_bdev);
    list_for_each_entry(inode, &sb->s_inodes, i_sb_list)
        if (!(inode->i_state & (I_FREEING | I_WILL_FREE))) note_error(p, write_inode_now(inode, 1));
    e = sb->s_op->sync_fs ? sb->s_op->sync_fs(sb, 1) : 0;
    if (e) return e;
    return sync_blockdev(sb->s_bdev);
}
/* fs/super.c get_tree_bdev on the port's block device. */
int get_tree_bdev(struct fs_context *fc, int (*fill_super)(struct super_block *sb, struct fs_context *fc))
{
    struct exfat_port *p = fc->bdev->port;
    struct super_block *sb = &p->sb;
    sb->s_bdev = fc->bdev; sb->s_type = fc->fs_type; sb->s_flags = fc->sb_flags; sb->s_fs_info = fc->s_fs_info;
    fc->s_fs_info = NULL;
    INIT_LIST_HEAD(&sb->s_inodes);
    memcpy(sb->s_id, "exfat", 6);
    sb->s_maxbytes = MAX_LFS_FILESIZE; sb->s_time_gran = NSEC_PER_SEC;
    sb->s_time_min = (time64_t)-1 << 62; sb->s_time_max = ((time64_t)1 << 62) - 1;
    if (!sb_set_blocksize(sb, (int)bdev_logical_block_size(fc->bdev))) return -EINVAL;
    int e = fill_super(sb, fc);
    if (e) { fc->fs_type->kill_sb(sb); return e; }
    sb->s_flags |= SB_ACTIVE;
    fc->root = dget(sb->s_root);
    return 0;
}
/* fs/super.c generic_shutdown_super + kill_block_super. */
void kill_block_super(struct super_block *sb)
{
    struct exfat_port *p = port_of(sb);
    if (sb->s_root) {
        struct dentry *root = sb->s_root;
        sb->s_root = NULL;
        dput(root);
        note_error(p, sync_filesystem(sb));
        sb->s_flags &= ~SB_ACTIVE;
        if (sb->s_op->put_super) sb->s_op->put_super(sb);
        if (!list_empty(&sb->s_inodes)) printk(KERN_ERR "exFAT-fs: busy inodes after unmount");
    }
    note_error(p, sync_blockdev(sb->s_bdev));
}

/* ---- the port ------------------------------------------------------------- */
static u64 node_id(struct inode *inode)
{
    if (inode->i_ino == EXFAT_ROOT_INO) return EXFAT_PORT_ROOT_ID;
    struct exfat_inode_info *ei = EXFAT_I(inode);
    return (1ull << 63) | ((u64)(ei->dir.flags == ALLOC_NO_FAT_CHAIN) << 55) | ((u64)ei->dir.dir << 23) |
           ((u64)ei->entry & 0x7fffffu);
}
static void fill_node(struct inode *inode, struct exfat_port_node *out)
{
    memset(out, 0, sizeof(*out));
    out->id = node_id(inode);
    bool dir = S_ISDIR(inode->i_mode);
    out->size = dir ? 0 : (u64)i_size_read(inode);
    out->attr = (u8)(exfat_make_attr(inode) & (EXFAT_ATTR_READONLY | EXFAT_ATTR_HIDDEN | EXFAT_ATTR_SYSTEM |
                                               EXFAT_ATTR_ARCHIVE | EXFAT_ATTR_SUBDIR));
    if (dir) out->attr |= EXFAT_PORT_DIRECTORY;
    if (inode->i_ino != EXFAT_ROOT_INO) {
        out->create_time = ts_filetime(EXFAT_I(inode)->i_crtime);
        out->access_time = ts_filetime(inode_get_atime(inode));
        out->write_time = ts_filetime(inode_get_mtime(inode));
    }
}
/* exFAT keeps no parent links; Linux's VFS refuses a directory move into
 * its own subtree from the dcache (d_ancestor). The port remembers the
 * directories it resolved (the VFS resolves every component of both paths
 * before a rename) and walks up from the target through them. */
static void link_note(struct exfat_port *p, struct inode *inode)
{
    if (!S_ISDIR(inode->i_mode) || inode->i_ino == EXFAT_ROOT_INO) return;
    unsigned int clu = EXFAT_I(inode)->start_clu;
    if (clu == EXFAT_EOF_CLUSTER || clu == EXFAT_FREE_CLUSTER) return;
    for (unsigned i = 0; i < DIR_LINKS; i++) if (p->links[i].clu == clu) { p->links[i].id = node_id(inode); return; }
    p->links[p->next_link++ % DIR_LINKS] = (struct dir_link){ clu, node_id(inode) };
}
static void link_drop(struct exfat_port *p, unsigned int clu)
{
    for (unsigned i = 0; i < DIR_LINKS; i++) if (p->links[i].clu == clu) p->links[i].clu = 0;
}
static bool inside(struct exfat_port *p, u64 dir, unsigned int moved)
{
    unsigned int root = EXFAT_SB(&p->sb)->root_dir;
    for (unsigned depth = 0; depth < DIR_LINKS && dir != EXFAT_PORT_ROOT_ID; depth++) {
        unsigned int parent = (unsigned int)(dir >> 23);
        if (parent == moved) return true;
        if (parent == root) return false;
        unsigned i = 0;
        while (i < DIR_LINKS && p->links[i].clu != parent) i++;
        if (i == DIR_LINKS) return false; /* not resolved here: unknown */
        dir = p->links[i].id;
    }
    return false;
}
static void ids_forget(struct exfat_port *p, struct inode *inode)
{
    for (unsigned i = 0; i < ID_CACHE; i++)
        if (p->ids[i].inode == inode) { p->ids[i].inode = NULL; iput(inode); }
}
static void ids_remember(struct exfat_port *p, struct inode *inode)
{
    link_note(p, inode);
    u64 id = node_id(inode);
    if (id == EXFAT_PORT_ROOT_ID) return;
    unsigned victim = 0;
    for (unsigned i = 0; i < ID_CACHE; i++) {
        if (p->ids[i].inode && p->ids[i].id == id) { p->ids[i].age = ++p->clock; return; }
        if (!p->ids[i].inode) { victim = i; break; }
        if (p->ids[i].age < p->ids[victim].age) victim = i;
    }
    struct inode *old = p->ids[victim].inode;
    p->ids[victim].inode = igrab(inode); p->ids[victim].id = id; p->ids[victim].age = ++p->clock;
    iput(old);
}
static bool bitmap_used(struct exfat_sb_info *sbi, struct super_block *sb, unsigned int clu)
{
    unsigned int ent = CLUSTER_TO_BITMAP_ENT(clu);
    unsigned int i = BITMAP_OFFSET_SECTOR_INDEX(sb, ent);
    return i < sbi->map_sectors && test_bit_le((int)BITMAP_OFFSET_BIT_IN_SECTOR(sb, ent), sbi->vol_amap[i]->b_data);
}
/* A node id is checked before the driver walks to it: its parent cluster
 * and the cluster holding the entry are allocated, reached without a FAT
 * error (exfat_ent_get would report a stale id as volume damage and remount
 * the volume read-only). */
static int id_reachable(struct super_block *sb, unsigned int clu, bool nofat, unsigned int entry)
{
    struct exfat_sb_info *sbi = EXFAT_SB(sb);
    unsigned int steps = entry >> (sbi->cluster_size_bits - DENTRY_SIZE_BITS);
    if (!is_valid_cluster(sbi, clu) || !bitmap_used(sbi, sb, clu)) return -ENOENT;
    if (nofat) {
        if ((u64)clu + steps >= sbi->num_clusters || !bitmap_used(sbi, sb, clu + steps)) return -ENOENT;
        return 0;
    }
    while (steps--) {
        struct buffer_head *bh = sb_bread(sb, FAT_ENT_OFFSET_SECTOR(sb, clu));
        if (!bh) return -EIO;
        unsigned int next = get_unaligned_le32(bh->b_data + FAT_ENT_OFFSET_BYTE_IN_SECTOR(sb, clu));
        brelse(bh);
        if (!is_valid_cluster(sbi, next) || !bitmap_used(sbi, sb, next)) return -ENOENT;
        clu = next;
        exfat_platform_service();
    }
    return 0;
}
/* exfat_find() locates by name, then fills exfat_dir_entry from the entry
 * set; Linux exFAT has no lookup by position (no export_operations), so this
 * is that second half, unchanged, on a position. */
static int fill_info(struct super_block *sb, struct exfat_chain *dir, int entry, struct exfat_dir_entry *info)
{
    struct exfat_sb_info *sbi = EXFAT_SB(sb);
    struct exfat_entry_set_cache es;
    struct buffer_head *bh;
    struct exfat_dentry *ep = exfat_get_dentry(sb, dir, entry, &bh), *ep2;
    if (!ep) return -EIO;
    unsigned int type = exfat_get_entry_type(ep);
    brelse(bh);
    if (type != TYPE_FILE && type != TYPE_DIR) return -ENOENT;
    if (exfat_get_dentry_set(&es, sb, dir, entry, ES_ALL_ENTRIES)) return -EIO;
    ep = exfat_get_dentry_cached(&es, ES_IDX_FILE);
    ep2 = exfat_get_dentry_cached(&es, ES_IDX_STREAM);
    info->dir = *dir;
    info->entry = entry;
    info->num_subdirs = 0;
    info->type = exfat_get_entry_type(ep);
    info->attr = le16_to_cpu(ep->dentry.file.attr);
    info->valid_size = le64_to_cpu(ep2->dentry.stream.valid_size);
    info->size = le64_to_cpu(ep2->dentry.stream.size);
    if (info->size == 0) { info->flags = ALLOC_NO_FAT_CHAIN; info->start_clu = EXFAT_EOF_CLUSTER; }
    else { info->flags = ep2->dentry.stream.flags; info->start_clu = le32_to_cpu(ep2->dentry.stream.start_clu); }
    exfat_get_entry_time(sbi, &info->crtime, ep->dentry.file.create_tz, ep->dentry.file.create_time,
                         ep->dentry.file.create_date, ep->dentry.file.create_time_cs);
    exfat_get_entry_time(sbi, &info->mtime, ep->dentry.file.modify_tz, ep->dentry.file.modify_time,
                         ep->dentry.file.modify_date, ep->dentry.file.modify_time_cs);
    exfat_get_entry_time(sbi, &info->atime, ep->dentry.file.access_tz, ep->dentry.file.access_time,
                         ep->dentry.file.access_date, 0);
    exfat_put_dentry_set(&es, false);
    if (info->type == TYPE_DIR) {
        struct exfat_chain cdir;
        exfat_chain_set(&cdir, info->start_clu, EXFAT_B_TO_CLU(info->size, sbi), info->flags);
        int count = exfat_count_dir_entries(sb, &cdir);
        if (count < 0) return -EIO;
        info->num_subdirs = count + EXFAT_MIN_SUBDIR;
    }
    return 0;
}
static int port_iget(struct exfat_port *p, u64 id, struct inode **out)
{
    struct super_block *sb = &p->sb;
    *out = NULL;
    if (id == EXFAT_PORT_ROOT_ID) { *out = igrab(d_inode(p->root)); return 0; }
    if (!(id >> 63) || ((id >> 56) & 0x7f)) return -ENOENT;
    for (unsigned i = 0; i < ID_CACHE; i++)
        if (p->ids[i].inode && p->ids[i].id == id) { p->ids[i].age = ++p->clock; *out = igrab(p->ids[i].inode); return 0; }
    unsigned int clu = (unsigned int)(id >> 23), entry = (unsigned int)(id & 0x7fffffu);
    bool nofat = (id >> 55) & 1;
    loff_t i_pos = ((loff_t)clu << 32) | entry;
    struct inode *inode = exfat_iget(sb, i_pos);
    if (!inode) {
        struct exfat_sb_info *sbi = EXFAT_SB(sb);
        struct exfat_chain dir;
        struct exfat_dir_entry info;
        memset(&info, 0, sizeof(info));
        exfat_chain_set(&dir, clu, 0, nofat ? ALLOC_NO_FAT_CHAIN : ALLOC_FAT_CHAIN);
        mutex_lock(&sbi->s_lock);
        int e = id_reachable(sb, clu, nofat, entry);
        if (!e) e = fill_info(sb, &dir, (int)entry, &info);
        mutex_unlock(&sbi->s_lock);
        if (e) return e;
        inode = exfat_build_inode(sb, &info, i_pos);
        if (IS_ERR(inode)) return (int)PTR_ERR(inode);
    }
    ids_remember(p, inode);
    *out = inode;
    return 0;
}
static int op_end(struct exfat_port *p, int e, bool mutated)
{
    if (mutated) {
        struct inode *inode;
        list_for_each_entry(inode, &p->sb.s_inodes, i_sb_list)
            if ((inode->i_state & I_DIRTY_ALL) && !(inode->i_state & (I_FREEING | I_WILL_FREE)))
                note_error(p, write_inode_now(inode, 0));
        note_error(p, flush_buffers(p));
    }
    released_free(p); /* no block bytes are kept between operations */
    if (p->io_error && (!e || e == -EIO)) e = p->io_error;
    p->io_error = 0;
    return e;
}
static void call_dentry(struct dentry *d, struct dentry *parent, struct inode *inode, const char *name)
{
    memset(d, 0, sizeof(*d));
    d->d_parent = parent ? parent : d; d->d_inode = inode; d->d_sb = inode ? inode->i_sb : parent->d_sb;
    d->d_name.name = (const unsigned char *)(name ? name : "");
    d->d_name.len = name ? (u32)strlen(name) : 0;
}
/* inode_operations.lookup into a negative dentry; *out holds a reference. */
static int lookup_child(struct inode *dir, struct dentry *parent, struct dentry *child, const char *name, unsigned flags,
                        struct inode **out)
{
    call_dentry(child, parent, NULL, name);
    *out = NULL;
    if (!child->d_name.len) return -ENOENT;
    struct dentry *alias = dir->i_op->lookup(dir, child, flags);
    if (IS_ERR(alias)) return (int)PTR_ERR(alias);
    *out = alias ? alias->d_inode : child->d_inode;
    return 0;
}
bool exfat_port_read_only(struct exfat_port *p) { return !p->writable || sb_rdonly(&p->sb); }
uint32_t exfat_port_serial(struct exfat_port *p)
{
    struct buffer_head *bh = EXFAT_SB(&p->sb)->boot_bh;
    return bh ? le32_to_cpu(((struct boot_sector *)bh->b_data)->vol_serial) : 0;
}
int exfat_port_label(struct exfat_port *p, char *out, unsigned capacity)
{
    if (!capacity) return -EINVAL;
    size_t n = strlen(p->label);
    if (n >= capacity) n = capacity - 1;
    memcpy(out, p->label, n); out[n] = 0;
    return 0;
}
/* exFAT specification 7.3: the Volume Label entry (0x83) of the root, a
 * CharacterCount and up to 11 UTF-16 units. Linux v6.12.118 does not read it. */
static void read_label(struct exfat_port *p)
{
    struct super_block *sb = &p->sb;
    struct exfat_sb_info *sbi = EXFAT_SB(sb);
    struct exfat_chain clu;
    exfat_chain_set(&clu, sbi->root_dir, 0, ALLOC_FAT_CHAIN);
    mutex_lock(&sbi->s_lock);
    for (unsigned int walked = 0; clu.dir != EXFAT_EOF_CLUSTER && walked < sbi->num_clusters; walked++) {
        for (unsigned int i = 0; i < sbi->dentries_per_clu; i++) {
            struct buffer_head *bh;
            struct exfat_dentry *ep = exfat_get_dentry(sb, &clu, (int)i, &bh);
            if (!ep) goto out;
            const u8 *raw = (const u8 *)ep;
            if (raw[0] == EXFAT_UNUSED) { brelse(bh); goto out; }
            if (raw[0] == EXFAT_VOLUME) {
                wchar_t units[11]; unsigned count = raw[1] > 11 ? 11 : raw[1];
                for (unsigned k = 0; k < count; k++) units[k] = get_unaligned_le16(raw + 2 + 2 * k);
                int n = utf16s_to_utf8s(units, (int)count, UTF16_HOST_ENDIAN, (u8 *)p->label, (int)sizeof(p->label) - 1);
                p->label[n > 0 ? n : 0] = 0;
                brelse(bh);
                goto out;
            }
            brelse(bh);
        }
        if (exfat_get_next_cluster(sb, &clu.dir)) break;
    }
out:
    mutex_unlock(&sbi->s_lock);
}
unsigned exfat_port_sector_shift(const uint8_t *boot) { return ((const struct boot_sector *)boot)->sect_size_bits; }
int exfat_port_check_boot(const uint8_t *region, unsigned sector_bytes)
{
    const struct boot_sector *b = (const struct boot_sector *)region;
    if (le16_to_cpu(b->signature) != BOOT_SIGNATURE || memcmp(b->fs_name, STR_EXFAT, BOOTSEC_FS_NAME_LEN)) return -EINVAL;
    if (memchr_inv(b->must_be_zero, 0, sizeof(b->must_be_zero))) return -EINVAL; /* a FAT BPB */
    if (b->num_fats != 1 && b->num_fats != 2) return -EINVAL;
    if (b->sect_size_bits < EXFAT_MIN_SECT_SIZE_BITS || b->sect_size_bits > EXFAT_MAX_SECT_SIZE_BITS) return -EINVAL;
    if (b->sect_per_clus_bits > EXFAT_MAX_SECT_PER_CLUS_BITS(b)) return -EINVAL;
    if ((1u << b->sect_size_bits) != sector_bytes) return -EINVAL;
    u32 chksum = 0;
    for (unsigned sn = 0; sn < 11; sn++)
        chksum = exfat_calc_chksum32((void *)(region + (size_t)sn * sector_bytes), (int)sector_bytes, chksum,
                                     sn ? CS_DEFAULT : CS_BOOT_SECTOR);
    for (unsigned i = 0; i < sector_bytes; i += 4)
        if (get_unaligned_le32(region + 11u * sector_bytes + i) != chksum) return -EINVAL;
    return 0;
}
static bool module_ready;
int exfat_port_mount(void *host, uint64_t sectors, unsigned logical_block_size, bool read_only, struct exfat_port **out)
{
    *out = NULL;
    if (!module_ready) { int e = exfat_lx_module_init(); if (e) return e; module_ready = true; }
    struct exfat_port *p = kzalloc(sizeof(*p), GFP_KERNEL);
    if (!p) return -ENOMEM;
    static dev_t next_dev;
    p->host = host; p->sectors = sectors; p->writable = !read_only; p->next_ino = EXFAT_ROOT_INO + 1;
    if (logical_block_size < SECTOR_SIZE || logical_block_size > PAGE_SIZE || !is_power_of_2(logical_block_size)) {
        kfree(p); return -EINVAL;
    }
    p->bdev.bd_dev = ++next_dev; p->bdev.logical_block_size = logical_block_size; p->bdev.port = p;
    p->sb.s_bdev = &p->bdev;
    INIT_LIST_HEAD(&p->bh_pages);
    INIT_LIST_HEAD(&p->released);
    INIT_LIST_HEAD(&p->sb.s_inodes);
    p->arena_pages = RA_PAGES;
    p->arena = exfat_platform_alloc(RA_PAGES * PAGE_SIZE);
    if (!p->arena) { p->arena_pages = 1; p->arena = exfat_platform_page(); }
    if (!p->arena) { kfree(p); return -ENOMEM; }
    p->fc.fs_type = registered; p->fc.purpose = FS_CONTEXT_FOR_MOUNT;
    p->fc.sb_flags = read_only ? SB_RDONLY : 0; p->fc.bdev = &p->bdev;
    int e = registered->init_fs_context(&p->fc);
    if (!e) {
        e = p->fc.ops->get_tree(&p->fc);
        if (p->fc.ops->free) p->fc.ops->free(&p->fc);
    }
    if (!e) {
        p->root = p->fc.root;
        read_label(p);
        e = op_end(p, 0, false);
        if (e) { p->root = NULL; dput(p->fc.root); p->sb.s_type->kill_sb(&p->sb); }
    }
    if (e) {
        released_free(p);
        if (p->bh_live) printk(KERN_ERR "exFAT-fs: %u buffers left after a failed mount", p->bh_live);
        if (p->arena_pages == 1) exfat_platform_page_free(p->arena); else exfat_platform_free(p->arena, RA_PAGES * PAGE_SIZE);
        kfree(p);
        return e;
    }
    *out = p;
    return 0;
}
void exfat_port_unmount(struct exfat_port *p)
{
    if (!p) return;
    for (unsigned i = 0; i < ID_CACHE; i++) { struct inode *inode = p->ids[i].inode; p->ids[i].inode = NULL; iput(inode); }
    dput(p->root); p->root = NULL;
    p->sb.s_type->kill_sb(&p->sb);
    released_free(p);
    if (p->bh_live) printk(KERN_ERR "exFAT-fs: %u buffers leaked at unmount", p->bh_live);
    if (p->arena_pages == 1) exfat_platform_page_free(p->arena); else exfat_platform_free(p->arena, RA_PAGES * PAGE_SIZE);
    kfree(p);
}
int exfat_port_root(struct exfat_port *p, struct exfat_port_node *out) { fill_node(d_inode(p->root), out); return 0; }
int exfat_port_metadata(struct exfat_port *p, uint64_t id, struct exfat_port_node *out)
{
    struct inode *inode; int e = port_iget(p, id, &inode);
    if (!e) { fill_node(inode, out); iput(inode); }
    return op_end(p, e, false);
}
static int dir_inode(struct exfat_port *p, uint64_t id, struct inode **dir)
{
    int e = port_iget(p, id, dir);
    if (!e && !S_ISDIR((*dir)->i_mode)) { iput(*dir); *dir = NULL; e = -ENOTDIR; }
    return e;
}
int exfat_port_lookup(struct exfat_port *p, uint64_t dir_id, const char *name, struct exfat_port_node *out)
{
    struct inode *dir, *child = NULL; struct dentry parent, d;
    int e = dir_inode(p, dir_id, &dir);
    if (!e) {
        call_dentry(&parent, NULL, dir, NULL);
        e = lookup_child(dir, &parent, &d, name, 0, &child);
        if (!e && !child) e = -ENOENT;
        if (!e) { fill_node(child, out); ids_remember(p, child); }
        iput(child); iput(dir);
    }
    return op_end(p, e, false);
}
struct list_ctx {
    struct dir_context ctx;
    struct exfat_port *p;
    struct inode *dir;
    struct dentry *parent;
    exfat_port_emit emit;
    void *arg;
    char *name;
    int err;
};
static bool list_actor(struct dir_context *c, const char *name, int len, loff_t off, u64 ino, unsigned type)
{
    (void)off; (void)ino; (void)type;
    struct list_ctx *lc = container_of(c, struct list_ctx, ctx);
    if ((len == 1 && name[0] == '.') || (len == 2 && name[0] == '.' && name[1] == '.')) return true;
    if (len <= 0 || len >= MAX_VFSNAME_BUF_SIZE) { lc->err = lc->emit(lc->arg, NULL, NULL); return !lc->err; }
    memcpy(lc->name, name, (size_t)len); lc->name[len] = 0;
    struct inode *child; struct dentry d;
    int e = lookup_child(lc->dir, lc->parent, &d, lc->name, 0, &child);
    if (!e && !child) e = -ENOENT;
    /* A name that does not resolve back (a trailing dot, unpaired UTF-16
     * surrogates) cannot be opened: it is reported as omitted. */
    if (e == -ENOENT || e == -EINVAL || e == -ENAMETOOLONG) { lc->err = lc->emit(lc->arg, NULL, NULL); return !lc->err; }
    if (e) { lc->err = e; return false; }
    struct exfat_port_node node;
    fill_node(child, &node);
    link_note(lc->p, child);
    iput(child);
    lc->err = lc->emit(lc->arg, lc->name, &node);
    exfat_platform_service();
    return !lc->err;
}
int exfat_port_list(struct exfat_port *p, uint64_t dir_id, exfat_port_emit emit, void *arg)
{
    struct inode *dir; struct dentry parent;
    int e = dir_inode(p, dir_id, &dir);
    if (e) return op_end(p, e, false);
    call_dentry(&parent, NULL, dir, NULL);
    struct list_ctx lc = { { list_actor, 0 }, p, dir, &parent, emit, arg, kmalloc(MAX_VFSNAME_BUF_SIZE, GFP_KERNEL), 0 };
    if (!lc.name) e = -ENOMEM;
    else {
        struct file f = { { NULL, &parent }, dir, dir->i_mapping, dir->i_fop, 0, 0 };
        e = dir->i_fop->iterate_shared(&f, &lc.ctx);
        if (!e) e = lc.err;
        kfree(lc.name);
    }
    iput(dir);
    return op_end(p, e, false);
}
static void call_file(struct file *f, struct dentry *d, struct inode *inode)
{
    call_dentry(d, NULL, inode, NULL);
    memset(f, 0, sizeof(*f));
    f->f_path.dentry = d; f->f_inode = inode; f->f_mapping = inode->i_mapping; f->f_op = inode->i_fop;
}
int exfat_port_read(struct exfat_port *p, uint64_t id, uint64_t offset, void *buf, exfat_size_t n, exfat_size_t *done)
{
    struct inode *inode; *done = 0;
    int e = port_iget(p, id, &inode);
    if (!e && S_ISDIR(inode->i_mode)) e = -EISDIR;
    if (!e && offset > (u64)MAX_LFS_FILESIZE) e = -EINVAL;
    if (!e) {
        struct file f; struct dentry d; call_file(&f, &d, inode);
        struct kiocb k = { &f, (loff_t)offset, 0 };
        struct iov_iter it = { READ, buf, n, 0 };
        ssize_t r = inode->i_fop->read_iter(&k, &it);
        if (r < 0) e = (int)r; else *done = (exfat_size_t)r;
    }
    if (inode) iput(inode);
    return op_end(p, e, false);
}
int exfat_port_space(struct exfat_port *p, uint32_t *cluster_bytes, uint64_t *total, uint64_t *free_clusters)
{
    struct kstatfs st;
    memset(&st, 0, sizeof(st));
    int e = p->sb.s_op->statfs(p->root, &st);
    if (!e) { *cluster_bytes = (uint32_t)st.f_bsize; *total = st.f_blocks; *free_clusters = st.f_bfree; }
    return op_end(p, e, false);
}
/* ---- mutations ---- */
static int writable(struct exfat_port *p) { return exfat_port_read_only(p) ? -EROFS : 0; }
static int set_attr_inode(struct inode *inode, u8 attr)
{
    struct file f; struct dentry d; call_file(&f, &d, inode);
    u32 a = attr & (EXFAT_ATTR_READONLY | EXFAT_ATTR_HIDDEN | EXFAT_ATTR_SYSTEM | EXFAT_ATTR_ARCHIVE);
    return (int)inode->i_fop->unlocked_ioctl(&f, FAT_IOCTL_SET_ATTRIBUTES, (unsigned long)(uintptr_t)&a);
}
int exfat_port_create(struct exfat_port *p, uint64_t dir_id, const char *name, uint8_t attr, bool directory,
                      struct exfat_port_node *out)
{
    struct inode *dir, *child = NULL; struct dentry parent, d;
    int e = writable(p);
    if (e) return e;
    e = dir_inode(p, dir_id, &dir);
    if (e) return op_end(p, e, false);
    call_dentry(&parent, NULL, dir, NULL);
    e = lookup_child(dir, &parent, &d, name, LOOKUP_CREATE, &child);
    if (!e && child) { iput(child); child = NULL; e = -EEXIST; }
    if (!e) {
        d.d_inode = NULL;
        e = directory ? dir->i_op->mkdir(&nop_mnt_idmap, dir, &d, S_IFDIR | 0755)
                      : dir->i_op->create(&nop_mnt_idmap, dir, &d, S_IFREG | 0644, true);
        child = e ? NULL : d.d_inode;
    }
    if (!e && child) {
        u8 want = attr & (EXFAT_ATTR_READONLY | EXFAT_ATTR_HIDDEN | EXFAT_ATTR_SYSTEM | EXFAT_ATTR_ARCHIVE);
        u8 have = (u8)(exfat_make_attr(child) & (EXFAT_ATTR_READONLY | EXFAT_ATTR_HIDDEN | EXFAT_ATTR_SYSTEM | EXFAT_ATTR_ARCHIVE));
        if (want != have) e = set_attr_inode(child, want);
    }
    e = op_end(p, e, true);
    if (!e && child) { fill_node(child, out); ids_remember(p, child); }
    iput(child); iput(dir);
    return e;
}
int exfat_port_write(struct exfat_port *p, uint64_t id, uint64_t offset, const void *buf, exfat_size_t n, exfat_size_t *done)
{
    struct inode *inode; *done = 0;
    int e = writable(p);
    if (e) return e;
    e = port_iget(p, id, &inode);
    if (!e && S_ISDIR(inode->i_mode)) e = -EISDIR;
    if (!e && offset > (u64)MAX_LFS_FILESIZE) e = -EFBIG;
    if (!e && n) {
        struct file f; struct dentry d; call_file(&f, &d, inode);
        struct kiocb k = { &f, (loff_t)offset, 0 };
        struct iov_iter it = { WRITE, (char *)buf, n, 0 };
        ssize_t r = inode->i_fop->write_iter(&k, &it);
        if (r < 0) e = (int)r; else *done = (exfat_size_t)r;
        /* generic_perform_write reports the bytes written and drops the error
         * that stopped it (write(2) returns it on the next call): a volume
         * that is full; a device error replaces it in op_end. */
        if (r >= 0 && (exfat_size_t)r < n) e = -ENOSPC;
    }
    e = op_end(p, e, true);
    if (inode) iput(inode);
    return e;
}
int exfat_port_resize(struct exfat_port *p, uint64_t id, uint64_t size)
{
    struct inode *inode;
    int e = writable(p);
    if (e) return e;
    e = port_iget(p, id, &inode);
    if (!e && S_ISDIR(inode->i_mode)) e = -EISDIR;
    if (!e && size > (u64)MAX_LFS_FILESIZE) e = -EFBIG;
    if (!e) {
        /* fs/open.c do_truncate (ftruncate): ATTR_SIZE with mtime/ctime. */
        struct dentry d; call_dentry(&d, NULL, inode, NULL);
        struct iattr ia; memset(&ia, 0, sizeof(ia));
        ia.ia_valid = ATTR_SIZE | ATTR_MTIME | ATTR_CTIME; ia.ia_size = (loff_t)size;
        e = notify_change(&d, &ia);
    }
    e = op_end(p, e, true);
    if (inode) iput(inode);
    return e;
}
int exfat_port_remove(struct exfat_port *p, uint64_t dir_id, const char *name)
{
    struct inode *dir, *child = NULL; struct dentry parent, d;
    int e = writable(p);
    if (e) return e;
    e = dir_inode(p, dir_id, &dir);
    if (e) return op_end(p, e, false);
    call_dentry(&parent, NULL, dir, NULL);
    e = lookup_child(dir, &parent, &d, name, 0, &child);
    if (!e && !child) e = -ENOENT;
    if (!e && S_ISDIR(child->i_mode)) {
        unsigned int clu = EXFAT_I(child)->start_clu;
        e = dir->i_op->rmdir(dir, &d);
        if (!e) link_drop(p, clu);
    } else if (!e) e = dir->i_op->unlink(dir, &d);
    if (child) { ids_forget(p, child); iput(child); } /* an unlinked inode frees its clusters here */
    e = op_end(p, e, true);
    iput(dir);
    return e;
}
int exfat_port_rename(struct exfat_port *p, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to)
{
    struct inode *odir = NULL, *ndir = NULL, *old = NULL, *target = NULL;
    struct dentry oparent, nparent, od, nd;
    int e = writable(p);
    if (e) return e;
    e = dir_inode(p, from_dir, &odir);
    if (!e) e = dir_inode(p, to_dir, &ndir);
    if (!e) {
        call_dentry(&oparent, NULL, odir, NULL);
        call_dentry(&nparent, NULL, ndir, NULL);
        e = lookup_child(odir, &oparent, &od, from, 0, &old);
        if (!e && !old) e = -ENOENT;
    }
    if (!e) e = lookup_child(ndir, &nparent, &nd, to, LOOKUP_RENAME_TARGET, &target);
    if (!e && S_ISDIR(old->i_mode) && (old == ndir || inside(p, to_dir, EXFAT_I(old)->start_clu)))
        e = -EINVAL; /* into its own subtree (fs/namei.c lock_rename, d_ancestor) */
    if (!e && target) {
        /* The same file under another case in its own directory: Linux's
         * vfs_rename would do nothing; Windows renames, so the target dentry
         * goes in negative and exfat_rename rewrites the name entries. */
        if (target == old && odir == ndir) {
            if (!strcmp(from, to)) { iput(target); iput(old); iput(ndir); iput(odir); return op_end(p, 0, false); }
            iput(target); target = NULL; nd.d_inode = NULL;
        } else e = -EEXIST;
    }
    if (!e) e = odir->i_op->rename(&nop_mnt_idmap, odir, &od, ndir, &nd, 0);
    if (!e) link_note(p, old);
    if (old) ids_forget(p, old); /* its position (node id) may have moved */
    e = op_end(p, e, !e || e == -EIO);
    iput(target); iput(old); iput(ndir); iput(odir);
    return e;
}
int exfat_port_set_attr(struct exfat_port *p, uint64_t id, uint8_t attr)
{
    struct inode *inode;
    int e = writable(p);
    if (e) return e;
    e = port_iget(p, id, &inode);
    if (!e) e = set_attr_inode(inode, attr);
    e = op_end(p, e, true);
    if (inode) iput(inode);
    return e;
}
int exfat_port_set_times(struct exfat_port *p, uint64_t id, uint64_t create, uint64_t access, uint64_t write)
{
    struct inode *inode;
    int e = writable(p);
    if (e) return e;
    e = port_iget(p, id, &inode);
    if (!e && (access || write)) {
        /* fs/utimes.c vfs_utimes with explicit times. */
        struct dentry d; call_dentry(&d, NULL, inode, NULL);
        struct iattr ia; memset(&ia, 0, sizeof(ia));
        ia.ia_valid = ATTR_CTIME | ATTR_TIMES_SET;
        if (access) { ia.ia_valid |= ATTR_ATIME | ATTR_ATIME_SET; ia.ia_atime = filetime_ts(access); }
        if (write) { ia.ia_valid |= ATTR_MTIME | ATTR_MTIME_SET; ia.ia_mtime = filetime_ts(write); }
        e = notify_change(&d, &ia);
    }
    if (!e && create && inode->i_ino != EXFAT_ROOT_INO) {
        /* No Linux interface sets a birth time: the driver's own field. */
        EXFAT_I(inode)->i_crtime = timestamp_truncate(filetime_ts(create), inode);
        mark_inode_dirty(inode);
    }
    e = op_end(p, e, true);
    if (inode) iput(inode);
    return e;
}
int exfat_port_sync(struct exfat_port *p)
{
    if (exfat_port_read_only(p)) return 0;
    int e = sync_filesystem(&p->sb);
    return op_end(p, e, false);
}
