/* fx-usbstick round 4: the exfatprogs 1.4.5 mkfs.exfat port (exfat_mkfs_run,
 * src/kernel/fs/exfat/mkfs) on file-backed volumes. Each image is checked
 * with fsck.exfat -n (clean), compared byte for byte with the host's own
 * mkfs.exfat where the host tool can express the same command (the serial
 * and the fields it changes are normalized: the host's exfatprogs has no
 * -i), mounted through the Linux exFAT port (exfat_ops) for a write, and the
 * run's memory is checked for leaks. Usage: test_mkfs DIR CASE
 * (compare partition sector4k large label errors mount).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include "../fake.h"
#include "../../../../src/kernel/fs/exfat/exfat_mkfs_bridge.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int failures;
static const char *workdir;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define MUST(c) do { if (!(c)) { fprintf(stderr, "FATAL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fprintf(stderr, "FAIL %s:%d: %s == %lld, expected %lld\n", __FILE__, __LINE__, #a, _a, _b); failures++; } } while (0)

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
static void fsck_clean(const char *path, const char *what)
{
    char log[600]; snprintf(log, sizeof(log), "%s.fsck", path);
    int r = sh("fsck.exfat -n '%s' >'%s' 2>&1", path, log);
    bool clean = !r && !sh("grep -q ': clean' '%s'", log, "");
    if (!clean) { fprintf(stderr, "FAIL fsck.exfat -n %s (%s), exit %d:\n", path, what, r); sh("cat '%s' >&2", log, ""); failures++; }
    else printf("fsck.exfat -n %s: clean\n", what);
    unlink(log);
}

/* ---- the services over an image file --------------------------------------- */
struct img {
    int fd;
    uint64_t base;               /* volume offset in the file */
    unsigned writes, reads, flushes, allocs, live;
    unsigned fail_write_at, fail_alloc_at, fail_flush_at;
    int fail_error;
    bool reenter;
    int reenter_result;
};
static void *svc_alloc(void *ctx, uint32_t bytes)
{
    struct img *m = ctx;
    if (m->fail_alloc_at && ++m->allocs == m->fail_alloc_at) return NULL;
    if (!m->fail_alloc_at) m->allocs++;
    void *p = calloc(1, bytes);
    if (p) m->live++;
    return p;
}
static void svc_free(void *ctx, void *p, uint32_t bytes) { struct img *m = ctx; (void)bytes; free(p); m->live--; }
static int svc_read(void *ctx, uint64_t off, void *buf, uint32_t n)
{
    struct img *m = ctx; m->reads++;
    return pread(m->fd, buf, n, (off_t)(m->base + off)) == (ssize_t)n ? 0 : -5;
}
static const struct exfat_mkfs_services *svc_self;
static const struct exfat_mkfs_request *req_self;
static int svc_write(void *ctx, uint64_t off, const void *buf, uint32_t n)
{
    struct img *m = ctx;
    if (m->reenter) { m->reenter = false; m->reenter_result = exfat_mkfs_run(req_self, svc_self); }
    if (m->fail_write_at && ++m->writes == m->fail_write_at) return m->fail_error;
    if (!m->fail_write_at) m->writes++;
    return pwrite(m->fd, buf, n, (off_t)(m->base + off)) == (ssize_t)n ? 0 : -5;
}
static int svc_flush(void *ctx)
{
    struct img *m = ctx;
    if (m->fail_flush_at && ++m->flushes == m->fail_flush_at) return m->fail_error;
    if (!m->fail_flush_at) m->flushes++;
    return fsync(m->fd) ? -5 : 0;
}
static uint64_t svc_clock(void *ctx, bool monotonic) { (void)ctx; return monotonic ? 5000000000ull : 1795348800000000000ull; }
static void svc_log(void *ctx, const char *line) { (void)ctx; printf("  mkfs.exfat: %s\n", line); }

static int format(struct img *m, const char *path, uint64_t file_bytes, struct exfat_mkfs_request r)
{
    unlink(path);
    m->fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    MUST(m->fd >= 0);
    MUST(!ftruncate(m->fd, (off_t)file_bytes));
    m->base = r.start_bytes;
    struct exfat_mkfs_services s = { m, svc_alloc, svc_free, svc_read, svc_write, svc_flush, svc_clock, svc_log };
    svc_self = &s; req_self = &r;
    int e = exfat_mkfs_run(&r, &s);
    EQ(exfat_mkfs_leaked_blocks(), 0);
    EQ(m->live, 0);
    close(m->fd);
    return e;
}
static uint64_t rd(const char *path, uint64_t off, unsigned n)
{
    uint8_t b[8] = { 0 };
    int fd = open(path, O_RDONLY); MUST(fd >= 0);
    MUST(pread(fd, b, n, (off_t)off) == (ssize_t)n);
    close(fd);
    uint64_t v = 0;
    for (unsigned i = n; i--;) v = v << 8 | b[i];
    return v;
}
/* Byte comparison with the host's mkfs.exfat on a same-size file. The host
 * exfatprogs (1.4.x without -i) picks its own serial: both images get the
 * port's serial written back and their boot checksums recomputed.
 * PercentInUse (boot byte 112, outside the checksum) is set to FFh in both:
 * exfatprogs 1.4.4 writes FFh, "unknown" (NEWS: "mark the percentage of used
 * clusters as unknown until it is calculated"), 1.4.3 and older write 0. */
