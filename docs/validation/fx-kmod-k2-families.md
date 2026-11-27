# fx-kmod K2, lane families: every graphics family as a module

Directive `docs/directives/fx-kmod.md` "Implementation K2"; contract
`docs/design/kernel-modules.md` KM1, KM3, KM8, KM10.4-10.6, section 5 K2 and
section 11 ("Unload returns the MMIO windows"). Host evidence only: no QEMU,
no hardware. The lane report with the commands and exit codes is
`build/codex/kmod-k2-lane-families.md`.

## Sources

- Contract KM3: `exit` frees what the load kept and cannot refuse; tables of
  code pointers live in the read-only run; KM9 step 11 compares each
  provider's `meta` with its position (`core/kmod_elf.c:652-655`).
- Contract KM10.5 and section 11: a reload gets a fresh `.data`/`.bss`, so
  what a family reserves once per load (kernel MMIO windows, page runs,
  registrations with built-in services) must be given back by `exit`.
- Windows 95 DDK (dynamic VxDs): "No cleanup is performed by the services
  that unload the device" (S3505, S3507, cited in contract 10.1).
- Linux v6.12: `delete_module` refuses a module with `init` and no `exit`
  (`kernel/module/main.c`, contract 2.2); each family's `module.c` names its
  `pci_device_id` / `MODULE_DEVICE_TABLE` counterpart.
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  `savage_dri.c` 1305-1319 (`SAVAGEDRICloseScreen`: `drmAgpUnbind`,
  `drmAgpFree`, `drmAgpRelease`, then `ShadowPhysical = 0`);
  `savage_driver.c` 2239-2264 (`SavageLeaveVT`: mode restore, streams off,
  MMIO off, no write of MM48C0C); `savage_accel.c` 140-208 (MM48C0C is
  programmed only by `SavageInitialize2DEngine`).

## Decisions

1. **One module per family, providers equal to the drivers.** Each
   `module.c` declares the family's `struct display_driver`s in the table
   order of the lane brief, with `CKM_PROVIDER` fields equal to the driver's
   and `CKM_PCI_IDS` equal to its `matches[]` in order (Savage's Savage3D/MX
   records name BAR 0 with `CKM_PCI_ID_BAR`, as `savage2d_framebuffer_bar`
   answers; TDFX carries the 20 companion records of `companion()`: masters
   121a:0007/0009 at function 0, subordinates 121a:0006-000f at functions
   1-3). Every provider's `.meta` equals its index: INTEL.CKM, S3.CKM and
   SIS.CKM had `.meta = 0` for every provider, which the loader refuses for
   providers 1-3.
2. **Declared attempt files keep their on-disk names.** The leaves
   `accel-3d-savagefam-5333-%04x.cfg`, `accel-3d-unichrome-1106-%04x.cfg` and
   `accel-3d-vmwaresvga-15ad-%04x.cfg` are the files the 3D owners write
   (`display_attempt_session` key `3d-savagefam`, `display_attempt_marker`
   keys `3d-unichrome`, `3d-vmwaresvga`). Shortening the declaration (an
   earlier draft did, to fit 31 characters) would have separated it from the
   marker: no DM8 status, no user retry clear, no boot-input seal. The build
   lane widened `CKM_ATTEMPT_FILE_BYTES` to 36 instead.
3. **What `exit` gives back.** Every family reserves kernel MMIO windows once
   per load and reuses them across starts; `exit` releases them with
   `vmm_release_mmio` when no alias or claim is live (a stop that did not
   settle keeps the binding QUARANTINED and never reaches `exit`). Page runs
   kept for the load are freed too: the mach64, UniChrome and VMware 3D
   device records, the Savage resident record (device and probe costs), the
   i740 and i810 engine records and the i810 3D state. Savage's agpgart
   acquisition is released as upstream releases it at DRI screen close.
   NVIDIA's 2D owner keeps its register and VRAM-tail claims pinned across
   stops (`map_claim`), so its `exit` quiesces and releases them. INTEL.CKM
   gains `intel_module_exit`; `native.c video_release` returns a lease's
   window with the lease. Every `exit` first joins its 3D owner's
   qualification worker, unconditionally (`<owner>_probe_join`, lane unbind:
   the display class waits until no task references the module; the join
   reaps the zombie, so an unload leaks no task), then runs its guarded
   releases.
