/* EBR data offsets are relative to that EBR; links to the container base.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "partition.h"
static bool ext(uint8_t t) { return t==5 || t==15 || t==0x85; }
static bool overlap(uint64_t a, uint64_t n, uint64_t b, uint64_t m) { return a<b+m && b<a+n; }
/* limit: LBA28 for fixed disks (partition_scan), 2^32 for removable media. */
static int decode_limit(const uint8_t *p, uint64_t base, uint64_t cap, struct partition *v, uint64_t limit) {
    memset(v,0,sizeof(*v)); v->type=p[4];
    uint32_t off=fs_rd32(p+8), n=fs_rd32(p+12);
    if (!v->type) return off || n || p[0] ? -FS_EINVAL : 0;
    if (v->type==0xee) return -FS_EOPNOTSUPP;
    if (p[0]!=0 && p[0]!=0x80) return -FS_EINVAL;
    v->start=base+off; v->count=n; v->bootable=p[0]==0x80;
    if (!n || !v->start || v->start>=cap || n>cap-v->start || v->start+n>limit) return -FS_EINVAL;
    return 0;
}
static int sector(struct blkdev *d, uint64_t lba, uint8_t *b) {
    if (!d || d->sector_size!=512) return -FS_EINVAL;
    int e=blkdev_range(d,lba,1); if (e) return e;
    if (!d->read) return -FS_EINVAL;
    if ((e=d->read(d,lba,1,b))) return e;
    return fs_rd16(b+510)==0xaa55 ? 0 : -FS_EINVAL;
}
static int add(struct partition_table *t, struct partition *v) {
    if (t->count==PARTITION_MAX) return -FS_ELOOP;
    for (unsigned i=0;i<t->count;i++) if (overlap(v->start,v->count,t->entries[i].start,t->entries[i].count)) return -FS_EINVAL;
    t->entries[t->count++]=*v; return 0;
}
/* fx-usbstick round 2 (I1): 512-byte units per logical block of the medium,
 * 0 for a size Linux sd refuses (sd_read_capacity: 512, 1024, 2048, 4096). */
static uint64_t units_per_block(const struct blkdev *d) {
    uint32_t lbs=blkdev_logical_block_size(d);
    return lbs==512 || lbs==1024 || lbs==2048 || lbs==4096 ? lbs/512u : 0;
}
static int scan_mbr(struct blkdev *d, struct partition_table *t, uint64_t limit);
int partition_scan(struct blkdev *d, struct partition_table *t) { return scan_mbr(d, t, 1u << 28); }
/* The table's LBAs count logical blocks of the medium (Linux v6.12
 * block/partitions/msdos.c msdos_partition and parse_extended multiply
 * start_sect/nr_sects by queue_logical_block_size/512): the MBR and every EBR
 * are the first 512 bytes of their logical block, the checks below run in
 * logical blocks, and the entries are returned in 512-byte units. */
