# fx-wormsinst: the Worms Armageddon CD install stops

Date: 2026-11-18. Directive: `docs/directives/fx-wormsinst.md` (in git history). Host tests and
static checks only; QEMU and the trial machine stay with the lead. The CD is
the owner's complete Worms Armageddon (Team17 / Sold Out) disc, read in place
(`legacy/local/worms-cd/full`), never copied into a tracked file. This is the
Windows 3.1/95 Win16 subsystem and the Win32 engine of Windows 95/98; NT's
NTVDM/WOW is not involved.

## Where the install stops (trial machine, image 6bb6c059, 22:42)

Serial log `legacy/local/physical/hl-upd12a-2242/ciuki-logs-close.txt`, the
Team17 menu `D:\Setup.exe` (pid 15) and its child `D:\Install\install.exe`
(pid 16):

1. pid 15 draws the menu and exits 0 after `[win32] is5 path=win16 pid=16`.
2. pid 16 is the Win16 host running the IS5 stub. The LDT fix of fx-wormsw16
   works: `[win32] win16 ldt create pid=16 capacity=1024`.
3. Eight lookups follow (GetTickCount, the thunk provider, the wait hooks,
   KERNEL InitTask, GetVersion, DOS3Call, WaitEvent, USER InitApp), then
   `[win32] demand pid=16 op=overflow` and, within 2 s,
   `[win32] crash pid=16 tid=37 code=c0000005 module=install.exe+0002d254
   eip=0042d254` ("install.exe has performed an illegal operation"), exit
   `c0000005`, `win16 host-exit reason=abnormal`. There is no
   `win16 host-stop` record, no `is5 path=fallback` record and no start of
   `_INS576._MP`: the install ends there.

So after the fx-wormsw16 fix the failure moved from "exit 8 in host
initialisation" to "an exception in the host after its first 16-bit calls".
The earlier Team17 menu steps (IE identity, USER32 foreign windows, the
Setup.exe to install.exe path) are fine in this log.

### Reading the records

- `demand op=overflow` is the kernel's rejection of a record outside the demand
  grammar (`sdk/win32/services/ciuki.c`: letters, digits and `. _ - @ ? $ : #`
  only) or an allocation failure. The only literal the host passes that breaks
  the grammar was the undefined-dynalink trace `"(undefined dynalink)"`
  (`sdk/win16/host/run.c`), so the stub may have called an unbound import; the
  log cannot tell, because the record was dropped. Fixed (below).
- The crash is a flat user-mode access violation of the host process
  (`tid=37`, the Win16 task thread), with no `[win16] fault` and no
  `[win32] win16 fault` record: neither the host's own Win16 fault report nor a
  kernel Win16 termination ran. The faulting offset `0x2d254` of the installed
  host (identical bytes to a rebuild of the image's sources) is not an
  instruction boundary of that build (`jae` at `0x2d252` is a 6-byte
  instruction), so the host executed from a corrupted return address or
  function pointer. I could not reproduce it on the host harness (the same
  production host binary runs the same stub to its engine hand-off with exit 0,
  `test_installshield5_original_cd_on_drive_d`), so the defect lives in what the
  harness replaces: the kernel's Win16 services (`win16.c` RUN/LDT,
  `win16_dos.c` DOS frontend, first used by this stub on real hardware) or the
  native adapters on real DLLs. That root cause needs the next trial's records
  (see the report).

### Exact binary (added)

The host that ran on the trial machine was extracted from the upd12a image and matches a rebuild byte for byte (sha256 9cd0034d...).
With the real link order `0x42d254` is inside `w16_host_lz` (LZEXPAND adapter), mid-instruction; the register and stack state
belong to a corrupted return or pointer, and Install.exe makes no LZEXPAND call in the harness. The faulty line was not found;
the next trial's `is5 ... reason=win16-exception:N:last-MODULE.ORDINAL` record names the call. See the report.

## Decision: the whole class, not the instance

The defect class is "the Win16 host of an admitted InstallShield 5 stub stops
for any reason before the 32-bit engine is started". Windows 98 would run the
16-bit stub; CiukiOS also has a native replacement of the stub's only job
(`is5boot.exe`: expand `_INST32I.EX_`, start `_INS576._MP -f...\SETUP.INS`),
used until now only for errors the host RETURNS. An exception was outside it.

1. `sdk/win16/host/main.c`: a process-wide unhandled-exception filter
   (`SetUnhandledExceptionFilter`, NTDLL, run by the user dispatcher before the
   crash report) records one `win16-stop check=win16-exception:OFFSET[:is5]`
   line (the offset in the host image; a code other than an access violation is
   `win16-exception-code:CODE`) and, for an admitted IS5 stub whose engine has
   not started (`launches==0`), takes the same logged `is5 path=fallback`
   as every other early stop. Any other program, or a stub that already started
   its engine, keeps the record and the normal crash report.
2. `sdk/win16/host/run.c`: the undefined-dynalink trace now goes through the
   demand callback as a `lookup-miss` of the module with the name `#ORDINAL`
   (valid grammar), so the log names the unbound import instead of
   `demand op=overflow`.
3. `scripts/win16/host.py`: `SetUnhandledExceptionFilter` is imported from NTDLL.

## What was proven on the host

`tests/host/win32/installers/test_worms.py` (new) runs the original CD on the
H1 host (production PE DLLs of the tree, the kernel's IS5 admission replaced by
the native bootstrap exactly as `test_is5boot` does for Half-Life):

- `test_stub_hands_off_to_engine_and_shows_dialog`: `D:\Install\install.exe`
  to `is5boot.exe`, `_INS8856._MP`, support files, and the engine's first
  dialog (about 10 s).
- `test_complete_install` (opt in, `CIUKI_WORMS_INSTALL=1`, defaults on every
  page): copy of the whole title, 1341 files, 35,502,693 bytes under
  `C:\Team17\Worms Armageddon`, `Uninst.isu`, 5 shortcuts (game, editor,
  Read Me, uninstall, desktop) in 81 s. The engine then shows its last page
  (two radio buttons, Yes restart now / No later, and Finish, no Cancel); H1
  cannot restart, so that page stays, as it does on Windows until the user
  chooses. Every earlier page took its default button. Run with the cached
  Wine PEs of another tree: `CIUKI_IS5_CORE`, `CIUKI_IS5_UPPER`,
  `CIUKI_WORMS_ACCEPT_STALE_UPPER=1` (ole32/combase of the record are newer
  than that cache; not used by this engine).
- Proof boundary: this shows the engine and the bootstrap work on the
  production DLLs. It does not show the Win16 stub's crash is gone: the stub
  is replaced here, as the fallback replaces it on the machine.

## Sources

- Wine 10.0 `krnl386.exe16.spec` / `user.exe16.spec` ordinals used by the
  fx-wormsw16 bindings (unchanged here).
- ntdll `SetUnhandledExceptionFilter` and `UnhandledExceptionFilter`
  semantics: Microsoft Win32 API documentation (kernel32), implemented in
  `sdk/win32/ntdll/exception.c`.
