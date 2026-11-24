# fx-deskspin — the shortcut worker during the first logon and a program start

Directive: `docs/directives/fx-deskspin.md` (with the lead amendment of 2026-11-24 04:35). Written
2026-11-24 05:06 CET from QEMU evidence of the lead (images 6c026c17 and d6b4284d) and host tests; no
QEMU run and no image build in this lane.

## 1. Evidence

Runs (read in place, `CiukiOS-wt-beta-img53L/build/test-runs/acc-t23/`): failing `7b4f6e4d` and
`fbb78d8f` (image d6b4284d, with `hang-debug.txt`), passing `29ca0974`; `c799af04` and `ab115608` were
already deleted. Binaries of the same build: `build/f0/VMM.ELF`, `build/apps/desktop/desktop`
(manifest `image_sha256` d6b4284d…, revision 719a0eebf).

**Call chains** (stack words resolved with `nm`/`llvm-addr2line` against those binaries; a raw 96-word
dump, so the chains are the kernel return addresses found on the stack, newest first):

| Run | Samples | Where |
| --- | --- | --- |
| fbb78d8f | 15 of 20 in the desktop process (CR3 03404000), kernel | `path_decode`/`path_upper`/`cu_unicode_upper` ← `prefix` ← `nl_namespace_map` ← `child_view` ← (`fs_lock_take`, `vfs_io_end_locked`) ← `vfs_dir_walk_locked`: the layout-1 view work of a directory read (`px_getdents_locked`); `vfs_tag_locked` ← `child_lookup_namespace` ← `px_policy_label_locked`; `crit_end` ← `px_resolve_as_locked` ← `pathname_call`; `set_pte` ← `resolve_page` ← `ua_pin` ← `copy_from_user` ← `pathname_call`; `crit_begin`/`crit_end` ← `fs_request_current` ← `fat_chain_clusters`; `proc_signal_*`/`cpu_user_return` on the way back to `ciuki_syscall` |
| fbb78d8f | 1, user | `wallpaper_update` ← `shell_service` (the desktop thread, one turn) |
| fbb78d8f | 4, other tasks | `native_insw` ← `ata_transfer` (storage queue), `fat_transaction_run`, `security_service_server`, `timer_task_wake` |
| 7b4f6e4d | 5 (registers only) | user `memcmp` (EDI 0x00c20e78 inside `links_icons`, 0x50000 bytes at 0x00c19170; ESI in the heap: the worker's `icons`), `memcpy` ×2 at the same frame (EBP bfffed28), `v3_refill` (client.c:1303), kernel `keyboard_preferences_service` |

`[cpu] top=desktop#42:807k791s19` (fbb78d8f) and `desktop#42:640k622s19` (7b4f6e4d): thread 42 is the
desktop's `links` worker (`[user 42] [desktop] worker role=links`), 79 % / 62 % of the CPU, 98 % of it in
the kernel. The c799af04 figure quoted by fx-hungdump (`desktop#42:632k607s19`) is the same worker.

**What it was doing.** `start-scan` is the Start menu worker (`customize`, desktop#47), not the `links`
worker. Its first record of a session measures from the request to the answer, including the first-logon
seed (`custom_seed`): `start-scan gen=0 ms=48767 walk_ms=1682 icons_ms=125 entries=73` in 29ca0974; the
same image's other suites 24-75 s with `walk_ms` 1.2-1.8 s. The walk is not the cost; the seed is. In
29ca0974 desktop#47 issued 144 storage barriers from 54.3 s to 99.4 s (7b4f6e4d: 196 from 52.4 s to the
end of the run at 112 s, fbb78d8f: 179), in groups of about seven every 2 s: `start_layout.h`
`sh_layout_seed` writes about 70 shortcuts, each by `sh_shortcut_add` (up to six `mkdir` of existing
components, a reserving create, a temporary file, write, `fsync`, rename). Every write lands in the
All Users Programs tree, which the `links` worker watches as a subtree with `LAST_WRITE`
(`links_watch_work`, fx-idlework2). Before this change a signal set the scan 1 s after the first signal of
a burst (`links_watch_due`), and a new burst started as soon as the next write came: the worker rescanned
the whole shortcut tree (Start Menu, Desktop, /Games, /Programs with its 55 nested views, the builtin
records, then icons, targets and DOS hotkeys) back to back for the whole seed. Replayed on the 144 measured
write times: 22 scans (16 with 3 s scans) during the 45 s seed. It ran at the desktop's normal step, so
while the user's program started (the Run dialog's launch of CDPLAYER.EXE at about 75 s, inside the
seed) the scan competed with it for the CPU and the volume (`vfs_wait ... holder_task=desktop#42
op=attributes ms=7514`; 29ca0974: `ms=5768`).

