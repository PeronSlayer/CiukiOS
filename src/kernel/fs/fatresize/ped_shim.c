/* The libparted subset under GNU parted 3.6's FAT resizer
 * (third_party/parted-fatresize/libparted/fs/r): device and geometry I/O
 * through the CiukiOS resize journal (fs/fatresize.c), exceptions answered by
 * a fixed CiukiOS policy instead of an interactive handler, the progress
 * timer, the resize constraint, allocation with whole-operation cleanup, and
 * the file system probe that libparted/fs/fat/fat.c (fat_probe) provides
 * upstream. Behaviour follows parted 3.6's libparted/{device.c,geometry.c,
 * exception.c,timer.c,constraint.c,unit.c,natmath.c} for the calls used.
 *
 * Compiled with the freestanding headers of fatresize/libc in the kernel and
 * the host tests alike, together with the vendored sources.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <config.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "fat.h"
#include "../bridge.h"

/* ---- one operation at a time ------------------------------------------ */
static struct {
    struct fr_io *io;
    PedDevice dev;
    PedFileSystem *fs;
    uint8_t *old_used;
    uint32_t old_used_bytes;
    struct alloc_head *allocations;
    void *guard[5];               /* __builtin_setjmp buffer */
    bool guarded;
    unsigned fetch_depth;
    int keep_fat32;
} s;

/* Every ped_malloc block is listed so that an abandoned operation (failed
 * PED_ASSERT, exit() in fat_table_get, an error path that leaks) still
 * releases all memory: port note C2. */
struct alloc_head {
    struct alloc_head *prev, *next;
    size_t bytes;
    uint32_t magic, pad;
};
#define ALLOC_MAGIC 0x50454441u

void *ped_malloc (size_t size)
{
    size_t bytes = size + sizeof (struct alloc_head);
    if (bytes < size) return NULL;
    struct alloc_head *h = fr_mem_alloc (bytes);
    if (!h) {
        if (s.io) fr_io_exception (s.io, PED_EXCEPTION_FATAL, "Out of memory.");
        return NULL;
    }
    h->bytes = bytes; h->magic = ALLOC_MAGIC; h->pad = 0;
    h->prev = NULL; h->next = s.allocations;
    if (s.allocations) s.allocations->prev = h;
    s.allocations = h;
    return h + 1;
}
void ped_free (void *p)
{
    if (!p) return;
    struct alloc_head *h = (struct alloc_head *) p - 1;
    if (h->magic != ALLOC_MAGIC) ped_abort_operation (__FILE__, __LINE__, "free of a foreign block");
    h->magic = 0;
    if (h->prev) h->prev->next = h->next; else s.allocations = h->next;
    if (h->next) h->next->prev = h->prev;
    fr_mem_free (h, h->bytes);
}
char *ped_strdup (const char *text)
{
    size_t n = strlen (text) + 1;
    char *copy = ped_malloc (n);
    if (copy) memcpy (copy, text, n);
    return copy;
}
static void release_all (void)
{
    while (s.allocations) ped_free (s.allocations + 1);
}

_Noreturn void ped_abort_operation (const char *file, int line, const char *what)
{
    char text[96];
    const char *base = file;
    for (const char *p = file; *p; p++) if (*p == '/') base = p + 1;
    snprintf (text, sizeof (text), "internal check failed: %s:%d %s", base, line, what);
    if (s.io) fr_io_exception (s.io, PED_EXCEPTION_BUG, text);
    if (s.guarded) __builtin_longjmp (s.guard, 1);
    for (;;) {}
}
/* exit() inside the resizer (table.c fat_table_get) is built as this. */
_Noreturn void ped_abort_exit (int code)
{
    (void) code;
    ped_abort_operation ("table.c", 0, "cluster outside the file system");
}

/* ---- exceptions: the CiukiOS answers (port note C3) ---------------------- */
PedExceptionOption ped_exception_throw (PedExceptionType type, PedExceptionOption options,
                                        const char *message, ...)
{
    char text[160];
    va_list ap;
    va_start (ap, message);
    vsnprintf (text, sizeof (text), message, ap);
    va_end (ap);
    PedExceptionOption answer;
    if (options == PED_EXCEPTION_YES_NO_CANCEL)
        answer = s.keep_fat32 ? PED_EXCEPTION_YES : PED_EXCEPTION_NO; /* resize.c ask_type: keep the type */
    else if ((options & PED_EXCEPTION_FIX) && (options & PED_EXCEPTION_IGNORE))
        answer = PED_EXCEPTION_IGNORE;  /* bootsector.c CHS geometry: leave the BPB unchanged */
    else if (options & PED_EXCEPTION_CANCEL)
        answer = PED_EXCEPTION_CANCEL;  /* every other question: refuse, nothing committed */
    else
        answer = PED_EXCEPTION_UNHANDLED;
    if (!s.fetch_depth && s.io && (answer == PED_EXCEPTION_CANCEL || type >= PED_EXCEPTION_ERROR))
        fr_io_exception (s.io, (int) type, text);
    return answer;
}
void ped_exception_fetch_all (void) { s.fetch_depth++; }
void ped_exception_leave_all (void) { if (s.fetch_depth) s.fetch_depth--; }
void ped_exception_catch (void) {}

