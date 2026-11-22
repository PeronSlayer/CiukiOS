/* fx-usbstick: the Linux v6.12 exFAT port (exfat_ops) on exfatprogs images,
 * through the production fs_ro wrappers, shared block cache and the
 * file-backed fake device. Every write scenario ends with an unmount and
 * fsck.exfat -n (it must report the volume clean), then a remount that
 * verifies the bytes. Usage: test_exfat DIR CASE (run.sh runs each case).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include "../fake.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

static int failures;
static const char *workdir;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define MUST(c) do { if (!(c)) { fprintf(stderr, "FATAL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fprintf(stderr, "FAIL %s:%d: %s == %lld, expected %lld\n", __FILE__, __LINE__, #a, _a, _b); failures++; } } while (0)

/* ---- images and tools ---------------------------------------------------- */
static char *img_path(const char *name)
{
    static char path[4][512]; static unsigned next;
    char *p = path[next++ & 3];
    snprintf(p, 512, "%s/%s", workdir, name);
    return p;
}
static int sh(const char *fmt, const char *a, const char *b)
{
    char cmd[2048]; snprintf(cmd, sizeof(cmd), fmt, a, b);
    int r = system(cmd);
    return WIFEXITED(r) ? WEXITSTATUS(r) : 255;
}
static void mkimg(const char *name, const char *size, const char *options)
{
    char *p = img_path(name);
    unlink(p);
    MUST(!sh("truncate -s %s '%s'", size, p));
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "mkfs.exfat -q -P none %s '%%s' >/dev/null", options);
    MUST(!sh(cmd, p, ""));
}
/* fsck.exfat -n: exit status 0 and "clean" in its report. */
static void fsck_clean(const char *name, const char *when)
{
    char *p = img_path(name), log[600];
    snprintf(log, sizeof(log), "%s.fsck", p);
    int r = sh("fsck.exfat -n '%s' >'%s' 2>&1", p, log);
    bool clean = !r && !sh("grep -q ': clean' '%s'", log, "");
    if (!clean) { fprintf(stderr, "FAIL fsck.exfat -n %s after %s (exit %d):\n", name, when, r); sh("cat '%s' >&2", log, ""); failures++; }
    else printf("fsck.exfat -n %s after %s: clean\n", name, when);
    unlink(log);
}

