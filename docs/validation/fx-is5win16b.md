# fx-is5win16b — the Win16 host on the real kernel path (IS5 fallback)

Date: 2026-11-17. Directive: `docs/directives/fx-is5win16b.md` (in git history). Host tests
and kernel compile only; QEMU (`acc-installshield5`) stays with the lead.

## Evidence

The QEMU serial capture of `acc-installshield5` on the image with fx-is5win16
(`build/codex/acc-is5-serial.log`) records, for `D:\SETUP.EXE` started from
Run:

```
[win32] is5 path=win16 pid=12
[win32] win16 host pid=12 group=1 gen=1 arena=00010000+90000
[win32] start pid=12 exe=D:\SETUP.EXE pe=00000000:00000000 shims= tick_ms=74755
[win32] startup pid=12 tid=28 stage=begin tick_ms=74812 module=SETUP.EXE
[win32] load check=pe-signature module=image pid=12 tid=28
[win32] refuse invalid-image pid=12 module=SETUP.EXE error=193
[user 39] [desktop] message icon=error title="Error Starting Program" text="SETUP.EXE is not a valid Win32 application."
```

The kernel admitted the stub and created the Win16 host (group, arena), but
the host's own code never ran: the refusal comes from ntdll's process start.

## Cause

`w32_spawn` (`src/kernel/proc/win32/personality.c`) maps the host image
(`/System/Win16/win16host.exe`) for a Windows NE, but it retained the NE file
as the process's one-shot loader snapshot (`p->w32_source`, served by
`W32_LDR_OPEN` for the image path). ntdll's `CiukiProcessStart` →
`w32_ciuki_start` → `w32_ldr_start_process` loads the image path as the EXE
(`sdk/win32/services/start.c`, `sdk/win32/ldr/loader.c`); it therefore
received the NE bytes, failed the PE signature check and reported
`W32_REFUSE_IMAGE`/193, which the desktop shows as "not a valid Win32
application". The contract row "Host creation" asked for exactly this
(the NE as the initial snapshot), but ntdll consumes that snapshot as the
main module before the host exists, so the design could never start.

Defect class: every Win16 program, not only InstallShield stubs. The host
had only been executed in host models (`tests/host/win16`), which call
`w16_host_task` directly and never pass through ntdll's start; the kernel
tests checked the spawn records and parameters, not what ntdll receives.
Consequences checked on the same path:

- host load-error path (`main.c`, `win16-load-error`): never reached, the
  host never ran. On the acceptance stub (header-only NE, no segments, no
  entry point) `w16_host_missing_import` finds nothing to name and
  `w16_host_task` returns 11, so the fallback is `win16-load-error:11`.
- the fallback spawn from a Win16 group member: `CreateProcess` of the
  PE bootstrap from the host is not a member launch of an NE; the child
  becomes a member of the host's group (membership is set at spawn), not
  attached, not a host.
- the record admission (`diagnostics.c`): `is5 check=… module=…` is accepted
  once from a Win16 group member; the host is one.
