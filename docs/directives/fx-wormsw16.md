# fx-wormsw16 — Worms Armageddon setup: the original IS5 16-bit stub exits with code 8 on the Win16 host

Trial machine upd7 (2026-11-17 18:18), log `build/codex/worms-upd7-1818.log`: D:\Setup.exe (Team17 PE launcher) shows
"Preparing to install", then runs `D:\Install\install.exe` (IS5 16-bit stub) by full path: `[win32] is5 path=win16 pid=29`,
`win16 host pid=29 group=2`, `start pid=29 exe=D:\Install\install.exe pe=00000000:00057000`, then
`[win32] exit pid=29 code=00000008` and `win16 host-exit ... reason=normal` with no fallback record and no dialog. Back to the
desktop, nothing installed.
The FULL CD is now available privately: /home/peronslayer/Desktop/CiukiOS/legacy/local/worms-cd/full/ (read only; never copy
into tracked paths). sdk/win16 host has many `return 8` sites (tasks/main/run: modules, workers, callback depth, local heap,
meta_alloc...); the stub itself may also exit 8.
Required:
1. Run the original Install\install.exe from that copy in the host Win16 harness (the fx-is5win16 trace tooling; the CD mounted
   as D:), find exactly where code 8 comes from and why.
2. Fix it the way Windows 3.1/95 KERNEL/USER behave (Wine 10.0 krnl386/user as reference), continue the trace until the stub
   hands off to the 32-bit engine (`_INS0432._MP`/WinExec) and the engine starts; fix every further failure the trace finds.
3. Any early exit of the host for an IS5 stub must log a reason (no silent code 8) and take the documented is5boot fallback when
   it can.
4. Host tests with synthetic fixtures reproducing each defect (fail on old code); kernel_compile if kernel files change.
No QEMU, no image builds, no commits. Report: build/codex/fx-wormsw16-report.md with the trace and expected hardware records.
