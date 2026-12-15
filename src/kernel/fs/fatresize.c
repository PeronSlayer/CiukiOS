/* fx-diskresize: CiukiOS glue around GNU parted 3.6's FAT resizer
 * (the independent GPL-3 utility apps/fatresz).
 * Block I/O on the whole-disk device, the write classification that keeps
 * the old file system intact until the commit, the redo journal and its
 * replay, the partition-table entry, progress and cancellation. See
 * fatresize.h and docs/validation/fx-diskresize.md for the ordering.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fatresize.h"
#include "resize_program.h"
#include "fatview.h"
#include "fs_port.h"

#define CHUNK 128u                    /* sectors per device call and per held extent */
#define ECANCELED_FR (-VFS_ECANCELLED)
#define LBA28 0x10000000ull

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }

/* CRC-32/IEEE (reflected 0xEDB88320), incremental: crc = crc32_step(~0, ..)
 * per chunk, final value ~crc. The loader's cv_crc is the same polynomial. */
static uint32_t crc32_step(uint32_t crc, const uint8_t *p, size_t n)
{
    while (n--) {
        crc ^= *p++;
        for (unsigned b = 0; b < 8; b++) crc = crc & 1 ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
    }
    return crc;
}

/* ---- header (disk LBA 2047) -------------------------------------------- */
enum {
    H_MAGIC = 0, H_VERSION = 4, H_STATE = 8, H_CRC = 12, H_DISK = 16, H_TABLE = 24, H_SLOT = 28,
    H_OLD_ENTRY = 32, H_NEW_ENTRY = 48, H_OLD_START = 64, H_OLD_COUNT = 72, H_NEW_START = 80,
    H_NEW_COUNT = 88, H_RECORDS = 96, H_RECORD_SECTORS = 100, H_JOURNAL_SECTORS = 104,
    H_JOURNAL_CRC = 108, H_RUN_COUNT = 112, H_ERROR = 116, H_RUNS = 120
};
_Static_assert(H_RUNS + FATRESIZE_RUNS * 8 <= 512, "resize header fits one sector");
#define RECORD_BYTES 16u              /* target u32, count u32, offset u32, zero u32 */

struct run { uint32_t lba, count; };
struct header {
    uint32_t state, table_lba, slot, records, record_sectors, journal_sectors, journal_crc, run_count;
    int32_t error;
    uint64_t disk_sectors, old_start, old_count, new_start, new_count;
    uint8_t old_entry[16], new_entry[16];
    struct run runs[FATRESIZE_RUNS];
};
static void header_encode(const struct header *h, uint8_t *b)
{
    memset(b, 0, 512);
    wr32(b + H_MAGIC, FATRESIZE_MAGIC); wr32(b + H_VERSION, FATRESIZE_VERSION); wr32(b + H_STATE, h->state);
    wr64(b + H_DISK, h->disk_sectors); wr32(b + H_TABLE, h->table_lba); wr32(b + H_SLOT, h->slot);
    memcpy(b + H_OLD_ENTRY, h->old_entry, 16); memcpy(b + H_NEW_ENTRY, h->new_entry, 16);
    wr64(b + H_OLD_START, h->old_start); wr64(b + H_OLD_COUNT, h->old_count);
    wr64(b + H_NEW_START, h->new_start); wr64(b + H_NEW_COUNT, h->new_count);
    wr32(b + H_RECORDS, h->records); wr32(b + H_RECORD_SECTORS, h->record_sectors);
    wr32(b + H_JOURNAL_SECTORS, h->journal_sectors); wr32(b + H_JOURNAL_CRC, h->journal_crc);
    wr32(b + H_RUN_COUNT, h->run_count); wr32(b + H_ERROR, (uint32_t)h->error);
    for (unsigned i = 0; i < h->run_count && i < FATRESIZE_RUNS; i++) {
        wr32(b + H_RUNS + i * 8, h->runs[i].lba); wr32(b + H_RUNS + i * 8 + 4, h->runs[i].count);
    }
    wr32(b + H_CRC, ~crc32_step(~0u, b, 512));
}
/* 0: no header; 1: a valid header in *h; negative: damaged. */
static int header_decode(const uint8_t *b, struct header *h)
{
    bool zero = true;
    for (unsigned i = 0; i < 512; i++) if (b[i]) { zero = false; break; }
    if (zero) return 0;
    if (rd32(b + H_MAGIC) != FATRESIZE_MAGIC) return -FS_EEXIST; /* foreign data in the gap */
    uint8_t copy[512]; memcpy(copy, b, 512); wr32(copy + H_CRC, 0);
    if (rd32(b + H_VERSION) != FATRESIZE_VERSION || rd32(b + H_CRC) != ~crc32_step(~0u, copy, 512)) return -FS_EUCLEAN;
    memset(h, 0, sizeof(*h));
    h->state = rd32(b + H_STATE); h->disk_sectors = rd64(b + H_DISK);
    h->table_lba = rd32(b + H_TABLE); h->slot = rd32(b + H_SLOT);
    memcpy(h->old_entry, b + H_OLD_ENTRY, 16); memcpy(h->new_entry, b + H_NEW_ENTRY, 16);
    h->old_start = rd64(b + H_OLD_START); h->old_count = rd64(b + H_OLD_COUNT);
    h->new_start = rd64(b + H_NEW_START); h->new_count = rd64(b + H_NEW_COUNT);
    h->records = rd32(b + H_RECORDS); h->record_sectors = rd32(b + H_RECORD_SECTORS);
    h->journal_sectors = rd32(b + H_JOURNAL_SECTORS); h->journal_crc = rd32(b + H_JOURNAL_CRC);
    h->run_count = rd32(b + H_RUN_COUNT); h->error = (int32_t)rd32(b + H_ERROR);
    if (h->state < FATRESIZE_STATE_SCHEDULED || h->state > FATRESIZE_STATE_FAILED || h->slot > 3 ||
        h->run_count > FATRESIZE_RUNS) return -FS_EUCLEAN;
    uint64_t total = 0;
    for (unsigned i = 0; i < h->run_count; i++) {
        h->runs[i].lba = rd32(b + H_RUNS + i * 8); h->runs[i].count = rd32(b + H_RUNS + i * 8 + 4);
        total += h->runs[i].count;
    }
    if (h->state == FATRESIZE_STATE_COMMITTED &&
        (total != h->journal_sectors || h->record_sectors * 512ull < (uint64_t)h->records * RECORD_BYTES ||
         h->record_sectors > h->journal_sectors)) return -FS_EUCLEAN;
    return 1;
}

