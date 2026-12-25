# fx-dosc: a desktop DOS Box keeps its C: across sessions

fx-dosperf amendment 8 adds the FreeCOM preallocation sequence omitted by
the earlier append-only models. A 60 MiB COPY with exactly 34,683 free 4 KiB
outer clusters completes 35 capacity drains: journal 126,259,200 bytes,
physical writes 126,879,744 bytes, replayed payload 62,914,560 bytes. The
inner FAT census finds no lost clusters or cross-links; 3,874 outer clusters
remain free. A real outer-space shortage preserves the pending batch and
old frontier; freeing space permits a same-session commit and clears `full`.
ENOSPC no longer permanently revokes writes. Quota and device-error limits
remain enforced. See [amendment 8 research and measurements](fx-dosperf.md#amendment-8-retry-amplification-and-free-space)
and `build/codex/fx-dosperf9-report.md` for functional results and nonzero
sanitizer/runner statuses; these are host measurements.

fx-dosperf amendment 5 qualifies one 12 MiB open file through the pinned fork,
IFS, VM provider/read cache, journal and fragmented outer FAT32. Both
mid-file cuts replay a complete committed size with matching FATs, no lost
clusters or cross-links and exact payload data. Forced mid-transaction
capacity rejection also drains with no supervisor service and completes a
6 MiB file. See [fx-dosperf](fx-dosperf.md#amendment-5-investigation) for the
measurements and sanitizer/fixture-setup limitations.

Directive: `docs/directives/fx-dosc.md` (in git history). Decision, Windows 98 sources and limits:
[unified-dos-contract.md, "Persistent managed C: of a desktop DOS Box"](../design/unified-dos-contract.md#persistent-managed-c-of-a-desktop-dos-box-fx-dosc-2026-10-29).
This is host evidence only. No QEMU run, image or hardware result is claimed.

## Facts before the change (main a2c1d1b3c)

| Question | Answer and evidence |
| --- | --- |
| Which VM is a "desktop DOS Box"? | `dosbox` sets `game=dosbox_game(typed)`. This is nonzero only for the exact Programs > Games commands (`apps/dosbox/dosbox.c:326`, `apps/dosbox/settings.h:17`). CREATE always uses `C:\SYSTEM\DOS\UNIFIED.IMG` with kernel 2 and that game (`src/kernel/vm/dosvm_client.c:535–542`). A Run/Start window, or the Games "Trial" shortcut of `dos_games.stage` (`G20RUN.BAT`), has game 0. |
| Where do C: reads and writes land after activation? | One store, two routes. INT 21h file I/O goes through the DFV2 redirector to the VMM's private FAT mount (`dos_file_vm.c:195–197`), whose provider is `dosvm_disk_provider_init` (`dosvm_disk.c:713`). Guest INT 13h goes through `dosvm_file_disk` → `dos_file_volume_raw` (`dos_file_vm.c:432–443`) to the same provider. Both end in `disk_read_locked`/`disk_write_locked`: base `UNIFIED.IMG` opened read-only, plus the overlay. Nothing reaches `UNIFIED.IMG`. |
| Which overlay? | A title gets the persistent journal only when `v->game` is set (`dosvm_disk.c:398`). Game 0 took the transient step (`:427–445`). Because kernel is 2, the file was `PROFILE(uid)\Settings\DOS\G0K2<sha>V<gen>.COW` (`:436`), not `VM<gen>.COW` as the calibration report says. Both `DOS_ROOT_STORE` and `DOS_ROOT_SCRATCH` are `PROFILE\Settings\DOS` (`dos_identity.c:173`). |
| Size limit | The index is in memory, `sectors[DOSVM_OVERLAY_SECTORS]` = 1024 (`dosvm_internal.h:30,321`). The 1025th distinct sector returns `-ENOSPC` (`dosvm_disk.c:636`), so at most 512 KiB of distinct sectors. |
| Does it survive the session or a reboot? | No. The overlay is deleted at close (`dosvm_disk.c:746`). After a power cut a file remains, but its index is gone, so it cannot be reused. |
| How do Files and Win32 reach it? | They cannot. The data never leaves the VM: D: and E: are read-only host views inside the DOS session (`dos_file_vm.c:198–215`), and title SAVE_EXPORT takes titles 1..N only (`dosvm_client.c:393`). |

## Change

| File | Change |
| --- | --- |
| `src/kernel/vm/dos_save.h`, `dos_save.c` | Namespace 0 (`DOS_SAVE_DESKTOP`) is accepted. Its default and maximum quota is `DOS_SAVE_DESKTOP_QUOTA` = 256 MiB; titles keep 64 MiB. |
| `src/kernel/vm/dosvm_disk.c` | A VM with a user identity, game 0 and kernel 2 on the unified base opens the journal of namespace 0 under `PROFILE(uid)\Settings\DOS` (`G0K2<sha>.COW`) and logs `[dosvm] desktop-c vm= generation= action=open rows= bytes= quota= writable=`. If another window holds that journal (confirmed `VFS_ESHARE`/`VFS_ECRITICAL_SHARE`), the VM logs `action=transient reason=in-use` and keeps a transient overlay. Transient names are `VM<gen>.COW` unless a title owns the VM. |
| `src/kernel/vm/dos_identity.h` | Comments on the two roots. |
| `apps/dosbox/dosbox.c` | When the store is full, a window without a title says "Drive C: is full (256 MiB limit or disk space)…". Title windows keep their notice. |
| `scripts/test/dos_games.py` | Host reader: `journal_name`, `replay_journal` (validation as `dos_save_open`), `MergedDisk`, `desktop_c`. |
| Tests | `tests/host/dosvm_desktop_c_test.inc` (with a `dosvm_test.c` transport for the store), `persistent_saves_test.c` `desktop_store_tests`, `tests/host/dos/journal_writer.c`, `tests/host/test_dos_desktop_c.py`, loading scenario 6, H06 assertions. |

The calibration tool (`scripts/test/dos_calibrate.py`, branch
`wt/fx-calibrate-tool`) reads the tree through `dos_games.desktop_c` with the
patch `build/codex/fx-dosc-calibrate-tool.patch`, which also updates
`docs/validation/fx-calibrate-tool.md`.

## Journal cost of an installation (host measurement, 2026-10-29)

The following table is historical, before fx-dosperf write-behind. The new
production IFS/provider/outer FAT model, sources and barrier attribution are
in [fx-wgate.md](fx-wgate.md#fx-dosperf-research-and-baseline-2026-10-30).
For a 1 MiB copy the new path uses six barriers, one commit and 2,107,904
physical write bytes (2.0103x); a 4 MiB copy with concurrent lazy service uses
18 barriers, three commits and 8,424,960 bytes (2.0087x). Close is included.
The lead accepted the approximately 2.01x wire-format overhead in amendment
1. The follow-up freezes complete publications and releases the private
writer turn/provider gate during lazy durability, admitting newer writes
into a separate bounded batch. The amendment-2 regression also copies one
12 MiB file with concurrent lazy service, checks every returned count and
payload byte, and asserts <=2 s per modeled INT 21h request including transfer
and close. Counter details and overlap recovery are in
[fx-wgate.md](fx-wgate.md). These are host-model results, not measurements of
the titles listed below or hardware.

The scratch harness used the production `fat.c`/`vfs.c`/`cache.c`,
`dos_file_volume.c` and `dos_save.c` on the unified C: geometry
(`scripts/build_dos_image.py`: 262144 sectors, 8 sectors per cluster,
73 reserved, 2×128 FAT sectors, 512 root entries). The provider was the
`dosvm_disk.c` one: write = `dos_save_write`, flush = `dos_save_commit`. The
cache was 8 MiB, the native default. Files were written through
`vfs_write`/`vfs_close` into `C:\GAME`. Host: AMD Ryzen 7 7800X3D,
clang 23.1.4, -O2, journal in memory. The harness was not committed.

| Install | Write size | Payload bytes | Journal bytes | Ratio | Rows | Commits |
| --- | --- | --- | --- | --- | --- | --- |
| Duke Nukem 3D 1.3d shareware (11.0 MB GRP + 15 files) | 4 KiB | 12,835,779 | 48,297,472 | 3.76 | 25,115 | 12,624 |
| same | 32 KiB | 12,835,779 | 39,855,616 | 3.11 | 25,115 | 1,632 |
| Shadow Warrior 1.2 shareware (26 MB + 30 files) | 4 KiB | 29,600,000 | 111,291,904 | 3.76 | 57,899 | 29,066 |
| same | 32 KiB | 29,600,000 | 91,833,856 | 3.10 | 57,899 | 3,730 |
| Descent-sized (4.9 MB + 20 files) | 4 KiB | 6,100,000 | 23,035,392 | 3.78 | 11,952 | 6,042 |
| same | 32 KiB | 6,100,000 | 19,020,288 | 3.12 | 11,952 | 814 |
| 2000 files × 6000 bytes | 4 KiB | 12,000,000 | 59,811,840 | 4.98 | 24,289 | 20,105 |
| same | 32 KiB | 12,000,000 | 53,667,840 | 4.47 | 24,289 | 12,105 |

The installed sizes are the installers' own "Hard Drive Space Required" lines
(`fx-games20-playbook-A.md`, `-B.md`): 12.8 MB and 29.6 MB. Each sector
record costs 1 KiB. FAT and directory rewrites add about 60% more sector
writes than distinct rows, and every flush adds a 512-byte commit. The 64 MiB
title quota fits Duke Nukem 3D once and refuses Shadow Warrior.

Replaying a journal (`dos_save_open`, both passes) took 265 ms for 48.3 MB and
613 ms for 111.3 MB on this host, with in-memory I/O. Disk reads come on top
of that. The time on the T23 is a lead measurement.

The system volume of the canonical 512 MiB QEMU image has 34,797 free
clusters (about 136 MiB, from `minfo` of `build/f0/ciukios.img`, FSInfo). A
Shadow Warrior installation fits once per run overlay.

## Host evidence (this worktree, sequential, nice 19)

| Command | Result |
| --- | --- |
| `bash tests/host/dos/run_persistent_saves.sh` | PASS, including `fx-dosc desktop C:` (1 MiB install over 2048 data sectors persists across close and reboot, one writer, isolation, archives, 64/256 MiB bounds) |
| `dosvm_test` built as `scripts/test/host_kernel_tests.sh` builds it, default sequence | `dosvm host tests: PASS (62424865 checks)`, including `PASS fx-dosc desktop C:` |
| same with `CIUKI_VM_DISK_TRACE`, `CIUKI_VM_FX4`, `CIUKI_VM_PROGRAMS`, `CIUKI_VM_KERNEL_CHOICE`, `CIUKI_VM_IDENTITY` | PASS |
| game-launch harness (`frame exit close fullscreen`) | PASS |
| `python3 -B -m unittest discover -s tests/host/security -p test_dos_identity.py` | 4 tests OK (fork case skipped by design), H06 lines and both fx-dosc lines |
| `python3 -B -m unittest discover -s tests/host/security -p test_policy_coverage.py` | 9 tests OK |
| `bash tests/host/dos/run_file_api.sh` | PASS |
| `python3 -B -m unittest tests.host.test_dos_desktop_c` | 5 tests OK |
| `tests.host.desktop.test_desktop.DesktopTests`: `test_dosbox_loading` (scenarios 0–37 and the event cases; 6 now checks "Drive C: is full"), `test_dosbox_save_quota`, `test_dosbox_network_shortcut` | 3 tests OK |
| `tests/host/desktop/test_native_event_wait.py` | 2 tests OK |
| Changed kernel units with the canonical i686 flags (`scripts/build_kernel.py` CFLAGS) | compile clean |
| `wt/fx-calibrate-tool` plus this branch's `dos_games.py`/`dos_save` plus the patch: `tests.host.test_dos_calibrate` | 33 tests OK |

## Lead runtime checklist (not run here)

1. Open a DOS Box from Run and create files larger than 512 KiB on C:, for
   example `COPY` a staged archive. Expect
   `[dosvm] desktop-c ... action=open rows=0` on the first open.
2. Close the window (an orderly EXIT). Reopen it: the files are there and the
   record shows `rows>0`.
3. Reboot and check again.
4. Open a second window while the first is open. Expect `action=transient
   reason=in-use`; that window starts from the base.
5. Run a calibration with the patch: `run.json` reports `extraction.desktop_c`
   with `sealed: true`.
6. On the T23, measure how long a window takes to open with a 40 MB and a
   100 MB journal.

## Open decisions for the lead

- **Base change.** A system update or a bundled-title removal changes
  `UNIFIED.IMG`. The user's C: is then archived (`G0-<date>.BAK`) and starts
  empty, as for titles. Without its old base the archive cannot be mounted. A
  file-level migration (export the changed files of the old view, import them
  into the new one) would keep installed DOS programs.
- **Explorer access.** Windows 98 shows these files in Explorer at once. The
  options are: SAVE_EXPORT for namespace 0 (DOS Box Properties > Export; the
  kernel export already works on any merged view); a read-only view in Files;
  or a writable host mapping, which needs its own contract (8.4).
- **Concurrent windows** are transient, not shared. A shared single FAT
  owner for C: would be a larger design.
- **No compaction.** Long use reaches 256 MiB and C: becomes read-only. A
  sealed-journal compaction, or a reset entry for namespace 0, is open.
- **Replay time** grows with the journal and needs the T23 figure.
- **Stale overlays.** Transient files from a crash are never cleaned
  (pre-existing). The namespace-0 scan now archives stale pre-fx-dosc
  `G0K2<sha>V<gen>.COW` files of the same base.


## Lead amendment 1: review repairs

Recorded: 2026-10-29T21:25:37+01:00 (`date -Is` checked before writing).

The current contract's desktop-C section records the corrected handover,
sharing errors, ENOSPC handling and host-reader validation. Regression
coverage includes deterministic writer handover, a read-only FAT journal,
a production refused subject, VM access/EBUSY refusals, append and commit
barrier failures, real FAT exhaustion at marker allocation, and strict
base/sidecar/journal/short-read validation.

Sequential host verification:

| Command | Result |
| --- | --- |
| `nice -n 19 bash tests/host/dos/run_persistent_saves.sh` | Assertion groups PASS, including real marker-allocation ENOSPC; exit 1 from LeakSanitizer at shutdown. |
| `nice -n 19 python3 -B -m unittest discover -s tests/host/security -p 'test_*.py'` | 131 tests; 145 failures including subtests, 6 child-process errors, 1 fork skip. LSan failures prevent a green result; H06 identity/store and VM/desktop-C assertions PASS. |
| `nice -n 19 build/host/h06_dosvm_test` (rebuilt by security) | 62466466 checks PASS; exit 1 from LSan shutdown. |
| `nice -n 19 bash tests/host/dos/run_file_api.sh` | Exit 0; API, continuation, cache/VFS and i686 compile checks PASS. |
| `nice -n 19 python3 -B -m unittest tests.host.test_dos_desktop_c` | Six regressions PASS; original C-writer fixture fails with LSan, so the command exits 1. |
| `nice -n 19 python3 -B -m unittest tests.host.test_dos_desktop_c.ReaderValidation tests.host.test_dos_desktop_c.MergedDiskTests` | Exit 0; six tests PASS. |
| Compile-only checks with canonical i686 flags for `dos_save.c`, `dos_save_store.c`, `dosvm_disk.c` | Exit 0. |

Exact commands, logs, primary-source citations and captured fixture stderr
are in `build/codex/fx-dosc-report.md`. Leak detection was not disabled
where the repository enables it. The LSan ptrace/sandbox limitation requires
a lead rerun before claiming a green host gate. No guest, QEMU, systemd
scope, kernel/image build, diary edit or commit was performed.

## Bounded commits (fx-dosc-commit, 2026-10-29)

The missing durability boundary was independent of the journal identity
repairs above. BIOS INT 13h CHS/EDD writes append sectors without a flush;
its reset reports status only (`dosvm_bios.c`, `disk_bios`). The private
logical FAT mount writes sectors directly through the same provider,
bypassing the native block cache (`fat.c`, `logical_device`;
`vfs.c`, `logical_once`). Allocation/directory publication barriers can
commit a prefix, but there was no timed commit. Native `vfs_close` releases
descriptions without a FAT commit, and both the DOS bridge and unified IFS
close inherited that behavior. Disk reset (21h/0Dh), 68h and 6Ch write-through
already invoked the appropriate VFS flush.

The implementation adds a three-second periodic service for persistent VMs.
PIT notification wakes the supervisor once per due interval; its normal DOS
client poll flushes the private mount through VFS, or the raw provider before
activation. No disk work runs on PIT or on the real-time VM clock. Halted,
idle and full-screen parked VMs remain eligible. A busy pin prevents teardown
from freeing the mount while that task sleeps in I/O; a bounded destroy
timeout retains resources for retry. Continuous writes do not defer the
periodic deadline. Clean intervals add no journal records.

Written handle close and FCB close now commit before retirement. The unified
IFS keeps a native dirty bit, independent of guest SFT clean flags, and
commits non-final duplicate closes too. Creation/truncation, partial writes
and explicit timestamps participate; failed commits retain the description
for retry. The existing orderly flush/seal, two journal barriers, replay
frontiers, ownership and 64/256 MiB quota accounting are unchanged.

Research: the read-only Windows 98 Resource Kit, chapters 10/26/28,
`wrkc10_6.htm:539–545`, `wrkc10_7.htm:43–47`, `wrkc26_4.htm:50–54`,
`wrkc10_9.htm:378–390`, `wrkc28_5.htm:18–36`; Microsoft's
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM),
[MS-DOS Encyclopedia system calls](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/)
(0Dh/10h/3Eh), [MS-DOS 3.3 Programmer's Reference](https://www.pcjs.org/documents/books/mspl13/msdos/dosref33/)
(68h), and [MS-DOS Programmer's Reference including version 5](https://ftpmirror.your.org/pub/misc/bitsavers/pdf/microsoft/msdos_5/Microsoft_-_MS-DOS_Programmers_Reference_1991.pdf)
(3.5.3, page 27, 6Ch commit mode). The sources establish deferred writes and
synchronous explicit commits; they do not establish an exact VCACHE timer.
Three seconds is the directive's permitted CiukiOS policy. This is the
Windows 9x IFS/VCACHE model, not Windows NT NTVDM.

New host coverage combines production DOS/FAT/VFS/journal power cuts with
the production VM timer/lifecycle harness: 1,088-sector desktop burst,
2,999/3,000 ms boundaries, coalesced PIT notifications, parked VM, clean
interval, forced teardown and committed reopen, loss of only the next
interval's tail, FAT-first callback selection, retained teardown pin,
written/duplicate/FCB close, 0Dh/68h/6Ch, quota and marker accounting. The
desktop reader also has unsealed committed-install and wholly uncommitted
install fixtures; its writer now exposes child stderr on failure.

Sequential final verification (`nice -n 19` for every host command):

| Command | Result |
| --- | --- |
| `bash tests/host/dos/run_persistent_saves.sh` | All assertions PASS, including the new power-cut/explicit-commit cases; exit 1 at LSan shutdown. |
| `python3 -B -m unittest discover -s tests/host -p test_dos_desktop_c.py` | Six reader checks PASS; DesktopC setup fails at the C writer's LSan shutdown. Its seven install cases, including the two new cases, are blocked. |
| `python3 -B -m unittest tests.host.security.test_dos_identity` | Four tests, three failures from child LSan exits, one configured fork skip. All child assertions PASS: identity 451 checks; VM 487,507 checks, including lazy durability. |
| DOS VM section of `scripts/test/host_kernel_tests.sh`, default harness | 62,486,803 checks PASS; exit 1 at LSan shutdown. |
| Same harness, disk trace and memory-charge/ledger modes | All six traces and the 128/256/512 MiB ledger profiles complete their assertions; exit 1 at LSan shutdown. |
| `bash tests/host/dos/run_file_api.sh` | Exit 0; H50 1,844,442 checks, continuation 6,207,651 checks, cache/VFS and target compiles PASS. The script's sanitizer options were unchanged. |
| Compile all seven changed C translation units with canonical i686 flags | Exit 0. |
| `git diff --check` | Exit 0. |

Exact invocations, scratch compilation recipes and logs are recorded in the
appended `build/codex/fx-dosc-report.md` section. LSan reports its ptrace
restriction, as in the previous amendment. Leak detection was not disabled
where the scripts enable it; these exits are not green test gates. The lead
must rerun the affected host commands outside this sandbox, then integrate,
build and resume the calibration/acceptance evidence. No new decision is
needed within this directive. No public ABI/SDK header changed, no code was
vendored, and no QEMU, systemd scope, image build, staging, commit or diary
edit was performed.

## Durability amendment 1: storage deadlines and FAT mirror serialization

Scope: only the two P1 findings in `fx-dosc-commit.md` amendment 1.
`dos_storage_request.h` gives synchronous close/commit and lazy durability a
separate 30-second storage request. It preserves cancellation, task/owner and
wait attribution and suspends only storage time in the DOS file budget.
The entire close, including timestamp publication and final retirement,
uses that request: these operations can themselves flush FAT. Failed
admission preserves the native description for Retry. DOS-side storage
timeouts enter the retryable critical-error path; they are not translated
to write protection. Journal/cache/FAT error classification is unchanged
here and remains the separate fx-wgate change required at integration.

The private mount's lazy flush takes its writer turn before the provider
disk gate. `vfs_turn_take_locked` releases volume reservations while
waiting. The turn then spans the complete FAT flush, excluding a commit
between an ongoing logical mutation's two FAT-copy writes. The three-second
service cadence, journal format, quota and replay frontiers are unchanged.

Research was checked before implementation against the read-only Windows
98 Resource Kit at `/home/peronslayer/Desktop/CiukiOS/build/rskt`:
`wrkc10_6.htm:539–545` (VCACHE), `wrkc10_7.htm:43–47` (VFAT deferred writes
and IFSMGR), `wrkc26_4.htm:50–54` (lazy writing),
`wrkc10_9.htm:378–390` (commit and write-behind settings), and
`wrkc28_5.htm:18–36` (IFS arbitration and block I/O). Microsoft's
[KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
confirms synchronous commits as the Windows 98 default. The
[MS-DOS Encyclopedia system calls](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/)
documents disk reset, handle close and FCB close. The separate storage
deadline and writer-turn serialization are CiukiOS implementation choices
consistent with those semantics; the sources specify neither a 30-second
deadline nor a three-second VCACHE timer. This is the Windows 9x IFS model.

The added persistent-save fixture links the actual `dosvm_disk.c`
provider, `dos_save_store.c`, journal, private and outer FAT/VFS and outer
block cache; only CPU/scheduler/memory-allocation and physical transport
are fixture boundaries. It verifies a 2.5-second barrier during timestamped
unified IFS close, committed power-cut reopen, a 30-second admission timeout
and successful INT 24h Retry, slow legacy close/0Dh/68h/6Ch/FCB close,
and directory growth paused after the first FAT mirror write. A concurrent
lazy flush queues without retaining volume reservations; after it completes,
power-cut replay passes FAT ownership validation and permits another write.
The delay is a deterministic request-clock advance, not a hardware timing
measurement. The VM harness's context fixture now supports nested request
scopes, while the persistent-save fixture uses the real context registry.

Final sequential host verification (every host command at `nice -n 19`):

| Command | Result |
| --- | --- |
| `bash tests/host/dos/run_persistent_saves.sh` | All original and new assertions PASS; exit 1 at LSan shutdown. |
| `python3 -B -m unittest discover -s tests/host -p test_dos_desktop_c.py` | Six reader checks PASS; journal-writer LSan shutdown blocks the seven DesktopC install cases; exit 1. |
| `python3 -B -m unittest tests.host.security.test_dos_identity` | Identity 451 checks, VM identity 487,510 checks and all persistent-save assertions PASS; three child LSan failures, one configured fork skip; exit 1. |
| DOS VM section of `scripts/test/host_kernel_tests.sh` | Compilation passes; default harness 62,486,806 checks PASS, six disk traces and all 128/256/512 MiB ledger profiles complete; each execution exits 1 at LSan shutdown. |
| `bash tests/host/dos/run_file_api.sh` | Exit 0: H50 1,844,442 checks, continuation 6,207,651 checks, cache/VFS integration and i686 compile checks PASS. Existing script sanitizer options unchanged. |
| Canonical-flag compile-only check of seven VM C units | Exit 0. |
| `git diff --check` | Exit 0. |

Exact commands, compile recipes and logs are appended to
`build/codex/fx-dosc-report.md`. LSan explicitly reports its sandbox/ptrace
restriction; leak detection was not disabled where the repository enables
it. The affected commands are not green gates. The lead must integrate
fx-wgate's retryable timeout classification and rerun those gates outside
this sandbox before calibration/acceptance. No new decision is needed
within this amendment. No ABI/SDK change, vendored code, QEMU, systemd scope,
image build, staging, commit, merge or diary edit was performed.

## fx-dosperf amendment 3: one open desktop C: file

The former roughly 1.5 MiB per-open-file stall is reproduced through the
actual FreeDOS fork/1109h/DFV2 path. A stale coalesced lazy-worker notification
strands the journal at its 3,072-sector high watermark; native FAT size
publication already occurs during open-file writes. Consuming postponed
notifications and making pressure service immediately due allows a single
12 MiB open file to complete in 512-byte, 2 KiB and 32 KiB writes.

The retained 8 ms ATA-flush model measures 48–54 barriers and
25,268,224–25,274,880 physical bytes per 12 MiB file, below 2.02x
amplification. Both mid-file power cuts replay a committed prefix with
matching FAT copies, exact chain sizes, no cross-links or lost clusters,
and verified data. See [the reproduction, sources and measurements](fx-wgate.md#fx-dosperf-amendment-3-growing-open-files).

The five focused H57 cases finish all functional assertions before default
LeakSanitizer fails under ptrace. Fresh H57 fork rebuilding is blocked by
Open Watcom SIGSYS; the focused tests validate existing integration binaries
against the current pinned source and binary hashes. These are qualified
functional results, not green leak/fresh-build or hardware gates. Full
command/status evidence is in `build/codex/fx-dosperf3-report.md`.

The amendment 3 addendum is covered by a forced post-admission journal-full
regression before the first and second write slices: native `EAGAIN` drains
and retries internally, preserves the completed prefix, returns the full
count and never raises DOS 21/INT 24h. Close/replay data remains exact.
