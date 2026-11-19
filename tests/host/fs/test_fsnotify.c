/* fx-gap61 w32r3: FAT directory change notifications on the production VFS
 * and FAT code (vfs_watch_*, vfs.h), through the legacy (DOS) table API: the
 * same fat.c mutation paths the native and Win32 frontends reach. Windows
 * semantics modelled: Microsoft Learn FindFirstChangeNotification (filters
 * FILE_NAME, DIR_NAME, ATTRIBUTES, SIZE, LAST_WRITE; bWatchSubtree).
 * SPDX-License-Identifier: GPL-2.0-only */
#define main previous_fs_main
#include "test_fs.c"
#undef main

static unsigned hit[8];
static void bump(void *context) { (*(unsigned *)context)++; }
static struct vfs_watch *watch_dir(uint32_t dir, bool subtree, uint32_t filter, uint32_t owner, unsigned *counter) {
    struct vfs_watch *w = 0;
    vfs_lock(&vfs, vfs_drive_mask(2));
    OK(vfs_watch_add_locked(&vfs, &vol, dir, subtree, filter, owner, bump, counter, &w));
    vfs_unlock(&vfs);
    CHECK(w);
    return w;
}
static uint32_t cluster_of(const char *path) {
    struct fat_entry e; OK(vfs_stat(&table, path, &e)); CHECK(e.attr & FAT_ATTR_DIR); return e.first;
}
static void touch(const char *name) { int h = vfs_open(&table, name, VFS_READ | VFS_WRITE | VFS_CREATE | VFS_EXCLUSIVE, VFS_DENY_NONE, 0); CHECK(h >= 0); OK(vfs_close(&table, h)); }
static void wr(const char *name, unsigned bytes) {
    int h = vfs_open(&table, name, VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(h >= 0);
    size_t n; OK(vfs_write(&table, h, big, bytes, &n)); CHECK(n == bytes); OK(vfs_commit(&table, h)); OK(vfs_close(&table, h));
}

static void notify_tests(struct fake *f) {
    mounted(f, true);
    memset(hit, 0, sizeof(hit));
    OK(vfs_mkdir(&table, "C:/Watched", 0)); OK(vfs_mkdir(&table, "C:/Watched/Sub", 0));
    OK(vfs_mkdir(&table, "C:/Watched/Sub/Deep", 0)); OK(vfs_mkdir(&table, "C:/Other", 0));
    uint32_t watched = cluster_of("C:/Watched"), sub = cluster_of("C:/Watched/Sub");
    const uint32_t names = VFS_NOTIFY_FILE_NAME | VFS_NOTIFY_DIR_NAME;

    /* 1. A flat watch sees its own directory only. */
    struct vfs_watch *flat = watch_dir(watched, false, names, 1, &hit[0]);
    struct vfs_watch *tree = watch_dir(watched, true, names, 1, &hit[1]);
    struct vfs_watch *root = watch_dir(0, true, names, 2, &hit[2]);
    CHECK(tree->ndirs == 3 && !tree->wide);          /* Watched, Sub, Deep */
    touch("C:/Watched/a.txt");
    CHECK(hit[0] == 1 && hit[1] == 1 && hit[2] == 1 && flat->pending && tree->pending);
    touch("C:/Watched/Sub/b.txt");
    CHECK(hit[0] == 1 && hit[1] == 2 && hit[2] == 2);          /* subtree only */
    touch("C:/Watched/Sub/Deep/c.txt");
    CHECK(hit[0] == 1 && hit[1] == 3 && hit[2] == 3);
    touch("C:/Other/d.txt");
    CHECK(hit[0] == 1 && hit[1] == 3 && hit[2] == 4);          /* outside the tree: only the root watch */
    touch("C:/e.txt");
    CHECK(hit[0] == 1 && hit[1] == 3 && hit[2] == 5);

    /* 2. FindNextChangeNotification re-arms; events after it signal again. */
    vfs_watch_rearm(&vfs, flat); CHECK(!flat->pending);
    OK(vfs_delete(&table, "C:/Watched/a.txt"));
    CHECK(hit[0] == 2 && flat->pending && hit[1] == 4);

    /* 3. A directory created in the tree joins the subtree set. */
    OK(vfs_mkdir(&table, "C:/Watched/Sub/New", 0));
    CHECK(hit[1] == 5 && tree->ndirs == 4 && hit[0] == 2);
    touch("C:/Watched/Sub/New/f.txt");
    CHECK(hit[1] == 6);
    OK(vfs_delete(&table, "C:/Watched/Sub/New/f.txt")); CHECK(hit[1] == 7);
    OK(vfs_rmdir(&table, "C:/Watched/Sub/New"));
    CHECK(hit[1] == 8 && tree->ndirs == 3);           /* removed from the set */

    /* 4. Rename: both parents are told; a directory moved in makes the watch wide. */
    unsigned before = hit[1];
    touch("C:/Other/m.txt");
    OK(vfs_rename(&table, "C:/Other/m.txt", "C:/Watched/m2.txt"));
    CHECK(hit[1] == before + 1);                       /* arrival only: the source is outside */
    OK(vfs_rename(&table, "C:/Watched/m2.txt", "C:/Watched/m3.txt"));
    CHECK(hit[1] == before + 2 && hit[0] >= 3);
    OK(vfs_mkdir(&table, "C:/Other/Mover", 0));
    CHECK(!tree->wide);
    OK(vfs_rename(&table, "C:/Other/Mover", "C:/Watched/Mover"));
    CHECK(tree->wide);                                  /* subdirectories unknown: conservative */
    unsigned wide_hits = hit[1];
    touch("C:/Other/after.txt");
    CHECK(hit[1] == wide_hits + 1);                     /* wide: any change on the volume */
    vfs_watch_remove(&vfs, tree);

    /* 5. Filters: SIZE / LAST_WRITE, ATTRIBUTES and names are separate classes. */
    unsigned size_hits = 0, attr_hits = 0, time_hits = 0;
    struct vfs_watch *size = watch_dir(watched, false, VFS_NOTIFY_SIZE, 3, &size_hits);
    struct vfs_watch *attr = watch_dir(watched, false, VFS_NOTIFY_ATTRIBUTES, 3, &attr_hits);
    struct vfs_watch *when = watch_dir(watched, false, VFS_NOTIFY_LAST_WRITE, 3, &time_hits);
    touch("C:/Watched/w.bin");
    CHECK(!size_hits && !attr_hits && !time_hits);       /* a create is a name change */
    wr("C:/Watched/w.bin", 3000);
    CHECK(size_hits >= 1 && !attr_hits && time_hits >= 1);
    unsigned s0 = size_hits;
    OK(vfs_attrib(&table, "C:/Watched/w.bin", FAT_ATTR_RO));
    CHECK(attr_hits == 1 && size_hits == s0);
    OK(vfs_attrib(&table, "C:/Watched/w.bin", 0));
    CHECK(attr_hits == 2);
    struct fat_times t = { .write_date = (uint16_t)((2025 - 1980) * 512 + 3 * 32 + 4), .write_time = 6 * 2048 };
    unsigned a0 = attr_hits, w0 = time_hits;
    OK(vfs_set_times(&table, "C:/Watched/w.bin", &t, VFS_TIME_WRITE));
    CHECK(time_hits == w0 + 1 && attr_hits == a0);
    vfs_watch_remove(&vfs, size); vfs_watch_remove(&vfs, attr); vfs_watch_remove(&vfs, when);

    /* 6. Bounded per owner and in all; slots return on remove. */
    struct vfs_watch *own[VFS_WATCH_OWNER]; unsigned sink = 0;
    for (unsigned i = 0; i < VFS_WATCH_OWNER; i++) own[i] = watch_dir(watched, false, names, 9, &sink);
    struct vfs_watch *extra = 0;
    vfs_lock(&vfs, vfs_drive_mask(2));
    CHECK(vfs_watch_add_locked(&vfs, &vol, watched, false, names, 9, bump, &sink, &extra) == -FS_ENOSPC);
    CHECK(vfs_watch_add_locked(&vfs, &vol, watched, false, 0, 10, bump, &sink, &extra) == -FS_EINVAL);
    CHECK(vfs_watch_add_locked(&vfs, &vol, watched, false, 0x200, 10, bump, &sink, &extra) == -FS_EINVAL);
    vfs_unlock(&vfs);
    vfs_watch_remove(&vfs, own[0]);
    own[0] = watch_dir(watched, false, names, 9, &sink);
    for (unsigned i = 0; i < VFS_WATCH_OWNER; i++) vfs_watch_remove(&vfs, own[i]);

    /* 7. A nested watch (not at the root) sees an in-place rename of a directory below it. */
    struct vfs_watch *nested = watch_dir(sub, true, names, 4, &hit[3]);
    CHECK(nested->ndirs == 2);                          /* Sub, Deep */
    OK(vfs_rename(&table, "C:/Watched/Sub/Deep", "C:/Watched/Sub/Deeper"));
    CHECK(hit[3] == 1);
    touch("C:/Watched/Sub/Deeper/in.txt");
    CHECK(hit[3] == 2);
    vfs_watch_remove(&vfs, nested);

    /* 8. A raw volume change (media swap, offline write) signals every watch of the volume. */
    unsigned raw = 0; struct vfs_watch *rawwatch = watch_dir(sub, false, VFS_NOTIFY_SIZE, 5, &raw);
    vfs_raw_changed(&vfs, &vol);
    CHECK(raw == 1 && rawwatch->pending);
    vfs_watch_remove(&vfs, rawwatch);

    vfs_watch_remove(&vfs, flat); vfs_watch_remove(&vfs, root);
    for (unsigned i = 0; i < VFS_WATCHES; i++) CHECK(!vfs.watches[i]);   /* no leak */
    unmounted(); groups++;
    printf("PASS FAT%u fsnotify create/delete/rename/write/attr/subtree/rearm/limits\n", vol.type);
}
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_fsnotify image...\n"); return 2; }
    fs_set_calendar_clock(test_clock);
    for (int i = 1; i < argc; i++) {
        struct fake f; OK(fake_open(&f, argv[i]));
        for (unsigned k = 0; k < sizeof(big); k++) big[k] = seed(k);
        notify_tests(&f); fake_close(&f);
    }
    printf("RESULT groups=%u checks=%u failures=0 ASan/UBSan=enabled\n", groups, checks);
    return 0;
}
