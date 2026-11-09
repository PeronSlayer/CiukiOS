/* fx-ota: update staging, the boot-time apply and the rollback restore over
 * the production FAT/VFS on interrupted media (docs/design/ciukios-update.md
 * section 6): every device event of a staging, an apply and a rollback is
 * cut once; after each cut the volume must still boot (SYSTEM/VMM.ELF or its
 * rollback copy present), the interrupted operation must resume to the same
 * final state, and both FAT copies must scan clean. The package signature is
 * stubbed here (update_test.c covers BearSSL with real keys).
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#include <ciuki/update.h>
#include <ciuki/sha256.h>

int update_verify_signature(const uint8_t *m, size_t n, const uint8_t *sig, size_t sl)
{
    (void)m; (void)n;
    return sl == 2 && sig[0] == 'O' && sig[1] == 'K' ? 0 : -FS_EILSEQ;
}

/* ---- the fixture: an installed system and a package that changes it ---- */
#define OLD_KERNEL 3000u
#define NEW_KERNEL 5000u
#define OLD_DESKTOP 1200u
#define NEW_DESKTOP 1300u
#define NEW_TOOL 800u
#define OLD_TOOL 600u
static uint8_t old_kernel[OLD_KERNEL], new_kernel[NEW_KERNEL], old_desktop[OLD_DESKTOP], new_desktop[NEW_DESKTOP];
static uint8_t new_tool[NEW_TOOL], old_tool[OLD_TOOL];
static char old_sfc[512], new_sfc[512];
static uint8_t package[16384]; static uint32_t package_bytes;
static char old_identity[UPDATE_HEX], new_identity[UPDATE_HEX];

static void fill(uint8_t *b, size_t n, uint8_t seed) { for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(seed + (i * 7) % 251); }
static void hexof(const void *d, size_t n, char out[65]) { uint8_t h[32]; sha256(d, n, h); update_hex(h, 32, out, 65); }
static void write_file(const char *path, const void *data, size_t n)
{
    int h = vfs_open(&table, path, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0); CHECK(h >= 0);
    size_t done; OK(vfs_write(&table, h, data, n, &done)); CHECK(done == n); OK(vfs_commit(&table, h)); OK(vfs_close(&table, h));
}
static bool file_is(const char *path, const void *data, size_t n)
{
    struct fat_entry e; if (vfs_stat(&table, path, &e) || e.size != n) return false;
    static uint8_t buf[8192]; int h = vfs_open(&table, path, VFS_READ, VFS_DENY_WRITE, 0); if (h < 0) return false;
    size_t got = 0; int r = vfs_read(&table, h, buf, sizeof(buf), &got); (void)vfs_close(&table, h);
    return !r && got == n && !memcmp(buf, data, n);
}
static bool present(const char *path) { struct fat_entry e; return vfs_stat(&table, path, &e) == 0; }
static void append(uint32_t *at, const void *d, size_t n) { CHECK(*at + n <= sizeof(package)); memcpy(package + *at, d, n); *at += (uint32_t)n; }
static void build_package(void)
{
    char k[65], d[65], t[65], s[65];
    hexof(new_kernel, sizeof(new_kernel), k); hexof(new_desktop, sizeof(new_desktop), d);
    hexof(new_tool, sizeof(new_tool), t); hexof(new_sfc, strlen(new_sfc), s);
    char manifest[2048];
    int n = snprintf(manifest, sizeof(manifest),
        "cup=1\nversion=1.0.1 test\ncreated=2026-11-09T00:00:00Z\nbase_image_sha256=unknown\nbase_identity=%s\ntarget_identity=%s\n"
        "file replace %u %s /System/VMM.ELF\n"
        "file replace %u %s /Programs/desktop\n"
        "file add %u %s /Programs/newtool\n"
        "file remove 0 - /Programs/oldtool\n"
        "file replace %u %s /System/SFC.LST\n",
        old_identity, new_identity, NEW_KERNEL, k, NEW_DESKTOP, d, NEW_TOOL, t, (unsigned)strlen(new_sfc), s);
    CHECK(n > 0 && (size_t)n < sizeof(manifest));
    uint32_t payload = NEW_KERNEL + NEW_DESKTOP + NEW_TOOL + (uint32_t)strlen(new_sfc), at = 0;
    uint8_t head[16]; memcpy(head, "CUP1", 4); fs_wr32(head + 4, (uint32_t)n); fs_wr32(head + 8, 2); fs_wr32(head + 12, payload);
    append(&at, head, 16); append(&at, manifest, (size_t)n); append(&at, "OK", 2);
    append(&at, new_kernel, sizeof(new_kernel)); append(&at, new_desktop, sizeof(new_desktop));
    append(&at, new_tool, sizeof(new_tool)); append(&at, new_sfc, strlen(new_sfc));
    package_bytes = at;
}
static int package_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    (void)ctx; if (at > package_bytes || n > package_bytes - at) return -FS_EINVAL;
    memcpy(buf, package + at, n); return 0;
}
static const struct update_source source = { .ctx = 0, .bytes = 0, .read = package_read };
static struct update_source src(void) { struct update_source s = source; s.bytes = package_bytes; return s; }

