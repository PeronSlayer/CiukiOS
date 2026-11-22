# fx-folderids — every hard-coded settings/system path in the kernel through the native-layout folder IDs (2026-11-22 05:55)

fx-q3cpu round 6 added `system_settings_path` (src/kernel/core/system_settings.h), which builds `<drive><SETTINGS>/<leaf>`
from folder ID 50 (`nl_name_machine_path`, `native_layout_active`), and moved drivers/video/attempt.c, fs/sysvc_jobs.c
and savage3d_owner.c to it. docs/validation/fx-q3cpu.md §12.3 lists the same-class literal paths left: fs/sysvc.h
SYSVC_PERFORMANCE, SYSVC_ACCEL_RETRY, SYSVC_CLOCK, SYSVC_POWER; include/ciuki/update.h UPDATE_TRIAL_CFG;
drivers/video/native.c 212, chipshiqv.c, matrox/driver.c, sis/register.c, s3virge/driver.c and the other driver
descriptors' marker paths; net/network_tcp.c 89-92, fs/network_runtime.c 375-391, proc/setup_clock.c,
drivers/joystick_storage.c, vm/dosvm_game_ports.c, include/ciuki/netlog.h, ipx_config.h; core/system_settings.c
read_machine_setting (resolves the folder from NATIVE.LAY at boot, before the layout is bound — keep that rule).
They reach the right file today only through the layout view. Move every one of them (and any other kernel literal
`/System/...`, `C:/system/...` you find with a search — list them) to the folder-ID helpers, the way the native layout
design requires (docs/design/native-layout*.md), with no change of the physical files (no migration), and the
classification entries (config/native-layout-classes.json: their hits become references to the helper).
Model claude-sonnet-5-5, effort high. Base wt/beta-img53L (45846cae1). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-folderids.
No commits, no QEMU, no image builds. Host tests: the existing ones for each touched driver/service plus a test per
helper user on a native and a non-native layout; kernel host suites, classification check for your files. Report
build/codex/fx-folderids-report.md.