static int scan_mbr(struct blkdev *d, struct partition_table *t, uint64_t limit) {
    uint8_t b[512]; struct partition primary[4]; uint64_t seen[PARTITION_MAX];
    unsigned nseen=0; int e; memset(t,0,sizeof(*t));
    uint64_t ssz=units_per_block(d), cap=ssz ? d->capacity/ssz : 0;
    if (!ssz) return -FS_EINVAL;
    if ((e=sector(d,0,b))) return e;
    for (unsigned i=0;i<4;i++) {
        if ((e=decode_limit(b+446+i*16,0,cap,&primary[i],limit))) goto fail;
        if (!primary[i].type) continue;
        for (unsigned j=0;j<i;j++) if (primary[j].type && overlap(primary[i].start,primary[i].count,primary[j].start,primary[j].count)) { e=-FS_EINVAL; goto fail; }
        if (!ext(primary[i].type) && (e=add(t,&primary[i]))) goto fail;
    }
    for (unsigned p=0;p<4;p++) {
        if (!ext(primary[p].type)) continue;
        uint64_t base=primary[p].start, end=base+primary[p].count, cur=base;
        for (;;) {
            if (nseen==PARTITION_MAX) { e=-FS_ELOOP; goto fail; }
            for (unsigned i=0;i<nseen;i++) if (seen[i]==cur) { e=-FS_ELOOP; goto fail; }
            for (unsigned i=0;i<t->count;i++) if (overlap(cur,1,t->entries[i].start,t->entries[i].count)) { e=-FS_EINVAL; goto fail; }
            seen[nseen++]=cur; t->ebr_reads++;
            if ((e=sector(d,cur*ssz,b))) goto fail;
            uint64_t next=0;
            for (unsigned i=0;i<4;i++) {
                struct partition v;
                if ((e=decode_limit(b+446+i*16,ext(b[450+i*16]) ? base : cur,cap,&v,limit))) goto fail;
                if (!v.type) continue;
                if (v.start<base || v.start>=end || v.count>end-v.start) { e=-FS_EINVAL; goto fail; }
                if (ext(v.type)) { if (next) { e=-FS_EINVAL; goto fail; } next=v.start; }
                else {
                    for (unsigned j=0;j<nseen;j++) if (overlap(v.start,v.count,seen[j],1)) { e=-FS_EINVAL; goto fail; }
                    v.logical=true; if ((e=add(t,&v))) goto fail;
                }
            }
            if (!next) break;
            cur=next;
        }
    }
    for (unsigned i=0;i<t->count;i++) { t->entries[i].start*=ssz; t->entries[i].count*=ssz; }
    return 0;
fail: t->count=0; return e;
}

/* ---- fx-usbstick: removable media ----------------------------------------
 * GUID Partition Table per UEFI 2.10 section 5.3 and the checks of Linux
 * v6.12 block/partitions/efi.c: is_pmbr_valid (an MBR entry of type EEh
 * starting at LBA 1), is_gpt_valid (signature "EFI PART", HeaderSize from 92
 * to the block size, header CRC32 with its field zeroed, MyLBA, usable range
 * inside the disk, SizeOfPartitionEntry 128, entry-array CRC32),
 * find_valid_gpt (primary at LBA 1, else the alternate at the primary's
 * AlternateLBA or the last LBA) and is_pte_valid (non-null type GUID, both
 * LBAs on the disk). The entry array is read one sector at a time with an
 * incremental CRC; entries are kept only when the array CRC matches.
 * fx-usbstick round 2 (I1): every GPT LBA counts logical blocks of the
 * medium (efi.c read_lba multiplies by queue_logical_block_size/512,
 * last_lba is the device size in logical blocks, HeaderSize may reach the
 * logical block size, put_partition scales start and size by ssz); the
 * entries are returned in 512-byte units. */
