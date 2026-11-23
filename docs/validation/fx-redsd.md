# fx-redsd: remaining reds and flakes after the upd12o suites

Directive `docs/directives/fx-redsd.md`, worktree `wt/redsd` on integration head 49ee92ab9.
Written 2026-11-23 (CET). Host evidence only: no QEMU, no image. Every rerun below ran alone at
`nice -n 19` (commands and exit codes in `build/codex/redsd-report.md` of the worktree).

## Item 1: mutations of an existing name on read-only volumes (f4-media operation 9)

**Red.** `src/kernel/probes/f4_probes_media.c` mutation operation 9, `vfs_mkdir(optical_table, first_file)`
on a mounted ISO 9660 disc, returned `-FS_EEXIST`; the probe (and `docs/design/f4-acceptance.md` 8, "the
probe's eleven mutation attempts must all return `-EROFS`") expects `-FS_EROFS`. The NTFS read-only case of the
same file runs the same `vfs_mkdir` on an existing name (`ntfs_target`), so it carried the same red.

**Cause.** fx-bc-ntfsw (2026-11-06) gave `ro_mkdir` (`src/kernel/fs/vfs.c`) an existence check before
`fs_ro_create`, which is the first place the volume's writability is tested. The intent was a writable NTFS
volume (an existing name is `EEXIST`, CreateDirectory's `ERROR_ALREADY_EXISTS`). On a read-only fs_ro volume the
lookup now answered first. The same lane's native layer had kept the read-only rule:
`src/kernel/proc/posixpath.c` `mkdir_inner`: `if (r.node && r.node->ro) return r.node->ro->writable ? -EEXIST : -EROFS;`.

**Primary sources.**

| System | Source | Order for a create of an existing name on read-only media |
| --- | --- | --- |
| NT CDFS | `CdCommonCreate`, Windows-driver-samples `filesys/cdfs/create.c` (https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/cdfs/create.c) | `CreateDisposition == FILE_CREATE` is completed with `STATUS_ACCESS_DENIED` among the requests that "fail immediately", before `CdNormalizeFileNames` and the name walk: refused whether or not the name exists. After the walk: a missing name with `FILE_OPEN`/`FILE_OVERWRITE` is `STATUS_OBJECT_NAME_NOT_FOUND`, any other disposition `STATUS_ACCESS_DENIED`; a found name with a disposition other than `FILE_OPEN`/`FILE_OPEN_IF` is `STATUS_ACCESS_DENIED`. |
| NT FASTFAT, write-protected | `FatCommonCreate`, `filesys/fastfat/create.c` (same repository) | a found dirent goes to `FatOpenExistingDirectory`/`FatOpenExistingFile` and never reaches the write-protect test; "If this media is write protected, don't even try the create" (`STATUS_MEDIA_WRITE_PROTECTED`) is on the not-found path only. (The `STATUS_OBJECT_NAME_COLLISION` inside the open-existing helpers was seen only in a summary of the file, not verbatim.) |
| Linux 6.12 | `fs/namei.c` `filename_create` (https://github.com/torvalds/linux/blob/v6.12/fs/namei.c, about line 4018) | "don't fail immediately if it's r/o, at least try to report other errors": `err2 = mnt_want_write()`, then `-EEXIST` if `d_is_positive(dentry)`, `err2` (EROFS) only for a negative dentry. `do_rmdir`, `do_unlinkat` and `do_renameat2` call `mnt_want_write` before their lookups (EROFS before ENOENT). `lookup_open`: "for an O_EXCL open we want to return EEXIST not EROFS"; `O_CREAT` on an existing name without `O_EXCL` opens it. |
| Win32 | CreateDirectoryW (https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createdirectoryw) | documents `ERROR_ALREADY_EXISTS` and `ERROR_PATH_NOT_FOUND` only. MS-ERREF: `ERROR_ACCESS_DENIED` 5, `ERROR_WRITE_PROTECT` 19, `ERROR_ALREADY_EXISTS` 183. |
| Windows 98 | Resource Kit (`build/rskt`, wrkc10_5/wrkc10_6: CDFS and the volume tracker) | no error code for a create on CD-ROM media is documented; no primary source found. |

**Decision.** The product is wrong, not the probe. A volume that is read-only by nature (ISO 9660/UDF, NTFS
mounted read-only) refuses every namespace mutation with `EROFS` before the name is looked up, as CDFS does
(`STATUS_ACCESS_DENIED` for `FILE_CREATE` before the walk) and as the F4 contract says
(`docs/design/f4-audio-media-contract.md`: "Every write/create/truncate/metadata mutation returns `EROFS`";
NTFS read-only: "All mutating VFS operations fail `EROFS`"). The native layer already does this. Linux reports
`EEXIST` first, a deliberate difference: CiukiOS follows its contract and the Windows family here.

**Fix** (`src/kernel/fs/vfs.c` `ro_mkdir`): `fs_ro_writable` is checked right after authorization, before the
existence check; a writable NTFS volume still answers `EEXIST` for an existing name.

**Audit of the same class** (vfs table layer, used by the kernel and the DOS VMs):

| Operation on a read-only fs_ro volume | Before | After | CDFS order |
| --- | --- | --- | --- |
| mkdir, existing name or root | EEXIST | **EROFS** | ACCESS_DENIED before the walk |
| mkdir, missing name | EROFS | EROFS | same |
| delete / rmdir, existing | EROFS (`ro_remove` tests writability after the lookup) | unchanged | open for DELETE refused |
| delete / rmdir / rename, missing name | ENOENT | unchanged | `FILE_OPEN` walk: NAME_NOT_FOUND |
| rename, existing source | EROFS | unchanged | refused |
| open WRITE, WRITE+TRUNCATE, CREATE of a missing name, CREATE+EXCLUSIVE | EROFS | unchanged | ACCESS_DENIED |
| open READ+CREATE of an existing name | EROFS | unchanged (see D1) | `FILE_OPEN_IF` on a found name opens it |

Write-protected FAT volumes (not fs_ro): the vfs table returns `EROFS` for mkdir of an existing name
(`fat_create_hint` tests `writable()` before `fat_lookup`), while the native layer returns `EEXIST` first and
FASTFAT/Linux report the existing name first. Recorded as D2, not changed (no red, and DOS MKDIR semantics on a
write-protected floppy deserve their own directive).

**Host tests.** `tests/host/fs/test_optical.c` (ISO): mkdir of an existing file and of the root are `EROFS`;
delete, rmdir and rename of a missing name are `ENOENT` (CDFS order). `tests/host/fs/test_ntfs.c` `mutations`
(NTFS read-only): mkdir of an existing file and of the root are `EROFS`; mode `rw` (writable NTFS): mkdir of an
existing directory is `-17` (`mkdir_exists`, `tests/host/test_ntfs_write_paths.py`). Without the fix
`test_optical` fails at the two new mkdir checks (`FAIL line 86`); with it, `test_optical` (20 tests),
`test_ntfs_vfs` (12) and `test_ntfs_write_paths` (6) pass.

## Item 2: the desktop links Mesa (test_mesa_sdk)

**Red.** `tests/host/test_mesa_sdk.py`: "native code links Mesa: ['apps/desktop/build_desktop.py']".

**Cause.** fx-anim3d (fab2e90c5, "large window closes and minimises through the 3D engine ... through the ported
Mesa savage") made `build_desktop.py` build `sdk/mesa/build.py` with the SDK and link `libmesa-savage.a` into the
`desktop` target; `apps/desktop/anim3d_mesa.c` drives it through `sdk/mesa/compositor.c`. The test's rule dates
from fx-q3cpu round 6 (`docs/validation/fx-q3cpu.md` 12.6): the native Mesa configuration keeps upstream's POSIX
`MAX_WIDTH` 16384, so swrast's pixel paths have frames of 64-320 KiB, and no native thread was meant to reach them.

**Why the sanctioned path does not apply.** opengl32.dll is a PE module that runs in Win32 threads; the desktop is
a native ELF program and its animations run on its UI thread. Owner rule 3 requires the complete upstream Mesa
driver, which the desktop uses (no reimplementation).

**Decision: a documented exception with checked conditions** (`tests/host/test_mesa_sdk.py`
`desktop_exception`). The desktop's UI thread is a native main thread: `CIUKI_MAIN_STACK_BASE..LIMIT`, 1 MiB,
committed, no growth (the 3 MiB below is a `PROT_NONE` guard; `src/kernel/proc/thread.c` `allocate_stack`). The
link stays safe while:

1. only the `desktop` target links the archive (`build_desktop.py`, `mesa_lib` used once);
2. only `apps/desktop/anim3d_mesa.c` includes sdk/mesa headers, and only `compositor.h` and `driver.h` (no desktop
   code calls GL); `desk_gpu_mesa` is used by `anim3d.c`/`anim3d_mesa.c`, which start no thread;
3. `sdk/mesa/compositor.c` calls only the 30 reviewed GL entry points (textured quads, sub-image uploads, a
   scissored colour clear, state) and enables only `GL_TEXTURE_2D`, `GL_BLEND`, `GL_SCISSOR_TEST`: never
   `glCopyPixels`, `glDrawPixels`, `glReadPixels`, `glAccum`, `glBitmap`, zoom, depth or stencil. In Mesa 7.11.2
   the large frames are reached only from those paths: `_swrast_read_rgba_span` is called from `s_readpix.c`,
   `s_accum.c` and `s_copypix.c` alone; the zoomed span writers from `s_drawpix.c` and `s_copypix.c` alone
   (checked in the source by the test); `_mesa_optimize_program` only from GLSL (`ir_to_mesa.cpp`);
4. the worst software-fallback chain these calls can reach (a savage fallback rasterises in swrast: one triangle
   function, `_swrast_write_rgba_span`, the `_mesa_convert_colors` it may call through `convert_color_type`,
   `_mesa_error`, plus 64 KiB for frames under 4 KiB) fits in half of the 1 MiB stack, measured from the
   `-fstack-usage` records of the same `sdk/mesa/build.py --sdk` build the desktop links. Measured:
   49,764 + 65,688 + 262,260 + 8,024 + 65,536 = 451,272 of 1,048,576 bytes.

Any new GL call, a new sdk/mesa include in apps, a thread in the animation code, another native user, or a Mesa
build whose frames break the budget turns the test red again. A later change that wants more (for example
`glReadPixels` for screenshots) must either give the native Mesa upstream's Windows limits (`MAX_WIDTH` 4096,
as `sdk/mesa/compat-pe/pe_config.h` does for opengl32.dll) or run GL on a thread with a larger stack.

## Item 3: payload digests after a later `make sdk`

**Red.** `test_native_development` ("missing/stale TinyCC payloads; run make apps"), `test_image_payloads`
("missing/stale Lua payloads; run make lua") and the desktop payload pins (fx-redsc D1) after hostfull6 ran
`make sdk` on a tree whose payloads the canonical build had made.

**Cause.** The SDK manifest recorded `build_seconds` and, in `test_evidence`, `compile_link_seconds` of two smoke
links (`sdk/tests/check_sdk.py`). Lua, the desktop, TinyCC, Setup and the image pin the SDK manifest's SHA-256, so
an otherwise identical SDK rebuild made all of them stale. The same pattern sits one level down: the Lua manifest
(pinned by the desktop) and the desktop manifest (pinned by TinyCC) both recorded `build_seconds`; sshd's manifest
too (its SHA-256 goes into the image metadata).

**Fix.** The manifests record content only: `sdk/build_sdk.py`, `sdk/tests/check_sdk.py`, `apps/lua/build_lua.py`,
`apps/desktop/build_desktop.py` and `apps/sshd/build_sshd.py` print their timings in the build log instead.
No recipe reads those fields. The current payload manifests become stale once (their pinned SDK digest
changes); the next canonical build rewrites them.

**Evidence** (this worktree, its own SDK): two consecutive `python3 sdk/build_sdk.py` runs, and a third after
Lua was built, wrote byte-identical manifests (SHA-256 539ae0de...b299f each time); `rm -rf build/apps/lua`
plus a rebuild wrote a byte-identical Lua manifest; after the third SDK build `build_lua.current_build(inputs())`
is `True`.

## Item 4: harnesses that freed the icon array instead of the icons

**Cause.** fx-bigfolders made each desktop icon own its label and argument strings (`sh_icon_text`) and added
`sh_icons_free()` (`apps/desktop/shell.c`). Harnesses that ended a desktop with `free(d.sh.icons)` leaked every
string; they passed because their modules run with `detect_leaks=0` (fx-redsc fixed test_occlusion and
test_screenshot_review, the two run with leak detection on).

**Fix (harnesses only).** All 32 `free(<desktop>.sh.icons)` calls in 21 files became `sh_icons_free(&<desktop>)`:
accel_test.c, autoplay_test.c, autoplay_stall_test.h, commands_test.c, compositor_benchmark.c, deskaccel_test.c,
deskstall2_test.h, desktop_folder_test.c, desktop_gate_test.c, dos_window_replay.c, event_latency_test.h,
gfxdemo_performance.c, interaction_benchmark.c, lease_pointer_test.c, lockspin_test.h, mailbox_latency_test.h,
media_worker_test.h, memory_footprint_test.h, rendering_replay.c, t23_cpu_model_test.c, taskbar_test.c. The
LeakSanitizer runs then showed teardowns of the same harnesses that released a desktop without its icons at all;
those got the call too: accel_test.c (six scenario teardowns), autoplay_test.c (the first desktop),
deskstall_test.h `stall_destroy`, deskopen_test.c `cleanup`, wallpaper_boot_test.h, shutdown_sequence_test.h
`shutdown_cleanup`. Where the same teardown left `desk_shell_enable`'s AutoPlay workspace, it is freed beside
(taskbar, deskopen, deskstall, the four benchmark/replay harnesses).

**LeakSanitizer runs.** The modules force `detect_leaks=0`; a scratch `sitecustomize.py` (not in the tree)
rewrote it to `detect_leaks=1` with `log_path` for every child, one module at a time. First pass (15 modules):
icon-string leaks in autoplay, desktop_folder, memory_footprint, deskopen, deskaccel and accel. Second pass after
the fixes (9 modules): **no leak with an `icon_add`/`sh_icon_text` frame in any module**; interaction_benchmark,
rendering_architecture, compositor_performance and deskopen are leak-free; autoplay, t23_cpu_model,
gfxdemo_performance, desktop_performance, display_commands and desktop_gate were leak-free in the first pass.
Leaks of other classes remain (not the icon class, left for a follow-up): the AutoPlay workspace of desktops the
harness never releases (memory_footprint, deskaccel, accel), the accelerated backend's `state` and sprite halves
(deskaccel), `band_begin`'s buffer and a test-allocated folder (taskbar), `shell_edit_ui` (desktop_folder).
About 60 other harnesses never release their desktop at all (they end with the process, leak detection off).

## Item 5: test_paint abort at copy_to_paste_from (not reproduced)

**Red.** hostfull6 (05:37, stream B, img53L tree): `paint_test.c:802 copy_to_paste_from: Assertion
'!paint_read_image(file,&written) && written.w==8 && written.h==6' failed` in the first of the module's two
binary runs. fx-redsc ran it alone 8 times without failure.

**Reproduction attempts** (this tree, the binary built with the test's own flags and sources, scratch
`paint_stress.py`): 8 rounds of 8 parallel copies beside 8 busy-loop CPU burners, each copy with its own folders
(64 runs), then 6 rounds of 8 with one shared renders folder as in the module (48 runs): **112 runs, 0 failures**.
The module itself passes (`test_paint`, 2 tests).

**What the step depends on** (read in the code): Copy To writes synchronously
(`apps/paint/paint.c` `copy_to` -> `apps/paint/io.c` `paint_write_image_quality`: an `O_EXCL` stage file
`<name>.paint-<n>.tmp`, `fflush`, `fsync`, `fclose`, then `du_publish_file` renames it into place); Paste From
and the test read it back in the same thread. Paint has no clock or timer path (`clock_gettime`, `now`) in this
code; the folder is the run's private `one/` under a `TemporaryDirectory`; no other host module removes
`build/host/paint-*` (searched: no `rmtree` or `rm -rf` of `build/host` as a whole). The only other thread in the
binary is the file-icon worker (`apps/libdeskui/fileicon.c`), which reads files and writes only its own cache
path. No load-dependent path from the dialogs to the file was found.

**Result.** Cause not identified. The harness now reports, on failure, `paint_read_image`'s result, the read
size, `stat` result/errno/size, the dialog and the selection state (`paint_test.c` `copy_to_paste_from`), so a
recurrence in a sweep tells a missing file, a short file and a wrong picture apart.

## Item 6: test_inst16 TipTap faults at ExitWindows (localized, not fixed)

**Red.** `test_is3_tiptap_two_disks`: the install completes, then at `ExitWindows(EW_REBOOTSYSTEM)` two child tasks
fault: `callback-stack-imbalance` (status 87; `sdk/win16/host/run.c` raises it when a task ends, `done`, inside a
callback, `t->depth > 0`, without escaping its stack boundary) and `win16-api-service` at the thunk segment with
`win16-group-dying` (status 6); `app16_host_test.c` then asserts `!e && !a->faults`. Deterministic, ~150 s.

**Bisect** (each tree extracted read-only with `git archive`, the single test run in it, private installers from
the main checkout; logs `build/codex/bisect/`):

| Tree | Result |
| --- | --- |
| 445ff5858 (instwin16 branch tip, where the test was added) | **pass**, 0 faults |
| 595a55cf9 (merge of instwin16 into the integration line) | does not build (`core.c` missing `forgotten` initializer) |
| 3450ec676 (the next commit, that build fix) | **fail**, the same two faults |
| e5ef0c2f2, 4e55a005e, 49ee92ab9 (later integration points, HEAD) | fail, same faults |

So the test never passed on the integration line: the failure comes from combining instwin16 with what the
integration line had gained since their merge base 9bca5b4cf (2026-11-18 21:51). The commits on that side that
touch the Win16 host are instwin16b round 1 (9ff35e314: WinExec parent yield, `exiting` ends the task at a native
return, first-instance DGROUP, handle retirement, the fixture's `ExitWindowsEx`), instwin16b round 2 (6ff34f4f2)
and wormsinst (720e61738).

**Eliminated** (each one change on the failing tree, the test rerun): the merge did not drop instwin16 lines that
matter (added-line check: only a fixture yield in `apps/setup16.c` and an initializer replaced by the build fix);
reversing 6ff34f4f2: still fails; the fixture's `exit_windows` without marking every task `exiting`: still fails;
the fixture's `exit_windows` calling the production `ExitWindowsEx` (shutdown RPC, as on 445ff5858 where the
fixture had no override): still fails; `run.c` without `if(s->exiting)*done=1` after a native return: still fails;
`run.c` without the parent yield after WinExec: still fails. 9ff35e314 and 720e61738 do not reverse-apply cleanly
(run.c, app16_host_test.c, acme16.c and test_inst16.py conflicts; 720e61738's harness needs its own LZ change).
fx-redsa had already eliminated fx-syscolor's Win16 `WM_SETTINGCHANGE` hunk and fx-hlacc3.

**Not fixed.** The remaining suspects are the other parts of 9ff35e314 (first-instance DGROUP in `ldr16.c`,
handle retirement in `ui/core.c`, the `user32` merge-side changes) and how a task that ends inside a callback is
unwound. Each try costs one ~150 s run; a hand-made merge of 9ff35e314's hunks one at a time onto 445ff5858 is the
next step (D3).

# Round 2 (lead decisions of 2026-11-23 10:46)

Written 2026-11-23 (CET). Host evidence only; commands and exit codes in `build/codex/redsd-report.md`.

## Item 0: run_dos_extenders.sh `war2-ems` timed out (1800 s)

**Hang.** Not a deadlock: guest time stopped advancing. Under gdb at the stall (scratch driver running only
`war2-ems` against the suite's own image): the runner was inside `dosvm_vga_dac_burst` (`src/kernel/vm/dosvm_vga.c`)
called from `dosvm_port_bursts` after a trapped `IN AL,DX` on 3DAh at 1F7:242C67 (DOS/4GW client, mode 03h, AL=01h),
`g_ticks` 8123, the next vertical blank due at 8132.76 ms. The runner had executed 16.3 M guest instructions in
x86emu but the monitor had retired 215 M more inside bursts (`perf.burst_insn`, 71.7 M batched port reads).

**Cause.** The host runner (`tests/host/dosvm_guest.c` `run()`) advances guest time only from x86emu's executed
count (4000 instructions per 1 ms tick); guest instructions the monitor retires for the guest inside an exit were
never charged. fx-27's DAC burst stops at "a host tick" (`dac_replay_allowed`: `g_ticks == tick`), which on the
machine comes from the 1 kHz timer in real time; in the runner it never comes inside a burst. fx-dosvga
(**cea1c64bc**, 2026-11-04 17:03) made a 3DAh/3BAh status read arm the same burst ("Warcraft's VBE retrace waits
... retire their TEST/branch/IN loop without a new #GP"). A retrace wait (IN/TEST/Jcc on 3DAh until the blank due
at a later tick, `dosvm_vga_status`) then retired up to `DAC_BURST_INSN` (8192) polls per exit while the clock
moved by the two or three instructions x86emu ran between exits: about 2700 times slower guest time, minutes of host
time per frame. The stall point moves with whatever retrace wait the demo is in (4 s in this tree's runs, 14 s in
the lead's log, where the line-buffered log's last write was 27 minutes after the start).

**Commit.** cea1c64bc (fx-dosvga). Evidence: the lead's own logs show the case passing on 2026-11-01
(`lead-scratch/hostsuites-img9/kernelsuite.log`) and timing out from 2026-11-08 on (`integ-img32k/kernel.log`,
`integ-img34k2/kernel.log`, `img34-ext.log`, then hostfull6); `git log -S` places the 3DAh trigger in cea1c64bc
(2026-11-04), between them. The other lanes' worktrees (hangdiag2 2026-11-22 17:48, before fx-bootmap; ntfswrite;
usbstick) stop at the same point. With only that trigger line removed, the same runner passes `war2-ems` in 59 s.
fx-bootmap, fx-descent2 and fx-gamesquit are not involved (the runner built from 54f592966, 2026-11-15, stalls
identically). The 2026-11-13 "DOSX PASS" in fx-war2lag's log is a quotation, not a run.

**Fix (runner, not product).** `run()` now charges the instructions the monitor retired in the exit
(`v->video_burst`, which `dosvm_vga_dac_burst` and `video_burst` advance) to the instruction clock after the exit,
ticking the guest timer as for executed instructions. The product's burst is unchanged: on the machine it ends at
the next 1 ms tick.

**Reds behind the timeout** (the script never got past `war2-ems` since 2026-11-08):

| Red | Cause | Fix (all test-side) |
| --- | --- | --- |
| `war2-ems: 4F05h bank switches through the 4F0Ah SetWindow code (0)` | fx-dosvesa2 (950b20e82, 2026-11-17): the 4F0Ah window entry far-calls the host stub `DPMI_PM_VBE_WINDOW` instead of INT 10h AX=4F05h, so the runner's INT 10h trace never saw the bank switches | the runner records each window-entry call as a `V0A window` line (GUEST_INT10_TRACE); the check counts both routes (48 switches) |
| `duke3d-ems` runner crash, ASan SEGV in `fpu_run` | fx-inst-win16 (9bca5b4cf, 2026-11-18) runs guest x87 instructions natively from an mmap'd page; clang's `-fsanitize=function` (in `-fsanitize=undefined` for C since clang 17) reads the 8 bytes before an indirect call target (`cmpl $0xc105cafe,-0x8(%r14)` at the fault), below the page | the code starts 16 bytes into its page |
| `duke3d-*`: "bound DOS/4GW extender started", "configuration read" | with native x87 the game ran past its pinned FLDZ frontier (screen cleared, CON compile, PM file I/O on the IFS fast path that the V86 INT 21h trace does not record) | `GUEST_X87_SUBSET=1` keeps the control/status forms the case was qualified with (FNINIT, FNCLEX, FNSTSW, FNSTCW, FLDCW): the documented startup-only frontier again |
| no-EMS image: `ValueError: unapproved DOS payload directory` | fx-acc28 (649f4dbcd, 2026-11-07) put the DPROOF fixtures in both images but approved the directory for the first only | `DPROOF` in the second build's directory list |

## D1: OPEN_ALWAYS with read access on read-only volumes

Lead decision: follow NT CDFS and Linux. Sources (round 1 table): CDFS `CdCommonCreate` opens a found name for
`FILE_OPEN_IF` and refuses only the dispositions that would change it; Linux `lookup_open` opens an existing dentry
for `O_CREAT` without `O_EXCL` and asks for write access only to create.

| Layer | Change |
| --- | --- |
| vfs table (`src/kernel/fs/vfs.c` `ro_open`) | `VFS_CREATE` alone no longer counts as a mutation for an existing name: write, truncate, `VFS_EXCLUSIVE`/`VFS_FAIL_EXISTING` and a create of a missing name still test `fs_ro_writable` (EROFS); an existing file opens with status 1, a directory is EISDIR |
| native (`src/kernel/proc/posixpath.c` `open_inner`) | same rule for `O_RDONLY|O_CREAT` without `O_EXCL` on an existing `fs_ro` node |
| DOS redirector (`src/kernel/vm/dos_unified_ifs.c` `do_open`, 6Ch through 112Eh) | action 11h with read access on a read-only view (CD, NTFS read-only, write-protected or policy read-only drive) opens an existing file (CX=1) instead of error 5, as the same IFS's 716Ch already did (`dos_unified_lfn.inc` `open_first`); a missing name stays error 5 (path not found for a missing parent), write access stays 5. A handle is dirty only when the open created or replaced the file (status 2/3), as the 716Ch path's `.dirty=status!=1` already was |
| DOS file API in the VMM (`src/kernel/vm/dos_file.c` `open_file`) | the same open-first rule on a read-only view (6Ch action 11h for reading; a missing name error 5). A handle is marked written only when the open created or replaced the file (status 2/3): before, any open with the create flag was "written", so closing an OPEN_ALWAYS read of an existing file committed, and on a write-protected volume that close raised INT 24h (found by the D2 test) |
| probe (`src/kernel/probes/f4_probes_media.c`) | optical and NTFS-ro mutation operation 1 is now the create-new of the existing name (`VFS_READ|VFS_CREATE|VFS_EXCLUSIVE`, still EROFS: the eleven-mutation rule holds); new record `case=open_if` requires the OPEN_ALWAYS read open to answer as a plain read open of the same file |
| contract | `docs/design/f4-audio-media-contract.md` amendment "Existing names on read-only volumes" (pointers at both original sentences); `docs/design/f4-acceptance.md` item 8 amended |

Host tests: `tests/host/fs/test_optical.c` (ISO: READ|CREATE of an existing file opens with status 1;
READ|CREATE|EXCLUSIVE, WRITE|CREATE and READ|WRITE|CREATE stay EROFS), `tests/host/fs/test_ntfs.c` `mutations`
(NTFS read-only: the same four; the old `READ|CREATE == EROFS` expectation replaced), `tests/host/proc/files_test.c`
`test_optical_native` (native: `O_RDONLY|O_CREAT` opens and reads the file; `O_EXCL` and `O_RDWR|O_CREAT` EROFS; a
directory EISDIR), `tests/host/dos_file_api_test.c` `unified_drive_tests` (read-only D: view: 112Eh action 11h read
of an existing file CX=1 and closes; a missing name error 5; read/write access error 5; no critical error) and
`write_protect_tests` (the VMM path on the read-only D: view: the same three answers, and the close writes nothing).

## D2: write-protected FAT reports an existing name first

Lead decision: existing name first on write-protected FAT, as Windows 98 (`ERROR_ALREADY_EXISTS`, DOS error 5, no
INT 24h for an existing name), including the DOS path. Sources: NT FASTFAT `FatCommonCreate` (a found dirent takes
the open-existing path, the write-protect test is on the not-found path), Linux `filename_create`, Ralf Brown's
Interrupt List INT 21h AH=39h ("CF set on error, AX = error code (03h,05h)"; MS-DOS answers 05h for an existing
name) and AH=5Bh (50h file exists).

| Layer | Change |
| --- | --- |
| FAT (`src/kernel/fs/fat.c` `fat_create_hint`) | on a mounted volume that is read-only or has no write operation (`readonly`, write-protected media, revoked writes) and not in layout recovery, a valid existing name is `EEXIST` before `writable()`; a writable volume keeps the previous order (no extra lookup, no change to `writable()`'s side effects). The existing-name answer also no longer marks the volume write-protected (`write_error`) for a request that writes nothing. The vfs open already reported an existing name first (FAIL_EXISTING/EXCLUSIVE EEXIST, READ|CREATE opens) |
| DOS file API in the VMM (`src/kernel/vm/dos_file.c`, AH=39h) | an existing name is error 05h (was 50h), as the unified IFS's MKDIR (`dos_unified_ifs.c` `do_dir`) and LFN 7139h (`dos_unified_lfn.inc`) already answered |
| unified IFS (redirector MKDIR 1103h) | unchanged code; now receives EEXIST instead of EROFS on a write-protected volume, so error 05h without a critical error |

Host tests: `tests/host/fs/test_fat12.c` `readonly_case` (write-protected and DMF read-only floppies: MKDIR and
create-new of SEED.BIN EEXIST, OPEN_ALWAYS read opens, MKDIR/create/truncate of a missing name or the file's data
EROFS, `ro_reasons` unchanged, zero writes), `tests/host/dos_file_api_test.c` `write_protect_tests` (VMM INT 21h:
MKDIR of an existing directory or file error 5 with no INT 24h, writable and write-protected; 5Bh error 80; 6Ch
action 11h read open CX=1; MKDIR of a new name raises INT 24h, Fail gives 83 and 59h reports 19; no write) and
`unified_drive_tests` (redirector MKDIR of an existing name 5 without a critical error, writable and write-protected;
a new name on the write-protected volume is error 19 with the critical error DI 00h on C:).

## D3: TipTap (test_inst16 `test_is3_tiptap_two_disks`) faults at ExitWindows

**Localised hunk by hunk onto 445ff5858** (the instwin16 tip, where the test passes; trees extracted with
`git archive`, the single test run in each, logs `build/codex/bisect/`). Reading the two logs side by side gave the
first hunks to try: on 445ff5858 the harness exported the production `ExitWindowsEx`, which the USER test backend
does not accept, so InstallShield's `ExitWindows(EW_REBOOTSYSTEM)` returned and the session-end path of `run.c`
never ran (no `APP16_EXITWINDOWS` line; the decompression server finished its own work afterwards). instwin16b
round 1 (9ff35e314) gave the harness an accepting `ExitWindowsEx` that marks every live task `exiting`, and
`run.c` finishes an `exiting` task at its next native return.

| Tree | Result |
| --- | --- |
| 445ff5858 | pass, 0 faults (round 1) |
| 445ff5858 + 9ff35e314's accepting fixture `ExitWindowsEx` + `if(s->exiting)*done=1` (nothing else) | **fail, the same two faults** (`callback-stack-imbalance` at 056f:209a, then `win16-api-service` at 0087:000c error 7) |
| this tree with the fix below | pass, 0 faults, `APP16_EXITWINDOWS flags=2`, three children `status=0` |

**Cause (host, latent since fx-inst-win16 run 2).** An accepted ExitWindows ends the session: the caller ends at
the return, every other task when marked `exiting` or at its next system call (`session_end`). A task ended that way
while it is inside callbacks (InstallShield's engine and its decompression server are inside window/dialog
procedures when the script's ExitWindows returns) reached `done` at depth > 0 with its stack away from the callback
boundary, and the run loop reported `callback-stack-imbalance` (status 87). That failure set the host dying, so the
next task's API call failed with `win16-group-dying` (status 6): the second fault is a consequence of the first.
Earlier experiments that changed one side only (round 1) kept an accepting ExitWindows, so they kept the fault.

**Fix** (`sdk/win16/host/run.c`, the callback balance check in the run loop): a task that ends with the session
(`h->session_end && s->exiting`) leaves each callback level without the balance check; `callback_locked` restores
the frame saved at the callback's entry, so the native caller continues from a consistent frame and the task ends
at depth 0. Windows ends such a task where it stands: after `WM_ENDSESSION` with `wParam` TRUE "the session can end
any time after all applications have returned from processing this message" and the application "need not call the
DestroyWindow or PostQuitMessage function"
(https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession); Windows 3.1 SDK `ExitWindows` does not
return once the applications agreed (fx-inst-win16 record). The check is unchanged for a callback that returns and
for a task that ends itself inside one (INT 21h 4Ch, FatalExit), whose semantics this directive does not change.

## Round 2 reruns (this tree, one at a time, `nice -n 19`)

| Suite | Result |
| --- | --- |
| `tests/host/dos/run_dos_extenders.sh` | **PASS** (exit 0, 5:05 on the final tree): war2-ems 48 bank switches, 640x480x256 title frame, 4 mouse callbacks; Duke EMS/no-EMS at their startup-only frontier; war2-cost 1.61 exits per OPL write, PM CLI/STI 94 % fast/lean; war2-no-ems |
| `tests.host.win16.test_inst16` | **20 tests OK** (1184 s; hostfull6: TipTap failed) |
| win16 test_apps, test_rt16, test_review1436, test_execution, test_dos_kernel, test_closure, test_review_regressions, test_ui; win32 test_win16_kernel | OK |
| test_optical (20), test_ntfs_vfs (12), test_ntfs_write_paths (6), test_iso_joliet83 (4), test_mount_fixtures (29), fat12.py, files_test, run_file_api.sh, host_abi_tests.sh | OK / PASS |
| run_dos_memory.sh, run_unified_file.sh (17 CPU boots), run_dosproof_serial.sh, dosproof.py, test_dosproof (16), run_dos_fileio.sh, security test_dos_identity | PASS / OK |
| `scripts/test/host_fs_tests.sh` (full) | 90 of 91 groups; `description-slots` failed once in the full run (its log thread's plain FAT open lost a description slot to the churners) and passed three times alone: a load-dependent flake on a path this work does not change |

Negative controls (each product hunk removed alone, then restored): without the vfs.c D1 hunk test_optical fails at
the new OPEN_ALWAYS check (line 96); without the fat.c D2 hunk test_fat12 `protected` fails at
`vfs_mkdir(SEED.BIN) == -FS_EEXIST` (line 152); without the run.c D3 condition this tree fails TipTap with the two
faults of hostfull6. The f4-media probe change needs the lead's QEMU run (no host harness runs probes).
