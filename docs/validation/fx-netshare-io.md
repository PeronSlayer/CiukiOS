# fx-netshare-io: disk writes by idle services

Lead directive of 2026-11-09 13:45. Worktree `wt/fx-netshare-io`, based on
`wt/beta-img34`.

## Evidence

In the fxota-e2e QEMU run (15 minutes of an idle desktop with user
networking), the serial capture has 3317 `[storage] barrier task=netshare#53`
records. They come in groups about every 2 s for the whole session, with
nobody using the network. In the acc-t23 run `ab283c0d`, 252 such records
appear in 3 minutes.

The kernel logs at most 8 barriers per device in each 2 s window
(`src/kernel/fs/cache.c`, `cache_barrier_record`). So 8 records per group is
the logging cap, not the real count, and the other tasks are under-counted.

## Root cause

`apps/netshare/daemon.c`, function `cache()`, writes the whole
`struct ns_browser` (12,304 bytes) on every call. It writes a `.tmp`
sibling, fsyncs it, and renames it over the published browse cache:

- `<USERPROFILE>/Settings/browse.cache`, because the daemon is a desktop
  session child;
- or `/system/settings/browse.cache` when there is no profile.

The event loop called it unconditionally in these places:

1. **Every 2 s refresh**, after `ns_browser_expire`. This is the churn.
2. Every own announcement (every 60 s).
3. Every received host announcement.
4. Every completed backup-list sync.
5. Every configuration or address change.

None of these calls checked whether the list had changed. Even when the list
did change, a host re-announcing itself only moves its `expires` time. So
every refresh of a live entry was also a full rewrite.

The host regression measures the old daemon at 465 fsynced rewrites in 900
simulated idle seconds. That is one about every 1.9 s, matching the serial
capture.

## Windows 98 model (sources)

- **Microsoft Windows 98 Resource Kit, chapter 18, "Browsing"**
  (`build/rskt/wrkc18_3.htm`, from the owner's media in
  `third_party/mswin98rskt/`):
  - A starting computer announces itself to the master browse server, which
    adds it to the list.
  - Backup browse servers request changes when they are notified.
  - A computer that is turned off without a proper shutdown stays listed
    "until the name entry times out".
  - So the list is runtime state, changed by announcements and time-outs.
    Nothing in the browse service is configuration that is saved.
- **[MS-BRWS] Common Internet File System (CIFS) Browser Protocol**,
  https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/
  - The browser server's server and domain lists are abstract in-memory
    state.
  - They are filled by HostAnnouncement and DomainAnnouncement frames and
    aged out after missed announcement periods. `ns_announcement` uses three
    periods.
  - Clients obtain the list through NetServerEnum2. The daemon already
    serves it from memory (`ns_dispatch`).
- **Windows 98 VFAT and VCACHE lazy write** (Resource Kit, the file system
  chapters, as used by fx-w32write):
  - Only data that changed is written back, on a timer.
  - A process that rewrites unchanged data still pays for the I/O.

## Decision

- **The browse list stays in the daemon's memory.** The cache file is only a
  published view for the Sharing window (`ui.c` reads it). The SMB RAP path
  keeps reading the in-memory list.
- **The view replaces each entry's expiry with `NS_HELD` (`UINT64_MAX`).** The
  daemon owns expiry, and it republishes when `ns_browser_expire` actually
  removes an entry, so a re-announcement changes nothing on disk.
  `ns_browser_expire` now returns how many entries it removed.
  - The reader's own `ns_browser_expire` keeps held entries, so `ui.c` is
    unchanged.
- **Every former `cache()` call site only marks the view**
  (`ns_publish_mark`).
  - One write happens when the coalesced view differs from the last view
    written (`ns_publish_due` compares with `memcmp`). Changes within
    `NS_PUBLISH_DELAY_MS` (2000 ms) share that write.
  - 2000 ms is one refresh period, so removals found by two consecutive
    refreshes also share one write.
- **The view is written with no fsync.** It is runtime state: after a crash
  the next start rebuilds it from announcements, and readers reject a file
  of the wrong size or with invalid names. The atomic sibling-and-rename
  replacement stays, so a reader never sees a partial list.
- **A failed write is retried after `NS_PUBLISH_RETRY_MS` (30 s)**, never in
  a loop.
- **At start, the view already on disk is the baseline.** An unchanged list
  is not rewritten on every start.
- **At exit, the daemon publishes the empty list once.** No service holds the
  entries any more, and they no longer expire on their own. A crash leaves
  the last view until the next start.

## Same defect class elsewhere (audit)

The search covered `fsync`, `rename` after write, periodic `save` and
`commit` paths, and timers in `apps/` and the kernel services.

### Fixed