4. **Kept on purpose: the Savage shadow status page.** Once programmed,
   MM48C0C keeps the page's address after the stop (upstream LeaveVT does
   not reset it), so the page is never freed while the chip may still write
   it. The cost is one 4 KiB page per reload of a Savage whose 3D clients ran
   with the shadow on. Freeing it needs the stop to program the shadow off
   first (`shadow_off`, `owner.c`), which changes the Savage stop sequence
   and needs hardware evidence.
5. **Host tests.** `tests/host/kmod_family_fixture.h` turns a family's
   `module.c` records into the manifest the kernel would build, checks the
   descriptor rules of KM9 step 11, commits a nominated stub to the real
   provider as fbdev's marker worker does after `kmod_bind`, and compares the
   records with the driver (`kfam_declarations`). Each family test adds a
   lifecycle case: nomination from the manifest alone, the fake load, start
   on the family's fake hardware, the unload query, stop, `exit` (counted
   back to zero, idempotent), reload. Savage's case runs the production fbdev
   marker worker and the production `display_ops_query` (busy_3d,
   busy_change).

## Per family

| Module | Providers (IDs) | `exit` gives back |
| --- | --- | --- |
| TRIDENT.CKM | trident (12) | register, cursor and VGA windows, DOS window (`trident/driver.c:623`) |
| CHIPSHQV.CKM | chipshiqv (3) | register and scratch windows (`chipshiqv/chipshiqv.c:336`) |
| NEOMAGIC.CKM | neomagic (9) | register and cursor windows (`neomagic/driver.c:317`) |
| RIVA128.CKM | riva128 (1) | nine register windows, DOS window (`riva128/driver.c:573`) |
| S3.CKM | s3trio64 (3), s3virge (8) | Trio64 register and cursor windows (`s3legacy/platform.c:127`), ViRGE windows and DOS window (`s3virge/driver.c:633`), via `s3trio64/engine.c:106` |
| SAVAGE.CKM | s3savage (23, 6 with BAR 0) | 2D windows (`s3savage/owner.c:3804`), 3D windows, resident record, AGP acquisition (`savage3d_owner.c:3509`), DOS window and storage run (`platform.c:726`), engine DDX VGA snapshot run (`engine_ddx.c:149`); shadow page kept (decision 4) |
| MATROX.CKM | matrox (4) | register and cursor windows (`matrox/driver.c:378`), DDX VGA, mode and DOS windows (`ddx.c:424`), 3D heap window (`matrox3d_owner.c:410`) |
| MACH64.CKM | mach64 (34) | register, VGA, cursor and DOS windows (`mach64/driver.c:898`), 3D heap window and device record (`mach64_3d_owner.c:457`), Mesa aperture window (`mesa_platform.c:529`) |
| RAGE128.CKM | rage128 (47) | register, cursor-tail, VGA and DOS windows (`rage128/driver.c:558`), Mesa aperture window (`mesa_platform.c:627`) |
| RADEON.CKM | radeon2d (84) | register and cursor windows (`radeon2d/driver.c:510`), 3D heap window (`radeon3d_owner.c:415`) |
| NVIDIA.CKM | nv2d (232) | pinned register and tail claims and mappings, their windows and the heap window (`nv2d/adapter.c:603`), Mesa cookie range (`mesa_platform.c:493`), nouveau61 windows when linked (`nouveau61_platform.c:1224`) |
| SIS.CKM | sis300 (3), sis315 (7) | register, frame and VGA windows (`sis/register.c:652`), 3D heap window (`sis3d_owner.c:420`) |
| UNICHROM.CKM | unichrome (4) | register and scratch windows (`unichrome/driver.c:458`), UMA heap window and device record (`unichrome3d_owner.c:819`) |
| TDFX.CKM | tdfx (5, 20 companions) | register, FIFO-top, VGA and DOS windows (`tdfx/driver.c:1025`), 3D heap windows (`tdfx3d_owner.c:478`) |
| INTEL.CKM | i740 (2), i810 (4), intel2d gen2 (4), intel2d gen3 (6) | i740 engine record (`i740/driver.c:72`), i810 engine record and 3D state (`i810/driver.c:94`, `i8103d_owner.c:323`); gen2/gen3 keep nothing across stop (`intel2d/driver.c` `release_all`); i740/i810 windows go with their leases (`native.c:183`) |
| VMSVGA.CKM | vmwaresvga (1) | FIFO and VRAM alias windows (`vmwaresvga/driver.c:716`), 3D heap window and device record (`vmwaresvga3d_owner.c:494`) |

