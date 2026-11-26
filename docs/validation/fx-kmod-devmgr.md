# fx-kmod K1, lane devmgr: Device Manager catalogue and driver control (call 106)

Written 2026-11-25. Contract: `docs/design/kernel-modules.md` KM13 (catalogue,
control requests), KM10.2 (persist first), KM12 (request record), section 6
("Device Manager ABI", "Control requests (finding 8)"). Nothing here was run on
QEMU or hardware.

## Sources read

- Linux v6.12 `kernel/workqueue.c` `cancel_work_sync` (4355-4370): pending work
  is cancelled, running work is waited for. The control request draws the same
  line: `CANCEL_REQUEST` succeeds while `QUEUED`, returns `-EALREADY` once
  `RUNNING`. https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/workqueue.c
- Windows 98 Resource Kit, "restart your computer" prompt after a disable
  (`wrkc24_3.htm`, cited by KM10.2): the setting is written first and applies
  at the next start when the unbind is refused.
- Repository: `abi.h` call 99 SETTING (`CIUKI_SYSTEM_SETTING_HWPROFILES`),
  `fs/sysvc_jobs.c` `sysvc_setting_set`, `fs/sysvc.c` `sysvc_admin` and
  `sysvc_system_edit`, `core/system_settings.c` `system_hw_parse`
  (`HWPROF.CFG` grammar), `core/devices.c` (call 76 size dispatch).

## Call number

106. On 2026-11-25 (about 19:05) every local branch was checked read-only
(`git show <branch>:src/kernel/include/ciuki/abi.h` for all 1008 local heads,
searching `CIUKI_SYS_* = 106..199`): none defines a number above 105 except this
lane's worktree. `main` ends at 101, the integration head at 105
(`CIUKI_SYS_MAILSLOT`). Calling convention: `ebx` = user
`struct ciuki_driver_control *`, `ecx` = its size (as call 76).

## Decisions

1. **Return value.** 0 when the request is `DONE` (the outcome is the record's
   `result`/`step`/`reason`), `-EINPROGRESS` when the wait ends first (record
   valid, status `QUEUED` or `RUNNING`), `-EBUSY` for a conflicting action (the
   running request's id in `request_id`), `-EAGAIN` for a full table or a full
   worker queue, `-EALREADY` for a cancel that came too late. The record is
   copied out on 0, `-EINPROGRESS`, `-EBUSY` and `-EALREADY` only. A finished
   request returns 0 (not its `result`), so `-EBUSY` always means "conflict".
2. **What the kernel persists (KM10.2).** The contract says the call "writes
   the persisted setting (Disable, driver override)" but the record has no
   field to say which. K1 maps it to the two device actions:
   `UNBIND_DEVICE` writes `disabled=1`; `BIND_DEVICE` writes `disabled=0` and,
   when `name` holds a provider ID (or `-`), the driver override. The module
   actions persist nothing (an explicit unload is not a setting). The write
   edits the device's line of `HWPROF.CFG` (the file call 99 HWPROFILES writes,
   in the grammar `system_hw_parse` reads:
   `<profile>:device=<hex> disabled=<0|1> removed=<0|1> driver=<id|->`) in
   place through `sysvc_system_edit` (one deny-write handle, old text restored
   after a failed write), then re-parses the file into the kernel's own
   choices (`system_hw_parse`), so the rebind of a driver override sees it.
   The other lines (and `removed=`) are kept. A **Remove** (the `removed=1`
   flag of Device Manager) is not expressible and stays with the caller's
   call-99 write.
3. **Capacity before persistence, persistence before the id.** The order is
   exactly the contract's: validate and privilege, coalesce, capacity,
   persist, id, queue, wait. A failed write returns its error with no id
   consumed. A worker queue that refuses (full) after the write frees the slot
   and returns `-EAGAIN`; the written setting stays and applies at the next
   start.
4. **Catalogue generation.** `generation = kmod_generation() +
   kmod_request_completions()`. `kmod_generation()` (loader) is advanced by
   load, unload and refusal; `kmod_request.c` counts every completion and
   cancellation, so the generation advances on each request even if the
   loader's counter does not.
5. **Catalogue rows.** All 27 built-in drivers (the first sixteen in the
   version-3 order), then one row per provider of every manifest module:
   `name` = provider ID, `file` = `NAME.CKM`, `build` = 14 characters of the
   kernel build ID + `+` + the 16 hex digits of the module's SHA-256 prefix,
   `policy` = `Loadable driver: <display name>`. Module state: `DEFUNCT`; else a
   last refusal -> `SKIPPED` (`asd_skipped`, also as `<step>:asd_skipped`) or
   `FAILED`; else `LIVE` with a binding, `LOADED` without one (or loading or
   going), `AVAILABLE` when not loaded. `bound_devices` counts the inventory
   records that name the row and are not `ABSENT`. More than 96 rows set
   `CIUKI_DRIVER_CATALOG_TRUNCATED`.
6. **Device ids.** Only Device Manager ids of PCI functions
   (`0x10000 | bus<<8 | dev<<3 | fn`) can be bound or unbound; other ids give
   `-ENODEV`. The function's vendor/device come from the registry.
7. **Device records** keep their shape; `driver` and `reason` for a
   module-bound device are written by the display/audio/network lanes, so
   nothing changed in `devices_snapshot` (the hoisted `builtins[]` table gives
   the same rows in the same order).

## Verification

See `build/codex/kmod-lane-devmgr.md` (commands and exit codes).