/* ---- device ------------------------------------------------------------- */
static int dev_read(struct blkdev *d, uint64_t lba, uint32_t count, void *buf)
{
    uint8_t *p = buf;
    while (count) {
        uint32_t n = count < CHUNK ? count : CHUNK;
        if (lba + n > d->capacity) return -FS_EINVAL;
        int e = d->read(d, lba, n, p);
        if (e) return e < 0 ? e : -FS_EIO;
        lba += n; count -= n; p += (size_t)n * 512;
    }
    return 0;
}
static int dev_write(struct blkdev *d, uint64_t lba, uint32_t count, const void *buf)
{
    const uint8_t *p = buf;
    while (count) {
        uint32_t n = count < CHUNK ? count : CHUNK;
        if (lba + n > d->capacity) return -FS_EINVAL;
        int e = d->write(d, lba, n, p);
        if (e) return e < 0 ? e : -FS_EIO;
        lba += n; count -= n; p += (size_t)n * 512;
    }
    return 0;
}
static int dev_flush(struct blkdev *d)
{
    if (!d->flush) return -FS_EIO;
    int e = d->flush(d);
    return e ? (e < 0 ? e : -FS_EIO) : 0;
}

/* ---- the partition table ------------------------------------------------ */
struct extent { uint64_t start, count; bool logical, container; uint32_t table_lba, slot; };
#define MAX_EXTENTS 72u
struct table { struct extent e[MAX_EXTENTS]; unsigned n; uint64_t ebr[MAX_EXTENTS]; unsigned ebrs; };
static bool ext_type(uint8_t t) { return t == 0x05 || t == 0x0f || t == 0x85; }
static int table_scan(struct blkdev *d, uint8_t *sector, struct table *t)
{
    memset(t, 0, sizeof(*t));
    int e = dev_read(d, 0, 1, sector);
    if (e) return e;
    if (rd16(sector + 510) != 0xaa55) return -FS_EINVAL;
    uint64_t base = 0, end = 0;
    for (unsigned k = 0; k < 4; k++) {
        const uint8_t *p = sector + 446 + 16 * k;
        if (!p[4]) continue;
        if (t->n == MAX_EXTENTS) return -FS_EINVAL;
        t->e[t->n++] = (struct extent){ rd32(p + 8), rd32(p + 12), false, ext_type(p[4]), 0, k };
        if (ext_type(p[4])) { if (base) return -FS_EINVAL; base = rd32(p + 8); end = base + rd32(p + 12); }
    }
    for (uint64_t cur = base; base && cur;) {
        if (t->ebrs == MAX_EXTENTS || cur < base || cur >= end) return -FS_EINVAL;
        for (unsigned i = 0; i < t->ebrs; i++) if (t->ebr[i] == cur) return -FS_EINVAL;
        t->ebr[t->ebrs++] = cur;
        if ((e = dev_read(d, cur, 1, sector))) return e;
        if (rd16(sector + 510) != 0xaa55) return -FS_EINVAL;
        const uint8_t *p = sector + 446, *link = sector + 462;
        if (p[4]) {
            if (t->n == MAX_EXTENTS) return -FS_EINVAL;
            t->e[t->n++] = (struct extent){ cur + rd32(p + 8), rd32(p + 12), true, false, (uint32_t)cur, 0 };
        }
        cur = link[4] ? base + rd32(link + 8) : 0;
    }
    return 0;
}
static bool overlap(uint64_t a, uint64_t n, uint64_t b, uint64_t m) { return a < b + m && b < a + n; }

/* ---- the journalled block layer (bridge.h) ------------------------------- */
/* Kernel-owned on-disk geometry; never shared with the utility. */
struct resize_layout {
    uint32_t fat_type, cluster_sectors, cluster_count, fat_count;
    uint64_t cluster_offset, fat_offset, fat_sectors, sectors;
    uint64_t used_clusters, dir_clusters, min_sectors;
    bool clean;
};
struct held { uint64_t lba; uint32_t count; uint8_t *data; };
struct fr_io {
    struct blkdev *disk;
    uint64_t old_start, old_count, new_start, new_count;
    struct resize_layout old;
    struct held *held;
    uint32_t held_count, held_cap;
    uint64_t held_sectors;
    uint8_t *scratch;                 /* CHUNK sectors */
    const struct fatresize_services *svc;
    struct fatresize_result *res;
    unsigned band_lo, band_hi, last_percent;
    bool committed, cancel_seen;
    uint8_t *old_used, *new_used;
    size_t old_used_bytes, new_used_bytes;
    uint32_t program_peak_kib;
};

/* fx-accextend: memory the operation holds (the libparted tables, the held
 * sectors), its high-water mark and the lowest free-page count seen right
 * after a page-sized allocation: the [resize] record reports both, so a run
 * on a 512 MB machine shows how near the 60 MB FATs of a 59 GB volume came
 * to the physical memory. One utility operation at a time. */
static struct { size_t current, peak; uint32_t low_free_pages; } mem_account;
static size_t mem_pages_bytes(size_t bytes) { return bytes <= KHEAP_MAX_REQUEST ? bytes : (bytes + 4095) & ~(size_t)4095; }
void *fr_mem_alloc(size_t bytes)
{
    void *p = bytes <= KHEAP_MAX_REQUEST ? fs_alloc(bytes) : fs_contig_alloc(bytes);
    if (p) {
        mem_account.current += mem_pages_bytes(bytes);
        if (mem_account.current > mem_account.peak) mem_account.peak = mem_account.current;
        if (bytes > KHEAP_MAX_REQUEST) {
            uint32_t free_pages = fs_free_pages();
            if (free_pages < mem_account.low_free_pages) mem_account.low_free_pages = free_pages;
        }
    }
    return p;
}
void fr_mem_free(void *p, size_t bytes)
{
    if (!p) return;
    if (bytes <= KHEAP_MAX_REQUEST) fs_free(p); else fs_contig_free(p, bytes);
    mem_account.current -= mem_pages_bytes(bytes);
}
uint64_t fr_io_disk_sectors(const struct fr_io *io) { return io->disk->capacity; }
static void reason(struct fatresize_result *r, const char *text)
{
    if (r && !r->reason[0] && text) {
        size_t n = strlen(text);
        if (n >= sizeof(r->reason)) n = sizeof(r->reason) - 1;
        memcpy(r->reason, text, n); r->reason[n] = 0;
    }
}
void fr_io_exception(struct fr_io *io, int type, const char *text) { (void)type; reason(io->res, text); }
static void report(struct fr_io *io, unsigned percent, const char *phase)
{
    if (percent > 100) percent = 100;
    if (io->svc && io->svc->report && percent != io->last_percent) io->svc->report(io->svc->ctx, percent, phase);
    io->last_percent = percent;
}
void fr_io_progress(struct fr_io *io, unsigned done, unsigned total, const char *phase)
{
    if (!total) return;
    report(io, io->band_lo + (unsigned)((uint64_t)(io->band_hi - io->band_lo) * done / total), phase);
}
static bool cancelled(struct fr_io *io)
{
    if (io->committed) return false;
    if (!io->cancel_seen && io->svc && io->svc->cancelled && io->svc->cancelled(io->svc->ctx)) io->cancel_seen = true;
    return io->cancel_seen;
}