- 193 on the desktop: ntdll's refusal of the NE snapshot (above).
- a host that stops before the stub runs (host initialisation or USER
  binding refused, the stub unreadable) exited silently: no fallback and no
  record (`fault()`'s `win16` diagnostic is not an admitted record kind).

## Sources and decisions

- Windows NT maps the executable as an image section when the process is
  created and the loader initialises the module mapped at
  `PEB->ImageBaseAddress`; it does not re-read another file under the image
  path. CiukiOS's loader re-opens the image path, so the snapshot served for
  that path must be the bytes the kernel validated and mapped (the purpose
  recorded for the retained snapshot in ff2feb3b2 and sec-k03: the loader
  binds exactly the bytes that selected the shims and were authorized).
- Wine 10.0, `dlls/kernelbase/process.c` (`CreateProcessInternalW`, case
  `STATUS_INVALID_IMAGE_WIN_16`/`STATUS_INVALID_IMAGE_NE_FORMAT` →
  `create_vdm_process`): a Win16 binary starts `winevdm.exe` as the process
  image with the command line `winevdm.exe --app-name "<image path>"
  <command line>`, replacing `ImagePathName` with the winevdm path
  (https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/process.c).
  Wine thus never hands the NE to its PE loader either.
- Decision: keep the CiukiOS contract's image path (the NE's: process name,
  desktop records, the application directory of later CreateProcess
  searches and the host's `ImagePathName` read all depend on it) and change
  only what the one-shot snapshot holds: the host PE. ntdll binds the host
  as the main module (the kernel's seed view is reused by digest), the host
  opens the NE by path through an ordinary `W32_LDR_OPEN`, authorized as the
  process like every image open. Wine's command-line rewrite is not adopted:
  it would change the image path the contract fixes.
- Decision: for an admitted IS5 stub, every host stop before the stub runs
  is a logged fallback with its step and error (`win16-host-init:N`,
  `win16-host-bind:N`, `win16-open-error:N`, `win16-load-error:N`,
  `missing-import:MODULE.entry`); other programs keep exiting with the error.

## Changes

- `src/kernel/proc/win32/personality.c`: `w32_spawn` retains the mapped
  image (`image`: the host for a Win16 launch, the file otherwise) as
  `w32_source`; comments.
- `sdk/win16/host/main.c`: the program path, tail and IS5 admission are read
  before host initialisation; `host_stop()` takes the fallback for IS5 stubs
  at each step that can stop the host before the stub runs.
- `docs/design/win16-subsystem-contract.md` ("Host creation" row) and
  `docs/design/installshield5-bootstrap.md`: the snapshot rule and records.

## Tests

| Test | On the old code |
| --- | --- |
| `tests.host.win32.test_kernel_loader` `test_win16_host_starts_on_kernel_spawn_and_takes_is5_fallback`: the acc medium (`iso_fixtures.is5_files`) launched through the real `W32_PROCESS` transaction, then the real ntdll start (`w32_ciuki_store`, `w32_ciuki_start`) over the spawned host's W32 transport, with the built `win16host.exe`; the NE read by path; the fallback record and the bootstrap child as a group member | `[win32] refuse invalid-image pid=3 module=SETUP.EXE error=193`, start status c000007b (the QEMU failure, reproduced) |
| `tests.host.win32.test_kernel_core` IS5 block: `W32_LDR_OPEN` of the image path returns the host PE, `W32_LDR_IMAGE` reuses the seed view, a second open returns the NE | the NE bytes (PE check fails) |
| `tests.host.win16.test_execution`: the acc stub has no missing import and `w16_host_task` refuses it (11), no task left | (new coverage of the fallback trigger) |

## QEMU evidence for the lead (`acc-installshield5`)

In order, for the stub's pid `S`:

1. `^\[win32\] is5 path=win16 pid=S$`
2. `^\[win32\] win16 host pid=S group=\d+ gen=\d+ arena=00010000\+90000$`
3. `^\[win32\] start pid=S exe=D:\\SETUP\.EXE pe=00000000:[0-9a-f]{8} ` (the
   host's timestamp 0 and size, not `00000000:00000000`)
4. no `[win32] load check=pe-signature` and no `refuse invalid-image … error=193`
   for `S`; no "Error Starting Program" message
5. `^\[win32\] is5 path=fallback reason=win16-load-error:11 module=SETUP\.EXE pid=S$`
6. the existing case: `[win32] start pid=H exe=…is5boot.exe` (H ≠ S now, a
   child of S), the engine `_INS0000._MP` exiting with `0000002a`, is5boot
   exiting with `0000002a`, then `^\[win32\] exit pid=S code=0000002a
   reason=normal ` (the host ends with the bootstrap's code).

If 5 shows another reason (`win16-host-init`, `win16-host-bind`,
`win16-open-error`), the host stopped earlier on the real kernel; the number
is the step's error.
