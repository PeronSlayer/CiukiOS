# fx-redswin32 — host modules still red on the integrated tree, Win32 subsystem (sdk/win32, installers, Wine upper layer, user32, comdlg/shell, msi, gl) (2026-11-22 01:30)

The full host run (hostfull4) and the sequential re-run (rerun5, every module alone, nice -n 10, on wt/beta-img53L
dc66d4e46 after a canonical build at 20:27) leave these modules red: win32.dialogs.test_dialogs win32.input.test_input win32.installers.test_dlgthread win32.installers.test_flow_fixtures win32.installers.test_h1_threads win32.installers.test_ikernel win32.installers.test_census_media win32.installers.test_nsis_gui win32.installers.test_installer_media win32.installers.test_quake3 win32.installers.test_titles win32.installers.test_shellreboot win32.installers.test_worms win32.msi.test_msi win32.gl.test_gl win32.test_l10n_win32 win32.test_teb_layout win32.user32.test_gl_lease_patterns win32.user32.test_resource_strings win32.wine.test_cached_upper win32.wine.test_crypt_modules win32.wine.test_fd31_tree win32.wine.test_filedlg win32.wine.test_h1_alertable win32.wine.test_help_deployment win32.wine.test_installer_ui win32.wine.test_wine_help win32.wine.test_wine_upper 
Logs of each module: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/rerun5/tests.host.<module>.log (and
hostfull4/ for the first run). Sample causes seen by the lead: real defects (e.g. an undeclared helper in a fixture,
a 2152-byte stack frame over a 2048 limit, a third-party directory missing from CREDITS, an Italian string equal to its
English source, an installer bootstrap exiting with status 5) and environment needs (an SDK or prepared Wine objects
inside the worktree). Area method: fix each at its cause, never by loosening a check or deleting a test; re-pin a
golden only after looking at the new output and saying why it is right; when a test needs an environment step (make
sdk / make desktop / a prepared input), do the step in your worktree and say so. Model claude-opus-5-5, effort high. Base
wt/beta-img53L (dc66d4e46). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-redswin32. No commits, no QEMU, no image builds, no
systemd-run. Sibling lanes fixing other reds: fx-suitereds (desktop.*, GPU replays, fs groups, kernel_latency),
fx-redswin32 / fx-redsmisc (the other half); feature lanes running: fx-animfluid, fx-gamesquit (ddraw/user32/registry/
installers acc-hl), fx-q3cpu (Win32 heap, render3d/DRM), fx-sshchk (registry hives, Files, comdlg Folder Options),
fx-hangdiag2, fx-t23logs, fx-usbstick — report overlaps instead of editing their areas.
Run each module alone with nice -n 19. Report build/codex/fx-redswin32-report.md: per module the cause, the fix, the result.