/* A sector the old file system still needs: its reserved area, FATs and
 * FAT16 root directory, or a cluster whose FAT entry is not free. Sectors
 * outside the old partition were checked unallocated before the start. */
static bool held_sector(const struct fr_io *io, uint64_t lba)
{
    if (lba < io->old_start || lba >= io->old_start + io->old_count) return false;
    uint64_t rel = lba - io->old_start;
    if (rel < io->old.cluster_offset) return true;
    uint64_t c = (rel - io->old.cluster_offset) / io->old.cluster_sectors;
    if (c >= io->old.cluster_count) return false;
    return io->old_used && (io->old_used[c / 8] >> (c % 8) & 1);
}
static bool inside_operation(const struct fr_io *io, uint64_t lba, uint32_t count)
{
    return (lba >= io->old_start && lba + count <= io->old_start + io->old_count) ||
           (lba >= io->new_start && lba + count <= io->new_start + io->new_count) ||
           (lba >= io->old_start && lba + count <= io->new_start + io->new_count && io->new_start <= io->old_start + io->old_count);
}
static struct held *held_find(struct fr_io *io, uint64_t lba)
{
    uint32_t lo = 0, hi = io->held_count;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (io->held[mid].lba + io->held[mid].count <= lba) lo = mid + 1; else hi = mid;
    }
    return lo < io->held_count ? &io->held[lo] : NULL; /* first extent ending after lba */
}
static int held_insert(struct fr_io *io, uint64_t lba, uint32_t count, const uint8_t *data)
{
    if (io->held_count == io->held_cap) {
        uint32_t cap = io->held_cap ? io->held_cap * 2 : 256;
        struct held *n = fr_mem_alloc((size_t)cap * sizeof(*n));
        if (!n) return -FS_ENOMEM;
        if (io->held) { memcpy(n, io->held, (size_t)io->held_count * sizeof(*n)); fr_mem_free(io->held, (size_t)io->held_cap * sizeof(*n)); }
        io->held = n; io->held_cap = cap;
    }
    uint8_t *copy = fr_mem_alloc((size_t)count * 512);
    if (!copy) return -FS_ENOMEM;
    memcpy(copy, data, (size_t)count * 512);
    struct held *at = held_find(io, lba);
    uint32_t index = at ? (uint32_t)(at - io->held) : io->held_count;
    memmove(io->held + index + 1, io->held + index, (size_t)(io->held_count - index) * sizeof(*at));
    io->held[index] = (struct held){ lba, count, copy };
    io->held_count++; io->held_sectors += count;
    return 0;
}
/* Store sectors [lba, lba+count) in the held set, replacing what it holds. */
static int held_put(struct fr_io *io, uint64_t lba, uint32_t count, const uint8_t *data)
{
    while (count) {
        struct held *h = held_find(io, lba);
        if (h && h->lba <= lba) {
            uint32_t n = (uint32_t)(h->lba + h->count - lba); if (n > count) n = count;
            memcpy(h->data + (lba - h->lba) * 512, data, (size_t)n * 512);
            lba += n; count -= n; data += (size_t)n * 512;
            continue;
        }
        uint64_t limit = h ? h->lba - lba : count;
        uint32_t n = count < limit ? count : (uint32_t)limit; if (n > CHUNK) n = CHUNK;
        int e = held_insert(io, lba, n, data);
        if (e) return e;
        lba += n; count -= n; data += (size_t)n * 512;
    }
    return 0;
}
static void held_patch(struct fr_io *io, uint64_t lba, uint32_t count, uint8_t *buf)
{
    for (struct held *h = held_find(io, lba); h && h < io->held + io->held_count && h->lba < lba + count; h++) {
        uint64_t a = h->lba > lba ? h->lba : lba, b = h->lba + h->count < lba + count ? h->lba + h->count : lba + count;
        memcpy(buf + (a - lba) * 512, h->data + (a - h->lba) * 512, (size_t)(b - a) * 512);
    }
}
int fr_io_read(struct fr_io *io, uint64_t lba, uint32_t count, void *buffer)
{
    if (cancelled(io)) return ECANCELED_FR;
    int e = dev_read(io->disk, lba, count, buffer);
    if (!e) held_patch(io, lba, count, buffer);
    return e;
}
int fr_io_write(struct fr_io *io, uint64_t lba, uint32_t count, const void *buffer)
{
    if (io->committed) return -FS_EINVAL;
    if (cancelled(io)) return ECANCELED_FR;
    if (!inside_operation(io, lba, count)) {
        reason(io->res, "write outside the partition being resized");
        return -FS_EINVAL;
    }
    const uint8_t *data = buffer;
    while (count) {
        bool hold = held_sector(io, lba);
        uint32_t n = 1;
        while (n < count && n < CHUNK && held_sector(io, lba + n) == hold) n++;
        int e;
        if (!hold) {
            e = dev_write(io->disk, lba, n, data);
            if (!e && io->res) io->res->direct_writes++;
        } else {
            /* Sectors the old file system uses: unchanged ones need no
             * write at all (libparted rewrites static "underlay" fragments
             * unchanged); changed ones wait for the commit. */
            e = fr_io_read(io, lba, n, io->scratch);
            for (uint32_t i = 0; !e && i < n; i++) {
                uint32_t j = i;
                while (j < n && memcmp(io->scratch + (size_t)j * 512, data + (size_t)j * 512, 512)) j++;
                if (j > i) { e = held_put(io, lba + i, j - i, data + (size_t)i * 512); i = j; }
            }
        }
        if (e) return e;
        lba += n; count -= n; data += (size_t)n * 512;
    }
    return 0;
}
/* Libparted's syncs order its own writes; only direct writes reach the
 * device before the commit, and the commit flushes before its header. */
int fr_io_sync(struct fr_io *io)
{
    if (cancelled(io)) return ECANCELED_FR;
    return dev_flush(io->disk);
}
static void held_release(struct fr_io *io)
{
    for (uint32_t i = 0; i < io->held_count; i++) fr_mem_free(io->held[i].data, (size_t)io->held[i].count * 512);
    if (io->held) fr_mem_free(io->held, (size_t)io->held_cap * sizeof(*io->held));
    io->held = NULL; io->held_count = io->held_cap = 0; io->held_sectors = 0;
}