/* ---- device and geometry ------------------------------------------------- */
int ped_device_open (PedDevice *dev) { dev->open_count++; return 1; }
int ped_device_close (PedDevice *dev) { if (dev->open_count) dev->open_count--; return 1; }

int ped_geometry_init (PedGeometry *geom, const PedDevice *dev, PedSector start, PedSector length)
{
    if (length < 1 || start < 0 || start + length > dev->length) {
        ped_exception_throw (PED_EXCEPTION_ERROR, PED_EXCEPTION_CANCEL,
                             "Can't have a partition outside the disk!");
        return 0;
    }
    geom->dev = (PedDevice *) dev;
    geom->start = start;
    geom->length = length;
    geom->end = start + length - 1;
    return 1;
}
PedGeometry *ped_geometry_new (const PedDevice *dev, PedSector start, PedSector length)
{
    PedGeometry *geom = ped_malloc (sizeof (*geom));
    if (geom && !ped_geometry_init (geom, dev, start, length)) { ped_free (geom); geom = NULL; }
    return geom;
}
PedGeometry *ped_geometry_duplicate (const PedGeometry *geom)
{
    return ped_geometry_new (geom->dev, geom->start, geom->length);
}
void ped_geometry_destroy (PedGeometry *geom) { ped_free (geom); }
int ped_geometry_set_end (PedGeometry *geom, PedSector end)
{
    return ped_geometry_init (geom, geom->dev, geom->start, end - geom->start + 1);
}
int ped_geometry_test_overlap (const PedGeometry *a, const PedGeometry *b)
{
    if (a->dev != b->dev) return 0;
    if (a->start < b->start) return a->end >= b->start;
    return b->end >= a->start;
}
int ped_geometry_test_inside (const PedGeometry *a, const PedGeometry *b)
{
    return a->dev == b->dev && b->start >= a->start && b->end <= a->end;
}
int ped_geometry_test_sector_inside (const PedGeometry *geom, PedSector sect)
{
    return sect >= geom->start && sect <= geom->end;
}
static int geometry_io (const PedGeometry *geom, void *buffer, PedSector offset, PedSector count, bool write)
{
    if (offset < 0 || count < 0 || offset + count > geom->length) {
        ped_exception_throw (PED_EXCEPTION_BUG, PED_EXCEPTION_CANCEL,
                             "Access outside the partition (offset %lld, count %lld).", offset, count);
        return 0;
    }
    if (!count) return 1;
    uint64_t lba = (uint64_t) (geom->start + offset);
    int e = write ? fr_io_write (geom->dev->io, lba, (uint32_t) count, buffer)
                  : fr_io_read (geom->dev->io, lba, (uint32_t) count, buffer);
    if (e) {
        ped_exception_throw (PED_EXCEPTION_ERROR, PED_EXCEPTION_CANCEL,
                             "%s error at sector %llu (%d).", write ? "Write" : "Read",
                             (unsigned long long) lba, e);
        return 0;
    }
    return 1;
}
int ped_geometry_read (const PedGeometry *geom, void *buffer, PedSector offset, PedSector count)
{
    return geometry_io (geom, buffer, offset, count, false);
}
int ped_geometry_read_alloc (const PedGeometry *geom, void **buffer, PedSector offset, PedSector count)
{
    *buffer = ped_malloc ((size_t) count * (size_t) geom->dev->sector_size);
    if (!*buffer) return 0;
    if (ped_geometry_read (geom, *buffer, offset, count)) return 1;
    ped_free (*buffer); *buffer = NULL;
    return 0;
}
int ped_geometry_write (PedGeometry *geom, const void *buffer, PedSector offset, PedSector count)
{
    return geometry_io (geom, (void *) buffer, offset, count, true);
}
int ped_geometry_sync (PedGeometry *geom)
{
    if (fr_io_sync (geom->dev->io)) {
        ped_exception_throw (PED_EXCEPTION_ERROR, PED_EXCEPTION_CANCEL, "Flush failed.");
        return 0;
    }
    return 1;
}
PedSector ped_geometry_map (const PedGeometry *dst, const PedGeometry *src, PedSector sector)
{
    if (dst->dev != src->dev) return -1;
    PedSector result = src->start + sector - dst->start;
    if (result < 0 || result > dst->length) return -1;
    return result;
}

