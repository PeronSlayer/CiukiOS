/* fx-resizeowner: read-only FAT16/FAT32 view (fatview.h).
 * Structures from the Microsoft FAT specification 1.03 (BPB, FAT32 entries,
 * long-name entries and their short-name checksum), as fs/fat.c decodes them.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fatview.h"

#define FATVIEW_DEPTH 32u
#define FATVIEW_DIR_ENTRIES 65536u     /* FAT directories hold at most 65536 entries */

static int sector_read(struct fatview *v, uint64_t sector, void *buffer)
{
    if (sector >= v->sectors) return -FS_EIO;
    int e = v->read(v->ctx, sector, 1, buffer);
    return e > 0 ? -FS_EIO : e;
}
int fatview_open(struct fatview *v, fatview_read_fn read, void *ctx)
{
    if (!v || !read) return -FS_EINVAL;
    memset(v, 0, sizeof(*v));
    v->read = read; v->ctx = ctx; v->fat_cached = UINT64_MAX;
    int e = read(ctx, 0, 1, v->sector);
    if (e) return e > 0 ? -FS_EIO : e;
    const uint8_t *b = v->sector;
    uint32_t bps = fs_rd16(b + 11), spc = b[13], reserved = fs_rd16(b + 14), fats = b[16];
    uint32_t root_entries = fs_rd16(b + 17), total = fs_rd16(b + 19), fat16 = fs_rd16(b + 22);
    if (!total) total = fs_rd32(b + 32);
    uint32_t fat_sectors = fat16 ? fat16 : fs_rd32(b + 36);
    if (fs_rd16(b + 510) != 0xaa55 || bps != 512 || !spc || (spc & (spc - 1)) || !reserved || !fats || fats > 4 ||
        !fat_sectors || !total) return -FS_EOPNOTSUPP;
    uint32_t root_sectors = (root_entries * 32 + 511) / 512;
    uint64_t data = (uint64_t)reserved + (uint64_t)fats * fat_sectors + root_sectors;
    if (data >= total) return -FS_EOPNOTSUPP;
    uint64_t clusters = (total - data) / spc;
    /* The type follows from the cluster count alone (FAT specification). */
    unsigned type = clusters < 4085 ? 12 : clusters < 65525 ? 16 : 32;
    if (type == 12 || (type == 32 && (fat16 || root_entries)) || (type == 16 && !root_entries) ||
        clusters > 0x0ffffff5u || (uint64_t)fat_sectors * (type == 32 ? 128 : 256) < clusters + 2) return -FS_EOPNOTSUPP;
    v->type = (uint8_t)type; v->spc = spc; v->reserved = reserved; v->fats = fats; v->fat_sectors = fat_sectors;
    v->clusters = (uint32_t)clusters; v->data = data; v->sectors = total;
    v->root_sector = (uint64_t)reserved + (uint64_t)fats * fat_sectors; v->root_sectors = root_sectors;
    if (type == 32) {
        v->root = fs_rd32(b + 44); v->serial = fs_rd32(b + 67);
        if (v->root < 2 || v->root >= v->clusters + 2) return -FS_EOPNOTSUPP;
    } else v->serial = fs_rd32(b + 39);
    return 0;
}
static int fat_next(struct fatview *v, uint32_t cluster, uint32_t *next)
{
    if (cluster < 2 || cluster >= v->clusters + 2) return -FS_EIO;
    unsigned per = v->type == 32 ? 128 : 256;
    uint64_t sector = v->reserved + (uint64_t)cluster / per;
    if (sector != v->fat_cached) {
        int e = sector_read(v, sector, v->fat_sector);
        if (e) { v->fat_cached = UINT64_MAX; return e; }
        v->fat_cached = sector;
    }
    if (v->type == 32) *next = fs_rd32(v->fat_sector + (cluster % 128) * 4) & 0x0fffffffu;
    else {
        uint32_t value = fs_rd16(v->fat_sector + (cluster % 256) * 2);
        *next = value >= 0xfff8u ? 0x0ffffff8u : value; /* one end-of-chain range for both types */
    }
    return 0;
}
static bool chain_end(uint32_t next) { return next >= 0x0ffffff8u; }
static uint64_t cluster_sector(const struct fatview *v, uint32_t cluster)
{ return v->data + (uint64_t)(cluster - 2) * v->spc; }
/* The cluster holding byte offset `ordinal` clusters into the chain. */
static int chain_at(struct fatview *v, uint32_t first, uint32_t ordinal, uint32_t *cluster)
{
    uint32_t c = first;
    for (uint32_t i = 0; i < ordinal; i++) {
        uint32_t next;
        int e = fat_next(v, c, &next);
        if (e) return e;
        if (chain_end(next)) return -FS_ENOENT;
        if (next < 2 || next >= v->clusters + 2) return -FS_EIO;
        c = next;
    }
    if (c < 2 || c >= v->clusters + 2) return -FS_EIO;
    *cluster = c;
    return 0;
}
static uint8_t short_sum(const uint8_t *b)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + b[i]);
    return sum;
}
static unsigned ascii_upper(unsigned c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* component (ASCII) against a UTF-16 long name of `length` units. */
static bool long_equal(const char *name, size_t n, const uint16_t *lfn, unsigned length)
{
    if (n != length) return false;
    for (size_t i = 0; i < n; i++)
        if (lfn[i] > 0x7f || ascii_upper(lfn[i]) != ascii_upper((uint8_t)name[i])) return false;
    return true;
}
/* component against the 8.3 alias "BASE.EXT" (0x05 stands for 0xE5). */
static bool alias_equal(const char *name, size_t n, const uint8_t *b)
{
    char alias[13]; size_t k = 0;
    for (unsigned i = 0; i < 8 && b[i] != ' '; i++) alias[k++] = (char)(i == 0 && b[0] == 0x05 ? 0xe5 : b[i]);
    if (b[8] != ' ') {
        alias[k++] = '.';
        for (unsigned i = 8; i < 11 && b[i] != ' '; i++) alias[k++] = (char)b[i];
    }
    if (k != n) return false;
    for (size_t i = 0; i < n; i++) if (ascii_upper((uint8_t)alias[i]) != ascii_upper((uint8_t)name[i])) return false;
    return true;
}
static const uint8_t lfn_offsets[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
/* One component in directory `dir` (0: the root). */
static int find(struct fatview *v, uint32_t dir, const char *name, size_t n, struct fatview_entry *out)
{
    uint32_t cluster = dir ? dir : v->root, index = 0;
    bool fixed = !dir && v->type != 32; /* the FAT12/16 root directory region */
    unsigned expected = 0, total = 0; uint8_t sum = 0;
    for (uint32_t steps = 0; steps <= v->clusters; steps++) {
        uint32_t count = fixed ? v->root_sectors : v->spc;
        for (uint32_t s = 0; s < count; s++) {
            int e = sector_read(v, (fixed ? v->root_sector : cluster_sector(v, cluster)) + s, v->sector);
            if (e) return e;
            for (unsigned at = 0; at < 512; at += 32, index++) {
                const uint8_t *b = v->sector + at;
                if (index >= FATVIEW_DIR_ENTRIES || !b[0]) return -FS_ENOENT;
                if (b[0] == 0xe5) { expected = total = 0; continue; }
                if (b[11] == 0x0f) {
                    unsigned ord = b[0] & 31;
                    if (b[0] & 0x40) { total = expected = ord; sum = b[13]; }
                    if (!ord || ord > 20 || ord != expected || b[13] != sum || fs_rd16(b + 26)) { expected = total = 0; continue; }
                    for (unsigned k = 0; k < 13; k++) v->lfn[(ord - 1) * 13 + k] = fs_rd16(b + lfn_offsets[k]);
                    expected--; continue;
                }
                bool long_name = total && !expected && sum == short_sum(b);
                unsigned length = 0;
                if (long_name) while (length < total * 13u && v->lfn[length] && v->lfn[length] != 0xffff) length++;
                expected = total = 0;
                if (b[11] & 0x08) continue;                     /* volume label */
                if ((long_name && long_equal(name, n, v->lfn, length)) || alias_equal(name, n, b)) {
                    out->parent = dir; out->index = index; out->attr = b[11];
                    out->first = fs_rd16(b + 26) | (v->type == 32 ? (uint32_t)fs_rd16(b + 20) << 16 : 0);
                    out->size = fs_rd32(b + 28);
                    return 0;
                }
            }
        }
        if (fixed) return -FS_ENOENT;
        uint32_t next;
        int e = fat_next(v, cluster, &next);
        if (e) return e;
        if (chain_end(next)) return -FS_ENOENT;
        if (next < 2 || next >= v->clusters + 2) return -FS_EIO;
        cluster = next;
    }
    return -FS_EIO; /* a directory chain longer than the volume: a loop */
}
int fatview_lookup(struct fatview *v, const char *path, struct fatview_entry *out)
{
    if (!v || !path || !out || path[0] != '/') return -FS_EINVAL;
    uint32_t dir = 0; const char *p = path + 1; unsigned depth = 0;
    struct fatview_entry entry = { 0 };
    while (*p) {
        const char *end = p; while (*end && *end != '/') end++;
        size_t n = (size_t)(end - p);
        if (!n || n > 255 || ++depth > FATVIEW_DEPTH) return -FS_EINVAL;
        if (depth > 1 && !(entry.attr & 0x10)) return -FS_ENOENT;
        if (depth > 1) {
            dir = entry.first;
            if (dir < 2 || dir >= v->clusters + 2) return -FS_EIO;
        }
        int e = find(v, dir, p, n, &entry);
        if (e) return e;
        p = *end ? end + 1 : end;
    }
    if (!depth) return -FS_EINVAL;
    *out = entry;
    return 0;
}
int fatview_file_sector(struct fatview *v, const struct fatview_entry *f, uint32_t ordinal, uint64_t *sector)
{
    if (!v || !f || !sector || (f->attr & 0x10) || (uint64_t)ordinal * 512 >= f->size) return -FS_EINVAL;
    uint32_t cluster;
    int e = chain_at(v, f->first, ordinal / v->spc, &cluster);
    if (e) return e == -FS_ENOENT ? -FS_EIO : e;
    *sector = cluster_sector(v, cluster) + ordinal % v->spc;
    return 0;
}
int fatview_read_file(struct fatview *v, const struct fatview_entry *f, void *buffer, size_t cap, size_t *bytes)
{
    if (!v || !f || !buffer || !bytes || (f->attr & 0x10)) return -FS_EINVAL;
    *bytes = 0;
    if (f->size > cap) return -FS_ENOSPC;
    uint8_t *out = buffer;
    uint32_t cluster = f->first;
    for (uint32_t done = 0, ordinal = 0; done < f->size; ordinal++) {
        if (ordinal && !(ordinal % v->spc)) {
            uint32_t next;
            int e = fat_next(v, cluster, &next);
            if (e) return e;
            if (chain_end(next) || next < 2 || next >= v->clusters + 2) return -FS_EIO;
            cluster = next;
        } else if (!ordinal && (cluster < 2 || cluster >= v->clusters + 2)) return -FS_EIO;
        int e = sector_read(v, cluster_sector(v, cluster) + ordinal % v->spc, v->sector);
        if (e) return e;
        uint32_t n = f->size - done < 512 ? f->size - done : 512;
        memcpy(out + done, v->sector, n);
        done += n;
    }
    *bytes = f->size;
    return 0;
}
int fatview_patch_file(struct fatview *v, const char *path, const uint8_t *before, const uint8_t *after, size_t bytes,
                       fatview_write_fn write)
{
    if (!v || !path || !before || !after || !write) return -FS_EINVAL;
    struct fatview_entry entry;
    int e = fatview_lookup(v, path, &entry);
    if (e == -FS_ENOENT) e = -FS_EIO;
    if (e) return e;
    if ((entry.attr & 0x10) || entry.size != bytes) return -FS_EIO;
    /* Every sector first: a copy that differs anywhere writes nothing. */
    for (int pass = 0; pass < 2; pass++) {
        for (size_t at = 0; at < bytes; at += 512) {
            size_t n = bytes - at < 512 ? bytes - at : 512;
            uint64_t sector;
            if ((e = fatview_file_sector(v, &entry, (uint32_t)(at / 512), &sector)) ||
                (e = sector_read(v, sector, v->sector))) return e;
            if (!pass) { if (memcmp(v->sector, before + at, n)) return -FS_EIO; continue; }
            if (!memcmp(before + at, after + at, n)) continue;
            memcpy(v->sector, after + at, n);
            if ((e = write(v->ctx, sector, 1, v->sector))) return e > 0 ? -FS_EIO : e;
        }
    }
    return 0;
}