/* ---- journal placement --------------------------------------------------- */
/* A new-file-system cluster is usable for the journal when it is free in
 * the new FAT and none of its sectors is used by the old file system. */
static bool journal_cluster(struct fr_io *io, const struct resize_layout *nl, uint32_t c)
{
    if (!io->new_used || (io->new_used[(c - 2) / 8] >> ((c - 2) % 8) & 1)) return false;
    uint64_t first = io->new_start + nl->cluster_offset + (uint64_t)(c - 2) * nl->cluster_sectors;
    for (uint64_t lba = first; lba < first + nl->cluster_sectors;) {
        if (held_sector(io, lba)) return false;
        if (lba >= io->old_start && lba < io->old_start + io->old_count &&
            lba - io->old_start >= io->old.cluster_offset) {
            /* Skip to the next old cluster: one bitmap test per old cluster. */
            uint64_t rel = lba - io->old_start - io->old.cluster_offset;
            lba = io->old_start + io->old.cluster_offset + (rel / io->old.cluster_sectors + 1) * io->old.cluster_sectors;
        } else lba++;
    }
    return true;
}
/* The journal needs `need` sectors in at most FATRESIZE_RUNS runs. First-fit
 * (the first free clusters from cluster 2) spends one run on every hole the
 * deleted files of a used volume left in front of the large free area: 46
 * holes refused a resize with 50 GB free (fx-accextend). The longest runs
 * are used instead; a single run that is long enough ends the scan at once,
 * so the common case reads no more of the FAT than first-fit did. */
struct crun { uint32_t first, count; };
static int journal_place(struct fr_io *io, const struct resize_layout *nl, uint32_t need, struct header *h)
{
    struct crun best[FATRESIZE_RUNS];
    unsigned kept = 0;
    uint64_t cs = nl->cluster_sectors, want = ((uint64_t)need + cs - 1) / cs;
    h->run_count = 0;
    for (uint32_t c = 2; c < nl->cluster_count + 2;) {
        if (!journal_cluster(io, nl, c)) { c++; continue; }
        uint32_t first = c;
        while (c < nl->cluster_count + 2 && journal_cluster(io, nl, c) && (uint64_t)(c - first) < want) c++;
        struct crun run = { first, c - first };
        if (run.count >= want) { best[0] = run; kept = 1; break; }
        /* Keep the FATRESIZE_RUNS longest, longest first. */
        unsigned at = kept;
        while (at && best[at - 1].count < run.count) at--;
        if (at >= FATRESIZE_RUNS) continue;
        if (kept < FATRESIZE_RUNS) kept++;
        for (unsigned i = kept - 1; i > at; i--) best[i] = best[i - 1];
        best[at] = run;
    }
    uint64_t found = 0;
    for (unsigned i = 0; i < kept && found < need; i++) {
        uint64_t lba = io->new_start + nl->cluster_offset + (uint64_t)(best[i].first - 2) * cs;
        uint64_t n = (uint64_t)best[i].count * cs;
        if (n > need - found) n = need - found;
        h->runs[h->run_count++] = (struct run){ (uint32_t)lba, (uint32_t)n };
        found += n;
    }
    return found < need ? -FS_ENOSPC : 0;
}
static uint64_t journal_lba(const struct header *h, uint32_t offset)
{
    for (unsigned i = 0; i < h->run_count; i++) {
        if (offset < h->runs[i].count) return (uint64_t)h->runs[i].lba + offset;
        offset -= h->runs[i].count;
    }
    return 0;
}
/* Journal sectors [offset, offset+count) as device runs. */
static int journal_io(struct blkdev *d, const struct header *h, uint32_t offset, uint32_t count, uint8_t *buf, bool write)
{
    while (count) {
        uint32_t base = 0, i = 0;
        while (i < h->run_count && offset >= base + h->runs[i].count) base += h->runs[i++].count;
        if (i == h->run_count) return -FS_EUCLEAN;
        uint32_t n = h->runs[i].count - (offset - base); if (n > count) n = count;
        uint64_t lba = journal_lba(h, offset);
        int e = write ? dev_write(d, lba, n, buf) : dev_read(d, lba, n, buf);
        if (e) return e;
        offset += n; count -= n; buf += (size_t)n * 512;
    }
    return 0;
}

/* ---- entries ------------------------------------------------------------- */
static void entry_make(uint8_t *out, const uint8_t *old, uint64_t start, uint32_t table_lba, uint64_t count)
{
    memcpy(out, old, 16);
    /* LBA-only CHS fields, as libdisk's pt_entry writes them. */
    out[1] = out[5] = 0xfe; out[2] = out[3] = out[6] = out[7] = 0xff;
    wr32(out + 8, (uint32_t)(start - table_lba)); wr32(out + 12, (uint32_t)count);
}

/* Apply: held/journal records in place, then the entry, flush, clear. */
static int apply_entry_and_clear(struct blkdev *d, const struct header *h, uint8_t *sector)
{
    int e = dev_read(d, h->table_lba, 1, sector);
    if (e) return e;
    memcpy(sector + 446 + 16 * h->slot, h->new_entry, 16);
    if ((e = dev_write(d, h->table_lba, 1, sector))) return e;
    if ((e = dev_flush(d))) return e;
    memset(sector, 0, 512);
    if ((e = dev_write(d, FATRESIZE_HEADER_LBA, 1, sector))) return e;
    return dev_flush(d);
}

/* ---- public API ------------------------------------------------------------ */
static int header_read(struct blkdev *d, uint8_t *sector, struct header *h)
{
    if (d->capacity <= FATRESIZE_HEADER_LBA) return -FS_EINVAL;
    int e = dev_read(d, FATRESIZE_HEADER_LBA, 1, sector);
    return e ? e : header_decode(sector, h);
}
int fatresize_pending(struct blkdev *disk, uint32_t *state, struct fatresize_request *req, int32_t *error)
{
    uint8_t sector[512]; struct header h;
    *state = 0;
    int e = header_read(disk, sector, &h);
    if (e <= 0) return e;
    *state = h.state;
    if (error) *error = h.error;
    if (req) *req = (struct fatresize_request){ h.table_lba, h.slot, h.old_start, h.old_count, h.new_start, h.new_count };
    return 0;
}
int fatresize_cancel(struct blkdev *disk)
{
    uint8_t sector[512]; struct header h;
    int e = header_read(disk, sector, &h);
    if (e <= 0) return e;
    if (h.state == FATRESIZE_STATE_COMMITTED) return -FS_EBUSY;
    memset(sector, 0, 512);
    if ((e = dev_write(disk, FATRESIZE_HEADER_LBA, 1, sector))) return e;
    return dev_flush(disk);
}