static void fixture(void)
{
    fill(old_kernel, sizeof(old_kernel), 'A'); fill(new_kernel, sizeof(new_kernel), 'B');
    fill(old_desktop, sizeof(old_desktop), 'C'); fill(new_desktop, sizeof(new_desktop), 'D');
    fill(new_tool, sizeof(new_tool), 'E'); fill(old_tool, sizeof(old_tool), 'F');
    char k[65], d[65], t[65];
    hexof(old_kernel, sizeof(old_kernel), k); hexof(old_desktop, sizeof(old_desktop), d); hexof(old_tool, sizeof(old_tool), t);
    snprintf(old_sfc, sizeof(old_sfc), "; CiukiOS System File Checker baseline: sha256 size path\n%s %u /Programs/desktop\n%s %u /Programs/oldtool\n%s %u /System/VMM.ELF\n",
             d, OLD_DESKTOP, t, OLD_TOOL, k, OLD_KERNEL);
    hexof(new_kernel, sizeof(new_kernel), k); hexof(new_desktop, sizeof(new_desktop), d); hexof(new_tool, sizeof(new_tool), t);
    snprintf(new_sfc, sizeof(new_sfc), "; CiukiOS System File Checker baseline: sha256 size path\n%s %u /Programs/desktop\n%s %u /Programs/newtool\n%s %u /System/VMM.ELF\n",
             d, NEW_DESKTOP, t, NEW_TOOL, k, NEW_KERNEL);
    hexof(old_sfc, strlen(old_sfc), old_identity); hexof(new_sfc, strlen(new_sfc), new_identity);
    build_package();
}
/* The installed system on a clean volume (the harness baseline has C:/SYSTEM). */
static void install_old(void)
{
    int e = vfs_mkdir(&table, "C:/Programs", 0); CHECK(!e || e == -FS_EEXIST);
    write_file("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel));
    write_file("C:/Programs/desktop", old_desktop, sizeof(old_desktop));
    write_file("C:/Programs/oldtool", old_tool, sizeof(old_tool));
    write_file("C:/System/SFC.LST", old_sfc, strlen(old_sfc));
}
static void check_old(bool rollback_set_gone)
{
    CHECK(file_is("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel)));
    CHECK(file_is("C:/Programs/desktop", old_desktop, sizeof(old_desktop)));
    CHECK(file_is("C:/Programs/oldtool", old_tool, sizeof(old_tool)));
    CHECK(!present("C:/Programs/newtool"));
    CHECK(file_is("C:/System/SFC.LST", old_sfc, strlen(old_sfc)));
    CHECK(!present("C:/System/VMM.ELF.cup") && !present("C:/Programs/desktop.cup"));
    char id[UPDATE_HEX]; OK(update_identity(&table, 2, id)); CHECK(!strcmp(id, old_identity));
    if (rollback_set_gone && present("C:/System/Rollback")) {
        const char *dirs[] = { "C:/System/Rollback/*", "C:/System/Rollback/System/*", "C:/System/Rollback/Programs/*" };
        for (unsigned i = 0; i < 3; i++) {
            struct vfs_find f; struct fat_entry e;
            int r = vfs_find_first(&table, dirs[i], FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM, &f, &e);
            while (!r) { fprintf(stderr, "left: %s %s attr=%x size=%u\n", dirs[i], e.name, e.attr, e.size); r = vfs_find_next(&table, &f, &e); }
        }
    }
    if (rollback_set_gone) CHECK(!present("C:/System/Rollback/MANIFEST.CUP") && !present("C:/System/Rollback"));
}
static void check_new(void)
{
    CHECK(file_is("C:/System/VMM.ELF", new_kernel, sizeof(new_kernel)));
    CHECK(file_is("C:/Programs/desktop", new_desktop, sizeof(new_desktop)));
    CHECK(file_is("C:/Programs/newtool", new_tool, sizeof(new_tool)));
    CHECK(!present("C:/Programs/oldtool"));
    CHECK(file_is("C:/System/SFC.LST", new_sfc, strlen(new_sfc)));
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Update/MANIFEST.CUP") && !present("C:/System/Update/Stage"));
    CHECK(!present("C:/System/VMM.ELF.cup") && !present("C:/Programs/desktop.cup") && !present("C:/Programs/newtool.cup"));
    /* the rollback set: every replaced/removed file's previous bytes, the manifest */
    CHECK(file_is("C:/System/Rollback/System/VMM.ELF", old_kernel, sizeof(old_kernel)));
    CHECK(file_is("C:/System/Rollback/Programs/desktop", old_desktop, sizeof(old_desktop)));
    CHECK(file_is("C:/System/Rollback/Programs/oldtool", old_tool, sizeof(old_tool)));
    CHECK(file_is("C:/System/Rollback/System/SFC.LST", old_sfc, strlen(old_sfc)));
    CHECK(present("C:/System/Rollback/MANIFEST.CUP") && !present("C:/System/Rollback/Programs/newtool"));
    CHECK(present("C:/System/Update/APPLIED.TXT"));
    char id[UPDATE_HEX]; OK(update_identity(&table, 2, id)); CHECK(!strcmp(id, new_identity));
    struct update_status st; OK(update_status(&table, 2, &st));
    CHECK(!st.pending && st.rollback_set && !strcmp(st.identity, new_identity) && !strcmp(st.base, "unknown"));
}
/* Bootable after any cut: the kernel file, or its rollback copy for the
 * loader's second path (elf.inc rollback_kernel), is always complete. */
static void check_bootable(void)
{
    bool kernel = file_is("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel)) || file_is("C:/System/VMM.ELF", new_kernel, sizeof(new_kernel));
    bool copy = file_is("C:/System/Rollback/System/VMM.ELF", old_kernel, sizeof(old_kernel));
    if (!kernel) CHECK(copy);
    /* A partially written kernel is never published under its final name. */
    struct fat_entry e;
    if (!vfs_stat(&table, "C:/System/VMM.ELF", &e)) CHECK(e.size == OLD_KERNEL || e.size == NEW_KERNEL);
}
static void scans_clean(void)
{
    for (unsigned copy = 0; copy < 2; copy++) {
        struct scan_result scan = independent_scan(media[0].fd, copy);
        CHECK(!scan.lost && !scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.dirty);
    }
}
static void durable_baseline(struct storage *s) { stop(s, true); media[0].undo_count = 0; fake_power_loss(&media[0]); }
static void discard_cut(struct storage *s) { media[0].cut = true; stop(s, false); fake_power_loss(&media[0]); }

/* ---- the plain path ---- */
static void stage_apply_rollback(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    install_old();
    char reason[96]; struct update_source p = src();
    /* refusals: armed, wrong base identity, bad signature, a forbidden path */
    CHECK(update_stage(&table, 2, &p, old_identity, true, reason) == -FS_EBUSY && strstr(reason, "confirmation"));
    int stale = update_stage(&table, 2, &p, new_identity, false, reason);
    if (stale != -116) fprintf(stderr, "stale error=%d reason=[%s]\n", stale, reason);
    CHECK(stale == -116 && strstr(reason, "another installed version"));
    package[16 + fs_rd32(package + 4)] = 'X';
    CHECK(update_stage(&table, 2, &p, old_identity, false, reason) == -FS_EILSEQ && strstr(reason, "signature"));
    package[16 + fs_rd32(package + 4)] = 'O';
    CHECK(!present("C:/System/Update/PENDING"));
    struct update_result out;
    CHECK(update_boot_apply(&table, 2, &out) == -FS_ENOENT);
    /* staging */
    int staged = update_stage(&table, 2, &p, old_identity, false, reason);
    if (staged) fprintf(stderr, "stage error=%d reason=%s\n", staged, reason);
    OK(staged);
    CHECK(strstr(reason, "staged"));
    struct update_status st; OK(update_status(&table, 2, &st));
    CHECK(st.pending && st.pending_files == 5 && !strcmp(st.target, new_identity) && !strcmp(st.version, "1.0.1 test") && !st.rollback_set);
    CHECK(present("C:/System/Update/PENDING") && present("C:/System/Update/Stage/F0000000.BIN") && present("C:/System/Update/Stage/F0000004.BIN"));
    CHECK(!present("C:/System/Update/Stage/F0000003.BIN"));   /* the remove entry has no bytes */
    check_old(true);
    /* H2: a torn staged file fails the apply, which restores the set and
     * cancels the package: nothing pending, the old files intact, no set. */
    write_file("C:/System/Update/Stage/F0000001.BIN", old_desktop, 100);   /* the kernel went in, the desktop fails */
    CHECK(update_boot_apply(&table, 2, &out) == -FS_EILSEQ && out.rolled_back);
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Update/Stage"));
    check_old(true);
    OK(update_stage(&table, 2, &p, old_identity, false, reason));
    /* H2: no room for the rollback copies and the temp: refused before anything
     * changes (the fake media's undo log cannot hold a filled volume, so the
     * required margin is raised past the free space instead). */
    {
        uint64_t free_bytes = 0; uint32_t cluster = 0; OK(vfs_free_space(&table, 2, &free_bytes, &cluster));
        update_apply_margin_bytes = free_bytes + 1;
        CHECK(update_boot_apply(&table, 2, &out) == -FS_ENOSPC && !out.rolled_back);
        update_apply_margin_bytes = 1u << 20;
        CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Rollback"));
        check_old(true);
        OK(update_stage(&table, 2, &p, old_identity, false, reason));
    }
    /* the apply */
    OK(update_boot_apply(&table, 2, &out));
    CHECK(out.files == 5 && out.applied == 5 && out.skipped == 0 && out.kernel_changed && !strcmp(out.target, new_identity));
    check_new();
    /* a second run finds nothing pending; the rollback */
    CHECK(update_boot_apply(&table, 2, &out) == -FS_ENOENT);
    int rb = update_boot_rollback(&table, 2, &out);
    if (rb) fprintf(stderr, "rollback error=%d applied=%u skipped=%u\n", rb, out.applied, out.skipped);
    OK(rb);
    CHECK(out.files == 5 && out.applied == 5 && out.kernel_changed && !strcmp(out.target, old_identity));
    check_old(true);
    CHECK(update_boot_rollback(&table, 2, &out) == -FS_ENOENT);
    stop(s, true); scans_clean(); reset();
    puts("PASS fx-ota update: refusals (armed, base identity, signature), staging layout, torn stage rolls back and cancels, no room refused, apply, rollback");
}
/* M2: an `add` whose target already exists is backed up and comes back; a
 * `replace` whose target is absent is recorded absent and removed again. */
static void absent_and_preexisting(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    install_old();
    static uint8_t pre[400]; fill(pre, sizeof(pre), 'P');
    write_file("C:/Programs/newtool", pre, sizeof(pre));              /* `add` over an existing file */
    OK(vfs_delete(&table, "C:/Programs/desktop"));                     /* `replace` of an absent file */
    char reason[96]; struct update_source p = src(); struct update_result out;
    OK(update_stage(&table, 2, &p, old_identity, false, reason));
    OK(update_boot_apply(&table, 2, &out));
    CHECK(file_is("C:/Programs/newtool", new_tool, sizeof(new_tool)) && file_is("C:/Programs/desktop", new_desktop, sizeof(new_desktop)));
    CHECK(file_is("C:/System/Rollback/Programs/newtool", pre, sizeof(pre)));
    CHECK(present("C:/System/Rollback/Programs/desktop.absent") && !present("C:/System/Rollback/Programs/desktop"));
    OK(update_boot_rollback(&table, 2, &out));
    CHECK(file_is("C:/Programs/newtool", pre, sizeof(pre)));
    CHECK(!present("C:/Programs/desktop"));
    CHECK(!present("C:/System/Rollback"));
    /* leave the harness baseline */
    const char *paths[] = { "C:/System/VMM.ELF", "C:/Programs/newtool", "C:/Programs/oldtool", "C:/System/SFC.LST", "C:/System/Update/APPLIED.TXT" };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); i++) { int e = vfs_delete(&table, paths[i]); CHECK(!e || e == -FS_ENOENT); }
    (void)vfs_rmdir(&table, "C:/System/Update"); (void)vfs_rmdir(&table, "C:/Programs");
    stop(s, true); scans_clean(); reset();
    puts("PASS fx-ota M2: pre-existing add target restored, absent replace target removed on rollback");
}
/* ---- cuts ---- */
static unsigned count_events(int (*work)(void))
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    unsigned base = media[0].events; OK(work()); unsigned events = media[0].events - base;
    stop(s, false); fake_reset(&media[0]); bootlog_reset();
    return events;
}
static int stage_work(void) { char reason[96]; struct update_source p = src(); return update_stage(&table, 2, &p, old_identity, false, reason); }
static int apply_work(void) { struct update_result out; return update_boot_apply(&table, 2, &out); }
static int rollback_work(void) { struct update_result out; return update_boot_rollback(&table, 2, &out); }
static unsigned current_cut;
static void cut_every_event(const char *what, int (*work)(void), void (*after)(void))
{
    unsigned events = count_events(work);
    CHECK(events > 0);
    for (unsigned cut = 1; cut <= events; cut++) {
        struct storage *s = start(); OK(storage_enable_write(s, 2));
        media[0].cut_at = media[0].events + cut; current_cut = cut;
        int e = work();
        /* The last event of a run is its best-effort drive flush after the
         * committed state: a cut there still reports success, truthfully. */
        if (!(media[0].cut && (e < 0 || cut == events)))
            fprintf(stderr, "%s cut=%u/%u e=%d cut_flag=%u events_now=%u\n", what, cut, events, e, media[0].cut, media[0].events);
        CHECK(media[0].cut && (e < 0 || cut == events));
        discard_cut(s); bootlog_reset();
        s = start(); OK(storage_enable_write(s, 2));
        check_bootable();
        after();
        stop(s, true); bootlog_reset();
        scans_clean();
        fake_reset(&media[0]);
    }
    printf("PASS fx-ota %s cuts: %u device events, bootable after each, resumed to the same state, two clean FAT scans\n", what, events);
    fflush(stdout);
}
static void after_stage_cut(void)
{
    struct update_status st; OK(update_status(&table, 2, &st));
    check_old(true);
    if (st.pending) {
        /* PENDING is written last: everything it arms is complete. */
        struct update_result out; OK(update_boot_apply(&table, 2, &out)); check_new();
        OK(update_boot_rollback(&table, 2, &out)); check_old(true);
    } else {
        OK(update_cancel(&table, 2));
        CHECK(!present("C:/System/Update/Stage") && !present("C:/System/Update/MANIFEST.CUP"));
        OK(stage_work()); struct update_result out; OK(update_boot_apply(&table, 2, &out)); check_new();
        OK(update_boot_rollback(&table, 2, &out)); check_old(true);
    }
}
static void after_apply_cut(void)
{
    /* PENDING still there: the resumed apply ends in the same state; a cut
     * after PENDING went may leave the staged bytes, which cancel removes. */
    struct update_result out;
    struct fat_volume *fv = &storage_get()->volumes[2].fat;
    uint32_t free_before = fv->free_clusters, reserved_before = fv->capacity_reserved;
    int e = update_boot_apply(&table, 2, &out);
    if (e && e != -FS_ENOENT) {
        fprintf(stderr, "apply resume after cut %u: error=%d applied=%u skipped=%u free=%u reserved=%u ro=%x\n", current_cut, e, out.applied, out.skipped,
                free_before, reserved_before, fv->ro_reasons);
        struct vfs_find f; struct fat_entry d; int r = vfs_find_first(&table, "C:/Programs/*", FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM | FAT_ATTR_DIR, &f, &d);
        while (!r) { fprintf(stderr, "  Programs: %s attr=%x size=%u lfn=%u\n", d.name, d.attr, d.size, d.lfn_count); r = vfs_find_next(&table, &f, &d); }
    }
    if (e == -FS_ENOENT) OK(update_cancel(&table, 2)); else OK(e);
    check_new();
    OK(update_boot_rollback(&table, 2, &out)); check_old(true);
}
static void after_rollback_cut(void)
{
    struct update_result out;
    int e = update_boot_rollback(&table, 2, &out);
    CHECK(e == 0 || e == -FS_ENOENT);
    check_old(true);
}
static void cuts(void)
{
    /* baseline 1: the old system, before staging */
    struct storage *s = start(); OK(storage_enable_write(s, 2)); install_old(); durable_baseline(s); bootlog_reset();
    cut_every_event("staging", stage_work, after_stage_cut);
    /* baseline 2: staged */
    s = start(); OK(storage_enable_write(s, 2)); OK(stage_work()); durable_baseline(s); bootlog_reset();
    cut_every_event("apply", apply_work, after_apply_cut);
    /* baseline 3: applied */
    s = start(); OK(storage_enable_write(s, 2)); OK(apply_work()); check_new(); durable_baseline(s); bootlog_reset();
    cut_every_event("rollback", rollback_work, after_rollback_cut);
    /* leave the volume as the harness baseline expects */
    s = start(); OK(storage_enable_write(s, 2));
    struct update_result out; int e = update_boot_rollback(&table, 2, &out); CHECK(!e || e == -FS_ENOENT);
    const char *paths[] = { "C:/System/VMM.ELF", "C:/Programs/desktop", "C:/Programs/oldtool", "C:/System/SFC.LST", "C:/System/Update/APPLIED.TXT" };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); i++) { e = vfs_delete(&table, paths[i]); CHECK(!e || e == -FS_ENOENT); }
    (void)vfs_rmdir(&table, "C:/System/Update"); (void)vfs_rmdir(&table, "C:/Programs");
    stop(s, true); bootlog_reset(); media[0].undo_count = 0;
}
int main(int argc, char **argv)
{
    CHECK(argc == 4);
    setvbuf(stdout, NULL, _IOLBF, 0); /* progress reaches a log file as it happens */
    for (unsigned i = 0; i < 3; i++) OK(fake_open(&media[i], argv[i + 1]));
    baseline();
    fixture();
    stage_apply_rollback();
    absent_and_preexisting();
    cuts();
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    printf("fx-ota update apply: %u checks\n", checks);
    return 0;
}
