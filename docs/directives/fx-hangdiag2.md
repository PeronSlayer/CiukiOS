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
