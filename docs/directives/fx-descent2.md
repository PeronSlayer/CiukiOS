# fx-descent2 — Descent II hangs on exit with the MPU-401 (beta item 5) (2026-11-23 01:00)

Model claude-opus-5-5, effort xhigh (DOS VM / sound). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-descent2 (branch
wt/descent2). No commits, no QEMU, no image builds (the lead runs the DOS calibration in QEMU). Not in tonight's package.

Evidence: commit 733896b12 (fx-gamecal: "Descent II mapped but unverified (MPU-401 exit hang)"), its report in
/home/peronslayer/Desktop/CiukiOS/build/codex/ (fx-gamecal*), tests/dos-titles/gameplay/descent2* (verified: false),
tests/dos-titles/games20.json (descent2), docs/validation/fx-d2adv.md, fx-games20-playbook-A.md, fx-beta-dosproof.md;
any serial captures named there (legacy/local/qemu-evidence/, build/test-runs/ in the integration tree).
1. Find exactly where the exit hangs: which MPU-401 port sequence (UART mode, reset 0xFF, ACK polling at 0x331/0x330,
   the DOS extender's IRQ handling at shutdown) the game/its sound library (HMI SOS?) issues on exit, and what the
   CiukiOS virtual MPU-401 (and the SB/OPL model, IRQ routing, DPMI host) answers. Compare with real MPU-401/SB16 MPU
   behaviour (Roland MPU-401 technical reference, Linux sound/drivers/mpu401, DOSBox mpu401.cpp as a behaviour
   reference) and fix the virtual device so the documented sequence completes. Host test that replays the exit
   sequence and fails on the old code.
2. Check the same class: every DOS title of games20.json that uses the MPU-401 or a General MIDI driver on exit.
3. Make the gameplay plan of descent2 ready for the lead's calibration run (the steps that exit the game), report the
   QEMU command. Report build/codex/fx-descent2-report.md.
