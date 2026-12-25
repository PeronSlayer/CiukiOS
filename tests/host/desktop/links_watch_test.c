/* SPDX-License-Identifier: MIT
 * fx-duke3dperf: the desktop's shortcut folder watches (apps/desktop/
 * links_watch.h, used by desktop.c links_watch_*) on the trial machine's
 * boot 93 pattern.
 *
 * Six roots, as the record `[desktop] links watch roots=6 watched=6
 * unwatched=0 wide=0 ancestors=1` shows: four trees watched as subtrees
 * (the two Programs folders of the Start menu, C:/Games, C:/Programs), two
 * flat folders, one of them missing and watched through its ancestor. During
 * Duke Nukem 3D the ancestor signalled five times (s2 lines 1247-1328 and
 * 3492-3578: workers 115-119); every signal rebuilt the six watches, and
 * every rebuild that armed C:/Games again came with an audio error-halt and
 * a 39-40 ms desktop stretch. Arming cost is counted in directory entries the
 * kernel's subtree walk reads (vfs_watch_add_locked; C:/Games modelled as in
 * tests/host/fs/test_fsnotify.c: 49 directories, 1556 entries). */
#include "links_watch.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* A directory tree: the existing directories, each with the entries a
 * subtree walk below it reads. */
struct dir { const char *path; unsigned walk; int exists; };
static struct dir tree[] = {
    {"/", 40, 1}, {"/CiukiOSsers", 4, 1}, {"/CiukiOSsers/Owner", 12, 1},
    {"/CiukiOSsers/Owner/Start Menu", 3, 1}, {"/CiukiOSsers/Owner/Start Menu/Programs", 64, 1},
    {"/Windows", 30, 1}, {"/Windows/Start Menu", 3, 1}, {"/Windows/Start Menu/Programs", 180, 1},
    {"/Windows/Desktop", 6, 0},                 /* the missing root (ancestors=1) */
    {"/Windows/System", 400, 1}, {"/Windows/System/Shortcuts", 10, 1},
    {"/Games", 1556, 1}, {"/Programs", 900, 1},
};
#define DIRS (sizeof(tree) / sizeof(*tree))
static struct dir *find(const char *path)
{
    for (unsigned i = 0; i < DIRS; i++) if (!strcmp(tree[i].path, path)) return &tree[i];
    return NULL;
}
struct fake_io {
    int next_fd, live[64];
    unsigned opens, closes, arms, walk_entries, walk_max;
    /* fx-q3cpu2 round 2: the kernel's answer for a subtree it cannot
     * follow (wide_levels: at this many levels or as a whole subtree, 0:
     * never), the arms by filter and the levels asked for /Games. */
    int wide_levels, games_levels;
    unsigned names_arms, write_arms, wide_write_live;
};
static int fake_open(void *ctx, const char *path)
{
    struct fake_io *f = ctx; struct dir *d = find(path);
    f->opens++;
    if (!d || !d->exists) return -ENOENT;
    int fd = f->next_fd++;
    CHECK(fd < 64); f->live[fd] = 1;
    return fd;
}
static const char *fd_dir[64];
static int fake_arm(void *ctx, int fd, int ancestor, int subtree, int *wide)
{
    struct fake_io *f = ctx;
    CHECK(fd >= 0 && fd < 64 && f->live[fd]);
    *wide = 0;
    f->arms++;
    if (ancestor) f->names_arms++; else f->write_arms++;
    if (fd_dir[fd] && !strcmp(fd_dir[fd], "/Games")) {
        f->games_levels = subtree;
        /* (1: the whole subtree; n > 1: n levels) */
        if (f->wide_levels && (subtree == 1 || subtree >= f->wide_levels)) {
            *wide = 1;
            if (!ancestor) f->wide_write_live++;
        }
    }
    if (subtree) {
        const struct dir *d = find(fd_dir[fd] ? fd_dir[fd] : "");
        CHECK(d);
        f->walk_entries += d->walk;
        if (d->walk > f->walk_max) f->walk_max = d->walk;
    }
    return 0;
}
static void fake_close(void *ctx, int fd)
{
    struct fake_io *f = ctx;
    CHECK(fd >= 0 && fd < 64 && f->live[fd]);
    f->live[fd] = 0; f->closes++;
    if (fd_dir[fd] && !strcmp(fd_dir[fd], "/Games") && f->wide_write_live) f->wide_write_live--;
}
static unsigned live_fds(const struct fake_io *f)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 64; i++) n += (unsigned)f->live[i];
    return n;
}
/* fake_open does not know which path an fd is: wrap it to remember. */
static int fake_open_named(void *ctx, const char *path)
{
    int fd = fake_open(ctx, path);
    if (fd >= 0) fd_dir[fd] = find(path)->path;
    return fd;
}

