# fx-is5win16b — IS5 on the Win16 host: the fallback fails on the real kernel ("SETUP.EXE is not a valid Win32 application")

fx-is5win16 (c996ce110, re-applied on this branch by cherry-pick; it was reverted from the integration branch) broke
QEMU acceptance acc-installshield5: serial `build/codex/acc-is5-serial.log`, runner `build/codex/acc-acc-installshield5.log`:
`[win32] is5 path=win16 pid=12`, `[win32] win16 host pid=12 group=1 gen=1 arena=00010000+90000`, then the desktop shows
"Error Starting Program — SETUP.EXE is not a valid Win32 application." The case's authored stub is a header-only NE with no
code, so the host must take the documented fallback (`[win32] is5 path=fallback reason=win16-load-error:N ...`, start
C:\System\Win32\is5boot.exe and exit with its code) — that never happened on the real kernel.
Required: find why (host load-error path, the fallback spawn from a Win16 group member, the record admission, the error
surfacing to the desktop as 193), fix it so the fallback works on the real kernel path, and add a host test that runs the
kernel-side spawn path the way the real kernel does (not only the host model). Keep everything fx-is5win16 achieved.
Run kernel_compile.py with the kernel flags (4 KiB frame limit). No QEMU (the lead reruns acc-installshield5), no image
builds, no commits. Report: build/codex/fx-is5win16b-report.md.
