# Test architecture: one image, many runs

Decision, 2026-10-09 (owner request: stop creating a different build for each
test and use the workstation's resources efficiently).

For the normal-boot T23 contention records (`vfs_hold`, `vfs_wait`, ATA queue
mode/service counters, DOS VM perf and `irqoff_long`), see
[f1-86 record interpretation and host coverage](../validation/f1-86-t23-contention-instrumentation.md).

## Problem measured on 2026-10-09

Before the cleanup the working tree held 121 GB, of which 114 GB were
`build/`: 39 GB in `build/tests`, 47 GB of hardware/T23 variants under
`build/full`, 9.5 GB of objects and dozens of 128 MiB image copies. Of the old
scripts, 27 rebuilt the image with build-time flags (`CIUKIOS_STAGE2_AUTORUN`,
`CIUKIOS_STAGE1_SELFTEST_AUTORUN`, `CIUKIOS_INCLUDE_DOS_WINDOW_PROBES`, trace
flags, …), 105 copied whole `.img` files, some 64 GB sparse disks, and only 10
used copy-on-write. Earlier, `/tmp` (a 7.4 GiB tmpfs, that is RAM) filled with
128 MiB `target.img` copies, and looped QEMU runs crashed the 14 GiB host.

## Sources

- [QEMU fw_cfg specification](https://www.qemu.org/docs/master/specs/fw_cfg.html):
  on x86 the selector is port `0x510` and data port `0x511`; selecting key
  `0x0000` returns the signature `QEMU`; key `0x0019` is the file directory;
  `-fw_cfg name=opt/<RFQDN>/...,string=...|file=...` passes user items, and
  user names must start with `opt/`.
- [QEMU disk images](https://www.qemu.org/docs/master/system/images.html):
  `-snapshot` writes changed sectors to a temporary file in `/tmp`;
  qcow2 overlays reference a backing image and store only changes.

## Rules

1. **One canonical build per source state.** `make build-full` (and
   `make build-full-cd` when the CD matters) produces the only images tests
   use. Tests never invoke `build_full.sh`, never set build-time flags and never
   copy a whole image. Build-time variants are allowed only when the owner
   approves one for a specific reason, recorded in `dev_diary/`.
2. **Test behaviour is chosen at run time, not at build time.** The image
   carries its test probes (they are small) and a boot hook that looks for
   the QEMU fw_cfg item `opt/it.alcybercloud.ciukios/test` (a short command
   line such as `run \TESTS\VMTEST.COM /switch`). Without fw_cfg, as on every
   physical PC, the hook does nothing. Replacing the existing autorun, self-test
   and probe build flags with this hook is the first implementation step.
3. **Copy-on-write, on disk.** Each run creates a qcow2 overlay
   (`qemu-img create -f qcow2 -b <image> -F raw run.qcow2`) under
   `build/test-runs/<suite>/<run-id>/`. Never use `-snapshot` without
   `TMPDIR` on disk, and never write test data to `/tmp`.
4. **One runner, declared suites.** `scripts/test/run.py <suite>` reads a
   suite file from `tests/suites/`. A suite declares the image (`full` or
   `cd`), QEMU profile (machine, CPU, RAM, devices), the fw_cfg command, the
   expected serial markers or screen checks, and a timeout. Common QEMU and
   serial/QMP code lives in one module instead of being copied into each test.
5. **Resource limits are built into the runner.** At most N runner slots
   (owner decision 2026-10-12; N = 2 by default, `CIUKI_RUNNER_SLOTS` 1..4),
   still one QEMU per case. Each runner process takes the first free slot lock
   `build/test-runs/.qemu.slotN` (flock) for its whole run and is refused when
   all are busy. Preflight requires 2 GiB of `MemAvailable` plus 2 GiB per other
   running slot, and refuses while a QEMU outside every runner scope (a manual
   one) or a heavy build exists; a guest inside another slot's
   `ciuki-test-*.scope` is never foreign, and the teardown check counts only the
   case's own scope. `summary.json` is written by atomic rename. Slots are taken
   automatically (no `--slot` option). Evidence semantics (image SHA, overlays,
   TCG flags, records) are unchanged. Each run under
   `systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0`; free
   memory checked first; no `pmemsave` or RAM dumps unless a diagnosis needs
   them; no orphan `qemu-system` processes left behind.
   SIGTERM, SIGINT and SIGHUP stop the current case's owned process groups
   and systemd scope (TERM, a 2 s grace, then KILL and a bounded reap), including
   helper sessions. The runner exits with `128 + signal`, writes `interrupted`
   to `result.json` and the suite summary, and retains the overlay and logs.
   Unexpected exceptions use the same fallback cleanup and write a failed
   result even if ordinary case finalization itself failed. `cleanup.log`
   records each PID signalled. Repeated termination signals cannot interrupt
   this cleanup; child creation defers unwinding until ownership is registered.
   Ordinary per-case teardown, deadlines, passing retention and locking remain
   unchanged. Host coverage: `tests/host/test_runner_interrupt.py`.

   Active LAN boots are registered centrally: a guard inside each executor
   stops their groups before executor shutdown joins workers, releasing helper
   pipe reads. Signal handlers only set state and raise; cleanup takes locks
   in ordinary control flow. Fixture tools use the same owned sessions,
   including streamed NTFS and DOS hashes. Completion, passing-artifact deletion and the result write
   form one cancellation boundary: a signal before it retains the overlay;
   a signal during or after it preserves the completed case verdict in an
   interrupted suite. A first signal during exception cleanup determines the
   exit status as well. LAN future collectors let termination exceptions
   escape to the worker guard. Further signals retry unwinding outside deferred
   cleanup, even if an earlier interruption was caught. In-process fixture
   builders (including FAT resizer compilers/linkers, DOS tools and the MBR
   assembler) use the same owned spawn boundary. NTFS library discovery runs
   in an owned interpreter because [ctypes.util](https://github.com/python/cpython/blob/3.14/Lib/ctypes/util.py)
   may start ldconfig, compilers and binutils internally. After cleanup evidence is
   written, deferred signals refresh failed-case outcomes and interruption
   metadata before the suite summary is published.

   This follows [Python's signal delivery rules](https://docs.python.org/3/library/signal.html),
   [session creation with Popen](https://docs.python.org/3/library/subprocess.html#subprocess.Popen)
   and [Linux process-group signal semantics](https://man7.org/linux/man-pages/man2/kill.2.html).
   The optional [PR_SET_PDEATHSIG](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html)
   is omitted: it is cleared on fork and covers the parent thread rather than
   an entire systemd scope, and adding a Python `preexec_fn` is unsafe with
   the runner's LAN threads. Existing scope lifetime limits remain a fallback
   for uncatchable parent death; SIGKILL and host failure cannot run handlers.
6. **Retention.** Passing runs keep only `result.json` and the serial log;
   the overlay and screenshots are deleted. Failing runs keep their artifacts.
   Only the last 5 runs per suite are kept, and the runner refuses to start
   if `build/test-runs` exceeds 2 GiB until older runs are pruned.
7. **Tiers, cheapest first.**
   - **T0 host:** C and Python unit tests compiled for Linux (seconds, no QEMU).
   - **T1 image:** static checks on the built image (layout, sizes, payload
     manifest, absence of private payloads).
   - **T2 smoke:** one QEMU boot to the desktop/shell on the canonical image.
   - **T3 focused:** feature suites on demand, one at a time.
   - **T4 hardware:** the same canonical image written to a physical disk;
     logs collected by one tool into `legacy/local/` or a dated untracked
     folder, never into the build tree.
8. **Results are evidence only for the image they ran on.** `result.json`
   records the image SHA-256, git revision, QEMU version and profile.

## Normal boot cases (amendment, 2026-10-11)

Every probe case boots with the fw_cfg request, and with
`CBI_F_TEST_REQUEST` the kernel's `probes_main` never calls `drivers_init()`
or `supervisor_bootstrap()`. The path a user boots (drivers, storage with the
boot log and timer, files, audio, supervisor spawning `/Programs/desktop`) was
therefore never covered. A case with `"kind": "normal-boot"` (and
`"probe": "normal-boot"`) closes that gap:

- QEMU gets the same profile, overlay, scope, lock, timeout and teardown as
  a probe case, but no `-fw_cfg` item: the loader menu times out after about
  3 s and boots normally, as on a physical PC. A profile with a `platform`
  override is refused (the override travels in the fw_cfg request). The case
  allows only `id`, `kind`, `probe`, `profile`, `timeout`, `attempt`,
  `expected` and a cold `boot_kind`; `expected` holds only
  `evidence_kind: "normal-boot"`, `settle_seconds` and `screen.geometry`.
- Evidence is serial text, not CIUKI_TEST records. Milestones are whole-line
  prefixes, once each and in this order: `L:CPU signature=`,
  `L:SELECT_SOURCE=menu`, `Ciuki VMM F0 build <id> - CiukiOS`,
  `[supervisor] bootstrap: spawning /Programs/desktop`,
  `[supervisor] desktop pid=<n> pgid=<n>`. The case fails on a line starting
  with `Ciuki VMM panic`/`Ciuki VMM double fault`, any `CIUKI_TEST` record
  (a panic record or a probe record without a request), another
  `L:SELECT_SOURCE=`, `CIUKI: `/`L:SELECT_ERROR`, `L:SAFE=1`,
  `[supervisor] desktop unavailable`, `[supervisor] desktop stopped`, or a
  repeated milestone. The runner keeps collecting for 1 s after such a line
  so the following diagnostic lines reach `serial.log`.
- `settle_seconds` after the desktop line the runner takes one QMP
  [`screendump`](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-screendump)
  (`screen.ppm`) and checks layout colours taken from `apps/desktop` (its
  default theme, Platinum, in `theme.c`), not a frame digest (the taskbar
  clock changes): the bottom 32 rows are mostly the taskbar colour `d6d6d6`,
  the Ciuki button at the left end of the top bar (x 4..100, y 4..28) is
  mostly `f2f2f2` (or `b9b9b9` with the menu open), the top bar right of it
  up to x 256 is mostly `dcdcdc` and has at
  most 2 % kernel console colours (`10243c`, `e8e8e8`, panic `800000`), and
  the area between the bars has at most 2 % of those console colours
  (heuristic 3, 2026-10-12: the default wallpaper is the owner's Ciuk2
  photograph, so the earlier 25 % `375564` desktop-colour requirement no
  longer applies); per-channel tolerance 8. A host test checks these colours against the C
  sources and runs the heuristic on frames from the production compositor.
- `result.json` records `evidence_kind: "normal-boot"` (probe cases record
  `ciuki-test-records`), `selector: null`, `normal_boot` (milestones with
  serial line and host time, negative lines, desktop PID/PGID, kernel build
  ID, settle and screendump times) and `screen` (PPM SHA-256 and the measured
  fraction of every region). Amending rule 6, a passing normal-boot run keeps
  `screen.ppm` beside `result.json` and `serial.log`; a failing run also keeps
  `screen-fail.ppm` taken at teardown.
- `f0-smoke` ends with `normal-boot-qemu-t23` and
  `normal-boot-qemu-desktop-2002` (timeout 300 s, settle 8 s, geometry
  1024x768), so every suite that has `f0-smoke` as a prerequisite stops when
  the image does not boot to the desktop. Amendment 2026-10-25 (QEMU
  `fb12caae`): a normal-boot timeout counts from the loader's source
  selection (`L:SELECT_SOURCE=menu`), and the phase from launch to that
  line has its own bound of 600 host seconds (`NORMAL_BOOT_LOADER_SECONDS`
  in `scripts/test/run.py`). The loader's 3 s boot menu busy-polls INT 16h,
  the COM1 LSR and the BIOS tick without HLT; under the profiles'
  `-icount shift=1,sleep=on` virtual time advances 2 ns per executed
  instruction and at real speed only while the CPU sleeps
  ([QEMU `-icount`](https://www.qemu.org/docs/master/system/qemu-manpage.html)),
  so the menu is about 1.5e9 instructions, which TCG with `-d nochain` ran
  in 270.1-273.9 host seconds (runs `5b7cef8b`, `9948c446`, `fb12caae`).
  Counted from launch, the 300 s budget left 2.8 s after the settle and
  `fb12caae` failed 7.9 s after the desktop started, with no hang.
  `result.json` records `timeout.basis`, `timeout.loader_seconds`,
  `timeout.phase` (`loader` or `system` when the deadline was set) and
  `normal_boot.loader_source_after_seconds`. Physical sweep import reports these
  cases `not_run reason=normal_boot_qemu_only` without blocking later cases: a
  sweep boot always carries a BOOT.CFG probe selection.

F1-31 operator waits apply only to cfg sweep boots, before the normal input
stimulus or post-fault desktop interaction window: announce a screen/serial
prompt, retain the first event, and wait at most 60 seconds. Absence produces
a DATA subcase `status=not_run reason=operator_absent`, followed by
`END status=NOT_RUN reason=operator_absent` only if the other checks passed;
an independent failure retains END FAIL. SWEEP records count/reason and the
physical importer preserves the subcase and operator-confirmation class
without blocking later observations solely for operator absence. Research:
QEMU's [input QMP API](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event)
defines separate key/button down/up and relative motion events; comparison
with i8042_probe.c, the desktop interaction and console.c confirms that the
runner's existing ARM/stimulus sequence must remain unchanged, while a cfg
sweep needs a first-event deadline and a prompt row refreshed through the
existing console/presenter arbitration. The cfg desktop pixel digest excludes
the prompt's first 16 pixel rows so the prompt cannot qualify as a desktop redraw.
No input events are synthesized and
no QEMU qualification or hardware success is inferred from the host tests.

F1-36 distinguishes an unselected safe-mode sweep step from a failed safe
boot: the required subcase and END are NOT_RUN with
`reason=safe_mode_not_selected`, and SWEEP/SWEEP_END count it as not_run.
Import retains the original observations and reason without blocking later
cases solely for this absent mode; a failed earlier prerequisite still applies.
The separate `safe-menu-<target>` case requires a single menu acquisition with
`selector_source: menu`, all existing safe predicates and the case's operator
confirmation. A sweep cannot qualify that physical case. The QEMU parser and
safe suites retain their PASS/FAIL rules. Source comparison and transport
research are recorded in [F1 acceptance](f1-acceptance.md#f1-28-hardware-sweeps);
the current loader's inability to combine safe selection with a hardware probe
is documented in [build and run](../build-and-run.md#operator-safe-mode-boot-after-a-sweep).

### USB relative-input consumption (runner-03)

Resolve input topology with the existing profile/case override rules. When it
contains a USB `mouse`, retain declared pauses and additionally wait for guest
consumption after every nonzero relative step and button edge. Split relative
axis pairs into requests whose individual deltas are at most 127 units; integer
remainders preserve each axis total and signs. Keep PS/2 and USB keyboard/tablet
only cases on their existing schedule. The action remains incomplete until its
last pointer batch has been consumed, including repeated actions.

Consumption requires a counter baseline and a later observation reaching that
baseline plus the number of nonzero axes (`motion`) and button edges (`buttons`)
sent in the request. Accepted sources are controller DATA records with
`case=gate`, `case=native-desktop`, `case=interaction` or `group=input`, and
anchored kernel `[input]`/`[gate]` lines containing both cumulative counters.
Application frames cannot acknowledge a batch. A missing baseline or stalled
batch refuses after 10 host monotonic seconds, naming action, batch, repeat
and split step; the case deadline remains an independent outer bound.
`result.json` records `input_pacing: {batches, waits_ms}`: the number of actual
QMP input requests and a list of elapsed milliseconds for completed consumption
waits. Declared stimulus hashes remain unchanged; observed stimulus records
retain original batch indices and include the split step.

Research checked against the repository on 2026-10-14:
[QMP input-send-event](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event)
injects events without a guest-consumption acknowledgement.
[QEMU 11 HID source](https://github.com/qemu/qemu/blob/v11.0.0/hw/input/hid.c)
merges adjacent pending pointer movements with matching buttons in
`hid_pointer_sync`, and `hid_pointer_poll` drains signed 127-unit chunks.
[USB HID 1.11, Appendix B](https://www.usb.org/sites/default/files/hid1_11.pdf)
defines boot mouse relative axes in the -127..127 range. Repository
`grants.c:desktop_input_event` maps each nonzero axis to a separate public motion
event; `desktop.c:gate_input` counts these consumed events and button edges.
Therefore both axes of an injected pair must be observed before advancing.

### USB counter publication and preflight (runner-04)

`f2_probes_desktop.c:native_report` now forwards the first fully validated
native desktop summary as a controller DATA `case=gate server=desktop keys=…
motion=… buttons=…` record, including the initial zero pointer baseline.
Subsequent summaries emit only when one of those counters changes. This uses
the desktop's existing dirty-input reporting cadence (100 ms), so a delivered
pointer batch gets its consumption record without an extra poll, timer or
input-path log. Unchanged command summaries, demo reports, unrelated processes
and rejected summaries emit no counters. Optional app/checkpoint fields must
also pass validation before publication. Keys retain the gate scenario's
existing success semantics; motion and buttons count consumed public events.
The runner's existing controller-record parser consumes these records.

Before capability queries, overlay creation or QEMU launch, USB mouse cases
that script nonzero relative axes or button edges require an explicit
`f2:crash-isolation … server=desktop` selector, graphics and safe mode off.
Other probes and automatic/stand-in controller selection have no guaranteed
counter publisher and refuse with `USB pointer pacing has no counter record
source`. Profile/case topology overrides still apply; PS/2, keyboard/tablet-only
USB and cases without pointer stimuli need no source. Runtime missing/stalled
records retain the 10-second diagnostic, since preflight cannot prove which
kernel an image contains. Host fixtures model these records and do not qualify
the guest image.

Research rechecked on 2026-10-14 against the
[QMP input-send-event documentation](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event)
and [upstream HID implementation](https://github.com/qemu/qemu/blob/v11.0.0/hw/input/hid.c).
QMP completion still acknowledges injection only; pending pointer reports can
merge before polling. Repository `desktop.c:gate_input` counts consumption and
`gate_report` already coalesces dirty input at 100 ms; `native_report` validates
identity, monotonic counters and optional checkpoints, while `sys_probe_report`
consumes its summaries. Forwarding the validated summaries is therefore the
cheapest available publisher and preserves the existing input schedule.

## Acceptance cases (amendment, fx-accept, 2026-10-27)

Owner decision 2026-10-27 (`docs/directives/fx-accept.md`): every hardware
image first passes the owner's trial list on the `qemu-t23` profile; a
failing item blocks the image. The suite is `tests/suites/acc-t23.json`
(`"acceptance": true`), run with `scripts/test/acceptance.sh` or
`make qemu-acceptance`; besides `summary.json` the runner writes the one-page
`build/test-runs/acc-t23/summary.txt` (verdict ACCEPTED, BLOCKED or
INCOMPLETE, one line per trial item, key figures and evidence paths).

For `acc-quake3` under QEMU TCG, the lead's `fx-q3shortcut` rule distinguishes
CiukiOS blocking from the application's user CPU work. The assertions retain
every raw not-responding interval and its CPU split. Only complete activity
coverage for the window's own TID, with zero blocked time and predominantly
user CPU, exempts an interval. An overlapping syscall over 250 ms, a drive,
lock, desktop/server wait, suppressed attribution, or incomplete evidence
fails. Guest monotonic times correlate records across serial scheduling;
another thread's CPU use cannot exempt the window. Hardware retains the
owner's unchanged trial limit. See [the research and record contract](../validation/fx-q3shortcut.md).

- **Case kind `acceptance`** (`scripts/test/acceptance.py`): a boot without a
  test request, driven like a user. The runner presses `n` at
  `SELECT_READY` (Normal at once: the menu's 3 s wait costs about 270 host
  seconds under TCG with `-icount`) or F5 (Startup menu item 3, Safe mode,
  `L:STARTUP=3`), then the desktop's own keys (Ctrl+Esc and menu letters,
  Win+R, Alt+Enter, Alt+F4, the Shut Down dialog's R/S), through QMP
  [`input-send-event`](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event).
  Generated ISO images (`scripts/test/iso_fixtures.py`, never real media)
  enter an empty `ide-cd` on the secondary master (the T23 drive position;
  an `-drive if=none` backend without a file) through `blockdev-change-medium`
  and leave through `eject`. A guest RESET is legal only after a step armed
  it and within the case's `resets`; `-no-reboot` is omitted only for such a
  case, and `-no-shutdown` stays, so ACPI S5 pauses QEMU with a SHUTDOWN event
  of reason `guest-shutdown`
  ([QEMU invocation](https://www.qemu.org/docs/master/system/invocation.html)).
- **Predicates** are line-anchored regular expressions over the serial
  capture, never a frame digest: kernel `klog` lines, program output
  (`[console] ...`) and the desktop's diagnostic records
  (`[user N] [desktop] display start|focus|window|not-responding|notify|message|autoplay ...`,
  `apps/desktop/diag_record.h`, written through diagnostic call 2 also in
  quiet boots) and `[dosvm-window] video` (`src/kernel/vm/dosvm_vga.c`, one
  line per change of a DOS window's layout). Steps wait for patterns in order
  and capture values (`<<name>>`); assertions count lines between steps;
  figures summarize (the `[dosvm] perf` window counters of the T23 logs).
  Installed files and Start-menu links are compared on the overlay after a
  verified teardown (`win32_inventory.overlay_delta`). fx-hlspace: a case whose
  installer needs more room than the canonical C: has declares
  `disk_grow` (`disk_mib`, `reason`): before the first boot its own overlay is
  grown (`qemu-img resize`) and C: extended over the whole disk by the
  production FAT32 resizer (`scripts/test/disk_resize.py` `stage_grow`); the
  image, its size and the build stay canonical, and the inventory reads the
  grown C: (acc-hl: 1 GiB, the hardware images' size). Screendumps only pace
  the input (`screen_settle`; an installer `wizard` presses its next key once
  the screen has been still for some seconds) and check geometry and the
  desktop layout colours of `observe_normal_boot_screen`. fx-acc1: a wizard
  with `pages` follows the installer page by page from the desktop's
  `window pid= window= owner= modal= state= title=` records (one per title
  or visibility change of a program window, `apps/desktop/input.c`): the
  newest shown owned window of the installer's process is the page, named by
  the first page spec whose title expression matches; its keys are pressed
  once (again after `retry` seconds, at most `max_retries` times) while the
  installer's process holds the focus, and a page that stays past its
  timeout fails the step naming the page. The first run (c634b7c6) showed
  why the untitled-focus rule could not work: Installer VISE creates each
  DialogBox page hidden and untitled, titles it in WM_INITDIALOG and shows
  it afterwards, so the focus record of a page carried no title.
- **Keys go to identified programs** (fx-endsession round 2,
  `docs/validation/fx-endsession.md`). The runner follows the Win32
  processes of the boot from the kernel's `[win32] start pid= exe=` and
  `[win32] exit pid=` records and their windows from the desktop's `window
  pid=` records. A wizard with `programs` (an earlier step's name) presses
  only while the focused window belongs to a process started since that
  step and still running: the installer and what it started, never the
  Welcome window or another program; each logged press names the pid and
  image. With `owned` (fx-b4inst, `docs/validation/fx-b4inst.md`) it
  presses only while that focused window has an owner in its `window pid=
  window= owner=` record: an installer's pages, not the backdrop or main
  window they belong to, so a positional `keys` list is not spent while the
  first page is still being built. A `close_programs` step is the user's housekeeping before Shut
  Down: while one of those processes has a shown or minimized window it
  brings a window of theirs forward (Alt held, Tab once, then twice, and so
  on) and presses Alt+F4 until the process exits; it passes when nothing of
  theirs is open (`quiet` seconds without a new start, or `grace` seconds
  for processes that never show a window, listed as `left_running`), and
  fails naming the image and the window in front. Every case that runs an
  installer and then shuts down has this step before its shutdown steps,
  which stay as they were (Windows 98 cancels a shutdown that a program
  refuses; the case, not the check, deals with the open program). The step
  is recorded and not required: a program that could not be closed is judged
  by the required shutdown steps.
- **Program output records are whole lines only when written by one
  `write()`**: the kernel publishes every console write as its own
  `[console] ` line, and newlib's unbuffered `stderr` (opened `__SRW|__SNBF`,
  so its `_UNBUF_STREAM_OPT` single-write path never applies) writes each
  `fprintf` conversion separately. The desktop makes `stderr` line buffered
  at start (ISO C 7.21.3: stderr is never fully buffered; every desktop
  record ends with a newline), so its records are single lines (fx-acc1,
  run f63df5ab: `end task dialog kind=dos` arrived as seven lines and the DOS
  close step never matched). Other programs' `fprintf(stderr)` records are
  still fragmented; prefer klog lines and diagnostic records in predicates.
- **Known failures** name their directive (`known_failure`, optionally only
  for a `fail` pattern): the summary shows the item as PASS* and they do not
  block. Today: the DOS full-screen entry refused by QEMU's standard VGA
  readback (f3-29) and the empty CD drive that has no letter yet.
- **`acc-selftest`** selects loader `T`, awaits self-test END and the final
  log-write record, then reads `C:\SYSTEM\LOGS\SELFTEST.LOG` from the
  stopped overlay through the existing read-only FAT reader. The format
  parser compares disk and serial evidence; profile policy rejects unexpected
  SKIPs and incomplete reports. Its summary gives PASS/SKIP/PASS*/FAIL counts
  and the first failure, with directives for any exact known failures.
  Passing runs retain `SELFTEST.LOG` beside the serial capture. Timing and
  initial budget qualification are recorded in
  [the validation note](../validation/acc-selftest.md).
- Items are independent: a failing case does not stop the run, except the
  `gate` check of the first boot. One run keeps every case directory of the
  suite (pruning keeps the number of cases plus one); a passing case keeps
  `result.json`, `serial.log` and its evaluated screendumps, a failing one
  also its overlay, generated images and failure screendumps.
- **Browser cases** of the suite are `f6:browser` probe cases with
  `browser_sites`: the owner's site snapshots (never committed) are served by
  the HTTPS fixture as `/site/<n>/`, so no host name enters a tracked file;
  absent snapshots make the case `not_run`. Same-site fetch errors fail it,
  other hosts are recorded.
- A pending item (`pending`: directive, required paths, reason) is `not_run`
  and does not block.
- `pending.intact` (fx-scstart) lists required private files with the format
  the program reads (`mpq`: the MoPaQ archive of a Blizzard INSTALL.EXE,
  `scripts/test/media_integrity.py`). A present but damaged copy ends the
  case `not_run` as `required pending ...: damaged private copy ...` before
  any image is mastered: it counts as missing (verdict INCOMPLETE), and its
  release gate stays open until the copy is replaced
  ([fx-scstart](../validation/fx-scstart.md)).
- **Item 9** (fx-acc1) inserts a generated InstallShield 5 test medium
  (`iso_fixtures.is5_files`, media `content: "is5"`): an authored NE header
  as SETUP.EXE, SETUP.INS/INI/LID and a Stirling `_INST32I.EX_` of
  literal-only DCL members whose engine is an authored 1.5 KiB PE that writes
  its current directory to `C:\Documents\is5engine.txt` and exits 42. The
  case starts `D:\SETUP.EXE` from Run and waits for the bootstrap helper,
  the `_INSnnnn._MP` engine and both exits, then shuts down so the overlay
  holds the engine's file (`disk.menu_links: false`).

## Security runtime cases (amendment, sec-user-06, 2026-10-28)

Directive `docs/directives/sec-user-06.md`; binding cases in
[user-security-contract.md 10.1](user-security-contract.md#101-exact-lead-qemu-checklist-future-implementation-gate)
(SU-01..14 and the round-1/round-2 additions). Host evidence H14:
`tests/host/security/test_runner_contract.py`. No QEMU result is claimed here.

- **LOGON images.** With the trusted LOGON service PID 1 no longer spawns
  `/Programs/desktop`: it logs `[supervisor] bootstrap: trusted logon pid=<n>`
  and LOGON's SESSION_LAUNCH publishes each session's programs, one kernel record
  each (`proc/security.c` `launch_record`):
  `[security] session <s> desktop|w32srv pid=<n> pgid=<n> uid=<u> gid=<g> groups=<g,...>`.
  The normal-boot milestones `desktop_spawn` and `desktop_pid` accept both forms
  (a second session's desktop in one normal boot is a repeated milestone), and so
  does the acceptance `boot` template. Without these the f0-smoke normal-boot
  cases and every acc-t23 boot would stop at the desktop milestone on a security
  image. Safe Mode never logs on automatically (`apps/logon/coordinator.c`), so
  `boot-safe` logs on at Welcome as the blank CiukiUser.
- **Templates** (`scripts/test/acceptance.py`): `boot` (automatic logon),
  `boot-safe`, `boot-logon` and `boot-safe-logon` (a typed-name logon with
  `user`/`password`), and `logon` (Welcome inside a boot, after a Log Off). A
  logon waits for LOGON_UI's painted list (`[logon-ui] view mode=welcome
  view=list ... accounts>=1`), presses Up twice (the item list wraps from the
  first tile through Turn Off Computer to "Type a user name"), Enter, types the
  name, Enter, the password, Enter, then waits for `[logon] authenticated uid=`,
  the session, the kernel desktop record with its credential, `running` and the
  desktop's display record. Typed text reaches `result.json` as a count only;
  every case that types a password asserts that none appears on the serial port.
- **Records the cases assert on** (all also in quiet boots): LOGON
  `[logon] screen <mode>`, `authentication refused action=<2|3> status=<errno>`,
  `session <s> locked by the screen saver|stand by|desktop|security menu`,
  `session <s> unlocked`, `restart|shutdown requested at the logon screen`;
  LOGON_UI `[logon-ui] view mode= view= items= accounts= status=<class>`
  (classes only, never a name or typed text); ACCOUNT
  `[accounts] manage op= caller= target= type= result=` (one per management
  request, success or failure, as Windows XP's account-management audit:
  [Audit account management](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc737542(v=ws.10)));
  kernel `[security] console enter session= reason=lock|saver|resume|attention
  authentication=`, `console leave`, `console concealed neutral_ms= trusted_ms=`,
  `console restored ms=` (`proc/grants.c`); desktop `[desktop] saver start kind=
  source=idle|command` and `saver wake protect=1 lock=`.
- **sectest.** `/Programs/sectest` (`apps/systools/sectest_model.c`, Start >
  Programs > Developer, like `hello` and `libc_smoke`) runs from Run as the
  account under test and writes one `[console] sectest ...` record per check:
  identity (`role`, groups, never SYSTEM), environment (USERPROFILE/TMPDIR/HOME),
  own and other profiles, `/Programs`, a creator-owned root folder (`GAME`), a
  folder another account created, the installer store and its presentation
  folder, the machine registry through the broker, call-99 SETTING, the raw
  system disk, `/System/Security`, `/System/SysBckup`. Each check uses the
  production entry point; the expectation table is the policy's
  (`security_policy.c`, `broker.c`, `syscalls_sysvc.c`, `disklease.c`) and H14
  compares them. `sectest saver` asks SC_SCREENSAVE as any program of the session
  may ([WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand)).
- **Power cut.** The action `{"power_cut": true}` sends QMP `system_reset` (QEMU
  ShutdownCause `host-qmp-system-reset`,
  [qapi/run-state.json](https://gitlab.com/qemu-project/qemu/-/blob/master/qapi/run-state.json)); it arms its own
  reset, counts against the case's `resets` and accepts the one `guest-reset`
  SeaBIOS performs within 3 s after it (as `run.py` `unexpected_resets` already
  records). The guest loses what it had not written; the overlay keeps what
  reached it.
- **Write-behind drained before the hard quit (fx-quiesce).** The runner ends
  every case with QMP `quit`; for the guest that is a power cut (QEMU closes its
  block backends, the guest's RAM and its cache are gone). Since fx-vcache the
  guest writes FAT metadata behind, so a case whose verdict reads the disk
  after the quit (acceptance `disk`, `selftest`, `dos_game` tree, installed
  DOS trees, probe `checks` and overlay `digests`, the Win32 installers
  inventory, DOS title captures: `scripts/test/quiesce.py consumers`) first
  waits, as a user waits before switching off, for the kernel's
  `[storage] writeback drained ... state=idle` record after the last serial
  line it had seen when its observation ended, or a `state=stopped` record of
  the current boot (storage stopped by Shut Down). The kernel publishes the
  record under the cache lock (`src/kernel/fs/mount.c drained_publish`), so it
  covers every write completed before any earlier line. The wait is bounded
  by 30 guest seconds and fails the case closed (`result.json` `quiesce`);
  the case deadline does not cut it short. Cases whose guest powered itself
  off (QMP `SHUTDOWN` reason `guest-shutdown`) are unchanged; deliberate power
  cuts (crash cuts, crash observation, interrupted-file checks, a preboot
  crash marker) are never quiesced. Record: `docs/validation/fx-quiesce.md`.
- **Suite `sec-users`** (`"acceptance": true`, profile qemu-t23):
  `scripts/test/acceptance.sh --suite sec-users` (`--list` validates and lists any
  acceptance suite without QEMU). Cases a runtime hook does not yet allow are
  `pending` (not run, never a runner pass) and name the host evidence that
  covers them: su-02-setup (no CD installation path in the runner), su-10-resume
  (no qualified virtual standby provider), su-r2-status, su-r2-profile,
  su-r1-dos, su-r1-restart, su-r1-console.
- **Pending cases in a release gate** (fx-secusers2, lead decision 3, 2026-12-19).
  A pending declaration may name `host_tests`: unittest modules under
  `tests/host`, optionally narrowed to `::Class` or `::Class.method`
  (`tests/host/security/test_accounts.py`), and `evidence_gates`: further
  recorded gates of `config/release-gates.json`. `scripts/test/acceptance.py`
  validates both fields; the runner itself ignores them and still ends the
  case `not_run` as `pending ...`. `scripts/release_gates.py` counts such a
  case as passed for its QEMU gate only when all of these hold:
  - the runner ended it `not_run` with a `pending ...` reason on the release
    media (its `image.sha256`), and its declaration is not `blocking`;
  - the newest `host-sweep` record for the report's source commit (and the
    current host-sweep definition) is PASS;
  - every gate in `evidence_gates` has a PASS record for the report's identity
    (`h06-fork`: the H06 INT 25h/26h/7305h cell on the CiukiDOS fork, which
    `make test-host` skips unless `CIUKI_H06_FORK=1`).

  Missing, failed, incomplete or stale (other commit, other media, changed
  definition) evidence, a declaration without host tests, a blocking pending
  case and any other `not_run` row keep the gate INCOMPLETE; a `fail` row, or
  a pending row whose embedded verdict is not `not_run`, still fails it. The
  stored runner record keeps the runner's own verdict (INCOMPLETE while a
  pending case did not run): the report applies the evidence for the identity
  it reports on, so a later host-sweep or hardware record changes the report
  without re-recording the runner summary, and a later failure withdraws it.
  The PASS row names the cases it counted.
  Why a host-sweep PASS proves the named tests ran:
  `tests/host/test_release_gates.py` (part of the sweep) checks every named
  test exists, is collected by the sweep's discovery (`test*.py` modules in
  regular packages, no `load_tests`), and is neither skip-decorated in the
  sweep's environment nor calls `skipTest`. The Python documentation states
  that discovery only enters subdirectories with `__init__.py` and that a run
  whose tests were skipped still ends "OK"
  ([unittest](https://docs.python.org/3/library/unittest.html), Test Discovery;
  Skipping tests and expected failures), so a sweep PASS alone would not
  show that a skipped test ran. A host-sweep PASS is still not a runtime run:
  the pending case stays pending in the runner's own verdict and summary.
- **Why not a fw_cfg test request.** A fw_cfg request sets `CBI_F_TEST_REQUEST`,
  and `probes_main` then replaces the ordinary boot: no supervisor, LOGON or
  desktop unless a probe is admitted like `f5:q3-lease-eio`, a verbose console,
  early entropy readiness, no autoscan, fatal lock-order reports and no Setup mode
  (`probes/probes.c`, `core/entropy.c`, `fs/mount.c`, `core/sync.c`). The security
  cases therefore boot from the loader menu exactly as a user does; the runner
  selects them at run time (suite and `--case`), never a build variant (rule 2's
  intent). This is a lead decision recorded in the sec-user-06 report.

## Migration

The pre-cleanup test scripts were archived in
`legacy/CiukiOS-scripts-legacy-2026-10-09.zip`. They are a reference for
markers and QMP sequences, not something to restore. New suites are written
for the runner as features are rebuilt; because of the planned architecture
reboot (see `dev_diary/2026-10-09-02-revisione-architettura.md`), the fw_cfg
hook and the runner should be part of foundation phase F0, so every later
phase is tested this way from its first boot.


### Self-test boot (fx-selftest)

Owner decision 2026-10-27: a T23 trial starts with one unattended self-test
boot (loader `T` or Startup menu choice 9). It runs bounded checks of the
hardware-only paths in one ordinary boot, without a test request, a sweep or a
reboot, and writes `C:\SYSTEM\LOGS\SELFTEST.LOG` plus `probe=selftest`
records; `scripts/test/selftest_report.py` summarizes either copy. Contract,
check table and report format: [self-test](self-test.md).

### F1-28: unattended hardware sweep and reset research

A hardware sweep uses one verified image, one run id and one serial capture.
QEMU qualification suites retain one boot per declared case; sweep evidence
is a separate hardware traversal and cannot replace missing stimuli, external
panic observations, fixture coverage or independent disk checkers.

Reset decision (researched before implementation): the production path first
waits a bounded time for 8042 input-buffer bit 1 to clear, sends command 0xFE
at port 0x64 and allows a short port-I/O delay. It then loads a zero-limit IDT
and executes INT3. Intel describes failure delivering #DF as processor shutdown;
a platform reset after shutdown is a board behaviour, not an architectural
promise. If neither mechanism resets the board, the owner power-cycles it.
The durable cursor has already advanced. No storage call follows the crash reset boundary or
panic ARM. An ordinary reboot follows production write/barrier completion.

Sources: [Linux v6.12 x86 reset implementation](https://github.com/torvalds/linux/blob/v6.12/arch/x86/kernel/reboot.c)
(8042 pulse and invalid-IDT INT3 fallback),
[Intel SDM Volume 3A, Interrupt 8 / Double Fault](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-3a-part-1-manual.pdf),
[QEMU v9.2 i8042 source](https://github.com/qemu/qemu/blob/v9.2.0/hw/input/pckbd.c)
(command 0xFE pulses CPU-reset bit 0), and
[QEMU invocation](https://www.qemu.org/docs/master/system/invocation.html)
(`-no-reboot` exits instead of rebooting; `-no-shutdown` pauses on shutdown).
The sweep-smoke runner retains -no-reboot, omits -no-shutdown, and relaunches
only its existing overlay, with a bounded boot count. Panic is observed for
five seconds before the runner simulates the owner's recovery power-cycle.


Sweep captures are bounded to 4 MiB (acquisition metadata stays <=128 KiB).
Import splits on L:CPU loader banners, including the leading UART noise seen
in the real T23 capture; SELECT_READY is the historical fallback. It validates
original record bytes, run identity, monotonic sequences within each boot and
the build identity of every boot. Sequence resets are permitted only at a new
loader banner. Failed menu boots contribute no probe evidence. It routes each
probe to the unchanged suite-case predicates with profile physical, retaining
missing subcases, prerequisites, per-case operator confirmations and five-second
panic observations. Disk/screen checker requirements cannot be satisfied by
serial alone. `--physical-capture` imports evidence without launching QEMU or
requiring its executable. One summary retains later observations even when a
failed prerequisite makes their qualification not_run.

F1-35 physical import accepts damaged cfg provenance only through adjacent
sweep boots with the same run/phase and a step increment of exactly one (or
the repeated step of an armed two-boot probe); it records the raw line,
`provenance: damaged` and `provenance_inferred_from: sweep continuity`.
A missing line needs serial damage, including a damaged loader provenance
marker, damaged records or an initial sequence gap. Without continuity the
boot is `not_run reason=provenance_damaged`; an intact alternate source refuses
the acquisition. QEMU-only device exceptions and machine variants require
matching operator acquisition metadata, otherwise their cases are separately
identified as `not_run reason=device_exception_not_applicable:<key>=<value>`
without blocking later cases. Research: the official
[QEMU invocation documentation](https://www.qemu.org/docs/master/system/invocation.html)
defines `-vga none` as disabling VGA and `-serial none` as suppressing default
serial devices, and blkdebug/cache options describe host block configuration.
Comparison with run.py's command construction and the real T23 startup bytes
therefore requires explicit physical configuration matching, unchanged
predicates and byte-preserving provenance evidence, never an inferred device
absence from a suite profile.


Before either reset mechanism, a bounded UART drain waits for LSR bit 6
(TEMT). The existing serial writer waits only for THRE (bit 5), so the final
CRLF might otherwise still be in the shift register at reset. Source:
[Texas Instruments PC16550D SNLS378C, section 8.6.4 LSR](https://www.mouser.com/datasheet/2/405/pc16550d-443503.pdf)
(original vendor datasheet mirrored by its distributor). A disabled serial
sink is not accessed. Each sweep boot first emits `probe=sweep event=BEGIN`
after driver activation, opening the existing production record guard; this
is required even on a recovery-only boot that emits only SWEEP/SWEEP_END.


F1-28 implementer validation (host evidence only):

- `python3 scripts/build_kernel.py`: PASS, ELF link and FPU/SIMD audit.
- `ASAN_OPTIONS=detect_leaks=0 bash scripts/test/host_kernel_tests.sh`: PASS;
  production storage harness 44,305 checks, 253 records, max 209 bytes,
  failures=0; BOOT.CFG post-shutdown round trip/refusal/removal and record
  guard recovery-only scope included.
- `PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests/host`:
  189 tests, OK, 7 skips; synthetic three-boot/panic import, actual local T23
  boundary validation, cfg provenance, bounded relaunch and reset order.
- Full image builder requires its existing `--kernel build/f0/VMM.ELF`;
  construction is unavailable in this worktree because
  `build/tools/ciuki-sdk/manifest.json` is missing. No alternate image was made.
- NASM plus the unchanged `build_image.prepare_loader` T1 check: PASS,
  24,576 bytes / 48 sectors (limit 1,023), loader header and CRC32 valid.
  This is loader-only evidence, not a full image/geometry/fsck T1 result.
- No QEMU or physical sweep validation was run by the implementer. The lead
  still owes f0-smoke, f1-safe, sweep-smoke and the T23 sweep/import evidence.

## Host suite groups (fx-testfix, 2026-12-17)

Owner directive 2026-12-03: a host suite finishes in about 15 minutes and a test
that hangs is a finding. Three unittest modules had outgrown one command on this
workstation (16 cores, `nice -n 19`, one process at a time, in the `wt/testfix` lane
worktree, 2026-12-17). Measured before the split:

| Module | One command | Cause |
| --- | --- | --- |
| `tests.host.win32.gl.test_gl` | about 932 s (`GLTests` 618 s plus the five family classes 314 s), above 900 | the three hardware Quake III replays take 47 + 152 + 152 s, the family classes 31 to 118 s each |
| `tests.host.test_presenter_display` | killed at 900 s with 12 of 22 families done | `test_fullscreen_lifecycle_families` is one test that builds and runs 22 families at about 55 s each, 20 minutes alone |
| `tests.host.test_hlmenu6` | killed at 900 s after 6 of 13 tests; 2,104 s in groups | 13 tests of 111 to 519 s (`test_round5_user` alone takes 519 s) |

Nothing was removed from any module. `tests/host/suite_groups.json` assigns every
test of the four modules to exactly one group; `tests/host/suite_groups.py`
lists, checks and runs the groups:

```bash
python3 -B tests/host/suite_groups.py list                 # "<module> <group>" lines
python3 -B tests/host/suite_groups.py check                # coverage: every test in exactly one group
nice -n 19 python3 -B tests/host/suite_groups.py run <module> <group>
```

`tests/host/test_suite_groups.py` (a normal host test) fails when a test of those
modules is in no group, in two groups, or a group's recorded time reaches 900 s,
so a new test cannot silently fall outside the sweep. Each group prints the wall
time of every test (`TIME` lines). `test_fullscreen_lifecycle_families` is a
*partition*: it reads the variable `CIUKI_FSLIFE_FAMILIES` (comma separated
family names; unset means all 22, as before), the manifest lists the four
subsets and `check` requires them to be disjoint and to equal
`test_presenter_display.fslife_families()`, the registry's families plus VESA.

| Group | Contents | Measured (s) |
| --- | --- | --- |
| `gl-core` | the 18 software, ABI, census and transport tests of `GLTests` | 200 |
| `gl-hardware-replays` | `GLTests`: hardware Quake III replay, default-format replay, mixed fallback | 406 |
| `gl-families` | `TdfxGLTests`, `Sis300GLTests`, `UnichromeGLTests`, `I810GLTests`, `Rage128GLTests` | 301 |
| `presenter-core-1` | 10 other `PresenterTests`, including `test_resident_primary_families` (235 s) | 269 |
| `presenter-core-2` | the remaining 12 `PresenterTests`, including `test_fullscreen_console_startup` (197 s; 271 s in the merge re-measure) and the two retained DOS session tests (8 s and 7 s) | 319 |
| `presenter-fslife-1` | lifecycle: mach64, rage128, radeon2d, cirrus, trident, matrox | 424 |
| `presenter-fslife-2` | lifecycle: chipshiqv, sis300, sis315, neomagic, nv2d, unichrome | 483 |
| `presenter-fslife-3` | lifecycle: tdfx, riva128, vmwaresvga, s3savage, s3trio64 | 381 |
| `presenter-fslife-4` | lifecycle: s3virge, i740, i810, intel2d, vesa | 374 |
| `hlmenu6-desktop` | `test_desktop`, `test_round2_desktop`, `test_round3_desktop` | 443 |
| `hlmenu6-user-a` | `test_user`, `test_round2_user` | 273 (split) |
| `hlmenu6-user-a2` | `test_round3_user`, `test_round4_user` | 273 (split) |
| `hlmenu6-user-b` | `test_round5_user` | 521 |
| `hlmenu6-user-c` | `test_round6_user`, `test_round7_user` | 228 (split) |
| `hlmenu6-user-d` | `test_round8_user`, `test_round9_user` | 228 (split) |
| `hlmenu6-user-e` | `test_round11_user` | 114 (split) |
| `kernel-loader-core` | the 16 corpus, mapping, demand, protection and kernel32-wrapper tests of `tests.host.win32.test_kernel_loader`, including `test_core_observer_result_pages_are_free_after_actual_imports` (83 s in the group; 160 s alone, fixture build included) and the dialogs startup (82 s) | 196 |
| `kernel-loader-imports` | `test_gl_result_page_is_free_after_actual_imports`, `test_shipped_programs_and_builtins_import_closure`, `test_upper_and_kernel32_result_pages_are_free_after_actual_imports`, `test_upper_directsetup_store_measurements` (82 s in the group; 157 s alone, fixture build included) | 273 |
| `kernel-loader-processes` | `test_kernel32_create_process_transaction`, `test_kernel32_search_and_spawn_exit_races`, `test_production_builtin_store_through_kernel_loader`, `test_restart_fixture_startup_and_result_page_on_kernel_model`, `test_win16_host_starts_on_kernel_spawn_and_takes_is5_fallback` (81 to 88 s each) | 442 |

The 1.0.0-beta.1 sweep (2026-12-24, twelve workers, load about 13) took
`hlmenu6-user-c` past the 900 s bound: each round test took 187 to 199 s
there against about 114 s alone, and `hlmenu6-user-a` took 825 s. Both were
split to at most two tests; "(split)" marks the old group measure divided per
test until the next measured run.

The same sweep timed out `tests.host.win32.installers.test_census_media` at
900 s. The module has 52 tests that run real installers unmodified on the H1
host: 34 census families of `CensusStageTests` (`is3-16` and `is5-ne-worms` are
recorded `not-run`), 15 install-and-uninstall runs of `EngineCompletionTests`
and three `SystemSurfaceTests`; several installers run in more than one test.
Alone it took 3,092 s in docs/validation/fx-winerecord.md and 3,198 s on
2026-12-24, timed per test (`--durations 0`). The longest tests are Ghost
Installer Studio (369 s as a family, 368 s as an engine run) and NSIS 2.46
(334 and 335 s); the rest take 7 to 126 s. It now runs as eleven groups
balanced on those times, at most 382 s alone each: `census-stage-1` to `-5`,
`census-engine-1` to `-5` (each of the two longest alone, or with runs of a
few seconds) and `census-surface` (the class). The groups replace the module
in the `win32-census` chain of tests/host/host_sweep.json, since they share
build/host/win32/census.

The same sweep aborted two cases of `test_hlmenu6_r12` (CreateWindowExA and
UnregisterClassA failing with error 1016, ERROR_REGISTRY_IO_FAILED) that pass
alone and eight times in parallel under load. `test_fullscreen_startup` ran
beside it and, after each USER fixture run, removed every `state-*` directory
that had appeared in build/host/win32/user32 during the run, including the live
server state of the other unit. The USER fixture (`run()` in
tests/host/win32/user32/user32_test.c) now takes its state root from
`CIUKI_USER32_STATE_ROOT` when set (`shell_clients()` accepts an absolute
directory), and `test_fullscreen_startup` gives each run a private root under
its own output folder and removes only that. No other host test removes
directories it did not create there.

Two tests of the same sweep mutated a shared tool cache on purpose:
`win32.installers.test_amendment6` corrupted, deleted and replaced files of
build/tools/nsis (and rewrote its build.json) to prove that `build_nsis.build()`
repairs the cache, while about eight modules call the NSIS build directly and
others reach it through `builtins.build()`; the sweep saw a half-repaired NSISDIR (an
empty file in the data manifest). `test_nsis3_cache` did the same to
build/tools/nsis3. Both now copy `makensis` and build.json into a private
folder under build/host/win32/installers, let the first `build(out)` give the
copy its own NSISDIR, and mutate only the copy. `win32.ddraw.test_ddraw`
read `rect_calls` after a frame whose probe thread waits in Flip: once that
frame returned, the probe's Flip could present first under load (13 instead of
12); the probed frame now records the count itself.

The review of those fixes (2026-12-24) found three more fixed folders shared
by units that were not chained:
- `KernelLoaderTests.setUpClass` rebuilds build/host/win32/kernel-loader (its
  images, objects and binary). `test_fullscreen_startup` and the
  `win32.dialogs.test_dialogs` groups call it besides the kernel-loader
  groups. These units now form the `win32-kernel-loader` chain.
- build/host/win32/installers has two shared subfolders. fixtures/ is
  written by `test_quake3`, `test_shellreboot`, `test_titles` and
  `wine.test_filedlg`, as by `test_flow_fixtures`. services/ is relinked in
  place by `host_services.build_bridge()`, also for `test_host_services`.
  These units, with `test_installers`, are now in the `installers-root`
  chain.
- `test_flow_fixtures.h1_program()` built the H1 installer adapter in the
  fixed h1/ subfolder, whatever fixtures folder it was given. It has about
  twenty callers in several chains or none: the census groups, msi, the
  title drivers, `test_is5boot`, `test_stockapps` and others. Each process
  now builds it in its own `h1-<pid>-*` folder, which is removed when the
  process exits. The adapter reads its ntdll from that folder at run time.
  The build was already done once per process, so this costs no extra time.
- `test_is5boot.cd_services()` rebuilt the installer fixture, the services
  library and the helper PE in the fixed build/host/win32/is5boot for every
  caller (`test_is5boot`, msi, dlgthread, xf5hive, xprocwin, demoshield,
  halflife, starcraft, worms, installer media), in several chains or none.
  It now builds them in a `cd-<pid>-*` folder per process and per `OUT`
  (census and ikernel give their own `OUT`). Both folders come from
  `test_flow_fixtures.private_folder()`, which first removes the folders of
  processes that no longer run: the sweep kills a unit at its time limit
  with SIGKILL, and the exit cleanup does not run.
- `icon_assets._fresh()` wrote its refreshed file through the fixed name
  `<file>.tmp`. It now uses a unique temporary name (`tempfile.mkstemp`).
- `build_nsis.build()` and `build_nsis3.build()` (scripts/) now hold an
  exclusive `flock` on `<out>/.build.lock`. Before, several units could
  rebuild a cold or invalid build/tools/nsis or nsis3 at once and delete each
  other's data/. The lock changes the recipe hash both caches record. The lead
  therefore builds both tools once in the integration tree before the sweep, so
  that no unit's 900 s bound includes the rebuild.

Five units of the same sweep finished between 823 and 890 s, against the
900 s bound. Their tests were timed alone on 2026-12-24
(`python3 -m unittest --durations 0`) and each was fixed where its time goes:
- `win32.wine.test_wine_upper` took 848 s. Of the 44 Wine conformance units
  that `test_h1_upstream_conformance_units` runs, each in its own process
  with a 120 s limit, 7 are recorded as `timeout`. Those 7 alone take 840 s
  in series. The units now run up to eight at a time: 127 s, with the same
  44 outcomes as the record.
- `l10n.test_fit` took 618 s in series. Its four lanes run the same modules
  that the sweep already runs as parallel units, each in its own temporary
  folder, so they now run at the same time: 374 s under load.
- `security.test_control_panel_accounts` spent about 600 s in its class
  setup, 490 s of it in Python. `icons.defines()`
  (tests/host/desktop/icon_assets.py) was called for each of about 150
  Control Panel sources, and every call rebuilt the startup icon atlas
  (3.75 s). `defines()` now computes its flags once per process. That helps
  every harness that calls it per translation unit. The module now takes
  100 s.
- `win32.dialogs.test_dialogs` (670 s alone; 479 s of it in
  `test_hlmenu6_harness_paths`) and `win32.d3d9.test_provider` (385 s
  alone, 823 s in the sweep) now run as two groups each:
  `dialogs-hlmenu6-paths` 563 s and `dialogs-rest` 184 s,
  `provider-a` 176 s and `provider-b` 211 s, measured under load.

`scripts/test/host_kernel_tests.sh --without-suite-groups` was run alone on the
merged tree (2026-12-24, 3,449 s up to its stop). It found two host models
that were older than kernel changes:
- Group `dosvm-default`. tests/host/dosvm_paging_model.inc predated the
  fx-hlperf4 round-2 pager contract (3821c7870). `retire_extent` no longer
  frees the extent frame; the pager keeps up to `PAGER_GROW_MAX_EXTENTS`
  spare MM_PAGER frames; `ledger_commit` admits commits up to RAM + swap +
  `pager_growable_pages()` without growing the pagefile.
  - The model's detach now frees the retired extent frames and the spares, so
    the fake allocator ends at its baseline: it had leaked 8 pages, 1 extent
    and 7 spares.
  - Its ledger and storage now follow core/ledger.c, with a two-extent file
    whose free space shrinks as it grows.
  - `test_pool_commitment` expects the Windows 98 admission: a VM fits in the
    growable pagefile without growing it at creation, and a request beyond
    RAM + swap + growable pages is refused with -ENOMEM and no growth.
- `signal_test` did not link. fx-tdfxfin part 12 (5729c45dc) made
  proc/signal.c call `user_trap_step_hide`/`user_trap_step_show` from
  vm/user_trap.c. That file is not part of the signal slice, so
  tests/host/proc/signal_test.c now defines both as stubs. The stubs are never
  reached, because no trap-step window is armed there. Under `set -e` this
  link failure had stopped the script, so every step after it had not run.
  The other units that include proc/signal.c
  (`control_display_wait_test.c`, `channel_donation_test.c`) link with
  `--gc-sections` and passed.

fx-hostred2 (2026-12-23) added `tests.host.win32.test_kernel_loader` (25 tests):
measured in two batches at idle priority it took 1031 s, over the bound, because
ten tests each build the builtin DLL store (about 80 s per build). Its groups were
measured with `suite_groups.py run` in the `wt/hostred2` worktree; there
`test_builtin_image_payload_rules_without_image_build` (core) and
`test_gl_result_page_is_free_after_actual_imports` (imports) skip without the
cached upper build, so those two groups were placed with the most headroom.
`scripts/test/host_kernel_tests.sh` runs the module as its groups.

fx-hostred2a (2026-12-24) added four modules that the parallel sweep of
fx-hostpar (one process per module, 900 s bound) had killed or timed out:
`tests.host.desktop.test_window_model` (841 s alone), `tests.host.desktop.test_desktop`
(47 tests, about 1490 s), `tests.host.desktop.test_deskui` (53 tests, about 1990 s) and
`tests.host.test_native_layout_executor` (about 2300 s, two cut matrices of about 1050 and 980 s). Two single tests were longer than a group,
so they became partitions:

- `test_every_row_equals_a_full_redraw` reads `CIUKI_WINDOW_MODEL_MODES`. The value is comma-separated
  presenters of `window_model_modes()`, the `wm_names` of `window_model_test.c`, and each selected
  presenter runs alone through the fixture's `WM_MODE`.
- The two cut matrices of the executor read `CIUKI_NLX_SHARDS`, comma-separated shards `k/4` of
  `matrix_shards()`. The fixture's `NLX_SHARD=k/n` keeps sampled cut point `i` when `i % n == k`. The
  point's cut mode and recut choice are taken from its global index before that filter, so a shard cuts
  its points exactly as the whole matrix does. The four shards verified 152 cuts each (608 =
  ceil(3037/5) forward) and 143, 143, 143 and 142 (571 = ceil(2853/5) rollback).
- `test_every_cut_of_the_rollback_end_resumes` (229 s) is not partitioned. It ignores the variable, so
  no group can run part of it.

Unset, both variables leave a whole-module run as before. test_desktop's groups follow its own
`GROUPS` (fx-integfix11 `--group`); its discovery tests exclude the three sibling modules that its
`load_tests` adds only to a load without the discovery pattern, which `suite_groups.discovered` now
mirrors (`test_discovery_keeps_a_module_to_its_own_tests`). The deskui groups balance the measured test
times.

| Group | Contents | Measured (s) |
| --- | --- | --- |
| `desktop-launcher` | test_desktop `launcher`: `test_shell_launcher` (319 s) and the DOSBox launch tests | 402 |
| `desktop-frames-input` | `frames` and `input`: the reference and dialog frames, wallpapers, `test_rclick_input_path`, `test_powerdisp_shell`, `test_power_policy_model` | 445 |
| `desktop-control` | `control`: the three Display tests, the decoder worker, icon type-ahead, the native production model | 327 |
| `desktop-replay-rest` | `AppCaseReplayTests` (about 90 s of fixture build in its `setUpClass`) and the other 12 `DesktopTests`, the payload tests included (they skip without `build_desktop.py` output; measured with it) | 504 |
| `deskui-1` … `deskui-4` | 13, 14, 13 and 13 `DeskuiTests`, balanced from their measured times | 482, 484, 486, 487 |
| `window-model-engine` | full redraw on `engine`, `test_g8_file_operation_dialogs_redraw` | 368 |
| `window-model-engine-cache` | full redraw on `engine+cache`, `test_monitor_poweroff_retry_after_a_busy_driver` | 385 |
| `window-model-software-batch` | full redraw on `software`, `batch32`, `batch16`, `test_orbz_shell_stack_on_every_presenter` | 241 |
| `executor-core` | the 11 other executor tests, the rollback-end matrix included | 295 |
| `executor-forward-1` … `-4` | forward cut matrix, shards 0/4 to 3/4 | 277, 276, 274, 275 |
| `executor-rollback-1` … `-4` | rollback cut matrix, shards 0/4 to 3/4 | 263, 263, 303, 303 |

These were measured with `suite_groups.py run` under `nice -n 10`, four groups at a time on the
16-core host (an upper bound of the time alone), in the `wt/hostred2a` worktree with the SDK, the
desktop payloads and the Win32 stores built. Groups of these four modules build in per-run temporary
folders, and same-module groups ran side by side in that measurement without failure.
`scripts/test/host_kernel_tests.sh` runs the executor as its groups (`--native-layout`).

The longest group is 569 s, about 37 % below the bound, which leaves room for a
loaded host; group times are recorded in `measured_seconds` of the manifest and
should be re-measured when a group nears 750 s. The presenter rows were re-measured on 2026-12-23 (fx-hostred,
`nice -n 19`, with the release QEMU suites on the same host). The former `presenter-core` had grown to 495 s,
with its two long tests in one group, so it is split into `presenter-core-1` and `presenter-core-2`. `presenter-core-2` was measured again on the merged tree with the two retained DOS session tests, under the same load (319 s). Running a whole module in one
command (`python3 -B -m unittest tests.host.test_hlmenu6`) still works and is
what a slow-host sweep must not do.

Running groups side by side. A group is an independent `unittest` process, but
the groups of one module build into the same directory (`build/host/win32/gl`,
`build/host/presenter` and its `fslife` subtree, `build/host/hlmenu6`), so
**groups of one module run one after another**. Groups of different modules use
different directories; one pair (`hlmenu6-user-b` with `presenter-fslife-4`)
was run side by side with both passing, which is the only parallel evidence.
Under that pair `test_round5_user` took 521 s and the lifecycle group 317 s,
the same as run alone. Keep the lane limits: at most two runner processes at once, each under the
memory cap of the workstation scope, `nice -n 19`, 15 minutes per command (kill
a stuck group and report it as a finding, do not retry it silently).

fx-hostred2c (2026-12-24) added `tests.host.desktop.test_resize` (24 tests, one per resizable native window, each
building its own binary in a per-run temporary folder under `build/host`): 646 s alone and 811 s in the parallel
sweep of 2026-12-23, over the 600 s target. Its two groups were balanced from the per-test `TIME` lines (22 to
44 s each) and measured one after the other with `suite_groups.py run` under `nice -n 10` in the `wt/hostred2c`
worktree:

| Group | Contents | Measured (s) |
| --- | --- | --- |
| `resize-1` | layout, tasks, ciuknote, wordpad, paint, regedit, music, mplayer, help, logview, quickview, viewer, terminal (13) | 327 |
| `resize-2` | briefcase, sysmon, sysinfo, control, printers, files, mail, games, serial, schedtask, ciukide (11) | 315 |

The sweep of the integrated tree at 96ea4bd46 (2026-12-24) found six more
test defects:
- The `g6-counting` frame of `tests/host/desktop/files_properties_test.c`
  showed "calculating... free" in the Files status bar under load. A stack
  print in the fake `space()` showed the query came from `scan_run` (the
  SCAN_REFRESH started by Apply on the label sheet before it), still in flight
  when the test set the volume counting: `sheet()` waits for scans only after
  the caller changed the state. The test now waits before the change
  (`files_test_wait`; every scan kind sets `reading`). Before, 8 of 12
  concurrent runs differed; after, 16 of 16 match the pin.
- In an integration worktree the owner's driver pack under third_party/ is a
  symbolic link, and `driver_pack_io.c` refuses linked roots by design
  (`test_pack_windows98_selection`: `-22`). The NDIS tests (`test_package`,
  `test_loader`, `test_vxd`, `test_isa`) resolve the pack path; links inside
  the pack are still refused file by file, and the refusal itself is tested
  with synthetic links (`package_test.c`, `inf_locale_test.c`).
- `lan2-departure` with `--expect-lost`: the patched dplayx (patch 0053,
  `DP_LoseSession`) queues DPSYS_SESSIONLOST and marks the session lost under
  one lock, and from then on Send answers DPERR_CONNECTIONLOST
  (0x88770168), also before the peer has read the message. The probe failed
  on such a send (`test_host_close_ends_session`, also without load). It now
  accepts DPERR_CONNECTIONLOST in that scenario after the player count was
  reached, and fails if the queue is empty and DPSYS_SESSIONLOST has not come
  within 10 s; any other failed send prints its HRESULT
  (docs/validation/fx-winerec.md).
- `test_tdfx_napalm` ran the third_party/glide3x/ciuki generators without
  `-B`; outside the chain environment they left a `__pycache__` there, which
  stops `host_kernel_tests.sh` at its check for bytecode in third_party. They
  now run with `sys.executable -B`, as in `test_voodoo`.
- `win32.test_hlpaint` requires the new file-paint to be 8 times faster than
  the old one. Each cost is the best of five timings in one run of a binary,
  and the old and new binaries ran one after the other; in the sweep a whole
  run fell in a busy phase (5.9x, against 8.9x alone). Both binaries now run
  twice more, alternating, and the lowest cost of each call is kept: 10.3x
  with 14 busy loops on the 16 CPUs. The 8x requirement is unchanged.
- `census-surface`: `test_inno_setup_4` ended in `harness-error`
  (`FileNotFoundError`). After a wait that ends on its deadline, a stall or
  the cap, the installer's processes still run while `census.run_one`
  collects the result, and the sizes of files listed a moment before (the
  temporary files of setup.tmp) were read with `stat()`. Those reads now
  count a vanished file as empty, a vanished shortcut is skipped, and a
  harness error records the innermost frames (`error_at`) and the extension
  of the missing file, since an `OSError`'s repr does not name it. Inno 4 and
  5 passed 12 of 12 runs, six at a time.

The next sweep (28607ebd9) failed `win32.test_wsh`: its reference-host check
of the WSH timeout gave each `cscript //T:0` and `//T:1` run 12 s, and under
the parallel sweep one Wine start alone took 6.6-12.9 s (even `regsvr32 /s`).
That limit only catches a host that never ends, so it is now 60 s; the checks
that the run ends with exit 1, the timeout message and at least 0.8 s are
unchanged. No other test bounds a full host Wine run below 45 s.

## More suite groups: modules over the unit bound (fx-hostred2b, 2026-12-24)

The parallel host sweep (fx-hostpar, `scripts/test/host_sweep.py`) gives every
unit 900 s. On `80c719bea` ten more modules do not fit, measured alone at
`nice -n 19` test by test (each run bounded at 900 s and resumed at the test in
flight), on a workstation also running other lanes' host tests:
`test_render3d` (about 88 min whole, fx-followups7; its ten parts took
5,885 s here), `win32.d3d9.test_d3dsav` (1,666 s of
tests plus class fixtures), `test_radeon3d` (1,644 s), `win16.test_inst16` (1,281 s),
`test_intel_ddx` (about 1,250 s, one test over the bound by itself),
`win32.test_hlreturn` (996 s of tests plus about 77 s of fixture builds),
`test_ntfs_rw` (980 s) and `test_modeseam` (956 s). `test_hlmenu5` (729 s alone,
852 s in the 8-worker sweep of 2026-12-23) and `test_hlmenu9` (780 s alone,
823 s in that sweep) were already within 10 % of the bound. All ten are now
modules of `tests/host/suite_groups.json`; per-module causes and the evidence
are in `docs/validation/fx-hostred2b.md`.

Two kinds of group entry are new:

- **A module's own parts.** `test_render3d.py` already split itself into ten
  verified parts (`PARTS`, `check_parts()`, `run_part(n)`, fx-followups7; parts
  shard single tests by call range). Its manifest entry names them under
  `"parts": {"list": "PARTS", "check": "check_parts", "run": "run_part"}` and
  each group `render3d-part-N` holds `{"part": N}`. `suite_groups.py check`
  requires every part in exactly one group, the module's own check to report
  nothing and the parts to name exactly the module's discovered tests;
  `suite_groups.py run` runs the group's parts through `run_part`, so the parts
  stay the one definition of the split.
- **A partition of `test_intel_ddx.test_gtt_provider`**, the same mechanism as
  the lifecycle families above: `CIUKI_INTEL_GTT_CHIPS` over the universe
  `test_intel_ddx.gtt_chips()` (`7121`, `7123`, `7125`, `1132`). The test runs
  eight sanitized allocation sweeps (two apertures, four chips; each sweep
  brings up the AGP provider about 350 times and binds and frees about 2,400
  allocations under ASan, 115 to 190 s), after building the sanitized Mesa
  7.11.2 i810 library (158 s when cold): about 1,160 s in one test. The
  variable predates this change; each chip group sweeps both apertures. A split
  by aperture was measured first and rejected: its 64 MiB group took 765 s.

| Module | Group | Contents | Measured (s) |
| --- | --- | --- | --- |
| `test_render3d` | `render3d-part-1` | part 1 of `test_render3d.PARTS` | 580 |
| `test_render3d` | `render3d-part-2` | part 2 of `test_render3d.PARTS` | 581 |
| `test_render3d` | `render3d-part-3` | part 3 of `test_render3d.PARTS` | 610 |
| `test_render3d` | `render3d-part-4` | part 4 of `test_render3d.PARTS` | 608 |
| `test_render3d` | `render3d-part-5` | part 5 of `test_render3d.PARTS` | 573 |
| `test_render3d` | `render3d-part-6` | part 6 of `test_render3d.PARTS` | 574 |
| `test_render3d` | `render3d-part-7` | part 7 of `test_render3d.PARTS` | 630 |
| `test_render3d` | `render3d-part-8` | part 8 of `test_render3d.PARTS` | 574 |
| `test_render3d` | `render3d-part-9` | part 9 of `test_render3d.PARTS` | 557 |
| `test_render3d` | `render3d-part-10` | part 10 of `test_render3d.PARTS` | 601 |
| `test_radeon3d` | `radeon3d-r100` | `test_fullsize_r100`, `test_differential`, `test_firmware`, `test_owner`, `test_resident_heap_lifetime`, `test_target` | 358 |
| `test_radeon3d` | `radeon3d-r100-xga` | `test_fullsize_r100_xga`, `test_precision_not_gated` | 347 |
| `test_radeon3d` | `radeon3d-r200` | `test_fullsize_r200` | 323 |
| `test_radeon3d` | `radeon3d-r200-xga` | `test_fullsize_r200_xga` | 331 |
| `test_radeon3d` | `radeon3d-h1` | `test_h1` | 243 |
| `test_intel_ddx` | `intel-ddx-gtt-7121` | `test_gtt_provider` with `CIUKI_INTEL_GTT_CHIPS=7121` (32 and 64 MiB) | 324 |
| `test_intel_ddx` | `intel-ddx-gtt-7123` | `test_gtt_provider` with `CIUKI_INTEL_GTT_CHIPS=7123` (32 and 64 MiB) | 328 |
| `test_intel_ddx` | `intel-ddx-gtt-7125` | `test_gtt_provider` with `CIUKI_INTEL_GTT_CHIPS=7125` (32 and 64 MiB) | 323 |
| `test_intel_ddx` | `intel-ddx-gtt-1132` | `test_gtt_provider` with `CIUKI_INTEL_GTT_CHIPS=1132` (32 and 64 MiB) | 325 |
| `test_intel_ddx` | `intel-ddx-other` | the other eight `IntelDdx` tests | 89 |
| `test_modeseam` | `modeseam-families` | `test_mode_families`, `test_boot162_sequences_and_parent`, `test_resource_join`, `test_round3_records` | 361 |
| `test_modeseam` | `modeseam-chain` | `test_round3_chain`, `test_round3_rejects_round2`, `test_round2_rejects_round1` | 284 |
| `test_modeseam` | `modeseam-sequences` | `test_desktop_sequences`, `test_user32_sequences` | 306 |
| `test_ntfs_rw` | `ntfs-rw-power-cuts` | `test_power_cut_during_spill_sparse_fill_and_aliases`, `test_power_cut_at_every_write_request` | 431 |
| `test_ntfs_rw` | `ntfs-rw-operations` | the other 54 `NtfsRwTest` tests | 505 |
| `test_hlmenu5` | `hlmenu5-desktop` | `test_desktop_boot164`, `test_round2_pointer_owner`, `test_kernel_black_input`, `test_kernel_geometry_input` | 361 |
| `test_hlmenu5` | `hlmenu5-user` | `test_round2_user`, `test_user_boot164`, `test_raster_batch` | 379 |
| `test_hlmenu9` | `hlmenu9-a` | `test_boot176`, `test_round2_review`, `test_round5_review` | 434 |
| `test_hlmenu9` | `hlmenu9-b` | the other nine tests (rounds 3, 4 and 6, heap exports, fault service, compilation, link, page attribution) | 317 |
| `win32.test_hlreturn` | `hlreturn-round1-3` | the 24 case, unreported-frame, round 2 and round 3 tests | 318 |
| `win32.test_hlreturn` | `hlreturn-round4-5` | the 21 round 4 and round 5 tests | 217 |
| `win32.test_hlreturn` | `hlreturn-round6` | the 11 round 6 tests | 314 |
| `win32.test_hlreturn` | `hlreturn-round7` | the 10 round 7 tests | 320 |
| `win16.test_inst16` | `inst16-1` | `test_is3_acrobat_reader_16_installs_on_windows_3x` and ten short tests | 487 |
| `win16.test_inst16` | `inst16-2` | `test_is3_acrobat_reader_16_own_gate`, `test_wise16_popdemo`, `test_is3_tiptap_two_disks`, `test_acme16_ppview97_installs` | 518 |
| `win16.test_inst16` | `inst16-3` | `test_acme16_cabinet_bootstrap_hands_off_to_32bit`, `test_mssetup_toolkit`, `test_winzip_sfx16_ppview16`, `test_microhelp_sfx_nfs2sea`, `test_wise16_opera` | 356 |
| `win32.d3d9.test_d3dsav` | `d3dsav-cooperative` | `CooperativeLevelTests`, `HeaderTests`, `ImageTests` | 281 |
| `win32.d3d9.test_d3dsav` | `d3dsav-cpu-ddraw` | `CpuPathTests`, `DirectDrawFirstTests` | 553 |
| `win32.d3d9.test_d3dsav` | `d3dsav-parked-retarget` | `ParkedTests`, `RetargetTests` | 553 |
| `win32.d3d9.test_d3dsav` | `d3dsav-window` | `WindowedCapsTests`, `WindowTargetTests`, `SwitchTests`, `H1Tests` | 190 |

Groups of one module still run one after another (each module's groups build
into its fixed folders: `build/host/render3d`, `build/host/radeon3d`,
`build/host/mesa-i810-sanitize`, `build/host/modeseam` and
`build/host/presenter`, `build/host/ntfsw`, `build/host/hlmenu5`,
`build/host/win16/apps`, `build/host/mesa-d3d-ubsan` and
`build/host/win32/d3d9/native-ubsan`). The times above are `suite_groups.py run` of each group alone
(2026-12-24, `nice -n 19`, `timeout 900`), one group at a time per runner and two runners at once on
different modules: the render3d parts beside the per-test timing runs of intel_ddx, modeseam, ntfs_rw,
inst16 and d3dsav; intel_ddx, ntfs_rw and inst16, then the intel_ddx chip groups and radeon3d, beside
modeseam, hlreturn and hlmenu5, then hlmenu9 and d3dsav; other lanes' host tests ran on the same
workstation throughout. The longest group is `render3d-part-7` (630 s), the longest of the others
553 s (`d3dsav-cpu-ddraw`, `d3dsav-parked-retarget`). Some groups depend on a
cache another group of the module or an earlier run fills: the first
`intel-ddx-gtt-*` group builds the Mesa i810 library when it is absent (+158 s),
and the first d3dsav group builds `mesa-d3d-ubsan` when it is absent. `d3dsav-window` holds
`H1Tests`, which skipped here because the core builtin store
(`build/apps/win32/builtin-store.json`) comes from the image build; it sits in
the group with the most headroom.

With fx-hostpar merged, three things follow from these groups (verified on a
copy of `wt/rcmerge` `0b3181154` with this change on top): the sweep chains
`gallium-core` and `win16-apps` name `group:tests.host.win32.d3d9.test_d3dsav/*`
and `group:tests.host.win16.test_inst16/*` instead of the former module units
(a pattern that matches no unit stops the sweep); `host_kernel_tests.sh` runs
the render3d parts loop only without `--without-suite-groups`, as it does the
kernel-loader groups; and `tests/host/test_host_sweep.py` accepts a
`sweep_unit` line of a grouped module (`test_intel_ddx.py`, `test_radeon3d.py`)
as a duplicate of its groups, lets a group wait for the script through an
ordinary chain that holds the script (`gallium-core`), and names units that
exist in its chain examples (`module:test_render3d` and `module:test_hlmenu5`
are groups now). With those edits (`build/codex/hostred2b/hostpar-merge.patch`
in the lane's worktree) `tests.host.test_host_sweep` passes on that copy (34
tests) and `host_sweep.py --list` lists 56 groups.

## Host-test prerequisite and the one-sweep rule (fx-hostprereq, 2026-12-23)

`scripts/test/run.py` needs host evidence before it boots a suite with
`"host_tests": true`, `all`, `f2-all` or a name starting `f1-` to `f6-`. Until
this amendment it always ran `python3 -m unittest discover -s tests/host -v`
itself, serially, with a 2400 s timeout and the `res.LOG_CAP` output bound, and
refused the suite if discovery failed, timed out or overflowed. That bound was
set when 530 tests took about 15 minutes (2026-10-14). On 2026-12-23 single
modules of the same discovery take 450 s (user32), 670 s (Control Panel
accounts) and 840 s (kernel_loader), so discovery cannot finish in 2400 s even
on an idle host: in chain 20 fx-cfgloss was refused after exactly 2400 s, and
f6-net, f5-titles, fx-batchpause, fx-dosclose and fx-cfgloss, all required
release gates, had not passed in chains 18 to 20. The release flow already
has the evidence: the required gate `host-sweep` (`nice -n 19 make test-host`,
bound to `source_commit`) runs this discovery and more.

**One-sweep rule.** The final tree's host sweep is run once, on a clean
checkout, and recorded; every host_tests suite of that commit then uses the
record instead of running discovery again:

1. `nice -n 19 make test-host` on the clean checkout of the release commit,
   with HEAD saved before it and the tree checked clean and HEAD unchanged
   before and after it (a record is the recorder's claim; nothing re-checks the
   sweep later);
2. `python3 scripts/release_gates.py record --gate host-sweep --result PASS
   --by lead --source-commit "$H" --disk-sha256 ... --iso-sha256 ...
   --output <sweep log>` (only `source_commit` binds this gate);
3. the QEMU suites, from the same clean checkout.

**When the runner uses a record** (`run.host_sweep_evidence`, which calls
`release_gates.host_sweep_record`). All of these must hold, otherwise the
runner runs discovery exactly as before (same command, timeout, log cap and
refusal texts; a timeout refusal adds one line naming the one-sweep order):

- the checkout is clean: `git status --porcelain --untracked-files=normal`
  prints nothing, so there is no tracked change against HEAD and no untracked
  file that git does not ignore (`.gitignore`, `.git/info/exclude` and the
  global excludes file; ignored build outputs under `build/` are allowed). The
  run root must be the top of its own checkout, and no tracked file may be
  marked assume-unchanged or skip-worktree (`git ls-files -v`), since git
  status cannot show an edit to such a file (review rv-hostprereq Low 2).
  This is the definition `scripts/push_release.py` `clean_tree` uses, and the
  runner's `git_identity` now passes the same explicit mode, because a
  `status.showUntrackedFiles=no` setting otherwise hides untracked files even in
  porcelain output ([git-status](https://git-scm.com/docs/git-status):
  `--untracked-files`, `--porcelain`; [gitignore](https://git-scm.com/docs/gitignore));
- HEAD is a full 40-digit commit;
- `config/release-gates.json` has a `host-sweep` gate of kind `host suite`;
- no record under `build/release-evidence` is invalid (an invalid record could
  be a newer verdict, and it blocks `release_gates.py report` anyway);
- the record that `report()` would select for this commit is PASS:
  `latest_record` takes the newest valid record of the current host-sweep
  definition (`definition_sha256`) and this `source_commit`, so a later FAIL,
  INCOMPLETE or NOT RUN withdraws an earlier PASS, and a record of another
  commit or of an edited gate definition never counts. `report()` and the
  runner share `load_records` and `latest_record`; the validation is not
  duplicated.

The suite's results then carry `host_probe` = `{"outcome": "pass", "source":
"host-sweep record", "record": <path>, "record_sha256": <SHA-256 of the
validated record.json bytes>, "source_commit", "recorded_at",
"definition_sha256"}` instead of the discovery output, and the runner prints
one `HOST:` line naming the record (or why none was usable). A discovery
timeout refusal now ends with one line naming this alternative. The pending
cases' `host_tests` rule (above, fx-secusers2) is unchanged: `report()` still
counts a pending case only through the host-sweep record of the report's
commit.

Python's `subprocess.run` kills the child and raises `TimeoutExpired` when the
timeout expires ([subprocess](https://docs.python.org/3/library/subprocess.html#subprocess.run));
the runner owns that child through `runner_lifetime.run` as before.
Host coverage: `tests/host/test_runner.py` (`RunnerTests.test_host_*`,
`HostSweepCleanCheckoutTests`) and `tests/host/test_release_gates.py`
(`GateTests.test_host_sweep_record_*`).

## Parallel host sweep (fx-hostpar, 2026-12-23)

`make test-host` (the release gate `host-sweep`, `nice -n 19 make test-host`)
used to run four commands one after another: `host_kernel_tests.sh`,
`tests/loader_stub/test_static.py`, `python3 -m unittest discover -s tests/host`
(about 775 modules in one process) and the font discovery. Single modules take
450 to 840 s and the serial target ran far longer than the release chain
allows. `scripts/test/host_sweep.py` now runs the same tests as bounded units in
parallel and fails exactly when one of them fails, errors or hangs.

**Units.** `python3 scripts/test/host_sweep.py --list` prints them (unit,
chains, estimate):

- `script:host_kernel_tests.sh`, run as `host_kernel_tests.sh
  --without-suite-groups`: with this flag the script leaves out the
  kernel_loader groups (the sweep runs them) and does not run the invocations
  that only repeat a sweep unit (see "Deduplicated script" below); it still
  runs `suite_groups.py check`. Without the flag the script is unchanged. The
  script stays one unit: its sections share `build/host` products (pools,
  fixtures, the H57 qualification) and run under `set -e`, so a split would need
  each section's inputs proven first; its bound is below;
- `script:loader_stub` (`python3 tests/loader_stub/test_static.py`);
- `module:<name>`, one per module that `unittest discover -s tests/host`
  collects, named as discovery names it (`desktop.test_desktop`,
  `win32.user32.test_user32`). The list is read from the directory tree by the
  rules of `unittest/loader.py` (`TestLoader.discover`, `_find_tests`,
  `_find_test_path`, `VALID_MODULE_NAME` of the host's Python 3.14): files whose
  name is a valid identifier matching `test*.py` (`fnmatch`, case sensitive on
  POSIX), directories only when they are packages (`__init__.py`), a package
  with `load_tests` loaded through it and not entered, a package `__init__`
  holding more than a docstring loaded for its own TestCases. No test module is
  imported to list them (their imports build things). Each unit runs
  `host_sweep.py --run-module <name>`, which loads the module as discovery
  does: `sys.path` = `[tests/host, <repository root>, ...]`, `sys.argv` of
  `python3 -m unittest discover -s tests/host`, the module imported by its
  discovery name (an import failure, `SystemExit` included, is a failed test;
  `SkipTest` a skip), a package marked as loading so that its `load_tests` may
  call `loader.discover`, `loadTestsFromModule(module, pattern='test*.py')`
  (so `tests/host/desktop/test_desktop.py`'s `load_tests` sees the discovery
  pattern), and unittest.main's runner settings (verbosity 1, warnings
  `default`). A module without tests passes, as it adds nothing to a whole
  discovery;
- `group:<module>/<group>`, the groups of `tests/host/suite_groups.json`
  (`suite_groups.py run`); the modules listed there run only as their groups,
  each exactly once in the sweep;
- `discover:font` (`python3 -B -m unittest discover -s tests/host/font`;
  `tests/host/font` is not a package, so the main discovery never enters it).

`--check-coverage` compares the module units (and grouped modules) with the
modules that unittest's own discovery loads, recorded in a child process that
imports everything (its `TMPDIR` a scratch folder under `build/host/sweep`,
removed afterwards), and fails on any difference. A module that raises
`SkipTest` at import counts as loaded (discovery turns it into one skipped
test, class `ModuleSkipped`, `unittest.loader._make_skipped_test`); a package
discovery imports without any test may have a unit or not, as it contributes
nothing.

**Workers and bounds.** `CIUKI_HOST_JOBS` workers (default
`min(12, nproc - 2)`, at least 1) and `CIUKI_HOST_TIMEOUT` seconds per unit
(default 900, the 15-minute command rule; every group of `suite_groups.json`
was measured below it). Each unit runs in its own session (`setsid` through
`subprocess.Popen(start_new_session=True)`); a unit over its bound is killed
with SIGKILL to its process group, every process of its session and every
descendant found through `/proc/<pid>/stat` (ppid, pgrp, session), and counts
as `TIMEOUT`. Processes a unit leaves running after it exits are killed the same
way and noted in its log. The sweep is also a child subreaper
(`prctl(PR_SET_CHILD_SUBREAPER)`): a helper that leaves its unit's session and
outlives its parent is re-parented to the sweep instead of the user's systemd,
and every such orphan still alive when the sweep ends is killed and named in
the summary (the run below found two `sleeper helper` processes of
`test_runner_interrupt` that had escaped this way). Once a unit's leader has
been reaped, its descendants are looked for only from processes still in its
session or process group (Linux does not reuse a PID while it is a session or
group ID), never from the freed PID. The unit start and its entry in the
running set happen in one locked section that first checks for a stop, so a
unit is either killed by a stop or never started; the locks are reentrant and
the signal handler only raises (the stop runs afterwards, and a second signal
during it is ignored).

`tests/host/host_sweep.json` `bounds` gives `script:host_kernel_tests.sh` its
own bound, 21,600 s, set from a measurement on 2026-12-24. The script ran alone
on the merged tree with `--without-suite-groups`, in four runs, because `set -e`
stopped it at two test-model findings that were then fixed:

- lines 1–1090: 3,449 s, stopped at the dosvm default group;
- lines 1560–1780: 3,522 s;
- lines 1781–1859: 835 s;
- line 1860 to the end: 3,912 s.

The `dosvm_test.c` groups and the remaining lines up to 1560 were rerun
separately. In all the script takes about 12,500 s alone. Under the sweep it
shares the CPUs with eleven other workers for the first two to three hours, so
the bound is about 1.7 times the alone figure. The script is now the sweep's
longest unit and sets its length. `measured_seconds` holds 12,500, so the
sweep starts it first.

The environment passes through unchanged except `TMPDIR`: every unit gets
`TMPDIR=build/host/sweep/t`, emptied and created by the sweep at the start and
removed at the end (a short fixed name: two tests bind `AF_UNIX` sockets under
it, whose paths are limited to 107 bytes, so a per-run name broke them in the
`~/Desktop/CiukiDEV` worktrees; one sweep per tree), so that 8 to 12 units at once do not fill the `/tmp`
tmpfs, whose pages count against the memory scope (the script itself already
exported `TMPDIR=build/host`). stdin is `/dev/null`.

**Chains.** Units that write the same fixed `build/host` paths must not run at
the same time. A chain in `tests/host/host_sweep.json` is a set of units of
which at most one runs at once (a unit may be in several chains); each chain
states its reason. The groups of one module form one chain (they share the
module's build directory, see "Running groups side by side" above). A chain
with a `hub` is weaker: the hub never runs beside another member, the other
members wait until the hub has run (a waiting hub is not starved) and then
run in parallel with each other. The chain `host-kernel-script` has the script
unit as its hub and as members every discovery module that the script (or a
shell script it names) still runs under `--without-suite-groups`, by
`tests/host/<path>.py`, `unittest discover -s tests/host... -p <file>` or
`tests.host.<name>`: the two copies would write the same paths at the same
time, while two different members do not conflict through the script. The
member list is derived from the script text at each run (`modules_run_by`), so
it follows the script; `sweep_unit` lines, comment lines and the script's own
mode-argument blocks (`if [[ ${1:-} == --x ]]`, which never run under the
sweep) are not read. Because the hub runs these modules inside its own
process, a unit that shares an ordinary chain with the hub or with one of them
must not run beside the hub either: `build_units` adds the units of every such
chain to the hub's members (today `native-layout`, through the script's
`host_kmod_tests.sh` run of `test_native_layout_contract`;
`gallium-core-sanitize`; `gallium-core`; `optical-fixtures`). Two more hub
chains come from the round 2 audit of the modules the script no longer runs,
against what it still writes: `host-kernel-script-paths`
(`test_netlog_recv` builds the script's own `build/host/netlog_test`;
`win32.test_kernel32` writes `build/host/optical` as `host_ata_build` does;
`security.test_dos_identity` runs the DOS scripts and VM pool builders of the
script's dosvm block into `build/host/vm`; `test_games_disk` runs the real
DOS image build, which reads `build/unified-dos/fork-qualified.json` and the
fork builds under `build/host/dos/h57`, both removed by the script's
`run_unified_file.sh` at its start and written again at its end) and
`audio-symbol-scan`
(`test_play_observer`, `security.test_devices` and `test_kernel_boot_statics`
compile production audio drivers into temporary folders under `build/host`,
which the audio symbol checks of `tests/host/audio/run.sh` scan for foreign
definitions). A hub may not be an ordinary member of another hub chain
(`build_units` refuses it); should the chains still leave no runnable unit
while none runs, the sweep ends and lists the rest as NOT RUN instead of
waiting. The other chains come from the fixed `build/host` paths
that more than one module writes (a grep of every module for `build/host/...`
constants, then a reading of each shared directory: modules that only make a
parent directory, use `tempfile` inside it or a private subdirectory, as the
security modules' `fat-<module>` sets, are not chained), and from the run
below: `group:...test_kernel_loader/kernel-loader-imports` failed with
`ValueError: builtin SHA256` while `win32.audio.test_audio` and
`win32.media.test_media` were running `scripts/win32/builtins.py build()` too,
and passed alone (274 s), so the `builtins.build` callers form the chain
`win32-builtins`. A free worker takes
the runnable unit with the most remaining work (its own estimate, or the
remaining estimate of its longest chain): estimates are the previous run's
times (`build/host/sweep/timings.json`, not checked in), the `measured_seconds`
table of `tests/host/host_sweep.json` and the groups' `measured_seconds`.

**Output.** The path of the run's log directory
(`build/host/sweep/<UTC stamp>/`) first, then one line per finished unit
(`PASS|FAIL|TIMEOUT|ERROR <unit> <seconds>s`; `ERROR` is a unit killed by a
signal or one that could not start), then a summary: units by status, tests
run, failures, errors and skips (the sum of every `Ran N tests` / `OK|FAILED
(...)` block in the unit logs; the C programs of the script print none), wall
time, the ten slowest units and, for each failing unit, the last 40 lines of its
log. Each unit's whole output is in its own log; `summary.txt` and
`results.tsv` are written beside them. The exit status is 0 only when every unit
exited 0. `host_sweep.py --only FILE` runs only the units a file names (one unit
name or `fnmatch` pattern per line), with the same chains, for example the
failing units of a previous run; an interrupted sweep (SIGINT, SIGTERM,
SIGHUP) kills its running units, waits (bounded) for their results, prints the
summary, keeps the times of the units that finished and exits 130. Only the
three newest run directories are kept under `build/host/sweep/` (a run leaves
about 25 MB); older ones are deleted when a run starts.

**Deduplicated script (round 2, review rv-hostpar decision 1).**
`host_kernel_tests.sh` defines

```bash
sweep_unit() { if ((suite_groups_external)); then printf 'SWEEP UNIT %s\n' "$*"; else "$@"; fi; }
```

and prefixes with it exactly the invocations that are duplicates of a sweep
unit: a whole discovery module or a test-name/`-k` subset of one, loaded as
the unit loads it (`unittest discover -s ... -p <file>`, `-m unittest
tests.host.<name>`, or `python3 tests/host/<m>.py` whose `__main__` is a plain
`unittest.main()`, or which runs its checks at import and reads `sys.argv` only
as `'--x' in sys.argv`), with no mode argument and no environment prefix (201
lines). Under `--without-suite-groups` such a line prints `SWEEP UNIT <command>`
and does nothing else; without the flag it runs the same command with the same
arguments and exit status, as a plain statement, so `set -e` and the group ERR
traps behave as before. Not prefixed: the 21 modules whose unit loads no test
or fails to import (a custom `main()` without a TestCase, or `argparse` at
import: the script is their only real run), mode-argument runs, modules with an
`argparse` or `sys.argv` dispatch before `unittest.main()`, a module a later
line needs (`win32.test_heap_observation` builds the binary the next line
runs), C builds, shell suites and helpers. `tests/host/test_host_sweep.py`
checks that every prefixed line is such a duplicate (by its form and by the
module's AST), that every discovery module a kept default-path line names is on
an allowlist with its reason, and that no kept line reads a `build/host` file
that the script itself does not write, apart from six listed products of kept
lines.

**Measured (2026-12-23, round 1 design, 8 workers, `nice -n 19`, a 6 GiB
memory scope).** 791 units in two invocations (6,700 s and 2,651 s of wall
time); the script unit stopped at line 386 (`set -e`, a red test) after
6,391 s, so the run measures neither the whole script nor a whole sweep, and no
wall time for a complete sweep is claimed here; the round 2 deduplication was
not run as a whole sweep either. Modules that pass alone just under 900 s time
out under this load (`desktop.test_window_model`: 841 s alone, TIMEOUT with 8
workers); like the modules that are longer than the bound even alone, they need
groups in `suite_groups.json`.

Sources: [unittest test discovery](https://docs.python.org/3/library/unittest.html#test-discovery)
and [load_tests protocol](https://docs.python.org/3/library/unittest.html#load-tests-protocol);
`Lib/unittest/loader.py` and `Lib/unittest/main.py` of the host's CPython 3.14
(`/usr/lib/python3.14/unittest/`); [subprocess.Popen](https://docs.python.org/3/library/subprocess.html#subprocess.Popen)
(`start_new_session` runs `setsid()` in the child);
[setsid(2)](https://man7.org/linux/man-pages/man2/setsid.2.html),
[killpg(3)](https://man7.org/linux/man-pages/man3/killpg.3.html) and
[proc_pid_stat(5)](https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html)
(fields 3 state, 4 ppid, 5 pgrp, 6 session);
[PR_SET_CHILD_SUBREAPER(2const)](https://man7.org/linux/man-pages/man2/PR_SET_CHILD_SUBREAPER.2const.html)
(value 36 in `<linux/prctl.h>`; orphans go to the nearest living subreaper; not
inherited by children); [AddressSanitizer](https://clang.llvm.org/docs/AddressSanitizer.html)
("The leak detection is turned on by default on Linux") and compiler-rt
[`sanitizer_flags.inc`](https://github.com/llvm/llvm-project/blob/main/compiler-rt/lib/sanitizer_common/sanitizer_flags.inc)
(`detect_leaks` defaults to `!SANITIZER_APPLE`), for the two modules whose
`__main__` sets `ASAN_OPTIONS=detect_leaks=1` before `unittest.main()`
(`test_intel_ddx`, `test_s3virge_ddx`; a leaking `-fsanitize=address` program
reports the leak with `ASAN_OPTIONS` unset, x86_64 and `-m32`, on this host).

Host coverage: `tests/host/test_host_sweep.py`.
