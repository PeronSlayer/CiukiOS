# fx-b2acc: acceptance cases that passed on candidate B and failed on B2

Directive: `docs/directives/fx-b2acc.md`. Host evidence only: no QEMU run,
image or hardware result is claimed here. The failing runs are the lead's
`acc-t23` and `acc-installers` runs of 2026-11-27 on image `fa01b1c5…`
(commit `a83ff0a58`, candidate B2), profile `qemu-t23`, 16 host CPUs at load
12-16 with the guests at 0.27-0.81 of the host's time. Candidate B is commit
`785bdf3ce`. The cases to run again are listed at the end.

## Round 2: staging reconciliation and lead decisions

Research checked on 2026-11-27 before implementation:

- [Linux e100 source](https://raw.githubusercontent.com/torvalds/linux/master/drivers/net/ethernet/intel/e100.c),
  `e100_get_defaults`: RFD minimum 16, maximum 256, default 256;
  `e100_set_ringparam` clamps to those limits. These are fields of
  `param_range rfds`, not upstream macros named `E100_DEFAULT_RFDS`.
  The Ciuki driver has eight 2048-byte RFD slots and six DMA pages.
  Apply the lead's decision: 256 slots, setup after the receive area,
  TX one page after setup, 130 DMA pages (532480 bytes), with static
  layout checks. Keep the existing descriptor format and CU protocol.
- [Microsoft, Dialog Box Programming Considerations](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations#dialog-box-keyboard-interface):
  Enter sends the default button's control ID (or IDOK) to the dialog.
  `u32_dialog_log` records visible button ID bits; IDCANCEL is bit 2.
  Jazz2's pending extraction UI records have `buttons=00000004`.
  Apply the lead's decision: both wizard drivers withhold Enter on a
  matching pending Cancel-only dialog even when its picture is still.
  Win32 HWND and desktop window ID belong to different namespaces;
  correlate process and caption using the desktop's diagnostic token.
- Keep both staging's scaled small_backoff and this lane's new-picture
  detection. A small change to a new picture resets the scaled waiting
  interval; repeated caret pictures still permit the backoff rule.
- The accepted type-ahead capacity is already 128 key presses plus their
  releases (256 events); retain its dropped count and existing overflow
  test. No capacity change or public ABI change is required in Round 2.

Round 2 host verification (all suites sequential at nice 19, with the
owner-authorized sandbox setting `ASAN_OPTIONS=detect_leaks=0`): DOS VM
24 groups/0 failed; network 7382212 checks; process 4101764 checks;
desktop v3 5 tests, mailbox 1 test, input attachments 2 tests, launch 2 tests;
ABI 5199 checks plus command/opcode uniqueness; wizard 35 tests. The API
reference was regenerated. The full acceptance host run executed 188 tests:
185 passed, one pre-existing skip, two socket-creation errors (EPERM in this
sandbox), no assertion failures. LeakSanitizer, H1 execution, and the optional
ABI i386 runtime probe have no sandbox execution evidence. The e100 unit
compiles with production i686 flags. Exact commands, logs, baseline failures
and lead reruns are in `build/codex/b2acc-report.md`; no QEMU/hardware result
is claimed. Native-layout classification has zero unclassified/stale hits,
and the regenerated log schema passes its currentness check.
The staging browser's new default-cache consumer is classified `move` to
CACHE folder ID 20: it currently appends Temporary Internet Files below
Roaming/NetSurf (folder ID 16). Classification coverage does not assert that
this separate native-layout migration is implemented; no cache path was
changed by fx-b2acc.

## Summary

| Case | Cause | Merged change responsible | Fixed in |
| --- | --- | --- | --- |
| acc-uninstall-dos | the FreeDOS kernel's F5/F8 check takes a key typed while the DOS Box boots | none (a race of the recipe's 5 host seconds against the guest's rate) | kernel: DOS VM type-ahead |
| acc-dos-rott | the desktop repaints the whole screen every turn while an idle-priority thread holds an icon cache | none (fx-deskspin's idle rescan, present in B) | desktop: icon repaint waits for the cache, the owner is lent the normal priority |
| acc-uninstall-win32 | the uninstaller's copy is refused the foreground once its creator has ended | none (the step was not reached on B) | kernel: creators kept per process; desktop: foreground chain uses them |
| beta-download-chunked, -large | the test listener closes a connection after 5 host seconds without room to write | none (no change on the network path) | runner fixture: hang guard in guest time, relay no longer spins |
| acc-installer-vendor-jazz2 | the runner pressed Enter on the extraction dialog (its only button is Cancel) | fx-endsession round 2 changed what the wizard driver presses on; the rule itself is older | runner: a growing progress bar is not an idle page |
| acc-dos-wacky, -raptor, -hocus | recipes wait in host seconds (the guest-clock class) | none | nothing here: fx-guestclock |

## acc-uninstall-dos (run 97a28eb9)

The step waits for the VM, then 5 host seconds, then types `MD C:\GAME`. The
guest ran at 0.26 of the host's time in that window: the keys arrived 0.6
guest seconds after `[dosvm-window] video`, before `[dosvm] DFV2 IFS active`
(CONFIG.SYS still being read). The shell then looked for `D.COM`
(`[dosvm] ifs-fail fn=7160 err=-2 name=D.COM`): the first key was gone.

FreeDOS kernel (`third_party/freedos/kernel-master/kernel/config.c`, the
same code in the 2043 release): `SkipLine()` calls
`GetBiosKey(InitKernelConfig.SkipConfigSeconds)` on the first CONFIG.SYS
line; `SkipConfigSeconds` is 2 (`kernel/kernel.asm`); `GetBiosKey` asks
INT 16h AH=01h until the time is over and fetches a waiting key with AH=00h;
`SkipLine` keeps it only when it is F5 (3F00h) or F8 (4200h).

Windows 98: "Each MS-DOS-based application runs in its own VM" (Windows 98
Resource Kit, chapter 28, Virtual Machine Manager, `build/rskt/wrkc28_4.htm`).
DOS is already loaded there and the window opens at COMMAND.COM, so no boot
stage reads the keyboard before the prompt.

Decision: key events of a VM that boots its DOS wait in a type-ahead queue
(256 events, half kept for breaks) from `dosvm_boot` until the guest reports
`DOSREADY` or something blocks for keyboard input before that (INT 16h
00h/10h, DOS character input: a question the boot asks). F5 and F8 pressed
with nothing waiting go straight through. One record per VM that held keys:
`[dosvm] type-ahead vm= gen= events= waiting= dropped= held_ms= ready=`.
The BIOS buffer keeps its 15 keys.

Host test `tests/host/dosvm_typeahead_test.inc` (group `--dosvm-keyboard`):
the kernel's boot check is modeled at its two BIOS calls. Before: it takes
`324d` (the M). After: nothing; `M`, `D` are in the BIOS buffer after
DOSREADY.

## acc-dos-rott (run f5f4d70d)

`[desktop] turn-cost … turns=12 busy_ms=2093 render=1967ms/12 … frames=12
scene_px=9437184` for the whole 240 s; `[cpu] top=desktop#42:888k…`;
`[hungtask] wait dosbox#79 … holder=desktop#42/channel depend_ms=13485`. The
second shortcut scan ran at the idle priority (`links-scan n=2 … prio=-15`);
no `links-scan n=3` record follows and the shortcut worker is in no `[cpu]`
task list after it.

`apps/desktop/desktop.c desktop_mailbox_retries` paid an icon lookup that a
cache had refused (its lock was held) on the next turn: drop the render
cache, damage the whole screen. The lock's owner was the shortcut worker in
an idle-priority rescan, preempted inside the file icon cache. The kernel's
100 ms starvation dispatch serves only the normal and interactive classes
(`src/kernel/core/task.c starvation_eligible`), so the owner never ran again
and each repaint was refused again.

Microsoft Learn, Priority Inversion
(<https://learn.microsoft.com/en-us/windows/win32/procthread/priority-inversion>,
read 2026-11-27): "if a low-priority thread acquires a critical section and a
higher-priority thread is blocked waiting for the critical section, the
priority of the owner is raised to the maximum priority of the waiter until
it releases the resource".

Decision: the repaint waits until both icon caches can be had; while it
waits the shortcut worker is lent the normal priority (its scan gives it
back); the wait is asked again at a doubling interval (20 ms to 1 s) after
eight fast turns, and two repaints are never closer than that interval.

Host test `tests/host/desktop/mailbox_latency_test.h` (cases `icons`,
`fileicons`): turns that repaint the whole screen while the owner holds the
lock. Before: 148 of 149 and 138 of 139. After: 0, one repaint after the
release.

The same repaint loop is not what slowed the downloads (see below).

## acc-uninstall-win32 (run 4588e9d9)

`[desktop] foreground refused pid=16 window=6 why=activate foreground=13
input=13 lock=0`. Control Panel (13) ran the UninstallString through its
launch helper (14); `uninstall.exe` (15, NSIS) started its copy `Au_.exe`
(16) and ended (`[win32] exit pid=15`), and the helper with it. The copy's
`ppid` then named the supervisor; the desktop's chain was empty and its
orphan rule requires that the program of the last press has ended (Control
Panel had not). The confirmation stayed behind Control Panel, the runner's
wizard (keys only to a focused window of the copy) pressed nothing, and
Control Panel's bounded wait ended with `result=-11`.

Microsoft Learn, SetForegroundWindow
(<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow>,
read 2026-11-27), among the conditions: "The calling process was started by
the foreground process." AllowSetForegroundWindow
(<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-allowsetforegroundwindow>):
the right is lost "the next time that either the user generates input,
unless the input is directed at that process". The documentation does not
describe a chain through a process that has ended; the desktop already
walked the live parent chain (fx-xprocwin round 2) on the reading that the
right is given when a process is created. This change keeps that reading
when a creator ends.

Decision: the kernel keeps, per process, the processes that created it as
they were at its creation (four levels) and lists them with call 70,
`edx` = 2 (`CIUKI_PROC_LIST_CREATORS`, `struct ciuki_proc_creator_record`,
112 bytes; `docs/design/execution-abi.md`). The desktop's chain of an orphan
continues through them (`apps/desktop/fg_chain.h`); the rule that reads the
chain is unchanged (an ancestor is the foreground process, the process of
the last press, or holds a launch grant). No new syscall or message number.

Host tests: `tests/host/proc/proc_test.c` (ancestry listed, kept after the
creators ended); `tests/host/desktop/v3_test.c` (the run's process table:
refused with the list of a kernel before the fix, admitted with the creator
list; an unrelated orphan and input aimed at another program are refused).

## beta-download-chunked and -large (runs fed1324f, 0ae74786)

NetSurf: `fetch … stage=error code=200 errno=104 … bytes=7589888 ms=22139`
and `… bytes=7892992 ms=16011`. `fixture.log`: `status 200`, `bytes`
7585792 and 7892992 of 33554432. QEMU: `Slirp: Failed to send packet` 7 and
9 times (no other case has any).

- The guests received a steady 370 KiB/s (chunked) and 550 KiB/s (large) of
  their own time in every two-second statistics window up to the error;
  nothing in the guest stalled. In host time that was about 130 and 230
  KiB/s (guests at 0.36 and 0.42).
- `scripts/test/https_fixture.py` set a 5 second timeout on every accepted
  connection; a write that finds no room for 5 host seconds raises, the
  handler swallows it and closes the connection in mid-body. That is the
  only path by which the listener records fewer bytes than the route's size.
- A host model of the listener and its relay with a reader throttled to a
  steady 124 and 207 kB/s did not lose the connection in 110 s (13.6 and
  22.7 MB received): a slow guest alone does not trip the limit. A stall of
  5 host seconds does; with the guest's clock driven by executed
  instructions (`-icount`), a host that keeps QEMU waiting leaves no gap in
  guest time. Which host event stalled each run was not determined.
- `git diff 785bdf3ce..a83ff0a58` touches nothing under `src/kernel/net`,
  `src/kernel/drivers/net*` or the TLS and fetch code; only
  `sdk/netsurf/port/chrome.c` and `surface.c` (fx-dlcancel, dialogs).
- `links-scan n=1 … icons_ms=22985` (17900 in the other run): in every other
  run of this image the first scan's icon phase takes 5.0-5.3 s; here the
  worker got 6-9% of a saturated CPU (`[cpu] top=netsurf#38:44%,
  desktop#33:19%, …`). It is a consequence of the load, and it took too
  little CPU to be its cause.
- The relay busy-waited on a full output (its stdout is the non-blocking
  socket of its stdin): one host CPU per connection for the whole transfer.

Decision: the fixture, not the guest. The listener's limit is a hang guard
of 5 guest seconds at the slowest guest rate the runner admits
(`guest_time.GUEST_RATE_MIN`, 0.1): 50 host seconds; the acceptance budgets
that judge the transfer are unchanged. The relay waits for room.

Not changed, for the lead's decision: the e100 driver's receive ring has 8
descriptors (`src/kernel/drivers/net_e100.c E100_RX`) against a 65535-byte
TCP window (44 frames); QEMU's message says the emulated controller refused
frames. No stall is visible in guest time from it in these runs.

Host tests `tests/host/test_browser_download.py`: a reader that stops for
6.5 s with the listener's buffers full receives the whole body (before:
1839104 of 33554432 bytes); the relay uses under 1 s of CPU in 3 s of
waiting (before: 3.05 s).

## acc-installer-vendor-jazz2 (run 2f22281a, acc-installers)

Investigated from the serial log and `result.json`; the Win32 dialog code
(`sdk/win32/user32/dialog.c`) has no change between B and B2.

- The five Enters on the wizard's pages were right; the property sheet
  closed after Finish.
- The extraction dialog (`[win32] ui pid=12 … api=CreateDialog
  title="Estrazione di Jazz Jackrabbit 2 " … buttons=00000004`) has one
  button, Cancel, which holds the focus and is the default.
- The runner pressed Enter on it at t=234.168 (`rule: small`, `idle: 0.0`):
  the focus record had stayed for 12 host seconds and only small regions
  (the progress bar) had changed. The installer asked "Sei sicuro di voler
  uscire…?" (Yes/No), the next Enter answered Yes, it rolled back and ended
  with code 8 ("…cancellata dall'utente").
- Enter on the default push button is Windows' behaviour (Microsoft Learn,
  Dialog Box Keyboard Interface): the product did what Windows does.
- B escaped the same rule: large changes kept arriving during its
  extraction. fx-endsession round 2 (merge `cf1d232a7`) changed the wizard
  driver so that keys go to the installer's processes only; on B it pressed
  Enter on the Welcome window and closed it, on B2 Welcome stayed open. Why
  that removed the large changes was not determined (B kept no frames).

Decision: in `scripts/test/acceptance.py` the rule `small` (meant for a
blinking caret) no longer fires while small changes show pictures not seen
since the last large change; a caret returns to a picture already shown, a
growing bar never does. Rule `still` is unchanged.

Remaining hazard, not changed: rule `still` presses Enter when a dialog
whose only button is Cancel shows nothing new for `idle` seconds (a long
file copy with a stopped bar). The `[win32] ui … buttons=00000004` record
identifies such a dialog.

Host test `tests/host/test_acceptance.py
test_wizard_does_not_press_while_a_progress_bar_grows`. Before: `['ret']`
after 12 s. After: nothing while the bar grows; `still` once it has ended; a
caret that blinks afterwards is still answered by `small`.

## acc-dos-wacky, acc-dos-raptor, acc-dos-hocus (runs 75a5d6bc, 36e76ebf, 2bc14fb1)

Guests at 0.31, 0.33 and 0.27 of the host's time; every recipe waits in host
seconds.

- Hocus Pocus: the failure frame is level 1 with the first hint box open;
  the recipe's six Enters were spent earlier in the timeline.
- Wacky Wheels: the gameplay frame is the track overview ("BRONZE WHEELS"),
  one screen before the reviewed checkpoint.
- Raptor: gameplay, sound and play passed; the quit sequence ended on the
  pilot screen ("CHANGE ID PICTURE"), the game never exited and `returned`
  timed out; `dpmi-host` fails only because no exit was recorded.

In all three: no `[dosvm] kbd … drops=` other than 0, no VM stop or fault, no
hung task, no whole-screen repaint loop, and the type-ahead above does not
apply (the keys come after DOSREADY). Nothing beyond the guest-clock class
was found; fx-guestclock is the fix.

## Cases to run again (lead)

On an image built from this tree, profile `qemu-t23`, one QEMU at a time:

- `acc-t23`: `acc-uninstall-dos`, `acc-dos-rott`, `acc-uninstall-win32`,
  `beta-download-chunked`, `beta-download-large`.
- `acc-installers`: `acc-installer-vendor-jazz2`.
- After fx-guestclock: `acc-dos-wacky`, `acc-dos-raptor`, `acc-dos-hocus`.