/* ---- a mounted volume ---------------------------------------------------- */
struct vol { struct fake fake; struct block_cache cache; struct fs_ro_volume v; const char *name; };
static int vol_open(struct vol *m, const char *name, bool durable)
{
    memset(m, 0, sizeof(*m));
    m->name = name;
    MUST(!fake_open(&m->fake, img_path(name)));
    if (!durable) m->fake.dev.flush = NULL;
    MUST(!cache_init(&m->cache, 8u * 1024u * 1024u));
    return fs_ro_mount(&m->v, &exfat_ops, &m->cache, &m->fake.dev, 0, m->fake.dev.capacity);
}
static void vol_close(struct vol *m)
{
    if (m->v.mounted) fs_ro_unmount(&m->v);
    cache_destroy(&m->cache);
    fake_close(&m->fake);
}
static void mount_rw(struct vol *m, const char *name)
{
    int e = vol_open(m, name, true);
    if (e) fprintf(stderr, "mount %s: %d (%s)\n", name, e, m->v.diagnostic ? m->v.diagnostic : "");
    MUST(!e);
    MUST(m->v.writable);
}
static uint64_t root_id(struct vol *m) { struct fs_ro_node n; MUST(!m->v.ops->root(&m->v, &n)); return n.id; }
static int find(struct vol *m, const char *path, struct fs_ro_node *out)
{
    struct fs_ro_node n; MUST(!m->v.ops->root(&m->v, &n));
    char buf[1024]; snprintf(buf, sizeof(buf), "%s", path);
    for (char *s = strtok(buf, "/"); s; s = strtok(NULL, "/")) {
        uint64_t dir = n.id;
        int e = fs_ro_lookup(&m->v, dir, s, &n);
        if (e) return e;
    }
    *out = n;
    return 0;
}
static uint64_t id_of(struct vol *m, const char *path) { struct fs_ro_node n; int e = find(m, path, &n); if (e) fprintf(stderr, "find %s: %d\n", path, e); MUST(!e); return n.id; }
static uint64_t create(struct vol *m, uint64_t dir, const char *name, bool directory)
{
    struct fs_ro_node n;
    int e = fs_ro_create(&m->v, dir, name, directory ? 0 : 0x20, directory, &n);
    if (e) fprintf(stderr, "create %s: %d\n", name, e);
    MUST(!e);
    return n.id;
}
static uint8_t pat(uint64_t i, unsigned seed) { return (uint8_t)(((i + seed) * 2654435761u) >> 13 ^ (i >> 9)); }
static void fill(uint8_t *b, uint64_t off, size_t n, unsigned seed) { for (size_t i = 0; i < n; i++) b[i] = pat(off + i, seed); }
static void write_pattern(struct vol *m, uint64_t id, uint64_t off, size_t n, unsigned seed)
{
    uint8_t *b = malloc(n ? n : 1); MUST(b); fill(b, off, n, seed);
    size_t done = 0; int e = fs_ro_write(&m->v, id, off, b, n, &done);
    if (e || done != n) fprintf(stderr, "write %zu at %llu: %d done %zu\n", n, (unsigned long long)off, e, done);
    MUST(!e && done == n);
    free(b);
}
/* seed < 0: the range must read as zero. */
static void expect(struct vol *m, uint64_t id, uint64_t off, size_t n, int seed)
{
    uint8_t *b = malloc(n ? n : 1); MUST(b); memset(b, 0xee, n);
    size_t done = 0; int e = fs_ro_read(&m->v, id, off, b, n, &done);
    EQ(e, 0); EQ(done, n);
    size_t bad = n;
    for (size_t i = 0; i < done; i++) if (b[i] != (seed < 0 ? 0 : pat(off + i, (unsigned)seed))) { bad = i; break; }
    if (bad != n) { fprintf(stderr, "FAIL data at %llu+%zu (seed %d)\n", (unsigned long long)off, bad, seed); failures++; }
    free(b);
}
static uint64_t size_of(struct vol *m, uint64_t id) { struct fs_ro_node n; MUST(!fs_ro_refresh(&m->v, id, &n)); return n.size; }
static unsigned count_dir(struct vol *m, uint64_t dir)
{
    uint32_t cursor = 0; unsigned n = 0; struct fs_ro_node node;
    while (!fs_ro_next(&m->v, dir, &cursor, &node)) n++;
    return n;
}
static bool listed(struct vol *m, uint64_t dir, const char *name)
{
    uint32_t cursor = 0; struct fs_ro_node node;
    while (!fs_ro_next(&m->v, dir, &cursor, &node)) if (!strcmp(node.name, name)) return true;
    return false;
}
static uint64_t free_bytes(struct vol *m) { uint64_t b; uint32_t c; MUST(!fs_ro_free_space(&m->v, &b, &c)); return b; }
static uint16_t raw_flags(const char *name)
{
    int fd = open(img_path(name), O_RDONLY); MUST(fd >= 0);
    uint8_t b[2]; MUST(pread(fd, b, 2, 106) == 2); close(fd);
    return (uint16_t)(b[0] | b[1] << 8);
}
static uint64_t filetime(unsigned y, unsigned mo, unsigned d, unsigned h, unsigned mi, unsigned s, unsigned cs)
{
    static const unsigned before[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    int64_t days = 0;
    for (unsigned k = 1970; k < y; k++) days += 365 + (!(k % 4) && (k % 100 || !(k % 400)));
    days += before[mo - 1] + (mo > 2 && !(y % 4) && (y % 100 || !(y % 400))) + d - 1;
    int64_t secs = days * 86400 + h * 3600 + mi * 60 + s;
    return (uint64_t)(secs + 11644473600LL) * 10000000u + (uint64_t)cs * 100000u;
}

static uint8_t stream_flags(const char *name, uint64_t id);
/* ---- cases --------------------------------------------------------------- */
static void case_probe(void)
{
    struct fake f; struct block_cache c;
    mkimg("probe.img", "64M", "");
    MUST(!fake_open(&f, img_path("probe.img"))); MUST(!cache_init(&c, 1u << 20));
    EQ(exfat_ops.probe(&c, &f.dev, 0), 0);
    uint8_t s[512];
    /* checksum mismatch (a byte of the boot region outside the skipped flags) */
    MUST(!fake_raw_read(&f, 1, s)); s[17] ^= 0x40; MUST(!fake_raw_write(&f, 1, s));
    cache_invalidate(&c, &f.dev, true);
    EQ(exfat_ops.probe(&c, &f.dev, 0), -FS_EINVAL);
    s[17] ^= 0x40; MUST(!fake_raw_write(&f, 1, s)); cache_invalidate(&c, &f.dev, true);
    EQ(exfat_ops.probe(&c, &f.dev, 0), 0);
    /* the VolumeDirty bit is outside the checksum (exfat_calc_chksum32 CS_BOOT_SECTOR) */
    MUST(!fake_raw_read(&f, 0, s)); s[106] |= 2; MUST(!fake_raw_write(&f, 0, s)); cache_invalidate(&c, &f.dev, true);
    EQ(exfat_ops.probe(&c, &f.dev, 0), 0);
    /* MustBeZero holding a FAT BPB, then a broken signature */
    s[106] &= (uint8_t)~2; s[20] = 1; MUST(!fake_raw_write(&f, 0, s)); cache_invalidate(&c, &f.dev, true);
    EQ(exfat_ops.probe(&c, &f.dev, 0), -FS_EINVAL);
    s[20] = 0; s[510] = 0; MUST(!fake_raw_write(&f, 0, s)); cache_invalidate(&c, &f.dev, true);
    EQ(exfat_ops.probe(&c, &f.dev, 0), -FS_EINVAL);
    s[510] = 0x55; MUST(!fake_raw_write(&f, 0, s)); cache_invalidate(&c, &f.dev, true);
    EQ(exfat_ops.probe(&c, &f.dev, 0), 0);
    cache_destroy(&c); fake_close(&f);
    /* a mount of a corrupted boot region is refused as well */
    struct vol m;
    MUST(!fake_open(&f, img_path("probe.img"))); MUST(!fake_raw_read(&f, 5, s)); s[100] ^= 1; MUST(!fake_raw_write(&f, 5, s)); fake_close(&f);
    EQ(vol_open(&m, "probe.img", true), -FS_EINVAL); vol_close(&m);
    /* FAT32, FAT16 and NTFS boot sectors */
    const char *others[][2] = { { "fat32.img", "mkfs.fat -F 32 -C '%s' 65536 >/dev/null" },
                                { "fat16.img", "mkfs.fat -F 16 -C '%s' 32768 >/dev/null" },
                                { "ntfs.img", "truncate -s 64M '%s' && mkntfs -F -Q -q '%s' >/dev/null 2>&1" } };
    for (unsigned i = 0; i < 3; i++) {
        char *p = img_path(others[i][0]); unlink(p);
        MUST(!sh(others[i][1], p, p));
        MUST(!fake_open(&f, p)); MUST(!cache_init(&c, 1u << 20));
        EQ(exfat_ops.probe(&c, &f.dev, 0), -FS_EINVAL);
        cache_destroy(&c); fake_close(&f); unlink(p);
    }
    unlink(img_path("probe.img"));
    puts("probe: exFAT 0, damaged checksum/MustBeZero/signature, FAT16, FAT32, NTFS -EINVAL");
}

/* Names: UTF-8 at the fs_ro boundary, UTF-16 on disk, exFAT's up-case table. */
static const char *const unicode_names[] = { "Résumé de l'année.txt", "Ελληνικά αρχεία.dat", "日本語のファイル名.bin",
                                             "Ünïcödé—dash.TXT" };
static void case_small(void)
{
    struct vol m;
    mkimg("small.img", "64M", "-L SMALL");
    MUST(!sh("exfatlabel '%s' 'Stick Ä64' >/dev/null", img_path("small.img"), ""));
    mount_rw(&m, "small.img");
    EQ(strcmp(m.v.volume_label, "Stick Ä64"), 0);
    EQ(strcmp(m.v.ops->name, "exfat"), 0);
    uint64_t root = root_id(&m);
    EQ(count_dir(&m, root), 0);
    uint64_t free0 = free_bytes(&m);
    struct fs_ro_space sp; MUST(!m.v.ops->space(&m.v, &sp)); EQ(sp.cluster_bytes, 4096);
    /* files and directories with long Unicode names */
    uint64_t docs = create(&m, root, "Documents", true);
    uint64_t ids[4];
    for (unsigned i = 0; i < 4; i++) { ids[i] = create(&m, docs, unicode_names[i], false); write_pattern(&m, ids[i], 0, 1000 + i * 4096, 10 + i); }
    char longname[256 * 2]; memset(longname, 'L', 255); longname[255] = 0;
    uint64_t lid = create(&m, root, longname, false);
    write_pattern(&m, lid, 0, 77, 3);
    struct fs_ro_node n;
    EQ(fs_ro_create(&m.v, root, "Documents", 0, true, &n), -FS_EEXIST);
    EQ(fs_ro_create(&m.v, root, "DOCUMENTS", 0, true, &n), -FS_EEXIST); /* the up-case table equates them */
    /* case-insensitive lookup through the driver (FS_RO_DRIVER_COLLATION) */
    EQ(m.v.ops->lookup(&m.v, docs, "RÉSUMÉ DE L'ANNÉE.TXT", &n), 0); EQ(n.id, ids[0]);
    EQ(m.v.ops->lookup(&m.v, docs, "ΕΛΛΗΝΙΚΆ ΑΡΧΕΊΑ.DAT", &n), 0); EQ(n.id, ids[1]);
    EQ(fs_ro_lookup(&m.v, docs, "ünïcödé—DASH.txt", &n), 0); EQ(n.id, ids[3]);
    EQ(m.v.ops->lookup(&m.v, docs, "missing.txt", &n), -FS_ENOENT);
    EQ(count_dir(&m, docs), 4);
    for (unsigned i = 0; i < 4; i++) CHECK(listed(&m, docs, unicode_names[i]));
    /* VolumeDirty: set on the media while changes are pending, clear after sync */
    CHECK(raw_flags("small.img") & 2);
    EQ(fs_ro_sync(&m.v), 0);
    CHECK(!(raw_flags("small.img") & 2));
    /* contiguous file (NoFatChain): write, overwrite, extend past EOF (zero gap), truncate, grow */
    uint64_t a = create(&m, root, "contig.bin", false);
    write_pattern(&m, a, 0, 1u << 20, 1);
    write_pattern(&m, a, 300000, 70000, 2);
    write_pattern(&m, a, (1u << 20) + 50000, 4096, 3);  /* gap [1M, 1M+50000) reads zero */
    EQ(size_of(&m, a), (1u << 20) + 54096);
    expect(&m, a, 0, 300000, 1); expect(&m, a, 300000, 70000, 2); expect(&m, a, 370000, (1u << 20) - 370000, 1);
    expect(&m, a, 1u << 20, 50000, -1); expect(&m, a, (1u << 20) + 50000, 4096, 3);
    EQ(fs_ro_resize(&m.v, a, 123457), 0); EQ(size_of(&m, a), 123457); expect(&m, a, 0, 123457, 1);
    EQ(fs_ro_resize(&m.v, a, 400000), 0); EQ(size_of(&m, a), 400000);
    expect(&m, a, 0, 123457, 1); expect(&m, a, 123457, 400000 - 123457, -1); /* beyond ValidDataLength */
    /* fragmented chains: two files growing a cluster at a time */
    uint64_t f1 = create(&m, root, "frag one.bin", false), f2 = create(&m, root, "frag two.bin", false);
    for (unsigned k = 0; k < 24; k++) { write_pattern(&m, f1, (uint64_t)k * 4096, 4096, 21); write_pattern(&m, f2, (uint64_t)k * 4096, 4096, 22); }
    write_pattern(&m, f1, 5000, 20000, 23);
    expect(&m, f1, 0, 5000, 21); expect(&m, f1, 5000, 20000, 23); expect(&m, f1, 25000, 24 * 4096 - 25000, 21);
    expect(&m, f2, 0, 24 * 4096, 22);
    EQ(fs_ro_resize(&m.v, f2, 10 * 4096 + 1), 0); expect(&m, f2, 0, 10 * 4096 + 1, 22);
    /* stale data: the clusters of a removed file reused below ValidDataLength read zero */
    uint64_t old = create(&m, root, "stale.bin", false);
    write_pattern(&m, old, 0, 256 * 1024, 31);
    EQ(fs_ro_remove(&m.v, root, "stale.bin"), 0);
    uint64_t fresh = create(&m, root, "fresh.bin", false);
    EQ(fs_ro_resize(&m.v, fresh, 256 * 1024), 0);
    expect(&m, fresh, 0, 256 * 1024, -1);
    write_pattern(&m, fresh, 200 * 1024 + 7, 10, 32);
    expect(&m, fresh, 0, 200 * 1024 + 7, -1); expect(&m, fresh, 200 * 1024 + 7, 10, 32);
    /* attributes and times */
    EQ(fs_ro_set_attr(&m.v, ids[1], 0x23), 0);
    MUST(!fs_ro_refresh(&m.v, ids[1], &n)); EQ(n.attr, 0x23);
    uint64_t ct = filetime(2001, 2, 3, 4, 5, 6, 70), at = filetime(2010, 6, 7, 8, 9, 10, 0), wt = filetime(2024, 12, 31, 23, 59, 58, 990);
    EQ(fs_ro_set_times(&m.v, ids[2], ct, at, wt), 0);
    MUST(!fs_ro_refresh(&m.v, ids[2], &n)); EQ(n.create_time, ct); EQ(n.access_time, at); EQ(n.write_time, wt);
    EQ(fs_ro_set_attr(&m.v, docs, 0x02), 0); /* hidden directory */
    MUST(!fs_ro_refresh(&m.v, docs, &n)); EQ(n.attr, 0x12);
    /* renames: a longer name (new entry set), case only, a move, a directory move */
    EQ(fs_ro_rename(&m.v, root, "contig.bin", root, "contiguous file with a much longer name than before.bin"), 0);
    EQ(find(&m, "contig.bin", &n), -FS_ENOENT);
    a = id_of(&m, "contiguous file with a much longer name than before.bin");
    expect(&m, a, 0, 123457, 1);
    EQ(fs_ro_rename(&m.v, root, "frag one.bin", root, "FRAG ONE.BIN"), 0);
    CHECK(listed(&m, root, "FRAG ONE.BIN")); CHECK(!listed(&m, root, "frag one.bin"));
    uint64_t sub = create(&m, docs, "Sub dir", true);
    EQ(fs_ro_rename(&m.v, root, "frag two.bin", sub, "moved two.bin"), 0);
    f2 = id_of(&m, "Documents/Sub dir/moved two.bin"); expect(&m, f2, 0, 10 * 4096 + 1, 22);
    uint64_t deep = create(&m, sub, "deeper", true), deepest = create(&m, deep, "deepest", true);
    EQ(fs_ro_rename(&m.v, docs, "Sub dir", sub, "loop"), -FS_EINVAL);      /* into itself */
    EQ(fs_ro_rename(&m.v, docs, "Sub dir", deepest, "loop"), -FS_EINVAL);  /* into its own subtree */
    EQ(fs_ro_rename(&m.v, root, "Documents", deep, "loop"), -FS_EINVAL);
    EQ(fs_ro_remove(&m.v, deep, "deepest"), 0);
    EQ(fs_ro_remove(&m.v, sub, "deeper"), 0);
    EQ(fs_ro_rename(&m.v, docs, "Sub dir", root, "Top dir"), 0);
    EQ(id_of(&m, "Top dir/moved two.bin"), f2); /* children keep their ids: the directory's cluster stays */
    EQ(fs_ro_rename(&m.v, root, "FRAG ONE.BIN", root, "Top dir"), -FS_EEXIST);
    /* removal */
    EQ(fs_ro_remove(&m.v, root, "Top dir"), -FS_ENOTEMPTY);
    EQ(fs_ro_remove(&m.v, id_of(&m, "Top dir"), "moved two.bin"), 0);
    EQ(fs_ro_remove(&m.v, root, "Top dir"), 0);
    EQ(fs_ro_remove(&m.v, root, "Top dir"), -FS_ENOENT);
    EQ(fs_ro_remove(&m.v, root, longname), 0);
    /* a directory with many entries grows past one cluster */
    uint64_t many = create(&m, root, "many", true);
    for (unsigned k = 0; k < 300; k++) { char name[64]; snprintf(name, sizeof(name), "file number %03u with a name.txt", k); uint64_t id = create(&m, many, name, false); if (k % 50 == 0) write_pattern(&m, id, 0, 100 + k, k); }
    EQ(count_dir(&m, many), 300);
    for (unsigned k = 0; k < 300; k += 3) { char name[64]; snprintf(name, sizeof(name), "file number %03u with a name.txt", k); EQ(fs_ro_remove(&m.v, many, name), 0); }
    EQ(count_dir(&m, many), 200);
    uint64_t used = free0 - free_bytes(&m);
    CHECK(used > 0 && used < 4u << 20);
    EQ(fs_ro_refresh(&m.v, sub, &n), -FS_ENOENT); /* the moved directory's old entry set */
    uint64_t a_id = a, f1_id = id_of(&m, "FRAG ONE.BIN"), fresh_id = fresh;
    vol_close(&m);
    CHECK(!(raw_flags("small.img") & 2)); /* VolumeDirty cleared at unmount */
    EQ(stream_flags("small.img", a_id), 0x03);     /* contiguous: NoFatChain */
    EQ(stream_flags("small.img", f1_id), 0x01);    /* interleaved growth: FAT chain */
    EQ(stream_flags("small.img", fresh_id), 0x03);
    fsck_clean("small.img", "small: create/write/resize/rename/remove/attributes/times");
    /* remount: bytes, names, attributes and times survive */
    mount_rw(&m, "small.img");
    for (unsigned i = 0; i < 4; i++) { char p[256]; snprintf(p, sizeof(p), "Documents/%s", unicode_names[i]); uint64_t id = id_of(&m, p); EQ(id, ids[i]); expect(&m, id, 0, 1000 + i * 4096, 10 + i); }
    a = id_of(&m, "contiguous file with a much longer name than before.bin");
    EQ(size_of(&m, a), 400000); expect(&m, a, 0, 123457, 1); expect(&m, a, 123457, 400000 - 123457, -1);
    f1 = id_of(&m, "FRAG ONE.BIN"); expect(&m, f1, 0, 5000, 21); expect(&m, f1, 5000, 20000, 23);
    fresh = id_of(&m, "fresh.bin"); expect(&m, fresh, 0, 200 * 1024 + 7, -1); expect(&m, fresh, 200 * 1024 + 7, 10, 32);
    MUST(!find(&m, "Documents/Ελληνικά αρχεία.dat", &n)); EQ(n.attr, 0x23);
    MUST(!find(&m, "Documents/日本語のファイル名.bin", &n));
    EQ(n.create_time, ct); EQ(n.access_time, at); EQ(n.write_time, wt);
    MUST(!find(&m, "Documents", &n)); EQ(n.attr, 0x12);
    EQ(count_dir(&m, id_of(&m, "many")), 200);
    EQ(free_bytes(&m), free0 - used);
    /* truncate to zero and remove everything; the space comes back */
    EQ(fs_ro_resize(&m.v, f1, 0), 0); EQ(size_of(&m, f1), 0);
    EQ(fs_ro_set_attr(&m.v, ids[1], 0x20), 0);
    for (unsigned i = 0; i < 4; i++) EQ(fs_ro_remove(&m.v, id_of(&m, "Documents"), unicode_names[i]), 0);
    EQ(fs_ro_remove(&m.v, root_id(&m), "Documents"), 0);
    vol_close(&m);
    fsck_clean("small.img", "small: truncate to zero, removal");
    mount_rw(&m, "small.img");
    EQ(find(&m, "Documents", &n), -FS_ENOENT);
    EQ(size_of(&m, id_of(&m, "FRAG ONE.BIN")), 0);
    vol_close(&m);
    unlink(img_path("small.img"));
}

/* Read-only mounts: a dirty volume, a device without a qualified flush. */
static void case_readonly(void)
{
    struct vol m; struct fs_ro_node n;
    mkimg("ro.img", "64M", "");
    mount_rw(&m, "ro.img");
    uint64_t f = create(&m, root_id(&m), "kept.txt", false);
    write_pattern(&m, f, 0, 5000, 7);
    vol_close(&m);
    fsck_clean("ro.img", "readonly: setup");
    struct fake raw; uint8_t s[512];
    MUST(!fake_open(&raw, img_path("ro.img"))); MUST(!fake_raw_read(&raw, 0, s)); s[106] |= 2; MUST(!fake_raw_write(&raw, 0, s)); fake_close(&raw);
    EQ(vol_open(&m, "ro.img", true), 0);
    CHECK(!m.v.writable); CHECK(m.v.ro_reason && !strcmp(m.v.ro_reason, "exfat_dirty"));
    f = id_of(&m, "kept.txt"); expect(&m, f, 0, 5000, 7);
    MUST(!fs_ro_refresh(&m.v, f, &n)); CHECK(n.attr & FS_RO_READONLY);
    EQ(fs_ro_create(&m.v, root_id(&m), "new.txt", 0x20, false, &n), -FS_EROFS);
    size_t done; EQ(fs_ro_write(&m.v, f, 0, "x", 1, &done), -FS_EROFS);
    EQ(fs_ro_remove(&m.v, root_id(&m), "kept.txt"), -FS_EROFS);
    vol_close(&m);
    CHECK(raw_flags("ro.img") & 2); /* left as found */
    MUST(!fake_open(&raw, img_path("ro.img"))); MUST(!fake_raw_read(&raw, 0, s)); s[106] &= (uint8_t)~2; MUST(!fake_raw_write(&raw, 0, s)); fake_close(&raw);
    EQ(vol_open(&m, "ro.img", false), 0);
    CHECK(!m.v.writable); CHECK(m.v.ro_reason && !strcmp(m.v.ro_reason, "exfat_device_flush_unqualified"));
    expect(&m, id_of(&m, "kept.txt"), 0, 5000, 7);
    vol_close(&m);
    fsck_clean("ro.img", "readonly mounts");
    unlink(img_path("ro.img"));
    puts("readonly: dirty volume and unqualified flush mount read-only with ro_reason");
}

/* 1 GiB volumes with several cluster sizes. */
static void case_medium(void)
{
    static const char *const sizes[] = { "-c 4K", "-c 32K", "", "-c 1M", "-s 4K -c 64K" };
    for (unsigned v = 0; v < 5; v++) {
        struct vol m; char tag[64];
        mkimg("medium.img", "1G", sizes[v]);
        mount_rw(&m, "medium.img");
        struct fs_ro_space sp; MUST(!m.v.ops->space(&m.v, &sp));
        printf("medium %s: cluster %u, %llu clusters, %llu free\n", sizes[v][0] ? sizes[v] : "(default)", sp.cluster_bytes,
               (unsigned long long)sp.total_clusters, (unsigned long long)sp.free_clusters);
        uint64_t root = root_id(&m), d = create(&m, root, "data", true);
        uint64_t big = create(&m, d, "big.bin", false), side = create(&m, d, "side.bin", false);
        for (unsigned k = 0; k < 8; k++) {
            write_pattern(&m, big, (uint64_t)k * (3u << 20), 3u << 20, 40);
            write_pattern(&m, side, (uint64_t)k * 70000, 70000, 41);
        }
        expect(&m, big, 0, 24u << 20, 40); expect(&m, side, 0, 8 * 70000, 41);
        EQ(fs_ro_resize(&m.v, big, (5u << 20) + 3), 0);
        EQ(fs_ro_rename(&m.v, d, "side.bin", root, "Side File.bin"), 0);
        vol_close(&m);
        snprintf(tag, sizeof(tag), "medium %s", sizes[v][0] ? sizes[v] : "(default)");
        fsck_clean("medium.img", tag);
        mount_rw(&m, "medium.img");
        expect(&m, id_of(&m, "data/big.bin"), 0, (5u << 20) + 3, 40);
        expect(&m, id_of(&m, "Side File.bin"), 0, 8 * 70000, 41);
        EQ(fs_ro_remove(&m.v, id_of(&m, "data"), "big.bin"), 0);
        vol_close(&m);
        fsck_clean("medium.img", tag);
        unlink(img_path("medium.img"));
    }
}

/* exFAT specification 6.3.3 SetChecksum. */
static uint16_t set_checksum(const uint8_t *e, unsigned bytes)
{
    uint16_t c = 0;
    for (unsigned i = 0; i < bytes; i++) if (i != 2 && i != 3) c = (uint16_t)(((c & 1) ? 0x8000 : 0) + (c >> 1) + e[i]);
    return c;
}
static uint64_t rd64(const uint8_t *p) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | p[i]; return v; }
static void wr64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
/* The entry set of a node id (exfat_bridge.h layout) in a root-level cluster. */
static off_t entry_offset(int fd, uint64_t id, uint64_t *heap, unsigned *cluster_bytes)
{
    uint8_t b[512]; MUST(pread(fd, b, 512, 0) == 512);
    unsigned bps = 1u << b[108], spc = 1u << b[109];
    *heap = (uint64_t)rd32(b + 88) * bps; *cluster_bytes = bps * spc;
    uint32_t clu = (uint32_t)(id >> 23), entry = (uint32_t)(id & 0x7fffff);
    MUST(entry * 32u < *cluster_bytes);
    return (off_t)(*heap + (uint64_t)(clu - 2) * *cluster_bytes + entry * 32u);
}