/* ---- constraint, timer, units, arithmetic -------------------------------- */
static const PedAlignment any = { 0, 1 };
const PedAlignment *ped_alignment_any = &any;

PedConstraint *ped_constraint_new (const PedAlignment *start_align, const PedAlignment *end_align,
                                   const PedGeometry *start_range, const PedGeometry *end_range,
                                   PedSector min_size, PedSector max_size)
{
    PedConstraint *c = ped_malloc (sizeof (*c));
    if (!c) return NULL;
    memset (c, 0, sizeof (*c));
    (void) start_align; (void) end_align; (void) start_range; (void) end_range;
    c->min_size = min_size;
    c->max_size = max_size;
    return c;
}
void ped_constraint_destroy (PedConstraint *c) { ped_free (c); }

void ped_timer_reset (PedTimer *timer)
{
    if (!timer) return;
    timer->done = 0; timer->total = 1;
    if (timer->handler) timer->handler (timer, timer->context);
}
void ped_timer_set_state_name (PedTimer *timer, const char *state_name)
{
    if (timer) timer->state_name = state_name;
}
void ped_timer_update_ratio (PedTimer *timer, long long done, long long total)
{
    if (!timer) return;
    if (total <= 0) { done = 1; total = 1; }
    if (done > total) done = total;
    /* Scaled to 1/1024ths: no floating point in the kernel (port note C5). */
    timer->done = (unsigned) (done * 1024 / total);
    timer->total = 1024;
    if (timer->handler) timer->handler (timer, timer->context);
}

char *ped_unit_format (const PedDevice *dev, PedSector sector)
{
    (void) dev;
    char *text = ped_malloc (32);
    if (text) snprintf (text, 32, "%llu MiB", (unsigned long long) ((sector + 2047) / 2048));
    return text;
}

PedSector ped_div_round_up (PedSector numerator, PedSector divisor)
{
    return (numerator + divisor - 1) / divisor;
}

int ptt_geom_clear_sectors (PedGeometry *geom, PedSector start, PedSector count)
{
    static const uint8_t zero[512];
    for (PedSector i = 0; i < count; i++)
        if (!ped_geometry_write (geom, zero, start + i, 1)) return 0;
    return ped_geometry_sync (geom);
}


/* ---- file system types and probe (libparted/fs/fat/fat.c fat_probe) ------ */
PedFileSystemType fat16_type = { NULL, "fat16" };
PedFileSystemType fat32_type = { NULL, "fat32" };

static PedGeometry *probe (PedGeometry *geom, FatType *type)
{
    PedFileSystem *fs = fat_alloc (geom);
    PedGeometry *result = NULL;
    if (!fs) return NULL;
    FatSpecific *fs_info = FAT_SPECIFIC (fs);
    if (fat_boot_sector_read (&fs_info->boot_sector, geom) &&
        fat_boot_sector_analyse (fs_info->boot_sector, fs)) {
        *type = fs_info->fat_type;
        result = ped_geometry_new (geom->dev, geom->start, fs_info->sector_count);
    }
    fat_free (fs);
    return result;
}
PedFileSystemType *ped_file_system_probe (PedGeometry *geom)
{
    FatType type;
    PedGeometry *probed = probe (geom, &type);
    if (!probed) return NULL;
    ped_geometry_destroy (probed);
    return type == FAT_TYPE_FAT32 ? &fat32_type : type == FAT_TYPE_FAT16 ? &fat16_type : NULL;
}
PedGeometry *ped_file_system_probe_specific (const PedFileSystemType *fs_type, PedGeometry *geom)
{
    FatType type;
    PedGeometry *probed = probe (geom, &type);
    if (probed && fs_type != (type == FAT_TYPE_FAT32 ? &fat32_type : &fat16_type)) {
        ped_geometry_destroy (probed);
        probed = NULL;
    }
    return probed;
}

/* ---- bridge to the CiukiOS glue ------------------------------------------ */

static void fill_layout (const PedFileSystem *fs, struct fr_layout *layout)
{
    const FatSpecific *fs_info = FAT_SPECIFIC (fs);
    memset (layout, 0, sizeof (*layout));
    layout->fat_type = fs_info->fat_type == FAT_TYPE_FAT32 ? 32 : 16;
    layout->cluster_sectors = (uint32_t) fs_info->cluster_sectors;
    layout->cluster_count = fs_info->cluster_count;
    layout->cluster_offset = (uint64_t) fs_info->cluster_offset;
    layout->fat_offset = (uint64_t) fs_info->fat_offset;
    layout->fat_sectors = (uint64_t) fs_info->fat_sectors;
    layout->fat_count = (uint32_t) fs_info->fat_table_count;
    layout->sectors = (uint64_t) fs_info->sector_count;
    layout->used_clusters = fs_info->fat->cluster_count - fs_info->fat->free_cluster_count;
    layout->dir_clusters = fs_info->total_dir_clusters;
}
static void timer_handler (PedTimer *timer, void *context)
{
    fr_io_progress (context, timer->done, timer->total, timer->state_name ? timer->state_name : "");
}
static void guard_end (void) { s.guarded = false; }