**Why each scan was expensive in the kernel.** On a layout-1 volume every directory read
(`px_getdents_locked`, one entry per call) asks the view table, per physical entry,
`nl_namespace_child_hidden` and `nl_namespace_entry_kind` (a pass over all 103 views each), and at the end
of the listing `nl_namespace_child_view(index)` for every index until it returns nothing. Each
`child_view` mapped the view's logical parent again with `nl_namespace_map` (a `prefix` against every
view), and `child_view(index)` repeated that for every earlier view to drop duplicate spellings: O(views²)
per index, O(k·views²) for a folder with k child views. `prefix` decodes UTF-8 and upper-cases each
character with `cu_unicode_upper`, which binary-searched its 1,142 rows for every character that is not
`a`-`z` (capitals, `/`, digits, spaces). Measured on the view table of image d6b4284d (38 built-in rows
and the 65 of its `/System/Update/NATIVE.LAY`), on the 14 folders of the two scans
(`tests/host/fs/namespace_listing_cost_test.c`):

| Listing | path_decode before | after |
| --- | --- | --- |
| `/Programs` (5 entries, 55 child views) | 2,910,924 | 126 |
| any folder without child views (0-17 entries) | 84,704 | 0-618 |
| all 14 folders | 4,012,076 | 2,362 |
| host time, all 14 (x86-64, -O1, HEAD sources vs this tree) | 26-32 ms | 0.22 ms |

Per path resolution `layout_view` maps the path twice (590 decodes per map with this table, unchanged);
the ASCII fast path takes a map from 2.5 µs to 1.5 µs on the host.

The 7b4f6e4d samples are the same scan's effect on the desktop thread: after each completed scan (and after
each failed `trylock` of the worker mailbox) `links_snapshot` compared the published 64 entries (213 KiB)
and the 320 KiB icon array byte by byte and copied the icons again, also when nothing had changed.
`v3_refill` is the ordinary client transmit refill. No separate loop.

**Not a freeze**, as fx-hungdump found for c799af04: the desktop kept its turns (`turn-cost` 12-57 turns
per 2 s, `busy_ms` 348-1907) while the guest ran at about half host speed under `-icount shift=1` and the
step waited 60 host seconds.

**T23 comparison** (`legacy/local/physical/upd12q`, boot 70, read in place, nothing copied): `start-scan
gen=0 ms=4513 walk_ms=3487 icons_ms=598 entries=100` and `top=desktop#52:77k74s6`. Boot 70 is not a first
logon (the `.g20-seeded` marker exists), so the seed does not run and only the walk remains; the
acceptance suites always boot a fresh image, i.e. always a first logon with the seed.

## 2. Decisions and sources

- **One scan per change burst.** Microsoft Learn, *SHChangeNotifyRegister function (shlobj_core.h)*,
  <https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shchangenotifyregister>
  (searched 2026-11-24): "For performance reasons, multiple notifications can be combined into a single
  notification." `links_pace.h`: a burst is scanned 1 s after its last signal, at the latest 10 s after
  its first; FindFirstChangeNotification / FindNextChangeNotification as already recorded in
  `docs/design/taskbar-start-customization.md`.