/* The request against the current table: the entry, its neighbours and the
 * header sector. Fills the header's request fields and entries. */
static int validate(struct blkdev *d, const struct fatresize_request *q, uint8_t *sector, struct header *h,
                    struct fatresize_result *r)
{
    struct table *t = fs_page_alloc();
    if (!t) return -FS_ENOMEM;
    _Static_assert(sizeof(struct table) <= 4096, "table scan fits a page");
    int e = table_scan(d, sector, t);
    const struct extent *self = NULL, *container = NULL;
    for (unsigned i = 0; !e && i < t->n; i++) {
        if (t->e[i].container) container = &t->e[i];
        else if (t->e[i].start == q->old_start && t->e[i].count == q->old_count) self = &t->e[i];
    }
    for (unsigned i = 0; !e && self && i < t->n; i++)
        if (&t->e[i] != self && !t->e[i].container && t->e[i].start == self->start) { reason(r, "two table entries share the extent"); e = -FS_EINVAL; }
    if (!e && !self) { reason(r, "the partition is not in the partition table"); e = -FS_ENOENT; }
    uint64_t limit = d->capacity < LBA28 ? d->capacity : LBA28;
    if (!e && (q->new_start < q->old_start || q->new_start >= q->old_start + q->old_count || !q->new_count ||
               q->new_start + q->new_count > limit || q->new_start <= FATRESIZE_HEADER_LBA ||
               (q->new_start == q->old_start && q->new_count == q->old_count))) {
        reason(r, "unsupported new extent (the start may only move right, inside the disk)");
        e = -FS_EINVAL;
    }
    for (unsigned i = 0; !e && i < t->n; i++) {
        const struct extent *x = &t->e[i];
        if (x == self) continue;
        if (x->start <= FATRESIZE_HEADER_LBA) { reason(r, "a partition starts below sector 2048"); e = -FS_EOPNOTSUPP; }
        else if (x->container ? !self->logical && overlap(q->new_start, q->new_count, x->start, x->count)
                              : overlap(q->new_start, q->new_count, x->start, x->count)) {
            reason(r, "the new extent overlaps another partition"); e = -FS_ENOSPC;
        }
    }
    if (!e && self->logical && (!container || q->new_start < container->start ||
                                q->new_start + q->new_count > container->start + container->count)) {
        reason(r, "a logical drive must stay inside its extended partition"); e = -FS_ENOSPC;
    }
    for (unsigned i = 0; !e && i < t->ebrs; i++)
        if (overlap(q->new_start, q->new_count, t->ebr[i], 1)) { reason(r, "the new extent overlaps an EBR"); e = -FS_ENOSPC; }
    /* The entry is located by its extent (unique in a valid table); the
     * caller's table_lba/slot are not trusted. */
    if (!e && (e = dev_read(d, self->table_lba, 1, sector)) == 0) {
        memset(h, 0, sizeof(*h));
        h->disk_sectors = d->capacity; h->table_lba = self->table_lba; h->slot = self->slot;
        h->old_start = q->old_start; h->old_count = q->old_count; h->new_start = q->new_start; h->new_count = q->new_count;
        memcpy(h->old_entry, sector + 446 + 16 * self->slot, 16);
        uint8_t type = h->old_entry[4];
        if (type != 0x0b && type != 0x0c && type != 0x06 && type != 0x0e && type != 0x04) {
            reason(r, "not a FAT16 or FAT32 partition"); e = -FS_EINVAL;
        }
        entry_make(h->new_entry, h->old_entry, q->new_start, self->logical ? self->table_lba : 0, q->new_count);
        /* fx-resizeowner: the boot partition's start is the installation's
         * volume identity (first LBA << 32 | serial), and its reserved area
         * (crash recorder, boot status) is not carried to a new start. */
        if (!e && !self->logical && (h->old_entry[0] & 0x80) && q->new_start != q->old_start) {
            reason(r, "the start of the boot partition cannot move"); e = -FS_EOPNOTSUPP;
        }
    }
    fs_page_free(t);
    return e;
}

/* Port note C1: a FAT32 volume keeps its reserved area, never below 32. */
static uint32_t fat32_kept_reserved(uint32_t bpb_reserved) { return bpb_reserved > 32 ? bpb_reserved : 32; }

/* fx-accextend: the smallest length libparted's fat_calc_resize_sizes() accepts for a FAT32 volume, found by
 * running the same fixed-point sizing (calc.c calc_sizes, FAT32 branch, alignment = the old cluster size) upward
 * from the arithmetic lower bound. Microsoft FAT specification 1.03 ("FAT Type Determination") makes any volume
 * below 65525 clusters FAT16, so port note C10 never computes one. Cluster sizes below 4 KiB are never produced. */
static bool fat32_sizes_ok(uint64_t length, uint32_t align, uint32_t cluster_sectors, uint32_t reserved)
{
    if (length <= (uint64_t)reserved + align) return false;
    uint64_t space = length - reserved - align, fat = 0, count = 0;
    for (int i = 0; i < 2; i++) { count = (space - (fat < space ? fat : space)) / cluster_sectors; fat = (count + 2 + 127) / 128; }
    if (space < 2 * fat) return false;
    count = (space - 2 * fat) / cluster_sectors;
    return count >= FATRESIZE_FAT32_MIN_CLUSTERS && count <= 0x0ffffff0u;
}

uint64_t fatresize_fat32_floor(uint32_t cluster_sectors, uint32_t bpb_reserved)
{
    uint32_t reserved = fat32_kept_reserved(bpb_reserved);
    if (cluster_sectors < 8 || cluster_sectors > 128) return UINT64_MAX; /* libparted refuses these volumes */
    uint64_t length = (uint64_t)FATRESIZE_FAT32_MIN_CLUSTERS * 8 + reserved;
    for (unsigned step = 0; step < (1u << 17); step++, length++)
        for (uint32_t c = cluster_sectors; c >= 8; c /= 2)
            if (fat32_sizes_ok(length, cluster_sectors, c, reserved)) return length;
    return UINT64_MAX;
}

static int view_read_old(void *, uint64_t, uint32_t, void *);
static int view_read_new(void *, uint64_t, uint32_t, void *);

/* Decode the disk format independently of the resizer, using the existing
 * Microsoft-spec FAT view. Snapshot ownership before the first write. */
