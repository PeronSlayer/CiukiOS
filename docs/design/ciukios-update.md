# CiukiOS update packages, rollback and the trial cycle (fx-ota)

- **Directive:** `docs/directives/fx-ota.md` (owner decision 2026-11-08 23:53; addenda:
  item 3 is an SSH server, "Autonomous operation").
- **Lanes:** this document is shared by the three fx-ota lanes; each lane owns its
  section. Sections 1-8 and 10 are the `update` lane's (worktree
  `wt/fx-ota-update`). Section 9 lists the interfaces the `netlog` and SSH lanes
  consume or provide; those lanes add their own sections below it.
- **Status:** host-tested (`docs/validation/fx-ota-update.md`); the QEMU end-to-end
  check (section 10) is the lead's.

## 1. Reference behaviour and sources

| Model | What CiukiOS takes from it | Source |
| --- | --- | --- |
| Windows 98 `WININIT.INI` `[rename]` | Pending file operations recorded while the system runs and performed at the **next start, before the rest of the system loads**; `NUL` as the destination deletes; entries run in order; the file is renamed `WININIT.BAK` afterwards so the operations run once | Wine `programs/wineboot/wineboot.c` (`wininit()`: "Performs the rename operations dictated in %SystemRoot%\Wininit.ini", processed before `pendingRename()`), [raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c); the Resource Kit's "Finished updating files, continuing to load Windows" message (`build/rskt/wrkappd_3.htm`, `wrkc27_1.htm`, read in place) |
| Windows NT/XP `PendingFileRenameOperations` | The same model with the operation list in the registry; "the system moves the file immediately after AUTOCHK is executed, but before creating any paging files"; delete = empty destination; administrators or LocalSystem only; operations complete "in the same order that they were issued" | [MoveFileExA, MOVEFILE_DELAY_UNTIL_REBOOT](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa) |
| Windows 98 System File Checker | The sealed baseline of system files with size and SHA-256 (`C:\SYSTEM\SFC.LST`, G14 section 2.6); "Restore file" backs the current file up before replacing it | Resource Kit "Using System File Checker" (`build/rskt/wrkc27_3.htm`), `docs/design/startup-recovery.md` 2.6 |
| Windows 98 Registry Checker `scanreg /restore` | A bounded set of previous good copies kept on the system volume, restorable at start | Resource Kit (`build/rskt/wrkc31_3.htm`), `startup-recovery.md` 2.5 |
| Windows Me System Restore | Restore points created before installs and by the update agent, stored on the system drive (`_RESTORE`, a bounded data store), system files only (user documents excluded), restorable from Safe Mode | Microsoft KB 267951 "Description of the System Restore utility in Windows Millennium Edition" ([mirror](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/267/951.HTM)); [Wikipedia, System Restore](https://en.wikipedia.org/wiki/System_Restore) |
| Windows XP Last Known Good Configuration | The control set that reached a **successful logon** becomes the known-good one; the user chooses it from the F8 Startup menu when the current one fails; "changes made since the last successful startup are lost" | Microsoft KB 307852 ([mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/307/852.HTM)); [Computer Hope, Last Known Good](https://www.computerhope.com/issues/ch000626.htm) |
| Windows 10 `bootstatuspolicy` | Automatic recovery after **two** consecutive failed starts (the default of `BOOTSTAT_UPDATE_DEFAULT_LIMIT`) | BCD `bootstatuspolicy` documentation |
| BearSSL 0.6 | ECDSA over P-256 with SHA-256, DER signatures (`br_ecdsa_i31_vrfy_asn1` on `br_ec_p256_m31`, "1 on success, 0 on error"); `br_ec_public_key {curve, q, qlen}` with `BR_EC_secp256r1 = 23`, "all curve points are represented in uncompressed format" | [bearssl.org API, bearssl_ec.h](https://bearssl.org/apidoc/bearssl__ec_8h.html); `third_party/bearssl/inc/bearssl_ec.h` (upstream verbatim, MIT) |
| CiukiOS storage contract | C2 ordering: data initialization, detached chain, link publication, directory publication, FSInfo; delete and rename keep their operation-specific ordering; "ordinary overwrite contents are not crash-atomic" | `docs/design/win98-class-resource-management.md` C2, `docs/design/vfs-storage-contract.md` "Publication groups" |
| CiukiOS boot status | Partition sector 9 `CBS1`: byte 4 is the loader's, outside the CRC; the kernel owns every other byte | `docs/design/startup-recovery.md` 2.1, `src/kernel/include/ciuki/bootstat.h` |

Decisions taken from them:

- **D1. Apply at the next start, before any system file is opened, by the running
  (old) kernel; then restart once.** The real-mode loader reads FAT only
  (`startup-recovery.md` 2.1), so WININIT's "before the system loads" point is
  the first thing the kernel does after the system volume is mounted
  (`core/init.c`, right after `storage_init`): no driver, font, DLL or program
  has been opened yet. The new files are then on disk while the old kernel is
  in memory, so the apply boot restarts (one extra start, like Windows Update's
  restart). The identity switches only after the whole set is in place.
- **D2. Previous version always selectable: a rollback set, never a second
  image.** Every replaced or removed file's previous bytes go to
  `C:\SYSTEM\ROLLBACK\<path>` before the new bytes are published; the set stays
  until the next update replaces it, so "0. Previous CiukiOS version" in the
  Startup menu always works for the last update (XP keeps one Last Known Good
  control set, not a history).
- **D3. Last Known Good counted by the loader in its own byte.** The loader
  cannot write a FAT file, and recomputing the record's CRC in real mode costs
  loader bytes; byte 4 of the record (already the loader's and already outside
  the CRC) carries the failed-start count and the fallback request
  (section 5). The kernel confirms the version when the desktop presents its
  first full frame (XP: the successful logon), or when `ciuki-update confirm`
  runs in the trial configuration.
- **D4. The signature is the authority on what an update may touch, with
  kernel-side path rules as the floor.** The kernel verifies the signature and
  every file hash as SYSTEM, and refuses paths outside the system file set
  (section 3.3) whatever the manifest says.
- **D5. One package format for every transport.** The same `.cup` bytes go
  over scp (the trial cycle), HTTP on the LAN (`make_update.py serve`) or a
  share; the CiukiOS side reads a file.

## 2. Identities

- **Installed identity** = SHA-256 of `C:\SYSTEM\SFC.LST`, the sealed baseline of
  system files (`sha256 size path` per file, written by `scripts/build_image.py`
  `stage_sfc` from the same records as `build-manifest.json`). Every update ships
  the new `SFC.LST` as its **last** file, so the identity changes only once the
  whole set is in place; `scripts/make_update.py` recomputes the base identity
  from the base build's manifest (`sfc_list_text`) and the kernel reads it from
  the volume (`update_identity`).
- **Base image** = SHA-256 of the image the machine was installed from. An image
  cannot contain its own hash (`BUILD.TXT` says "see release page"), so the first
  package applied records it (`C:\SYSTEM\UPDATE\BASE.TXT`) from its
  `base_image_sha256` line; until then the kernel prints `base=unknown`. A later
  package built for another base image is refused (`ESTALE`).
- **Build identity** (`/System/BUILD.TXT`, `build_manifest_id`) is the source
  provenance quoted by the Hardware Report; it is replaced by the update like any
  system file.

The boot log prints, at every start, right after the system volume is mounted:

```
[update] identity=<sha256 of SFC.LST> base=<image sha256|unknown> applied=<first 16 hex of the target|none|failed|deferred-readonly> rollback=<none|present|armed|restored|failed|deferred-readonly>
```

(at most about 200 of the log line's 254 bytes; the `apply result=` record
names the target identity in full)

`applied=` names the identity this start installed (the apply boot, which then
restarts); `rollback=armed` means a rollback set exists and the version has not
been confirmed yet; `restored` means the loader asked for the previous version
and this start put it back. The `[update] apply result=...`, `[update]
rollback result=...`, `[update] armed ...` and `[update] confirmed ...` lines
give the details (`fs/update_boot.c`, `core/bootstat.c`).

## 3. The package (`.cup`)

### 3.1 Container

```
offset 0   "CUP1"
offset 4   u32 manifest bytes (m, <= 262144)
offset 8   u32 signature bytes (s, <= 80: DER ECDSA)
offset 12  u32 payload bytes (p)
offset 16  manifest text (ASCII, LF lines)
16+m       DER ECDSA P-256 signature of SHA-256(manifest text)
16+m+s     the files' bytes, concatenated in manifest order, no padding
```

`src/kernel/include/ciuki/update.h` defines the limits; `scripts/make_update.py`
writes it; `fs/update.c` reads it through a bounded `update_source`.

### 3.2 Manifest

```
cup=1
version=<version_full of the new build>
created=<ISO 8601 UTC>
base_image_sha256=<64 hex|unknown>
base_identity=<64 hex|any>
target_identity=<64 hex>
file replace <size> <sha256> <path>
file add <size> <sha256> <path>
file remove 0 - <path>
```

Header lines come first, in any order, unknown keys tolerated (a newer tool's
fields are still covered by the signature); `base_identity` is always the
installed identity the package was built for (no wildcard, review L3); `file`
lines follow, at most 4096.
Paths are the `SFC.LST` spelling (`/System/VMM.ELF`, `/Programs/desktop`), at
most 159 bytes. Payload offsets are the running sum of the add/replace sizes.

**Signing key.** ECDSA P-256 generated on the development PC
(`make_update.py keygen`): the private key stays untracked in
`legacy/local/update-key/update-private.pem` (mode 600); the public half is
tracked twice, `config/update-public-key.pem` and the kernel's
`src/kernel/include/ciuki/update_key.h` (the 65-byte uncompressed point), and
`tests/host/test_update_package.py` checks they are the same key. Replacing the
key means a new image: a machine verifies only with the key its kernel carries.
The host tool signs with `openssl dgst -sha256 -sign` and verifies the result
with the public PEM before writing the package; the kernel verifies with
BearSSL's `br_ecdsa_i31_vrfy_asn1` (`fs/update_sign.c`, sources listed in
`src/kernel/lib/bearssl/build.py`, compiled into `VMM.ELF` by
`scripts/build_kernel.py`).

### 3.3 What an update may touch

`make_update.py` ships only the SFC baseline set (`SFC_INCLUDE` of
`scripts/build_image.py`: `/Programs/`, `/System/VMM.ELF`, fonts, icons, assets,
hwids, rescue, cursors, sounds, Win32, NetSurf, wallpapers, firmware,
`/Windows/System/`, `/Windows/Fonts/`, the two `/Windows/*.exe`) plus
`/System/DOS/`, `/System/Web/`, `/System/BUILD.TXT` and `/System/SFC.LST`.
`/System/Services/` (accounts, logon, logon-ui, registry) is part of the SFC
baseline and of the identity since review M4 (`scripts/build_image.py`
`SFC_INCLUDE`): a kernel ABI change ships them with the kernel.
The kernel (`update_path_allowed`) refuses, whatever the signature says:
relative paths, root-level files, `.`/`..`, `//`, `\`, DOS-invalid characters,
FAT alias names (`~`, review M3), components with a trailing dot or space or a
leading space, `<path>.cup` (its own temporary name), and anything under
`/System/Update`, `/System/Rollback`, `/System/Security`, `/System/Registry`,
`/System/Logs`, `/System/Settings`, `/System/SysBckup`, `/System/Drivers`,
`/Windows/Profiles`, `/Documents`, `/System/PAGEFILE.SWP`, `/System/DOSBOOT.CFG`,
`/System/BOOT.CFG` (the loader's real configuration). User data, settings, logs
and secrets are never part of an update (System Restore excludes My Documents
for the same reason).

## 4. Staging (the update client, administrators only)

`ciuki-update stage <package>` (and `ciuki-update <package>`) calls system call
99 op `CIUKI_RECOVERY_UPDATE` action `STAGE` (`abi.h`, `struct ciuki_update_job`).
The kernel (`proc/syscalls_sysvc.c` -> `fs/update.c update_stage`):

1. checks the caller is a live administrator or SYSTEM (`sysvc_admin`), opens
   the package **as the caller** (`file_image_open_as`: the frozen whole-file
   snapshot, so a file the caller may not read is refused);
2. verifies the header, the signature, parses the manifest, checks the payload
   total, every path (3.3), the base identity against the installed one
   (`ESTALE` otherwise, unless `base_identity=any`), the base image against
   `BASE.TXT` when both are known, and the free space (twice the payload plus
   4 MiB: staged bytes and the rollback copies);
3. refuses while an earlier update is still **armed** (`EBUSY`: confirm or roll
   back first), and removes the leftovers of an earlier staging;
4. streams each add/replace file into `C:\SYSTEM\UPDATE\STAGE\Fnnnnnnn.BIN`
   (index = manifest position), hashing while writing; a mismatch is `EILSEQ`
   and the staging is undone;
5. writes `C:\SYSTEM\UPDATE\MANIFEST.CUP` (header + manifest + signature, payload
   length 0) and **last**, committed, `C:\SYSTEM\UPDATE\PENDING`: its presence
   arms the apply. A power cut before it leaves nothing armed; a later staging
   or `ciuki-update cancel` cleans up.

`/System/Update` and `/System/Rollback` are `POLICY_SEALED`
(`fs/security_policy.c`): only SYSTEM writes them. `ciuki-update status` prints
`identity= base= state= fails= limit= generation= pending= target= version=
files= rollback_set= trial= held= reason=` as `key=value` text for scripts.

## 5. Boot status: Last Known Good in the loader's byte

Partition sector 9 (`CBS1`, `startup-recovery.md` 2.1) gains, with no change of
version or CRC rule:

| Offset | Owner | Field |
| --- | --- | --- |
| 4 | loader | bit 0 start in progress (as before); **bits 1-3** consecutive failed starts of a trial machine (review M5: at 5 the loader opens the Startup menu instead of restarting forever; cleared when a start completes); **bits 4-6** failed starts of the ARMED version; **bit 7** the rollback set is wanted (counted limit, or the Startup menu's 0) |
| 60 | kernel | `update_state`: 0 NONE, 1 ARMED (a new version boots for the first time), 2 FALLBACK (the kernel's own request, `ciuki-update rollback`) |
| 61 | kernel | reserved, 0 |
| 62 | kernel | `update_limit`: failed starts before the fallback, 1-7 (default 2) |
| 63 | kernel | flags: bit 0 TRIAL (trial configuration), bit 1 ROLLBACK_SET (a set exists) |
| 64 | kernel | `update_generation`: updates applied on this installation |

Byte 4 stays outside the CRC, so the loader keeps writing it without
arithmetic; all eight bits are now used.

**Loader** (`src/boot/ciukldr/startup.inc` `bootstat_read`/`bootstat_write`,
`elf.inc` `rollback_kernel`; model `bootstat_loader_state` in `bootstat.h` and
`scripts/test/loader_model.py`):

- at `bootstat_read`: byte 63 bit 0 sets `startup_trial`; byte 4 bit 0 set
  (the previous start never completed) sets `CBI_F_BOOT_FAILED`, and opens the
  failure menu only when not in trial configuration (the kernel's Automatic
  Skip Driver still runs); when byte 60 is ARMED the failure count in bits 4-6
  goes up by one (saturating at 7) and, at `update_limit`, bit 7 is set;
- bit 7 (new or recorded) or byte 60 = 2 sets `update_fallback`: `elf_load`
  then opens `SYSTEM/ROLLBACK/SYSTEM/VMM.ELF` (three `directory_find` steps,
  folders checked, `L:ROLLBACK` on the serial line) and falls back to
  `SYSTEM/VMM.ELF` when the set has no kernel. When `SYSTEM/VMM.ELF` itself is
  missing (a cut between an update's delete and rename) the loader also takes
  the rollback copy: that is the old kernel, which resumes the apply;
- the Startup menu's new item `0. Previous CiukiOS version` selects Normal and
  sets `update_fallback`;
- `bootstat_write` writes byte 4 = the computed byte | bit 0 | (bit 7 when
  `update_fallback`), nothing else.

**Kernel** (`core/bootstat.c`): `bootstat_decode` reads the counts and the
fallback bit from byte 4 (`update_state` becomes FALLBACK when bit 7 is set);
`bootstat_update_arm(limit, rollback_set, complete)`: before the apply with
`complete=false` (ARMED, fails 0, this start **stays in progress**, so a crash,
hang or watchdog inside the apply is a counted failure and the second one
loads the rollback kernel, which restores the set and cancels the package:
review H1), after the apply with `complete=true` (state 0, generation+1: the
apply boot is not a failure of the new version). Completion of a start
(`complete_locked`: first full desktop frame and no class active) settles an
ARMED version to NONE, `[update] confirmed generation=<n> boot=<n>`; the
rollback set stays and the ROLLBACK_SET flag keeps the menu item meaningful.
`bootstat_hold_completion(true)` (trial `update_confirm=manual`) keeps the start
"in progress" past the first frame until `ciuki-update confirm` releases it, so
a version that reaches the desktop but never answers SSH still counts as a
failed start at the next boot. An **orderly shutdown** of such a held start
(`bootstat_clean_shutdown`, called by `core/power.c` after the storage flush)
ends it with state 0, still ARMED: only unclean ends count (review L2).

## 6. Boot-time apply and rollback (`fs/update.c`, `fs/update_boot.c`)

`update_boot_service()` runs in `core/init.c` right after `storage_init()`
(and `file_clock_start`), before `files_bootstrap`, the audio, network and USB
classes and the desktop: no system file has been opened. It skips probe boots
(`CBI_F_TEST_REQUEST`), Setup mode and Safe mode without disks. It reads the
trial settings (5.4), then:

- **FALLBACK** (byte 4 bit 7 or byte 60 = 2): waits (up to 60 s) for the system
  volume's write session, then `update_boot_rollback`, `bootstat_update_settle`,
  the record; the start continues: the loader already loaded the rollback
  kernel, which is the one the restored files belong to, so no restart is needed.
- **PENDING present**: `bootstat_update_arm(..., complete=false)` **first** (a
  start that dies inside the apply counts toward the fallback, and the loader
  loads the rollback kernel once that exists), `update_boot_apply`, the record,
  `bootstat_update_arm(..., complete=true)`, then `storage_sync()`,
  `netlog_flush(NETLOG_FLUSH_MS)` (weak; the netlog lane's streamed records
  reach the collector) and `kernel_reboot()`. A failed apply (review H2) never
  leaves a mixed system:
  `update_boot_apply` itself restores the set and cancels the package
  (`rolled_back`), the kernel settles the boot status and the start continues
  on the previous files with `applied=failed rollback=restored`; a failure
  inside that restore is reported as `rollback=failed` for the lead.
- A probe, Setup or Safe mode without disks cannot touch the volume or the
  boot status: a FALLBACK request then stays recorded (`[update] skipped ...`)
  and the next ordinary start restores the set (review L1).
- otherwise, the record; with `update_confirm=manual` and an ARMED version,
  the completion hold.

`update_boot_apply` (idempotent, resumable at any point):

1. `PENDING` present, `MANIFEST.CUP` re-verified (signature, grammar);
2. room: the current bytes of every existing target not yet copied, plus the
   largest file (the in-flight temp), plus 1 MiB, against `vfs_free_space`;
   `ENOSPC` cancels the package before anything is touched (review H2);
3. the rollback set: an old (confirmed) set is purged, manifest last; the
   manifest is copied to `ROLLBACK\MANIFEST.CUP` (a set that already holds the
   same manifest is this update's interrupted run);
4. for each entry in manifest order, **whatever its action says** (review M2):
   an existing target without a copy yet is copied to `ROLLBACK\<path>.cup`
   then renamed to `ROLLBACK\<path>` (a torn copy is redone); an absent target
   is recorded as `ROLLBACK\<path>.absent`; a remove deletes the target; a
   target that already has the new size and hash is skipped; otherwise the
   staged bytes go to `<path>.cup` (hash checked while copying), then **delete
   target, rename temp** (the storage contract's delete/rename ordering;
   "ordinary overwrite contents are not crash-atomic", so no file is ever
   overwritten in place);
5. `APPLIED.TXT` (target identity, version), `BASE.TXT` when still unknown,
   then `PENDING` deleted first and the staged bytes removed;
6. on any failure after step 2: `update_boot_rollback` (the set goes back,
   the package is cancelled), `rolled_back` reported.

A cut between the delete and the rename leaves `<path>.cup`; the next run finds
it complete (hash) and renames it. A torn rename can leave the temp as a bare
short entry (its LFN slots lost); the in-place FAT rename then has no slot for
the final name's LFN (`fat_rename`: "keep the owning short entry at the same
index"), so `install_file` recopies the temp into fresh slots and renames
again. The same steps run for the rollback copies.

`update_boot_rollback` (reverse order): a file with a rollback copy is put back
through the same temp/delete/rename sequence (skipped when the target already
matches the copy); a target recorded `.absent` is deleted; an entry the apply
never reached (neither copy nor record) is left alone. Then the set is purged (manifest
last), `APPLIED.TXT` says `rolled_back=1`, and a pending package of the version
being abandoned is cancelled first.

Power-cut evidence: `tests/host/fs/test_update_apply.c` cuts every device event
of a staging (143), an apply (372) and a rollback (205) once on the production
FAT/VFS over the fake media; after each cut the volume must still boot
(`SYSTEM/VMM.ELF` complete, or its rollback copy), the resumed operation must
reach the same final state as an uninterrupted one, and both FAT copies scan
clean.

### 6.1 Trial settings (`C:\SYSTEM\SETTINGS\trial.cfg`)

One `key=value` per line (LF or CRLF, `#`/`;` comments), parsed by
`update_trial_parse`; **only the keys below**: the lead decided that netlog
keeps its own `netlog.cfg`, so a foreign key makes the file invalid (defaults
apply, `[update] trial.cfg invalid`). Written by `ciuki-update trial on [key=value ...]` /
`trial off` (system call 99 `SETTING` id `CIUKI_SYSTEM_SETTING_TRIAL`, validated
by the same parser) or by the trial image's preparation.

| Key | Values | Effect |
| --- | --- | --- |
| `trial` | `0`/`1` | bit 0 of boot-status byte 63: the loader never opens the failure menu or waits for a key; enables the two settings below |
| `update_fallback_boots` | 1-7 (default 2) | `update_limit` of the next apply |
| `update_confirm` | `desktop` (default) / `manual` | manual: the start completes only when `ciuki-update confirm` runs |
| `fatal_restart_seconds` | 0-3600 (0: wait for a key) | `core/fatal.c`: the fatal screen restarts the machine by itself after the crash record is on the serial line and in the black box (`blackbox_panic` emergency write); a key still decides earlier |
| `boot_watchdog_seconds` | 0 or 60-3600 | `update_watchdog_poll` (the storage writer's one-second turn): a start without a desktop frame within the limit panics, which restarts (above) and counts as a failed start. Suspended while the apply or the rollback runs, and exempt for probes, self-test, hardware check, Safe mode, command prompt, step-by-step, a shown menu and a start that runs ScanDisk (review M5) |

**Restart cap (review M5).** Every failed start of a trial machine (byte 4 bit
0 set at the next boot) counts in bits 1-3; at 5 consecutive failures the
loader opens the Startup menu (30 s countdown) instead of restarting forever;
a completed start clears the count.

## 7. User-space interface

- **`/Programs/ciuki-update`** (`apps/update/update_main.c`, console only):
  `status` (default), `stage <package.cup>` or `<package.cup>`, `confirm`,
  `cancel`, `rollback`, `trial on [key=value ...]`, `trial off`. Output is
  `key=value` lines and `result=<0|-errno> [error=...]`; exit 0 success, 1
  refused/failed, 2 usage. The restart that applies a staged package is the
  caller's (the desktop's Restart, or the SSH lane's reboot command): system
  call 73 belongs to the desktop (`ciuki/power.h`).
- **SDK:** `int ciuki_update(struct ciuki_update_job *)` (`ciuki/recovery.h`,
  `sdk/libciuki/recovery.c`); errors: `EPERM`, `EILSEQ`, `ESTALE`, `EBUSY`,
  `ENOENT`, `ENOSPC`, `EINVAL`.
- **ABI:** `CIUKI_RECOVERY_UPDATE 13u`, `struct ciuki_update_job` (640 bytes,
  rows in `tests/host/abi_layout_test.c`), `CIUKI_SYSTEM_SETTING_TRIAL 10u`,
  `ESTALE 116`.

## 8. Host tools and the one-command trial cycle

- `scripts/make_update.py keygen | build | inspect | serve` (section 3; usage in
  `docs/build-and-run.md`). `keygen` creates the private key under `umask 077`;
  `serve` binds the interface toward the LAN by default and refuses clients
  outside RFC 1918/loopback/link-local (review L3). `build` reads the new image's `build-manifest.json`,
  diffs it against the base (`build-manifest.json` or the base `ciukios.img`,
  whose `SFC.LST`/`BUILD.TXT` are read with `mcopy`), extracts the changed
  files from the new image with `mcopy`, signs, verifies with the public PEM and
  writes `build/f0/update/<version>-<identity8>.cup`.
- `scripts/ciuki_deploy.py --host <ip>`: build the package against the last
  deployed manifest (`legacy/local/deploy/installed-manifest.json`; `--base` the
  first time), `scp` it to `/Documents/Updates/`, `ssh ... ciuki-update stage`,
  the SSH lane's reboot command, wait for SSH, poll `ciuki-update status` until
  `identity=` is the target (or `state=fallback`), `ciuki-update confirm`, save
  the deployed manifest, collect `ciuki-logs` and the netlog files into
  `legacy/local/physical/<identity>/deploy-<timestamp>/`, one result line, and a
  JSON line per deployment in `legacy/local/deploy/journal.jsonl`. Plain
  `ssh`/`scp` with the lead key (`legacy/local/ssh/lead_key`).

## 9. Interfaces with the other lanes

| Who | What | Where |
| --- | --- | --- |
| SSH lane (Dropbear) | runs `/Programs/ciuki-update stage <path>` with administrator authority after an scp into a folder the session may write (default `/Documents/Updates/`); provides the reboot command (`ciuki_deploy.py --reboot-command`, default `ciuki-reboot`) and `ciuki-logs`; installs the lead key in the trial configuration | section 7, `scripts/ciuki_deploy.py` |
| SSH lane | may hold the Last Known Good decision: with `update_confirm=manual` the start completes only on `ciuki-update confirm`; a liveness watchdog of its own may call `panic()` so the fatal restart and the loader's count run | section 5, 6.1 |
| netlog lane | independent; keeps its own `netlog.cfg` (lead decision: `trial.cfg` accepts only the keys of 6.1); the `[update] identity=...` record is one of the streamed lines; `ciuki_deploy.py` copies the netlog files under `legacy/local/physical/<identity>/net/` written since the deployment started | section 2, 8 |
| Image build | `build/f0/update/` holds packages; `config/update-public-key.pem` and `ciuki/update_key.h` must agree (`test_update_package.py`) | section 3.2 |

### 9.1 Still needing physical access

- Power loss during the apply or the rollback is safe (section 6) but a machine
  whose BIOS boot order, disk or cable is wrong needs a hand; the loader cannot
  be updated by a package (`/CIUKILDR` is refused): a loader change needs the
  disk rewritten (`dd` of a new image).
- A boot-status record overwritten by foreign data (`bootstat_decode` false)
  disables the counting for that installation until the sector is reinitialized
  by an image write.
- Both the new and the rollback kernel failing before `storage_init` leaves the
  machine at the fatal screen (trial: restarting every `fatal_restart_seconds`);
  the loader keeps loading the rollback kernel, so only a disk rewrite recovers.

## 10. Lead's end-to-end check (QEMU)

1. Boot the integrated image; the boot log shows
   `[update] identity=<I0> base=unknown applied=none rollback=none`.
2. Change one line (a program or a font), `make build-full`, then
   `python3 scripts/make_update.py build --base <manifest of step 1> --image build/f0/ciukios.img`
   (the base manifest is the one saved from step 1's build directory, or
   `--base <step 1 image>`).
3. Push the package (scp once the SSH lane lands, or copy it into the guest's
   `/Documents/Updates/` through the overlay), `ciuki-update stage ...`, reboot.
   Expected serial records, in order: `[update] armed limit=2 generation=1`,
   `[update] apply result=0 files=N changed=N ...`, `[update] identity=<I1>
   base=<image sha256> applied=<I1> rollback=armed`, `[update] restarting after
   apply`; then the new version: `[update] identity=<I1> ... rollback=armed`,
   `[update] confirmed generation=1 boot=<n>` at the desktop.
4. Rollback: `ciuki-update rollback`, reboot: the loader prints `L:ROLLBACK`,
   the boot log `[update] rollback result=0 files=N restored=N ...` and
   `[update] identity=<I0> ... rollback=restored`; the Startup menu's `0`
   does the same after a confirmed update.
5. Automatic fallback: stage a package whose kernel panics early (or set
   `boot_watchdog_seconds=60` with a version that never presents the desktop);
   after two starts the loader prints `L:ROLLBACK` and the old identity is back.
