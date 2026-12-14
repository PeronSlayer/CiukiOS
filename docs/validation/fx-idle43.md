# fx-idle43: idle wakeups and 2D presenter evidence

Directive: fx-idle43 (`docs/directives/fx-idle43.md`, in git history). Implementation and host
evidence only; the lead owns image and hardware qualification.

## Research and implementation decisions

- Windows 98 Resource Kit, chapter 28, *Virtual Machine Manager*,
  `wrkc28_4.htm:25–57` in the owner's read-only Resource Kit extraction:
  Win32 threads, including shell folder workers, are scheduled preemptively.
  Background work belongs on workers that block between requests.
  Microsoft's [message queue documentation](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
  describes waiting for new messages; [GetMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessage)
  blocks on an empty queue. This supports retaining the desktop's existing
  poll/completion design and fixing the waits beneath it.
- Linux **v6.1**, [`kernel/futex/waitwake.c`, `futex_wait_queue`](https://github.com/torvalds/linux/blob/v6.1/kernel/futex/waitwake.c#L306):
  compare/enqueue under the queue lock, arm an absolute timer, then schedule
  until wake, timeout or signal. CiukiOS `proc_wait_word` instead arms
  `g_ticks + 1` on every turn of every timed wait. The desktop scheduler and
  watchdog consequently wake every millisecond despite requesting seconds.
  Decision: retain compare/enqueue ordering and absolute clock semantics,
  compute one rounded-up timer deadline, and notify realtime waiters when
  `proc_clock_seed` changes their clock. Keep distant deadlines within the
  timer queue's modular half-range, without overflow or early timeouts.
- Linux **v6.1**, [`kernel/time/timer.c`, `round_jiffies_common`](https://github.com/torvalds/linux/blob/v6.1/kernel/time/timer.c#L282):
  noncritical periodic work can share coarse deadlines. Decision: coalesce
  storage housekeeping while retaining the earlier writeback/census deadline;
  stop polling a halted, empty audio transport and let existing notifications
  wake it. Active audio and NIC IRQ/fallback deadlines remain authoritative.
  The links worker retains explicit refresh requests (menu/program changes,
  closing a program and restart), with its expensive fallback scan coalesced
  from ten seconds to one minute. An external shortcut change with no such
  request can therefore take up to a minute to appear automatically; opening
  Programs or requesting refresh still bypasses that fallback deadline.
- X.Org **xf86-video-savage 2.3.9**, [`src/savage_exa.c`](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `SavagePrepareSolid`/`SavageSolid` and `SavagePrepareCopy`/`SavageCopy`
  (local upstream source lines 249–432): drawing submits BCI commands after
  preparation; readiness alone does not imply presenter use. Mesa **7.7**,
  [`src/mesa/drivers/dri/savage/savagestate.c`](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  `savageDDInitState_s4` (1425 onward), handles 3D context state separately.
  CiukiOS correctly excludes setup, cursor and diagnostic draws from generic
  presenter counters. Decision: wait within the existing 2D check budget for
  real presenter use; retain failures for a persistently unused, failed or
  quarantined engine. Do not change driver register sequences or add an oracle.
  Upstream web source fetches for the X.Org archive/mirror were unavailable;
  the retained versioned upstream files were read in place, without copying.

## Trial diagnosis

Line numbers refer to the private img43 trial log named in the directive;
the original log was read in place and is not included here.

| Log lines | Finding and implication |
| --- | --- |
| 1210–1216 | The unattended idle window fails device work, switch rate and idle share: 10,008 ms, 847/57/9/87 per mille idle/device/IRQ/normal, 6,154 switches/s. Its 36,864 log bytes and nine writes are below the unchanged log-volume limit. |
| 17905–17909 | Later quiet window: 874 per mille idle, 57 device, 60 normal, 12,253 switches in 2,001 ms and 9,633 wakeups. Device-work dominates (88,510 us); the shell, storage writer, scheduler and watchdog also appear. |
| 376, 474, 478 | Task identities: desktop #47 is input/compositor/shell, #55 is scheduler, #58 is watchdog. The latter two use timed pthread conditions. Their deadlines, rather than their UI work, caused the 1 ms WAIT_WORD wake loops. |
| 383, 17183–17185, 17413–17415 | #49 is the links worker; it also performs substantial real scanning after the DOS trials. Its request condition is already event-driven; coalesce the ten-second fallback. Those later windows are not measurements of an empty worker. |
| 120, 1188–1189 | The NIC has a working IRQ. The network worker already has IRQ wakeups and a 250 ms safety watch; transmit backpressure and missing-IRQ fallback have shorter bounds. Do not weaken these to hide idle load. |
| 1534, 1545 | Audio reaches a stopped transport after draining its tail. The stopped worker nevertheless used a 50 ms timeout. Its existing source/IRQ notifications can end an indefinite wait. Running-window/fullscreen refill remains 4/2 ms. |
| 223, 727–728 | Boot storage kick bursts exist as well as later quiet storage-writer activity. The existing kick coalescing stays; housekeeping now waits up to 250 ms, shortened for census/writeback work. |
| 1209–1214, 17913–17918 | Quiet-period Win32 status and scheduler diagnostics feed the existing boot-log batching. Logger pressure/sparse deadlines and severity are retained; less frequent writer housekeeping coalesces their servicing. Log-volume acceptance remains unchanged. |
| 222–276, 382–389 | The Savage engine initializes and the 3D qualification completes. Neither diagnostic establishes generic presenter usage. |
| 520–528, 712 | The 2D check sees no presenter draws, then native engine use is recorded immediately afterwards; the session's welcome first-frame record appears later. Readiness and ownership precede ordinary rendering. This is a check-order race, not evidence that desktop acceleration is disconnected. |

`apps/desktop/compositor.c` sends solid strips through `CIUKI_ACCEL_FILL`
and cached pixels through COPY; `fbdev.c` records successful native fill,
copy, pattern and write operations. The generic registry also counts native
drawing command batches, excluding cursor/setup. The host display fixture now
explicitly checks diagnostic-unused followed by completed native FILL/COPY.
No Savage register or safety policy change is needed.

## Changes and deterministic before/after figures

| Path | Before | After | Preserved behavior |
| --- | --- | --- | --- |
| Timed WAIT_WORD, 1 s condition | 1,000 scheduler returns | 1 | Absolute monotonic/realtime expiry, FIFO word wake, signals, unmap cancellation |
| Timed WAIT_WORD, 60 s condition | 60,000 scheduler returns | 1 | Realtime steps wake and re-evaluate; fractional dates round up; huge dates saturate to a safe timer horizon |
| Stopped audio | 20 timer wakes/s | 0 | New-source notification returns immediately; active refill and pending-IRQ block unchanged |
| Quiet storage housekeeping | 100 timer wakes/s | 4 | Earlier dirty-cache deadlines, kicks, and active census deadlines take precedence |
| Quiet shortcut discovery, 60 s | 6 fallback scans | 1 | Explicit refresh and bundled-game query requests bypass the fallback deadline |
| Ready 2D engine, presenter starts at +40 ms | Immediate `unused` failure | PASS at +40 ms | A permanently unused engine still FAILs within the existing 3 s budget; disabled/no-driver skip and failed-engine reasons are retained |

These are counts and outcomes from host models, not measured hardware CPU
percentages or predictions of the next hardware idle score. The PIT remains
at 1 kHz; only needless task wakeups are removed. The private kernel wait-word
record gains a realtime flag. No public ABI or SDK record changes.

## Verification and lead handoff

Exact commands, results, sanitizer limitations and negative controls are in
`build/codex/fx-idle43-report.md`. The changed regressions are part of the
existing process, audio, filesystem, display-driver and self-test host suites.

The filesystem suite passed **79 groups, zero failures**, including the
5,349-check storage integration and 93 translation units compiled with the
exact i686 kernel flags. The process suite passed 4,101,110 checks under
UBSan, the audio production fixture passed 58,953,171 under UBSan, and the
self-test, desktop loop, generic presenter and Savage family regressions
passed. Default LeakSanitizer cannot complete under this sandbox's ptrace
restriction; it was not disabled in scripts that enable it.

An extra ABI run found a baseline integration issue: the unchanged
`tests/host/abi_layout_test.c:9` and `:938` expect `DESK_V3_STYLES=3647`, while
the unchanged desktop protocol header defines 130623. The lead must reconcile
that existing oracle before requiring a green ABI section. fx-idle43 changes
no public ABI/SDK header or wire record.

The lead must build and qualify the integrated image, then inspect:

1. The unattended `system.idle` window against all original limits; record
   its image hash and idle/device/IRQ/normal shares, switches, log bytes and
   writes. Also capture a quiet period after closing DOS and Windows games.
2. `display.2d_engine` plus its `wait_ms` detail and actual presenter counters;
   move/resize/repaint windows and verify native use with no new quarantine.
3. Audio after long silence (first sound, MIDI, DOS audio and capture), plus
   playback under full-screen load. Verify no delayed first sound or underrun.
4. Dirty writeback, removable-media census, boot-log sync, clock changes,
   shutdown and resume. A clock step must wake realtime condition waiters
   without changing monotonic wait deadlines.

No QEMU, systemd scope, canonical image build, commit or diary edit belongs
to this implementation handoff. There is no new panic path or vendored code.
