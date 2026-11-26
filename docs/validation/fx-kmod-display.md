# fx-kmod K1, display lane: the display class and CIRRUS.CKM (2026-11-25)

Scope: contract `docs/design/kernel-modules.md` KM8 (display), KM9 steps 15-16, KM10.3, KM10.6, KM10.7.1
display rows, KM11 (display key), KM12 (`[kmod] handback`). Host evidence only; the QEMU records are
listed in `build/codex/kmod-lane-display.md`.

## Sources

- Linux v6.12 `drivers/gpu/drm/drm_drv.c`: `drm_dev_enter` opens an SRCU section and refuses once
  `dev->unplugged` is set; `drm_dev_unplug` sets it, then `synchronize_srcu` so every section that saw the old
  value has finished before `drm_dev_unregister` (re-read 2026-11-25,
  https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/gpu/drm/drm_drv.c). CiukiOS uses
  `kmod_enter`/`kmod_leave` per binding in the same role; the kernel is uniprocessor, so the entry count replaces SRCU.
- Linux v6.12 `drivers/video/fbdev/cirrusfb.c`: the `pci_device_id` table that `CKM_PCI_IDS` mirrors.
- Windows 98 Resource Kit (`build/rskt`, contract section 2.1): resolution changes without a restart
  (`wrkc24_3.htm` l. 188) and the standard VGA driver of Safe Mode (`wrkc05_8.htm` l. 278): the hand-back to
  the firmware mode is the same transition.
- Repository: `fbdev.c` marker worker and change admission, `core/display.c` `recover_mode`, `video/attempt.c` DM8.

## Decisions

1. **Stub = a `display_driver` built from the manifest** (`video/registry.c`): id, name, matches (the manifest's PCI
   records), `framebuffer_bar`, `attempt_files`, `attempt_3d_mask`, no callbacks. `entries[]` keeps the old table
   order (`{.stub_id="cirrus"}` where `&cirrus_driver` stood); manifest display providers no entry names are
   appended. Companions of a stub come from the manifest for the whole boot, before and after the load (KM9 step
   15.1 proved the module agrees); the class `verify` op is `display_driver_verify_companion`.
2. **Load in the marker worker, inside the keyed attempt.** `display_attempt_prepare` on the stub, built-in
   `display_attempt_marker` BEGIN, `kmod_bind`, `probe()`, then commit (the registry replaces the stub in `bound`
   and in the table), `eligible()`, and the existing activation in the same attempt. Every refusal (bind, probe)
   CLEARs the keyed marker (a refusal is not a hang), excludes the provider and selects again; with no other
   driver the display is VESA plus software with `module_<reason>`. A failed start also clears it. A load-only
   attempt (eligible refuses) clears after probe; without `mode_adapter` the binding is ended through
   `kmod_worker_queue`.
3. **Hand-back** (`display.c`): `recover_mode` is split into admission and `recover_ladder`; the hand-back is
   `display_handback_admit` / `run` / `end` around the same ladder. A transient admission result (`-EBUSY`,
   `-EAGAIN`, `-EINTR`, `-ETIMEDOUT`) is `KMOD_FENCE_REFUSED busy_change` and records no recovery state; any other
   settled failure runs the qualified reset (`recovery_reset`) in `stop`. Outcomes NORMAL, SAFE, TEXT end the
   binding (slots cleared inside `stop`, then the change ends); BLOCKED keeps it and `accel_block()` runs.
   `fbdev_change_end` does not restart 2D while `unbind_blocked`; the class `rebind` lifts it.
4. **Commit point** (`kmod_unbind_commit_point`) is called in `change_admit` just before the accelerator `stop`,
   with the presenter released around the call (the checkpoint is disk I/O).
5. **Unlocked entry paths** (list in the report): registry readers and select walk, marker worker steps, power
   settle, self-test `qualify_3d`. DPMS/power in `display.c` run inside the change they hold.
6. **Copies** (KM10.7 rule 1): `evidence.recover_trigger/why`, `fbdev_selftest.last_recover_*` (`char[32]`),
   `step_name` (`char[24]`), registry `software_reason` and the summary reason (`char[32]`). Truncation ends in `~`.
   The `report3d` conversion stays for K2: no K1 module reaches `render3d_qualification_report`.
7. **Rule 3**: registry `recorded`/`recorded_engine`/`recorded_once` are file scope and reset by
   `display_driver_unbind`.
8. `CIRRUS.CKM` (`cirrus/module.c`): descriptor with no `init`/`exit` (both NULL is allowed by KM3), one provider,
   four PCI ids in `driver.c` order; `driver.c` keeps its literal `matches[]` (the hardware ledger parses it) and a
   host test compares both.

## Verification

`scripts/test/host_kmod_tests.sh` (display section) and the existing display, fbdev and Cirrus suites; commands and
results are in the report.
