# fx-suitereds — every host suite green on the integrated tree (2026-11-21 21:30)

The full host run on wt/beta-img53L (hostfull4, head 18fef299f, 4 modules in parallel, results under
/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/hostfull4/) left 80 python modules and five host_fs_tests groups
red. Part of them are environmental (stale desktop payloads before `make desktop`, timing limits under the parallel
load) — the lead is re-running the red list one at a time on the integration tree now (rerun5, results will be
appended below). Several are real and come from earlier merges. Area method (docs/directives/fx-areas.md): fix each
class at its cause, never by loosening a check. Model claude-opus-5-5, effort high. Base wt/beta-img53L (dc66d4e46).
Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-suitereds. No commits, no QEMU, no image builds, no systemd-run. Other lanes
running: fx-animfluid (desktop/compositor/logon), fx-q3cpu (Win32 heap, render3d/DRM: it fixes test_teb_layout), fx-sshchk
(terminal/registry/Files), fx-gamesquit, fx-schtasks — leave their areas alone, report overlaps.

Known real failures to fix first:
1. **GPU replay builds** missing the glwindow helpers (introduced by c1f65e20f): `tests.host.test_rage3d` fails to link
   (`gl_kernel_window*` undefined in tests/host/win32/gl/kernel_replay.c); the same class shows in test_mach64_3d_h1,
   test_matrox3d, test_intel3d, test_sis3d_h1, test_tdfx3d_gl, test_unichrome3d, test_vmwaresvga3d_h1, test_radeon3d,
   win32.gl.test_gl, win32.user32.test_gl_lease_patterns. Give every replay fixture the production helpers (or their
   shared host stub) once.
2. `tests.host.test_kernel_latency` (test_win32_syscall_attribution) fails to compile src/kernel/proc/win32/syscall.c.
3. `tests.host.desktop.test_schedtask`: pinned render hashes changed; find the commit that changed the rendering, look
   at the frames, and re-pin only if the new frames are correct (say why), otherwise fix the regression.
4. `tests.host.desktop.test_desktop_folder`: golden `desktop-bin-full.xrgb` differs (fails the same on HEAD); same rule.
5. host_fs_tests groups directory-growth (`tests/host/fs/test_directory_growth.c:70 !vol.readonly`),
   legacy-fat32-crash / txcrash / write (`test_fs.c:103/219/231`, volume mounted read-only), artifacts: find why the
   fixture volume comes up read-only (a recent mount/serial/geometry change? fx-accextend, fx-sshchk's per-build serial,
   fx-q3stab's VFS slots) and fix the cause.
6. Then every module of the red list (hostfull4/streamB.out lines with rc!=0, plus rerun5's results when appended) that
   still fails when run alone: fix it or prove it environmental with the exact environment step, and list each with
   its cause in the report.

Rules: run host tests one at a time with nice -n 19 (timing tests are sensitive), `make desktop`/`make sdk` are allowed
in your worktree if a test needs current payloads. Report build/codex/fx-suitereds-report.md: per module, cause, fix,
result, and the classification pass for your files.

## More reds found by sibling lanes (2026-11-21 22:22)

- test_control_taxonomy: stale Control Panel search index.
- apps/terminal/settings.c:639: three literals not marked for translation, failing l10n test_gaps, test_apps, test_fit.
- test_schedtask: pins `folder-tasks` and `wizard-program` already mismatch at HEAD (likely the icon changes).
- test_kernel_latency.test_win32_syscall_attribution: a compiler warning in a generated Win32 file.
- test_ciuknote: its expected program list predates the areatest program added in 04c07c1ae.

## rerun5 results so far (2026-11-21 22:52, integration dc66d4e46, one module at a time)

Pass alone (environmental in hostfull4): test_certificates, test_accessories, test_cpaudit. host_fs_tests alone: the
directory-growth and legacy-fat32 groups now PASS (parallel interference), new reds: libdisk
(`scripts/test/host_disk_library_tests.sh:10`), native-disk (`tests/host/proc/disk_test.c:75 !fake_open`),
libdisk-link (`clang: no such file build/host/fs/libdisk/libdisk_...`), cache-adaptive (`C4 508 max_us<=1000`, timing
under load: check alone), artifacts (traceback). Logs: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/rerun5/.
Real failures:
- tests/host/desktop/hang_close_test.h:967/977 calls `shots_ask` without a declaration (added by fx-q3stab round 2,
  4b8f860a4): breaks test_event_latency, test_deskstall2, test_mailbox_latency, test_memory_footprint (and any fixture
  including that header).
- test_music: apps/libdeskui/client.c needs `desk_message`/`desk_put32` (apps/desktop/protocol.c missing from the
  fixture's link set — same class as the native_update_model fix 9b2bf3906).
- test_compositor_performance: scene goldens changed for Platinum and Ciuki Blue (fx-animfluid rounds? the window
  animation/compositor changes): look at the frames, re-pin only if correct.
- test_ciuknote (program list), test_desktop_folder (golden) as listed above.
The lead appends the rest when rerun5 ends.

## rerun5 final (2026-11-22 01:30) — scope split

rerun5 ended: 67 modules still red when run alone (list: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reds-final.list,
logs in .../lead-scratch/rerun5/). To finish tonight the work is split: every `tests.host.win32.*` red goes to the new
lane fx-redswin32, the top-level tests.host.test_* reds other than the GPU replays/kernel_latency go to fx-redsmisc.
This lane keeps: the desktop.* reds (ciuknote, compositor_performance, deskstall2, desktop_folder, event_latency,
mailbox_latency, memory_footprint, music, recycle, rendering_architecture, schedtask, textaccess_review,
wallpaper_routes, transients), the nine GPU replay builds, test_kernel_latency, test_control_taxonomy, the l10n
settings.c:639 literals, host_fs_tests groups (libdisk, native-disk, libdisk-link, cache-adaptive, artifacts).
test_native_layout_inventory is fixed by fx-nlclass6 (merged by the lead).

## Overlap note (2026-11-22 05:50)

fx-redswin32 is merged in wt/beta-img53L (91cb18e51) with its versions of tests/host/win32 upper_h1.c (queue page AND
the heap's W32_VM_ALLOC/FREE answers), the dialogs/input fixture field, the GL kernel_engine stubs and the l10n wab32
entries ("Fax:"/"E-mail:" accepted as Italian loanwords). Drop your duplicate edits of those files (the lead will take
the merged version at your merge) and keep only what is still red on the merged tree.