static uint8_t stream_flags(const char *name, uint64_t id)
{
    int fd = open(img_path(name), O_RDONLY); MUST(fd >= 0);
    uint64_t heap; unsigned cb; uint8_t e[64];
    MUST(pread(fd, e, 64, entry_offset(fd, id, &heap, &cb)) == 64);
    close(fd);
    MUST(e[0] == 0x85 && e[32] == 0xc0);
    return e[33];
}

/* A full volume: a short write with ENOSPC, consistent metadata. */
static void case_full(void)
{
    struct vol m;
    mkimg("full.img", "64M", "");
    mount_rw(&m, "full.img");
    uint64_t root = root_id(&m), freeb = free_bytes(&m), f = create(&m, root, "filler.bin", false), total = 0;
    uint8_t *b = malloc(1u << 20); MUST(b);
    int e = 0;
    for (unsigned k = 0; k < 80 && !e; k++) {
        size_t done = 0; fill(b, total, 1u << 20, 80);
        e = fs_ro_write(&m.v, f, total, b, 1u << 20, &done);
        total += done;
    }
    free(b);
    EQ(e, -FS_ENOSPC);
    EQ(total, freeb); EQ(free_bytes(&m), 0); EQ(size_of(&m, f), total);
    struct fs_ro_node n;
    int c = fs_ro_create(&m.v, root, "one more.txt", 0x20, false, &n); /* fits in the root's cluster */
    if (!c) { size_t done; EQ(fs_ro_write(&m.v, n.id, 0, "x", 1, &done), -FS_ENOSPC); EQ(done, 0); }
    vol_close(&m);
    fsck_clean("full.img", "full: writes until ENOSPC");
    mount_rw(&m, "full.img");
    f = id_of(&m, "filler.bin");
    expect(&m, f, 0, 1u << 20, 80); expect(&m, f, total - 4096, 4096, 80);
    EQ(fs_ro_remove(&m.v, root_id(&m), "filler.bin"), 0);
    EQ(free_bytes(&m), freeb);
    vol_close(&m);
    fsck_clean("full.img", "full: removal");
    unlink(img_path("full.img"));
}

