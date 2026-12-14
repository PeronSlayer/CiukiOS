/* SPDX-License-Identifier: MIT
 * fx-duke3dperf: the shortcut folders' watch set (desktop.c links_watch_*,
 * fx-idlework2): which watches a change keeps, which it probes and which it
 * arms again.
 *
 * Trial machine, boot 93 (update upd12x), Duke Nukem 3D in full screen: the
 * watch of a missing shortcut root sits on its nearest existing ancestor
 * (`links watch ... ancestors=1`), and every signal of that ancestor rebuilt
 * the whole set: six directories closed, opened and armed again, among them
 * C:/Games and the Programs trees as subtrees, whose arming reads every entry
 * of up to 64 directories in one system call. Each rebuild came with
 * `[audio] transport error-halt ... task=desktop stretch_ms=39-40`: 6 of the
 * boot's 6 halts, 5 of them during the game (three rebuilds within 2.5 s),
 * with a 37-50 ms IRQ latency and a 41 ms scheduler wait of the full-screen
 * VM. The kernel side bounds the arming walk (vfs.c VFS_WATCH_SCAN_SERVICE);
 * this side stops the useless walks.
 *
 * Windows 98's shell keeps one change notification per folder and handles a
 * signal of one folder by re-arming that handle (FindNextChangeNotification)
 * and refreshing what it shows; the other folders' handles stay as they are
 * (Platform SDK, January 1999: FindFirstChangeNotification,
 * FindNextChangeNotification, FindCloseChangeNotification; a handle is closed
 * only when its folder is no longer watched). The same rules here:
 * - a signal of a root's own watch re-arms that watch and paces a scan
 *   (links_pace.h); no other watch is touched;
 * - a signal of an ancestor watch (a root that does not exist yet) probes the
 *   missing roots it serves: a root that exists now gets its own watch, the
 *   others keep the ancestor watch, already re-armed. Nothing the ancestor
 *   watches holds shortcuts, so it never starts a scan by itself; a newly
 *   armed root is scanned once (a change before its arming is not lost);
 * - an ended watch (POLLERR/POLLHUP/POLLNVAL, a failed re-arm) is closed and
 *   its roots armed again; every other watch stays;
 * - a root with no watch at all (not even an ancestor's) is tried again by
 *   every build;
 * - the whole set is built only at the start of a session and when the
 *   profile's Programs folder changes.
 * Pure functions on caller-owned state, I/O through links_watch_io:
 * tests/host/desktop/links_watch_test.c. */
#ifndef DESK_LINKS_WATCH_H
#define DESK_LINKS_WATCH_H
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#ifndef LINKS_WATCH_MAX
#define LINKS_WATCH_MAX 8u          /* shortcut roots with a directory watch */
#endif
#define LINKS_WATCH_PATH 260u
/* Why a build ran (the record's reason). */
#define LINKS_WATCH_WHY_FULL 1u
#define LINKS_WATCH_WHY_PROBE 2u
#define LINKS_WATCH_WHY_ENDED 4u
struct links_watch_set {
    int fd[LINKS_WATCH_MAX];
    unsigned char ancestor[LINKS_WATCH_MAX], wide_at[LINKS_WATCH_MAX];
    unsigned serves[LINKS_WATCH_MAX];               /* bit r: root r of the root list */
    char dir[LINKS_WATCH_MAX][LINKS_WATCH_PATH];    /* the directory each watch is armed on */
    unsigned count, roots, unwatched, wide, ancestors;
    /* What the build that made this set did. */
    unsigned kept, probed, armed, closed, why;
    unsigned names_only;   /* fx-q3cpu2 round 2: wide roots armed for names only by this build */
};
/* fx-q3cpu2 round 2: every root has a watch that reports each change of its
 * shortcuts: none unwatched and none wide (a wide root is watched for names
 * only; the periodic rescan covers its rewritten files). */
