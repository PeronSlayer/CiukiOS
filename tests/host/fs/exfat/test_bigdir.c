/* fx-usbstick round 2: directories of any size through the production fs_ro
 * views (no entry limit, no view-count limit, memory-bounded) and the exFAT
 * port's snapshot. Usage: test_bigdir DIR CASE, run by run.sh:
 *   views   synthetic provider: 100,000 entries, 255-character names, 300
 *           directories (least recently used views released), a listing
 *           that survives the eviction of its own view;
 *   budget  a 16 MiB host memory model: a directory past the page budget
 *           fails with ENOMEM (never truncated) and gives every page back;
 *   bigdir  an exfatprogs image with 10,000 files in one folder written by
 *           the port: listed exactly once, sorted, unique aliases, lookups
 *           of the first/middle/last name and alias, the driver snapshot's
 *           pages back at the end of the listing, enumeration while files
 *           are added and removed, fsck.exfat -n clean, remount.
 * Every case ends with every page given back (fs_host_memory_live() == 0).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
#include "../fake.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>

static int failures;
static const char *workdir;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define MUST(c) do { if (!(c)) { fprintf(stderr, "FATAL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fprintf(stderr, "FAIL %s:%d: %s == %lld, expected %lld\n", __FILE__, __LINE__, #a, _a, _b); failures++; } } while (0)

static int byte_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
/* Every listed name exactly once, in UTF-8 byte order, aliases unique. */
static void check_listing(struct fs_ro_volume *v, uint64_t dir, char **want, unsigned count, const char *what)
{
    char **names = calloc(count + 1u, sizeof(char *)), **aliases = calloc(count + 1u, sizeof(char *));
    MUST(names && aliases);
    uint32_t cursor = 0; struct fs_ro_node n; unsigned k = 0; int e;
    while (!(e = fs_ro_next(v, dir, &cursor, &n))) {
        if (k == count) { k++; break; }
        names[k] = strdup(n.name); aliases[k] = strdup(n.alias); MUST(names[k] && aliases[k]);
        CHECK(n.alias[0]);
        if (k) CHECK(strcmp(names[k - 1], names[k]) < 0);
        k++;
    }
    EQ(k, count); if (k <= count) EQ(e, -FS_ENOENT);
    if (k > count) k = count;
    char **sorted = malloc(count * sizeof(char *)); MUST(sorted);
    memcpy(sorted, want, count * sizeof(char *)); qsort(sorted, count, sizeof(char *), byte_cmp);
    unsigned same = 0; for (unsigned i = 0; i < k; i++) same += !strcmp(names[i], sorted[i]);
    EQ(same, count);
    qsort(aliases, k, sizeof(char *), byte_cmp);
    unsigned dup = 0; for (unsigned i = 1; i < k; i++) dup += !strcmp(aliases[i - 1], aliases[i]);
    EQ(dup, 0);
    printf("%s: %u entries listed once, sorted, %u unique aliases\n", what, k, k - dup);
    for (unsigned i = 0; i < k; i++) { free(names[i]); free(aliases[i]); }
    free(names); free(aliases); free(sorted);
}

/* ---- a synthetic provider --------------------------------------------------
 * Directory 1 holds `big` entries; directories 2.. hold 3 entries each.
 * Names: "Entry %07u with a long name.dat" (one NAME~n stem), or 255
 * three-byte characters when `wide`. */
