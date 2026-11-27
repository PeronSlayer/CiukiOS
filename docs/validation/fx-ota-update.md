# fx-ota item 2 (`update`): CiukiOS update packages and rollback — host validation

- **Date:** 2026-11-09. **Worktree:** `wt/fx-ota-update` (from `wt/beta-img32`).
- **Contract:** `docs/design/ciukios-update.md` sections 1-10 (sources in its
  section 1: Wine `wineboot.c` for `WININIT.INI`, MoveFileEx
  `MOVEFILE_DELAY_UNTIL_REBOOT`, KB 267951 System Restore, KB 307852 Last Known
  Good, BearSSL `bearssl_ec.h`, the Resource Kit pages read in `build/rskt`).
- **Directive constraints checked:** every installed state has a composite
  identity (SHA-256 of `SFC.LST`) printed next to the base image SHA-256 in
  `[update] identity=... base=... applied=... rollback=...`; no update makes the
  machine unbootable (rollback set + loader fallback, power-cut harness);
  updates touch only files listed in a signed manifest (kernel path rules on top
  of the ECDSA signature); nothing reachable from outside the LAN (the kernel
  reads a file; the transport is scp/HTTP on the LAN); no new external service.

## Decisions recorded here

1. **Apply by the old kernel at the next start, then one restart** (design D1):
   the loader reads FAT only; the kernel's first action after the system volume
   mounts is the WININIT point. Rejected alternative: a FAT writer in the
   real-mode loader (no room: the loader had 647 free bytes before this work).
2. **Last Known Good count in the loader's CRC-free byte** (D3): the first
   version used bytes 60-63 and a bitwise CRC-32 in the loader; it cost 320
   bytes and left the fixed image under the 512-byte reserve
   (`test_boot_modes`). The count moved into byte 4 (bits 4-6, bit 7) and the
   CRC routine went away; the loader addition is now about 190 bytes.
3. **`raw_map` and `mode_list` to the loader BSS** (4,096 bytes freed in the
   fixed file, `startup-recovery.md` section 4 amendment): both buffers are
   written before being read (`memory_collect`/`map_normalize`,
   `video_select`), the rule the earlier `cluster`/`sector` moves followed.
   `mode_scores` and `selector_buffer` keep their addresses (checked by
   `test_boot_modes`). Fixed image: 20,049 bytes used, 4,487 free.