static void compare_with_host(const char *ours, uint64_t offset, uint64_t bytes, unsigned bps, const char *label)
{
    char *theirs = img_path("host.img");
    unlink(theirs);
    char size[32]; snprintf(size, sizeof(size), "%llu", (unsigned long long)bytes);
    MUST(!sh("truncate -s %s '%s'", size, theirs));
    char opts[256];
    snprintf(opts, sizeof(opts), "mkfs.exfat -q -P none %s%s%s%s%s '%%s' >/dev/null", bps != 512 ? "-s " : "",
             bps != 512 ? (bps == 4096 ? "4096" : bps == 2048 ? "2048" : "1024") : "",
             label ? " -L \"" : "", label ? label : "", label ? "\"" : "");
    MUST(!sh(opts, theirs, ""));
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "python3 -I -c 'import sys\n"
             "def norm(p, off, n, bps, serial):\n"
             "  f=open(p,\"r+b\")\n"
             "  for region in (0,12):\n"
             "    f.seek(off+region*bps+100); f.write(serial)\n"
             "    f.seek(off+region*bps+64); f.write(bytes(8))\n"
             "    f.seek(off+region*bps+112); f.write(bytes([255]))\n"
             "    f.seek(off+region*bps); s=bytearray(f.read(11*bps)); c=0\n"
             "    for i,x in enumerate(s):\n"
             "      if i in (106,107,112): continue\n"
             "      c=((c>>1)|((c&1)<<31))+x & 0xffffffff\n"
             "    f.write(c.to_bytes(4,\"little\")*(bps//4))\n"
             "  f.close()\n"
             "a=sys.argv[1]; aoff=int(sys.argv[2]); b=sys.argv[3]; n=int(sys.argv[4]); bps=int(sys.argv[5])\n"
             "f=open(a,\"rb\"); f.seek(aoff+100); serial=f.read(4); f.close()\n"
             "norm(a,aoff,n,bps,serial); norm(b,0,n,bps,serial)\n"
             "fa=open(a,\"rb\"); fb=open(b,\"rb\"); fa.seek(aoff); left=n; at=0\n"
             "while left:\n"
             "  k=min(left,1<<20); x=fa.read(k); y=fb.read(k)\n"
             "  if x!=y:\n"
             "    i=next(j for j in range(k) if x[j]!=y[j]); print(\"differs at volume byte\",at+i); sys.exit(1)\n"
             "  left-=k; at+=k\n"
             "' '%%s' %llu '%%s' %llu %u", (unsigned long long)offset, (unsigned long long)bytes, bps);
    int r = sh(cmd, ours, theirs);
    if (r) { fprintf(stderr, "FAIL %s differs from the host mkfs.exfat image\n", ours); failures++; }
    else printf("byte-identical to host mkfs.exfat (serial normalized): %s %llu bytes, %u-byte sectors%s%s\n",
                ours, (unsigned long long)bytes, bps, label ? ", label " : "", label ? label : "");
    unlink(theirs);
}

/* ---- the Linux exFAT port mounts it and writes a file ----------------------- */
static void mount_and_write(const char *path)
{
    struct fake fake; struct block_cache cache; struct fs_ro_volume v;
    memset(&v, 0, sizeof(v));
    MUST(!fake_open(&fake, path));
    MUST(!cache_init(&cache, 8u * 1024u * 1024u));
    int e = fs_ro_mount(&v, &exfat_ops, &cache, &fake.dev, 0, fake.dev.capacity);
    if (e) fprintf(stderr, "mount: %d (%s)\n", e, v.diagnostic ? v.diagnostic : "");
    EQ(e, 0);
    if (!e) {
        CHECK(v.writable);
        struct fs_ro_node root, n;
        MUST(!v.ops->root(&v, &root));
        EQ(fs_ro_create(&v, root.id, "Formatted by CiukiOS.txt", 0x20, false, &n), 0);
        static const char text[] = "exFAT made by the exfatprogs 1.4.5 port";
        size_t done = 0;
        EQ(fs_ro_write(&v, n.id, 0, text, sizeof(text) - 1, &done), 0);
        EQ(done, sizeof(text) - 1);
        EQ(fs_ro_sync(&v), 0);
        fs_ro_unmount(&v);
    }
    cache_destroy(&cache);
    fake_close(&fake);
}