static inline int links_watch_complete(const struct links_watch_set *s)
{ return s->count && !s->unwatched && !s->wide; }
/* The job's I/O: open a directory (descriptor, or -errno), arm a watch on
 * it (0, or -errno; *wide when the kernel watches more than asked), close. */
struct links_watch_io {
    int (*open_dir)(void *ctx, const char *path);
    int (*arm)(void *ctx, int fd, int ancestor, int subtree, int *wide);
    void (*close_fd)(void *ctx, int fd);
    void *ctx;
};
static inline unsigned links_watch_all(unsigned roots)
{ return roots >= 32 ? ~0u : (1u << roots) - 1u; }
/* The root, or its nearest existing ancestor (*ancestor = 1). */
static inline int links_watch_open(const struct links_watch_io *io, const char *root, char at[LINKS_WATCH_PATH], int *ancestor)
{
    snprintf(at, LINKS_WATCH_PATH, "%s", root);
    *ancestor = 0;
    int fd = io->open_dir(io->ctx, at);
    while (fd == -ENOENT && strcmp(at, "/")) {
        char *slash = strrchr(at, '/');
        if (!slash) break;
        if (slash == at) slash[1] = 0; else *slash = 0;
        *ancestor = 1; fd = io->open_dir(io->ctx, at);
    }
    return fd;
}
static inline void links_watch_keep(struct links_watch_set *to, const struct links_watch_set *from, unsigned k, unsigned serves)
{
    unsigned n = to->count++;
    to->fd[n] = from->fd[k]; to->ancestor[n] = from->ancestor[k]; to->wide_at[n] = from->wide_at[k];
    to->serves[n] = serves; memcpy(to->dir[n], from->dir[k], LINKS_WATCH_PATH);
    to->kept++;
}
/* Root r gets a watch: its own directory, or the ancestor; one watch per
 * directory and kind serves every root that reaches it. */
static inline void links_watch_add(const struct links_watch_io *io, struct links_watch_set *set, unsigned r,
                                   const char *root, int subtree)
{
    char at[LINKS_WATCH_PATH]; int ancestor;
    int fd = links_watch_open(io, root, at, &ancestor);
    if (fd < 0) return;   /* unwatched: counted by links_watch_build */
    for (unsigned k = 0; k < set->count; k++)
        if (set->ancestor[k] == ancestor && !strcmp(set->dir[k], at)) {
            set->serves[k] |= 1u << r; io->close_fd(io->ctx, fd); return;
        }
    int wide = 0;
    if (set->count >= LINKS_WATCH_MAX || io->arm(io->ctx, fd, ancestor, ancestor ? 0 : subtree, &wide)) {
        io->close_fd(io->ctx, fd); return;
    }
    /* fx-q3cpu2 round 2: a root's own watch the kernel could not follow
     * exactly signals every change of its volume (CIUKI_DIR_WATCH_WIDE).
     * With the write classes in its filter that is every write of every
     * file: the system's log alone woke the desktop about four times a
     * second and started a scan of the shortcut folders a second (trial
     * machine, boot 128). Such a root is watched for names only (creations,
     * removals and renames on the volume are rare) and counts as not
     * completely watched (links_watch_complete), so the periodic rescan
     * that serves an unwatched root finds a shortcut rewritten in place.
     * The filter is fixed at a description's first arming: a new one. */
    if (wide && !ancestor) {
        io->close_fd(io->ctx, fd);
        fd = io->open_dir(io->ctx, at);
        if (fd < 0) return;
        int still = 0;
        if (io->arm(io->ctx, fd, 1, subtree, &still)) { io->close_fd(io->ctx, fd); return; }
        set->names_only++;
    }
    unsigned n = set->count++;
    set->fd[n] = fd; set->ancestor[n] = (unsigned char)ancestor; set->wide_at[n] = (unsigned char)!!wide;
    set->serves[n] = 1u << r; memcpy(set->dir[n], at, LINKS_WATCH_PATH);
    set->armed++;
}
/* The arming job: from `old` (every descriptor moves to `fresh` or is
 * closed) and the roots of the profile, `fresh`. full: the whole set again;
 * otherwise `ended` roots are armed again and `probe` roots (served by an
 * ancestor watch that signalled) are looked for; every other watch is kept
 * as it is, still armed. */
