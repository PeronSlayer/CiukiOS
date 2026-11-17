# fx-redfix2 — host suites red on the integration head (inventory census, link lists, frames)

Integration head wt/beta-img53L (after dosfromwin + threadprio merges). Reported red, not caused by the last lanes:
1. Native layout inventory (`scripts/native_layout_inventory.py --check-classes`, tests native-layout group): ~59 unclassified
   and 5 stale hits (display.c, s3savage/platform.c, syscalls_proc.c, Win16 host main.c, accessories, apps/desktop/protocol.c,
   sdk/win32/kernel32/process.c, lua.c, savage3d_owner.c). Classify each new line by its real meaning (reference/move/view/retain)
   with the project's generator and review, remove stale entries.
2. `tests/host/win16 test_execution.test_protected_dos_files`: link error — dos_file_api_test.c includes device_paths_test.inc /
   layoutfind_test.inc (dd6b2ebe1 fx-dosquakeL) needing nl_namespace_* and native_layout_bind; add the sources to the test's link
   list (or the right fakes).
3. `channel_donation_test.c` (kernel_latency / scheduler_and_sampler): undefined `security_subject_ssh_profile` — add the stub/source.
4. `test_kernel_loader.test_kernel32_search_and_spawn_exit_races`: leak check at kernel_loader_bridge.c:344 (fails on HEAD) —
   find the leak (product vs harness) and fix.
5. `test_dialogs`: 3 pixel-hash pins + a USER style check fail on HEAD — find the commits, decide product vs test, LOOK at frames.
6. `test_dosbox_ui.test_properties_frames`: digest mismatch on HEAD — same treatment.
Then run the complete `scripts/test/host_kernel_tests.sh` and `host_fs_tests.sh` and report every remaining failure with cause.
No QEMU, no image builds, no commits, no tests/host/test_runner*. Report: build/codex/fx-redfix2-report.md.
