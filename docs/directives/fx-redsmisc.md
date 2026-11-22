# fx-redsmisc — host modules still red on the integrated tree, top-level host tests (credits, DOS titles probe frame size, SDK smoke/files, storage throughput fixture, mount fixtures, multimedia, update UX, native development, s3virge DDX, acc23 inputs, CD audio wiring, Mesa SDK) (2026-11-22 01:30)

The full host run (hostfull4) and the sequential re-run (rerun5, every module alone, nice -n 10, on wt/beta-img53L
dc66d4e46 after a canonical build at 20:27) leave these modules red: test_acc23_inputs test_cdaudio_wiring test_credits test_dos_titles test_mesa_sdk test_native_development test_mplayer test_mount_fixtures test_s3virge_ddx test_sdk_files test_sdk_smoke test_storage_throughput test_updateux 
Logs of each module: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/rerun5/tests.host.<module>.log (and
hostfull4/ for the first run). Sample causes seen by the lead: real defects (e.g. an undeclared helper in a fixture,
a 2152-byte stack frame over a 2048 limit, a third-party directory missing from CREDITS, an Italian string equal to its
English source, an installer bootstrap exiting with status 5) and environment needs (an SDK or prepared Wine objects
inside the worktree). Area method: fix each at its cause, never by loosening a check or deleting a test; re-pin a
golden only after looking at the new output and saying why it is right; when a test needs an environment step (make
sdk / make desktop / a prepared input), do the step in your worktree and say so. Model claude-opus-5-5, effort high. Base
wt/beta-img53L (dc66d4e46). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-redsmisc. No commits, no QEMU, no image builds, no
systemd-run. Sibling lanes fixing other reds: fx-suitereds (desktop.*, GPU replays, fs groups, kernel_latency),
fx-redswin32 / fx-redsmisc (the other half); feature lanes running: fx-animfluid, fx-gamesquit (ddraw/user32/registry/
installers acc-hl), fx-q3cpu (Win32 heap, render3d/DRM), fx-sshchk (registry hives, Files, comdlg Folder Options),
fx-hangdiag2, fx-t23logs, fx-usbstick — report overlaps instead of editing their areas.
Run each module alone with nice -n 19. Report build/codex/fx-redsmisc-report.md: per module the cause, the fix, the result.