enum { R_USER, R_COMMON, R_DESKTOP, R_GAMES, R_PROGRAMS, R_BUILTIN, ROOTS };
static char roots[LINKS_WATCH_MAX][LINKS_WATCH_PATH];
static unsigned char subtree[LINKS_WATCH_MAX];
static void roots_init(void)
{
    static const char *const path[ROOTS] = {"/CiukiOSsers/Owner/Start Menu/Programs", "/Windows/Start Menu/Programs",
        "/Windows/Desktop", "/Games", "/Programs", "/Windows/System/Shortcuts"};
    static const unsigned char tree_root[ROOTS] = {1, 1, 0, 1, 1, 0};
    for (unsigned r = 0; r < ROOTS; r++) { snprintf(roots[r], LINKS_WATCH_PATH, "%s", path[r]); subtree[r] = tree_root[r]; }
}
static struct fake_io io_state;
static const struct links_watch_io io = {fake_open_named, fake_arm, fake_close, &io_state};
static struct links_watch_set set, fresh;
static unsigned slot_of(unsigned root)
{
    for (unsigned k = 0; k < set.count; k++) if (set.serves[k] & (1u << root)) return k;
    CHECK(0); return 0;
}
/* desktop.c links_watch_result for one signalled watch, then the job if
 * one is due (links_watch_turn). Returns whether a scan was paced. */
static int signal_watch(unsigned k, short revents, int rearm_error, unsigned *scan_forced)
{
    unsigned probe = 0, ended = 0;
    int scan = links_watch_event(&set, k, revents, rearm_error, &probe, &ended);
    *scan_forced = 0;
    if (probe || ended) {
        links_watch_build(&io, roots, subtree, ROOTS, &set, probe, ended, 0, &fresh);
        set = fresh;
        *scan_forced = set.armed != 0;
    }
    return scan;
}
/* The rule before fx-duke3dperf: any ancestor signal or ended watch rebuilt
 * the whole set; the entries its arming walks read. */
static unsigned old_rule_walk(void)
{
    unsigned entries = 0;
    for (unsigned r = 0; r < ROOTS; r++) {
        const struct dir *d = find(roots[r]);
        if (subtree[r] && d && d->exists) entries += d->walk;
    }
    return entries;
}

