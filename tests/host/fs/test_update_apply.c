/* fx-ota: update staging, the boot-time apply and the rollback restore over
 * the production FAT/VFS on interrupted media (docs/design/ciukios-update.md
 * section 6): every device event of a staging, an apply and a rollback is
 * cut once; after each cut the volume must still boot (SYSTEM/VMM.ELF or its
 * rollback copy present), the interrupted operation must resume to the same
 * final state, and both FAT copies must scan clean. The package signature is
 * stubbed here (update_test.c covers BearSSL with real keys).
 * fx-delta-update: a cup=2 package of CDL1 patches (the kernel through
 * <path>.cup, a disk-image-like file rewritten in place): a wrong base, a
 * damaged delta and a delta that does not give the signed file are refused
 * at staging; the staged files are the deltas; the apply's space check is the
 * exact peak of plan_space (one byte less is refused); a rollback copy that
 * is not the base fails the apply, which restores the set; every device
 * event of the staging, the apply (in-place rewrite included) and the
 * rollback is cut once.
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
    static uint8_t buf[1u << 17]; int h = vfs_open(&table, path, VFS_READ, VFS_DENY_WRITE, 0); if (h < 0) return false;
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
static const uint8_t *next_kernel = new_kernel; static uint32_t next_kernel_bytes = NEW_KERNEL; /* the scenario's new kernel */
static void check_bootable(void)
{
    bool kernel = file_is("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel)) || file_is("C:/System/VMM.ELF", next_kernel, next_kernel_bytes);
    bool copy = file_is("C:/System/Rollback/System/VMM.ELF", old_kernel, sizeof(old_kernel));
    if (!kernel) CHECK(copy);
    /* A partially written kernel is never published under its final name
     * (fx-delta-update: a patched kernel too: never in place). */
    struct fat_entry e;
    if (!vfs_stat(&table, "C:/System/VMM.ELF", &e)) CHECK(e.size == OLD_KERNEL || e.size == next_kernel_bytes);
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
        update_space_record[0] = 0;
        CHECK(update_boot_apply(&table, 2, &out) == -FS_ENOSPC && !out.rolled_back);
        update_apply_margin_bytes = 1u << 20;
        /* fx-sshdisk Part B: the refusal is a klog record with its numbers. */
        {
            char want[96]; snprintf(want, sizeof(want), "[update] space apply free=%llu known=1 ", (unsigned long long)free_bytes);
            CHECK(!strncmp(update_space_record, want, strlen(want)) && strstr(update_space_record, " need=") &&
                  strstr(update_space_record, " result=-28"));
        }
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
/* fx-delta-update (space-check class): a resumed apply (cut half way, the
 * rollback set is this update's) that finds no room no longer just cancels
 * the package over a half-changed system: it restores the set (H2 path). */
static void resumed_apply_no_room(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2)); install_old(); OK(stage_work()); durable_baseline(s); bootlog_reset();
    unsigned events = count_events(apply_work);
    s = start(); OK(storage_enable_write(s, 2));
    media[0].cut_at = media[0].events + events / 2;
    CHECK(apply_work() < 0 && media[0].cut);
    discard_cut(s); bootlog_reset();
    s = start(); OK(storage_enable_write(s, 2));
    CHECK(present("C:/System/Update/PENDING") && present("C:/System/Rollback/MANIFEST.CUP"));
    CHECK(!file_is("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel)) || !file_is("C:/Programs/desktop", old_desktop, sizeof(old_desktop)) ||
          present("C:/Programs/newtool"));                                           /* something changed already */
    uint64_t free_bytes = 0; uint32_t cluster = 0; OK(vfs_free_space(&table, 2, &free_bytes, &cluster));
    update_apply_margin_bytes = free_bytes + 1;
    struct update_result out;
    int e = update_boot_apply(&table, 2, &out);
    update_apply_margin_bytes = 1u << 20;
    if (e != -FS_ENOSPC || !out.rolled_back) fprintf(stderr, "resumed apply without room: error=%d rolled_back=%u\n", e, out.rolled_back);
    CHECK(e == -FS_ENOSPC && out.rolled_back);
    check_old(true);
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Update/Stage"));
    const char *paths[] = { "C:/System/VMM.ELF", "C:/Programs/desktop", "C:/Programs/oldtool", "C:/System/SFC.LST", "C:/System/Update/APPLIED.TXT" };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); i++) { e = vfs_delete(&table, paths[i]); CHECK(!e || e == -FS_ENOENT); }
    (void)vfs_rmdir(&table, "C:/System/Update"); (void)vfs_rmdir(&table, "C:/Programs");
    stop(s, true); bootlog_reset(); media[0].undo_count = 0;
    puts("PASS fx-delta-update: a resumed apply without room restores the rollback set instead of cancelling over changed files");
}
/* ---- fx-delta-update: a cup=2 package of CDL1 patches ---- */
#define OLD_IMAGE 65536u
#define NEW_IMAGE (65536u + 1024u)
#define PATCHED_KERNEL (OLD_KERNEL + 300u)
static uint8_t old_image[OLD_IMAGE], new_image[NEW_IMAGE], patched_kernel[PATCHED_KERNEL];
static uint8_t kernel_delta[256 + 300], image_delta[512 + 1024 + 100]; static uint32_t kernel_delta_bytes, image_delta_bytes;
static char patch_sfc[512], patch_identity[UPDATE_HEX];
static uint8_t patch_package[8192]; static uint32_t patch_package_bytes;
struct dbuild { uint8_t *d; uint32_t n, ops; uint8_t *t; uint32_t tn; const uint8_t *src; };
static void d_begin(struct dbuild *b, uint32_t source, uint32_t target)
{ memcpy(b->d, "CDL1", 4); fs_wr32(b->d + 4, source); fs_wr32(b->d + 8, target); b->n = 16; b->ops = 0; b->tn = 0; }
static void d_copy(struct dbuild *b, uint32_t from, uint32_t length)
{ fs_wr32(b->d + b->n, 0x80000000u | length); fs_wr32(b->d + b->n + 4, from); b->n += 8; b->ops++; memcpy(b->t + b->tn, b->src + from, length); b->tn += length; }
static void d_add(struct dbuild *b, const uint8_t *literal, uint32_t length)
{ fs_wr32(b->d + b->n, length); memcpy(b->d + b->n + 4, literal, length); b->n += 4 + length; b->ops++; memcpy(b->t + b->tn, literal, length); b->tn += length; }
static uint32_t d_end(struct dbuild *b) { fs_wr32(b->d + 12, b->ops); return b->n; }
static void patch_fixture(void)
{
    fill(old_image, sizeof(old_image), 'U');
    for (uint32_t i = 0; i < OLD_IMAGE; i += 4096) memset(old_image + i, 0, 512);       /* a disk image's empty sectors */
    static uint8_t italian[1024], fix[100];
    for (unsigned i = 0; i < sizeof(italian); i++) italian[i] = (uint8_t)"Benvenuto in CiukiDOS "[i % 22];
    fill(fix, sizeof(fix), 'Z');
    /* the image: an inserted region (the new COMMAND.COM grew) and a rewritten one */
    struct dbuild b = { .d = image_delta, .t = new_image, .src = old_image };
    d_begin(&b, OLD_IMAGE, NEW_IMAGE);
    d_copy(&b, 0, 20000); d_add(&b, italian, sizeof(italian)); d_copy(&b, 20000, 20000); d_add(&b, fix, sizeof(fix));
    d_copy(&b, 40100, OLD_IMAGE - 40100);
    image_delta_bytes = d_end(&b); CHECK(b.tn == NEW_IMAGE && image_delta_bytes <= sizeof(image_delta));
    /* the kernel: 300 new bytes in the middle */
    static uint8_t code[300]; fill(code, sizeof(code), 'K');
    struct dbuild k = { .d = kernel_delta, .t = patched_kernel, .src = old_kernel };
    d_begin(&k, OLD_KERNEL, PATCHED_KERNEL); d_copy(&k, 0, 1000); d_add(&k, code, sizeof(code)); d_copy(&k, 1000, OLD_KERNEL - 1000);
    kernel_delta_bytes = d_end(&k); CHECK(k.tn == PATCHED_KERNEL && kernel_delta_bytes <= sizeof(kernel_delta));
    char kh[65], ih[65];
    hexof(patched_kernel, sizeof(patched_kernel), kh); hexof(new_image, sizeof(new_image), ih);
    snprintf(patch_sfc, sizeof(patch_sfc), "; CiukiOS System File Checker baseline: sha256 size path\n%s %u /System/DOS/UNIFIED.IMG\n%s %u /System/VMM.ELF\n",
             ih, NEW_IMAGE, kh, PATCHED_KERNEL);
    hexof(patch_sfc, strlen(patch_sfc), patch_identity);
}
/* wrong_target: the manifest names another result (the dry run must refuse) */
static void build_patch_package(bool wrong_target)
{
    char k[65], ko[65], kd[65], im[65], io[65], id[65], sf[65];
    hexof(patched_kernel, sizeof(patched_kernel), k); hexof(old_kernel, sizeof(old_kernel), ko); hexof(kernel_delta, kernel_delta_bytes, kd);
    hexof(new_image, sizeof(new_image), im); hexof(old_image, sizeof(old_image), io); hexof(image_delta, image_delta_bytes, id);
    hexof(patch_sfc, strlen(patch_sfc), sf);
    if (wrong_target) im[0] = im[0] == '0' ? '1' : '0';
    char manifest[2048];
    int n = snprintf(manifest, sizeof(manifest),
        "cup=2\nversion=1.0.2 patch\ncreated=2026-11-10T00:00:00Z\nbase_image_sha256=unknown\nbase_identity=%s\ntarget_identity=%s\n"
        "file patch %u %s %u %s %u %s /System/VMM.ELF\n"
        "file patch %u %s %u %s %u %s /System/DOS/UNIFIED.IMG\n"
        "file replace %u %s /System/SFC.LST\n",
        old_identity, patch_identity, PATCHED_KERNEL, k, OLD_KERNEL, ko, kernel_delta_bytes, kd,
        NEW_IMAGE, im, OLD_IMAGE, io, image_delta_bytes, id, (unsigned)strlen(patch_sfc), sf);
    CHECK(n > 0 && (size_t)n < sizeof(manifest));
    uint32_t payload = kernel_delta_bytes + image_delta_bytes + (uint32_t)strlen(patch_sfc), at = 0;
    uint8_t head[16]; memcpy(head, "CUP1", 4); fs_wr32(head + 4, (uint32_t)n); fs_wr32(head + 8, 2); fs_wr32(head + 12, payload);
#define PUT(d, len) do { CHECK(at + (len) <= sizeof(patch_package)); memcpy(patch_package + at, d, len); at += (uint32_t)(len); } while (0)
    PUT(head, 16); PUT(manifest, (size_t)n); PUT("OK", 2);
    PUT(kernel_delta, kernel_delta_bytes); PUT(image_delta, image_delta_bytes); PUT(patch_sfc, strlen(patch_sfc));
#undef PUT
    patch_package_bytes = at;
}
static int patch_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    (void)ctx; if (at > patch_package_bytes || n > patch_package_bytes - at) return -FS_EINVAL;
    memcpy(buf, patch_package + at, n); return 0;
}
static struct update_source patch_src(void) { struct update_source s = { .ctx = 0, .bytes = patch_package_bytes, .read = patch_read }; return s; }
static void install_patch_base(void)
{
    install_old();
    int e = vfs_mkdir(&table, "C:/System/DOS", 0); CHECK(!e || e == -FS_EEXIST);
    write_file("C:/System/DOS/UNIFIED.IMG", old_image, sizeof(old_image));
}
static void check_old2(bool rollback_set_gone)
{
    CHECK(file_is("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel)));
    CHECK(file_is("C:/System/DOS/UNIFIED.IMG", old_image, sizeof(old_image)));
    CHECK(file_is("C:/System/SFC.LST", old_sfc, strlen(old_sfc)));
    CHECK(!present("C:/System/VMM.ELF.cup") && !present("C:/System/DOS/UNIFIED.IMG.cup") && !present("C:/System/SFC.LST.cup"));
    char id[UPDATE_HEX]; OK(update_identity(&table, 2, id)); CHECK(!strcmp(id, old_identity));
    if (rollback_set_gone) CHECK(!present("C:/System/Rollback"));
}
static void check_new2(void)
{
    CHECK(file_is("C:/System/VMM.ELF", patched_kernel, sizeof(patched_kernel)));
    CHECK(file_is("C:/System/DOS/UNIFIED.IMG", new_image, sizeof(new_image)));
    CHECK(file_is("C:/System/SFC.LST", patch_sfc, strlen(patch_sfc)));
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Update/MANIFEST.CUP") && !present("C:/System/Update/Stage"));
    CHECK(!present("C:/System/VMM.ELF.cup") && !present("C:/System/DOS/UNIFIED.IMG.cup"));
    /* the rollback set holds the bases, whole */
    CHECK(file_is("C:/System/Rollback/System/VMM.ELF", old_kernel, sizeof(old_kernel)));
    CHECK(file_is("C:/System/Rollback/System/DOS/UNIFIED.IMG", old_image, sizeof(old_image)));
    CHECK(file_is("C:/System/Rollback/System/SFC.LST", old_sfc, strlen(old_sfc)));
    char id[UPDATE_HEX]; OK(update_identity(&table, 2, id)); CHECK(!strcmp(id, patch_identity));
}
static uint64_t cl(uint64_t bytes) { return (bytes + 511u) / 512u * 512u; }   /* fat32.img: 512-byte clusters */
static uint64_t patch_peak(void)
{
    /* plan_space for [kernel patch via .cup, image patch in place, SFC.LST via .cup] */
    uint64_t ko = cl(OLD_KERNEL), kn = cl(PATCHED_KERNEL), uo = cl(OLD_IMAGE), un = cl(NEW_IMAGE), so = cl(strlen(old_sfc)), sn = cl(strlen(patch_sfc));
    uint64_t a = ko + kn, b = kn + uo, c = kn + un + so + sn;
    return a > b ? (a > c ? a : c) : (b > c ? b : c);
}
static void patch_stage_apply_rollback(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    install_patch_base();
    char reason[96]; struct update_source p = patch_src(); struct update_result out;
    /* a wrong base is refused before anything is staged */
    old_image[30000] ^= 0x55; write_file("C:/System/DOS/UNIFIED.IMG", old_image, sizeof(old_image)); old_image[30000] ^= 0x55;
    int r = update_stage(&table, 2, &p, old_identity, false, reason);
    if (r != -116) fprintf(stderr, "wrong base: error=%d reason=[%s]\n", r, reason);
    CHECK(r == -116 && strstr(reason, "differs from the version"));
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Update/Stage"));
    write_file("C:/System/DOS/UNIFIED.IMG", old_image, sizeof(old_image));
    /* a damaged delta byte: the signed delta hash */
    uint32_t delta_at = patch_package_bytes - (uint32_t)strlen(patch_sfc) - image_delta_bytes + 40;
    patch_package[delta_at] ^= 1;
    CHECK(update_stage(&table, 2, &p, old_identity, false, reason) == -FS_EILSEQ && strstr(reason, "do not match"));
    patch_package[delta_at] ^= 1;
    CHECK(!present("C:/System/Update/PENDING"));
    /* a delta whose result is not the signed file: the dry run at staging */
    build_patch_package(true); p = patch_src();
    r = update_stage(&table, 2, &p, old_identity, false, reason);
    if (r != -FS_EILSEQ) fprintf(stderr, "wrong result: error=%d reason=[%s]\n", r, reason);
    CHECK(r == -FS_EILSEQ && strstr(reason, "patch does not produce"));
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Update/Stage"));
    build_patch_package(false); p = patch_src();
    /* staging keeps the deltas, not the files they rebuild */
    OK(update_stage(&table, 2, &p, old_identity, false, reason));
    struct fat_entry st;
    CHECK(!vfs_stat(&table, "C:/System/Update/Stage/F0000000.BIN", &st) && st.size == kernel_delta_bytes);
    CHECK(!vfs_stat(&table, "C:/System/Update/Stage/F0000001.BIN", &st) && st.size == image_delta_bytes);
    check_old2(true);
    /* the apply's room is the exact plan_space peak: the image's in-place
     * rewrite needs no second copy (through a temp it would need cl(NEW_IMAGE) more) */
    uint64_t free_bytes = 0; uint32_t cluster = 0; OK(vfs_free_space(&table, 2, &free_bytes, &cluster)); CHECK(cluster == 512);
    update_apply_margin_bytes = free_bytes - patch_peak() + 1;
    CHECK(update_boot_apply(&table, 2, &out) == -FS_ENOSPC && !out.rolled_back);
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Rollback"));
    check_old2(true);
    OK(update_stage(&table, 2, &p, old_identity, false, reason));
    OK(vfs_free_space(&table, 2, &free_bytes, &cluster));
    update_apply_margin_bytes = free_bytes - patch_peak();
    r = update_boot_apply(&table, 2, &out);
    if (r) fprintf(stderr, "apply at the exact peak: error=%d\n", r);
    OK(r);
    update_apply_margin_bytes = 1u << 20;
    CHECK(out.files == 3 && out.applied == 3 && out.kernel_changed && !strcmp(out.target, patch_identity));
    check_new2();
    OK(update_boot_rollback(&table, 2, &out));
    CHECK(out.applied == 3 && out.kernel_changed);
    check_old2(true);
    /* the base changed between staging and the apply: the rollback copy is
     * not the delta's base, the rebuild fails its hash, the set goes back */
    OK(update_stage(&table, 2, &p, old_identity, false, reason));
    static uint8_t other[OLD_IMAGE]; fill(other, sizeof(other), 'Q');
    write_file("C:/System/DOS/UNIFIED.IMG", other, sizeof(other));
    r = update_boot_apply(&table, 2, &out);
    CHECK(r == -FS_EILSEQ && out.rolled_back);
    CHECK(file_is("C:/System/DOS/UNIFIED.IMG", other, sizeof(other)) && file_is("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel)));
    CHECK(!present("C:/System/Update/PENDING") && !present("C:/System/Rollback") && !present("C:/System/DOS/UNIFIED.IMG.cup"));
    write_file("C:/System/DOS/UNIFIED.IMG", old_image, sizeof(old_image));
    check_old2(true);
    stop(s, true); scans_clean(); reset();
    puts("PASS fx-delta-update: wrong base, damaged delta and wrong result refused at staging; deltas staged; exact in-place peak; apply; rollback; changed base restores the set");
}
static int stage_work2(void) { char reason[96]; struct update_source p = patch_src(); return update_stage(&table, 2, &p, old_identity, false, reason); }
static void after_stage_cut2(void)
{
    struct update_status st; OK(update_status(&table, 2, &st));
    check_old2(true);
    struct update_result out;
    if (!st.pending) { OK(update_cancel(&table, 2)); CHECK(!present("C:/System/Update/Stage")); OK(stage_work2()); }
    OK(update_boot_apply(&table, 2, &out)); check_new2();
    OK(update_boot_rollback(&table, 2, &out)); check_old2(true);
}
static void after_apply_cut2(void)
{
    struct update_result out;
    int e = update_boot_apply(&table, 2, &out);
    if (e && e != -FS_ENOENT) fprintf(stderr, "patch apply resume after cut %u: error=%d applied=%u skipped=%u\n", current_cut, e, out.applied, out.skipped);
    if (e == -FS_ENOENT) OK(update_cancel(&table, 2)); else OK(e);
    check_new2();
    OK(update_boot_rollback(&table, 2, &out)); check_old2(true);
}
static void after_rollback_cut2(void)
{
    struct update_result out;
    int e = update_boot_rollback(&table, 2, &out);
    CHECK(e == 0 || e == -FS_ENOENT);
    check_old2(true);
}
static void patch_cuts(void)
{
    next_kernel = patched_kernel; next_kernel_bytes = PATCHED_KERNEL;
    struct storage *s = start(); OK(storage_enable_write(s, 2)); install_patch_base(); durable_baseline(s); bootlog_reset();
    cut_every_event("patch staging", stage_work2, after_stage_cut2);
    s = start(); OK(storage_enable_write(s, 2)); OK(stage_work2()); durable_baseline(s); bootlog_reset();
    cut_every_event("patch apply (kernel via .cup, image in place)", apply_work, after_apply_cut2);
    s = start(); OK(storage_enable_write(s, 2)); OK(apply_work()); check_new2(); durable_baseline(s); bootlog_reset();
    cut_every_event("patch rollback (image in place)", rollback_work, after_rollback_cut2);
    s = start(); OK(storage_enable_write(s, 2));
    struct update_result out; int e = update_boot_rollback(&table, 2, &out); CHECK(!e || e == -FS_ENOENT);
    const char *paths[] = { "C:/System/VMM.ELF", "C:/Programs/desktop", "C:/Programs/oldtool", "C:/System/SFC.LST", "C:/System/Update/APPLIED.TXT",
                            "C:/System/DOS/UNIFIED.IMG" };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); i++) { e = vfs_delete(&table, paths[i]); CHECK(!e || e == -FS_ENOENT); }
    (void)vfs_rmdir(&table, "C:/System/DOS"); (void)vfs_rmdir(&table, "C:/System/Update"); (void)vfs_rmdir(&table, "C:/Programs");
    stop(s, true); bootlog_reset(); media[0].undo_count = 0;
    next_kernel = new_kernel; next_kernel_bytes = NEW_KERNEL;
}
static void patch_scenario(void)
{
    update_inplace_min_bytes = 32768;   /* the 64 KiB image goes in place, the kernel never does */
    patch_fixture(); build_patch_package(false);
    patch_stage_apply_rollback();
    /* leave the harness baseline for the cuts */
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    const char *paths[] = { "C:/System/VMM.ELF", "C:/Programs/desktop", "C:/Programs/oldtool", "C:/System/SFC.LST", "C:/System/Update/APPLIED.TXT",
                            "C:/System/DOS/UNIFIED.IMG" };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); i++) { int e = vfs_delete(&table, paths[i]); CHECK(!e || e == -FS_ENOENT); }
    (void)vfs_rmdir(&table, "C:/System/DOS"); (void)vfs_rmdir(&table, "C:/System/Update"); (void)vfs_rmdir(&table, "C:/Programs");
    stop(s, true); reset();
    patch_cuts();
    update_inplace_min_bytes = 8u << 20;
}

