# fx-hangdiag2 — bring the hang diagnostics (wt/hangdiag 863375fe7) onto the integration tree (2026-11-21 23:50)

wt/hangdiag (863375fe7, 2026-11-21 early morning) adds an NMI handler, the P6 performance-counter hard-lockup watchdog
(Linux order), a soft-lockup dump with polled netlog push and black-box sectors, the ICH3-M TCO watchdog (iTCO_wdt
sequences, 30 s) and the next-boot hang report (CIUKI_RECOVERY_HANG op 15, struct ciuki_hang_report). It was never
merged and never qualified on hardware. Its validation record is docs/validation/fx-hangdiag.md (read it, including
the lead decisions recorded there). The lead has started `git merge wt/hangdiag` in this worktree on top of
wt/beta-img53L (dc66d4e46): two files are in conflict — config/native-layout-classes.json and
src/kernel/core/render3d_transport.c. Model claude-opus-5-5, effort xhigh (kernel). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-hangdiag2 (branch wt/hangdiag2). No commits, no git commands that change the index
or history (the lead commits the merge), no QEMU, no image builds.

1. Resolve both conflicts keeping every change of both sides (render3d_transport.c changed a lot on the integration
   side since — later fx-q3cpu rounds will change it again: keep hangdiag's hooks minimal and clearly separated).
   Then check the whole merged tree for semantic breakage: ABI numbers (op 15, new records vs. records added since on
   the integration side — renumber to the next free values if they collide and say so), abi_layout rows,
   gen_api_reference, every place hangdiag hooks into code that changed since 863375fe7 (scheduler, storage writer,
   the netlog, the recovery records, display/3D paths, the VFS slot changes of fx-q3stab).
2. Watchdog safety on the hardware the image supports (docs/design/hardware-baseline.md): the hard-lockup watchdog must
   never fire on a healthy long operation (boot-time disk resize ~80 s, ScanDisk, DOS image verify, Quake III's
   3D jobs, firmware SMI storms seen on the trial machine) — audit every long non-preemptible section against its
   threshold and the TCO 30 s reset; the TCO must be disabled before any planned reboot/shutdown/standby path and
   re-armed after resume. Host tests for each.
3. Suites green: kernel host suites (scripts/test/host_kernel_tests.sh), fs, ABI, the recovery/selftest tests,
   tests/host/test_sshd if touched. Classification pass for the files you touch. Report build/codex/fx-hangdiag2-report.md
   with the hardware qualification procedure the lead runs when the trial machine is back (how to provoke a soft and a
   hard lockup safely, what the next-boot report must show, how to disable the watchdog from the terminal).

## Lead decisions on round 1 (2026-11-22 11:25) — round 2: merge onto the current integration line

Round 1 committed on wt/hangdiag2 (c3c16c3e5). The integration line moved a lot since dc66d4e46 (fx-q3cpu rounds 3-7,
fx-sshchk, fx-suitereds, fx-redswin32, fx-usbstick, fx-t23logs, fx-winerecord, fx-animfluid round 5, fx-gamesquit...).
0. FIRST: the lead has started `git merge wt/beta-img53L` in this worktree; nine files are in conflict
   (apps/terminal/admin_system.c, config/native-layout-classes.json, docs/design/ssh-admin.md,
   src/kernel/core/render3d_transport.c, src/kernel/core/system_settings.c, src/kernel/drivers/video/s3savage/owner.c,
   src/kernel/include/ciuki/abi.h, src/kernel/include/ciuki/system_settings.h, tests/host/security/system_services_test.c).
   Keep every change of both sides; renumber your recovery operations and system setting to the next free values if the
   integration line used 15/16/12 meanwhile (say which), one field per line in abi.h with abi_layout rows, regenerate
   docs/developer-api.md; for native-layout-classes.json take the integration side and classify only your own new hits.
   Do not commit (the lead commits the merge).
1. Decisions: stop at the point of no return (a hanging power-off stays hung): accepted. Soft-lockup push from the timer
   interrupt at 10 s: accepted. WATCHDOG /PROVOKE stays (administrators only) until the qualification. Loader tokens:
   no — watchdog.cfg via WATCHDOG is the interface. The fx-usbstick worker-stuck record: make sure the soft-lockup dump
   names a stuck USB worker (the usbstick lane left the hook for this branch).
2. Then re-run your suites on the merged tree (kernel, fs, ABI, terminal, sshd) and report.
