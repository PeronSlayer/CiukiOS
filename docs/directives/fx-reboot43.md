# fx-reboot43: Restart from the menu hangs at the logoff screen on the hardware

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol.
- **Date:** 2026-11-13 10:30.
- **Context:** the owner's real-hardware trial of image img43 (hardware image 7b994efd, build c6c49fba5). The owner's directive: stability and fluidity.
- **Evidence:** private logs, read in place and never copied into tracked files:
  - `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot1-1015.txt`: first session, 27,203 lines. It is a ring file: the newest records end at line 9667, followed by a line of dots and then the oldest records.
  - `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/net/boot-unknown-none-273dc51d76fa504d.log`: second session, streamed live by netlog.
  - `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/net/boot-000003-*.log`: third session, the current one.
- **Driver method:** follow AGENTS.md "Driver method". Trust the hardware as Windows 98 and Linux do, and copy working sequences, recording their sources.
- **Rules:**
  - Work only in this worktree.
  - Do not commit. Do not run QEMU or image builds.
  - Add host tests that fail on the old code.
  - Write `docs/validation/fx-reboot43.md` and the report `build/codex/fx-reboot43.md`.
- **Deadline:** report by 2026-11-13 13:00 CET.

## Problem

The owner chose Restart from the menu. The machine stayed at the logoff screen and had to be powered off by hand.

What the logs show:
- The netlog stream of that session ends with an ordered shutdown: the session ends, the services stop, sshd ends, the storage completes, and the last record is `[power] shutdown stage=netlog kind=reboot`.
- The next boot reports `[power] previous shutdown stopped at stage=disk kind=reboot stages=8 final=1 (every device stop ran; the disk fence and the reset or soft-off followed, nothing later is durable)`.
- So the reset itself did not reset this machine (Intel ICH4 class with the SuperSavage display).

## Task

1. Review the reboot method chain against Linux `arch/x86/kernel/reboot.c` (the order of ACPI reset register, keyboard controller, CF9, triple fault, and the BIOS reboot quirks) and the ACPI FADT RESET_REG.
2. Make sure a method that does not reset falls through to the next within a bounded time, as Linux does with its reboot_type loop.
3. Check what the screen shows during the last stages.
4. Add records the next boot can report: which methods were tried and in what order.
5. Look for related history in `docs/validation/fx-t34-reboot*.md`, if present.