static int layout_read(struct fr_io *io, bool newer, struct resize_layout *l, bool bitmap)
{
    struct fatview *v = fs_page_alloc();
    if (!v) return -FS_ENOMEM;
    int e = fatview_open(v, newer ? view_read_new : view_read_old, io);
    if (!e && v->sectors > (newer ? io->new_count : io->old_count)) e = -FS_EUCLEAN;
    uint8_t **bits = newer ? &io->new_used : &io->old_used;
    size_t *bytes = newer ? &io->new_used_bytes : &io->old_used_bytes;
    if (!e) {
        memset(l, 0, sizeof(*l));
        l->fat_type = v->type; l->cluster_sectors = v->spc; l->cluster_count = v->clusters;
        l->cluster_offset = v->data; l->fat_offset = v->reserved;
        l->fat_sectors = v->fat_sectors; l->fat_count = v->fats; l->sectors = v->sectors;
        if (bitmap) {
            *bytes = (v->clusters + 7u) / 8u;
            *bits = fr_mem_alloc(*bytes);
            if (!*bits) e = -FS_ENOMEM;
            else memset(*bits, 0, *bytes);
        }
        unsigned width = v->type == 32 ? 4 : 2, per = 512 / width;
        for (uint32_t sector = 0; !e && sector * per < v->clusters + 2; sector++) {
            e = v->read(v->ctx, v->reserved + sector, 1, v->sector);
            if (e) break;
            if (!sector) {
                uint32_t flags = width == 4 ? rd32(v->sector + 4) : rd16(v->sector + 2);
                uint32_t mask = width == 4 ? 0x0c000000u : 0xc000u;
                l->clean = (flags & mask) == mask;
            }
            for (unsigned k = 0; k < per; k++) {
                uint32_t c = sector * per + k;
                if (c < 2 || c >= v->clusters + 2) continue;
                uint32_t value = width == 4 ? rd32(v->sector + k * 4) & 0x0fffffffu : rd16(v->sector + k * 2);
                if (value) {
                    l->used_clusters++;
                    if (bitmap) (*bits)[(c - 2) / 8] |= (uint8_t)(1u << ((c - 2) % 8));
                }
            }
        }
    }
    fs_page_free(v);
    return e;
}

static int utility_io(void *ctx, struct ciuki_block_job *job, void *buffer)
{
    struct fr_io *io = ctx;
    uint32_t free_pages = fs_free_pages();
    if (free_pages < mem_account.low_free_pages) mem_account.low_free_pages = free_pages;
    switch (job->operation) {
    case CIUKI_BLOCK_JOB_READ:
        /* The program probes only the old/new partition extents. */
        if (!job->count || job->count > CIUKI_BLOCK_JOB_SECTORS || job->sector >= io->disk->capacity ||
            job->count > io->disk->capacity - job->sector || !inside_operation(io, job->sector, job->count))
            return -FS_EINVAL;
        return fr_io_read(io, job->sector, job->count, buffer);
    case CIUKI_BLOCK_JOB_WRITE:
        if (job->mode != CIUKI_BLOCK_JOB_APPLY || !job->count || job->count > CIUKI_BLOCK_JOB_SECTORS ||
            job->sector >= io->disk->capacity || job->count > io->disk->capacity - job->sector)
            return -FS_EINVAL;
        return fr_io_write(io, job->sector, job->count, buffer);
    case CIUKI_BLOCK_JOB_SYNC: return fr_io_sync(io);
    case CIUKI_BLOCK_JOB_PROGRESS:
        job->phase[sizeof(job->phase) - 1] = 0;
        if (job->percent > 100) return -FS_EINVAL;
        fr_io_progress(io, job->percent, 100, job->phase);
        return cancelled(io) ? ECANCELED_FR : 0;
    default: return -FS_EINVAL;
    }
}
static int utility(struct fr_io *io, bool query)
{
    struct ciuki_block_job job = { .version = CIUKI_BLOCK_JOB_VERSION, .size = sizeof(job),
        .mode = query ? CIUKI_BLOCK_JOB_QUERY : CIUKI_BLOCK_JOB_APPLY,
        .disk_sectors = io->disk->capacity, .old_start = io->old_start, .old_count = io->old_count,
        .new_start = io->new_start, .new_count = io->new_count };
    int e = resize_program_run(io->disk, &job, utility_io, io);
    job.reason[sizeof(job.reason) - 1] = 0;
    if (e) reason(io->res, job.reason);
    if (job.peak_kib > io->program_peak_kib) io->program_peak_kib = job.peak_kib;
    if (!e && query) {
        io->old.min_sectors = job.min_sectors;
        /* Preserve the engine's accounting (includes directory relocation). */
        io->old.used_clusters = job.used_sectors / io->old.cluster_sectors;
        io->old.dir_clusters = 0;
    }
    return e;
}
static int open_volume(struct fr_io *io, uint8_t *sector)
{
    (void)sector;
    int e = layout_read(io, false, &io->old, false);
    return e ? e : utility(io, true);
}

int fatresize_query(struct blkdev *disk, uint64_t start, uint64_t count, struct fatresize_info *out,
                    struct fatresize_result *result)
{
    struct fatresize_result scratch_result;
    struct fatresize_result *r = result ? result : &scratch_result;
    memset(r, 0, sizeof(*r)); memset(out, 0, sizeof(*out));
    struct fr_io io = { .disk = disk, .old_start = start, .old_count = count, .new_start = start, .new_count = count, .res = r };
    uint8_t sector[512];
    int e = open_volume(&io, sector);
    if (!e) {
        out->fat_type = io.old.fat_type;
        out->cluster_bytes = io.old.cluster_sectors * 512;
        out->min_sectors = io.old.min_sectors;
        if (io.old.fat_type == 32) {
            uint64_t floor = fatresize_fat32_floor(io.old.cluster_sectors, (uint32_t)io.old.fat_offset);
            if (out->min_sectors < floor) out->min_sectors = floor;
        }
        if (out->min_sectors > count) out->min_sectors = count;
        out->used_sectors = (io.old.used_clusters + io.old.dir_clusters) * io.old.cluster_sectors + io.old.cluster_offset;
        out->clean = io.old.clean;
        out->max_sectors = count;
    }
    r->error = e;
    return e;
}

