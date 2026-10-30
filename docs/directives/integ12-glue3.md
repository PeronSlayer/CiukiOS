# integ12-glue3: integration 12 builds its Setup CD and passes the desktop and security host suites

- **Written:** 2026-10-30 02:44 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-integ12-glue3`, branch `wt/integ12-glue3` from `wt/integ12` (`e99fb01e7`).
- **Contents of integration 12:** shell and Win32 features (dnd, selection, Quick View, Small Icons, Thumbnails, fonts, Paint, program icons, file dialogs, MDI, window positions, console, Media Player, keys, PIF, warnings, wallpaper). It also has, merged:
  - fx-cursors with the lead's stack fix;
  - fx-shotfix1;
  - fx-inputlat;
  - fx-dosfit with amendment 1;
  - the CiukiDOS rename;
  - integ12-glue1 and integ12-glue2.

## Evidence

The lead's canonical build of `95a8acc20` produced the system image (`94fbeb0e…`), but `make cd` failed. The suite logs are in `build/codex/integ12-desktop-suite.log` and `build/codex/integ12-security-suite.log` of this worktree.

1. **The Setup CD.**
   - The build stops at `scripts/build_cd.py:190` with `ValueError: payload path without a component: /system/cursors/hourglass.ani`.
   - fx-cursors added animated cursor files, and the CD eligibility map does not know them.
   - Fix: map every new payload (all files fx-cursors and the other integration-12 features install) to its component, as the existing cursor files are mapped.
   - Check: `python3 scripts/build_cd.py` eligibility, or its host test, over the full payload list.
2. **Desktop suite failures**, with leak detection on, as the lead runs it:
   - **Errors:**
     - `test_g18_shell.test_shortcut_sheet_and_installed_menu_tree`;
     - `test_g27b.test_window_rows`;
     - `test_low_resources.test_thresholds_and_session_delivery` and its `_ubsan` variant;
     - `test_network.test_layout_and_damage`.
   - **Failures:**
     - `test_about.test_golden_frames`;
     - `test_bars.test_surfaces_contrast_banding_and_frames`;
     - `test_ciuknote.test_menu_row_arithmetic_follows_the_image_inventory`;
     - `test_compositor_performance.test_original_scene_goldens_and_clips` (Platinum, Ciuki Blue);
     - `test_desktop.test_build_provenance_and_payloads`;
     - `test_desktop_folder.test_folder_shell_replay`;
     - `test_game_properties.test_properties`;
     - `test_media_notification.test_replay`;
     - `test_memory_footprint.test_no_allocation_after_first_frame`;
     - `test_recycle.test_files_ui`;
     - `test_rendering_architecture.test_recorded_interaction_scanout_and_latency`;
     - `test_transients.test_transients`;
     - `test_window_model.test_every_row_equals_a_full_redraw`;
     - `test_wordpad.test_registration`.
3. **Security suite failures:**
   - `test_control_panel_accounts` (setUpClass error);
   - `test_policy_coverage.test_native_frontend_and_bounded_cost`;
   - `test_policy_coverage.test_every_selector_has_one_mapping`.

## Scope

For each failing test, find the cause and classify it:

- **(a) An expected rendering change** from a merged feature: the pointer schemes, the tray, the Small Icons and Thumbnails views, the Fit filter, the font fallback, and so on.
  - Re-pin a golden only after rendering the frame and checking that the difference lies in the area the feature changes.
  - List each re-pinned frame with its cause.
  - A difference outside that area is a defect.
- **(b) A merge or integration defect**, for example two features each assuming exclusive use of an opcode, a table row, an image inventory or an allocation budget. Fix it in the product, keeping both features.
- **(c) A test that must learn a new legitimate fact**, for example a new payload, a new icon in the image inventory or a new policy selector. Update the test and record why.

The memory-footprint test ("no allocation after first frame") and the scanout-latency test are behaviour checks. Fix the cause, never the threshold.

Each security policy census selector must map to exactly one policy row. A new selector from a merged feature gets its row in the policy table, with the least-privilege rule its feature contract states.

Then:
- run the desktop and security suites to green;
- run the Win32 suite (`discover -s tests/host/win32 -t .`) and `scripts/gen_api_reference.py --check`;
- record the per-test outcome table in `build/codex/integ12-glue3-report.md`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion. Never call a failure a sanitizer limitation unless all functional assertions completed.
