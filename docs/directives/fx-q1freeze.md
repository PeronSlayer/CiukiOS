# fx-q1freeze: DOS Quake freeze on the hardware (PIT port storm; SSH log read)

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
  - Write `docs/validation/fx-q1freeze.md` and the report `build/codex/fx-q1freeze.md`.
- **Deadline:** report by 2026-11-13 13:00 CET.

## Problem

The owner reports: "Quake crashed after a while". The machine froze and had to be powered off.

What the first-session log shows (DOS Quake, VM generation 85781, from line 7234):
- `[dosvm] perf_port port=0040 exits=56926 us=423518` and `port=0043 exits=28464 us=218875` per window, i.e. `pit_pic exits=85434 us=642245`.
- The game reads the PIT counter in a tight loop (latch and read), so each read is a full V86 exit.
- Near the end, `[win32] syscall-slow pid=7 name=Service op=512 ms=4884` repeats.
- The last records before the freeze (line 9667, then a line of dots) are a `vfs_hold drive=C ms=500 task=ciuki-shell op=read`. That was the lead reading the 2 MB boot log over SSH (`ciuki-logs boot`) while Quake ran.

## Task

1. **PIT port cost.** Make PIT latch and counter reads cheap, as Windows 98's VTD and DOSBox do:
   - serve port 40h-43h reads from a fast path or an I/O bitmap policy;
   - make a latch read affordable without a full monitor round trip;
   - keep the timer semantics exact (Intel 8254 datasheet).
2. **Freeze.** Find what can hang the whole machine when a full-screen DOS VM is busy and another task reads a large file. Candidates: VFS hold and lock order against the dosvm IFS, the storage writer, the log writer, starvation of the SSH shell task. Fix it, or add a bounded watchdog record that the next trial will show.
3. Report the expected exit reduction.