/* ---- record services (fx-resizeowner) ----------------------------------- */
static int view_read_old(void *ctx, uint64_t sector, uint32_t count, void *buffer)
{
    struct fr_io *io = ctx;
    if (sector >= io->old_count || count > io->old_count - sector) return -FS_EINVAL;
    if (cancelled(io)) return ECANCELED_FR;
    return dev_read(io->disk, io->old_start + sector, count, buffer);
}
static int view_read_new(void *ctx, uint64_t sector, uint32_t count, void *buffer)
{
    struct fr_io *io = ctx;
    if (sector >= io->new_count || count > io->new_count - sector) return -FS_EINVAL;
    return fr_io_read(io, io->new_start + sector, count, buffer);
}
static int view_write_new(void *ctx, uint64_t sector, uint32_t count, const void *buffer)
{
    struct fr_io *io = ctx;
    if (sector >= io->new_count || count > io->new_count - sector) return -FS_EINVAL;
    return fr_io_write(io, io->new_start + sector, count, buffer);
}
static int records(struct fr_io *io, bool relocate)
{
    const struct fatresize_services *svc = io->svc;
    int (*call)(void *, const struct fatresize_view *, char *, size_t) =
        !svc ? NULL : relocate ? svc->relocate_records : svc->check_records;
    if (!call) return 0;
    struct fatresize_view view = { io, io->old_start, io->old_count, io->new_start, io->new_count, view_read_old,
                                   relocate ? view_read_new : NULL, relocate ? view_write_new : NULL };
    char text[96]; text[0] = 0;
    int e = call(svc->ctx, &view, text, sizeof(text));
    if (e && cancelled(io)) return ECANCELED_FR;
    if (e) reason(io->res, text[0] ? text : relocate ? "the drive's records could not follow the new layout"
                                                    : "the drive holds records that cannot follow a resize");
    return e > 0 ? -FS_EIO : e;
}

static int commit_and_apply(struct fr_io *io, struct header *h, const struct resize_layout *nl, uint8_t *sector)
{
    struct fatresize_result *r = io->res;
    uint32_t records = io->held_count;
    uint32_t record_sectors = (uint32_t)(((uint64_t)records * RECORD_BYTES + 511) / 512);
    if (!record_sectors) record_sectors = 1;
    uint64_t need = record_sectors + io->held_sectors;
    if (need >= 0x40000000ull) return -FS_ENOSPC;
    int e = journal_place(io, nl, (uint32_t)need, h);
    if (e) { reason(r, "not enough free space for the resize journal"); return e; }
    h->records = records; h->record_sectors = record_sectors; h->journal_sectors = (uint32_t)need;
    r->records = records; r->runs = h->run_count; r->journal_sectors = (uint32_t)need;
    r->deferred_sectors = (uint32_t)io->held_sectors;
    report(io, 82, "journal");
    /* Records, then the held sectors in record order; CRC over all. */
    uint32_t crc = ~0u, offset = record_sectors;
    uint32_t at = record_sectors;     /* journal sector of record i's data: a running sum, not a rescan */
    for (uint32_t s = 0; s < record_sectors; s++) {
        memset(sector, 0, 512);
        for (uint32_t i = s * 32; i < records && i < (s + 1) * 32; i++) {
            uint8_t *p = sector + (i % 32) * RECORD_BYTES;
            wr32(p, (uint32_t)io->held[i].lba); wr32(p + 4, io->held[i].count);
            wr32(p + 8, at);
            at += io->held[i].count;
        }
        crc = crc32_step(crc, sector, 512);
        if ((e = journal_io(io->disk, h, s, 1, sector, true))) return e;
    }
    for (uint32_t i = 0; i < records; i++) {
        crc = crc32_step(crc, io->held[i].data, (size_t)io->held[i].count * 512);
        if ((e = journal_io(io->disk, h, offset, io->held[i].count, io->held[i].data, true))) return e;
        offset += io->held[i].count;
    }
    h->journal_crc = ~crc;
    if ((e = dev_flush(io->disk))) return e;
    h->state = FATRESIZE_STATE_COMMITTED;
    header_encode(h, sector);
    if ((e = dev_write(io->disk, FATRESIZE_HEADER_LBA, 1, sector))) return e;
    if ((e = dev_flush(io->disk))) return e;
    io->committed = true;                    /* the new layout is now the outcome */
    report(io, 90, "applying");
    for (uint32_t i = 0; i < records; i++)
        if ((e = dev_write(io->disk, io->held[i].lba, io->held[i].count, io->held[i].data))) return e;
    return apply_entry_and_clear(io->disk, h, sector);
}

int fatresize_run(struct blkdev *disk, const struct fatresize_request *req,
                  const struct fatresize_services *services, struct fatresize_result *result)
{
    static uint32_t operation_busy;
    struct fatresize_result scratch_result;
    struct fatresize_result *r = result ? result : &scratch_result;
    memset(r, 0, sizeof(*r));
    if (__atomic_exchange_n(&operation_busy, 1, __ATOMIC_ACQUIRE)) {
        r->error = -FS_EBUSY;
        reason(r, "another resize is running");
        return r->error;
    }
    r->ran = true;
    uint32_t started = fs_now_ms();
    mem_account.current = mem_account.peak = 0;
    mem_account.low_free_pages = fs_free_pages();
    struct header h;
    uint8_t *sector = fs_page_alloc(); /* 512 used: a page keeps the stack small */
    struct fr_io io = { .disk = disk, .old_start = req->old_start, .old_count = req->old_count,
                        .new_start = req->new_start, .new_count = req->new_count, .svc = services, .res = r,
                        .last_percent = 101 };
    io.scratch = fr_mem_alloc(CHUNK * 512);
    int e = !sector || !io.scratch ? -FS_ENOMEM : 0;
    if (!e && !blkdev_durable(disk)) { reason(r, "the disk has no qualified write flush"); e = -FS_EROFS; }
    if (!e) e = validate(disk, req, sector, &h, r);
    struct header existing;
    if (!e) {
        int found = header_read(disk, sector, &existing);
        if (found < 0) { reason(r, "sector 2047 holds other data"); e = found == -FS_EEXIST ? -FS_EOPNOTSUPP : found; }
        else if (found && existing.state == FATRESIZE_STATE_COMMITTED) { reason(r, "an earlier resize must be completed first"); e = -FS_EBUSY; }
    }
    report(&io, 0, "checking");
    /* fx-resizeowner: records that cannot follow refuse first (cheap, and a
     * pending redo would otherwise surface as a ScanDisk finding). */
    if (!e) e = records(&io, false);
    if (!e && services && services->precheck && services->precheck(services->ctx, disk, req->old_start, req->old_count)) {
        reason(r, "ScanDisk found errors on the drive"); e = -FS_EUCLEAN;
    }
    if (!e) e = open_volume(&io, sector);
    if (!e && !io.old.clean) { reason(r, "the drive was not shut down cleanly: run ScanDisk first"); e = -FS_EUCLEAN; }
    if (!e && io.old.sectors > req->old_count) { reason(r, "the file system is bigger than its partition"); e = -FS_EUCLEAN; }
    if (!e && io.old.fat_type == 32 &&
        req->new_count < fatresize_fat32_floor(io.old.cluster_sectors, (uint32_t)io.old.fat_offset)) {
        reason(r, "a FAT32 drive cannot shrink below 65525 clusters"); e = -FS_ENOSPC;
    }
    if (!e && req->new_count < io.old.min_sectors) { reason(r, "not enough free space to shrink the drive this much"); e = -FS_ENOSPC; }
    report(&io, 10, "moving data");
    struct resize_layout nl;
    io.band_lo = 10; io.band_hi = 78;
    if (!e) {
        e = layout_read(&io, false, &io.old, true);
        if (!e) e = utility(&io, false);
        if (!e) e = layout_read(&io, true, &nl, true);
        if (e && io.cancel_seen) e = ECANCELED_FR;
    }
    if (!e && cancelled(&io)) e = ECANCELED_FR;
    if (!e && nl.fat_type != io.old.fat_type) { reason(r, "the FAT type would change"); e = -FS_EINVAL; }
    if (!e) e = records(&io, true);
    if (!e && cancelled(&io)) e = ECANCELED_FR;
    if (!e) e = commit_and_apply(&io, &h, &nl, sector);
    if (!e) report(&io, 100, "done");
    held_release(&io);
    fr_mem_free(io.old_used, io.old_used_bytes);
    fr_mem_free(io.new_used, io.new_used_bytes);
    if (io.scratch) fr_mem_free(io.scratch, CHUNK * 512);
    if (sector) fs_page_free(sector);
    if (e == ECANCELED_FR || (e && io.cancel_seen)) { e = ECANCELED_FR; r->reason[0] = 0; }
    if (e && !r->reason[0]) reason(r, e == ECANCELED_FR ? "cancelled" : "the resize could not complete");
    r->error = e;
    r->elapsed_ms = fs_now_ms() - started;
    r->peak_kib = (uint32_t)(mem_account.peak >> 10) + io.program_peak_kib;
    r->low_free_kib = mem_account.low_free_pages << 2;
    __atomic_store_n(&operation_busy, 0, __ATOMIC_RELEASE);
    return e;
}

