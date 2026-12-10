# fx-acc10 Part B: acc-quake3 and the runner's check-volume.raw EBUSY

Directive: `docs/directives/fx-acc10.md` (in git history), Part B. The evidence is read in place from the
beta-img10 acc-t23 runs (image `43cc51c9`) under
`/home/peronslayer/Desktop/CiukiOS-wt-beta-img10/build/test-runs/acc-t23/`, plus the
beta-img9 runs that failed in the same way.

## 1. acc-install-keen4: `[Errno 16] Device or resource busy: .../check-volume.raw`

### Evidence

| Run | Case | Every check | Export start (`export.log` mtime) | Result written | Gap |
| --- | --- | --- | --- | --- | ---: |
| img10 `3adb48f7` | acc-install-keen4 | pass (41 steps) | 05:55:00.588 | 05:55:02.986 | 2.40 s |
| img9 `888119d6` | acc-dos-duke3d | pass | 22:28:00.032 | 22:28:02.559 | 2.53 s |
| img9 `503167f9` | acc-dos-cosmo | pass | 23:00:59.234 | 23:01:01.669 | 2.44 s |

- All three run directories still hold `check-volume.raw` as a FUSE mount with a dead
  connection: `ls` answers `Transport endpoint is not connected`, and `/proc/self/mounts`
  lists the three paths as `fuse ro,...,user_id=1000`.
- `export.log` is empty in all three runs, so `qemu-storage-daemon` reported no error.
- The same export of the keen4 run's own `run.qcow2` on this host takes 0.13 s from start to
  daemon exit. The 2.4–2.5 s in all three failures is the old 2 s SIGTERM grace plus the work
  done before it. So in each case the daemon did not exit within 2 s of SIGTERM. The runner
  then sent SIGKILL, the mount stayed, and the unlink failed.
- 100–150 host repetitions did not reproduce a daemon that ignores SIGTERM. Those runs used
  concurrent readers and two processes walking the directory, as other runner slots do. Why
  the daemon stalled is not established. The likely cause is host load from four TCG slots
  plus the workstation's own work.

### Sources

