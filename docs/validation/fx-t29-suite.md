# fx-t29-suite: host kernel suite on the integrated beta-img30 tree

Lane `wt/fx-t29-suite`, based on `wt/beta-img30` (img29 plus the fx-t29 3D
and display fixes). `scripts/test/host_kernel_tests.sh` was red on the
integrated tree. It stopped at the storage loop, so every later segment had
not run since the img27 merges. This record lists each red: its cause, the
commit that broke it, and whether the product or the test was wrong.

## Sources

- POSIX.1-2017 XBD 4.13, *Pathname Resolution*
  (<https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/V1_chap04.html#tag_04_13>):
  "If a pathname begins with two successive <slash> characters, the first
  component following the leading <slash> characters may be interpreted in
  an implementation-defined manner, although more than two leading <slash>
  characters shall be treated as a single <slash> character."
- `docs/design/network-provider-contract.md` and
  `docs/design/printing-network-provider.md`: `\\server\share` and
  `//server/share` are UNC names that belong to the network provider.
- `docs/design/vfs-storage-contract.md`, fx-acc26 round 3 amendment, and
  `docs/design/win98-class-resource-management.md`, section C2. Ordinary FAT
  writes complete into the write-behind cache (Windows 98 VCACHE lazy
  writer). C2 barriers apply per batch. Durability comes from the explicit
  completion sync. The same contract (fx-17b) requires the record
  `[storage] free_count clusters=… free=… elapsed_ms=… source=background`.
- `docs/design/network-contract.md`, TCP row: `TCP_WND=65535` (fx-acc26)
  and `TCP_SND_BUF=11680`.
- Windows 98 Resource Kit, chapter 26 (`build/rskt/`): the lazy writer. This
  is already cited by the fx-acc26 validation; it is not re-quoted here.

## Reds, causes and decisions

| # | Red | Breaking commit | Kind | Decision |
| --- | --- | --- | --- | --- |
| 1 | `tests/host/fs/test_powercuts.c:258` `storage_enable_write(s,2)==0` (EROFS, `missing_chain`) | `b39997b08` fx-acc26 round 3 | stale test | `repair_cuts()` assumed that `vfs_write`+`vfs_close` makes the append durable. Under write-behind, nothing reached the medium. The test's raw directory-entry patch then produced `first=0,size=13`. The test now issues the completion sync (`vfs_commit`) before its simulated crash, as round 3 already did in `seed()`. The damage it injects and the repair it checks are unchanged. |
| 2 | `tests/host/proc/files_test.c:205` `resolve_path("///")` → ENETUNREACH | `cca1937d2` fx-bc-nw1 | **product defect** | nw1 treated any pair of leading separators as UNC, so `///` and `///dir` went to the network provider (ENETUNREACH without one). POSIX requires more than two leading slashes to resolve as one slash. A new `px_unc_prefix()` in `src/kernel/proc/posixpath.c` accepts exactly two separators followed by a non-separator. It is used by `px_validate`, the resolver's ENETUNREACH guard, `px_turn_take_path_locked` and the native network dispatch (`network_native.inc`: `pn_candidate`, `pn_path`). Because nw1 made `//name` a UNC share, the check `//Fixture dir///Nested.bin` was stale. It is now `///Fixture dir///Nested.bin` (local), with a new check that `//Fixture dir/Nested.bin` is ENETUNREACH without a provider, plus `////` → root. Win32 and DOS path parsing (`path_normalize`, `win32/files.c`, `dos_*`) keep Windows UNC rules and are not changed. |
| 2b | `files_test.c:906`, `:1832`, `:733`, `:742` (hidden behind #2) | `b39997b08` fx-acc26 round 3 | stale tests and probe expectation | Cold-cache launch tests wrote a file and then called `cache_invalidate()`, which discards dirty write-behind blocks as a media change does. They now sync first (`cold_cache_after_write`). The write-fault tests expected EIO from `write()`. Under write-behind, the failed flush or the FSInfo fault surfaces at the completion sync, which is now asserted and must stay sticky. The kernel probe `f2_files_post_commit_fault` (`src/kernel/probes/f2_probes_files.c`) now expects `error=0 fsync=-5 sticky=-5`. Its QEMU suite predicates (`tests/suites/f2-process.json`, 3 cases) and its record fixture (`tests/host/fixtures/f2/fd-table.records`) follow. |
| 3 | `tests/host/lwip/run.py --case fx-beta-winsock` line 80 | `a0300b710` fx-acc26 round 2 | stale test | `TCP_WND` changed from 11680 to 65535. `SO_RCVBUF` reports `TCP_WND` and `SO_SNDBUF` reports `TCP_SND_BUF` (`sockets.c`). The test expected 11680 for both and now names the two lwIP budgets. |
| 4 | `tests/host/security/test_logon_frames.py` link errors | `fc3da171c` fx-cursors (`iconx`/`cursorx`), `cea353a88` fx-bc-ax (`desktop_fd`) | stale test, never in a suite | The compositor decodes `.cur`/`.ani` through `pointer_image.h`, so the logon source list now carries `apps/libdeskui/iconx.c`, as `libdeskui.a` does. `pointer_dispatch_test.c` depends on folding `file_syscall` at compile time. fx-bc-ax's pipe pre-check calls weak hooks that cannot be folded, so the test binds `desktop_fd`, `channel_is_pipe` and `desktop_fd_syscall` to internal models of their production answer for a caller with no descriptor table. The test now runs in `host_kernel_tests.sh` next to `test_logon.py`. Before this lane it ran only under `make test-host`. |
| 5a | `tests/host/net/test_user_tools.py` (`user_tools_test.c:65`) | `a0300b710` fx-acc26 round 2 | stale test | NetSurf downloads buffer 64 KiB batches, so a 1-byte write to `/dev/full` is accepted. ENOSPC is now asserted at `ciuki_download_complete` and at a full-batch write. `tests/host/netsurf/download_test.c` was already updated the same way. |
| 5b | `tests/host/net/test_smb.py` `ModuleNotFoundError: scripts` | `cca1937d2` fx-bc-nw1 | stale test | The suite runs the file as a script, so it now puts the tree root on `sys.path`. |
| 5c | `tests/host/test_app_gate.py` link errors (`supervisor_probe_system_volume`, `g_boot`) | `649f4dbcd` fx-acc28 | stale test | The controller model links no owner_system. Its fake returns 0, which is the production result without owner_system. The spawn-environment harness defines `g_boot` and an aborting `supervisor_probe_system_volume`, because a gate spawn (desktop=false) never reaches it. |
| 5d | `tests/host/usb/storage_test.c:811` missing `[storage] free_count clusters=… source=background` | `2df10f77f` fx-diskmgmt2 | **product defect** | The resumable census rewrite dropped the contract's completion record. It is restored in `fat_census_step` (`src/kernel/fs/fat.c`) where the count becomes known. |
| 5e | `tests/host/usb/f1_96_test.c:284` (1 MiB writes cut barriers fourfold) | `b39997b08` fx-acc26 round 3 | stale test | Batches now set the barrier count, not the application chunk size. Measured before round 3: 64 KiB chunks needed 336 SYNCHRONIZE CACHE and 1 MiB chunks 84. Measured after: 13 for both. The test now requires identical work for both chunk sizes and at most 4 barriers per MiB, which is stricter than the old 1 MiB bound of 16 per MiB. |
| 5f | `bind_freeze_test` build: `task_foreground` undeclared | `b135dcb94` fx-fgproc | stale test | The run-queue slicer in `tests/host/usb/storage_run.sh` now extracts `task_foreground`, which `priority_base` calls. |

| 5g | `tests/host/irq_work_replay.py` `firmware-input` build: `irq_fixture_main()` called with too few arguments | `e872e0dbd` fx-bc-pwst | stale test | `v86_test.c`'s `main` now takes `argc`/`argv`. The replay passes them (`argc=True`). With no argument, every case runs. |
| 5h | `irq_work_replay.py` `vm-clock`: `dosvm_create` failed, then a slot-alignment check | `de5387966` fx-lowmem | stale test | The replay's own `main` now allocates page-aligned RAM and calls `init_slot_storage()`, as `dosvm_test.c`'s `main` does. |
| 5i | `tests/host/lwip/fd_run.py` link: `storage_format_status` undefined | `34b93339e` fx-bc-fm2 | stale test | `fd_test.c` has its own storage-maintenance stubs. They now include the format-status stub that `1190eaae0` added to the other harnesses. This was the only harness still missing it. |

## Open: Warcraft II demo in `run_dos_extenders.sh` (not fixed)

`war2-ems` exceeded the runner's 1800 s timeout. This is extreme slowness,
not a hang. With line-buffered output, virtual seconds 4→5, 5→6 and 6→7
took 11, 5 and 5.5 minutes of host time; every other virtual second took
about 2 s. Five gdb samples during a slow phase were all inside
`dosvm_vga_dac_burst`'s speculative look-ahead (`cvx_execute`, look-ahead
copies; `dosvm_vga.c:1180/1181/1192`), reached from `#GP` traps on trapped
DAC ports. The same slowness appears with a runner built from the
`e7bb7b0aa` VM sources (beta-img26 base) against the same guest image. So
the img27–img29 VM-code merges did not introduce it. Every run used a guest
image built from this tree, so the guest-image side is not cleared. The lead
should decide whether to bisect the image side or the harness environment.

## Product-code changes (image rebuild needed)

- `src/kernel/proc/posixpath.c`, `src/kernel/proc/network_native.inc`:
  three or more leading slashes resolve locally (POSIX). Exactly two leading
  separators remain UNC.
- `src/kernel/fs/fat.c`: the free-count completion record is restored.
- `src/kernel/probes/f2_probes_files.c`: the f2 `fd-table` probe's expected
  write result (test boots only).

## QEMU evidence still needed

- f2 process suite (`tests/suites/f2-process.json`, fd-table cases): the
  record must read
  `case=post-commit-fault owner=synthetic_block issued_errors=1 count=3 error=0 fsync=-5 sticky=-5 committed=1 quarantined=1`.
- A boot with an unknown FSInfo FAT32 stick, or a large fixed FAT32 volume
  that counts in the background, must log
  `[storage] free_count clusters=<n> free=<m> elapsed_ms=<t> source=background`
  once per completed count.
- The lead runs `python3 -B tests/host/test_runner_f2_alignment.py`, which
  takes the runner lock, because it uses the edited f2 fixtures.