int frp_open (struct fr_io *io, uint64_t start, uint64_t count, struct fr_layout *layout)
{
    if (s.io || s.allocations) return -16; /* FS_EBUSY: one operation at a time */
    memset (&s, 0, sizeof (s));
    s.io = io;
    s.dev.sector_size = s.dev.phys_sector_size = 512;
    s.dev.length = (PedSector) fr_io_disk_sectors (io);
    s.dev.bios_geom.heads = s.dev.hw_geom.heads = 255;
    s.dev.bios_geom.sectors = s.dev.hw_geom.sectors = 63;
    s.dev.bios_geom.cylinders = s.dev.hw_geom.cylinders = (int) (s.dev.length / (255 * 63));
    s.dev.io = io;
    s.guarded = true;
    if (__builtin_setjmp (s.guard)) { guard_end (); return -22; }
    PedGeometry *geom = ped_geometry_new (&s.dev, (PedSector) start, (PedSector) count);
    if (!geom) { guard_end (); return -22; }
    s.fs = ped_file_system_open (geom);
    ped_geometry_destroy (geom);
    if (!s.fs) { guard_end (); return -22; }
    FatSpecific *fs_info = FAT_SPECIFIC (s.fs);
    fill_layout (s.fs, layout);
    s.keep_fat32 = fs_info->fat_type == FAT_TYPE_FAT32;
    /* The clean-shutdown and hard-error bits of FAT[1] (Microsoft FAT
     * specification 1.03, "FAT Data Structure"). */
    uint32_t reserved1 = fat_table_get (fs_info->fat, 1);
    layout->clean = fs_info->fat_type == FAT_TYPE_FAT32 ? (reserved1 & 0x0c000000u) == 0x0c000000u
                                                        : (reserved1 & 0xc000u) == 0xc000u;
    s.old_used_bytes = (fs_info->cluster_count + 7) / 8;
    s.old_used = fr_mem_alloc (s.old_used_bytes ? s.old_used_bytes : 1);
    if (!s.old_used) { fr_io_exception (io, PED_EXCEPTION_FATAL, "Out of memory."); guard_end (); return -12; }
    memset (s.old_used, 0, s.old_used_bytes);
    for (FatCluster c = 2; c < fs_info->cluster_count + 2; c++)
        if (!fat_table_is_available (fs_info->fat, c)) s.old_used[(c - 2) / 8] |= (uint8_t) (1u << ((c - 2) % 8));
    PedConstraint *constraint = ped_file_system_get_resize_constraint (s.fs);
    if (!constraint) { guard_end (); return -12; }
    layout->min_sectors = (uint64_t) constraint->min_size;
    ped_constraint_destroy (constraint);
    guard_end ();
    return 0;
}
bool frp_old_used (uint32_t index)
{
    return index / 8 < s.old_used_bytes && (s.old_used[index / 8] >> (index % 8) & 1);
}
int frp_resize (uint64_t new_start, uint64_t new_count, struct fr_layout *layout)
{
    if (!s.fs) return -22;
    s.guarded = true;
    if (__builtin_setjmp (s.guard)) {
        /* The file system structures may be half replaced: never reuse them. */
        s.fs = NULL;
        guard_end ();
        return -22;
    }
    PedTimer timer = { 0, 1, "", timer_handler, s.io };
    PedGeometry *geom = ped_geometry_new (&s.dev, (PedSector) new_start, (PedSector) new_count);
    if (!geom) { guard_end (); return -22; }
    int ok = ped_file_system_resize (s.fs, geom, &timer);
    ped_geometry_destroy (geom);
    if (!ok) { s.fs = NULL; guard_end (); return -22; }
    fill_layout (s.fs, layout);
    guard_end ();
    return 0;
}
bool frp_new_free (uint32_t cluster)
{
    if (!s.fs) return false;
    FatSpecific *fs_info = FAT_SPECIFIC (s.fs);
    if (cluster < 2 || cluster >= fs_info->cluster_count + 2) return false;
    return fat_table_is_available (fs_info->fat, cluster);
}
void frp_close (void)
{
    s.guarded = true;
    if (!__builtin_setjmp (s.guard)) {
        if (s.fs) ped_file_system_close (s.fs);
    }
    s.fs = NULL;
    s.guarded = false;
    release_all ();
    if (s.old_used) fr_mem_free (s.old_used, s.old_used_bytes ? s.old_used_bytes : 1);
    memset (&s, 0, sizeof (s));
}