- QEMU `block/export/fuse.c` (master, read 2026-11-02,
  <https://raw.githubusercontent.com/qemu/qemu/master/block/export/fuse.c>):
  - only `fuse_export_delete` calls `fuse_session_unmount`, and it ignores the result;
  - the delete runs after every in-flight request drops its export reference;
  - the mount options are `ro|rw,nosuid,nodev,noatime,max_read=…,default_permissions[,allow_other]`, with no `auto_unmount`;
  - so a daemon killed before the delete leaves the mount.
- libfuse `lib/mount.c` (<https://raw.githubusercontent.com/libfuse/libfuse/master/lib/mount.c>):
  - `fuse_kern_unmount` for an unprivileged user first tries `umount2(MNT_DETACH)`;
  - if that fails, it runs `fusermount3 --unmount --quiet --lazy -- <mountpoint>`.
- `fusermount3(1)` (<https://man7.org/linux/man-pages/man1/fusermount3.1.html>): `-u` unmounts, `-z` makes it lazy.
- `unlink(2)` (<https://man7.org/linux/man-pages/man2/unlink.2.html>): EBUSY means "path cannot be unlinked because it is being used by the system or another process". A mountpoint is such a path.
- Python's `os.path.ismount` uses `lstat`, which fails with ENOTCONN on a dead connection, so it answers False. Mount state is therefore read from `/proc/self/mountinfo`, whose fields escape space, tab, newline and backslash as octal (`proc(5)`).

### Decision and fix (runner only; no rebuild, overlays still deleted on pass)

**`scripts/test/run.py` `stop_fuse_export`** replaces the teardown in `_export_volume`:

- SIGTERM, then a 10 s grace (`FUSE_STOP_GRACE`) instead of 2 s.
- If the grace expires, `export.log` gets one line before SIGKILL. The line gives the daemon's threads with their state and `wchan`, so the next case explains the stall.
- If the mountpoint is still a FUSE mount after the daemon has gone, it is detached with `fusermount3 -u -z`, as libfuse would have done, and `export.log` records it.
- Unlink is retried on EBUSY for up to 2 s.
- If it still fails, the error is `Refusal('runner cleanup: … stays mounted …')`, which names it as a runner failure, not a product one.
- The case's checks ran inside the export and are complete, so a detached stale mount does not change the verdict.

**`scripts/test/resources.py`:**

- `fuse_mounted` and `fuse_mounts_below` parse `mountinfo`.
- `fuse_detach` runs `fusermount3`, with `fusermount` as the fallback.
- `prune` detaches stale exports in a run it removes, because `rmtree` would hit the same EBUSY. It only removes runs inactive for 30 minutes, so a live export of another slot is never touched.

**Tests:** `tests/host/test_fuse_export.py`. It uses no QEMU and does not take the runner lock.

- Unit tests cover:
  - mountinfo parsing, including escaped names and the prefix-versus-parent case;
  - `prune` detaching before `rmtree`;
  - the stop paths: a clean exit, kill and detach, EBUSY retried then refused, and other errnos not retried.
- A real `qemu-storage-daemon` on a 4 MiB scratch qcow2 covers:
  - a clean export leaves nothing behind;
  - a daemon stopped with SIGSTOP, which will not act on SIGTERM, is killed, its mount is detached, and the file is removed, with both `export.log` lines;
  - the baseline: the same state without the detach still ends in EBUSY with the mount left behind, which is the state of the evidence directories.

## 2. acc-quake3: `acceptance checks failed: game, install`

### What failed

Every step passed:

- the VISE wizard pages;
- the installer exiting with code 0;
- both payload files matching, and the Start-menu links;
- the game starting from the Start menu;
- the first frame (`present_lease=first-frame … ms=424`);
- the console `quit`, with exit code 0;
- the desktop back at 1024×768.

The `disk` check passed. Only the two responsiveness assertions failed:

- **`installer-never-not-responding`:** 42 gaps (793 s in all), every one classified `ciukios-wait` / `blocked`.
- **`game-never-not-responding`:** 3 gaps, classified `ciukios-wait`: one `blocked`, two by a 290–305 ms `Display` syscall.

So there is no installer defect and no game-start defect. The failures are the
desktop-ping liveness rule (`fx-q3shortcut`, `docs/design/test-architecture.md`). That
rule stays fail-closed, and the check is not too strict by its own definition:
- every installer gap overlaps blocked time;
- every game gap overlaps either blocked time or a syscall over 250 ms.

### Installer gaps by phase (guest time, pid 10, tid 23)

| Phase | Gaps | Thread | System |
| --- | ---: | --- | --- |
| 123–238 s, wizard pages | 13 | 75–95 % blocked per window | The DOS image verify (`dos-image#36`) hashes 54 MB from drive C for 138 s from boot (`[dosvm] image verify … ms=138718`), with 64 KiB reads holding C: 70–1061 ms. |
| 428–444 s, end of copy | 2 | about 4 s blocked per 4 s | FlushFileBuffers pairs and storage barriers |
| 444–800 s, Start-menu shortcuts | 27 | 97–99.7 % blocked; a cycle of about 33 s per shortcut (OleMainThreadWndClass, then an 8-barrier .lnk write, two flushes, about 800 file calls) | `desktop#38` at 52 % of the CPU, user mode (`top=desktop#38:527k43`); `[desktop] loop turns=190–320/s top=ping`; idle 6.7 %; 12,400 switches/s |

No `syscall-slow` record exists for pid 10 after start-up. The thread's long blocked
stretches (7–20 s) were therefore declared waits, because those are exempt from the
250 ms rule while they stay within their timeout. A `[win32] activity` record could not
say which wait.

### Defect found and fixed: the desktop busy loop on hidden windows

- **How it happens:**
  - `v3_place` (`apps/desktop/client.c`) handles a window hidden with `minimized==2` by clearing its ping state and setting `next_ping_ns = now + 1 s`.
  - `desk_tick` never pings a hidden window.
  - `desktop_pause_ns` (`apps/desktop/desktop.c`) still took that window's `next_ping_ns` as a deadline.
  - One second after a window was hidden, every loop wait became 1 ms (`loop_deadline_for` with a past deadline), for as long as the window stayed hidden.
- **When it hit:** VISE keeps one hidden `CabinetWClass` window per Start-menu folder it opened (fx-q3vise: Extras, Help, Quake 3 Arena Demo) until it exits. So from 444 s to the end of the install, the desktop turned 190–320 times a second and took half of the single TCG CPU. The installer, its servers and the folder windows got the remainder. The early 1 s spins on dialogs created hidden (line 806, `turns=376`) are the same defect.
- **Fix:** a single predicate `desk_ping_tracked` (`apps/desktop/desktop.h`), used by both the PING sender and the pause computation. Hidden windows have neither a PING nor a PING deadline, as fx-q3shortcut decided.
- **Test:** `tests/host/desktop/desktop_gate_test.c` `idle_policy_test`:
  - a hidden v3 window whose PING time is five seconds in the past gives no deadline;
  - ten idle seconds take one loop turn;
  - a minimised window keeps its 1 ms overdue PING deadline.
  - On the old rule, the test fails at line 523: the pause is 1 ms.

The fix gives the CPU back. Whether it removes the 444–800 s gaps depends on what the
installer waited in. That is the next item.

### Attribution added: which wait

The kernel now separates declared-wait blocked time:

- **`task.c`:**
  - `blocked_deliberate` is latched when a task blocks inside a call marked `w32_deliberate_wait`, and not under a storage `w32_wait_kind`;
  - `deliberate_blocked_ticks` accumulates at wake.
- **`proc/win32/syscall.c`:**
  - `w32_latency_record` keeps the longest completed call of the activity window;
  - it clears `w32_deliberate_wait` after the call, so a later page-fault block is not charged to the wait.
- **The activity record** gains two fields:

  ```
  [win32] activity … blocked_ms=N wait_ms=M [longest=<name>:<op>:<action>:<ms>]
  ```

- **`scripts/test/acceptance.py`:**
  - a `ciukios-wait`/`blocked` gap carries `blocked_total_ms`, `declared_wait_ms` (None for older records) and the three longest calls;
  - `summary.txt` prints them.

The classification is unchanged: declared waits are not exempt. On the next acc-quake3
run, these fields name the call behind the installer's long gaps, for example `Sleep`,
`Wait`, `IPCReceive` (a USER or server reply) or `Poll`. If it is a server reply, the
server is named by the `[w32srv] slow-rpc` and `[cpu] top` records of the same interval.

Tests:
- `tests/host/win32/syscall_latency_test.c` (via `test_kernel_latency.py`);
- `tests/host/test_acceptance.py` `ResponsivenessAttributionTests`.

### Game gaps (pid 15, tid 34): recorded for the lead, not changed

- **852.9–858.3 s, `Quake_3_Console`, during the pak0.pk3 load.**
  - The thread runs 600–720 ms of kernel time per second in file calls: 2,961 calls in 4 s, 11,426 FAT chain steps in the first window.
  - It is blocked 27–49 ms per second, which makes the gap `ciukios-wait`.
  - It is CiukiOS file-read cost under TCG.
- **932.0–937.2 s, windows 17 and 18 (`Quake_3__Arena`).**
  - The game presents a frame about every 3.5–4 s under TCG and pumps messages once per frame.
  - Each `Display` call (op 513, the software present with `path=copy`) takes 290–305 ms. That is about 200 ms of kernel CPU per 640×480×32 frame in `display_present.c` `frame()`: 1,440 tiles, each with `ua_read`, a lock, row conversion and a native write.
  - The 250 ms syscall rule classifies the gap. The user work of tid 34 is about 500 ms/s, and tid 35 takes about 190 ms/s.
  - On the target CPU, the present cost is the item worth measuring. A fix belongs in the f7 display path and is outside this directive.
- **Throughout the game run:** `w32srv` records `syscall-slow … Service action=7 ms≈500 blocked_ms≈150–230` twice a second. Its server wait is runnable for about 300 ms of each 500 ms, which is CPU contention, not a wait.