static struct exfat_mkfs_request req(uint64_t bytes, unsigned bps, const char *label)
{
    return (struct exfat_mkfs_request){ .bytes = bytes, .sector_size = bps, .serial = 0x1ce2c105u, .removable = true,
                                        .label = label };
}

static void case_compare(void)
{
    static const struct { uint64_t bytes; const char *label; } sizes[] = {
        { 8ull << 20, NULL }, { 64ull << 20, "CIUKI" }, { 300ull << 20, "STICK" }, { 1ull << 30, "Mixed Case" },
    };
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        struct img m = { 0 };
        char *p = img_path("port.img");
        EQ(format(&m, p, sizes[i].bytes, req(sizes[i].bytes, 512, sizes[i].label)), 0);
        EQ(rd(p, 100, 4), 0x1ce2c105u);   /* -i */
        EQ(rd(p, 64, 8), 0);              /* PartitionOffset of a whole medium */
        CHECK(m.flushes >= 1);
        fsck_clean(p, "whole medium");
        compare_with_host(p, 0, sizes[i].bytes, 512, sizes[i].label);
        unlink(p);
    }
}
/* A partition at 1 MiB and one at the old CHS-aligned sector 63: mkfs.exfat
 * aligns the FAT and the cluster heap to 1 MiB of the disk (sysfs start) and
 * writes PartitionOffset. */
static void case_partition(void)
{
    static const uint64_t starts[] = { 1ull << 20, 63ull * 512 };
    for (unsigned i = 0; i < 2; i++) {
        struct img m = { 0 };
        char *p = img_path("disk.img");
        uint64_t bytes = 128ull << 20;
        struct exfat_mkfs_request r = req(bytes, 512, "PART");
        r.partition = true; r.start_bytes = starts[i];
        EQ(format(&m, p, starts[i] + bytes, r), 0);
        EQ(rd(p, starts[i] + 64, 8), starts[i] / 512);
        uint64_t fat = rd(p, starts[i] + 80, 4), heap = rd(p, starts[i] + 88, 4);
        EQ((starts[i] + fat * 512) % (1u << 20), 0);
        EQ((starts[i] + heap * 512) % (1u << 20), 0);
        char *v = img_path("volume.img");
        char skip[32], count[32];
        snprintf(skip, sizeof(skip), "%llu", (unsigned long long)(starts[i] / 512));
        snprintf(count, sizeof(count), "skip=%llu count=%llu", (unsigned long long)(starts[i] / 512),
                 (unsigned long long)(bytes / 512));
        char cmd[1024]; snprintf(cmd, sizeof(cmd), "dd if='%%s' of='%%s' bs=512 %s status=none", count);
        MUST(!sh(cmd, p, v));
        fsck_clean(v, i ? "partition at sector 63" : "partition at 1 MiB");
        if (!i) compare_with_host(p, starts[i], bytes, 512, "PART");
        unlink(v); unlink(p);
    }
}
static void case_sector4k(void)
{
    struct img m = { 0 };
    char *p = img_path("s4k.img");
    uint64_t bytes = 512ull << 20;
    EQ(format(&m, p, bytes, req(bytes, 4096, "FOURK")), 0);
    EQ(rd(p, 108, 1), 12);               /* BytesPerSectorShift */
    EQ(rd(p, 109, 1), 3);                /* 32 KiB clusters: 8 sectors */
    fsck_clean(p, "4 KiB sectors");
    compare_with_host(p, 0, bytes, 4096, "FOURK");
    unlink(p);
}
/* A 64 GiB stick, as shipped: 128 KiB clusters (Microsoft's exFAT default
 * above 32 GiB, exfatprogs exfat_set_default_cluster_size). */