/* Surprise removal: the stick goes away with changes pending. */
static void case_removal(void)
{
    struct vol m; struct fs_ro_node n;
    mkimg("pull.img", "64M", "");
    mount_rw(&m, "pull.img");
    uint64_t root = root_id(&m), safe = create(&m, root, "safe.txt", false);
    write_pattern(&m, safe, 0, 10000, 70);
    EQ(fs_ro_sync(&m.v), 0);
    CHECK(!(raw_flags("pull.img") & 2));
    uint64_t pending = create(&m, root, "pending.txt", false);
    write_pattern(&m, pending, 0, 20000, 71);
    CHECK(raw_flags("pull.img") & 2); /* VolumeDirty reached the media before the change */
    m.fake.cut = true;
    CHECK(fs_ro_sync(&m.v) != 0);
    size_t done = 0; uint8_t byte = 1;
    int e = fs_ro_write(&m.v, pending, 50000, &byte, 1, &done);
    if (!e) e = fs_ro_sync(&m.v);
    CHECK(e != 0);
    vol_close(&m); /* unmount with a dead device: errors are reported, nothing leaks */
    struct fake raw; MUST(!fake_open(&raw, img_path("pull.img"))); fake_close(&raw);
    EQ(vol_open(&m, "pull.img", true), 0);
    CHECK(!m.v.writable); CHECK(m.v.ro_reason && !strcmp(m.v.ro_reason, "exfat_dirty"));
    expect(&m, id_of(&m, "safe.txt"), 0, 10000, 70);
    EQ(fs_ro_create(&m.v, root_id(&m), "x", 0x20, false, &n), -FS_EROFS);
    vol_close(&m);
    unlink(img_path("pull.img"));
    puts("removal: a pulled stick stays dirty and mounts read-only; synced data survives");
}

