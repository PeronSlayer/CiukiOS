# Full-screen loaders and watchdog recovery

Research and implementation record for `docs/directives/fx-fsframe.md` (in git history).

The owner's Windows 98 Resource Kit, chapter 25, "Application Support",
`wrkc25_1.htm` ("Virtual Machines") and `wrkc25_3.htm` ("Running Games"),
was read from `/home/peronslayer/Desktop/CiukiOS/build/rskt`. It describes a
separate VM for each DOS application, Screen/Usage selection and Alt+Enter
for graphics games. This is the Windows 98 VMM model, not NT's NTVDM.
[NEC's original Windows 98 manual](https://support.nec-lavie.jp/e-manual/m/nx/ma/pg20000511/sw/win/v1/mst/os/os_msds.htm)
also documents Alt+Enter between a DOS prompt's full screen and window.
Neither source specifies a first-frame time limit. The safety deadlines
below are CiukiOS policy, not a claimed Windows deadline.

[id Software's Quake Host_Init](https://raw.githubusercontent.com/id-Software/Quake/master/WinQuake/host.c)
initializes video before Draw, screen, renderer, sound and client setup;
startup work after video initialization is expected. Source order does not
measure its wall time on CiukiOS.

Repository comparison: `dosvm_fullscreen.c` previously imposed an independent
5 s first-frame deadline even when guest CS:IP advanced. `dosbox.c` latched
all watchdog errors as a permanent automatic-entry stop. Duke II evidence
`build/codex/evidence/duke2-c23f9dff-serial-1030-1100.log` shows continuing
IFS reads and timer exits across the first-frame timeout. It proves the 5 s
bound inadequate, but does not timestamp the first actual frame. No matching
Quake, Descent or Terminal Velocity mode-set-to-first-frame measurements
were supplied. New QEMU or hardware loader measurements are outside the
implementer's authorization; host model time does not substitute for them.

Implementation decision: keep the existing 15 s no-progress window, credit
completed guest disk/IFS service and actual accounted guest CPU execution
(including timer/IRQ execution), and retain a separate absolute no-frame
ceiling. Idle hints alone cannot extend the no-frame no-progress window.
A watchdog return may rearm automatic entry only after a new mode set or
video store in that same VM, with successful adapter restoration. Preserve
all user Usage choices, focus delay, entry cap and permanent display-refusal
handling. The absolute ceiling's measurement qualification remains a lead
integration item until the four requested loader measurements are available.

The working ceiling is **120000 ms (provisional)**, eight 15 s progress
windows and six times the longest required 20 s host loader scenario. This
is a conservative implementation choice, not a four-title measurement.
The dead/no-frame case returns after 15000 ms without progress; the records
retain `first-frame-timeout` and `guest-progress-timeout`. The existing
post-frame idle exemptions remain. Accounted CPU execution deliberately
allows a busy loop until the absolute no-frame ceiling; it does not claim
to distinguish useful computation from a live instruction loop.

Recovery adds no public ABI: the kernel clears a safely restored watchdog's
error on new mode/store evidence, which wakes the existing STATUS/WAIT path.
The DOS Box waits while the timeout is present and resumes its existing
automatic policy when it clears. Capture, redraw and idle hints do not rearm
it; adapter, park and capture failures remain blocked. A remembered Window
usage always wins. The prior statement in `dos-program-properties.md` that
all watchdog returns permanently stop automatic entry is superseded here.

Host verification: the DOS VM main harness completed 67,034,626 checks,
including EGA/VGA slow loaders, both watchdog causes, mode/store recovery,
VBE changed-palette recovery, unchanged-palette refusal and the existing
full-screen return tests. Its runner exits unsuccessfully because seven
groups encounter LeakSanitizer's sandbox ptrace restriction at shutdown;
there is no assertion, AddressSanitizer or UBSan failure in the final run.
Leak detection was left at each repository script's existing setting.
The latency suite passed 15 tests and skipped its ASan/LSan-unavailable
test; its T23 return replay stayed below 600 ms. Five desktop DOS Box tests,
including recovery scenarios 42–46, and three fullscreen evidence tests
passed. Properties completed all functional PASS markers, then met the
same LeakSanitizer restriction. Six changed kernel units compiled with
canonical i686 flags and warnings as errors. Exact commands, logs and the
remaining qualification items are in `build/codex/fx-fsframe-report.md`.
