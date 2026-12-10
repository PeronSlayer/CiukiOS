# fx-wormsw16 — the original IS5 stub exits with code 8 on the Win16 host

Date: 2026-11-17. Directive: `docs/directives/fx-wormsw16.md` (in git history). Host tests and
static checks only. QEMU and the trial machine stay with the lead. This is the
Windows 3.1/95 Win16 subsystem (KRNL386/USER semantics inside one Win16
group). NT's NTVDM/WOW is not involved.

## Evidence (trial machine, upd7, 18:18)

For both runs of `D:\Install\install.exe` (pid 26 and pid 29), the serial log
has these records:

- `is5 path=win16`, `win16 host … arena=00010000+90000`;
- `start … pe=00000000:00057000`: the host PE, so the fx-is5win16b snapshot fix
  was active;
- the four `startup` stages;
- one demand record, `kernel32.dll GetTickCount`;
- `exit … code=00000008 … threads=1`;
- `win16 host-exit … reason=normal`.

The log has no `[win32] win16 ldt create` record, no `is5 path=fallback`
record and no `is5boot.exe` start.

Reading the records:

- `GetTickCount` is the first thing `w16_host_init` resolves (`h->clock`, in
  `sdk/win16/host/tasks.c`).
- The next step is `w16_sel_init` → `W32_LDT_CREATE`. On success the kernel
  logs `win16 ldt create`. That record is missing, and so are the later
  resolves (`CiukiSetWin16ThunkProvider`, USER32).
- `threads=1` means that no task worker ever started.

## Root cause

`w16k_ldt_create` (`src/kernel/proc/win32/win16.c`) built the LDT with
`kzalloc(capacity * 8)` and the allocation map with `kzalloc(capacity)`.

- The production small heap refuses any payload above `KHEAP_MAX_REQUEST`
  (2040 bytes, `kheap_limits.h`; `kheap.c` counts it as `refused`).
- The host asks for `W16_LDT_CAPACITY = W32_LDT_CAPACITY_DEFAULT = 1024`
  entries, which is an 8 KiB table.
- The `kzalloc` call is not a compile-time constant, so the `KHEAP_CHECK_SIZE`
  compile-time guard could not catch it.

So `W32_LDT_CREATE` returned `W32_LDT_ERROR_NO_MEMORY` (8) for every Win16 host
on the real kernel, and `w16_host_init` returned 8. The kernel unit test never
showed this, for two reasons:

- its mock `kzalloc` was a plain `calloc` with no limit;
- its tests used capacities of 32 and 64 entries.

The `kernel_core_test` substitute does enforce the limit, but it never creates
an LDT.

Defect class: kernel allocations of the Win16 personality whose size comes
from a run-time value and can exceed the small heap. I audited every
`kzalloc`/`kmalloc` call in `src/kernel/proc/win32`. Apart from `objects.c`
(which is `w32_alloc` itself), the two `win16.c` table calls were the only
variable-size ones. The other variable-size requests in the kernel are
guarded: `entropy_alloc.c`, `fdtable.c` (static asserts), `syscalls_sysvc.c`
(2040 check) and `acpi/platform.c`.

### Why there was no IS5 fallback record

`host_stop()` (fx-is5win16b) takes the logged `is5boot` fallback only when the
host's own IS5 check (`is5_image`, by `GetFileAttributesA` of the stub's
siblings) agrees with the kernel's check. Any other program exited with the
error and wrote no record.

The trial log fits two explanations:

- an installed `win16host.exe` older than ce569f701, which exited silently
  after an init failure;
- an `is5_image` that answered 0 on that CD, although the kernel's admission
  (`w32_loader_open` of the same sibling paths) answered 1.

The host-stop record below (with its `:is5` mark) settles which one it was on
the next trial run. With the LDT fixed, init no longer stops there either way.

## Fixes

1. **Kernel LDT tables come from `w32_alloc`** (`win16.c`). Requests above the
   small heap use PMM runs (`objects.c`) and are charged as W32 metadata.
   Tables are freed with `w32_free(…, size)` at CREATE failure and in
   `w32_win16_process_cleanup`. The kernel test mocks now enforce
   `KHEAP_MAX_REQUEST`, as production does
   (`tests/host/win32/win16_kernel_mocks.inc`).

