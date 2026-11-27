# fx-kmod K2, lane unbind: what a display module leaves in the kernel at unbind

Directive `docs/directives/fx-kmod.md` "Implementation K2"; contract
`docs/design/kernel-modules.md` KM4, KM10 (10.3, 10.4, 10.6, 10.7, 10.7.1),
section 5 K2, sections 11 and 12. Lane brief: `build/codex/kmod-k2-lanes.md`
"Lane `unbind`". Host evidence only; the QEMU records for the lead are in
`build/codex/kmod-k2-lane-unbind.md`.

## Sources

- Linux v6.12 `kernel/kthread.c` `kthread_stop`: "Sets
  kthread_should_stop() for @k to return true, wakes it, and waits for it to
  exit." (https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/kthread.c)
- Linux v6.12 `drivers/gpu/drm/drm_drv.c` `drm_dev_enter`/`drm_dev_exit`
  (the per-device admission KM10.3 cites) and `drm_dev_register`/
  `drm_dev_unregister` (a registration paired with its removal before the
  driver's module goes);
  `drivers/gpu/drm/drm_file.c` `drm_open` takes the driver's file operations
  through `fops_get`, so every open file holds a reference on the driver's
  module, and `kernel/module/main.c` `try_stop_module` refuses
  `delete_module` while the count is not zero.
- Linux v6.12 `include/drm/drm_drv.h` `struct drm_driver`: optional parts
  are reached through hooks that are NULL when absent, not through weak
  symbols.
- xorg-server 1.7.7 `hw/xfree86/common/xf86Helper.c`
  `xf86AllocateScrnInfoPrivateIndex` (a per-process count,
  `xf86ScrnInfoPrivateCount`) and `hw/xfree86/loader/loadmod.c`
  `UnloadModule` (a driver module is unloaded after its screens are closed).
- Windows 98 Resource Kit (owner's copy, `build/rskt`), chapter 5
  (`wrkc05_8.htm`, Automatic Skip Driver: a device is marked before its
  driver starts); Windows 95 DDK `CONFIG_TEST` (a refused stop continues as
  before), as already cited by KM10.1.

## Decisions

1. **The 3D report is a provider operation** (KM10.7.1 "Convert").
   `struct display_driver` gains `qualification_report(struct
   display_3d_report *)` as its last member (the display schema root's
   layout version changes, as expected); the report carries `char` arrays,
   filled by bounded copies (`display_report_text`, `~` on truncation). The
   self-test reads it between `display_driver_enter` and
   `display_driver_leave`; a refused entry reads as "no 3D backend". No
   built-in unit names the Savage symbol (`savage3d_qualification_report`,
   set in `s3savage_driver`).
2. **Savage's lockup reporter** is withdrawn by the provider's own settled
   stop (`runtime_stop`, after the register lease is released); a stop that
   fails keeps it, because the binding is then `QUARANTINED` and the module
   stays loaded. The display class still clears it (`display_slots_clear`).
3. **The render3d service and its DRM client** (`core/render3d_transport.c`,
   `drm/drm.c`). The unbind query answers `busy_3d` while a context of the
   service attached to the module's backend is live, a job is at work or
   queued, a wire job is on its way, an application's DRM client is open (the
   desktop's animation client yields to anything and is closed instead), a
   client transaction holds the lifetime exclusion, or a process still maps
   a linuxdrm buffer object. After the hand-back the class closes the
   service (`render3d_close`, which closes the client) and frees it; the
   pointer is unpublished under `irq_save` before the free so the scanner
   (`render3d_references`, interrupts off, never waits) never follows a
   freed pointer. A service that cannot close (still at work, or
   quarantined for the boot: "an unproven writer is never freed") fails the
   stop: the binding stays `QUARANTINED`, nothing is cleared.
4. **Probe workers.** The owner's settled stop (under the presenter: no
   wait) asks a worker still waiting for its first desktop frame to leave
   (`bg_exit_request`, Savage's and UniChrome's own variants); the display
   class's stop, outside the presenter, waits (bounded, 1000 ms) until no
   task's entry, argument or stack frame lies in the module's runs
   (`unbind_tasks_join`); the module's exit reaps the zombie
   (`<owner>_probe_join`). Because a mode change or a recovery also stops
   the owner, the owner's next desktop frame withdraws a request the worker
   has not taken yet, so those paths behave exactly as before (a frame
   reaches the owner only through its bound provider, which an unbind fences
   first). A worker already running is not interrupted (its run is bounded
   by the probe budget and the owner's stop refuses while it is active).
   Savage's deferred retry keeps its single 10 s sleep (no interruptible
   sleep exists); its exit request is a flag that skips the sleep when
   taken before it and the retry when taken during it.
5. **DRI1** `slots[].dev`: every DRI1 user already calls
   `dri1_kernel_bind(slot, NULL)` in its interrupt release
   (`mach64/mesa_platform.c`, `matrox/mesa_owner.c`, `rage128/mesa_platform.c`,
   `radeon2d/mesa_platform.c`, `linuxdrm/irq_kernel.c`); K1's `dri1_references`
   scans it. The marker (`RETAINS`) is listed for the build lane.
6. **The linuxdrm CiukiOS side is built in and exported once** (directive
   K2 replaces the 10.7.1 "Moves" row). Its owner record is a `RETAINS`
   slot (`linuxdrm_references`, cleared at the binding end by
   `linuxdrm_ciuki_unbind_clear`); the interrupt hooks copy the owner's name
   (rule 1); the route records have scanners of their own
   (`linuxdrm_kernel_references`, `linuxdrm_kernel_irq_references`) and an
   unattached route is forgotten at the binding end. adapter.c names none of
   the kernel platform's scanners (it links with the layer library alone).
7. **The shared X server** (`xddx/xserver.c`). Audit of every file-scope
   object of the server sources: after a successful `xddx_destroy` nothing
   of the run survives (run record, screens, `screenInfo.screens`,
   `ConfiguredMonitor`, I2C list, DIX privates registry, callbacks, atoms,
   properties, pixmaps, extensions are all released or reset), so
   `xddx_references` counts an open run whose pointers name the module plus
   any table entry left set (and `inputInfo.pointer`). Several ports keep
   their run open across stops (their stop is LeaveVT: `mach64/ddx.c`
   `m64ddx_stop`, `trident/ddx.c`, `s3virge/ddx.c`), and the module's exit runs only after
   the unload's dry-run scan, so the display class destroys, at the
   binding's end, a run whose port descriptor lies in the module
   (`xddx_unbind`), as an X server closes its screens before it unloads a
   driver module; a run that cannot be destroyed fails the stop (binding
   `QUARANTINED`). The port has left the VT, so its CloseScreen restores
   nothing (vtSema clear). One server-lifetime
   state outlived a port's load: the eight ScrnInfo private slots. A reloaded
   driver that allocates its own index would have exhausted them; each slot
   now records its allocator's return address, and `xddx_forget(lo, hi)`
   frees the module's slots at its release (only with no run open).
8. **Unlocked entries** (KM10.3): `hardware_check.c` runs the H display
   item inside one binding entry; a stopping binding skips it.
9. **Keyed attempt adoption** (`attempt.c`): the marker worker offers the
   key it began for the stub; the loaded driver's next BEGIN of exactly that
   key, while the marker is still the one this boot began, is its own fresh
   BEGIN (nothing written). One BEGIN only; adopt off, the worker's CLEAR and
   an earlier boot's marker leave the retained-attempt behaviour unchanged.
10. **No weak imports of optional parts** (KM2). radeon2d's `kms_host.c`
    reaches the staged KMS backend through `radeon_kms_backend_operations`
    (defined by `kms_owner.c`, always in `RADEON.CKM`); nv2d's `adapter.c`
    reaches the Linux 6.1.100 port through `nv2d_nv61_port`, defined by
    `nouveau61_platform.c` with `NOUVEAU61_LINK` and by `nv61_absent.c`
    (NULL) without it. Mutable data a module wrote (`render3d_refusal_line`)
    became a call (`render3d_note_refusal`).
11. **Scanner addresses are 32 bit** (as `sync.h` `ksync_addr_in`), so host
    tests with 64-bit pointers exercise the same comparison.

12. **Load-only attempts when only the class activation is off** (lane
    families' finding 1; KM8 "Otherwise the attempt is cleared after probe
    (a load-only attempt). The provider stays bound for modes and status";
    `display_driver.h`: modes are "independent of 2D policy/activation").
    With `accel=0`, Basic or None graphics, or the accelerator disabled in
    the hardware profile, `fbdev_accel_schedule` still queues the marker
    worker for a stub, flagged load-only: `accel_stub_load` loads, probes
    and commits, never asks `eligible()` or activates, clears the keyed
    attempt, keeps the binding when `mode_adapter(pci)` is true and releases
    the module otherwise (that stub is then not loaded again for the same
    refusal this boot). Safe Mode and a class skipped by step-by-step or
    selective startup (`CBI_F_SKIP_SHIFT`) load no module (KM11: "A class
    skipped through CBI_F_SKIP_SHIFT loads none of its modules"); a device
    the hardware profile disables or overrides is never nominated.
13. **Hardware-check boots load the stub** (lane families' finding 2; KM11
    "Hardware check and Self-test. These boots keep today's choices"). The
    H display item and `fbdev_accel_diagnostic` load a stub through the same
    keyed path (DM8 status, BEGIN, load, probe, commit, CLEAR after probe)
    before they read the provider's hooks, so the Savage sweep and the
    generic DM9 comparison run as they did with built-in drivers.

## Measurements

`NVIDIA.CKM` objects of the build lane's 09:08 kernel build (K2 tree): with
the port linked, 349 undefined symbols, every one a kernel export or a
linuxdrm library name, 9 weak imports all exported, `nv2d_nv61_port`
defined once; without it, 73 undefined, 7 weak imports, all exported
(`tests/host/test_kmod_unbind_links.py`).
