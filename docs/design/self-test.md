# Unattended self-test boot (fx-selftest)

- **Directive:** [`docs/directives/fx-selftest.md`](../directives/fx-selftest.md); owner decision
  2026-10-27 (AGENTS.md, Testing): the T23 trial starts with one unattended self-test boot whose
  report covers the hardware-only paths; manual trials then judge smoothness and quality only.
- **Base:** the F1-28 unattended sweep ([test architecture](test-architecture.md), "F1-28"),
  the H page ([hardware check](hardware-check.md)), the loader menu ([boot](../boot.md)) and the
  G14 Startup menu ([startup recovery](startup-recovery.md) 2.2).
- **Code:** `src/kernel/probes/selftest.c` (run, log file, stall watchdog, desktop row),
  `src/kernel/core/selftest_model.c` (sequencing, bounds and report format, shared with the host
  tests), `src/kernel/core/selftest_checks.c` (check table), `src/kernel/vm/dosvm_selftest.c`
  (DOS full screen), `src/probes/dos/fs_test.asm` (`FSTEST.COM`), `apps/desktop/desktop.c`
  (notice, DOS box launch and the Registry Checker backup answer), `scripts/test/selftest_report.py`
  (parser); sec-user-06: `src/kernel/lib/pbkdf2.c` (the account service's KDF), the figure
  hand-off in `src/kernel/core/syscall.c`, the attention entry `input_selftest_attention` in
  `src/kernel/drivers/i8042.c` and LOGON's one automatic menu return
  (`apps/logon/coordinator.c`); fx-selftest2 ([directive](../directives/fx-selftest2.md),
  [validation](../validation/fx-selftest2.md)): `apps/desktop/selftest_frames.c` (the desktop's
  display scripts), `fbdev_selftest` (`drivers/fbdev.c`), `display_present_selftest`
  (`core/display_present.c`), `cpu_totals_snapshot` (`core/cpustat.c`) and the Savage
  `display_driver.evidence` hook (`drivers/video/s3savage/savage2d.c`).

## 1. Entry

One self-test boot is chosen at the loader, never configured:

- **`T`** in the loader's three-second menu (keyboard or COM1, either case), beside N, S, L, H
  and P. The serial log records `L:SELFTEST=1`, then `L:SELECT_SOURCE=menu`.
- **Startup menu choice 9**, `Self-test (unattended, about 5 minutes)` (Ctrl or F8 during the
  three-second window, then 9 and Enter). The serial log records `L:STARTUP=9`.

Both set boot flag `CBI_F_SELF_TEST` (bit 23, the last free bit before the skipped-class bits
24–31). Like H, the choice replaces a `BOOT.CFG` test request; a positive safe-mode source stays
(its absent drivers then report SKIP). The console stays verbose (`cbi_quiet_console`), so the
boot log is on screen until the desktop starts.

There is deliberately **no `BOOT.CFG` token**. `BOOT.CFG` is persistent: a token would repeat the
run at every start until someone edits the file, and editing it is the settings change the run
must not make. The owner's decision asks for one self-test boot; a menu choice is exactly one
boot, needs no file, and leaves a normal boot unchanged (the image ships with the run available
and off). It also adds no entry to the loader's `BOOT.CFG` table, whose unknown tokens stop the
loader with `L:SELECT_ERROR`.

## 2. Sequence

- **Phase 1**, in `probes_main` after `drivers_init` and before `supervisor_bootstrap`: no
  process holds the display yet, so `display_check_begin` (the H page's mode transaction) admits a
  self-test boot. The 2D engine activation (`fbdev_accel_schedule`) is deferred exactly as on the H
  page and scheduled at the end of phase 1, so the mode sets never race the engine bring-up.
- **Phase 2**, after the desktop has been started, the ledger reconciled and `power_discover`
  logged the ACPI soft-off facts. It runs in the same kernel task while the desktop runs.
- The run id is eight hex digits from the TSC; the serial records use it (`rec_set_run`).
- Before every check `SELFTEST.LOG` is rewritten with a trailing `RUNNING <id>` line, after it
  without; a machine that hangs inside a check therefore leaves the name of that check as the
  file's last line.
- **Stall watchdog:** a kernel task looks once a second. When a check exceeds its bound by 30 s it
  appends `STALLED <id> ms=<n>`, emits `check=<id> status=stalled`, sets the desktop notice to
  `Self-test stalled in <id>` and, without a desktop, pins the full-screen summary.
- **End:** the summary lines, the Details section and `LOG writes=<n> error=<e>`; the desktop
  shows `Self-test complete: N passed, M failed, K skipped`. When the desktop never started
  (`desktop.start` failed) the console pins a full-screen summary with one line per check instead.

### Desktop protocol

During a T boot only, the device inventory carries row `0x7F000` (driver `selftest`, class
system, first row after the CPU) whose reason is `running`, `launch-dosbox` or the final notice;
its generation changes with every new reason. The desktop polls it twice a second (only when boot
flag bit 23 is set) and:

- on `launch-dosbox` starts `/Programs/dosbox` once per generation through the Programs-menu path;
- on `registry-backup` (sec-user-06) makes one synchronous Registry Checker backup through the
  SYSTEM registry broker (`rc_backup`, comment `Self-test`) and answers on its debug log with
  `[selftest] registry_backup backup_ms=<n> result=<errno> bytes=<n> files=<n>`; the kernel
  (`core/syscall.c` `sys_debug_write`) hands such a line to `selftest_submit` only during a T boot
  and only from the desktop process (`supervisor_desktop_pid`);
- fx-selftest2: on `accel-state` draws two full-screen damage frames (each frame re-queries the
  engine and relearns the VRAM cache rows) and answers
  `[selftest] desktop_accel caps=<n> vram_rows=<n> pointer=hw|sw|hiding shown=<0|1> accel=<0|1>
  frames=<n> complete=<0|1>`; on `frame-test` draws four full-screen damage frames, then moves
  the topmost ordinary window (the self-test's DOS box) 24 pixels a frame for 16 frames across
  the wider free side and back where it was, and answers `[selftest] desktop_frames full=<n>
  full_composite_us= full_present_us= move=<n> move_composite_us= move_present_us= move_copies=
  move_bytes= window=<w>x<h>|none step=<dx> complete=<0|1>` (per-frame means of the compositor's
  own `desk_frame_stats` deltas; a script ends incomplete after 10 s). Both answers use the same
  hand-off as `registry_backup` (`selftest_request_figure` forgets the previous answer);
- on `Self-test complete: ...` or `Self-test stalled in ...` shows one dialog titled
  `CiukiOS self-test` naming `C:\SYSTEM\LOGS\SELFTEST.LOG` (information icon when nothing failed,
  warning otherwise).

### Installed systems with a password (fx-isoselftest3)

The tester logs on through the ordinary trusted Welcome screen. Waiting for that
logon is separate from desktop startup: allow 600 s from the start of
`desktop.start` for LOGON to create the console session, then 90 s from the
kernel's session-creation timestamp for the desktop frame and display ownership.
Ten minutes lets a tester reach the keyboard and enter credentials, while a
forgotten logon still ends with a useful report. This is a CiukiOS diagnostic
policy, not a Windows logon timeout. A session created at the 600 s boundary is
accepted; one created later, or none, fails with `reason=no_logon`. A session
already created before the check uses no logon allowance and keeps its original
startup deadline. A trusted-screen frame alone cannot pass the check.

`ms` remains wall time, `logon_ms` is the part before session creation (capped
at 600000 on `no_logon`), `wait_ms` measures the observed desktop wait after
logon, and `session_ms` measures the subsequent wait for display ownership.
The total check bound is 690 s, including the 90 s startup budget; the model and
stall watchdog enforce that wall bound. Automatic logon follows the same path
without input or any extra delay. Neither self-test entry nor a timeout creates
credentials, changes automatic-logon eligibility or skips authentication.

Research: the Windows 98 Resource Kit chapter 18, **Logging on to Windows 98**
(`wrkc18_2.htm`, read-only extraction), describes the user/password prompt and
Family Logon's account list. Chapter 7, **How User Profiles Work**
(`wrkc07_3.htm`), associates profile selection with logon; its default-profile
cancellation is superseded by CiukiOS's security contract. Microsoft's
[Initializing Winlogon](https://learn.microsoft.com/en-us/windows/win32/secauthn/initializing-winlogon)
distinguishes the trusted authentication desktop from the application desktop
created after successful logon. CiukiOS keeps its existing LOGON-only
SESSION_CREATE authority ([security contract](user-security-contract.md)); only
read-only kernel timing is added. No Windows NT DOS/NTVDM behavior is involved.

## 3. Checks

Each check has a bound and returns PASS, FAIL or SKIP with its figures. The model fails a check
that returns after its bound (`deadline_exceeded=1 limit_ms=<bound>`, measured figures kept).
Every check skips with a reason when its device or subsystem is absent, so the same image runs on
every supported machine. The table is `selftest_phase1` and `selftest_phase2` in
`selftest_checks.c`; the bounds add up to 1319 s in the worst case (fx-selftest2 added 114 s, fx-gap61 `dos.mode` 5 s
and `network.adapters` 1 s; twenty-two minutes including the optional ten-minute logon wait is the documented ceiling), while the host T23 profile completes in about 53 s of
check time plus the real desktop, 3D and DOS start-up times.

| Check | Bound | What it observes | PASS / SKIP |
| --- | --- | --- | --- |
| `serial.uart` | 2 s | loader UART result (state, base, divisor), kernel probe result and FIFO, COM ports the COM driver admitted from the BIOS data area 0040:0000 (and PnP/PCI): `number:base:irq:origin:state` | PASS kernel UART qualified; SKIP no UART and no BDA port |
| `memory.start` | 2 s | free/total pages, zone free pages, heap pages/bytes/peak, ledger mismatches, refusals before the run | PASS ledger reconciles |
| `display.info` | 2 s | mode, geometry, VBE version, VRAM, mode count, EDID panel size (first detailed timing), bound driver and PCI id; Details: OEM strings and the loader's mode list | SKIP no framebuffer |
| `display.mode_640x480x8` | 12 s | BIOS VBE 4F02 set of the listed 640x480x8 linear mode (Warcraft II's resolution) through the H page transaction, 300 ms on the panel, restore of the desktop mode | PASS set, geometry and exact restore; SKIP not listed / is the desktop mode |
| `display.mode_640x480x32` | 12 s | the same for 640x480x32 | as above |
| `desktop.start` | 690 s | up to 600 s for console session creation (`logon_ms`), then 90 s from its creation for the desktop process, first full frame of the current mode generation and display ownership (`wait_ms`, `session`, `session_ms`) | FAIL `no_logon` after the logon bound; otherwise `no_desktop`, `no_frame` or `no_session` (then the full-screen summary) |
| `power.apm` | 25 s | APM discovery result: state, connected, version, flags, capabilities, units, last BIOS function and error, the last firmware-VM fault | PASS connected; SKIP no APM BIOS or ACPI owner |
| `power.acpi_s5` | 10 s | RSDP, the parsed `\_S5` soft-off data (PM1a/b control ports, SLP_TYPa/b, SMI command, ACPI enable, SCI, FADT flags), qualification state, AC/battery; read only, never enters S5 | PASS PM1a control known; SKIP no ACPI or policy |
| `power.thinkpad_ec` | 3 s | SMBIOS verdict, vendor, product, BIOS, EC poll interval, master volume in the EC | SKIP not a ThinkPad |
| `display.3d_qualification` | 60 s | the Savage background qualification, forced on a T boot (as `3d=probe`) and awaited: result, reason, marker, error, elapsed time, packets/triangles/copies, optional gates, heap and VRAM; Details: every phase with its duration and error. Not scheduled within 15 s (the 2D activation schedules it): FAIL `not_scheduled` with the 2D engine state | PASS qualified; SKIP not 5333:8c2e |
| `display.gl_draw` | 10 s | one 64x64 triangle through the production render3d service with a hardware-required context on the display worker, read back: stage, hardware, expected/actual centre pixel, time | PASS hardware and pixel exact; SKIP no 3D backend or not qualified |
| `display.2d_engine` | 3 s | 2D engine kind, ready, native use, quarantine, native/software operation counters (Details per operation) | PASS native engine used; SKIP no driver (also the software DIB engine when no native driver binds, as on QEMU's standard VGA) or disabled |
| `display.fs_640x480x8` | 20 s | the DOS full-screen display transaction without a guest for VBE 101h with the current policy (native provider or video BIOS with its 4F04 state): enter, 500 ms, leave, desktop repaint, exact desktop layout | SKIP no desktop, no logon session owning the display (`no_session`) or 101h not supported |
| `display.fs_320x200x8` | 20 s | the same for BIOS mode 13h | SKIP no desktop or no logon session |
| `display.vbe_state` | 1 s | VBE 4F04 state size (BX*64) against the 16 KiB state area, query/save/restore counts and results of the full-screen transactions above | PASS round trip; SKIP the firmware state was not used |
| `dos.window` | 90 s | the desktop starts `/Programs/dosbox` on request; the VM reaches the `C:\...>` prompt with input focus | SKIP no desktop |
| `dos.fullscreen_13h` | 25 s | types `\FSTEST.COM`; at its mode 13h stage enters full screen through `dosvm_fullscreen_enter` (Alt+Enter's path), holds 1 s, leaves; enter/leave/repaint times, provider, return to the window | SKIP no DOS window |
| `dos.fullscreen_101h` | 25 s | one key moves FSTEST to VBE 101h (banked 640x480x8); the same round trip | SKIP no DOS window, windowed by policy |
| `display.win32_mode` | 20 s | fx-selftest2: the display transaction of a Win32 display lease without a client (`display_present_selftest`: suspend the desktop's grant, hide the cursor, `display_set_for_present(desktop, mode, delegated)`, the 3D native preparation, 500 ms, the desktop mode back, resume, the revoke's repaint request): 1024x768x32, or, when that is the desktop's own layout (a lease of it sets no mode), 640x480x32 (112h) then 640x480x16 (111h), Quake III Demo's leases on the T23; each step's result and time, the lease geometry, the last `mode_failure` stage | PASS set, geometry, exact restore and repaint; SKIP no desktop, no session or no listed mode |
| `display.accel_after` | 25 s | fx-selftest2: after the forced 3D qualification, the DOS and VBE full screens and the lease: the accelerator settled (`fbdev_selftest`), then the desktop's own `desktop_accel` answer; kernel capabilities and offscreen rows, the desktop's capabilities, VRAM cache rows and pointer owner; during the run: accelerator stop failures and abandons (fx-accellost `continuation=abandon`), quarantine latches and permanent blocks, failed mode sets, recovery attempts, Savage stop resets; the engine state; a failed 3D qualification's `r3d=<reason>:<register>:<value>` (fx-accellost `state_unreadable`); Details: stop and stop-reset errors, the last mode failure, the last recovery trigger and reason | FAIL abandoned, quarantined (now or during the run), a stop or mode set failed (fx-q3exit round 2: only final stop failures; a transient refusal that a later attempt of the change settled is reported as `stop_retried=<n>` and passes), or the desktop unaccelerated (no capability, no cache rows while the kernel offers them, a software pointer while the engine offers the cursor); SKIP no native driver or disabled |
| `display.pointer` | 6 s | fx-selftest2: the desktop's pointer owner and the bound driver's read-back of the hardware cursor enable (`display_driver.evidence`: Savage CR45 bit 0, the bit its `cursor_show` writes and verifies, read with its own accessor under the presenter) | FAIL a software pointer with the hardware cursor on (the frozen copy), or a shown hardware pointer with it off; SKIP no native driver, no read-back hook, not readable now, no desktop answer |
| `desktop.frame_time` | 15 s | fx-selftest2: the desktop's `frame-test` script: composite and present microseconds per full-screen damage frame and per window-move frame, engine copies and CPU-uploaded bytes per move frame (Details: the desktop's answer) | FAIL a move frame above 16,667 us (one 60 Hz frame), a full frame above 0.5 us per pixel (393 ms at 1024x768), no answer or an incomplete script; a missing window leaves the full frames only; SKIP no desktop or session |
| `dos.return` | 30 s | Enter (at most three times) ends FSTEST, `EXIT` closes the VM; VM count back to the baseline and the box's temporary overlay file gone | FAIL forced stop, VM left or overlay left |
| `dos.mode` | 5 s | fx-gap61 DOS-9, no reboot: the CiukiDOS mode payload in `/System/DOS` (KERNEL.SYS between 1 KiB and the loader's 1FA00h bytes, COMMAND.COM, REALDOS.COM, WIN.COM, CIUKIDSK.SYS), DOSBOOT.CFG absent or disarmed, and the first whole-disk sector of UNIFIED.IMG read below every cache equal to the file's first sector (the map CIUKIDSK.SYS addresses) | FAIL payload missing, selector armed or malformed, map error or sector mismatch; SKIP no system volume |
| `security.registry_backup` | 12 s | sec-user-06, lead decision S2-6: the desktop's synchronous Registry Checker backup through the SYSTEM registry broker (an administrator's BACKUP, the work of the daily backup) against the 5 s deadline of the desktop's request (`sdk/libreg/transport.c`): answer, wait, `backup_ms`, result, bytes | PASS answered in time; FAIL over the deadline or failed; SKIP no desktop, no answer, or a session that is not an administrator's |
| `security.lock_latency` | 10 s | sec-user-06, contract 4.3: the trusted gate on this machine. The check asks the input driver for the transition of a physical Ctrl+Alt+Del (`input_selftest_attention` in `drivers/i8042.c`: the trusted input domain with its ATTENTION event, then the kernel's attention entry; refused outside a T boot and before the LOGON role, logged as `[input] self-test secure attention`, and listed with its single caller in the attention census of `test_secure_gate.py`); LOGON shows its security menu and, on a T boot only, returns from it by itself once (`apps/logon/coordinator.c`). Figures from `grants_console_timing`: conceal to the neutral black frame and to the first trusted frame, activation to the session's first frame, their maxima over the boot; `standby=not_run` (Stand by and resume lock through the same gate with reason resume; their figures are the `[security] console concealed/restored` records of a manual trial) | PASS concealed and restored; FAIL not concealed or not restored; SKIP no desktop or no trusted LOGON |
| `optical.drive` | 25 s | ATAPI drive identity (model, firmware, channel, unit, packet size, DMA), media state, readiness stage, sense | SKIP no optical drive |
| `optical.disc` | 40 s | with a disc: TOC, audio CD recognition, the ISO 9660 mount, the first file read (up to 256 KiB, FNV-1a, KiB/s) | SKIP no disc |
| `audio.device` | 2 s | backend, PCI id, ready, error, output rate, quarantine | SKIP no device |
| `audio.silent_stream` | 6 s | 0.5 s of digital silence through the mixer, drained: frames, time, underruns, IRQs (nothing audible) | SKIP no device |
| `audio.midi` | 4 s | MIDI synthesizer allocation with one All Notes Off (Control Change 123) message | SKIP no device or output rate |
| `network.nic` | 2 s | adapter, driver, MAC, state, link, frame counters | SKIP no adapter or disabled |
| `network.adapters` | 1 s | fx-gap61 NW-1: every PCI network controller (class 02h), bound or not: location, vendor:device, subsystem vendor:device, revision, class, binding driver (`none` when unbound), running, quarantined (one detail line each; the first adapter's IDs in the figures). The IDs an NDIS miniport profile is keyed on (ND13, `docs/design/ndis-miniport-host-contract.md`), measured on the machine | PASS at least one controller recorded (a recording check: the driver's health is `network.nic`'s verdict); SKIP no network controller |
| `network.dhcp` | 30 s | waits for the DHCP lease when the link is up and DHCP is configured | SKIP no adapter, link down or static address |
| `usb.controllers` | 10 s | controllers by kind (UHCI/OHCI/EHCI), ready, quarantined, after their port scan (Details per controller) | SKIP no controller |
| `usb.devices` | 2 s | present, configured and quarantined devices (Details per device) | SKIP no device |
| `storage.ata` | 2 s | ATA/ATAPI units, DMA and UDMA mode, errors, retries (Details per unit) | SKIP no ATA unit |
| `storage.large_read` | 30 s | fx-selftest2: the largest file of `C:` (a depth-first walk of at most four levels, 6,000 entries and 5 s; `FluidR3_GM.sf2`, 148 MB, in the canonical image), 48 open, seek, 28-byte read and close cycles 4 KiB apart near its end through the native description path (`px_open_locked` + `file_io_locked`) and, in a run that started a DOS VM, the legacy table path of INT 21h 3Fh and the unified IFS (`vfs_open`/`vfs_seek`/`vfs_read`); per path the first read's chain steps (`fs_read_evidence`), the maximum steps of a reopen, the maximum and mean read time | FAIL a reopen above 32 chain steps (fx-chainwalk: one checkpoint stride) or a read above 100 ms, a read error; SKIP no system volume or no file of 1 MiB |
| `security.kdf` | 8 s | sec-k08, U6-6: up to five PBKDF2-HMAC-SHA-256 derivations of the ACCOUNT service's work factor (10,000 iterations, `ciuki/pbkdf2.h`, byte-identical to `acct_derive` by H13) on a fixed non-secret input while the desktop runs: `iterations runs min_ms median_ms max_ms target_ms=1000` | PASS with measured figures; `warning=WARN` above the 1000 ms median target (K8-4), no CPU-dependent failure; stop sampling when another run would exceed the bound |
| `system.idle` | 18 s | fx-selftest2: after the boot log's queue drained and 2 s, 10 s of the idle desktop: idle, device, IRQ, interactive and normal per mille and context switches per second from the scheduler's cumulative window counters (`cpu_totals_snapshot`), boot-log bytes and writes in the window | FAIL idle under 850 per mille, device work over 50, more than 3,000 switches a second, more than 64 KiB of boot log (every exceeded bound is named); SKIP no desktop |
| `serial.records` | 1 s | UART records accepted/sent/queued/dropped during the run | FAIL evidence records lost; SKIP no UART |
| `memory.end` | 3 s | the memory figures again, heap and page-allocator refusals during the run, free-page delta | FAIL ledger mismatch or an allocation refused |

Checks that need a hardware path never invent register programming: they call the ordinary
drivers' own entry points and read their existing state (`hardware_check`, `display_*`,
`dosvm_*`, `render3d_*`, `audio_*`, `net_state_snapshot`, `usb_get`, `ata_inventory_get`,
`apm_platform_selftest`). The new read-only snapshots added for the run are
`biosvm_video_state_snapshot` (4F04 query/save/restore results), `display_selftest_info`
(desktop frames, pending repaint, last refusal and provider), `render3d_qualification_report`
(qualification outcome and phases, implemented by the driver-private Savage owner, so the generic
check table names no chip family, DM12), `apm_platform_selftest`, `power_s5_fallback_data`,
`kheap_ledger.refused` and `pmm_refusals`; fx-selftest2 adds `fbdev_selftest` (the accelerator's
session counters and the bound driver's `display_driver.evidence`), the mode-failure and refusal
counts of `display_selftest_info`, the failed phase's register and value in
`render3d_qualification_report`, `display_present_selftest` and `cpu_totals_snapshot` (the
cumulative counters of the `[cpu]` window record).

## 4. Report format

`C:\SYSTEM\LOGS\SELFTEST.LOG`, plain ASCII, one line per check and then the details:

```
CiukiOS self-test format=1 run=4c1d9a07 build=93d4ce76 os=1.0.1_alpha
PASS serial.uart ms=0 loader_state=1 base=0x3f8 divisor=1 kernel_present=1 probe_result=1 fifo=16 com_ports=1 bda_ports=1 com=1:3f8:4:bda:ready
...
SKIP optical.disc ms=0 media=no_medium reason=no_disc
...
Self-test complete: 30 passed, 0 failed, 1 skipped
SUMMARY passed=30 failed=0 skipped=1 checks=31 ms=187412

Details:
display.info line=0 modes=101:640x480x8,112:640x480x32,...
display.3d_qualification p0=prepare:1000:0 p1=marker_begin:2000:0 ...
LOG writes=64 error=0
```

Figures are `key=value` tokens. Keys match `[a-z][a-z0-9_]*`; values use `[A-Za-z0-9_:.,/+-]`
(any other byte becomes `_`, an empty value `-`, at most 96 bytes). The envelope keys `v`, `run`,
`seq`, `probe`, `event`, `check`, `status`, `ms` and `part` are reserved and a repeated key keeps
its first value. A result line holds at most 383 bytes of figures; when more would not fit, whole
trailing tokens give way and the line ends with `truncated=1`. A reason or a bound always fits.
Every SKIP has a reason (`reason=unspecified` when a check gave none).

The controller `probes/selftest.c` owns these records and is listed in the reviewed evidence-record
ownership list (`tests/host/record_scope_test.py`); the checks and the model never emit directly.
The same run on the serial port, with the existing record framing (`rec_emit`, at most 240 bytes,
`CIUKI_TEST v=1 run=<run> seq=<nnnnnn> probe=selftest event=<event> ...`), also copied to
`BOOTLOG.TXT` like every record:

| Event | Fields |
| --- | --- |
| `BEGIN` | `format=1 build=<hex8> os=<version>` |
| `DATA` | `check=<id> status=pass\|fail\|skip ms=<n>` and the figures; further records `check=<id> part=<n>` (n from 2) |
| `DATA` | `check=<id> part=detail` and a detail line; further records of the same line `part=detail_more` |
| `DATA` | `check=<id> status=stalled ms=<n>` (watchdog) |
| `END` | `status=PASS\|FAIL passed= failed= skipped= checks= ms=` |
| `DATA` | after END: `check=selftest.log part=detail writes=<n> error=<e> bytes=<n>` |

### Parser

`scripts/test/selftest_report.py` reads a disk copy of `SELFTEST.LOG`, a serial capture or a
`BOOTLOG.TXT` (UART noise before a record prefix is skipped; records follow the controller
grammar strictly), and prints the run, the totals, every failure with its figures, the skips with
their reasons and any stall:

```
python3 scripts/test/selftest_report.py SELFTEST.LOG serial.txt [--json] [--run <hex8>]
```

With two inputs it also compares the log lines with the serial records of the same run. Exit
status: 0 complete without failures, 1 complete with failures, 2 incomplete (`RUNNING`,
`STALLED`, `LOG TRUNCATED`, no summary), inconsistent (summary counts, END status, duplicate
check, SKIP without reason, log/serial differences) or unreadable.

## 5. Safety

- **Files.** The run writes only `SELFTEST.LOG` (whole-file rewrites through the VFS; a read-only
  `C:` leaves the serial copy as the report) and, by lead decision S2-6, the one Registry Checker
  backup of `security.registry_backup` (`C:\SYSTEM\SYSBCKUP`, written by the SYSTEM broker and
  rotated like every daily backup). Ordinary components behave as on any boot and are
  not counted as the run's writes: the boot log, the loader's boot-status sector, the Savage
  qualification's crash-guard marker (set and cleared by the driver, as on a `3d=probe` boot), and
  the DOS box's temporary copy-on-write file (`C:\SYSTEM\DOS\*.COW`, created and deleted by the
  VM itself; `dos.return` fails if it is left behind). No check opens a file writable; the host
  harness asserts it. `storage.large_read` opens the largest file read-only, deny none, through
  a kernel description and a legacy table, and creates no file.
- **Settings.** Nothing is saved: display mode sets are the H page transaction, the DOS
  full-screen transaction and the Win32 lease transaction (`display.win32_mode`), all restoring
  the exact desktop layout; the DOS box applies no property; network and audio settings are only
  read. `desktop.frame_time` moves the self-test's DOS box and puts it back where it was.
- **Power.** No check powers off, suspends or reboots: `power.acpi_s5` reads the parsed `\_S5`
  data only, `power.apm` reads the discovery result.
- **Sound.** The stream is digital silence and the MIDI message is All Notes Off.
- **Screen.** `security.lock_latency` shows LOGON's Ctrl+Alt+Del screen for about three seconds;
  LOGON returns to the desktop by itself once per T boot (a Ctrl+Alt+Del the owner presses earlier
  in the same T boot would take that one return, and the check then reports `not_restored`).
- **Absent devices** skip with a reason; the host harness runs the whole table on a machine with
  no framebuffer, desktop or devices: 36 SKIP, `memory.*` and `security.kdf` PASS and
  `desktop.start` FAIL.

## 6. Host tests

`tests/host/test_selftest.py` (run by `scripts/test/host_kernel_tests.sh`):

- `selftest_model_test.c`: sequencing and progress order, the bound and overrun rule, sanitizing
  (reserved, repeated and malformed keys), truncation at every fill level with a late reason,
  record framing (240 bytes, continuations, detail continuations), the notice at the largest
  counts, the detail buffer keeping whole lines;
- `selftest_checks_test.c`: the production check table and DOS checks against fake subsystems on
  a fake clock, on a bare machine, on the T23 profile with a 3D qualification that is never
  scheduled, and on the T23 profile (S3 SuperSavage, 1024x768 panel, ATAPI CD
  without a disc on the secondary channel, three ICH3-M UHCI controllers, AC'97, APM 1.2, ACPI,
  ThinkPad EC, a DOS box running FSTEST); every check inside its bound, no writable open, the
  overlay rule; fx-selftest2: the whole table in the state of the T23 trial of image 74f361b1
  (each basic FAILs with the trial's reason; `TRIAL.LOG` feeds the parser) and every basic's
  thresholds at their edges and skip reasons;
- fx-isoselftest3: automatic logon, delayed logon within, at and beyond the
  ten-minute limit, no logon, delayed session observation, an expired existing
  session deadline, and independent desktop, frame and display-owner failures;
- `tests/host/desktop/test_accel.py` `test_selftest_frames`: the desktop's display scripts through
  the production compositor (engine and software moves, no window, a frame that never comes);
- `tests/host/test_display_driver_model.py` `test_savage_accellost`: `fbdev_selftest`'s counters and
  the Savage cursor read-back in the replay of the trial's 3D fault and refused stops;
- `tests/host/test_presenter_display.py` `test_mode_transactions`: `display_present_selftest`
  through the real lease, display service and fbdev transactions;
- the parser on both producers' outputs, incomplete and malformed reports, two runs in one
  capture, the CLI exit codes;
- static checks: check ids, bounds and this table, no reserved key in a check's figures, the boot
  flag, loader and kernel wiring, and the assembled `FSTEST.COM` (no disk or file write calls);
- sec-user-06 (`tests/host/security/test_runner_contract.py`, H14): `pbkdf2_hmac_sha256` equals
  `acct_derive` and PBKDF2-HMAC-SHA-256 (four vectors), the figure hand-off and LOGON's self-test
  return are wired as described.

The loader tests cover `T` and Startup menu choice 9 (`test_startup_menu.py`, assembled loader;
`test_loader_menu.py`, model).

## 7. What only hardware confirms

The real timings and results of: the VBE 4F02 sets and the 4F04 state round trip on the S3 BIOS
(fx-biosvm2 measured 3776 bytes), the native or firmware full-screen provider for 13h and 101h,
the Savage qualification and the hardware triangle, the desktop's first frame, the DOS box boot
and full-screen round trips with a real guest, ATAPI media state and the ISO read with a disc,
APM connection and the ThinkPad EC on the T23, the AC'97 stream and MIDI timing, the NIC lease,
the UHCI scans and the ATA DMA modes, and whether the whole run stays near five minutes;
fx-selftest2: the healthy frame and idle figures of an accelerated T23 (the thresholds are
justified from the trial in [fx-selftest2](../validation/fx-selftest2.md)), the CR45 read-back on
the SuperSavage, and the walk and read times of the 148 MB file on the IBM-DJSA-220.

## Sources

- VESA BIOS Extension Core Functions 3.0: 4F02h set mode, 4F04h save/restore state (BX in
  64-byte blocks) — [vbe3.pdf](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf);
  IBM PC BIOS INT 10h AH=00h mode 13h and INT 16h AH=00h as in SeaBIOS
  ([vgabios.c](https://github.com/coreboot/seabios/blob/master/vgasrc/vgabios.c)).
- APM 1.2 (connect, version, capabilities) —
  [APMV12.PDF](https://intel-vintage-developer.eu5.org/IAL/POWERMGM/APMV12.PDF).
- ACPI `\_S5` and PM1 control (read only here) —
  [ACPI 6.4, ACPI Software Programming Model](https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/05_ACPI_Software_Programming_Model/ACPI_Software_Programming_Model.html);
  ThinkPad EC — [thinkpad-acpi](https://raw.githubusercontent.com/torvalds/linux/v6.12/Documentation/admin-guide/laptops/thinkpad-acpi.rst).
- MIDI 1.0 Control Change 123 All Notes Off — [MIDI 1.0 message summary](https://midi.org/summary-of-midi-1-0-messages).
- EDID detailed timing descriptor (horizontal/vertical active at bytes 2/4 and 5/7 of the
  descriptor at offset 54) — Linux [drm_edid.h](https://github.com/torvalds/linux/blob/v6.12/include/drm/drm_edid.h).
- USB host controller programming interfaces UHCI 00h, OHCI 10h, EHCI 20h of class 0C03h —
  Linux [pci_ids.h](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h).
- Windows 98 Startup menu model for choice 9 — [startup recovery](startup-recovery.md) 2.2.