static unsigned big, enumerations; static bool wide;
static void synth_name(unsigned dir, unsigned i, char *out, size_t cap)
{
    if (dir == 1 && wide) {
        /* 255 CJK characters (U+4E00 + ...), the longest name the VFS holds. */
        size_t o = 0; unsigned x = i;
        for (unsigned c = 0; c < 255; c++) {
            unsigned ch = 0x4e00u + (c < 8 ? (x >> (c * 2)) & 3u : c % 64u);
            out[o++] = (char)(0xe0 | ch >> 12); out[o++] = (char)(0x80 | (ch >> 6 & 63)); out[o++] = (char)(0x80 | (ch & 63));
        }
        out[o] = 0; (void)cap;
        return;
    }
    if (dir == 1) snprintf(out, cap, "Entry %07u with a long name.dat", i);
    else snprintf(out, cap, "file %u of dir %u.txt", i, dir);
}
static uint32_t s_generation(struct fs_ro_volume *v) { (void)v; return 1; }
static int s_readdir(struct fs_ro_volume *v, uint64_t dir, struct fs_ro_cursor *c, struct fs_ro_node *n)
{
    (void)v; unsigned count = dir == 1 ? big : 3u, i = (unsigned)c->opaque[0];
    if (!i && dir == 1) enumerations++; /* listings of the big directory */
    if (i >= count) return -FS_ENOENT;
    c->opaque[0]++;
    /* Reverse provider order: the view sorts. Entry j has id dir:j+1. */
    unsigned j = count - 1u - i;
    memset(n, 0, sizeof(*n)); n->id = dir << 32 | (j + 1u); n->parent = dir; n->size = j;
    synth_name((unsigned)dir, j, n->name, sizeof(n->name));
    return 0;
}
static const struct fs_ro_ops synth_ops = { .name = "synth", .readdir = s_readdir, .generation = s_generation };
static struct blkdev synth_dev;
static struct block_cache synth_cache;
static void synth_volume(struct fs_ro_volume *v)
{
    memset(v, 0, sizeof(*v));
    v->ops = &synth_ops; v->dev = &synth_dev; v->cache = &synth_cache; v->mounted = true; v->mount_generation = 1;
}
/* fs_ro_unmount with a driver unmount that holds nothing: the views go. */
static void s_unmount(struct fs_ro_volume *v) { (void)v; }
static const struct fs_ro_ops synth_unmount_ops = { .name = "synth", .readdir = s_readdir, .generation = s_generation, .unmount = s_unmount };
static void views_release(struct fs_ro_volume *v) { v->ops = &synth_unmount_ops; fs_ro_unmount(v); v->ops = &synth_ops; }

static void case_views(void)
{
    MUST(!cache_init(&synth_cache, 1u << 20));
    unsigned base = fs_host_memory_live();
    struct fs_ro_volume v; synth_volume(&v);
    /* 100,000 entries in one directory. */
    big = 100000; wide = false; enumerations = 0;
    char **want = malloc(big * sizeof(char *)); MUST(want);
    for (unsigned i = 0; i < big; i++) { char b[64]; synth_name(1, i, b, sizeof(b)); want[i] = strdup(b); MUST(want[i]); }
    check_listing(&v, 1, want, big, "views 100000");
    EQ(enumerations, 1);
    unsigned pages = fs_host_memory_live() - base;
    printf("views 100000: %u pages (%.1f bytes per entry) while cached\n", pages, pages * 4096.0 / big);
    struct fs_ro_node n; char alias[40];
    for (unsigned k = 0; k < 3; k++) {
        unsigned i = k == 0 ? 0 : k == 1 ? big / 2 : big - 1;
        CHECK(!fs_ro_lookup(&v, 1, want[i], &n) && n.id == (1ull << 32 | (i + 1u)) && !strcmp(n.name, want[i]));
        snprintf(alias, sizeof(alias), "%s", n.alias);
        struct fs_ro_node by_alias; CHECK(!fs_ro_lookup(&v, 1, alias, &by_alias) && by_alias.id == n.id);
        printf("views 100000: lookup #%u %s alias %s\n", i, want[i], alias);
    }
    /* Case-insensitive lookup of the last name. */
    char upper[64]; snprintf(upper, sizeof(upper), "ENTRY %07u WITH A LONG NAME.DAT", big - 1u);
    CHECK(!fs_ro_lookup(&v, 1, upper, &n) && n.id == (1ull << 32 | big));
    CHECK(fs_ro_lookup(&v, 1, "Entry 9999999 with a long name.dat", &n) == -FS_ENOENT);
    EQ(enumerations, 1);
    for (unsigned i = 0; i < big; i++) free(want[i]);
    free(want);
    views_release(&v); EQ(fs_host_memory_live(), base);

    /* 10,000 names of 255 three-byte characters: the worst case per entry. */
    synth_volume(&v); big = 10000; wide = true; enumerations = 0;
    uint32_t cursor = 0; unsigned k = 0; int e;
    while (!(e = fs_ro_next(&v, 1, &cursor, &n))) { CHECK(strlen(n.name) == 765 && n.alias[0]); k++; }
    EQ(k, big); EQ(e, -FS_ENOENT); EQ(enumerations, 1);
    pages = fs_host_memory_live() - base;
    printf("views 10000 x 255 CJK characters: %u pages (%.1f bytes per entry) while cached\n", pages, pages * 4096.0 / big);
    views_release(&v); EQ(fs_host_memory_live(), base);

    /* 300 directories: the old 32-view limit failed the 33rd with ENOSPC. */
    synth_volume(&v); big = 500; wide = false;
    char first_alias[3][40];
    for (unsigned d = 2; d < 302; d++) {
        char name[64]; synth_name(d, 1, name, sizeof(name));
        e = fs_ro_lookup(&v, d, name, &n);
        CHECK(!e); if (e) { fprintf(stderr, "dir %u: %d\n", d, e); break; }
        if (d < 5) snprintf(first_alias[d - 2], 40, "%s", n.alias);
        CHECK(v.view_count <= FS_RO_VIEW_CACHE);
    }
    EQ(v.view_count, FS_RO_VIEW_CACHE);
    for (unsigned d = 2; d < 5; d++) {   /* released, rebuilt: same alias */
        char name[64]; synth_name(d, 1, name, sizeof(name));
        CHECK(!fs_ro_lookup(&v, d, name, &n) && !strcmp(n.alias, first_alias[d - 2]));
    }
    /* A listing whose view is released between steps continues where it
     * was: the rebuilt view has the same order. */
    cursor = 0; k = 0; enumerations = 0; char prev[FS_NAME_BYTES] = "";
    while (!(e = fs_ro_next(&v, 1, &cursor, &n))) {
        CHECK(strcmp(prev, n.name) < 0); snprintf(prev, sizeof(prev), "%s", n.name); k++;
        if (k % 50 == 0)
            for (unsigned d = 100; d < 100 + FS_RO_VIEW_CACHE + 2; d++) { char name[64]; synth_name(d, 0, name, sizeof(name)); CHECK(!fs_ro_lookup(&v, d, name, &n)); }
    }
    EQ(k, big); EQ(e, -FS_ENOENT);
    CHECK(enumerations >= big / 50u);   /* the view was released and rebuilt every 50 steps */
    printf("views: 300 directories, %u views cached, a 500-entry listing rebuilt %u times stayed in order\n", v.view_count, enumerations);
    views_release(&v); EQ(fs_host_memory_live(), base);
    cache_destroy(&synth_cache);
}