/* fx-updateux: same production transaction, live preflight, admission races,
 * every media event cut, and a retained rollback. */
static bool running_program;
int proc_update_holders(const char *path,char name[256])
{
    if(running_program && !strcmp(path,"/Programs/desktop")) {
        strcpy(name,"Ciuki desktop"); return -FS_EBUSY;
    }
    return 0;
}
static void live_fixture(void)
{
    fixture();
    char k[65],d[65],t[65],sf[65];
    hexof(old_kernel,sizeof(old_kernel),k);hexof(new_desktop,sizeof(new_desktop),d);hexof(new_tool,sizeof(new_tool),t);
    snprintf(new_sfc,sizeof(new_sfc),"; live fixture\n%s %u /Programs/desktop\n%s %u /Programs/newtool\n%s %u /System/VMM.ELF\n",
             d,NEW_DESKTOP,t,NEW_TOOL,k,OLD_KERNEL);
    hexof(new_sfc,strlen(new_sfc),new_identity);hexof(new_sfc,strlen(new_sfc),sf);
    char manifest[2048];
    int n=snprintf(manifest,sizeof(manifest),
        "cup=1\nversion=live-fixture\nbase_image_sha256=unknown\nbase_identity=%s\ntarget_identity=%s\n"
        "title=CiukiOS Update\ncomponents=Applications and libraries; Version records\napply=live\nrestart_files=0\n"
        "file replace %u %s /Programs/desktop\nfile add %u %s /Programs/newtool\n"
        "file remove 0 - /Programs/oldtool\nfile replace %u %s /System/SFC.LST\n",
        old_identity,new_identity,NEW_DESKTOP,d,NEW_TOOL,t,(unsigned)strlen(new_sfc),sf);
    CHECK(n>0 && (size_t)n<sizeof(manifest));
    uint8_t h[16];memcpy(h,"CUP1",4);fs_wr32(h+4,(uint32_t)n);fs_wr32(h+8,2);
    fs_wr32(h+12,NEW_DESKTOP+NEW_TOOL+(uint32_t)strlen(new_sfc));
    uint32_t at=0;append(&at,h,16);append(&at,manifest,(size_t)n);append(&at,"OK",2);
    append(&at,new_desktop,sizeof(new_desktop));append(&at,new_tool,sizeof(new_tool));append(&at,new_sfc,strlen(new_sfc));package_bytes=at;
}
static void check_live(void)
{
    CHECK(file_is("C:/System/VMM.ELF",old_kernel,sizeof(old_kernel)));
    CHECK(file_is("C:/Programs/desktop",new_desktop,sizeof(new_desktop)));
    CHECK(file_is("C:/Programs/newtool",new_tool,sizeof(new_tool)));
    CHECK(!present("C:/Programs/oldtool") && !present("C:/System/Update/PENDING"));
    CHECK(file_is("C:/System/SFC.LST",new_sfc,strlen(new_sfc)));
    CHECK(file_is("C:/System/Rollback/Programs/desktop",old_desktop,sizeof(old_desktop)));
    CHECK(!present("C:/System/Update/RECOVER"));
}
static int live_work(void)
{ struct update_result out;char names[256];return update_live_apply(&table,2,&out,names); }
static void after_live_cut(void)
{
    struct update_status status;OK(update_status(&table,2,&status));
    struct update_result out;
    if(status.rollback_recovery) { OK(update_boot_rollback(&table,2,&out)); check_old(true); }
    else {
        int e=update_boot_apply(&table,2,&out);CHECK(!e || e==-FS_ENOENT);
        if(e==-FS_ENOENT) { OK(update_cancel(&table,2)); OK(update_recovery_finish(&table,2)); }
        check_live();OK(update_boot_rollback(&table,2,&out));check_old(true);
    }
}
static void *fenced_opener(void *arg)
{
    (void)arg;
    if(!vfs_update_blocked() || vfs_open(&table,"C:/Programs/desktop",VFS_READ,VFS_DENY_NONE,0)!=-FS_EBUSY ||
       vfs_update_begin()!=-FS_EBUSY)return (void *)1;
    vfs_update_end();
    if(!vfs_update_blocked() || vfs_delete(&table,"C:/Programs/desktop")!=-FS_EBUSY ||
       vfs_rename(&table,"C:/Programs/desktop","C:/Programs/moved")!=-FS_EBUSY ||
       vfs_mkdir(&table,"C:/Programs/racing",0)!=-FS_EBUSY)return (void *)1;
    return NULL;
}
static void live_scenario(void)
{
    live_fixture(); struct storage *s=start();OK(storage_enable_write(s,2));install_old();
    OK(stage_work());
    struct update_status st;OK(update_status(&table,2,&st));
    CHECK(st.pending && !st.restart && st.restart_files==0 && !strcmp(st.title,"CiukiOS Update"));
    char names[256];struct update_result out;
    int fd=vfs_open(&table,"C:/Programs/desktop",VFS_READ,VFS_DENY_NONE,0);CHECK(fd>=0);
    CHECK(update_live_apply(&table,2,&out,names)==-FS_EBUSY && names[0]);check_old(true);OK(vfs_close(&table,fd));
    running_program=true;
    CHECK(update_live_apply(&table,2,&out,names)==-FS_EBUSY && strstr(names,"Ciuki desktop"));check_old(true);
    running_program=false;
    OK(vfs_update_begin());CHECK(!vfs_update_blocked());
    pthread_t opener;void *opened=NULL;CHECK(!pthread_create(&opener,NULL,fenced_opener,NULL));CHECK(!pthread_join(opener,&opened) && !opened);vfs_update_end();
    OK(update_live_apply(&table,2,&out,names));CHECK(!out.kernel_changed && out.files==4);check_live();
    OK(update_boot_rollback(&table,2,&out));check_old(true);
    stop(s,true);bootlog_reset();fake_reset(&media[0]);
    s=start();OK(storage_enable_write(s,2));install_old();OK(stage_work());stop(s,true);bootlog_reset();media[0].undo_count=0;
    unsigned events=count_events(live_work);
    s=start();OK(storage_enable_write(s,2));media[0].cut_at=media[0].events+events/2;
    CHECK(live_work()<0 && media[0].cut);discard_cut(s);bootlog_reset();
    s=start();OK(storage_enable_write(s,2));OK(update_status(&table,2,&st));CHECK(st.pending && st.recovering);
    write_file("C:/System/Update/MANIFEST.CUP","damaged",7);
    CHECK(update_boot_apply(&table,2,&out)<0 && out.rolled_back);check_old(true);
    stop(s,false);bootlog_reset();fake_reset(&media[0]);
    puts("PASS fx-updateux damaged manifest after partial live publication restores the retained rollback set");
    cut_every_event("live apply",live_work,after_live_cut);
    s=start();OK(storage_enable_write(s,2));int cleanup=update_boot_rollback(&table,2,&out);CHECK(!cleanup || cleanup==-FS_ENOENT);
    const char *paths[]={"C:/System/VMM.ELF","C:/Programs/desktop","C:/Programs/oldtool","C:/System/SFC.LST","C:/System/Update/APPLIED.TXT"};
    for(unsigned i=0;i<sizeof(paths)/sizeof(*paths);i++){int e=vfs_delete(&table,paths[i]);CHECK(!e || e==-FS_ENOENT);}
    (void)vfs_rmdir(&table,"C:/System/Update");(void)vfs_rmdir(&table,"C:/Programs");stop(s,true);bootlog_reset();media[0].undo_count=0;
    puts("PASS fx-updateux live: holders, launch preflight, open fence, live identity, rollback, every-event power cuts");
}

