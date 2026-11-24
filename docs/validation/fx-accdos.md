# fx-accdos: acc-t23 DOS game cases on the integration build (2026-11-24)

Host analysis and fix on `wt/accdos` (base `19f156f86`). Evidence: the lead's
acc-t23 runs on image `6c026c17` (build `03d38f770`, dirty), read in place under
`CiukiOS-wt-beta-img53L/build/test-runs/acc-t23/`. Host tests do not qualify an
image; the lead owns the QEMU reruns listed in section 5.

## 1. What the play step waits for

`scripts/test/acceptance.py` (`Session._advance`, phase `screen` of step
`play`) finishes only when both hold:

- `dos_output.Capture.ready()`: 20 s of the QEMU `wav` audiodev FIFO (AC97
  sink, 48 kHz S16 stereo) since the step began;
- `dos_output.window_ready()`: for every required path (`sink`, plus `pcm`
  and/or `opl` from the title's `audio`), `assess()` of the `[dos-output]`
  rows in the play window measures at least 20 s of frames, which needs at
  least three snapshots, and the last snapshot is at most 3 s older than now.

At the step deadline (`PLAY_TIMEOUT` 300 s) it fails with "timeout waiting for
20 seconds of sink capture/publications and fresh final snapshots".

## 2. What was missing in each run

| Run | Case | Play window from line | `[dos-output]` sink rows (all) | in window | frames between rows | `[dosvm] perf` rows | Result |
| --- | --- | ---: | --- | ---: | --- | ---: | --- |
| df52edc7 | acc-dos-doom | 1615 | 984, 1572, 1970, 2350 | 2 | 17.5, 60.0, 60.0 s | 13 | play timeout |
| a27fa742 | acc-dos-quake | 1804 | 991, 1340, 1870, 2263 | 2 | 0.0, 50.0, 60.0 s | 13 | play timeout |
| 5c1de520 | acc-dos-rott | 1732 | 972, 1540, 1972, 2359 | 2 | 11.2, 60.0, 60.0 s | 13 | play timeout |
| dd5a09cb | acc-dos-wolf3d | 1468 | 972, 1494, 1705, 2008 | 3 | 33.2, 60.0, 59.9 s | 13 | delivered-audio: pcm silent |

- The QEMU sink capture was complete in every run (doom: waveform `pass`,
  35 one-second windows with energy; the guest's OPL music is present).
- The guest published `[dos-output]` once per 60 s of output frames, about
  140 host seconds under `-icount shift=1,sleep=on`. Two snapshots fit in the
  300 s play window, so `window_ready()` never held.
- Wolf3D got three snapshots, but the PCM energy did not change between them
  (22006056599 at lines 1492, 1703 and 2006), so `assess()` reported `pcm:
  silent/low-energy channel 0/1`. The window's first snapshot (line 1492, 24
  lines after the step began at 263.0 s) is the baseline. Since two shots
  were fired during the step (Ctrl at 264.0 s, left button at 265.0 s) and
  the energy never moved, their sound was already counted in that baseline.
  With a snapshot a second, the baseline falls within about two host seconds
  of the step's start, as in the calibration runs that passed; the rerun
  confirms it (section 5 of the report).
- Each VM published 13 two-second `[dosvm] perf` rows: the first 10 windows
  (20 s) and then one a minute.
- The gameplay checkpoint regions still matched their calibrated hashes in all
  four runs (`gameplay_sha256 == expected_sha256`).

## 3. Cause

fx-t23logs round 2 (`e9f55b81a`, 2026-11-22, decision D2: the boot log must
cover the whole boot) throttled, outside "evidence collection"
(`rec_active()`: a selected run that has begun), the DOS VM's `[dos-output]`
snapshots to one a minute (`audio/vm_source.c` `audio_vm_output_poll`) and its
two-second `[dosvm] perf` rows to the first 10 windows and one a minute
(`vm/dosvm_perf.inc` `perf_serial_report`). Its comments and design text
assumed that "calibrations, the acceptance suite and the conformance battery
select a run". The acceptance suite does not:

- `scripts/test/run.py` (`normal=(... or accept)`): an acceptance case is a
  normal boot, with no fw_cfg request (`request=None; source='none'`), as on a
  physical PC;
- every failing serial log has `Ciuki VMM F0 scaffold ready (no test
  request).` and no `CIUKI_TEST` record, so `rec_active()` stayed false.

The throttle applied to every sink, the serial wire included, while D2's
purpose was the disk boot log. The last recorded passes predate it:
acc-dos-doom on img53 (dev diary 2026-11-15-01) and acc-dos-quake, acc-dos-duke3d
on img55 (`47aafe067`, dev diary 2026-11-17-01); the run history holds no DOS
gameplay acceptance run between `e9f55b81a` and tonight. Tonight's merges
(fx-descent2, fx-mmfm, fx-redsd, fx-picfreeze, fx-gldemo2, SR31/SR08) are not
needed to explain these four failures: the audio path produced and delivered
sound in all of them.

## 4. Fix

- `core/output.c`: `klog_wire()`, a periodic record for the serial wire and
  the console only (no boot-log ring, so no network-log copy, no black box, no
  ledger hook), with `klog_periodic`'s droppable UART admission.
- `audio/vm_source.c`: `[dos-output]` a second on the wire always. The
  snapshot also goes to the boot log when `rec_active()` or when the slot's
  one-minute boot-log deadline (`proof_disk`) has passed (the first snapshot
  of a VM included); otherwise it goes through `klog_wire`.
- `vm/dosvm_perf.inc`: every two-second window reaches the wire;
  `perf_periodic(..., disk)` uses `klog_periodic` for the D2 windows (first 10,
  then one in 30) and `klog_wire` for the others.
- The boot log, its network copy and the black box keep the D2 cadence
  exactly. Design text: `docs/design/boot-log-publication.md`, amendment
  fx-accdos; corrected comment in `vm/dosvm_internal.h`.
- Runner: on a play-step timeout the reason now names the capture state and,
  for every required path, the window's snapshot count, widest gap and last
  age (`dos_output.window_notes`). Doom's run would have read "sink: 2
  snapshots, widest gap ~140 s".

## 5. acc-dos-games (duke3d, war2): a separate cause, decision needed

Run `ac708a36`: doom, wolf3d and quake pass; war2 fails and duke3d fails after it.

- Since fx-dosfsmode (2026-11-14) the Games entries start with usage Full, so
  War2 enters full screen at the DOS prompt (mode 3, line 2122). The case's
  Alt+Enter, 8 s later, lands while War2 initialises VESA: War2 sets mode 101h
  in full screen (lines 2202-2208), the hotkey returns to the window (2215),
  and War2's next VESA call in the window re-enters full screen through
  `vbe_bios` (`vm/dosvm_vga_vbe.c`: "VESA discovery is itself a request for
  the real adapter", fx-dosvideo `a7df6bae6`, 2026-11-16): line 2219
  `fullscreen_request ... mode=257`, 2279 `fullscreen=1 ... mode=257`. No
  dosbox record (`fullscreen auto`, toolbar or menu) and no second Alt+Enter
  precede it.
- War2 then stays full screen: `war2-graphics` waits 900 s for a windowed
  `[dosvm-window] video ... text=0` that cannot come; Alt+F4 goes to the
  full-screen program (no end-task dialog); the cleanup comes only after the
  next case's keys (line 5488). `duke3d-launch`'s keys went to War2, so
  `duke3d-vm` timed out: a consequence of war2.
- Windows 95/98 behave the same way: KB Q135176 (MS-DOS-Based Program Does
  Not Detect VESA Graphics) says that, for a VESA query from a windowed
  session, "the MS-DOS session must be converted to full-screen so that the
  BIOS can inspect the video hardware", and that some programs "are switched
  to full screen at the time of the query". The kernel's re-entry is the
  Windows model. The case's windowed SVGA expectation for War2 dates from
  fx-acc-round4 (2026-10-29), before fx-dosvideo, so it is stale.
- Independently, the D2 throttle also starved this case's `*-graphics`
  (three perf rows) and `*-window` (two perf rows in 90 s) steps after a VM's
  first 20 s; doom, wolf3d and quake passed because their sequences fit in
  those 20 s. Section 4 fixes that part.

Decision for the lead (case design; no product change proposed): either
expect War2's VESA re-entry after the return (wait for `[dosvm] fullscreen=1
vm=<<war2_vm>> ... mode=` with a VBE mode after `war2-fs-auto-return`, then
Alt+Enter again before Alt+F4), or drop the windowed-graphics steps for War2.
Not changed here.

## 6. Research

- Microsoft KB Q135176, "MS-DOS-Based Program Does Not Detect VESA Graphics"
  (Windows 95): https://techshelps.github.io/MSDN/KB/Source/win95x/q135176.htm
- Windows 98 Resource Kit, chapter 25 (`build/rskt/wrkc25_3.htm`): games that
  use graphics modes run full screen; Alt+Enter, or Usage Full-screen on the
  Screen tab.
- The cadence and sink analysis needs no external source beyond the
  repository (`acceptance.py`, `dos_output.py`, `run.py`, `output.c`).

## 7. Host tests

See `build/codex/accdos-report.md` for the exact commands and exit codes.

- `tests/host/dosvm_output_serial_test.c` (`tests/host/dos/run_dosproof_serial.sh`):
  production clock, worker, logger and UART. A quiet boot gets five wire
  snapshots per path in 5 s and one boot-log copy; 125 s give 1,500 wire
  snapshots (one a second per path and VM) and 36 boot-log/black-box copies
  (seconds 1, 61, 121). With the pre-fix `vm_source.c` it fails at line 123
  (`transport.accepted == records`).
- `tests/host/dosvm_perf_irq_test.c`: 61 windows outside a selected run, 49 on
  the wire only and 12 also in the boot log, none lost.
- `tests/host/serial_record_test.c`: `klog_wire` reaches the UART, not the
  boot-log ring or the black box, and is dropped on a full periodic queue.
- `tests/host/dosvm_dosproof_test.inc` (in `dosvm_test`): DOSPROOF quiet boot,
  `[dos-output]` a second on the wire for 125 s, boot-log copies at s 1, 61
  and 121, every one in a selected run.
- `tests/host/test_dosproof.py`: the minute cadence times out and names the
  gap ("2 snapshots, widest gap 140.0 s").

## 8. Round 2 (lead decisions of 2026-11-24 02:20)

### 8.1 acc-dos-games: War2's VESA re-entry (decision 2a)

`tests/suites/acc-t23.json` (the `acc-dos-games` case is hand-written, not
generated by `scripts/test/dos_games.py`) gains two War2 steps between
`war2-fs-auto-return` and the windowed steps:

- `war2-vesa-reentry` (requires `war2-fs-auto-return`, `since: boot`,
  timeout 600 s, settle 8 s). It waits for War2's return
  (`[dosvm] fullscreen=0 vm=<<war2_vm>> generation=<<war2_gen>> result=0 `)
  and then for the next `[dosvm] fullscreen=1` entry of the same VM and
  generation. Then it takes the `war2-fullscreen-vesa` screendump and sends
  Alt+Enter. It fails on:
  - a `fullscreen_refused` or `fullscreen_transport_fault` record;
  - a DOS Box `screen usage` record with a usage other than `window`. Only
    an Alt+Enter changes the remembered usage, so this rules out the hotkey
    path;
  - the VM stopping, or a launch error.
- `war2-vesa-return` (requires `war2-vesa-reentry`, timeout 120 s). It waits
  for `fullscreen=0 ... result=0 ... cause=hotkey`, so the user's Alt+Enter
  is what brings the game back to its window.

`war2-graphics`, the hotkey round trip (`war2-fs-request`, `war2-fs-enter`,
`war2-fs-return`), `war2-window` and `war2-close` are unchanged. Only the
note of `war2-graphics` names the new path.

Why `since: boot`: in run `ac708a36` the re-entry (line 2279) comes before
the DOS Box's usage record (2308), and that record is what ends
`war2-fs-auto-return`. The runner's cursor is past the entry when the step
starts. Its first wait anchors the window at War2's own return.

Why the entry's mode is not restricted to a VBE number: the entry record
prints the VM's mode at entry, which is `vbe_mode`, or the BIOS mode when
`vbe_mode` is 0 (`vm/dosvm_fullscreen.c`). INT 10h AH=00h clears `vbe_mode`
(`vm/dosvm_vga.c:629`). If the Alt+Enter lands during War2's mode-13h intro,
the 4F02h that triggers the re-entry (`vm/dosvm_vga_vbe.c:442-451`) runs
while `vbe_mode` is still 0, so the record reads `mode=19`. In `ac708a36`,
War2 had already set 101h, so it read `mode=257`. The re-entry is identified
by its order instead: after the return, with no Alt+Enter.

Run `ac708a36` (lines 2279 onward) also shows how often War2 sets modes on
its own in full screen. It switches between 13h and 101h every few guest
minutes: 101h around guest seconds 151, 505 and 684. The 600 s timeout
covers the latest re-entry.

Research: Microsoft KB Q135176, "MS-DOS-Based Program Does Not Detect VESA
Graphics" (Windows 95), https://techshelps.github.io/MSDN/KB/Source/win95x/q135176.htm:
a VESA query from a windowed session converts the session to full screen.
Windows 98 Resource Kit, chapter 25 (`build/rskt/wrkc25_3.htm`): "If you run
a game that uses graphics modes, and Windows 98 fails to run it in a full
screen, press ALT+ENTER."

Host tests (`tests/host/test_acceptance.py`, `War2VesaReentryTests`). Each
one runs the case's own War2 steps (`war2-vm` to `war2-close`) through the
runner's `Session`. The records are in the order of `ac708a36`:

- the steps are declared, with their order and requirements;
- the re-entry at once, before the usage record, as in `ac708a36`: every
  War2 step passes up to `war2-close`, and the keys sent are four Alt+Enter, then
  Alt+F4;
- a later re-entry from the 13h intro (`mode=19`, 300 s later) also passes;
- an Alt+Enter re-entry (usage changes to `graphics`) fails
  `war2-vesa-reentry`;
- the previous case reproduces the `ac708a36` failure: `war2-graphics` times
  out after 900 s waiting for the windowed `[dosvm-window] video` record.

### 8.2 compositor.c stderr record

`apps/desktop/compositor.c` `frame_outcome` wrote the `present-recover`
record with `fputs(line,stderr)`. `recover_line` formats that buffer with
its own newline. The fx-acc1 rule (`RecordFormatTests.
test_desktop_console_records_are_single_lines`) allows only `fprintf`
records whose literal ends in `\n`, so the call is now
`fprintf(stderr,"%.*s\n",(int)strcspn(line,"\n"),line)`. That is one line,
cut at its first newline, and one newline. `desktop.c:5636`, which writes
the watchdog's buffer with one `write()`, already met the rule and is
unchanged. The record's text is unchanged
(`tests/host/desktop/test_desktop.py` still finds `present-recover error=9
display=0 output=9 action=recreated`).