static void case_budget(void)
{
    /* 16 MiB of NORMAL memory: the budget is a quarter of the free pages. */
    fs_host_memory_configure(4096, 0);
    MUST(!cache_init(&synth_cache, 1u << 20));
    unsigned base = fs_host_memory_live();
    uint32_t budget = fs_ro_page_budget();
    struct fs_ro_volume v; synth_volume(&v);
    big = 200000; wide = false;
    struct fs_ro_node n; uint32_t cursor = 0;
    int e = fs_ro_next(&v, 1, &cursor, &n);
    EQ(e, -FS_ENOMEM); EQ(cursor, 0); EQ(v.view_count, 0);
    EQ(fs_host_memory_live(), base);
    printf("budget: 200000 entries over the %u-page budget: ENOMEM, nothing listed, every page back\n", budget);
    big = 5000; unsigned k = 0;
    while (!(e = fs_ro_next(&v, 1, &cursor, &n))) k++;
    EQ(k, big); EQ(e, -FS_ENOENT);
    printf("budget: 5000 entries listed afterwards (%u pages)\n", fs_host_memory_live() - base);
    views_release(&v); EQ(fs_host_memory_live(), base);
    cache_destroy(&synth_cache);
}

/* ---- exFAT ------------------------------------------------------------------ */
struct vol { struct fake fake; struct block_cache cache; struct fs_ro_volume v; };
static char path_buf[600];
static const char *img(void) { snprintf(path_buf, sizeof(path_buf), "%s/bigdir-exfat.img", workdir); return path_buf; }
static int sh(const char *cmd)
{
    int r = system(cmd);
    return WIFEXITED(r) ? WEXITSTATUS(r) : 255;
}
static void mount_rw(struct vol *m)
{
    memset(m, 0, sizeof(*m));
    MUST(!fake_open(&m->fake, img()));
    MUST(!cache_init(&m->cache, 8u * 1024u * 1024u));
    int e = fs_ro_mount(&m->v, &exfat_ops, &m->cache, &m->fake.dev, 0, m->fake.dev.capacity);
    if (e) fprintf(stderr, "mount: %d (%s)\n", e, m->v.diagnostic ? m->v.diagnostic : "");
    MUST(!e && m->v.writable);
}
static void vol_close(struct vol *m)
{
    if (m->v.mounted) fs_ro_unmount(&m->v);
    cache_destroy(&m->cache); fake_close(&m->fake);
}
static void fsck_clean(const char *when)
{
    char cmd[1400];
    snprintf(cmd, sizeof(cmd), "fsck.exfat -n '%s' > '%s.fsck' 2>&1 && grep -q ': clean' '%s.fsck'", img(), img(), img());
    int r = sh(cmd);
    if (r) { snprintf(cmd, sizeof(cmd), "cat '%s.fsck' >&2", img()); sh(cmd); }
    CHECK(!r);
    printf("fsck.exfat -n after %s: %s\n", when, r ? "NOT clean" : "clean");
    snprintf(cmd, sizeof(cmd), "rm -f '%s.fsck'", img()); sh(cmd);
}
#define FILES 10000u
static void bigname(unsigned i, char *out, size_t cap)
{
    /* Mixed as on a camera stick: 8.3 names, long names sharing one NAME~n
     * stem, and a non-ASCII long name every 1000 files. */
    if (i % 1000 == 999) snprintf(out, cap, "Fotograf\xc3\xad" "a \xc3\xb1 %05u.jpg", i);
    else if (i % 2) snprintf(out, cap, "Holiday photo %05u.jpeg", i);
    else snprintf(out, cap, "DSC%05u.JPG", i);
}
static uint64_t lookup_id(struct vol *m, uint64_t dir, const char *name)
{
    struct fs_ro_node n; int e = fs_ro_lookup(&m->v, dir, name, &n);
    if (e) fprintf(stderr, "lookup %s: %d\n", name, e);
    MUST(!e); return n.id;
}
static unsigned seen_index(const char *name)
{
    const char *p = name + strlen(name);
    while (p > name && p[-1] != ' ' && !(p[-1] == 'C' && p - name == 3)) p--;
    return (unsigned)strtoul(p, 0, 10);
}
static void case_bigdir(void)
{
    char cmd[1400];
    snprintf(cmd, sizeof(cmd), "rm -f '%s' && truncate -s 256M '%s' && mkfs.exfat -q -P none -c 4K '%s' >/dev/null", img(), img(), img());
    MUST(!sh(cmd));
    struct vol m; mount_rw(&m);
    struct fs_ro_node root, n; MUST(!m.v.ops->root(&m.v, &root));
    MUST(!fs_ro_create(&m.v, root.id, "DCIM", 0, true, &n));
    uint64_t dcim = n.id;
    char **want = calloc(FILES + 64u, sizeof(char *)); MUST(want);
    for (unsigned i = 0; i < FILES; i++) {
        char name[96]; bigname(i, name, sizeof(name)); want[i] = strdup(name); MUST(want[i]);
        int e = fs_ro_create(&m.v, dcim, name, 0x20, false, &n);
        if (e) { fprintf(stderr, "create %s: %d\n", name, e); MUST(0); }
        if (i % 1000 == 0) { size_t done; char data[32]; int len = snprintf(data, sizeof(data), "file %05u\n", i);
            MUST(!fs_ro_write(&m.v, n.id, 0, data, (size_t)len, &done) && done == (size_t)len); }
    }
    MUST(!fs_ro_sync(&m.v));
    printf("bigdir: %u files created in DCIM by the port\n", FILES);

    /* The driver's snapshot is given back when its listing ends. */
    unsigned before = fs_host_memory_live(), peak = 0;
    struct fs_ro_cursor c = { { 0 } }; unsigned listed = 0; int e;
    while (!(e = m.v.ops->readdir(&m.v, dcim, &c, &n))) {
        listed++;
        unsigned live = fs_host_memory_live(); if (live > peak) peak = live;
    }
    EQ(e, -FS_ENOENT); EQ(listed, FILES); EQ(fs_host_memory_live(), before);
    printf("bigdir: driver snapshot %u pages for %u entries, all back after the listing\n", peak - before, listed);

    /* The view: every name once, sorted, unique aliases. */
    before = fs_host_memory_live();
    check_listing(&m.v, dcim, want, FILES, "bigdir exFAT");
    printf("bigdir: view %u pages while cached\n", fs_host_memory_live() - before);
    char **sorted = malloc(FILES * sizeof(char *)); MUST(sorted);
    memcpy(sorted, want, FILES * sizeof(char *)); qsort(sorted, FILES, sizeof(char *), byte_cmp);
    const char *probe[3] = { sorted[0], sorted[FILES / 2], sorted[FILES - 1] };
    for (unsigned k = 0; k < 3; k++) {
        CHECK(!fs_ro_lookup(&m.v, dcim, probe[k], &n) && !strcmp(n.name, probe[k]));
        struct fs_ro_node a; CHECK(!fs_ro_lookup(&m.v, dcim, n.alias, &a) && a.id == n.id);
        printf("bigdir: lookup %s alias %s\n", probe[k], n.alias);
    }
    CHECK(!fs_ro_lookup(&m.v, dcim, "dsc05000.jpg", &n) && !strcmp(n.name, "DSC05000.JPG"));
    char data[32]; size_t got = 0;
    CHECK(!fs_ro_read(&m.v, lookup_id(&m, dcim, "DSC05000.JPG"), 0, data, sizeof(data), &got) && got == 11 && !memcmp(data, "file 05000\n", 11));

    /* Enumeration while files are added and removed, as today: a mutation
     * drops the views; the cursor is a position in the rebuilt sorted view.
     * Additions after the cursor and removals of names not yet returned:
     * every name listed exactly once. */
    unsigned *count = calloc(FILES + 64u, sizeof(unsigned)); MUST(count);
    uint32_t cursor = 0; unsigned added = 0;
    for (unsigned k = 0; k < 4000; k++) { MUST(!fs_ro_next(&m.v, dcim, &cursor, &n)); count[seen_index(n.name)]++; }
    for (unsigned k = 0; k < 50; k++) {
        char name[64]; snprintf(name, sizeof(name), "zz new %02u.txt", k);
        MUST(!fs_ro_create(&m.v, dcim, name, 0x20, false, &n)); want[FILES + k] = strdup(name); added++;
        MUST(!fs_ro_remove(&m.v, dcim, sorted[6000 + k]));
    }
    unsigned extra = 0, removed_seen = 0;
    while (!(e = fs_ro_next(&m.v, dcim, &cursor, &n))) {
        if (!strncmp(n.name, "zz new ", 7)) { extra++; continue; }
        unsigned i = seen_index(n.name); MUST(i < FILES); count[i]++;
        for (unsigned k = 0; k < 50; k++) if (!strcmp(n.name, sorted[6000 + k])) removed_seen++;
    }
    EQ(e, -FS_ENOENT); EQ(extra, added); EQ(removed_seen, 0);
    unsigned once = 0, twice = 0;
    for (unsigned i = 0; i < FILES; i++) { once += count[i] == 1; twice += count[i] > 1; }
    EQ(once, FILES - 50); EQ(twice, 0);
    printf("bigdir: listing with 50 additions and 50 removals ahead of the cursor: %u names once, %u added once, 0 removed listed\n", once, extra);
    /* Removals of names already returned shift the rebuilt view's positions
     * (today's index cursor): no error, no name twice, no removed name. */
    memset(count, 0, (FILES + 64u) * sizeof(unsigned)); cursor = 0;
    for (unsigned k = 0; k < 3000; k++) { MUST(!fs_ro_next(&m.v, dcim, &cursor, &n)); count[seen_index(n.name)]++; }
    for (unsigned k = 0; k < 50; k++) MUST(!fs_ro_remove(&m.v, dcim, sorted[100 + k]));
    unsigned later = 0;
    while (!(e = fs_ro_next(&m.v, dcim, &cursor, &n))) {
        if (!strncmp(n.name, "zz new ", 7)) continue;
        unsigned i = seen_index(n.name); MUST(i < FILES); count[i]++; later++;
    }
    EQ(e, -FS_ENOENT);
    twice = 0; for (unsigned i = 0; i < FILES; i++) twice += count[i] > 1;
    EQ(twice, 0);
    printf("bigdir: 50 removals behind the cursor: no error, no name twice (%u listed after them)\n", later);
    unsigned remaining = FILES - 100u + added;
    uint32_t total = 0; cursor = 0; while (!fs_ro_next(&m.v, dcim, &cursor, &n)) total++;
    EQ(total, remaining);
    vol_close(&m);
    fsck_clean("10,000 creates, 100 removes, 50 creates");

    /* Remount: the listing comes from the media. */
    mount_rw(&m); MUST(!m.v.ops->root(&m.v, &root));
    dcim = lookup_id(&m, root.id, "DCIM");
    total = 0; cursor = 0; while (!fs_ro_next(&m.v, dcim, &cursor, &n)) total++;
    EQ(total, remaining);
    CHECK(!fs_ro_lookup(&m.v, dcim, sorted[FILES - 1], &n));
    CHECK(fs_ro_lookup(&m.v, dcim, sorted[100], &n) == -FS_ENOENT);
    printf("bigdir: remount lists %u entries\n", total);
    vol_close(&m);
    for (unsigned i = 0; i < FILES + added; i++) free(want[i]);
    free(want); free(sorted); free(count);
    unlink(img());
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: %s DIR views|budget|bigdir\n", argv[0]); return 2; }
    workdir = argv[1];
    const char *c = argv[2];
    if (!strcmp(c, "views")) case_views();
    else if (!strcmp(c, "budget")) case_budget();
    else if (!strcmp(c, "bigdir")) case_bigdir();
    else { fprintf(stderr, "unknown case %s\n", c); return 2; }
    EQ(fs_host_memory_live(), 0); /* every page and page run given back */
    printf("bigdir %s: %s (%d failures)\n", c, failures ? "FAIL" : "ok", failures);
    return failures ? 1 : 0;
}
