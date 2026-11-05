# fx-claude-fluid: desktop fluidity profile of trial img24, Files volume labels

Branch `wt/fx-claude-fluid` (from `wt/beta-img24`). Evidence: the serial log of
the owner's img24 trial (hw image `e84fc5d5`, kept in `legacy/local/physical/`,
read in place). Owner's report: the system is fast but not as fluid as
Windows 98/ME; opening Files is a bit slow, more so while the disk is being
read; the label of a FAT32 partition he created in Disk Management is not shown
in Files.

## 1. Latency profile (milliseconds, from the `[desktop] launch` and `first-frame` records)

`queue` = click to the launcher worker, `spawn` = kernel spawn, `window` =
process start to CREATE_WINDOW, `paint` = CREATE_WINDOW to the first frame,
`present` = first frame to the completed present, `total` = click to screen.

| Program | Situation | queue | spawn | window | paint | present | total |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Disk Management | idle, first native app of the session | 34 | 164 | 214 | 209 | 81 | 537 |
| Files (1) | idle, cold executable (1 MB, 20 disk requests) | 1 | 103 | 151 | 240 | 67 | 458 |
| Files (2) | Half-Life CD in the drive, idle disk | 36 | 60 | 114 | 288 | 115 | 551 |
| Files (3) | opened by the Quake 3 installer while it copied | (93610, stale stamp) | 103 | 147 | 324 | 105 | (94185; true ~680) |
| Files (4) | owner's click while the installer copied | 1 | 30 | 79 | 302 | 152 | 533 |
| Files (5) | same | 1 | 29 | 78 | 374 | 105 | 557 |
| DOS Box | idle | 46 | 127 | 283 | 105 | 23 | 454 |
| Half-Life (Win32) | from the CD | – | – | 5155 | 1315 | 12 | 6482 |
| Half-Life Setup (Win32, CD) | – | – | – | 11223 | 9561 | 231 | 21015 |
| Quake 3 Demo Setup (Win32) | – | – | – | 3506 | 1119 | 22 | 4647 |
| Quake 3 console (Win32) | – | – | – | 1326 | 2132 | 34 | 3492 |

Observations:

1. A native window costs 450-560 ms from the click, in every situation,
   disk busy or not. The split is stable: ~30-100 ms spawn, ~80-150 ms to the
   window, 240-370 ms of program initialisation to the first frame, 70-150 ms
   from the first frame to the screen. Windows 98 opens a folder window in
   the resident Explorer process (no spawn, no toolkit initialisation, cached
   settings); CiukiOS spawns a 1 MB Files process per window. The per-window
   process is the structural cost; it is not changed here.
2. The present stage of native (libdeskui) windows is 67-152 ms against 12-34
   ms for Win32 windows: the first frame of a 760x520 native window is a
   full composite plus a 1.5 MB LFB write (the boot-time accel record gives
   ~7 ms composite and ~6 ms present per large frame, steady state 0.5 ms and
   0.24 ms) and then waits for the next frame slot and service turn. The
   remaining ~50-100 ms is not attributed by the current records; a per-frame
   maximum in the `[desktop] accel` record is the next measurement.
3. Files (2): the window was on screen at 551 ms but the first listing was
   published only after the Files worker held the CD-ROM drive (drive-scope
   VFS hold) for 2670 ms with one waiter: the first scan reads AUTORUN.INF and
   classifies its program on every removable drive before `fm_navigate`. The
   desktop's own media scan at boot held the same drive 1952 ms. This is the
   largest single "Files is slow to open" item in the log, and it happens
   on every first open while a disc is in the drive. Fixed here (section 3).