Integration fix (2026-11-26 16:23): the MATROX.CKM DDX glue's release
(`matrox/ddx.c` `matrox_ddx_module_release`) refused whenever
`frame_claim>=0`. That field is the display class's firmware framebuffer
claim, which `mode_prepare` borrows (`f->handle`, `ddx.c:298`) and keeps
after the mode ends. After the first DOS full-screen mode the guard always
refused, and every unload left the VGA, register, cursor and DOS windows
reserved. The integration's real-code exit check in
`tests/host/mga_ddx_platform_test.c` found it (the family test fakes this
release). The guard now blocks only while the borrow is in progress
(`frame_borrowed()`: the claim QUIESCING for this mode). Same-class audit
of every family release guard: the others test their own claims, reset to
-1 on release (`sis3d_owner.c:105`, `radeon3d_owner.c:87`,
`tdfx3d_owner.c:164`, `mach64/mesa_platform.c:436-450`, `ddx.c:180,307`),
or state that a settled stop clears (`native.c:69` `touched`,
`i810/driver.c:125` `dma_phys`, `i8103d_owner.c:180` `borrowed`).

Integration, second part (2026-11-26 20:08). The audit above covered the
guards; this one covered how each family reserves its windows (every
`vmm_reserve_mmio` call under `drivers/video/`). Four sites reserved a
larger window when a mode or heap grew and kept the smaller one:
`s3savage/platform.c` `platform_alias` (the DDX lease's linear window),
`s3savage/savage3d_owner.c` `heap_wc_map` (the 3D heap's write-combined
window), `s3savage/owner.c` `offscreen_map` (the 2D off-screen
write-combined window) and `vmwaresvga/driver.c` `gallium_begin` (the
VRAM window). `vmm_release_mmio` gives the address range back
(`core/vmm.c`: the bump pointer rewinds, or the range joins the reuse
list), so every growth inside a load kept a range that the exit could not
return, and each reload repeated it. Each site now releases the smaller
window before it reserves the larger one; at those points the alias is
already revoked (`linear_mapping` just above, `heap_wc_unmap`,
`offscreen_unmap`, `vram_release`). The one fixture that links
`savage3d_owner.c` without a `vmm_release_mmio` gained a fake
(`savage3d_owner_test.c`); a weak reference was tried first and dropped,
because the fixtures that define the function before including `owner.c`
(`savage2d_test.c`) then fail with `-Wignored-attributes`. Every other
site reserves once per load (`if (!window)`) or a fixed capacity.

Releases that no host test executed before this session now run with the
real code: `sis3d_module_release` (`sis3d_owner_test.c`),
`tdfx3d_module_release` (`tdfx3d_owner_fixture.inc`),
`radeon3d_module_release` (`radeon3d_owner_test.c`),
`mach64_mesa_module_release` (`mach64_mesa_lock_test.c`),
`nv2d_mesa_module_release` (`nv2d_mesa_lock_test.c`),
`i8103d_module_release` (`i8103d_owner_test.c`) and
`savage_platform_module_release` with a growing lease
(`savage_platform_test.c`). Each check calls the release while the owner
holds its claim or alias (nothing goes back), after the settled stop (each
window once) and again (nothing). `i740_module_release` and
`i810_module_release` already ran through `INTEL.CKM`'s exit in
`intel_legacy_video_test.c`. Still audited by reading only:
`s3virge_module_release` (no host fixture links `s3virge/driver.c`) and
`savage3d_module_release` (its guard is the claim/alias pattern above:
`savage3d_owner.c` `release_claims` sets `claims[i]=-1`, the revokes set
`linear` and `aperture` to 0).

## Not covered by host evidence

- The real loader over each built module (the build lane's
  `test_kmod_built_modules.py`), and the module's relocation of these
  records, are the build lane's.
- The unload on real hardware and under QEMU: the lead's checks.
