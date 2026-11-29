# NVIDIA NV04–NV2x: plan for the complete nouveau module

Date: 2026-11-20. Status: **plan**, to execute when real NVIDIA hardware is
available. Owner decision of 2026-11-20 01:32 (recorded in
[fx-mesanv](../validation/fx-mesanv.md)): the Linux v3.3 nouveau units of
the 3D path are ported unchanged with TTM on the existing nv2d owner;
modesetting, VBIOS execution and power management are left out as an
owner-approved exception to driver rule 3, and this document plans the
complete module (KMS/VBIOS/PM, the xf86-video-nouveau 2D driver, the DOS
VGA hand-off).

## What exists (stage 2)

- `third_party/linux-nouveau-3.3/`: 26 nouveau units, 7 TTM units,
  `drm_gem.c`, `drm_mm.c`, `drm_hashtab.c`, `drm_global.c`, `lib/rbtree.c`
  and the headers they include, byte-identical to `linux-3.3.tar.xz`.
- `src/kernel/drivers/video/nv2d/mesa/`: the Linux service headers, the
  services and DRM-core entry points (`port.c`), the stubs of the excluded
  units (`excluded.c`), the seam (`device.c`, `nv_mesa.h`).
- `nv2d/mesa_owner.c` (DRM driver 10), `nv2d/mesa_platform.c` (services,
  hand-off, DRM-only backend, hardware probe).

## Excluded units and what porting each needs

| Unit group (Linux v3.3) | Lines (wc -l) | What it does | Needed to port it unchanged | Hardware evidence |
| --- | --- | --- | --- | --- |
| `nouveau_bios.c`, `nouveau_hw.c`, `nouveau_calc.c` | 8,068 | VBIOS table parser, init-script interpreter (`nouveau_run_vbios_init`), PLL limits and clock calculation, VGA register helpers | `pci_map_rom`/shadow ROM access (`nouveau_bios.c` reads PROM 0x300000 or PRAMIN copies), I/O port accessors for VGA CRTC/sequencer, `msleep` in scripts; the port's `nouveau_hw_get_clock` stub then goes away and `nv04_timer_init` programs PTIMER from the real core clock | POST of an un-POSTed secondary card; the script log of a POSTed primary card must be a no-op |
| `nouveau_display.c`, `nv04_display.c`, `nv04_crtc.c`, `nv04_dac.c`, `nv04_dfp.c`, `nv04_tv.c`, `nv17_tv*.c`, `nv04_cursor.c`, `nouveau_connector.c`, `nouveau_i2c.c`, `nouveau_dp.c`, `nouveau_hdmi.c`, `nouveau_encoder` headers | 7,559 (plus the v3.3 DRM KMS core) | KMS: CRTC, encoders, connectors, EDID over I2C, TV-out, hardware cursor, page flip | the DRM KMS core of v3.3 (`drm_crtc.c`, `drm_crtc_helper.c`, `drm_edid.c`, `drm_modes.c`, `drm_fb_helper.c`, `i2c-algo-bit`), which the port already compiles headers for; a CiukiOS display-owner switch from VBE/nv2d to KMS (the display contract, `docs/design/` display owner) | mode set on each output type (VGA, DVI, TV), EDID, cursor, return to the VBE text mode |
| `nouveau_fbcon.c`, `nv04_fbcon.c` | 840 | fbcon acceleration (2D on the kernel channel) | `struct fb_info` and the fbcon core; superseded by the xf86-video-nouveau 2D port below | none beyond KMS |
| `nouveau_gpio.c`, `nv10_gpio.c` | 523 | GPIO from the VBIOS table (TV detect, panel power, fan) | VBIOS tables (above) | panel power on a laptop |
| `nouveau_pm.c`, `nouveau_volt.c`, `nouveau_perf.c`, `nouveau_temp.c`, `nv04_pm.c`, `nouveau_mem.c` timing part | 1,926 (plus the timing part of nouveau_mem.c) | performance levels, clock/voltage change, thermal | VBIOS perf/voltage tables; sysfs/hwmon replaced by a CiukiOS power interface | clock change under load, temperatures |
| `nouveau_acpi.c`, `nouveau_backlight.c` | 687 | Optimus/_DSM, backlight | ACPICA (present), a backlight interface | laptop with an NV1x/NV17 Go (GeForce4 420 Go) |
| AGP (`nouveau_mem.c` AGP paths, `ttm_agp_backend.c`) | the AGP paths of nouveau_mem.c and ttm_agp_backend.c | AGP GART instead of the PCI GART | the existing `third_party/linux-agpgart` port (Linux v6.1.100 agpgart) exposed as `drm_agp_*`; `__OS_HAS_AGP` then 1 | AGP 2x/4x boards |
| `nouveau_vm.c`, NV30/NV40/NV50+ engines | large | later generations | the same port, more engines; NV30/NV40 use `nv40_graph.c` grctx programs | GeForce FX/6 |