static const uint8_t basic_data_guid[16]={0xa2,0xa0,0xd0,0xeb,0xe5,0xb9,0x33,0x44,0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7};
static uint32_t crc32_le(uint32_t crc, const uint8_t *p, size_t n)
{
    /* efi_crc32 = crc32_le(~0, ...) ^ ~0: IEEE 802.3, reflected 0xEDB88320. */
    while (n--) {
        crc ^= *p++;
        for (unsigned k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc;
}
static uint64_t rd64(const uint8_t *p) { return (uint64_t)fs_rd32(p) | (uint64_t)fs_rd32(p + 4) << 32; }
static int read_one(struct blkdev *d, uint64_t lba, uint8_t *b)
{
    if (!d || d->sector_size != 512 || !d->read) return -FS_EINVAL;
    int e = blkdev_range(d, lba, 1);
    return e ? e : d->read(d, lba, 1, b);
}
static int gpt_at(struct blkdev *d, uint64_t lba, struct partition_table *t, uint64_t *alternate)
{
    uint8_t h[512], b[512];
    uint64_t ssz = units_per_block(d);
    if (!ssz || d->capacity / ssz < 1) return -FS_EINVAL;
    uint64_t last = d->capacity / ssz - 1;
    if (lba > last) return -FS_EINVAL;
    int e = read_one(d, lba * ssz, h); if (e) return e;
    if (memcmp(h, "EFI PART", 8)) return -FS_EINVAL;
    uint32_t size = fs_rd32(h + 12);
    if (size < 92 || size > (uint32_t)ssz * 512u) return -FS_EINVAL;
    uint32_t want = fs_rd32(h + 16);
    uint8_t zero[4] = {0};
    uint32_t head = size < 512u ? size : 512u;
    uint32_t crc = crc32_le(~0u, h, 16); crc = crc32_le(crc, zero, 4); crc = crc32_le(crc, h + 20, head - 20);
    /* A header longer than 512 bytes continues in the block's next units. */
    for (uint32_t done = head, unit = 1; done < size; unit++) {
        if ((e = read_one(d, lba * ssz + unit, b))) return e;
        uint32_t n = size - done < 512u ? size - done : 512u;
        crc = crc32_le(crc, b, n); done += n;
    }
    if ((crc ^ ~0u) != want) return -FS_EINVAL;
    if (rd64(h + 24) != lba) return -FS_EINVAL;
    uint64_t first = rd64(h + 40), usable_last = rd64(h + 48), entries_lba = rd64(h + 72);
    uint32_t count = fs_rd32(h + 80), entry_size = fs_rd32(h + 84), entries_crc = fs_rd32(h + 88);
    if (first > usable_last || usable_last > last || first > last) return -FS_EINVAL;
    if (entry_size != 128 || !count || count > 4096) return -FS_EINVAL;
    uint64_t sectors = ((uint64_t)count * 128 + 511) / 512;
    if (entries_lba < 2 || entries_lba > last || sectors > (last - entries_lba + 1) * ssz) return -FS_EINVAL;
    if (alternate) *alternate = rd64(h + 32);
    memset(t, 0, sizeof(*t));
    crc = ~0u;
    uint32_t left = count * 128u;
    for (uint64_t s = 0; s < sectors; s++) {
        if ((e = read_one(d, entries_lba * ssz + s, b))) { t->count = 0; return e; }
        uint32_t bytes = left < 512u ? left : 512u;
        crc = crc32_le(crc, b, bytes); left -= bytes;
        for (uint32_t at = 0; at + 128 <= bytes; at += 128) {
            const uint8_t *pte = b + at;
            static const uint8_t null_guid[16];
            uint64_t start = rd64(pte + 32), end = rd64(pte + 40);
            if (!memcmp(pte, null_guid, 16) || start > last || end > last || start > end || !start) continue;
            if (t->count == PARTITION_MAX) continue; /* counted entries beyond the table are not mounted */
            struct partition *v = &t->entries[t->count++];
            *v = (struct partition){ .start = start * ssz, .count = (end - start + 1) * ssz, .gpt = true,
                                     .basic_data = !memcmp(pte, basic_data_guid, 16) };
        }
    }
    if ((crc ^ ~0u) != entries_crc) { t->count = 0; return -FS_EINVAL; }
    for (unsigned i = 0; i < t->count; i++) for (unsigned j = 0; j < i; j++)
        if (overlap(t->entries[i].start, t->entries[i].count, t->entries[j].start, t->entries[j].count)) {
            t->count = 0; return -FS_EINVAL;
        }
    return 0;
}
int partition_scan_gpt(struct blkdev *d, struct partition_table *t)
{
    uint8_t b[512];
    memset(t, 0, sizeof(*t));
    uint64_t ssz = units_per_block(d);
    if (!d || !ssz || d->capacity / ssz < 3) return -FS_EINVAL;
    int e = sector(d, 0, b); if (e) return e;
    bool protective = false;
    for (unsigned i = 0; i < 4; i++)
        if (b[446 + i * 16 + 4] == 0xee && fs_rd32(b + 446 + i * 16 + 8) == 1) protective = true;
    if (!protective) return -FS_EINVAL;
    uint64_t alternate = 0;
    e = gpt_at(d, 1, t, &alternate);
    if (!e) return 0;
    if (e != -FS_EINVAL) return e;
    /* find_valid_gpt: the primary is bad, the alternate header sits at the
     * last LBA (a valid primary would have named it). */
    return gpt_at(d, d->capacity / ssz - 1, t, 0);
}
int partition_scan_removable(struct blkdev *d, struct partition_table *t)
{
    int e = scan_mbr(d, t, 1ull << 32);
    if (e == -FS_EOPNOTSUPP) e = partition_scan_gpt(d, t);
    return e;
}