4. **Torn-rename recovery** found by the harness: a cut inside the FAT rename
   of `<path>.cup` leaves a bare short entry whose LFN slots are gone; the
   in-place rename (`fat_rename`, "keep the owning short entry at the same
   index") then returns `ENOSPC`. `install_file` recopies the temp into fresh
   slots and renames again; the rollback copies do the same.
5. **Purge order:** the rollback manifest is removed last, so an interrupted
   purge never leaves a set without the manifest that names it; a folder left
   without a manifest is removed at the next rollback request.
6. **`ciuki-update` has no `--reboot`:** system call 73 belongs to the
   desktop (`ciuki/power.h`); the restart is the desktop's or the SSH lane's
   reboot command (`ciuki_deploy.py --reboot-command`).

## Host results (all `nice -n 19`, this worktree)

| Check | Result |
| --- | --- |
| `tests/host/fs/test_update_apply.c` (storage harness, fake media, production FAT/VFS) | PASS: refusals (armed, base identity, signature), staging layout, torn staged file rejected, apply, rollback; **staging 143, apply 372, rollback 205 device events each cut once**, bootable after every cut, resumed to the same state, two clean FAT scans; 231,767 checks, 22 s |
| `tests/host/test_update_package.py` (3 tests) | OK: throwaway P-256 key, `make_update.py build` on a FAT16 fixture image + two manifests (5 entries: replace kernel, add tool, remove tool, BUILD.TXT and SFC.LST last; unchanged and non-system files excluded), `inspect` valid, tampered payload refused, wrong key refused, same identity refused; the kernel parser/BearSSL verifier accepts the same bytes (`update_test.c`: manifest grammar, 11 malformed variants, 23 refused paths, trial settings, hex, signature/tamper/wrong key/length) ; PEM and `update_key.h` are the same key |
| `tests/host/bootstat_test.c` (+2 tests) | 0 failures: byte-4 codec and loader model, arm/confirm/hold/count/fallback/settle/request/trial-flag |
| `tests/host/test_startup_menu.py` (30 tests, +5) | OK: `bootstat_read` against the model for 16 sectors (trial, armed below/at/saturated limit, recorded fallback, bit 7), the two-failure fallback sequence, menu `0`, trial skips the failure menu, `rollback_kernel` directory walk |
| `test_boot_modes.py` (19), `test_hwprofiles_boot.py`, `test_loader_menu.py`, `test_splash_progress.py`, `test_selftest.py`, `test_hardware_check.py`, `tests/loader_stub/test_static.py` | OK (loader free bytes 4,487 with the 1.0.1 alpha string) |
| `scripts/test/host_abi_tests.sh` | abi layout PASS (4,032 target/native checks), abi devctl PASS (106 commands distinct) |
| `tests/host/security/test_runner_contract.py` (22) | OK (sealed paths `/System/Update`, `/System/Rollback` added) |
| `tests/host/fatal_test.c`, `test_sysrecovery.py` | PASS / OK |
| Kernel-flag compile (`--target=i686-unknown-elf ... -Werror -Wframe-larger-than=4096`) | `fs/update.c`, `fs/update_manifest.c`, `fs/update_sign.c` (+ the 32 BearSSL sources of `lib/bearssl/build.py`), `fs/update_boot.c`, `core/bootstat.c`, `core/fatal.c`, `core/init.c`, `fs/security_policy.c`, `fs/sysvc_jobs.c`, `proc/syscalls_sysvc.c`: clean |
| `apps/update/update_main.c` with `ciuki-cc -fsyntax-only` | clean |
| BearSSL verifier against an `openssl dgst -sha256 -sign` DER signature (host link) | verify=0, tampered=-84 (EILSEQ) |

Not run here: `make build-full`, QEMU (the lead's; section 10 of the design
document lists the serial records to look for), the SDK rebuild that gives the
app the new `abi.h` (part of `make build-full`).

## Files

New: `src/kernel/include/ciuki/update.h`, `update_key.h`, `src/kernel/fs/update.c`,
`update_manifest.c`, `update_sign.c`, `update_boot.c`, `src/kernel/lib/bearssl/build.py`,
`apps/update/update_main.c`, `scripts/make_update.py`, `scripts/ciuki_deploy.py`,
`config/update-public-key.pem`, `tests/host/fs/test_update_apply.c`,
`tests/host/update/update_test.c`, `tests/host/test_update_package.py`,
`docs/design/ciukios-update.md`, this record.

Changed: `src/boot/ciukldr.asm` (BSS move), `src/boot/ciukldr/startup.inc`,
`elf.inc`, `src/boot/README.md`, `src/kernel/include/ciuki/bootstat.h`, `abi.h`,
`src/kernel/core/bootstat.c`, `fatal.c`, `init.c`, `src/kernel/fs/security_policy.c`,
`sysvc_jobs.c`, `src/kernel/proc/syscalls_sysvc.c`, `scripts/build_kernel.py`,
`scripts/build_image.py`, `apps/desktop/build_desktop.py`, `sdk/libciuki/recovery.c`,
`sdk/sysroot-overlay/include/ciuki/recovery.h`, `scripts/test/loader_model.py`,
`scripts/test/host_kernel_tests.sh`, `tests/host/abi_layout_test.c`,
`tests/host/bootstat_test.c`, `tests/host/test_startup_menu.py`,
`docs/build-and-run.md`, `docs/design/startup-recovery.md`.

Untracked, never committed: `legacy/local/update-key/update-private.pem` (and
`update-public.pem`) generated in this worktree's `legacy/local/`; the lead
copies them to the main clone's `legacy/local/update-key/`.

## Review round 1 (lead's independent review of 9b30b6dc3) — fixes, 2026-11-09

| Point | Fix | Regression (fails on 9b30b6dc3) |
| --- | --- | --- |
| H1 pre-apply arm cleared the progress bit: a death inside the apply was never counted | `bootstat_update_arm(limit, set, complete)`: `complete=false` before the apply keeps state 1; only the post-apply arm completes (state 0, generation+1) | `bootstat_test.c`: arm(false) → boot → fails 1 → arm(false) → two deaths → FALLBACK |
| H2 mid-apply failure left PENDING and a mixed file set | `update_boot_apply` restores the set and cancels on any failure after the manifest copy (`rolled_back`); free-space check (rollback copies + largest temp + 1 MiB) before anything is touched; `update_boot.c` settles and logs `applied=failed rollback=restored/failed` | `test_update_apply.c`: torn staged desktop → `EILSEQ`, `rolled_back`, no PENDING, old files intact; volume filled → `ENOSPC`, nothing touched |
| M1 uninitialised table destroyed | `table` flag in `update_job` | compile/inspection |
| M2 `add` over an existing file lost it; absent `replace` survived rollback | back up whenever the target exists; `ROLLBACK\<path>.absent` marker; rollback deletes marked targets | `test_update_apply.c absent_and_preexisting` |
| M3 forbidden list and component bypasses | `/System/BOOT.CFG` added, dead entries removed, `~` refused, trailing dot/space and leading space refused per component, root-level files refused | `update_test.c` paths (9 new refusals) |
| M4 `/System/Services` outside the identity | added to `SFC_INCLUDE` (baseline + identity) and to `make_update.py INCLUDE`; no longer forbidden in the kernel | `update_test.c` (`/System/Services` allowed), package test |
| M5 no restart cap in trial | byte 4 bits 1-3 count failed trial starts (loader); at 5 the Startup menu opens; cleared on completion; watchdog suspended during apply/rollback and exempt for probe/self-test/hw-check/safe/cmd-only/step/menu/ScanDisk starts | `test_startup_menu.py` (six failed starts), `bootstat_test.c` codec |
| L1 early return with FALLBACK set | cannot be cleared there (no volume/boot status); logged `[update] skipped ...`; the next ordinary start restores; documented | — |
| L2 clean shutdowns counted under manual confirm | `bootstat_clean_shutdown()` from `power.c` after the storage flush: a presented, held start ends with state 0 (still ARMED) | `bootstat_test.c` |
| L3 serve/keygen/`any` | `serve` binds the LAN interface, refuses non-private clients; `keygen` under `umask 077`; `base_identity=any` refused by the kernel and never emitted | `update_test.c` |
| log line length | `applied=` shortened to the first 16 hex digits (full target in `apply result=`) | — |
| `trial.cfg` foreign keys | refused (netlog keeps `netlog.cfg`) | `update_test.c` |

Loader after the fixes: 4,455 free bytes. Host results after the fixes (all
`nice -n 19`, the harness detached with `setsid nohup`, waited on its PID):
`test_update_apply.c` PASS with staging 143 / apply 381 / rollback 211 device
events each cut once, the H2 (torn stage → rollback + cancel, no room → refused
untouched) and M2 scenarios, 240,905 checks; `bootstat_test.c` 0 failures;
`test_startup_menu.py` 30 OK, `test_boot_modes.py` 19 OK, `test_hwprofiles_boot`,
`test_loader_menu`, `test_splash_progress`, `test_selftest`, `test_hardware_check`,
`loader_stub/test_static`, `test_update_package.py` (3), `test_sysrecovery.py`
OK; ABI layout PASS 4,032 / devctl 106; security `test_runner_contract` 22 OK;
`fatal_test` PASS; kernel-flag compile of every touched file clean;
`make_update.py` LAN helpers (bind 192.168.x, public refused). The apply reboot
path calls `netlog_flush(NETLOG_FLUSH_MS)` (weak) before `kernel_reboot()`.