- **Background shell work yields to the user's.** Microsoft Learn, *IShellTaskScheduler::AddTask*,
  <https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelltaskscheduler-addtask>
  (ITSAT_MIN_PRIORITY, the background queue) and *IShellTaskScheduler2::MoveTask*,
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/legacy/bb774854(v=vs.85)> (a running
  low-priority task is suspended when a higher-priority one is added). Microsoft Learn, *Scheduling
  Priorities*, <https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities>, and
  *SetThreadPriority*, <https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadpriority>:
  THREAD_PRIORITY_IDLE is base priority 1 in a normal-class process. A rescan now runs at
  THREAD_PRIORITY_IDLE (`<ciuki/priority.h>`, fx-threadprio: level 1; the kernel's 100 ms starvation
  dispatch in `core/task.c` still lets it finish); the session's first scan (the desktop's shortcuts at
  logon), launches, edits and Run keep the normal step.
- **A starting program comes first.** Microsoft Learn, *STARTUPINFOW structure*,
  <https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfow>
  (STARTF_FORCEONFEEDBACK: feedback cursor for two seconds after CreateProcess, five more after the
  first GUI call): the AppStarting state the desktop already draws (`input.c`, now
  `desk_launch_starting`). While it lasts a new burst is not scanned and a running rescan pauses between
  entries (20 ms steps, at most 10 s per scan).
- **The desktop's own seed is one change.** While the first-logon seed runs (`custom_seed` has not
  returned), bursts are held (at most 2 min) and scanned once after it.
- **The view table is answered from a seal.** The table is fixed once bound ("Construction is off-line: a
  namespace is bound only when complete", `native_namespace.h`), and a child view's parent mapping uses no
  user or session, so `nl_namespace_seal` (called by `native_layout_probe` before the bind) stores each
  nested view's parent mapping, whether it is a pinned anchor or a duplicate spelling, and a case-folded
  hash of its leaf. `child_view`, `nl_namespace_child_view`, `_child_hidden` and `_entry_kind` answer from
  them; any later add or refusal clears the seal and the unsealed computation (unchanged) answers. The host
  test checks identical answers sealed and unsealed on all 14 folders.
- **ASCII upper case without the table.** UnicodeData.txt field 12: no code below U+00B5 other than
  `a`-`z` has a simple uppercase mapping (the table's first row is U+00B5). The fast path is checked against
  the table search for all 65,536 BMP codes.

## 3. Self-checks added

- `[desktop] links-scan n= ms= walk_ms= icons_ms= held_ms= pauses= dirs= entries= links= stats= reads= games= prio= skipped=`:
  every shortcut scan, the first 8 of a session then one per 30 s (with the count not recorded).
- `[desktop] slow-turn ms= top= top_ms= skipped=`: a desktop loop turn with 250 ms or more of work (it
  drew no frame and read no input meanwhile) and its largest stage; first 4, then one per 10 s.

## 4. Tests

- `tests/host/test_namespace_listing_cost.py` (`tests/host/fs/namespace_listing_cost_test.c`, sanitized),
  in `scripts/test/host_kernel_tests.sh --native-layout`.
- `tests/host/desktop/deskspin_test.h` (`shell_launch_test.c --deskspin`, run by
  `tests/host/desktop/test_desktop.py` `test_shell_launcher`): the policy on the 144 measured seed writes
  (22/22/16 scans before, 1 after, for 0.5/1.5/3 s scans), the production `links_watch_result` /
  `links_watch_turn` with the customize worker seeding and a Run launch, the scan pause and priority steps
  with the `links-scan` record, and `links_snapshot` not copying an unchanged publication.

## 5. To confirm on QEMU (lead)

acc-desktop-cd at least five times on one image: the step passes; `links-scan` records show no scan between
the seed's first and last barrier of desktop#47 except the session's first, then one; `prio=-15` on
rescans; `held_ms>0` when a rescan overlapped the CD Player start; `[cpu] top` no longer led by the links
worker during the start; `start-scan gen=0 ms=` (the seed) shorter than the 24-75 s before.
