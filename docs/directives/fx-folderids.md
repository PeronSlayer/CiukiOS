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

## Lead decisions on round 1 (2026-11-22 12:23) — round 2

Round 1 committed on wt/folderids (83019952d).
0. FIRST: the lead has started `git merge wt/beta-img53L` in this worktree. The integration line has fx-t23logs' boot-log
   segments (BOOT.L01..L12 in BOOTLOG_SEGMENT_DIR "C:/SYSTEM/LOGS/", ciuki-logs reading them, rotation of BOOT1.Lnn/
   BOOT2.Lnn) — conflicts in src/kernel/include/ciuki/bootlog.h and tests/host/bootlog_test.c (and any others listed by
   git). Resolve them by moving the segment files through the LOGS folder ID too (one rule for BOOT.LOG and its segments),
   keep every behaviour of both sides, update ciuki-logs and the tests. Do not commit (the lead commits the merge).
1. OWNER paths stay literal until a security review: accepted (record it as an open item). SYSVC_USER_LOGS: no
   migration, accepted. DOS/Update/Rollback anchors literal: accepted.
2. User-mode twin of the helper: yes — apps/control, apps/sshd and the other user programs that spell /System/Settings
   resolve the SETTINGS (and LOGS) folder the same way (a small SDK helper over the existing layout query), tests.
3. Audit px_rename_locked's drive-letter rule against network_runtime.c and syscalls_sysvc.c passing C:/... (do those
   renames fail today?), fix whatever is wrong, tests.
4. Classification for your files, suites green, report.