## xf86-video-nouveau 2D

The desktop's 2D stays with the X.Org `nv` port (nv2d) while no 3D client is
open. With KMS, the 2D path becomes xf86-video-nouveau's EXA acceleration
(`nv04_exa.c`, `nv10_exa.c`, `nv_accel_common.c` of 1.0.1, already in the
download cache, SHA-256 `0b27a3bb…`) on a channel of its own, which removes
the stop/restart hand-off: the desktop and GL clients then share PGRAPH
through nouveau's channel switching as on Linux. Requirements: libdrm 2.4.33
(already vendored) for the DDX side, the DDX's EXA entry points mapped onto
the CiukiOS accel_ops (fill, copy, pattern, write, cursor), and the DM9
comparison rerun on the new engine. Version note: 1.0.1 needs the
libdrm_nouveau 2.x API; the DDX to port is the last release built on the
libdrm_nouveau 0.6 API that the vendored libdrm 2.4.33 provides (to be
pinned when the work starts).

## DOS VGA hand-off

DOS sessions use VGA/VBE through the V86 monitor. While nouveau owns PFIFO,
PGRAPH and instance memory, a DOS full-screen switch must first take the
engines back exactly as CLOSE does (`nv_mesa_destroy`, nv2d restart) or,
with KMS, restore the VGA state Linux saves (`nouveau_hw.c` `nouveau_hw_save_state`/
`load_state`, the `vga_ram` reservation of `nouveau_mem.c`). Plan: the
display owner refuses a DOS full-screen switch while a nouveau client is
open (current behaviour: the lease holder owns the display), and with KMS
adopts Linux's `nv04_display` save/restore around the switch. Evidence: DOS
mode 13h and VBE 101h after a GL program, on hardware.

## Order of work when hardware exists

1. Stage-2 probe on a real board (`3d=probe` self-test boot): the
   `[3d] nouveau-mesa probe` record with result 0 on one NV04/NV05, one
   NV1x and one NV2x board, then GL programs (H2 path) and the
   `[3d] nouveau-mesa begin/end` records.
2. AGP through the existing agpgart port.
3. VBIOS + hardware clock (removes the PTIMER fallback and enables
   secondary cards).
4. KMS display units with the display-owner switch; then xf86-video-nouveau
   2D replaces nv2d on NV04-NV2x; DOS hand-off on KMS.
5. Power management last (laptops).

## fx-gpuhist round 26: conversion inside the family's copy (nv2d classic)

The classic owner's 2D owner runs X1R5G5B5 desktops but the client's 16-bit DRI2 buffers are R5G6B5 and `NV01_IMAGE_BLIT`
copies pixels as stored. On such a desktop PRESENT, PRESENT_PLANE and PRESENT_WINDOW no longer blit: `nv_mesa_present_cpu`
(`nv2d/mesa/device.c`) waits for the buffer with the original `GEM_CPU_PREP` (`nouveau_gem_ioctl_cpu_prep`, as
xf86-video-nouveau 1.0.1 `nouveau_exa_prepare_access` -> `nouveau_bo_map` and the X server's `exaWaitSync` do), maps it
whole (`nouveau_bo_map`, `ttm_bo_kmap`) and runs `drm_convert_copy` with the engine copy's rectangles; no push buffer
reaches the server's channel. The window present's `-EACCES` for such a desktop is gone; a layout that is neither 5:6:5
nor 5:5:5 is still refused. Record: `docs/validation/fx-gpuhist-r26-A2-convert.md`.
