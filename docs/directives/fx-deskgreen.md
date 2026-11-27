# fx-deskgreen — remaining red host suites before the 1 GiB image (desktop frames, power policy, native layout census)

Integration head wt/beta-img53L (after fx-hostgreen). Still red on the head:
1. `tests/host/test_desktop.py`: 12 failures — Control Panel display frames and app replays (`AppCaseReplayTests`,
   `test_control_display_async`, `test_control_display_modes`, `test_interactions_and_frames`).
2. `test_native_production_model` -> `test_power_policy` fails on the Hibernate key.
3. Native-layout inventory test: `config/native-layout-classes.json` stale (101 stale, 327 unclassified hits).
4. `test_appearance.test_i686_glyph_code_has_no_wide_division` needs `CIUKI_SDK` (the SDK is built in this worktree's
   build/tools/ciuki-sdk if present; otherwise point it at /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk).

For the frame/golden failures: the owner requires pixel-perfect themes and no lost positions. For EACH differing
frame, open the expected and actual images (they are PNG/PPM in the test output dirs; view them), decide whether the
product regressed (then fix the product) or the golden is stale because of a deliberate, documented change (then
re-record and name the commit/decision that changed it). Never re-record a frame that shows a defect (clipped text,
misaligned controls, wrong colours, lost positions). For Hibernate: find the cause (product vs test) and fix it.
For the census: regenerate with the project's own generator, review the classification of new entries (not a blind
dump). Then run the complete `test_desktop.py`. No QEMU, no image builds, no commits.
Report: build/codex/fx-deskgreen-report.md with a table: frame, verdict (regression fixed / golden re-recorded with
reason), commit responsible.