int main(void)
{
    roots_init();
    io_state.next_fd = 3;
    /* 1. Session start: the whole set, as boot 93's first record. */
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    CHECK(set.roots == 6 && set.count == 6 && set.unwatched == 0 && set.wide == 0 && set.ancestors == 1);
    CHECK(set.armed == 6 && set.kept == 0 && set.why == LINKS_WATCH_WHY_FULL);
    unsigned first_walk = io_state.walk_entries;
    CHECK(first_walk == old_rule_walk());
    unsigned anc = slot_of(R_DESKTOP);
    CHECK(set.ancestor[anc] && !strcmp(set.dir[anc], "/Windows"));

    /* 2. Boot 93 during the game: five signals of the ancestor while the
     * root stays missing (workers 115-119). */
    unsigned walk_before = io_state.walk_entries, arms_before = io_state.arms, closes_before = io_state.closes;
    int fds[LINKS_WATCH_MAX]; memcpy(fds, set.fd, sizeof(fds));
    unsigned old_walk = 0;
    for (unsigned i = 0; i < 5; i++) {
        unsigned forced;
        int scan = signal_watch(slot_of(R_DESKTOP), POLLIN, 0, &forced);
        CHECK(!scan && !forced);                    /* nothing that holds shortcuts changed */
        CHECK(set.why == LINKS_WATCH_WHY_PROBE && set.probed == 1 && set.armed == 0 && set.closed == 0 && set.kept == 6);
        CHECK(set.count == 6 && set.ancestors == 1 && set.unwatched == 0);
        CHECK(!memcmp(fds, set.fd, sizeof(fds)));   /* every watch kept, still armed */
        old_walk += old_rule_walk();
    }
    unsigned new_walk = io_state.walk_entries - walk_before;
    printf("fx-duke3dperf boot93 replay: 5 ancestor signals: old rule rebuilds=5 arms=%u subtree_entries=%u; "
           "new rule arms=%u closes=%u subtree_entries=%u probes=5\n",
           5 * 6, old_walk, io_state.arms - arms_before, io_state.closes - closes_before, new_walk);
    CHECK(new_walk == 0 && io_state.arms == arms_before && io_state.closes == closes_before);
    CHECK(old_walk >= 5 * 1556);

    /* 3. The missing root appears: only it is armed (flat, no walk), the
     * ancestor watch it no longer needs closes, the others stay, one scan. */
    find("/Windows/Desktop")->exists = 1;
    walk_before = io_state.walk_entries;
    unsigned forced;
    int scan = signal_watch(slot_of(R_DESKTOP), POLLIN, 0, &forced);
    CHECK(!scan && forced);
    CHECK(set.armed == 1 && set.closed == 1 && set.kept == 5 && set.ancestors == 0 && set.count == 6 && set.unwatched == 0);
    CHECK(!strcmp(set.dir[slot_of(R_DESKTOP)], "/Windows/Desktop") && !set.ancestor[slot_of(R_DESKTOP)]);
    CHECK(io_state.walk_entries == walk_before);

    /* 4. A root's own watch signals: re-armed by the caller, a paced scan,
     * no job. */
    unsigned arms = io_state.arms;
    scan = signal_watch(slot_of(R_GAMES), POLLIN, 0, &forced);
    CHECK(scan && !forced && io_state.arms == arms);

    /* 5. One watch ends (POLLHUP: its volume went away): only its root is
     * armed again; C:/Games' walk only once. */
    walk_before = io_state.walk_entries;
    scan = signal_watch(slot_of(R_GAMES), POLLHUP, 0, &forced);
    CHECK(!scan && forced && set.why == LINKS_WATCH_WHY_ENDED);
    CHECK(set.armed == 1 && set.closed == 1 && set.kept == 5 && set.count == 6);
    CHECK(io_state.walk_entries - walk_before == 1556);

    /* 6. A failed re-arm of a root's watch: that root again, and its scan. */
    scan = signal_watch(slot_of(R_USER), POLLIN, -1, &forced);
    CHECK(scan && forced && set.armed == 1 && set.closed == 1 && set.kept == 5);

    /* 7. Two missing roots behind one ancestor: one appears, the ancestor
     * watch stays for the other. */
    find("/Windows/Desktop")->exists = 0;
    find("/Windows/System/Shortcuts")->exists = 0;
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    CHECK(set.ancestors == 2 && set.count == 6);     /* /Windows (Desktop) and /Windows/System (Shortcuts) */
    /* Same ancestor for two roots: /Windows/Desktop and a sibling missing root. */
    snprintf(roots[R_BUILTIN], LINKS_WATCH_PATH, "%s", "/Windows/Shortcuts");
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    unsigned shared = slot_of(R_DESKTOP);
    CHECK(set.ancestor[shared] && (set.serves[shared] & (1u << R_BUILTIN)) && set.count == 5);
    find("/Windows/Desktop")->exists = 1;
    scan = signal_watch(shared, POLLIN, 0, &forced);
    CHECK(forced && set.probed == 2 && set.armed == 1 && set.closed == 0 && set.count == 6 && set.ancestors == 1);
    CHECK(set.serves[slot_of(R_BUILTIN)] == 1u << R_BUILTIN && set.ancestor[slot_of(R_BUILTIN)]);

    /* 8. A root that could not be opened at all (its drive is absent) is
     * tried again by the next build, whatever started it. */
    snprintf(roots[R_BUILTIN], LINKS_WATCH_PATH, "%s", "Q:/Shortcuts");   /* no "/" ancestor: unwatched */
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    CHECK(set.unwatched == 1);
    unsigned opens = io_state.opens;
    scan = signal_watch(slot_of(R_GAMES), POLLHUP, 0, &forced);
    CHECK(set.unwatched == 1 && io_state.opens > opens + 1);   /* /Games and the absent root again */

    /* 10. fx-q3cpu2 round 2 (trial machine, boot 128: `links watch ...
     * wide=1`). The roots are asked for the levels the scan walks
     * (desktop.c links_watch_roots: 3), which the kernel follows exactly
     * where it could not follow the whole of C:/Games. */
    snprintf(roots[R_BUILTIN], LINKS_WATCH_PATH, "%s", "/Windows/System/Shortcuts");
    subtree[R_USER] = subtree[R_COMMON] = subtree[R_GAMES] = subtree[R_PROGRAMS] = 3;
    io_state.wide_levels = 4;    /* this kernel cannot follow four levels of /Games, nor all of it */
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    CHECK(io_state.games_levels == 3 && set.wide == 0 && !set.names_only && set.unwatched == 0 && links_watch_complete(&set));
    /* The rule before: the whole subtree, wide, with the write classes: the
     * state in which every write on the volume signalled the watch. */
    subtree[R_GAMES] = 1;
    unsigned names_before = io_state.names_arms;
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    /* A root that is wide all the same (more directories in its levels than
     * the kernel follows): armed again for names only on a new description,
     * no wide watch with the write classes left, the root counted as not
     * completely watched so that the periodic rescan stays. */
    CHECK(io_state.games_levels == 1 && set.wide == 1 && set.names_only == 1 && io_state.names_arms == names_before + 2);
    CHECK(io_state.wide_write_live == 0 && set.unwatched == 0 && !links_watch_complete(&set));
    CHECK(!set.ancestor[slot_of(R_GAMES)] && set.wide_at[slot_of(R_GAMES)] && live_fds(&io_state) == set.count);
    /* Its signal still paces a scan (a shortcut created, renamed, removed);
     * an ancestor's signal keeps it as it is. */
    scan = signal_watch(slot_of(R_GAMES), POLLIN, 0, &forced);
    CHECK(scan && !forced);
    unsigned arms10 = io_state.arms;
    scan = signal_watch(slot_of(R_BUILTIN), POLLHUP, 0, &forced);
    CHECK(set.wide == 1 && io_state.arms == arms10 + 1 && !links_watch_complete(&set));
    subtree[R_GAMES] = 3; io_state.wide_levels = 0;
    links_watch_build(&io, roots, subtree, ROOTS, &set, 0, 0, 1, &fresh);
    set = fresh;
    CHECK(set.wide == 0 && links_watch_complete(&set) && live_fds(&io_state) == set.count);
    puts("fx-q3cpu2 links watch: three levels asked and exact; a root still wide is watched for names only and keeps the rescan");

    /* 9. The end of the session: every descriptor closed exactly once. */
    for (unsigned k = 0; k < set.count; k++) fake_close(&io_state, set.fd[k]);
    CHECK(live_fds(&io_state) == 0);
    printf("PASS fx-duke3dperf links watch: an ancestor signal probes, never rebuilds (checks=%u)\n", checks);
    return 0;
}
