# Changes to the upstream files of linux-nouveau-6.1.100

**The vendored bytes are unchanged.** Every file of this directory is
byte-identical to the member of the same path in `linux-6.1.100.tar.xz`
(`SHA256SUMS`; `tests/host/test_nv30_port.py` checks the hashes, and on
2026-11-25 all 562 entries were compared with the release archive itself,
SHA-256 `b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9`
as listed in kernel.org's signed `sha256sums.asc`). The fx-nvops final
round (2026-12-19) adds `include/linux/hwmon.h` and
`include/linux/hwmon-sysfs.h`, compared with the v6.1.100 files of
git.kernel.org's stable tree and of the GitHub mirror's v6.1.100 tag (not
with the archive).

## Listed changes (applied at build time)

Round 4 (fx-nv30, lead decisions 2 and 7) needs three changes to upstream
units; round 5 adds change 4 (proposed), and fx-nvops adds changes 5 and 6. They
are kept as unified diffs in
`src/kernel/drivers/video/nv2d/nouveau61/patches/` and applied by
`nouveau61/build.py` (`PATCHES`, `apply_patch`) to a copy under
`build/nouveau61-patched/` that the kernel object and the host tests
compile instead of the vendored file. The applier is exact: every context
and removed line must match at its recorded line number (no fuzz, no
offset), so a patch that no longer fits stops the build.
`tests/host/test_nv30_port.py` (`check_listed_changes`) applies every patch
to the vendored unit and compares both hashes with this table.

| # | Unit | Patch | Upstream SHA-256 | Patched SHA-256 | Why |
| --- | --- | --- | --- | --- | --- |
| 1 | `drivers/gpu/drm/nouveau/nouveau_gem.c` | `0001-gem-pushbuf-verified-copies.patch` | `67b2b9c82d2564ecafe6dd065f6b50fbb80eb633cf670605536235f36050f693` | `79f90e529eedfc66ed8f42e1ba869e2695cdb3210ec329cba67cbb2d381873fc` | GEM_PUSHBUF copies every pushed range into kernel memory after validation and relocation, verifies the copies (`nouveau61/verify.c`, fx-gpuplat decision D5) and CALLs the copies instead of the client's buffer (`nouveau_gem.c:851-855` upstream); the copies are fenced with the submission's fence. Four insertions and one changed expression: the `#include` of `ciuki_nv61_vpush.h`, one local, the `ciuki_nv61_vpush_verify` call after the relocations, `ciuki_nv61_vpush_addr` in `PUSH_CALL`, `ciuki_nv61_vpush_end` at `out:`. |
| 2 | `drivers/gpu/drm/nouveau/nouveau_abi16.c` | `0002-abi16-channel-verifier-fini.patch` | `4c8136f1aa2d1f10256a9e6da06e54ec22e8476022a6a9c6816cc1ade4f8fdc9` | `c16c95d67ecf2350fa2f2591131965a5dcba228b4ffc15e75472aec2b3a06f37` | The per-channel verifier state of change 1 (shadow, spare copy object) is released in `nouveau_abi16_chan_fini` after `nouveau_channel_idle`, so a later channel never inherits it; `nouveau_abi16_ioctl_gpuobj_free` tells the verifier, after `nouveau_channel_idle` and before `nouveau_abi16_ntfy_fini`, that the object is gone (`ciuki_nv61_vpush_object_fini`): PFIFO resolved the handle to the instance address when the client named it, so the shadow registers naming it are poisoned until the client sends them again. Two insertions and the `#include`. |
| 3 | `drivers/gpu/drm/nouveau/nvif/driver.c` | `0003-nvif-driver-fini-optional.patch` | `50432c1aa0d867a62c0101be003b3ab11c9b860f498dc925034ca34d2092a52b` | `d501a91ccfce99be1e0e4dc6d7e4f5738f72dc7b2355b47a1468cd49c7328784` | Upstream defect: `nvif_driver_nvkm` (`nouveau_nvif.c`) has no `.fini`, but `nvif_driver_init` calls `client->driver->fini` when `.init` fails (`nvkm_client_new` out of memory): a NULL call on that error path. The call is made only when `.fini` exists. |
| 4 | `drivers/gpu/drm/nouveau/nouveau_usif.c` | `0004-usif-verifier-objects.patch` | `f928140ea33e39c61a065b6d1900f46da83800b9232bc2aefb559c19aeee1d61` | `9fc406287b7d82eec55dfe5a986c30547b86e3fb6b5d205f19dc6c7f7aea81fd` | Round 5 (proposed, needs the lead's acceptance): libdrm_nouveau 2.4.110 creates engine objects on an abi16 channel through the NVIF ioctl before it tries GROBJ_ALLOC (`nouveau/abi16.c` `abi16_object`: "try NVIF, if supported, before calling func"; `nouveau.c` `nouveau_object_init`), and `usif_object_new` keeps only a route/token record of them, so the verifier of change 1 refused every bind of Mesa's 3D object on the real module. `usif_object_new` reports an object created on an abi16 channel (`parent_abi16`) to the verifier after nvkm created it (`ciuki_nv61_vpush_usif_new`: the channel nouveau_abi16_usif resolved, the handle, the class); `usif_ioctl` reports a successful NVIF DEL (`ciuki_nv61_vpush_usif_del`: the shadow registers naming the handle are poisoned, as for GPUOBJ_FREE); nvkm answers 1 for a deleted object (`nvkm/core/ioctl.c:162` `return ret ? ret : 1`), so the hook tests `ret == 1` beside upstream's `ret == 0` branch, which therefore never frees the usif record of a deleted object (an upstream leak until the client closes, recorded in design 17.2, unchanged). Two insertions and the `#include`. |
| 5 | `drivers/gpu/drm/nouveau/nouveau_connector.c` | `0005-connector-owner-acpi.patch` | `e2364929f92a18661d236c566cbd2812892ba0d85b609a9abc5cf212f8895e13` | `80aa5efa169052d94da51423d3694f2ca8f0840e1794f1263f0986e455d0bdb2` | Only its ACPI include changes to the private typed owner declaration. The original LVDS detection order is unchanged, and CONFIG_ACPI stays disabled uniformly so every unit sees the same nouveau_drm layout. Only CONFIG_ACPI_BUTTON enables the original lid test. |
| 6 | `drivers/gpu/drm/i2c/ch7006_drv.c` | `0006-ch7006-allocation-failure.patch` | `5246f53c0239fe82f2c5c3624a5831248ab3b508e5edd34db28d728a2efdf73e` | `fdbe818e8bb4275c12544f6563f917730b90bb64cf268e0531938886fe796534` | Check TV-property and mode-copy allocation results; destroy an optional scale property only when present. Successful encoder programming remains original. |

## Build-time adaptations outside these files

- Every unit is compiled with `include/ciuki_nv61_linux.h` forced first
  (`-include`), which includes the shared layer's `ciuki_linuxdrm.h`
  (`src/kernel/drivers/video/linuxdrm`) and adds the nouveau-specific
  services: MMIO through the display owner, the PCI device model, I2C, DMI,
  VGA ports, the recorded runtime-PM no-ops, and
  `module_param_named` accessors for `nouveau.config`/`nouveau.debug`.
  fx-nvops final round: vga_switcheroo comes from the shared tree's
  v6.1.100 `include/linux/vga_switcheroo.h` (its `!CONFIG_VGA_SWITCHEROO`
  inline stubs), the VGA arbiter from the module's `include/linux/vgaarb.h`
  (the v6.1.100 header's `!CONFIG_VGA_ARB` branch, without `video/vga.h`),
  and `CONFIG_HWMON` is set.
- `-DCIUKI_LDRM_UNIT=<unit>` names each unit's `module_init` entry.
- The module is linked against the layer's combined object
  (`scripts/linuxdrm_combine.py` `combine_module`): references to the
  layer's Linux names take its `linuxdrm__` namespace; only `nv61_*` stays
  global.
- Units the module does not compile (fbcon with nv04_fbcon, backlight,
  ACPI: `nouveau61/build.py` `DISPLAY_OWNER`, services the nv2d owner
  keeps; the final round links `nouveau_hwmon.c` and `nouveau_vga.c`) and the NV50+ copy/fence classes are stubbed in
  `nouveau61/excluded.c` and `excluded_drm.c` as recorded refusals or
  upstream's own no-op answers.
- Round 9 (fx-nv30, design f7-family-nvidia-nv30.md 21.10): the display
  units (`build.py` `DISPLAY`: nvkm `engine/disp`, `nouveau_display.c`,
  `nouveau_connector.c`, `nouveau_bios.c`, `dispnv04/`, nvif conn/disp/outp)
  are compiled unchanged. Their NV50+, DisplayPort and fbcon references are
  recorded refusals and no-ops in `excluded.c`/`excluded_drm.c`
  (`tests/host/test_nv30_port.py` `DISPLAY_SEAMS`, each with the upstream
  line that keeps it unreachable on NV30-NV4x).
- Round 9: `nouveau_bios.c` alone is compiled with
  `-Dnouveau_bios_init=ciuki_nv61_bios_init_upstream` and
  `-Dnouveau_bios_takedown=ciuki_nv61_bios_takedown_upstream` (`build.py`
  `BIOS_RENAMES`; no byte of the file changes). `excluded_drm.c` defines
  `nouveau_bios_init`/`_takedown`, which reserve the owner's VRAM outside
  the 3D heap in their slot of `nouveau_drm_device_init` (right after
  `nouveau_ttm_init`, `nouveau_drm.c:596-602`) and then call the renamed
  upstream pair; the reservation is released after upstream's takedown.
- The I2C encoder drivers `drivers/gpu/drm/i2c/ch7006_drv.c`,
  `ch7006_mode.c` and `sil164_drv.c` are compiled with
  `-DCIUKI_NV61_OTHER_MODULE` (their module parameters belong to another
  Linux module). They now link whole: the shared layer creates and binds
  explicit I2C clients, and `device.c` registers their original module
  drivers before original PCI probe and removes them after display/device
  teardown. Change 6 supplies only the listed CH7006 allocation guards;
  successful encoder programming remains original. An independent pristine
  compile audit also verifies every definition is in the actual module.

Platform glue lives in `src/kernel/drivers/video/nv2d/nouveau61` (port.c,
excluded.c, excluded_drm.c, device.c, verify.c, vpush.c, include/); it is
not a change to these files.

## fx-nvops platform ownership reconciliation

No additional upstream source patch or compile unit is introduced.
`nv2d/nouveau61_platform.c` verifies PCI Command word writes by readback,
keeps possible DMA ownership after a failed enable/disable, and retains
claims and the heap if teardown cannot verify bus-master disable. Status
W1C bits are never written. This is native resource-ownership glue around
the original module, not a replacement for its PCI/engine lifecycle.
Its capability walk also normalizes the first pointer's reserved bits and
stops on an inaccessible `0xff` header, matching the pinned Linux v3.3
`drivers/pci/pci.c:161-180` helper already used as a PCI service reference
by the other personality. The 48-step bound and actual bus classification
remain; the bridge ID never supplies an invented PCIe capability.

The platform's extra RAMIN BAR follows the resolved GPU architecture,
matching v6.1.100 `nvkm/engine/device/base.c:427-470` (NV35/NV36 use
`nv04_instmem_new`) and `nvkm/subdev/instmem/nv40.c:240-257` (BAR2 or BAR3).
The redundant 00f-series PCI-alias override is removed. Original chipset
selection still runs whole; real PCI identity and AGP/PCIe capabilities
are preserved. Host fixtures cover PCX NV34/NV35/NV36 through the complete
DDX and original module, plus the platform's separate claim transaction.
See `docs/validation/fx-nvops.md` for the evidence and remaining obligations.

## fx-nvops continuation: owner-backed LVDS ACPI calls

No additional original source is imported. Listed change 5 replaces only
the complete pinned `nouveau_connector.c` ACPI include with the private
typed owner service declaration. CONFIG_ACPI stays uniformly disabled to
preserve every unit's nouveau_drm layout; only CONFIG_ACPI_BUTTON enables
the original lid condition. Its original LVDS detector and fallback order
remain unchanged.
The private `nouveau61/acpi.c` supplies the two typed OS adapters with the
semantics of original `nouveau_acpi.c:367-392` and ACPI button lid queries.
Its independent EDID copy comes from the current display owner's existing
kernel LCD cache. Absent/short/error/OOM returns no copy; unknown lid keeps
the negative result. No second AML evaluator or hybrid-graphics owner is
introduced. The port source recipe adds this private adapter to GLUE;
the other DISPLAY_OWNER omissions remain separately recorded obligations.
Kernel-object nm gates require the original connector to import these
services and the adapter to define them, with no cross-library duplicates.

Owner power-query continuation: `ciuki_nv61_linux.h` binds the original
`nvkm/subdev/clk/base.c:308` power-supply query to the private typed adapter
in `nouveau61/acpi.c`. `nouveau61_platform.c` reads the existing kernel
power-source cache under bound-owner authority. It preserves battery,
external/backup, missing-provider and unknown/error states instead of a
constant true. Linux v6.1 `power_supply_core.c:322-352` supplies the no-class
mains default. Original clock policy is unchanged. No new donor byte,
compile unit or upstream source patch. ACPI notifications/full NV61 retained
PM remain incomplete. The Rankine method inventory also includes the
original DDX's 8x16 texture-matrix stripe; launch ownership checks remain.

## fx-nvops final round: hwmon and VGA switching linked

- `drivers/gpu/drm/nouveau/nouveau_hwmon.c` and `nouveau_vga.c` are
  compiled unchanged (Kbuild `nouveau-y`). Their former no-ops in
  `excluded_drm.c` are gone; `test_nv30_port.py` `DISPLAY_REPLACES`
  keeps them from coming back.
- `nouveau61/hwmon.c` (GPL-2.0-or-later glue) reproduces the registration
  of `drivers/hwmon/hwmon.c` v6.1.100 (SHA-256
  `ba7b6501ebf82011adf645c731b72a7e69607e15e575c3e81a28e17d3b4ff36c`):
  the attribute templates, `hwmon_genattrs`, `__hwmon_create_attrs`, the
  show/store dispatch, the `name` class attribute, the hwmonN id and the
  checks of `hwmon_device_register_with_info`/`_unregister`. sysfs is
  replaced by the module's attribute registry, read by the owner with
  `nv61_attribute_next`/`nv61_attribute_read`. Thermal-zone registration
  (CONFIG_THERMAL_OF, an OF node) and trace events are not built, as on an
  x86 PCI GPU.
- `excluded.c` adds the recorded refusal `nvkm_iccsense_read_all`: the
  power input of `nouveau_hwmon.c` needs the GF100+ current sensors
  (`device/base.c:1349`); without iccsense no power attribute is visible
  (`nouveau_hwmon.c:246-252`) and the read returns -EOPNOTSUPP first
  (`:501-502`).
- `nouveau_fbcon.c`/`nv04_fbcon.c` stay with the owner: with
  CONFIG_DRM_FBDEV_EMULATION off, `nouveau_fbcon_init` still calls
  `drm_helper_disable_unused_functions` (`nouveau_fbcon.c:583`), which
  switches off every CRTC without a bound connector, the CRTC the owner
  scans out from at the bind.