4. Files (3): the 93.6 s queue is a measurement artifact: every input event
   stamps the next launch's click time while no action is pending, so a
   launch no input started (the installer's open-folder request) took the
   owner's last click, 93 s earlier; the frame latency statistics took the
   same 93 s. Fixed here (section 3).
5. Registry: every Files listing asks the registry for the registered type
   of each distinct extension (`fm_registered_types`). At each Files start
   during the installer copy the registry server logged a slow request of
   118-152 ms, of which 51-125 ms were 4 ACCOUNTS lookups (13-31 ms per IPC
   round trip); at boot the same lookups cost 3.4 ms each (28 calls, 96 ms).
   The registry and accounts servers run at their base level and inherit
   nothing from the blocked client (channel IPC has no priority donation;
   `[sched] inherit` exists only for VFS drive/cache/io waits). This is a
   priority inversion of the UI path behind a busy Win32 program, worth
   ~130 ms per listing while the disk is busy. Not changed here (kernel
   IPC); recorded as the first follow-up.
6. Disk busy: the ATA request queue has priorities DEMAND/SPECULATIVE/
   BACKGROUND but no distinction between a UI program's demand reads and a
   background program's; both are FIFO at DEMAND. The VFS (f1-89) serialises
   one FAT-mutating operation per letter and gives it up around device
   waits; readers and lookups do not take it. Beyond the CD hold above, the
   log shows no C: hold over 50 ms attributable to Files while the installer
   copied (the per-drive hold budget suppressed nothing: no `vfs_contention`
   record), so the "slower while the disk is read" feeling is the sum of
   many short waits (settings reads, navigation save, undo-log load,
   favorites read, registry round trips) that the first scan performs before
   publishing the listing, not one long lock.
7. Scheduler: `desktop_share` kept the desktop group at 121-532 permille of
   the CPU; the worst 2 s window was during the Quake 3 installer (121
   permille, the installer at 532k cycles against the desktop's 63k). No
   starvation boosts, irq-off maximum 4.2 ms (schedule), stretch maximum
   5 ms, work-budget overruns of 2.1 ms. One desktop render stall of 508 ms
   with input pending during the Half-Life Setup (the Setup window busy,
   "not-responding" pings); the repeated 424-507 ms `Service action=7`
   records of the window server are its idle wait (W32_SVC_WAIT with a
   timeout), not blocks.

Windows 98 comparison (Resource Kit, chapters 10 and 26, `build/rskt/`):
VCACHE is a dynamic protected-mode cache for file, CD-ROM and network data;
32-bit file and disk access run in protected mode without real-mode
transitions; Explorer windows are threads of one resident shell process; the
VMM time slicer boosts the foreground VM and the System VM is never
suspended. CiukiOS already has the equivalent cache, protected-mode storage
and desktop share; what Windows 98 does not have is a process spawn per
folder window and un-donated IPC servers in the UI path.

## 2. Volume labels in Files (owner's item 3)

Root cause: `apps/files/app.c` filled the drive-label cache only for drives
in `removable_mask` (`labels_refresh` cleared every other letter and
`drive_label` returned an empty string for them), and the row builder
excluded C: from the drive test. Fixed drives therefore were always bare
letters, whatever the kernel knew. The kernel side is complete: the FAT mount
reads BS_VolLab from the extended BPB (Microsoft FAT specification 1.03, boot
sector offset 43/71), the formatter and FAT_TX_SET_LABEL write it and the
root-directory entry, `MEDIA_GET_LABEL` returns it for any mounted volume
(FAT or read-only), and the fixed-drive mount generation is in
`MEDIA_GET_STATE` (`storage_media_fixed_generation`).

Fix: `labels_refresh` now reads fixed drives (C: and every mounted fixed
letter, enumerated with `fm_volumes_slots`: one namespace listing) through
`volume_label` (`MEDIA_GET_LABEL`, no content read) on an explicit listing
(open, F5), when the mount generation changes (attach/detach) and after
Properties set the label (`provisional`); unchanged media ticks cost nothing.
Rows read "LABEL (X:)" like Windows 98 My Computer ("Local Disk (C:)"
convention: label first, letter in parentheses). The worker-state copy now
carries `volume_label`.

## 3. Fluidity changes

1. First open of a Files window never reads removable content: the first
   scan (SCAN_NAVIGATE without history) takes the kernel's volume label for
   removable drives and marks it provisional; the first media tick (1 s)
   performs the AUTORUN.INF label/AutoPlay pass in the worker, after the
   listing is on screen. Removes the 2670 ms (and 1092, 2839 ms on other
   opens) CD hold from the path to the first listing.
2. Launch click stamp: only a shell, Run or game launch is input-driven, and a
   stamp older than `DESK_LAUNCH_CLICK_NS` (10 s) against the turn clock is
   discarded; a program's request, AutoPlay and scheduled launches use the
   request time. Corrects `queue_ms`, `process_ms`, `total_ms` and the frame
   latency p95/max.

## 4. Tests

- `tests/host/desktop/files_ui_test.c` `fixed_label_tests`: C: and a fixed
  partition named "LABEL (X:)", no content reads at first open (label and key
  callbacks zero), provisional removable label replaced on the first tick,
  no calls on unchanged ticks, set-label re-read, attach with label, bare
  volume, detach, read failure, F5. Fails on the old code at the first
  "GAMES (D:)" assertion (old rows read "D:").
- `tests/host/desktop/shell_launch_test.c` `test_launch_timing`: a
  DESK_LAUNCH_CLIENT launch 93 s after the last input does not take its
  stamp; a shell launch with a 93 s old stamp does not either; a 1 s old
  click keeps its stamp. Fails on the old code (`click_us==1000000`).
- Suites: `tests.host.desktop.test_deskui` (Files harnesses, goldens
  unchanged: the scripted run sets no `volume_label`), and
  `tests.host.desktop.test_desktop` (desktop launcher and replays). Results in
  `build/codex/fx-claude-fluid.md`.

## 5. Follow-ups (not in this change)

1. IPC priority donation: a thread blocked in a channel reply wait lends its
   level to the server thread receiving on that channel (registry, accounts,
   w32srv), as `fs_depend` does for VFS waits. Expected: the 4 accounts
   lookups per registry request fall from 51-125 ms to the idle 14 ms while a
   Win32 program is busy.
2. Registry identity cache: `rb_account_current` makes 2 accounts RPCs per
   request; a per-uid cache keyed by `account_generation` with explicit
   invalidation would halve the registry cost of every Files listing.
3. First-scan ordering: publish the listing before `favorites_read`,
   `fm_undo_load` and `fm_navigation_save` (a settings write on C: on every
   navigation), or move them to a second scan.
4. Per-frame maxima in the `[desktop] accel` record (composite, present,
   slot wait) to attribute the 67-152 ms native first-frame present.
5. The 1 MB Files process per window: a resident Files server hosting
   windows, or a smaller first-frame path (toolkit init before the settings
   reads), is the Windows-98-class answer to the 450-550 ms window open.

## 6. What the next trial must show

- Files on My Computer: "CIUKIOS (C:)" (or the C: label of the image) and
  "LABEL (D:)" for the owner's new partition, and the label of a CD/USB
  stick within one second of the window.
- With a disc in the drive: the Files listing appears with the window (no
  multi-second gap); serial: no `vfs_hold drive=<optical> ... task=files#N
  op=read` before the `first-frame name=files` record of that window.
- Serial `[desktop] launch name=files ... queue_ms` in the tens of
  milliseconds for every launch, including windows opened by installers;
  `first-frame ... process_ms` under 200 ms.
- Registry `slow-request` records at Files start: if still 118-152 ms with
  `account_ms` over 50 ms, follow-up 1 is the next directive.