| Offender | Old behaviour | Fix | Regression |
| --- | --- | --- | --- |
| `apps/libprint/print.c` `cp_recover_queue`, called by printspool (`apps/printers/spool.c:54`) every `CP_IDLE_RESCAN_MS` (60 s) | It took and dropped the machine `config.lock` to reap a dead writer's lease: `mkdir`, owner record written and fsynced, `unlink`, `rmdir`. This happened at every idle rescan, although `print.h` documents the rescan as one folder read. | The lock is taken only when a lease exists (`stat`). | `tests/host/print_spool_wait_test.c`: an idle window makes 0 fsyncs. The old code makes 2 fsyncs in 2.5 s at the scaled 1 s rescan. |
| `apps/libprint/print.c` `cp_service_next`, offline port | The job record (`jNNN/job`: write, fsync, two renames) was rewritten at every `CP_RETRY_MS` (15 s) retry. This happened both where the printer is deferred as offline and where a delivery step fails without delivering anything. | The record is saved only when a field changed: the state was not already `CP_OFFLINE`, or the step moved the offset or completed count. | `print_spool_wait_test.c`: 1000 ms of retries make 0 fsyncs. The old code makes 3 at the scaled 300 ms retry. |
| `apps/w32srv/registry.c` `wr_put` | An identical `RegSetValueEx` (same type and data) marked the hive dirty, so a commit with syncs followed 2 s later. | Same type and data returns success with no change. There are no change notifications to preserve. | `tests/host/win32/registry_test.c` lifecycle: the same value leaves the hive clean, and the commit sequence does not move. |
| `apps/w32srv/directory.c` `W32R_WINDOW_SET` | An identical window record and title armed the 2 s directory checkpoint (`SERVICE.CRS.N`, write and two syncs). The user32 client already skips unchanged titles (`fx-claude-w32ui`). This is the server-side guard. | An identical record returns 0 without `touch`. | `registry_test.c` lazy-directory: an identical set arms no deadline. |

### Checked and not periodic, or already change-guarded

- **Desktop:**
  - The links refresh (2 s) compares with `memcmp` (`apps/desktop/desktop.c`
    `links_snapshot`).
  - Settings are saved only on `want_save`.
  - The master volume has a guard and a 3 s quiet period.
  - The input settings use `memcmp`.
  - The wallpaper worker never writes.
- **Desktop customize worker (`desktop#45` in the log):** a one-time
  first-boot seed of about 40 Start menu shortcuts. It is guarded by marker
  files. The log shows 2 s groups only because of the barrier logging cap.
- **Scheduler service (30 s poll):** compares the serialized text before it
  saves (`apps/systools/service.c`).
- **Accounts, registry checker, startup-log and the kernel's bootlog,
  blackbox, bootstat and joystick settings:** event-driven, or guarded by
  dirty, pending or revision state.
  - The registry checker's backup is daily.
  - startup-log writes only when program starts are queued. In this log
    those come from PID 1 respawning `sshd` every ~10 s (`Early exit: signal()
    error`), which is a separate defect.

### Reported, not changed

- **The netshare daemon reloads `sharing.cfg` every 2 s** (`ns_load`). These
  are reads only.
  - A pre-integration v1 file triggers a migration save (`config.c`
    `ns_load`). If that save fails after taking its lock, the attempt repeats
    at every refresh (lock directory, owner file, unlink).
  - A standard user cannot create the lock, so in that case nothing is
    written.
  - This only concerns a legacy v1 file whose administrator migration fails.
    It is left to a configuration-reload directive (a change check by
    stat identity instead of a 2 s poll).
- **Files' Network objects reader does not match the daemon's file**
  (`apps/files/network_objects.inc`, `fn_cache`). It reads
  `/system/settings/browse.cache` as 64 records of 80 bytes. The daemon
  writes the profile's `Settings/browse.cache` as 128 records of 96 bytes
  plus 16 bytes. So the size check always rejects the file.
  - This is a separate defect, and it predates this change.
  - A fix must also accept `NS_HELD`: today the reader rejects an expiry
    more than one hour ahead.

## Tests

The regression for the reported defect is `tests/host/net/netshare_idle_test.c`,
registered as `test_idle_writes` in `tests/host/net/test_netshare.py`.

- **What it runs:** the real `ns_daemon` loop on a simulated clock, with
  sockets, clock and configuration substituted. Registration, election and
  announcements all run.
- **Idle, 60–960 s:**
  - New code: 0 opens, renames or fsyncs of the cache.
  - Old code: 1395 opens, renames and fsyncs (465 rewrites).
- **Three hosts announce within 0.6 s:** exactly one write, with no fsync.
- **Own re-announcements for the next 180 s:** 0 writes.
- **The three hosts expire over two refreshes:** one coalesced write.
- **Exit:** one write of the empty list.
- **Every published entry carries `NS_HELD`**, and the `ui.c` reader keeps
  every held entry.