/* 64 GiB sparse volumes: a file larger than 4 GiB, millions of clusters. */
static void case_big(void)
{
    struct vol m;
    mkimg("big.img", "64G", "");
    mount_rw(&m, "big.img");
    struct fs_ro_space sp; MUST(!m.v.ops->space(&m.v, &sp));
    printf("big (default): cluster %u, %llu clusters\n", sp.cluster_bytes, (unsigned long long)sp.total_clusters);
    uint64_t free0 = free_bytes(&m), root = root_id(&m);
    uint64_t f = create(&m, root, "larger than 4 GiB.bin", false);
    const uint64_t size = (4ull << 30) + (2u << 20), off = (4ull << 30) + 4093;
    write_pattern(&m, f, 0, 1u << 20, 50);
    EQ(fs_ro_resize(&m.v, f, size), 0);
    EQ(size_of(&m, f), size);
    expect(&m, f, off, 65536, -1);           /* beyond ValidDataLength */
    expect(&m, f, size - 100, 100, -1);
    CHECK(free0 - free_bytes(&m) >= size);
    vol_close(&m);
    fsck_clean("big.img", "big: 4 GiB + 2 MiB file by resize");
    /* Mark the whole file valid (the bytes are the sparse image's zeros), as
     * a stick written by another system would carry it. */
    int fd = open(img_path("big.img"), O_RDWR); MUST(fd >= 0);
    uint64_t heap; unsigned cb; uint8_t set[19 * 32];
    off_t at = entry_offset(fd, f, &heap, &cb);
    MUST(pread(fd, set, 64, at) == 64);
    MUST(set[0] == 0x85 && set[32] == 0xc0 && set[33] == 0x03); /* NoFatChain */
    unsigned bytes = (set[1] + 1u) * 32u; MUST(bytes <= sizeof(set) && pread(fd, set, bytes, at) == (ssize_t)bytes);
    EQ(rd64(set + 32 + 24), size);
    wr64(set + 32 + 8, size);
    uint16_t c = set_checksum(set, bytes); set[2] = (uint8_t)c; set[3] = (uint8_t)(c >> 8);
    MUST(pwrite(fd, set, bytes, at) == (ssize_t)bytes);
    uint32_t start = rd32(set + 32 + 20);
    close(fd);
    fsck_clean("big.img", "big: ValidDataLength = DataLength");
    mount_rw(&m, "big.img");
    f = id_of(&m, "larger than 4 GiB.bin");
    write_pattern(&m, f, off, 8192, 51);
    expect(&m, f, off, 8192, 51); expect(&m, f, off - 4093, 4093, -1); expect(&m, f, 0, 1u << 20, 50);
    write_pattern(&m, f, size - 1000, 1000, 52); expect(&m, f, size - 1000, 1000, 52);
    vol_close(&m);
    fsck_clean("big.img", "big: writes above 4 GiB");
    /* the bytes are where the cluster arithmetic puts them */
    fd = open(img_path("big.img"), O_RDONLY); MUST(fd >= 0);
    uint8_t *b = malloc(8192), *w = malloc(8192); MUST(b && w);
    MUST(pread(fd, b, 8192, (off_t)(heap + (uint64_t)(start - 2) * cb + off)) == 8192);
    fill(w, off, 8192, 51); EQ(memcmp(b, w, 8192), 0);
    free(b); free(w); close(fd);
    mount_rw(&m, "big.img");
    f = id_of(&m, "larger than 4 GiB.bin");
    expect(&m, f, off, 8192, 51);
    EQ(fs_ro_resize(&m.v, f, 3ull << 30), 0); EQ(size_of(&m, f), 3ull << 30);
    EQ(fs_ro_resize(&m.v, f, 0), 0);
    EQ(fs_ro_remove(&m.v, root_id(&m), "larger than 4 GiB.bin"), 0);
    EQ(free_bytes(&m), free0);
    vol_close(&m);
    fsck_clean("big.img", "big: truncate and remove");
    unlink(img_path("big.img"));
    /* 4 KiB clusters on 64 GiB: a 2 MiB allocation bitmap (4096 sectors) */
    mkimg("big4k.img", "64G", "-c 4K");
    mount_rw(&m, "big4k.img");
    MUST(!m.v.ops->space(&m.v, &sp));
    printf("big -c 4K: cluster %u, %llu clusters\n", sp.cluster_bytes, (unsigned long long)sp.total_clusters);
    CHECK(sp.total_clusters > 16000000u);
    uint64_t d = create(&m, root_id(&m), "photos", true), p = create(&m, d, "IMG_0001.JPG", false);
    write_pattern(&m, p, 0, 3u << 20, 60);
    vol_close(&m);
    fsck_clean("big4k.img", "big -c 4K: write");
    mount_rw(&m, "big4k.img");
    expect(&m, id_of(&m, "photos/IMG_0001.JPG"), 0, 3u << 20, 60);
    vol_close(&m);
    unlink(img_path("big4k.img"));
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: %s DIR probe|small|readonly|removal|full|medium|big\n", argv[0]); return 2; }
    workdir = argv[1];
    const char *c = argv[2];
    if (!strcmp(c, "probe")) case_probe();
    else if (!strcmp(c, "small")) case_small();
    else if (!strcmp(c, "readonly")) case_readonly();
    else if (!strcmp(c, "medium")) case_medium();
    else if (!strcmp(c, "big")) case_big();
    else if (!strcmp(c, "removal")) case_removal();
    else if (!strcmp(c, "full")) case_full();
    else { fprintf(stderr, "unknown case %s\n", c); return 2; }
    EQ(fs_host_memory_live(), 0); /* every page run and page given back */
    printf("exfat %s: %s (%d failures)\n", c, failures ? "FAIL" : "ok", failures);
    return failures ? 1 : 0;
}