static inline void links_watch_build(const struct links_watch_io *io, char roots[][LINKS_WATCH_PATH],
                                     const unsigned char *subtree, unsigned n, struct links_watch_set *old,
                                     unsigned probe, unsigned ended, int full, struct links_watch_set *fresh)
{
    memset(fresh, 0, sizeof(*fresh));
    fresh->roots = n;
    fresh->why = full ? LINKS_WATCH_WHY_FULL : (probe ? LINKS_WATCH_WHY_PROBE : 0) | (ended ? LINKS_WATCH_WHY_ENDED : 0);
    unsigned all = links_watch_all(n), pending = full ? all : 0, before = 0;
    for (unsigned k = 0; k < old->count; k++) before |= old->serves[k];
    /* A root no watch served (not even through an ancestor) is tried again
     * by every build, as every rebuild did before. */
    if (!full) pending |= all & ~before;
    for (unsigned k = 0; k < old->count; k++) {
        unsigned serves = old->serves[k] & all;
        if (!full && serves && !(serves & ended)) {
            if (!(serves & probe) || !old->ancestor[k]) { links_watch_keep(fresh, old, k, serves); continue; }
            /* A missing root may exist now: one open each, no arming. */
            unsigned appeared = 0;
            for (unsigned r = 0; r < n; r++) if (serves & probe & (1u << r)) {
                fresh->probed++;
                int fd = io->open_dir(io->ctx, roots[r]);
                if (fd >= 0) { io->close_fd(io->ctx, fd); appeared |= 1u << r; }
            }
            pending |= appeared;
            if (serves & ~appeared) { links_watch_keep(fresh, old, k, serves & ~appeared); continue; }
        } else if (!full) pending |= serves;
        io->close_fd(io->ctx, old->fd[k]); fresh->closed++;
    }
    old->count = 0;
    for (unsigned r = 0; r < n; r++) if (pending & (1u << r)) links_watch_add(io, fresh, r, roots[r], subtree[r]);
    unsigned served = 0;
    for (unsigned k = 0; k < fresh->count; k++) {
        served |= fresh->serves[k]; fresh->wide += fresh->wide_at[k]; fresh->ancestors += fresh->ancestor[k];
    }
    for (unsigned r = 0; r < n; r++) if (!(served & (1u << r))) fresh->unwatched++;
}
/* Watch k of the polled set returned `revents`; rearm_error: the result of
 * its FindNextChangeNotification (made for POLLIN before this call). Adds
 * the roots to probe or to arm again; returns 1 when the shortcuts of a
 * watched root may have changed (a scan to pace). */
static inline int links_watch_event(const struct links_watch_set *s, unsigned k, short revents, int rearm_error,
                                    unsigned *probe, unsigned *ended)
{
    if (k >= s->count) return 0;
    if (revents & (POLLNVAL | POLLERR | POLLHUP)) { *ended |= s->serves[k]; return 0; }
    if (!(revents & POLLIN)) return 0;
    if (rearm_error) { *ended |= s->serves[k]; return !s->ancestor[k]; }
    if (s->ancestor[k]) { *probe |= s->serves[k]; return 0; }
    return 1;
}
static inline const char *links_watch_why(unsigned why)
{
    if (why & LINKS_WATCH_WHY_FULL) return "full";
    if ((why & LINKS_WATCH_WHY_PROBE) && (why & LINKS_WATCH_WHY_ENDED)) return "probe+ended";
    if (why & LINKS_WATCH_WHY_PROBE) return "probe";
    if (why & LINKS_WATCH_WHY_ENDED) return "ended";
    return "none";
}
#endif
