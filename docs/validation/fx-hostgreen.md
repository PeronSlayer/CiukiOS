# fx-hostgreen: host suites green on the integrated tree

Host-only evidence; no QEMU, no image. Rule applied (AGENTS.md driver method 1,
`docs/validation/fx-hlmode.md`, `docs/validation/fx-3dgate.md`): the product
follows the documented decision, the stale test is corrected, no assertion is
weakened (each rewritten assertion states the documented behaviour precisely).

| Suite | Cause | Fix |
| --- | --- | --- |
| `tests/host/l10n/test_l10n.py` locale folder | `scripts/make_update.py` `INCLUDE` has `/system/locale/` but the test sliced `INCLUDE[:-4]`; the tuple grew at its tail (`/system/dos/bases/`, soundfonts), pushing the entry into the dropped slice. | Test checks the whole tuple. |
| `tests/host/fs/test_diskmgmt.c` line 754 | fx-scandiskboot (1d5d0ba9e) made a pending dirty-volume check with write requested end in `CIUKI_SCAN_FAILED` (zero I/O, `mount_pending` cleared) when the writer failed or the medium generation changed, instead of holding the mount gate forever. The test looped writer failure and medium replacement as if transient, in a stateful loop. | Loop keeps only transient conditions (Setup, detach, leases, formatting); new `background_terminal_outcomes` asserts the terminal outcome (zero I/O, FAILED, read-only) from a fresh dirty volume; setup extracted to `dirty_volume_mount`. |
| `tests/host/test_boot_modes.py` splash | `console_splash_update` (fx-updateux) calls `ksnprintf`; the harness provides no definition. | Harness stub over `vsnprintf`. |
| `tests.host.test_runner` console presenter heap arbitration (single test, no QEMU) | Same family as the splash link error: harness lacked `font_cfn_sans`/`font_cfn_latin1` that `console.c` references. | Harness definitions added. |
| `test_presenter_display.py` mode transactions | fx-hlmode: the delegated display boundary preserves transient ETIMEDOUT/EAGAIN/EINTR/EBUSY (USER retries), and transient refusals do not spend the three-attempt hardware recovery budget. The test still expected EIO, and BLOCKED recovery after a stuck accelerator. | Test expects ETIMEDOUT; stuck init: three timed attempts (15000 waits), no safe mode, reset or text mode, desktop later restored by poll. |
| `test_sis_display.py` | `sis_stop` programs the card (cursor off, sequencer restore) and must run in presenter context; one test call ran it with `presenter==0` (12 context failures). | Call wrapped in presenter context. |
| `unichrome3d_runtime_test.c` nogate variant 5 | Found by the full kernel host suite. With the precision gate off a Q1 colour difference from the scalar model is a diagnostic (fx-trust-hw); the test expected refusal. | Variant 5 runs with the gate on (refuses); new assertion that gate off the minimum qualifies with diagnostics. |

Sources: Windows 98 / Linux driver trust model (AGENTS.md "Driver method"),
repository records fx-hlmode, fx-3dgate, fx-scandiskboot.

## Further failures found by the full runs

| Suite | Cause | Fix |
| --- | --- | --- |
| `tests/host/desktop/appearance_test.c` | fx-cpia3 stores a `pattern:N` wallpaper as the legacy pattern selection (`wallpaper=none`, `wallpaper_pattern=DESK_WALL_LEGACY_FIRST+N`). | Test asserts the stored form. |
| `shell_launch_test.c` menu traversal | Control Panel categories were merged: Start > Settings has no `Input` category (Keyboard sits under Hardware and Sound). | Test opens "Hardware and Sound". |
| `autoplay_stall_test.h` (`test_shell_launcher`) | The desktop polls the Files undo journal `/system/settings/files.undo`. | Stub answers ENOENT like the Recycle Bin poll. |
| `apps/desktop/win32_console_impl.h` | gcc `-Werror=misleading-indentation` (two statements on one line after an `if`). | Product code: one statement per line, no behaviour change. |
| `tdfx_test.c` | fx-vesaddx logs one `[display] mode_driver` record at bind; the test counted every log. | Counts the delta around the two `record()` calls. |
| `tdfx3d_round2.inc` nogate variant 4 | A Q1 colour difference refuses only with the precision gate on (driver rule 1). | Variant 4 runs with the gate on. |
| `intel_legacy_video_test.c` "comparison" | Pixel comparison against the software model is a diagnostic (`video_pixel_mismatch`), never a refusal. | Case takes the normal admitted path. |
| host_fs `libdisk` | `0x440d` is `DISK_PARTITION_RESIZE` (fx-diskresize); the test used it as the unused selector. | Uses `0x440e`. |
| host_fs `libsetup` | The atomic settings writer calls `mkstemp` and `fcntl(FD_CLOEXEC)`; the model volume shim redirected only open/mkdir/rename/unlink. | `st_native_mkstemp` and `st_native_fcntl` shims, redirected in `host_libsetup_tests.sh`. |
| host_fs `file-enforcement` | `vfs_find_first` delegates to `vfs_find_first_scan`, which authorizes. | Census checks the delegation and the scan function. |
| host_fs `policy-coverage` | Call 101 range uses `CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH` (18 operations); `REGISTRY_CACHE_QUERY/PUBLISH` and `DISK_PARTITION_RESIZE` unmapped; selector 17 is now served. | Census updated (18, mappings), unknown probe 19. |
| `test_boot_conversion.py` | New `resize_replay` loader code follows data words; NDISASM lost sync. | Added as a sync symbol. |
| host_fs `artifacts` | The failing groups left 1 GiB images in `build/host/fs`. | Clean after the fixes (4.8 MB after the group runs). |

Not fixed (other lanes): `tests/host/test_savage_ddx.py` (Savage lane: link errors on `ktime_cycles`,
`task_yield`, `registry_offer_takeover`); `config/native-layout-classes.json` stale (101 stale and 327
unclassified hits: regenerate at integration); in `tests/host/desktop/test_desktop.py` the Control Panel
display frames and replays (`test_control_display_async/modes`, `AppCaseReplayTests`,
`test_interactions_and_frames`) and `test_native_production_model` (`test_power_policy`, Hibernate key 0x23):
layout and golden drift from the Control Panel lanes.