/* fx-safedisc round 7: C:\WINDOWS\WIN.INI from its read-only default,
 * only when absent (update_seed_absent; update_boot.c seed_watch). */
static void seed_scenario(void)
{
    static const char def[] = "[windows]\r\nload=\r\nrun=\r\nNullPort=None\r\n", mine[] = "[windows]\r\nload=game.exe\r\n";
    static uint8_t big[65537];
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    int e = vfs_mkdir(&table, "C:/WINDOWS", 0); CHECK(!e || e == -FS_EEXIST);
    e = vfs_mkdir(&table, "C:/System/Win32", 0); CHECK(!e || e == -FS_EEXIST);
    CHECK(!present("C:/WINDOWS/WIN.INI") && !present("C:/System/Win32/WIN.INI"));
    /* No default (the Windows personality is not installed): nothing. */
    CHECK(update_seed_absent(&table, 2, "/WINDOWS/WIN.INI", "/System/Win32/WIN.INI") == 1 && !present("C:/WINDOWS/WIN.INI"));
    write_file("C:/System/Win32/WIN.INI", def, strlen(def));
    write_file("C:/WINDOWS/WIN.INI.NEW", "torn", 4);   /* an interrupted earlier start */
    CHECK(update_seed_absent(&table, 2, "/WINDOWS/WIN.INI", "/System/Win32/WIN.INI") == 0);
    CHECK(file_is("C:/WINDOWS/WIN.INI", def, strlen(def)) && !present("C:/WINDOWS/WIN.INI.NEW"));
    CHECK(file_is("C:/System/Win32/WIN.INI", def, strlen(def)));
    /* The user's file is never replaced, and a second start changes nothing. */
    write_file("C:/WINDOWS/WIN.INI", mine, strlen(mine));
    CHECK(update_seed_absent(&table, 2, "/WINDOWS/WIN.INI", "/System/Win32/WIN.INI") == 1);
    CHECK(file_is("C:/WINDOWS/WIN.INI", mine, strlen(mine)) && !present("C:/WINDOWS/WIN.INI.NEW"));
    /* A missing folder is an error with nothing left; a folder or an
     * oversized file is no default. */
    CHECK(update_seed_absent(&table, 2, "/NOWIN/WIN.INI", "/System/Win32/WIN.INI") < 0 && !present("C:/NOWIN"));
    CHECK(update_seed_absent(&table, 2, "/WINDOWS/OTHER.INI", "/System/Win32") == 1 && !present("C:/WINDOWS/OTHER.INI"));
    write_file("C:/System/Win32/BIG.INI", big, sizeof(big));
    CHECK(update_seed_absent(&table, 2, "/WINDOWS/BIG.INI", "/System/Win32/BIG.INI") == -FS_EFBIG &&
          !present("C:/WINDOWS/BIG.INI") && !present("C:/WINDOWS/BIG.INI.NEW"));
    const char *made[] = { "C:/System/Win32/BIG.INI", "C:/System/Win32/WIN.INI", "C:/WINDOWS/WIN.INI" };
    for (unsigned i = 0; i < 3; i++) OK(vfs_delete(&table, made[i]));
    (void)vfs_rmdir(&table, "C:/WINDOWS"); (void)vfs_rmdir(&table, "C:/System/Win32");
    stop(s, true); bootlog_reset();
    printf("PASS fx-safedisc round 7 WIN.INI seed: created from the default when absent (torn copy replaced), "
           "never replaced, no default no file, errors leave nothing\n");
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
    resumed_apply_no_room();
    patch_scenario();
    live_scenario();
    seed_scenario();
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    printf("fx-ota update apply: %u checks\n", checks);
    return 0;
}