2. **Every host stop is recorded** (`sdk/win16/host/main.c`,
   `src/kernel/proc/win32/diagnostics.c`). `host_stop()` writes
   `win16-stop check=STEP:N[:is5] module=…` for every program, before it exits
   or takes the IS5 fallback.
   - The kernel accepts the record once per process, and only from a Win16
     host: `[win32] win16 host-stop reason=STEP:N[:is5] module=NAME pid=P`.
   - New steps: `win16-execute` (the worker's `w16_host_execute` failure),
     `win16-destroy` (487), `win16-parameters` (87) and `win16-stub-exit:CODE:is5`.
   - `win16-stub-exit` means an IS5 stub ended without starting its 32-bit
     engine: its own error dialog, a cancel, or a failure inside the stub.
     The bootstrap is not started then, because the stub has already run.
   - An IS5 stub whose task fails (`win16-execute`) before any `launch_pe`
     still gets the `is5boot` fallback. `launch_pe` now counts the Win32
     programs the host started.

3. **Native bindings that the production DLLs do not export.** The fixture
   host resolves natives by name from its own table and ignores the module,
   so these rows passed every fixture.
   - The original stub calls USER.13 GetTickCount. That row was bound to
     `user32.dll!GetTickCount`, which does not exist, so on the real host it
     would fail with 127 `win16-native-export-missing`.
   - Wine 10.0 `dlls/user.exe16/user.exe16.spec`: `13 pascal GetTickCount()
     GetTickCount` and `15 pascal GetCurrentTime() GetTickCount` (KERNEL32's
     export). USER.13 and USER.15 now bind `kernel32.dll`
     (`exports.json` → `scripts/win16/ui.py`).
   - A closure test over every binding found three more gaps in production
     DLLs. I implemented them from Wine 10.0:
     - `user32!AnyPopup` (`dlls/user32/win.c`: a visible top-level window that
       has an owner), used by USER.52.
     - `winmm!midiOutGetErrorTextA/W` and `midiInGetErrorTextA/W`
       (`dlls/winmm/winmm.c`, with the English strings of
       `dlls/winmm/winmm.rc`: MMSYSERR 0–11 and MIDIERR 64–69; NULL → 11,
       size 0 → 0, other numbers → 9), used by MMSYSTEM.203/303.
     - `winmm!mmioWrite` and `mmioCreateChunk`, used by MMSYSTEM.1213/1225.
       This WinMM opens handles for reading only (`open_io` refuses
       `MMIO_WRITE`/`MMIO_READWRITE`). A write therefore fails as a write to
       a read-only file does in Wine 10.0 `dlls/winmm/mmio.c`:
       - `mmioWrite` returns -1 (0 for 0 bytes);
       - `mmioCreateChunk` sets `ckid` for `MMIO_CREATERIFF`/`MMIO_CREATELIST`,
         plus `dwDataOffset` and `MMIO_DIRTY`, restores the position and
         returns `MMIOERR_CANNOTWRITE` (262, `include/mmsystem.h`).
       - Writable MMIO is not implemented.
   - The SHELL rows (`DragAcceptFiles`, `ExtractIconA`) resolve in the image,
     because there `shell32.dll` is the qualified Wine PE
     (`config/wine-upper.json`).

4. **Harness fidelity** (test-only, `tests/host/win16/app16_*`):
   - `CIUKI_APP16_CDROM` mounts a host directory as the read-only CD-ROM drive
     D:. It is read in place through a symlink and never copied. Creates,
     writes, deletes, renames and mkdir/rmdir on D: fail with 5.
     `GetDriveTypeA("D:")` returns 5.
   - INT 21h 1Ah/2Fh/4Eh/4Fh (DTA and FindFirst/FindNext with MS-DOS 5
     attribute rules and 8.3 names): the stub enumerates its media through
     `_dos_findfirst`. Before this change the harness answered 1Ah with
     CF and AX=1, which turned the following 4Eh into "AH=01".

## Host trace of the original stub (full CD as D:)

`tests.host.win16.test_apps.Apps.test_installshield5_original_cd_on_drive_d`
runs the CD's `Install\Install.exe` (59,904 bytes, NE, `expver 030a`). The
production host runs it on the libx86emu RUN backend, with production
USER32/GDI32. It is started as `D:\Install\install.exe`, as the CD's
Setup.exe starts it.

The stub runs in this order:

1. InitTask; `GetModuleFileName`.
2. `OpenFile`/`GetPrivateProfileString` of `SETUP.INI` and `setup.lid`.
3. VER version checks.
4. `_dos_findfirst` of its media.
5. `LoadLibrary` of `D:\Install\_SETUP.DLL`.
6. Window class and status window.
7. Expansion of `_INST32I.EX_` into `C:\WINDOWS`: `_INS576._MP` (a
   648,704-byte PE), `ZDATAI5.DLL` and `_WUTL50.DLL`.
8. Writes `_INS0432.INI`, which contains `-fD:\Install\SETUP.INS -z1 -cx
   -xC:\WINDOWS\ -x1D:\Install\ -q10009`, plus `_ISENV31.INI`,
   `_iserr31.ini` and `_delis43.ini`.
9. **Hand-off: WinExec of `C:\WINDOWS\_INS576._MP`.**
10. Exit 0, no fault: 7,865 calls and 32.9 M instructions.

Nothing is written to D:. The engine itself is a Win32 PE (InstallShield 5.5
`_INS576._MP`). The host test cannot run it, so its start is QEMU and hardware
evidence.

## Tests (each fails on the old code)

| Test | Old code |
| --- | --- |
| `tests.host.win32.test_win16_kernel`: `test_production_capacity` (CREATE at 1,024 and 8,192 entries, then ALLOC 256/FREE and the release accounting); the ledger host now creates the production capacity and cleanup releases it | the mock heap refuses the 8 KiB table: CREATE 8 (the trial failure) |
| `tests.host.win32.test_kernel_core`: host-stop record accepted once from the host, refused from a non-host | record dropped |
| `tests.host.win16.test_review1436.test_host_stop_records` (`host_stop_test.c`, compiles `main.c`): record for a non-IS5 stop, record + IS5 record + bootstrap for an IS5 stop, the stub-exit record | `host_record` absent; a non-IS5 stop wrote no record |
| `tests.host.win16.test_closure.NativeBindings`: 375 bindings (typed rows, MMSYSTEM names, literal resolves) against the image DLLs' exports (Wine-reused PEs where qualified) | USER.13/15 `user32!GetTickCount`, USER.52 `AnyPopup`, `midiOutGetErrorTextA`, `mmioWrite`, `mmioCreateChunk` missing |
| `tests.host.win16.test_apps.test_installshield5_original_cd_on_drive_d` (private media, skipped without it) | no D: drive; FindFirst unanswered |
| `tests.host.win32.audio.test_audio` midi-stream (`PASS MIDI error texts`), mmio (read-only write/chunk) | functions absent |
| `tests.host.win32.user32.test_user32` (`TRACE fx-wormsw16 AnyPopup`) | function absent |

## Suites

All suites listed in `build/codex/fx-wormsw16-report.md` pass, with two
exceptions that predate this change: `test_execution.test_protected_dos_files`
(link error, its unit list lacks the native-layout sources) and
`test_kernel_loader.test_kernel32_search_and_spawn_exit_races` (accounting
check; it also fails with this directive's sources restored to HEAD). The i686
compile of `win16.c` and `diagnostics.c` is left to the lead's canonical build.

## Sources

- Wine 10.0 (`build/downloads/wine-10.0.tar.xz`, read 2026-11-17):
  - `dlls/user.exe16/user.exe16.spec` (ordinals 13, 15, 52);
  - `dlls/user32/win.c` (`AnyPopup`);
  - `dlls/winmm/winmm.c` (`midiOutGetErrorTextA/W`);
  - `dlls/winmm/winmm.rc` (the English string table);
  - `dlls/winmm/mmio.c` (`mmioWrite`, `mmioCreateChunk`);
  - `include/mmsystem.h` (MMIOERR_*, MMIO_CREATE*).
  - Upstream: https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0
- CiukiOS:
  - `src/kernel/include/ciuki/kheap_limits.h` (2040-byte payload limit);
  - `src/kernel/proc/win32/objects.c` (`w32_alloc`, PMM runs above the limit);
  - `docs/validation/fx-is5win16.md`, `docs/validation/fx-is5win16b.md`.
- MS-DOS 5 INT 21h 1Ah/2Fh/4Eh/4Fh (the DTA layout used by the harness), as
  already modelled for the fixture DOS backend.