static void case_large(void)
{
    struct img m = { 0 };
    char *p = img_path("big.img");
    uint64_t bytes = 64ull << 30;
    EQ(format(&m, p, bytes, req(bytes, 512, "STICK64")), 0);
    EQ(rd(p, 109, 1), 8);                /* 2^8 sectors of 512 = 128 KiB */
    EQ(rd(p, 72, 8), bytes / 512);       /* VolumeLength */
    fsck_clean(p, "64 GiB");
    compare_with_host(p, 0, bytes, 512, "STICK64");
    mount_and_write(p);
    fsck_clean(p, "64 GiB after a write by the exFAT port");
    unlink(p);
}
/* The label: UTF-8 to UTF-16 (exfat_utf16_enc), at most 11 units. */
static void case_label(void)
{
    struct img m = { 0 };
    char *p = img_path("label.img");
    EQ(format(&m, p, 32ull << 20, req(32ull << 20, 512, "Ciuki\xc3\xa8 \xe2\x82\xac")), 0); /* "Ciukiè €" */
    fsck_clean(p, "UTF-8 label");
    EQ(sh("exfatlabel '%s' 2>/dev/null | grep -q 'Ciuki\xc3\xa8 \xe2\x82\xac'", p, ""), 0);
    memset(&m, 0, sizeof(m));
    EQ(format(&m, p, 32ull << 20, req(32ull << 20, 512, "ABCDEFGHIJKL")), -22); /* 12 units: E2BIG */
    EQ(m.writes, 0);
    memset(&m, 0, sizeof(m));
    EQ(format(&m, p, 32ull << 20, req(32ull << 20, 512, "bad\xff")), -22);     /* not UTF-8 */
    EQ(m.writes, 0);
    unlink(p);
}
static void case_errors(void)
{
    char *p = img_path("err.img");
    uint64_t bytes = 64ull << 20;
    struct img m = { 0 };
    /* Too small for a 1 MiB-aligned FAT and heap. */
    EQ(format(&m, p, 1ull << 20, req(1ull << 20, 512, NULL)), -22);
    EQ(m.writes, 0);
    /* Bad requests. */
    struct exfat_mkfs_services none = { 0 };
    struct exfat_mkfs_request r = req(bytes, 768, NULL);
    EQ(exfat_mkfs_run(&r, &none), -22);
    /* A write error ends the run with that error, whichever write it is. */
    for (unsigned at = 1; at <= 12; at++) {
        memset(&m, 0, sizeof(m)); m.fail_write_at = at; m.fail_error = -1234;
        EQ(format(&m, p, bytes, req(bytes, 512, "X")), -1234);
    }
    memset(&m, 0, sizeof(m)); m.fail_flush_at = 1; m.fail_error = -4321;
    EQ(format(&m, p, bytes, req(bytes, 512, "X")), -4321);
    /* Every allocation failing in turn: -ENOMEM, nothing leaked. */
    unsigned total;
    { memset(&m, 0, sizeof(m)); EQ(format(&m, p, bytes, req(bytes, 512, "X")), 0); total = m.allocs; }
    CHECK(total >= 4);
    for (unsigned at = 1; at <= total; at++) {
        memset(&m, 0, sizeof(m)); m.fail_alloc_at = at;
        EQ(format(&m, p, bytes, req(bytes, 512, "X")), -12);
    }
    /* One run at a time. */
    memset(&m, 0, sizeof(m)); m.reenter = true;
    EQ(format(&m, p, bytes, req(bytes, 512, "X")), 0);
    EQ(m.reenter_result, -16);
    /* Runs keep no state: a run after the failures above is a fresh one. */
    memset(&m, 0, sizeof(m));
    EQ(format(&m, p, bytes, req(bytes, 512, "AFTER")), 0);
    fsck_clean(p, "after failed runs");
    compare_with_host(p, 0, bytes, 512, "AFTER");
    unlink(p);
}
static void case_mount(void)
{
    struct img m = { 0 };
    char *p = img_path("mount.img");
    uint64_t bytes = 256ull << 20;
    EQ(format(&m, p, bytes, req(bytes, 512, "MOUNTED")), 0);
    mount_and_write(p);
    fsck_clean(p, "after a write by the exFAT port");
    EQ(sh("exfatlabel '%s' 2>/dev/null | grep -q MOUNTED", p, ""), 0);
    unlink(p);
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: test_mkfs DIR CASE\n"); return 2; }
    workdir = argv[1];
    const char *c = argv[2];
    if (!strcmp(c, "compare")) case_compare();
    else if (!strcmp(c, "partition")) case_partition();
    else if (!strcmp(c, "sector4k")) case_sector4k();
    else if (!strcmp(c, "large")) case_large();
    else if (!strcmp(c, "label")) case_label();
    else if (!strcmp(c, "errors")) case_errors();
    else if (!strcmp(c, "mount")) case_mount();
    else { fprintf(stderr, "unknown case %s\n", c); return 2; }
    if (failures) { fprintf(stderr, "mkfs %s: %d failure(s)\n", c, failures); return 1; }
    printf("mkfs %s: PASS\n", c);
    return 0;
}
