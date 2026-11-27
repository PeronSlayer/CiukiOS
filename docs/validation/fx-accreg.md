# fx-accreg: acceptance regression investigation

Research and implementation started 2026-11-25 (workstation `date` checked).
Directive: `docs/directives/fx-accreg.md`, including the continuation round 2
lead note (38 lines, read completely).

## Evidence and research before implementation

The read-only evidence root is
`/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-t23`.
All nine named failures used image
`e1452a33f7c6458d8af79773a28190c0ca71a53879640b553ec810723f91e96e`,
build `c4ceefb9bf5b`.

Primary sources checked online:

- [Microsoft dialog keyboard interface](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations)
  and [classic ListView incremental search](https://devblogs.microsoft.com/oldnewthing/20240408-00/?p=109627/):
  Tab moves focus among eligible controls; typing searches the focused list.
  The repository's `docs/design/keyboard-navigation.md` deliberately uses
  visible layout order for native widgets. Preserve that behavior and correct
  acceptance stimuli when they still assume registration order.
- [NetSurf user guide, Download window](https://www.netsurf-browser.org/documentation/guide.html#DownloadWindow):
  receiving uses temporary storage. CiukiOS's existing download policy
  requires Cancel and transport failure to discard staging. This is the RISC OS
  frontend's guide, not a specification of CiukiOS keyboard shortcuts.
  Compare with the pinned 3.11 core and the actual Ciuki frontend.
- [RFC 9112 section 6.3](https://www.rfc-editor.org/rfc/rfc9112.html#section-6.3):
  an incomplete declared body is an error. Keep transport-error handling and
  the independent disk absence check; a terminal record must follow cleanup.
- [Linux v6.12 poll implementation](https://github.com/torvalds/linux/blob/v6.12/fs/select.c),
  `do_poll`/`poll_schedule_timeout`: readiness and an explicit timeout bound
  a wait. A background worker that signals neither a watched fd nor a timer
  cannot wake an infinite poll. REGISTRY already declares a 50 ms worker
  poll bound; calculate it after starting work, preserving commit backoff.
- [X.Org VESA driver manual](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man4/vesa.4.html):
  VESA mode changes use the BIOS provider. Compare with Ciuki's existing
  `fullscreen_mode` success producer; neither entry into full screen nor a
  desktop round trip is required for every subsequent mode change.

The owner's local Windows 98 Resource Kit was also read at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkapph_3.htm:177`:
keyboard focus moves with Tab, list selection with arrows, property sheets
with Ctrl+Tab. No proprietary text or media was copied into the repository.

The directive itself names no URLs or external specifications. Further
source comparisons and final verification are recorded below as the
investigation closes. No QEMU or image build is part of this worktree task.

## Initial findings

- Uninstall runs `7d0d8faf`, `898b7934`, `61cde4e2`, `c7643ae0`: inventory
  records are present; selection records never appear after two Tabs.
  `d008da73e` introduced layout-order navigation. From Control Panel, two
  Tabs now reach the page tabs; a third reaches the program list.
- Self-test `1b0426f0`: `dos.fullscreen_101h` reports `restored=0` despite
  a successful restore of mode 324. The guest automatically enters full
  screen before the check's explicit entry, invalidating its local snapshot.
  Registry backup's worker starts but no answer arrives within the check.
  REGISTRY is asleep in its readiness wait while the request waits for it.
- Downloads `868ed5b2`, `c883e149`, `49d169b7`: the receiving UI moved to
  Downloads (Ctrl+J) in `fae95d203`; Escape alone no longer cancels a
  receiving download. The disk failures retain `.netsurf-ok8qs7`. A
  read-only FAT walk of the canonical input finds no `.netsurf-*` file,
  excluding a pre-existing staging file in that image. Terminal records in
  the frontend currently precede history persistence and staging release.
- Extender `0bf55613`: fullscreen entry is mode 3, then a successful
  `fullscreen_mode ... mode=257 result=0` and `GWPROOF result=pass` appear.
  The test incorrectly requires a second entry record for an in-place mode
  change (`53d798523`, later extended by `751130545`).

## Attribution and fixes

| Group | Introducing change and mechanism | Change in this worktree |
| --- | --- | --- |
| Uninstall (four cases) | `d008da73eb3f7c454f48b04481c672207e9e5221` (`fx-tabnav`): layout order replaced registration order. The selection producer in `apps/control/app.c` remains present. Failure screenshot `7d0d8faf/screen-fail.ppm` visibly focuses Install/Uninstall, not the list. | Three Tabs reach the list. Preserve the exact kind/name/removable selection guard, confirmation and independent removal checks. A real Control Panel keyboard replay reads the Tab count from all four suite cases. |
| Self-test DOS VESA | `a7df6bae681fc903373a98b183ca0f72557e1b90` (`fx-dosvideo`): VBE discovery itself enters physical full screen. `fullscreen_round` then snapshots the DOS framebuffer as if it were the desktop; enter returns success because ownership is already held. | Snapshot the desktop before requesting the DOS Box. Compare both returns with that baseline. The host fixture now enters VBE automatically before the explicit enter, and a deliberately wrong restore still fails. |
| Self-test registry | `2f6f9254b` (`fx-w32fix` round 3) starts asynchronous backups and adds a worker poll deadline. The outer loop still calculates its deadline before serving the new request. The infinite-wait mechanism originated in `545a2d887`. | Recompute service deadlines immediately before polling, after starting/parking work. Preserve failed-commit backoff, a tighter outer deadline, stream deadlines and truly idle infinite waits. A production service-loop replay starts a new job with an originally infinite budget. |
| NetSurf receiving Cancel | `fae95d203e6fc56ef3271708e91401d5a7ef4f4c`: receiving downloads moved to Downloads; Escape in the page means Stop, not Cancel download. Screenshot `868ed5b2/screen-fail.ppm` shows the ordinary browser with the Ctrl+J status hint and no modal dialog. | Both suites open Ctrl+J, use Down to focus the selected row, and Delete to cancel that live download. The production callback harness performs those actual keys. |
| NetSurf disk cleanup | The premature terminal log already existed in `f62587b9f`; `fae95d203` inserted synchronous download-history persistence between that log and `download_release`, making the window much larger. The runner correctly stops on its terminal record, before cleanup can execute. | Publish transport-error, completed-Save Cancel, saved-file completion and terminal flush-error records after release. Preserve retryable Save errors and cooperative worker cancellation. A write-boundary assertion checks absence of staging at terminal publication. |
| Extender VESA wait | `53d798523` introduced in-place `fullscreen_mode` records; `a7df6bae6` enters at discovery (mode 3), before setting 257. The entry producer was never removed; the expected sequence changed. | Accept a successful entry or successful in-place mode change, retaining VM/generation binding, exact mode 257, non-desktop screenshot, both fixture verdicts, return and cleanup gates. Negative controls reject failed/malformed/wrong-mode records and the second fixture's wrong VM/generation. |

The latest successful acceptance image cannot be established from the
retained `*/result.json` files in either
`/home/peronslayer/Desktop/CiukiOS/build/test-runs/acc-t23` or the named
evidence worktree: neither contains a passing result for these nine cases.
Historical records `docs/validation/fx-acc27.md` and `fx-acc28.md` describe
older failures and host repairs, not a subsequent passing acceptance run.
Consequently the changes above are attributed by `git log -S`, `git log -p`,
producer comparison and failing host reproductions, not a claimed QEMU
bisect or an invented last-good image. The nine named failure runs remain
the runtime baseline.

Further extender evidence: `0bf55613/serial.log:1302` reports program
return and then clean VM teardown after GWPROOF; no PMWPROOF record exists.
The prior host replay at the same evidence worktree's
`build/host/dos/extenders/dproof.log` contains both fixtures and final
`exec_pending=0 shell_idle=1`, but that replay omits `--hold` and does not
poll the desktop's close-on-exit status between batch lines. It is not
evidence that the desktop completed the entire acceptance batch.

Class audit: `dosvm_shell_idle` accepts any monitor idle wait after an EXEC
return, including HLT and INT 2Fh/1680h between batch commands. Its own
audio-retirement counterpart explicitly excludes those waits. The
[Intel SDM HLT definition](https://cdrdv2-public.intel.com/671200/325462-sdm-vol-1-2abcd-3abcd.pdf)
defines waiting for interrupts, not command completion. FreeCOM's
[command interpreter](https://github.com/FDOS/freecom/blob/master/shell/command.c)
is the upstream shell reference; the repository's pinned implementation and
existing prompt tests identify INT 28h and BIOS keyboard input as its input
boundary. Record the kind of the latest wait privately and require an input
wait before declaring the shell ready. Keep the hardware/QEMU rerun to
verify that this removes the premature close in the actual two-program batch.

This class defect dates to `e8a72b00f`'s broad shell-idle heuristic, rather
than a removed VESA record. The exact timing change that exposed the
premature close in this image is not established by the serial log. The
new host reproduction fails inside an actual cooperative-yield sleep with
the old code. The correction marks only INT 28h/keyboard waits as input;
HLT/1680h remain valid scheduling hints and keep all their existing wake
behavior. No arbitrary grace period or memory limit is introduced.

## Round 1 host evidence

Host jobs run sequentially at niceness 19. Per the task's sandbox
exception, caller ASan options use `detect_leaks=0`; existing hardcoded
LeakSanitizer settings are preserved. The kernel/i386 adapter is deferred
to the lead. No public ABI/SDK header or vendored source is changed, so
the conditional ABI regeneration and vendored-symbol checks do not apply.
No panic path is added.

| Command | Result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.test_accreg tests.host.test_selftest` | PASS: 16 tests, including real Control Panel focus/selection, service-loop deadlines, both fullscreen record forms, automatic VBE entry and the negative restoration control. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.netsurf.test_download.BrowserDownloads.test_offline_callbacks_and_dialogs` | Fails before at staging absence during terminal publication; PASS after. Real callback table, Save retry, Downloads keyboard Cancel, disconnect, quota, cancellation during copy/fsync and process teardown. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm-doswinlag` | Fails before inside a non-input sleep; PASS after, five groups. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm` | PASS: all 24 groups, zero failed; includes launcher lifecycle, PIF, fullscreen return, VGA, scheduler, presentation and guest EXEC. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.test_acceptance tests.host.test_dosproof tests.host.security.test_registry_checker` | Not green: 195 tests, one failure, six error records, one skip. Two socket EPERMs; four subcase errors and one failure in two unchanged DOS-output timeout tests. Registry Checker passes its 328 assertions. |

Nine socket-free browser download runner/oracle tests and all five
UBSan/native download storage tests also pass (including 32 MiB streaming,
hashes, worker cancellation, cleanup and modal Save). The production
REGISTRY coordinator compiles for i686 separately. Exact commands and logs
are in the worktree handoff `build/codex/accreg-report.md`.
The final self-test rerun passes all 13 tests; static acceptance validation
reports all 84 acc-t23 cases valid, and `git diff --check` passes.

At the end of round 1, the two existing failures were
`tests.host.test_dosproof.OutputTests.test_minute_snapshot_cadence_times_out_naming_the_gap`
and `test_stalled_capture_or_publication_times_out_without_quitting`.
Their test file, acceptance engine, output oracle and gameplay generator
were unchanged in round 1. Neither these failures nor the sandbox exclusions
were claimed as passes. Round 2 below resolves the two test failures.
The two timeout tests also failed in a round 1 isolated run with the same
one failure/four subcase errors.

## Lead runtime rerun

After review/integration and the canonical build, rerun these exact cases
on that image, keeping its SHA-256 with the evidence:

```bash
bash scripts/test/acceptance.sh --image build/f0/ciukios.img \
  --case acc-uninstall-dos --case acc-uninstall-dos-custom \
  --case acc-uninstall-win32 --case acc-uninstall-bundled \
  --case acc-selftest \
  --case beta-download-cancel --case beta-download-truncated \
  --case beta-download-cancel-save --case acc-dos-extenders
```

Also rerun all nine `beta-download` cases for saved-file publication,
full/duplicate/denied errors and retry. The report lists the exact
outside-sandbox LeakSanitizer, kernel/i386 adapter and socket-test commands.
No new design/owner decision is requested. Full two-extender desktop
completion and runtime disk durability remain lead checks, not host claims.

## Round 2: remaining DOS-output host failures

The two timeout tests above stop at the instant the play deadline expires.
Since `34091423e` (`fx-cxaccrun`), the production acceptance engine first
requests an Alt+Print+T task dump and waits for its matching end record or
`DUMP_HOST_SECONDS` before publishing the original failure. Their fake QMP
accepts the request but emits no dump; both tests therefore inspect a pending
diagnostic phase, rather than the eventual failure. The engine's existing
timeout-dump tests already cover successful dumps, missing dumps, and QMP
errors. This is a stale host expectation, not evidence of a missing play
deadline or permission to shorten the runtime diagnostic collection.

Primary-source comparison before the round 2 edit:
[Linux SysRq documentation](https://www.kernel.org/doc/html/latest/admin-guide/sysrq.html)
defines Alt+SysRq+T as a task-information dump; it does not imply completion
when the input command returns. Python's
[monotonic clock documentation](https://docs.python.org/3/library/time.html#time.monotonic)
defines elapsed time by clock differences. Keep the production bounded
collection, and advance the tests' synthetic host clock through that separate
bound. Assert that the original audio failure is pending before the bound,
the dump is marked timed out afterwards, and all original audio/cadence
failure assertions still hold. No guest/kernel behavior changes in round 2.

The continuation's references to upstream GPU ports and xddx/DRM lanes have
no corresponding work or remaining interface in this acceptance directive
or its handoff. This lane needs no interface from those ports.

Round 2 verification runs sequentially with `ASAN_OPTIONS=detect_leaks=0`
and `nice -n 19`, preserving existing hardcoded sanitizer settings:

| Command | Result |
| --- | --- |
| `python3 -B -m unittest tests.host.test_dosproof.OutputTests.test_minute_snapshot_cadence_times_out_naming_the_gap tests.host.test_dosproof.OutputTests.test_stalled_capture_or_publication_times_out_without_quitting` | Before the edit: one failure and four subcase errors. After: both tests pass, including all four sink/dwell combinations. |
| `python3 -B -m unittest tests.host.test_accreg tests.host.test_selftest tests.host.test_acceptance tests.host.test_dosproof tests.host.security.test_registry_checker` | 211 tests: zero assertion failures, two sandbox loopback-socket EPERM errors, one existing skip. Registry Checker passes all 328 assertions. Not claimed green. |
| Socket-free selection of `tests.host.test_acceptance`, `tests.host.test_dosproof`, `tests.host.test_browser_download` | PASS: 201 tests, one existing skip. Only the three exact loopback-socket tests are excluded by the invocation; no repository skip is added. The full invocation and exclusions are in `build/codex/accreg-report.md`. |
| `bash scripts/test/host_kernel_tests.sh --dosvm` | PASS: all 24 groups, zero failed; includes batch completion, launcher/PIF/closure, scheduler, VGA/fullscreen return and guest EXEC. |
| Six NetSurf offline-callback/native/UBSan tests, exact command in the handoff | PASS: real callback/keyboard Cancel and terminal cleanup, native free space, worker cancellation, 32 MiB hashes, FAT/cache throughput and modal Save. |
| `python3 -B scripts/test/acceptance.py validate acc-t23` | PASS: all 84 cases valid, no VM or image build. |
| `git diff --check` | PASS. |

The round 1 DOS-output failures are resolved. The remaining lead checks
are LeakSanitizer, the H1 adapter, loopback HTTPS and runtime acceptance on
the new canonical image. No owner decision or cross-lane interface is
needed. The earlier evidence limits and exact acceptance case list remain
in force.
