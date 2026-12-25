/* fx-gap61 w32r3: FAT directory change notifications on the production VFS
 * and FAT code (vfs_watch_*, vfs.h), through the legacy (DOS) table API: the
 * same fat.c mutation paths the native and Win32 frontends reach. Windows
 * semantics modelled: Microsoft Learn FindFirstChangeNotification (filters
 * FILE_NAME, DIR_NAME, ATTRIBUTES, SIZE, LAST_WRITE; bWatchSubtree).
 * SPDX-License-Identifier: GPL-2.0-only */
#define main previous_fs_main
#include "test_fs.c"
#undef main
#include "network_provider.h"
#include "vfs_network.h"
#include <strings.h>
#include <errno.h>

static unsigned hit[8];
static void bump(void *context) { (*(unsigned *)context)++; }
static struct vfs_watch *watch_dir(uint32_t dir, unsigned subtree, uint32_t filter, uint32_t owner, unsigned *counter) {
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

/* fx-duke3dperf: arming a subtree watch reads the whole tree inside the
 * caller's system call, and the kernel is not preemptible between its
 * preemption points. Trial machine, boot 93 (upd12x), Duke Nukem 3D in full
 * screen: every re-arm of the desktop's shortcut-folder watches (C:/Games is
 * one of them, watched as a subtree) came with `[audio] transport error-halt
 * ... task=desktop stretch_ms=39-40` (6 of 6 halts of the boot), a VM IRQ 0
 * latency of 37-50 ms and a 41 ms scheduler wait of the foreground VM: one
 * 40 ms run of a priority-7 desktop thread ahead of the priority-9 VM and the
 * audio refill (transport lead 8 x 5.33 ms). A cached directory step and a
 * FAT walk already reach fs_service (the filesystem's preemption point,
 * fs_port.c) within a bounded amount of work; the arming walk must too.
 * Modelled tree: a Games folder of 24 titles, each with its files and a Data
 * folder (49 directories, within VFS_WATCH_DIRS), read once beforehand as the
 * desktop's shortcut scan does, so the walk runs from the cache as on the
 * trial machine. */
static unsigned service_calls;
/* During the arming walk only: what the walking thread holds at each
 * checkpoint, and another reader of C: (the full-screen DOS VM reading its
 * game data) served there; at the first checkpoint a directory of the tree
 * is removed and another created, as an installer or the game could. */
static bool arm_probe;
static unsigned free_points, served_reads, mutations;
void fs_host_service(void) {
    if (!arm_probe) return;   /* the walk's own checkpoints only, not the probe reader's */
    service_calls++;
    /* Free: no reservation, no drive inside a step's I/O window (its guard),
     * the namespace not held. */
    bool free = !vfs.active && !vfs.mutating && !pthread_mutex_trylock(&vfs.lock);
    if (free) pthread_mutex_unlock(&vfs.lock);
    if (!free) return;
    free_points++;
    arm_probe = false;   /* no nested probe inside the reader's own calls */
    struct fat_entry e;
    if (!vfs_stat(&table, "C:/Games/Game 05/FILE0001.DAT", &e)) served_reads++;
    if (!mutations++) {
        OK(vfs_rmdir(&table, "C:/Games/Empty A"));
        OK(vfs_mkdir(&table, "C:/Games/Game 05/New dir", 0));
    }
    arm_probe = true;
}
static unsigned list_dir(const char *pattern) {
    struct vfs_find find; struct fat_entry e; unsigned n = 0;
    int err = vfs_find_first(&table, pattern, FAT_ATTR_DIR, &find, &e);
    while (!err) { n++; err = vfs_find_next(&table, &find, &e); }
    CHECK(err == -FS_ENOENT);
    return n;
}
static bool watch_has_dir(const struct vfs_watch *w, uint32_t cluster) {
    for (unsigned i = 0; i < w->ndirs; i++) if (w->dirs[i] == cluster) return true;
    return false;
}
static void arm_cost_tests(struct fake *f) {
    mounted(f, true);
    enum { GAMES = 24, FILES = 40, DATA_FILES = 12, BIG = 300 };
    char path[FS_PATH_BYTES];
    OK(vfs_mkdir(&table, "C:/Games", 0));
    OK(vfs_mkdir(&table, "C:/Games/Empty A", 0)); OK(vfs_mkdir(&table, "C:/Games/Empty B", 0));
    unsigned entries = 2;
    for (unsigned g = 0; g < GAMES; g++) {
        snprintf(path, sizeof(path), "C:/Games/Game %02u", g); OK(vfs_mkdir(&table, path, 0));
        snprintf(path, sizeof(path), "C:/Games/Game %02u/Data", g); OK(vfs_mkdir(&table, path, 0));
        /* One title with a large folder: the bound holds inside a directory too. */
        unsigned files = g == 0 ? BIG : FILES;
        for (unsigned k = 0; k < files; k++) {
            snprintf(path, sizeof(path), "C:/Games/Game %02u/FILE%04u.DAT", g, k); touch(path);
        }
        for (unsigned k = 0; k < DATA_FILES; k++) {
            snprintf(path, sizeof(path), "C:/Games/Game %02u/Data/Level %02u.map", g, k); touch(path);
        }
        entries += 1 + files + 1 + DATA_FILES;   /* the title in Games, its files, Data, Data's files */
    }
    /* The desktop's shortcut scan read these folders just before. */
    unsigned listed = list_dir("C:/Games/*.*");
    for (unsigned g = 0; g < GAMES; g++) {
        snprintf(path, sizeof(path), "C:/Games/Game %02u/*.*", g); listed += list_dir(path);
        snprintf(path, sizeof(path), "C:/Games/Game %02u/Data/*.*", g); listed += list_dir(path);
    }
    CHECK(listed >= entries);
    unsigned before = service_calls;
    free_points = served_reads = mutations = 0;
    const uint32_t filter = VFS_NOTIFY_FILE_NAME | VFS_NOTIFY_DIR_NAME | VFS_NOTIFY_LAST_WRITE;
    uint32_t games_dir = cluster_of("C:/Games");
    arm_probe = true;
    struct vfs_watch *games = watch_dir(games_dir, true, filter, 3, &hit[4]);
    arm_probe = false;
    unsigned services = service_calls - before;
    printf("fx-duke3dperf FAT%u subtree arm: dirs=%u entries=%u checkpoints=%u entries_per_checkpoint=%u "
           "nothing_held=%u reads_served=%u\n", vol.type, games->ndirs, entries, services,
           services ? entries / services : entries, free_points, served_reads);
    /* At least one checkpoint per 32 entries walked (the T23 walks about
     * 1 entry per 10 us cached: 32 entries is well under a millisecond). */
    CHECK(services * 32u >= entries);
    /* Each one with the namespace and every drive released, so a C: reader
     * is served there instead of waiting for the whole walk. */
    CHECK(free_points * 32u >= entries && served_reads == free_points && mutations >= 1);
#ifdef VFS_WATCH_SCAN_SERVICE
    CHECK(vfs.watch_scan_run_max <= VFS_WATCH_SCAN_SERVICE);
    CHECK(vfs.watch_scan_entries >= entries - 2);
#endif
    /* Exactly the tree as it is now: Empty A removed during the walk, New
     * dir created during it (Games, 24 titles, 24 Data, Empty B, New dir). */
    CHECK(games->ndirs == 1 + 2 * GAMES + 2 && !games->wide);
    CHECK(watch_has_dir(games, cluster_of("C:/Games/Empty B")) && watch_has_dir(games, cluster_of("C:/Games/Game 05/New dir")));
    /* The watch is complete: files in the large folder, a Data folder, the
     * remaining empty folder and the folder created during the walk signal it. */
    hit[4] = 0;
    touch("C:/Games/Game 00/NEW.DAT"); touch("C:/Games/Game 23/Data/New.map");
    touch("C:/Games/Empty B/b.txt"); touch("C:/Games/Game 05/New dir/n.txt");
    CHECK(hit[4] == 4);
    vfs_watch_remove(&vfs, games);
    for (unsigned i = 0; i < VFS_WATCHES; i++) CHECK(!vfs.watches[i]);
    unmounted(); groups++;
    printf("PASS FAT%u fx-duke3dperf subtree watch arming reaches a preemption checkpoint every <=32 entries\n", vol.type);
}
/* ---- fx-q3cpu2 round 2: a subtree watch bounded to a number of levels ----
 * Trial machine, boot 128: the desktop watches its shortcut roots as whole
 * subtrees although its scan reads three levels of them; C:/Games holds the
 * installed games' own trees, more directories than a watch follows
 * (VFS_WATCH_DIRS), so that watch was wide and signalled every write on the
 * volume, the system log's among them, several times a second. Windows
 * registers the folders its shell shows (SHChangeNotifyRegister with a
 * non-recursive entry per folder, or FindFirstChangeNotification on each);
 * a watch of `levels` levels follows exactly the directories of those
 * levels. Modelled tree: 20 titles, each Data/Maps/Deep (81 directories). */
static unsigned level_of(const struct vfs_watch *w, uint32_t cluster) {
    for (unsigned i = 0; i < w->ndirs; i++) if (w->dirs[i] == cluster) return w->level[i];
    return 0;
}
static void level_tests(struct fake *f) {
    mounted(f, true);
    enum { TITLES = 20 };
    char path[FS_PATH_BYTES];
    OK(vfs_mkdir(&table, "C:/Lv", 0)); OK(vfs_mkdir(&table, "C:/Logs", 0)); OK(vfs_mkdir(&table, "C:/Away", 0));
    touch("C:/Logs/boot.log");
    for (unsigned g = 0; g < TITLES; g++) {
        static const char *below[] = {"", "/Data", "/Data/Maps", "/Data/Maps/Deep"};
        for (unsigned k = 0; k < 4; k++) { snprintf(path, sizeof(path), "C:/Lv/T%02u%s", g, below[k]); OK(vfs_mkdir(&table, path, 0)); }
    }
    touch("C:/Lv/T03/Data/play.lnk"); touch("C:/Lv/T03/Data/Maps/deep.txt");
    const uint32_t filter = VFS_NOTIFY_FILE_NAME | VFS_NOTIFY_DIR_NAME | VFS_NOTIFY_LAST_WRITE;
    uint32_t lv = cluster_of("C:/Lv");
    memset(hit, 0, sizeof(hit));
    unsigned scanned = vfs.watch_scan_entries;
    struct vfs_watch *whole = watch_dir(lv, 1, filter, 5, &hit[0]);
    unsigned whole_entries = vfs.watch_scan_entries - scanned; scanned = vfs.watch_scan_entries;
    struct vfs_watch *three = watch_dir(lv, 3, filter, 5, &hit[1]);
    unsigned three_entries = vfs.watch_scan_entries - scanned;
    /* The whole subtree cannot be followed; three levels are 41 directories. */
    CHECK(whole->wide && !three->wide && three->ndirs == 1 + 2 * TITLES && three->levels == 3);
    CHECK(level_of(three, lv) == 1 && level_of(three, cluster_of("C:/Lv/T07")) == 2 && level_of(three, cluster_of("C:/Lv/T07/Data")) == 3);
    CHECK(!level_of(three, cluster_of("C:/Lv/T07/Data/Maps")));
    /* The arming walk does not read the last level's directories. */
    CHECK(three_entries && three_entries < whole_entries + 2 * TITLES);
    /* The system's log and a file elsewhere: only the wide watch signals. */
    wr("C:/Logs/boot.log", 512); touch("C:/Away/x.txt");
    CHECK(hit[0] == 2 && hit[1] == 0);
    for (unsigned k = 0; k < 40; k++) wr("C:/Logs/boot.log", 512);   /* ten seconds of log writes at four a second */
    CHECK(hit[0] == 42 && hit[1] == 0 && !three->pending);
    /* Inside the three levels: names and writes; below them: nothing. */
    touch("C:/Lv/new.lnk"); touch("C:/Lv/T05/new.lnk"); touch("C:/Lv/T05/Data/new.lnk"); wr("C:/Lv/T03/Data/play.lnk", 64);
    CHECK(hit[1] == 4);
    touch("C:/Lv/T05/Data/Maps/new.txt"); wr("C:/Lv/T03/Data/Maps/deep.txt", 64); touch("C:/Lv/T05/Data/Maps/Deep/d.txt");
    CHECK(hit[1] == 4);
    /* New directories: followed down to level 3, named but not followed below. */
    OK(vfs_mkdir(&table, "C:/Lv/T05/Extra", 0));
    CHECK(hit[1] == 5 && three->ndirs == 2 + 2 * TITLES && level_of(three, cluster_of("C:/Lv/T05/Extra")) == 3);
    touch("C:/Lv/T05/Extra/e.lnk"); CHECK(hit[1] == 6);
    OK(vfs_mkdir(&table, "C:/Lv/T05/Extra/Below", 0));
    CHECK(hit[1] == 7 && three->ndirs == 2 + 2 * TITLES && !three->wide);
    touch("C:/Lv/T05/Extra/Below/b.txt"); CHECK(hit[1] == 7);
    /* A removal keeps every other directory's level. */
    OK(vfs_delete(&table, "C:/Lv/T05/Extra/Below/b.txt")); OK(vfs_rmdir(&table, "C:/Lv/T05/Extra/Below"));
    OK(vfs_delete(&table, "C:/Lv/T05/Extra/e.lnk"));
    unsigned before = hit[1];
    OK(vfs_rmdir(&table, "C:/Lv/T05/Extra"));
    CHECK(hit[1] == before + 1 && three->ndirs == 1 + 2 * TITLES);
    for (unsigned g = 0; g < TITLES; g++) {
        snprintf(path, sizeof(path), "C:/Lv/T%02u", g); CHECK(level_of(three, cluster_of(path)) == 2);
        snprintf(path, sizeof(path), "C:/Lv/T%02u/Data", g); CHECK(level_of(three, cluster_of(path)) == 3);
    }
    OK(vfs_mkdir(&table, "C:/Lv/Late", 0)); OK(vfs_mkdir(&table, "C:/Lv/Late/Sub", 0)); OK(vfs_mkdir(&table, "C:/Lv/Late/Sub/X", 0));
    CHECK(three->ndirs == 3 + 2 * TITLES && level_of(three, cluster_of("C:/Lv/Late")) == 2 &&
          level_of(three, cluster_of("C:/Lv/Late/Sub")) == 3 && !level_of(three, cluster_of("C:/Lv/Late/Sub/X")));
    /* A directory moved in at the last level has no followed subdirectory:
     * exact. One moved in above it has unknown ones: wide, as before. */
    OK(vfs_mkdir(&table, "C:/Away/M3", 0)); OK(vfs_mkdir(&table, "C:/Away/M3/In", 0)); OK(vfs_mkdir(&table, "C:/Away/M2", 0));
    OK(vfs_rename(&table, "C:/Away/M3", "C:/Lv/T09/M3"));
    CHECK(!three->wide && level_of(three, cluster_of("C:/Lv/T09/M3")) == 3);
    before = hit[1];
    touch("C:/Lv/T09/M3/m.lnk"); touch("C:/Lv/T09/M3/In/i.txt");
    CHECK(hit[1] == before + 1);
    wr("C:/Logs/boot.log", 512); CHECK(hit[1] == before + 1);
    OK(vfs_rename(&table, "C:/Away/M2", "C:/Lv/M2"));
    CHECK(three->wide);
    /* A level count beyond the bound is the whole subtree (the devctl
     * refuses it before; vfs.h VFS_WATCH_LEVELS). */
    struct vfs_watch *all = watch_dir(cluster_of("C:/Logs"), VFS_WATCH_LEVELS + 1, filter, 5, &hit[2]);
    CHECK(all->subtree && !all->levels);
    vfs_watch_remove(&vfs, all); vfs_watch_remove(&vfs, three); vfs_watch_remove(&vfs, whole);
    for (unsigned i = 0; i < VFS_WATCHES; i++) CHECK(!vfs.watches[i]);
    unmounted(); groups++;
    printf("PASS FAT%u fx-q3cpu2 level watch: 81 directories, whole subtree wide (42 signals for 41 log writes and one file elsewhere), "
           "three levels exact (41 directories, 0 signals), arming read %u entries instead of %u\n", vol.type, three_entries, whole_entries);
}
/* ---- fx-gap61 w32r4: fs_ro volumes (NTFS-like writable, CD-like read-only) ----
 * An in-memory fs_ro driver with the fx-bc-ntfsw write operations, mounted
 * through fs_ro_mount/vfs_attach_ro and changed through the production legacy
 * table (the same fs_ro wrappers NTFS uses from every frontend). */
#define MEM_NODES 96
#define MEM_ROOT 5u
struct mem_node { bool used, dir; uint64_t id, parent, size, ctime, atime, wtime; uint8_t attr; char name[64]; };
static struct mem_node mem[MEM_NODES];
static uint64_t mem_next;
static bool mem_writable;
static void mem_reset(bool writable) {
    memset(mem, 0, sizeof(mem)); mem_writable = writable; mem_next = 100;
    mem[0] = (struct mem_node){.used = true, .dir = true, .id = MEM_ROOT, .parent = MEM_ROOT};
}
static struct mem_node *mem_find(uint64_t id) { for (unsigned i = 0; i < MEM_NODES; i++) if (mem[i].used && mem[i].id == id) return &mem[i]; return 0; }
static struct mem_node *mem_child(uint64_t dir, const char *name) {
    for (unsigned i = 0; i < MEM_NODES; i++) if (mem[i].used && mem[i].id != MEM_ROOT && mem[i].parent == dir && path_equal(mem[i].name, name)) return &mem[i];
    return 0;
}
static struct mem_node *mem_add(uint64_t dir, const char *name, bool directory) {
    for (unsigned i = 0; i < MEM_NODES; i++) if (!mem[i].used) {
        mem[i] = (struct mem_node){.used = true, .dir = directory, .id = mem_next++, .parent = dir, .attr = directory ? 0 : 0x20, .wtime = 1};
        snprintf(mem[i].name, sizeof(mem[i].name), "%s", name); return &mem[i];
    }
    return 0;
}
static void mem_fill(const struct mem_node *n, struct fs_ro_node *out) {
    memset(out, 0, sizeof(*out)); out->id = n->id; out->parent = n->parent; out->size = n->size;
    out->attr = (uint8_t)((mem_writable ? n->attr : n->attr | FS_RO_READONLY) | (n->dir ? FS_RO_DIRECTORY : 0));
    out->create_time = n->ctime; out->access_time = n->atime; out->write_time = n->wtime;
    snprintf(out->name, sizeof(out->name), "%s", n->id == MEM_ROOT ? "/" : n->name);
}
static int m_probe(struct block_cache *c, struct blkdev *d, uint64_t start) { (void)c; (void)d; (void)start; return 0; }
static int m_mount(struct fs_ro_volume *v) { v->writable = mem_writable; v->volume_label[0] = 0; return 0; }
static void m_unmount(struct fs_ro_volume *v) { (void)v; }
static int m_root(struct fs_ro_volume *v, struct fs_ro_node *out) { (void)v; mem_fill(mem_find(MEM_ROOT), out); return 0; }
static int m_lookup(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out) {
    (void)v; struct mem_node *n = mem_child(dir, name); if (!n) return -FS_ENOENT; mem_fill(n, out); return 0;
}
static int m_readdir(struct fs_ro_volume *v, uint64_t dir, struct fs_ro_cursor *c, struct fs_ro_node *out) {
    (void)v;
    for (uint64_t i = c->opaque[0]; i < MEM_NODES; i++)
        if (mem[i].used && mem[i].id != MEM_ROOT && mem[i].parent == dir) { mem_fill(&mem[i], out); c->opaque[0] = i + 1; return 0; }
    return -FS_ENOENT;
}
static int m_read(struct fs_ro_volume *v, uint64_t id, uint64_t off, void *buf, size_t n, size_t *done) {
    (void)v; struct mem_node *m = mem_find(id); if (!m) return -FS_EIO;
    size_t left = off < m->size ? (size_t)(m->size - off) : 0; *done = n < left ? n : left; memset(buf, 0, *done); return 0;
}
static int m_metadata(struct fs_ro_volume *v, uint64_t id, struct fs_ro_node *out) {
    (void)v; struct mem_node *m = mem_find(id); if (!m) return -FS_ENOENT; mem_fill(m, out); out->parent = 0; return 0;
}
static uint32_t m_generation(struct fs_ro_volume *v) { return v->dev->media_generation; }
static int m_create(struct fs_ro_volume *v, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out) {
    (void)v; if (mem_child(dir, name)) return -FS_EEXIST;
    struct mem_node *n = mem_add(dir, name, directory); if (!n) return -FS_ENOSPC;
    n->attr = attr; mem_fill(n, out); return 0;
}
static int m_write(struct fs_ro_volume *v, uint64_t id, uint64_t off, const void *buf, size_t n, size_t *done) {
    (void)v; (void)buf; struct mem_node *m = mem_find(id); if (!m) return -FS_EIO;
    if (off + n > m->size) m->size = off + n;
    m->wtime++; *done = n; return 0;
}
static int m_resize(struct fs_ro_volume *v, uint64_t id, uint64_t size) {
    (void)v; struct mem_node *m = mem_find(id); if (!m) return -FS_EIO; m->size = size; m->wtime++; return 0;
}
static int m_remove(struct fs_ro_volume *v, uint64_t dir, const char *name) {
    (void)v; struct mem_node *n = mem_child(dir, name); if (!n) return -FS_ENOENT;
    if (n->dir) for (unsigned i = 0; i < MEM_NODES; i++) if (mem[i].used && mem[i].parent == n->id && mem[i].id != n->id) return -FS_ENOTEMPTY;
    n->used = false; return 0;
}
static int m_rename(struct fs_ro_volume *v, uint64_t fd, const char *from, uint64_t td, const char *to) {
    (void)v; struct mem_node *n = mem_child(fd, from); if (!n) return -FS_ENOENT; if (mem_child(td, to)) return -FS_EEXIST;
    n->parent = td; snprintf(n->name, sizeof(n->name), "%s", to); return 0;
}
static int m_set_attr(struct fs_ro_volume *v, uint64_t id, uint8_t attr) {
    (void)v; struct mem_node *m = mem_find(id); if (!m) return -FS_EIO; m->attr = attr; return 0;
}
static int m_set_times(struct fs_ro_volume *v, uint64_t id, uint64_t c, uint64_t a, uint64_t w) {
    (void)v; struct mem_node *m = mem_find(id); if (!m) return -FS_EIO;
    if (c) m->ctime = c; if (a) m->atime = a; if (w) m->wtime = w; return 0;
}
static int m_sync(struct fs_ro_volume *v) { (void)v; return 0; }
static int m_free(struct fs_ro_volume *v, uint64_t *bytes, uint32_t *cluster) { (void)v; *bytes = 1u << 20; *cluster = 4096; return 0; }
static const struct fs_ro_write_ops mem_write_ops = {m_create, m_write, m_resize, m_remove, m_rename, m_set_attr, m_set_times, m_sync, m_free, 0, 0};
static const struct fs_ro_ops mem_ops = {.name = "memfs", .probe = m_probe, .mount = m_mount, .unmount = m_unmount, .root = m_root,
    .lookup = m_lookup, .readdir = m_readdir, .read = m_read, .metadata = m_metadata, .generation = m_generation, .write = &mem_write_ops};
static struct fs_ro_volume rovol;
static struct vfs_watch *watch_ro(uint64_t dir, bool subtree, uint32_t filter, uint32_t owner, unsigned *counter) {
    struct vfs_watch *w = 0;
    vfs_lock(&vfs, vfs_drive_mask(4));
    OK(vfs_watch_add_ro_locked(&vfs, 4, &rovol, dir, subtree, filter, owner, bump, counter, &w));
    vfs_unlock(&vfs);
    CHECK(w);
    return w;
}
static uint64_t ro_id(uint64_t dir, const char *name) { struct mem_node *n = mem_child(dir, name); CHECK(n); return n->id; }
static void ro_tests(struct fake *disk) {
    const uint32_t names = VFS_NOTIFY_FILE_NAME | VFS_NOTIFY_DIR_NAME;
    mem_reset(true);
    OK(fs_ro_mount(&rovol, &mem_ops, &cache, &disk->dev, 0, disk->dev.capacity));
    CHECK(rovol.writable);
    unsigned media = 0; struct vfs_watch *early = 0;
    OK(vfs_attach_ro(&vfs, 4, &rovol));
    OK(vfs_mkdir(&table, "E:/Watched", 0)); OK(vfs_mkdir(&table, "E:/Watched/Sub", 0));
    OK(vfs_mkdir(&table, "E:/Watched/Sub/Deep", 0)); OK(vfs_mkdir(&table, "E:/Other", 0));
    uint64_t watched = ro_id(MEM_ROOT, "Watched"), sub = ro_id(watched, "Sub");
    unsigned flat_hits = 0, tree_hits = 0, size_hits = 0, attr_hits = 0, time_hits = 0, other_hits = 0;
    struct vfs_watch *flat = watch_ro(watched, false, names, 20, &flat_hits);
    struct vfs_watch *tree = watch_ro(watched, true, names, 20, &tree_hits);
    struct vfs_watch *size = watch_ro(watched, false, VFS_NOTIFY_SIZE, 21, &size_hits);
    struct vfs_watch *attr = watch_ro(watched, false, VFS_NOTIFY_ATTRIBUTES, 21, &attr_hits);
    struct vfs_watch *when = watch_ro(watched, false, VFS_NOTIFY_LAST_WRITE, 21, &time_hits);
    struct vfs_watch *other = watch_ro(ro_id(MEM_ROOT, "Other"), false, names, 22, &other_hits);
    early = watch_ro(MEM_ROOT, false, names, 23, &media);
    CHECK(tree->ndirs == 3 && !tree->wide);                          /* Watched, Sub, Deep read at add */
    /* create */
    touch("E:/Watched/a.txt");
    CHECK(flat_hits == 1 && tree_hits == 1 && !size_hits && !attr_hits && !other_hits && !media);
    touch("E:/Watched/Sub/Deep/b.txt");
    CHECK(flat_hits == 1 && tree_hits == 2);
    /* write and truncate: size and last write */
    wr("E:/Watched/a.txt", 3000);
    CHECK(size_hits >= 1 && time_hits >= 1 && !attr_hits && flat_hits == 1 && tree_hits == 2);
    /* attributes, then times */
    OK(vfs_attrib(&table, "E:/Watched/a.txt", FAT_ATTR_RO));
    CHECK(attr_hits == 1 && flat_hits == 1);
    unsigned t0 = time_hits, a0 = attr_hits;
    struct fat_times t = { .write_date = (uint16_t)((2025 - 1980) * 512 + 3 * 32 + 4), .write_time = 6 * 2048 };
    OK(vfs_set_times(&table, "E:/Watched/a.txt", &t, VFS_TIME_WRITE));
    CHECK(time_hits == t0 + 1 && attr_hits == a0);
    OK(vfs_attrib(&table, "E:/Watched/a.txt", 0));
    /* a directory created below joins the subtree; a moved-in directory makes it wide */
    OK(vfs_mkdir(&table, "E:/Watched/Sub/New", 0));
    CHECK(tree->ndirs == 4 && flat_hits == 1 && tree_hits == 3);
    touch("E:/Watched/Sub/New/c.txt"); CHECK(tree_hits == 4);
    OK(vfs_delete(&table, "E:/Watched/Sub/New/c.txt")); CHECK(tree_hits == 5);
    OK(vfs_rmdir(&table, "E:/Watched/Sub/New")); CHECK(tree_hits == 6 && tree->ndirs == 3);
    /* rename across directories signals both parents */
    touch("E:/Other/m.txt"); CHECK(other_hits == 1);
    OK(vfs_rename(&table, "E:/Other/m.txt", "E:/Watched/m.txt"));
    CHECK(other_hits == 2 && flat_hits == 2 && tree_hits == 7);
    OK(vfs_delete(&table, "E:/Watched/m.txt")); CHECK(flat_hits == 3 && tree_hits == 8);
    OK(vfs_mkdir(&table, "E:/Other/Mover", 0)); CHECK(!tree->wide);
    OK(vfs_rename(&table, "E:/Other/Mover", "E:/Watched/Sub/Mover"));
    CHECK(tree->wide && tree_hits == 9);
    /* a nested subtree watch sees an in-place directory rename below it */
    unsigned nested_hits = 0; struct vfs_watch *nested = watch_ro(sub, true, names, 24, &nested_hits);
    OK(vfs_rename(&table, "E:/Watched/Sub/Deep", "E:/Watched/Sub/Deeper")); CHECK(nested_hits == 1);
    touch("E:/Watched/Sub/Deeper/d.txt"); CHECK(nested_hits == 2);
    vfs_watch_remove(&vfs, nested);
    /* a data change whose directory has no cached view still signals (the parent cache) */
    rovol.parent_next = 0; memset(rovol.parent_cache, 0, sizeof(rovol.parent_cache));
    unsigned s0 = size_hits, osize_hits = 0;
    struct vfs_watch *osize = watch_ro(ro_id(MEM_ROOT, "Other"), false, VFS_NOTIFY_SIZE, 22, &osize_hits);
    wr("E:/Watched/a.txt", 100);
    CHECK(size_hits > s0 && !osize_hits);              /* the open's lookup named the directory: no volume-wide signal */
    vfs_watch_remove(&vfs, osize);
    /* fx-duke3dperf: the fs_ro arming walk offers the same preemption points
     * with nothing held, a C: reader served at each (Big: 40 files, 2 folders). */
    OK(vfs_mkdir(&table, "E:/Other/Big", 0)); OK(vfs_mkdir(&table, "E:/Other/Big/One", 0)); OK(vfs_mkdir(&table, "E:/Other/Big/Two", 0));
    for (unsigned k = 0; k < 40; k++) { char name[64]; snprintf(name, sizeof(name), "E:/Other/Big/f%02u.txt", k); touch(name); }
    unsigned big_hits = 0; uint64_t big_id = ro_id(ro_id(MEM_ROOT, "Other"), "Big");
    service_calls = free_points = served_reads = 0; mutations = 1;   /* a reader only, no mutation */
    arm_probe = true;
    struct vfs_watch *big = watch_ro(big_id, true, names, 26, &big_hits);
    arm_probe = false;
    CHECK(big->ndirs == 3 && !big->wide);
#ifdef VFS_WATCH_SCAN_SERVICE
    CHECK(big->scan_entries >= 42 && big->scan_services >= 2);
#endif
    printf("fx-duke3dperf fs_ro subtree arm: dirs=%u checkpoints=%u nothing_held=%u reads_served=%u\n",
           big->ndirs, service_calls, free_points, served_reads);
    /* The provider's own steps call fs_service inside their I/O windows too
     * (drive guard held); the walk's checkpoints are the free ones: 42/16. */
    CHECK(free_points >= 2 && served_reads == free_points);
    touch("E:/Other/Big/Two/new.txt"); CHECK(big_hits == 1);
    vfs_watch_remove(&vfs, big);
    /* media: eject (detach) and insert (attach) signal every watch of the letter */
    unsigned f0 = flat_hits;
    vfs_table_destroy(&table); OK(vfs_detach(&vfs, 4)); OK(vfs_table_init(&vfs, &table, 2));
    CHECK(media == 1 && flat_hits == f0 + 1 && early->drive == 4 && !early->ro);
    vfs_watch_remove(&vfs, flat); vfs_watch_remove(&vfs, tree); vfs_watch_remove(&vfs, size);
    vfs_watch_remove(&vfs, attr); vfs_watch_remove(&vfs, when); vfs_watch_remove(&vfs, other);
    /* CD-ROM: a read-only volume never mutates; insert, media swap and eject signal. */
    mem_reset(false); mem_add(MEM_ROOT, "SETUP", true); mem_add(MEM_ROOT, "README.TXT", false);
    OK(fs_ro_mount(&rovol, &mem_ops, &cache, &disk->dev, 0, disk->dev.capacity)); CHECK(!rovol.writable);
    vfs_watch_rearm(&vfs, early);
    OK(vfs_attach_ro(&vfs, 4, &rovol));
    CHECK(media == 2 && early->pending);                               /* disc inserted */
    unsigned cd_hits = 0; struct vfs_watch *cd = watch_ro(MEM_ROOT, true, VFS_NOTIFY_ALL, 25, &cd_hits);
    CHECK(cd->ndirs == 1);                                             /* nothing to read: the tree never changes */
    CHECK(vfs_mkdir(&table, "E:/NEW", 0) != 0 && !cd_hits);              /* EROFS: no change, no signal */
    disk->dev.media_generation++;                                      /* the disc was swapped */
    struct fat_entry st; CHECK(vfs_stat(&table, "E:/README.TXT", &st) != 0);
    CHECK(cd_hits == 1 && cd->pending && !cd->ro && cd->drive == 4);
    mem_reset(false); mem_add(MEM_ROOT, "OTHER.TXT", false);
    OK(fs_ro_mount(&rovol, &mem_ops, &cache, &disk->dev, 0, disk->dev.capacity));
    vfs_watch_rearm(&vfs, cd);
    OK(vfs_attach_ro(&vfs, 4, &rovol)); CHECK(cd_hits == 2 && cd->pending);
    vfs_watch_rearm(&vfs, cd);
    vfs_table_destroy(&table); OK(vfs_detach(&vfs, 4)); OK(vfs_table_init(&vfs, &table, 2));
    CHECK(cd_hits == 3);                                               /* ejected */
    vfs_watch_remove(&vfs, cd); vfs_watch_remove(&vfs, early);
    for (unsigned i = 0; i < VFS_WATCHES; i++) CHECK(!vfs.watches[i]);
    groups++;
    printf("PASS fs_ro fsnotify NTFS-class create/write/attr/times/subtree/rename/parent-cache, CD insert/swap/eject, arming nothing_held=%u\n",
           free_points);
}

/* ---- fx-gap61 w32r4: network shares ----
 * A provider model of an SMB server on the production router (network_provider.c,
 * vfs_network.c): the test changes the server's tree directly (another machine)
 * and through the router (this machine). */
#define SRV_ENTRIES 128
struct srv_entry { bool used, dir; char path[96]; uint64_t size; int64_t modified; uint32_t attr; };
static struct srv_entry srv[SRV_ENTRIES];
static bool srv_down;
static unsigned srv_lists;
static struct srv_entry *srv_find(const char *path) {
    if (!strcmp(path, "\\")) return 0;
    for (unsigned i = 0; i < SRV_ENTRIES; i++) if (srv[i].used && !strcasecmp(srv[i].path, path)) return &srv[i];
    return 0;
}
static struct srv_entry *srv_put(const char *path, bool dir) {
    struct srv_entry *e = srv_find(path); if (e) return e;
    for (unsigned i = 0; i < SRV_ENTRIES; i++) if (!srv[i].used) {
        srv[i] = (struct srv_entry){.used = true, .dir = dir, .modified = 1000, .attr = dir ? 16 : 32};
        snprintf(srv[i].path, sizeof(srv[i].path), "%s", path); return &srv[i];
    }
    CHECK(0); return 0;
}
static const char *srv_leaf(const char *p, size_t *parent) { const char *l = strrchr(p, '\\'); *parent = (size_t)(l - p); return l + 1; }
static void srv_info(const struct srv_entry *e, struct np_info *i) {
    memset(i, 0, sizeof(*i)); i->attributes = e ? e->attr : 16; i->size = e ? e->size : 0; i->modified = e ? e->modified : 1000;
}
static int s_accepts(const char *unc) { (void)unc; return 1; }
static int s_connect(void *p, const struct np_mapping *m, const char *pw, void **ctx) { (void)p; (void)m; (void)pw; *ctx = srv; return 0; }
static void s_disconnect(void *ctx) { (void)ctx; }
static int s_stat(void *ctx, const char *path, struct np_info *i) {
    (void)ctx; if (srv_down) return -EIO;
    struct srv_entry *e = srv_find(path); if (!e && strcmp(path, "\\")) return -ENOENT; srv_info(e, i); return 0;
}
static int s_list(void *ctx, const char *path, np_emit emit, void *arg) {
    (void)ctx; srv_lists++; if (srv_down) return -EIO;
    size_t want = strcmp(path, "\\") ? strlen(path) : 0;
    if (want && (!srv_find(path) || !srv_find(path)->dir)) return -ENOENT;
    int e = emit(arg, ".", &(struct np_info){.attributes = 16, .modified = (int64_t)srv_lists});
    for (unsigned i = 0; !e && i < SRV_ENTRIES; i++) {
        if (!srv[i].used) continue;
        size_t parent; const char *leaf = srv_leaf(srv[i].path, &parent);
        if (parent != want || strncasecmp(srv[i].path, path, want)) continue;
        struct np_info info; srv_info(&srv[i], &info); e = emit(arg, leaf, &info);
    }
    return e;
}
static int s_open(void *ctx, const char *path, unsigned flags, uint32_t *fid, struct np_info *i) {
    (void)ctx; struct srv_entry *e = srv_find(path);
    if (!e && !(flags & O_CREAT)) return -ENOENT;
    if (!e) e = srv_put(path, false);
    if (flags & O_TRUNC) e->size = 0;
    *fid = (uint32_t)(e - srv); srv_info(e, i); return 0;
}
static int s_close(void *ctx, uint32_t fid) { (void)ctx; (void)fid; return 0; }
static int s_io(void *ctx, uint32_t fid, uint64_t off, void *buf, unsigned n, bool write) {
    (void)ctx; (void)buf; struct srv_entry *e = &srv[fid];
    if (write) { if (off + n > e->size) e->size = off + n; e->modified++; }
    return (int)n;
}
static int s_flush(void *ctx, uint32_t fid) { (void)ctx; (void)fid; return 0; }
static int s_truncate(void *ctx, uint32_t fid, uint64_t n) { (void)ctx; srv[fid].size = n; return 0; }
static int s_mutate(void *ctx, unsigned op, const char *a, const char *b, const struct np_info *info) {
    (void)ctx; struct srv_entry *e = srv_find(a);
    if (op == 0) { if (e) return -EEXIST; srv_put(a, true); return 0; }
    if (!e) return -ENOENT;
    if (op == 1 || op == 2) { e->used = false; return 0; }
    if (op == 3) { snprintf(e->path, sizeof(e->path), "%s", b); return 0; }
    e->attr = (e->attr & 16) | (info->attributes & ~16u); return 0;
}
static int s_lock(void *ctx, uint32_t fid, uint64_t o, uint64_t n, bool x, bool u) { (void)ctx; (void)fid; (void)o; (void)n; (void)x; (void)u; return 0; }
static const struct np_ops srv_ops = {.name = "test-smb", .accepts = s_accepts, .connect = s_connect, .disconnect = s_disconnect,
    .stat = s_stat, .list = s_list, .open = s_open, .close = s_close, .io = s_io, .flush = s_flush, .truncate = s_truncate,
    .mutate = s_mutate, .lock = s_lock};
static uint32_t net_clock;
static void poll_all(void) { net_clock += VFS_WATCH_NET_POLL_MS + 1; while (vfs_watch_poll_network(&vfs, net_clock)) {} }
static struct vfs_watch *watch_net(const char *unc, const char *display, bool subtree, uint32_t filter, uint32_t owner, unsigned *counter) {
    struct vfs_watch *w = 0;
    OK(vfs_watch_add_network(&vfs, 1000, 7, unc, display, subtree, filter, owner, bump, counter, &w));
    vfs_watch_prime_network(&vfs, w);
    CHECK(w && w->net->baseline && !w->pending && !*counter);
    return w;
}
static void net_tests(void) {
    const uint32_t names = VFS_NOTIFY_FILE_NAME | VFS_NOTIFY_DIR_NAME;
    const struct np_identity who = {1000, 7};
    memset(srv, 0, sizeof(srv)); srv_down = false;
    OK(vfs_network_register(&vfs, &srv_ops, 0, (struct np_host){0}));
    srv_put("\\Dir", true); srv_put("\\Dir\\a.txt", false)->size = 10; srv_put("\\Dir\\Sub", true);
    srv_put("\\Dir\\Sub\\Deep", true); srv_put("\\Other", true);
    net_clock = fs_now_ms();
    unsigned flat_hits = 0, tree_hits = 0, size_hits = 0, attr_hits = 0, root_hits = 0;
    struct vfs_watch *flat = watch_net("\\\\SRV\\Share\\Dir", "\\\\srv\\share\\dir", false, names, 30, &flat_hits);
    struct vfs_watch *tree = watch_net("\\\\SRV\\Share\\Dir", "\\\\srv\\share\\Dir", true, names | VFS_NOTIFY_SIZE, 30, &tree_hits);
    struct vfs_watch *size = watch_net("\\\\SRV\\Share\\Dir", "\\\\srv\\share\\Dir", false, VFS_NOTIFY_SIZE | VFS_NOTIFY_LAST_WRITE, 31, &size_hits);
    struct vfs_watch *attr = watch_net("\\\\SRV\\Share\\Dir", "\\\\srv\\share\\Dir", false, VFS_NOTIFY_ATTRIBUTES, 31, &attr_hits);
    struct vfs_watch *root = watch_net("\\\\srv\\share", "\\\\srv\\share", false, names, 32, &root_hits);
    /* Nothing changed: polls stay quiet (the '.' entry's time is ignored). */
    poll_all(); poll_all();
    CHECK(!flat_hits && !tree_hits && !size_hits && !attr_hits && !root_hits);
    /* 1. Another machine creates a file: the next poll signals the name watches. */
    srv_put("\\Dir\\remote.txt", false);
    poll_all();
    CHECK(flat_hits == 1 && tree_hits == 1 && !root_hits);
    /* 2. Another machine rewrites a file: size/last write only. */
    vfs_watch_rearm(&vfs, flat); vfs_watch_rearm(&vfs, tree); size_hits = 0; attr_hits = 0;
    struct srv_entry *a = srv_find("\\Dir\\a.txt"); a->size = 20; a->modified++;
    poll_all();
    CHECK(size_hits == 1 && flat_hits == 1 && tree_hits == 2 && !attr_hits);
    /* 3. Attributes. */
    a->attr = 0x21; poll_all();
    CHECK(attr_hits == 1 && size_hits == 1 && flat_hits == 1);
    /* 4. Below the watched directory: only the subtree watch. */
    srv_put("\\Dir\\Sub\\Deep\\deep.txt", false); poll_all();
    CHECK(tree_hits == 3 && flat_hits == 1 && !root_hits);
    /* 5. Elsewhere on the share: neither. */
    srv_put("\\Other\\x.txt", false); poll_all();
    CHECK(tree_hits == 3 && flat_hits == 1 && !root_hits);
    /* 6. This machine's own change signals at once, without a poll (router hook). */
    OK(np_mutate(vfs.network, who, 0, "\\\\srv\\SHARE\\dir\\Made", 0, 0));
    CHECK(flat_hits == 2 && tree_hits == 4 && root_hits == 0);
    OK(np_mutate(vfs.network, who, 0, "\\\\srv\\share\\NewTop", 0, 0));
    CHECK(root_hits == 1 && flat_hits == 2);
    struct np_info info; unsigned s0 = size_hits;
    int fid = np_open(vfs.network, who, "\\\\srv\\share\\Dir\\local.bin", O_CREAT | O_RDWR, &info); CHECK(fid > 0);
    CHECK(flat_hits == 3 && size_hits == s0);
    CHECK(np_io(vfs.network, who, fid, 0, big, 100, true) == 100 && size_hits == s0 + 1);
    OK(np_close(vfs.network, who, fid)); CHECK(size_hits == s0 + 2);
    unsigned t0 = tree_hits, f0 = flat_hits;
    OK(np_mutate(vfs.network, who, 4, "\\\\srv\\share\\Dir\\Sub\\Deep\\deep.txt", 0, &(struct np_info){.attributes = 2, .set = NP_SET_ATTRIBUTES}));
    CHECK(tree_hits == t0 && flat_hits == f0);           /* attributes are outside these filters */
    OK(np_mutate(vfs.network, who, 3, "\\\\srv\\share\\Dir\\Sub\\Deep\\deep.txt", "\\\\srv\\share\\Other\\deep.txt", 0));
    CHECK(tree_hits == t0 + 1 && flat_hits == f0);       /* source below the tree, target outside */
    poll_all();                                           /* the poll may repeat a local change: spurious only */
    /* 7. Over the directory bound: every poll signals the subtree watch. */
    char path[96];
    for (unsigned i = 0; i < VFS_WATCH_NET_DIRS + 4; i++) { snprintf(path, sizeof(path), "\\Dir\\Many%02u", i); srv_put(path, true); }
    poll_all(); unsigned over = tree_hits; poll_all(); poll_all();
    CHECK(tree_hits == over + 2);
    for (unsigned i = 0; i < VFS_WATCH_NET_DIRS + 4; i++) { snprintf(path, sizeof(path), "\\Dir\\Many%02u", i); srv_find(path)->used = false; }
    poll_all(); over = tree_hits; poll_all(); CHECK(tree_hits == over);
    /* 8. The server goes away: one signal (state lost), then quiet; back unchanged: quiet. */
    f0 = flat_hits; srv_down = true; poll_all(); CHECK(flat_hits == f0 + 1); poll_all(); CHECK(flat_hits == f0 + 1);
    srv_down = false; poll_all(); CHECK(flat_hits == f0 + 1);
    srv_put("\\Dir\\after.txt", false); poll_all(); CHECK(flat_hits == f0 + 2);
    /* 9. Bounded: one listing per due watch, the subtree at most VFS_WATCH_NET_DIRS directories. */
    unsigned l0 = srv_lists; poll_all(); CHECK(srv_lists - l0 == 4 + 4);   /* flat, size, attr, root + tree (Dir, Sub, Deep, Made) */
    /* 10. Removing the watches frees their state; slots return. */
    vfs_watch_remove(&vfs, flat); vfs_watch_remove(&vfs, tree); vfs_watch_remove(&vfs, size);
    vfs_watch_remove(&vfs, attr); vfs_watch_remove(&vfs, root);
    for (unsigned i = 0; i < VFS_WATCHES; i++) CHECK(!vfs.watches[i]);
    CHECK(!vfs_watch_poll_network(&vfs, net_clock + 100000));
    groups++;
    printf("PASS network fsnotify remote create/write/attr/subtree, local router changes, over-bound, server loss, bounds\n");
}
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_fsnotify image...\n"); return 2; }
    fs_set_calendar_clock(test_clock);
    for (int i = 1; i < argc; i++) {
        struct fake f; OK(fake_open(&f, argv[i]));
        for (unsigned k = 0; k < sizeof(big); k++) big[k] = seed(k);
        notify_tests(&f);
        arm_cost_tests(&f);
        level_tests(&f);   /* fx-q3cpu2 round 2 */
        if (i == 1) {
            /* fx-gap61 w32r4: fs_ro and network providers, once (the FAT image only hosts C:). */
            struct fake cd; OK(fake_open(&cd, argv[i]));
            mounted(&f, true);
            ro_tests(&cd); net_tests();
            unmounted(); fake_close(&cd);
        }
        fake_close(&f);
    }
    printf("RESULT groups=%u checks=%u failures=0 ASan/UBSan=enabled\n", groups, checks);
    return 0;
}
