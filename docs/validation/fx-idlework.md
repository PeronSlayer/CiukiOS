# fx-idlework: an idle CiukiOS is idle (2026-11-20)

Directive `docs/directives/fx-idlework.md`. Evidence read in place: the QEMU
`acc-installers` runs of image `69722789…` (build `1db8490e2`),
`CiukiOS-wt-beta-img53L/build/test-runs/acc-installers/{b7b6b1dd,91a8aae5,f3515312,815b8d9d}/serial.log`.
No QEMU, image build or hardware run was made for this item.

## What woke an idle session (inno2 run `b7b6b1dd`, ~800 s with the MessageBox up)

| Records in the idle tail | Count | Cadence | Producer |
| --- | --- | --- | --- |
| `[console] [desktop] storage-result kind=win32 operation=7` | 1570 | 2/s | desktop end-session poll (`win32_native.c restart_idle_poll`, 500 ms while a Win32 window exists, every empty answer logged by the broker) |
| `[storage] barrier task=storage-writer#15` | 2116 | 2.6/s | the boot log's own aligned writes: every non-statistic record latches an immediate drain (`bootlog.c coalescible_line`) |
| `[win32] activity pid=12 ... longest=Wait:257:0:1000` | 493 | ~1/s | the installer's USER thread woken by the desktop's PING (next PING 1 s after each PONG) |
| `[storage] queue name=ata0 depth=0/0/0` | 159 | 5-10 s | `blkreq.c` 5 s record whenever the queue issued anything, including the log's own write: a protected line, so it started the next write (self-sustaining loop) |
| `[pager] stats ...` (identical, all zero) | 26 | 30 s | `pager.c pager_poll`, protected line |
| `[apm] window calls=` | 13 | 60 s | `apm_platform.c cost_record`, protected line |
| `[desktop] accel ... frames=6 presents=10` | 14 | 1/min | ~3 composed frames/s: the AutoPlay notice caption toggling every 500 ms for ever (fixed by fx-instfocus) plus repaints on every 1 s wake |

## Windows 98 behaviour and the CiukiOS change, per wakeup

| Wakeup | Windows 98 | CiukiOS before | CiukiOS after |
| --- | --- | --- | --- |
| End-session request | `ExitWindowsEx` starts the shutdown inside the call ("returns as soon as it has initiated the shutdown process", [ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex)); nothing polls | desktop asked w32srv every 500 ms (5 s without Win32 windows), each answer a broker job and a log line | w32srv writes `W32C_WATCH_SESSION` on the desktop's existing authenticated watch channel when it accepts a request (and at enrollment if one is pending); the desktop polls at start (boot check), on that event and when a delayed request falls due; an empty answer creates no broker job and no record. The fixed intervals remain only without a watch channel |
| Hung-window check | a thread is hung only when it is not waiting for input and has not retrieved messages for 5 s ([IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow), [Preventing Hangs](https://learn.microsoft.com/en-us/windows/win32/win7appqual/preventing-hangs-in-windows-applications)); an idle window receives nothing | PING to every window once a second, waking the program and the desktop | PING only when the desktop queued something for the window since its last PING (`desk_client.ping_owed`); a hung window is found within 5 s of the input it does not take, as in Windows 98 |
| Tray clock | minute resolution; seconds were removed for performance ([Old New Thing 2003](https://devblogs.microsoft.com/oldnewthing/20031010-00/?p=42203), [2022](https://devblogs.microsoft.com/oldnewthing/20220411-00/?p=106456)) | the desktop woke at every second edge | wakes at the wall-clock minute edge (+1 ms); every second only while the clock shows seconds or a ScanDisk progress is reported |
| `[desktop] loop` record | none | once a minute, a protected record and so its own disk write | once a minute only when the loop was busy (>= 10 turns/s or a short wait) |
| Disk writes of the log | VCACHE write-behind (lazy writing, Resource Kit `wrkgloss.htm` "write-behind caching", `wrkc26_4.htm` "the cache lazy writing", `wrkc10_9.htm` `DriveWriteBehind`); disks spin down after the Power Management timeout (`wrkc30_4.htm`) | every non-allowlisted record drained at once; the queue record fed itself | `[storage] queue name=… depth=0/0/0 …`, its per-unit rows, `[pager] stats ` and `[apm] window calls=` join the coalesced statistics (10 s, unchanged policy); a queue with work waiting and the worker-unavailable record stay immediate; a trickle of completed requests (< 16, nothing cancelled/timed out/refused) is reported at a 10 min heartbeat, bursts and abnormal counters keep 5 s; the pager line repeats only when a counter changed (10 min heartbeat) |
| Background notice | taskbar button flashed `ForegroundFlashCount` (3) times | caption toggled every 500 ms for ever | fixed by fx-instfocus (merged) |

## Not changed (decisions needed)

- **Screen-saver (1 s), power status (1 s) and T23 backlight (200 ms) polls** in
  `desktop.c`/`client.c` read cached kernel state that has no readiness
  descriptor. Windows 98 delivers these as events (`WM_POWERBROADCAST`
  PBT_APMPOWERSTATUSCHANGE; the screen-saver timeout is USER's own timer). An
  event-driven version needs a kernel notification (poll readiness on the
  screen-control/power/backlight state, like the mixer's fx-26 POLLIN): new ABI.
- **Boot-log statistic tail (10 s)**: with the kernel's minute diagnostics
  (`[mem] ledger`, `[apm] window`) an idle ordinary boot still writes one
  aligned 4 KiB block a minute. Lengthening the statistic-only tail is the
  lead's policy (fx-t23noise Amendment 1).
- **Shortcut rescan every 60 s** (`DESK_LINKS_RESCAN_NS`) and the network tray
  state (`/dev/net` has no readiness) remain polls on the desktop's turns; they
  are no longer woken every second.

## Host evidence

- `tests/host/fs/test_blkreq.c` `idle_feedback_hour`: the production queue
  with each record written back by the log: 6 records an idle hour (5 s
  cadence before: 720).
- `tests/host/bootlog_statistics_test.c`: an idle hour of an ordinary boot's
  kernel producers through the production output/logger: 59 aligned writes
  (before, the same records as protected lines: 360), nothing lost.
- `tests/host/desktop/win32_native_lifecycle_test.c` `idle_events`: no
  end-session poll in an idle minute with a Win32 window (fixed interval: 120),
  one on the event, one when a delayed request falls due.
- `tests/host/desktop/idle_minute_test.c`: the production desktop in the
  acc-installers screen: 0 PINGs and 1 frame (the clock) in an idle minute; a
  focused Run edit: caret frames only.
- Runner: `tests/host/test_acceptance.py` wizard and AutoPlay cases.
