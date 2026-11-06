# fx-acc27: five img26 acceptance failures

Written 2026-11-06. Evidence: the img26 acceptance run (`acc-t23`, image
`78cbff59…`). Host evidence and commands are in `build/codex/fx-acc27.md`.
The QEMU items to rerun are listed at the end.

## 1. `acc-accounts` (log off never ends)

Run `b086ac2c`: `end-session agreed action=3 programs=1 win32=committed`, then
no `[logon] session N ending reason=1`. The final screen reads "Registry
changes could not be saved (error 11)". Error 11 is `EAGAIN` from
`session_flush`'s `pthread_create`: the desktop process holds 16 threads,
which is `CIUKI_PROCESS_THREAD_MAX` (UI, twelve startup workers, media, Win32
idle polling, Win32 storage broker). This is the same defect that
`fx-t26-power` (e3c660aa9, merged into img27) fixes: `session_flush` and
`power_request` now run on the launcher worker. This branch does not
duplicate that fix. The class fix of item 4 covers the other on-demand jobs.

## 2. `acc-indexed-ddraw-320/-640` (`[dd8] FAIL round=59`)

Line 59 of `tests/win32/ddraw/indexed.c` is
`CHECK(cycling && round<10 && inactive>round)`. The program saw
`DDERR_SURFACELOST` before any `WM_ACTIVATEAPP(FALSE)`. The serial log shows
the revoke (`present_lease=revoke`, `[win32] display lease=revoke pid=10`) and
then FAIL. No `[desktop] focus` record appears in between.

Root cause: Alt+Tab revokes a full-screen lease when it is pressed, so that
the switcher can be drawn in the desktop mode, but it leaves the lease holder
focused. With a single task, the switcher commits to that same task, so no
focus change happens and nothing regrants the lease. The program stays
active but lost. With two tasks, the revoke is still queued before the
deactivation, so a program can observe the loss while it is active. In
`desk_focus`, the revoke was also queued before the old focus's
`DESK_V3_ACTIVATE(0)`.

Sources:
- Microsoft, [Cooperative Levels](https://learn.microsoft.com/en-us/previous-versions/ms847103(v=msdn.10)):
  exclusive mode "enables DirectDraw to minimize or maximize the application
  in response to activation events".
- Microsoft, [Testing Cooperative Levels](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms893593(v=msdn.10)):
  a full-screen program loses exclusive access on Alt+Tab and restores its
  surfaces on reactivation.

Surface loss is an effect of the program's deactivation.

Decisions:
- `desk_focus` queues the old focus's deactivation before the revoke.
- `switcher_open`: when the focused window holds the lease, Alt+Tab first
  computes the task list with the holder still focused, then moves the focus
  to the desktop. This deactivates the holder and revokes its lease.
- With no other task, the destination is the desktop. This matches DirectDraw
  minimising a deactivated exclusive program. The next Alt+Tab is a real
  reactivation and regrants the lease.
- Cancelling the switcher leaves the program deactivated on the taskbar.

## 3. `acc-dos-extenders` (PMWPROOF never reaches full screen)

GWPROOF passes. `PMWPROOF.EXE` then stops the VM:
`[dosvm] lifecycle stage=stop vm=1 generation=8268 reason=2 vector=13
eip=00013a44`. The disk boot log's `vm_fault` row is `pm=0 cs=1350
ip=00000544`, and its stack holds the program path `C:\DPROOF\PMWPROOF.EXE`.
Decompressing the PMODE/W 1.33 stub host-side (no guest execution) gives
`0F 20 C0`, `mov eax,cr0`, at 1350:0544.

PMODE/W's source (`src/pmodewe.asm`,
<https://github.com/amindlost/pmodew>) shows the cause. It saves "the real
mode value of CR0" in its startup under every host, DPMI included. It
compares that value again in its termination handler, and reads CR0 at CPL 3
in its protected-mode INT 21h 4B00h path. In V86 mode, MOV to or from a
control register raises #GP(0) (Intel SDM vol. 2, MOV-Move to/from Control
Registers). V86 monitors emulate it: Jemm's `src/EMU.ASM`
(<https://github.com/Baron-von-Riedesel/Jemm>) handles opcodes `0F 20` to
`0F 23`, and PMODE/W programs run in Windows 9x DOS boxes. CiukiOS's
`v86_emulate` had no `0F` case.

Decision: V86 (`v86_emulate`) and DPMI PM (`dpmi_dispatch.c` `emulate`)
handle `MOV r32,CR0` as follows:
- A read returns one stable value, `V86_GUEST_CR0` = PE|MP|ET|NE|PG
  (`0x80000033`). It never includes the lazy-FPU TS bit, so PMODE/W's
  termination comparison holds.
- `MOV CR0,r32` is accepted only with that same value.
- Any other control register, and any change of CR0, still faults.

## 4. `acc-selftest` (`security.registry_backup` failed)

`[user 40] [selftest] registry_backup backup_ms=0 result=-11` (run
`90d45bf3`). `cp_job_start` hit `pthread_create` `EAGAIN` under the same
16-thread saturation. This is the defect class of item 1, but on a path that
`fx-t26-power` does not cover.

Every on-demand desktop job fails the same way: folder actions, media
removal, observer repair, shell metadata reads, Win32 restart launches, and
crash files. The frozen F2 contract (`docs/design/execution-abi.md`: 16
threads per process) and the `fx-t26-power` decision both keep the limit.

Fix:
- `apps/control/job.h` gains a weak `cp_job_overflow`.
- On `EAGAIN`, the desktop runs the job in FIFO order on its launcher worker
  (`desk_worker_spill`, at most 32 queued jobs). The launcher already exists
  for the desktop's lifetime and is idle between launches.
- `cp_job_finish` waits on `done` for such jobs instead of joining.
- `cp_job_worker` reads `notify` before it publishes `done`, so a finished
  shared job may be freed at once.
- The two raw Win32 short workers use the same fallback. Persistent loops
  never do.

## 5. `beta-download-denied` (no save refusal)

After the case typed `/System/Services/beta-denied.txt`, the log shows
`[netsurf] download event=saved bytes=1024` instead of `save-error`. The
stopped overlay contains `/System/Services/BETA-D~1.TXT` (1024 bytes). That
boot has no `[owner] system volume C: policy bound` record. The normal boots
in the same run (for example `437941bc`, line 355) have it.

`supervisor_bootstrap` attaches OWNER and the volume policy before LOGON. It
returns early for test requests, so probe boots that start the desktop
directly (`supervisor_spawn_desktop_probe`: the f6 browser, installer, play,
restart and crash-isolation probes) ran every process without the
SEALED/SECRET rules. This happened even though they carry the interactive
uid-1000 credential (`security_bootstrap_desktop`). In a policy-bound boot,
`policy_check` refuses SEALED mutation to every non-zero uid.

Fix: `spawn_process` attaches OWNER and binds the policy before it issues any
desktop credential. `owner_system_attach` runs once per boot, so the
supervisor's own call stays the first one in normal boots.

## QEMU items for the lead

Rerun on the integrated image (with `fx-t26-power`):
- `acc-indexed-ddraw-320` and `acc-indexed-ddraw-640`
- `acc-dos-extenders`
- `acc-selftest`
- `acc-accounts`
- `beta-download-denied` and the other `beta-download-*` cases
- the HTTPS browser cases (`acc-https-*`)
- the desktop-probe items that now run under the volume policy: installer,
  play and restart observers (`acc-installshield5`, `acc-uninstall-*`)
