# fx-redsa — host-suite reds of the integration line, part A (2026-11-22 21:35)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-redsa (branch wt/redsa, integration head
a0e2ca14e). No commits, no git commands that change the index or history, no QEMU, no image builds.
These reds block the next update package (upd12o, owner: complete package tomorrow morning).

## Evidence

Full host-suite run hostfull5 (scripts in /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/hostfull5.sh), started at
17:52 on 08716d3a9 and run until 21:23 WHILE the lead kept merging lanes into the integration tree, under host load
12-17 (other lanes' suites in parallel). So some reds are false: a tree changed mid-run, timing under load, a test
started before the code it tests was merged. Logs: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/hostfull5/<module>.log
(module = dotted name), streamA.out/streamB.out, and the bash suites' logs host_*_tests.log in the same folder.

Failing modules assigned to this lane:

- tests.host.desktop.test_about
- tests.host.desktop.test_certificates
- tests.host.desktop.test_accessories
- tests.host.desktop.test_control_taxonomy
- tests.host.desktop.test_control_ui
- tests.host.desktop.test_gfxdemo_performance
- tests.host.desktop.test_memory_footprint
- tests.host.desktop.test_desktop
- tests.host.desktop.test_tasks
- tests.host.desktop.test_window_model
- tests.host.dos.test_continuation
- tests.host.dos.test_dos_box_memory
- tests.host.dos.test_integration
- tests.host.dos.test_protocol
- tests.host.dos.test_reachability
- tests.host.dos.test_unified
- tests.host.font.test_freetype
- tests.host.font.test_symbol_sources
- tests.host.fs.test_crash_classifier
- tests.host.security.test_native_namespace
- tests.host.test_credits
- tests.host.test_devices
- tests.host.test_display_driver_names
- tests.host.test_desktop_gate
- tests.host.test_mesa_sdk
- tests.host.test_native_development
- tests.host.test_native_layout_matrix_runner
- tests.host.test_native_layout_inventory
- tests.host.test_ntfs_vfs
- tests.host.test_ntfs_ro
- tests.host.test_storage_throughput
- tests.host.test_trident_blade
- tests.host.test_render3d
- tests.host.win16.test_inst16
- tests.host.win32.gl.test_gl
- tests.host.win32.test_kernel32
- tests.host.win32.wine.test_help_deployment
- tests.host.win32.wine.test_wine_help

Bash suite groups also assigned here: host_fs_tests.sh group w32srv-atoms (tests/host/fs/test_w32srv_atoms.c:269 missing
field 'exstyle' initializer, a struct grew: fix the test), group ntfs-rw (test_power_cut_during_spill_sparse: check
first whether fx-ntfswrite round 4, still running, already changes it — read ~/Desktop/CiukiDEV/CiukiOS-wt-ntfswrite
git diff; if it is the lane's area, report instead of fixing), host_abi_tests.sh, host_kernel_tests.sh group native-layout
(test_cli_reproducible_from_another_directory; the classification itself has its own final pass: fix only the runner
error). Known: test_desktop AppCaseReplayTests link error 'ciuki_set_compression' (harness missing the SDK call fx-ntfswrite
round 3 added to apps/files/files.c): add it to the harness. test_credits: rows of fx-usbstick round 5 (still running)
may be the cause: check and report.

## Work

1. Rerun every listed module ALONE on the current tree (one at a time, nice -n 15, CIUKI_SDK=/home/peronslayer/Desktop/
   CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk). Classify each: passes now (false red: say why — tree changed, load,
   order), environment (missing build artefact or SDK: say what is missing and how the canonical chain provides it),
   or real failure.
2. Fix every real failure at its cause (code or test, whichever is wrong; tests that pin old behaviour are updated only
   when the new behaviour is the intended one — say which lane introduced it). Timing tests that fail only under load:
   make them robust (event waits, bounds relative to a measured baseline), never just raise a number.
3. Report build/codex/fx-redsa-report.md: a table module -> class -> cause -> fix -> rerun result, plus anything you
   could not fix with the reason.
