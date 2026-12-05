/* SPDX-License-Identifier: MIT
 * fx-q3cpu2: which of the desktop's state watches its loop polls while an
 * application holds the screen under an exclusive full-screen lease
 * (desktop.c: v3_lease_state == 1 and nothing composed).
 *
 * Trial machine, boot 128 (package upd13h), Quake III at 800x600x32: in the
 * 273 s of the lease the desktop's loop was woken 2369 times by neither
 * input, a client nor a timer: 1064 times by a shortcut-folder watch (3.9 a
 * second: one of the watched subtrees is wider than the kernel's directory
 * list, so every file the system writes on the volume signals it), 805 by
 * the mixer watch, 478 by a worker's completion. A turn costs about 3.7 ms
 * of the one CPU (`[desktop] lease ... turns=20 busy_us=75000` per 2 s):
 * about 35 ms of every second of play, to update a Start menu, a tray
 * volume and a notification that are not on the screen.
 *
 * Windows 98's shell draws nothing and handles no shell change while a
 * full-screen exclusive application has the display, and loses none:
 * - a change notification handle stays signalled until the next
 *   FindNextChangeNotification, and "If a change occurs after a call to
 *   FindFirstChangeNotification but before a call to
 *   FindNextChangeNotification, the operating system records the change.
 *   When FindNextChangeNotification is executed, the recorded change
 *   immediately satisfies a wait"
 *   (https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findnextchangenotification);
 *   the shell merges bursts ("multiple notifications can be combined into a
 *   single notification", SHChangeNotifyRegister, links_pace.h);
 * - MM_MIXM_CONTROL_CHANGE "is sent by a mixer device to notify an
 *   application that the state of a control ... has changed. The
 *   application should refresh its display and cached values"
 *   (https://learn.microsoft.com/en-us/windows/win32/multimedia/mm-mixm-control-change):
 *   a display refresh, owed when there is a display.
 * The same here: the kernel's directory watch and the mixer description
 * stay readable until the desktop re-arms or reads them (desktop.c
 * links_watch_result, watch_result), so leaving their descriptors out of
 * the poll set defers the work to the first turn after the lease, where one
 * read serves every change in between. Nothing is dropped and nothing is
 * polled faster afterwards.
 *
 * Kept under the lease, because the application or the user can depend on
 * them while it runs: input, clients, completions (they carry the results
 * of work the lease's own turns start), media (a disc or a drive the game
 * asks for), the Win32 console and listen descriptors, the spooler, the
 * SerialKeys port, session and network state.
 * Pure function: tests/host/desktop/lease_watch_test.c. */
#ifndef DESK_LEASE_WATCH_H
#define DESK_LEASE_WATCH_H
enum desk_watch_kind {
    DESK_WATCH_MIXER, DESK_WATCH_MEDIA, DESK_WATCH_CONSOLE, DESK_WATCH_LISTEN, DESK_WATCH_SPOOL,
    DESK_WATCH_SERIALKEYS, DESK_WATCH_SESSION, DESK_WATCH_NET, DESK_WATCH_LINKS, DESK_WATCH_KINDS
};
/* 1: the watch's descriptors go into this turn's poll set. */
static inline int desk_lease_watch_polled(int lease_exclusive, enum desk_watch_kind kind)
{
    if (!lease_exclusive) return 1;
    return kind != DESK_WATCH_MIXER && kind != DESK_WATCH_LINKS;
}
#endif