int fatresize_schedule(struct blkdev *disk, const struct fatresize_request *req, struct fatresize_result *result)
{
    struct fatresize_result scratch_result;
    struct fatresize_result *r = result ? result : &scratch_result;
    memset(r, 0, sizeof(*r));
    uint8_t *sector = fs_page_alloc();
    if (!sector) return -FS_ENOMEM;
    struct header h, existing;
    int e = validate(disk, req, sector, &h, r);
    if (!e) {
        int found = header_read(disk, sector, &existing);
        if (found < 0) { reason(r, "sector 2047 holds other data"); e = found == -FS_EEXIST ? -FS_EOPNOTSUPP : found; }
        else if (found && existing.state == FATRESIZE_STATE_COMMITTED) { reason(r, "an earlier resize must be completed first"); e = -FS_EBUSY; }
        /* One request per disk: another partition's waits for its start. */
        else if (found && existing.state == FATRESIZE_STATE_SCHEDULED &&
                 (existing.old_start != req->old_start || existing.old_count != req->old_count)) {
            reason(r, "another resize on this disk waits for the next start"); e = -FS_EBUSY;
        }
    }
    if (!e) {
        h.state = FATRESIZE_STATE_SCHEDULED;
        header_encode(&h, sector);
        e = dev_write(disk, FATRESIZE_HEADER_LBA, 1, sector);
        if (!e) e = dev_flush(disk);
    }
    fs_page_free(sector);
    r->error = e;
    return e;
}

/* Replay a committed journal: verify it, write every record, the entry. */
static int replay(struct blkdev *d, struct header *h, uint8_t *sector, struct fatresize_result *r)
{
    int e = dev_read(d, h->table_lba, 1, sector);
    if (e) return e;
    const uint8_t *entry = sector + 446 + 16 * h->slot;
    if (memcmp(entry, h->old_entry, 16) && memcmp(entry, h->new_entry, 16)) {
        reason(r, "the partition table changed after the resize was committed");
        return -FS_EUCLEAN;
    }
    uint8_t *buf = fr_mem_alloc(CHUNK * 512);
    if (!buf) return -FS_ENOMEM;
    uint32_t crc = ~0u;
    for (uint32_t o = 0; !e && o < h->journal_sectors;) {
        uint32_t n = h->journal_sectors - o < CHUNK ? h->journal_sectors - o : CHUNK;
        e = journal_io(d, h, o, n, buf, false);
        if (!e) crc = crc32_step(crc, buf, (size_t)n * 512);
        o += n;
    }
    if (!e && ~crc != h->journal_crc) { reason(r, "the resize journal is damaged"); e = -FS_EUCLEAN; }
    for (uint32_t i = 0; !e && i < h->records; i++) {
        uint8_t rec[512];
        if ((e = journal_io(d, h, i / 32, 1, rec, false))) break;
        const uint8_t *p = rec + (i % 32) * RECORD_BYTES;
        uint32_t target = rd32(p), count = rd32(p + 4), at = rd32(p + 8);
        bool inside = (target >= h->old_start && (uint64_t)target + count <= h->old_start + h->old_count) ||
                      (target >= h->new_start && (uint64_t)target + count <= h->new_start + h->new_count);
        if (!count || count > CHUNK || !inside || at < h->record_sectors || (uint64_t)at + count > h->journal_sectors) {
            reason(r, "the resize journal is damaged"); e = -FS_EUCLEAN; break;
        }
        if (!(e = journal_io(d, h, at, count, buf, false))) e = dev_write(d, target, count, buf);
    }
    fr_mem_free(buf, CHUNK * 512);
    if (!e) e = apply_entry_and_clear(d, h, sector);
    if (!e) r->replayed = true;
    return e;
}

int fatresize_boot(struct blkdev *disk, const struct fatresize_services *services, struct fatresize_result *result)
{
    struct fatresize_result scratch_result;
    struct fatresize_result *r = result ? result : &scratch_result;
    memset(r, 0, sizeof(*r));
    uint8_t *sector = fs_page_alloc();
    if (!sector) return -FS_ENOMEM;
    struct header h;
    int e = header_read(disk, sector, &h);
    if (e == -FS_EEXIST) e = 0; /* not ours: never touched */
    if (e > 0) {
        e = 0;
        r->state = h.state;
        if (h.state == FATRESIZE_STATE_COMMITTED) e = replay(disk, &h, sector, r);
        else if (h.state == FATRESIZE_STATE_SCHEDULED) {
            struct fatresize_request q = { h.table_lba, h.slot, h.old_start, h.old_count, h.new_start, h.new_count };
            e = fatresize_run(disk, &q, services, r);
            r->state = h.state;
            if (e) {
                /* Leave the refusal for Disk Management; the old layout stays. */
                h.state = FATRESIZE_STATE_FAILED; h.error = e;
                header_encode(&h, sector);
                if (!dev_write(disk, FATRESIZE_HEADER_LBA, 1, sector)) (void)dev_flush(disk);
            }
        }
    }
    fs_page_free(sector);
    r->error = e;
    return e;
}
