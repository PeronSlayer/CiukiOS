# libdrm 2.4.110 in CiukiOS: changes to upstream

**No upstream file is modified.** One tree since fx-nv30 round 8 (directive "Round 8"): the radeon subset of fx-r300 and the nouveau subset of fx-nv30, formerly `third_party/libdrm-2.4.110-radeon` and `third_party/libdrm-2.4.110-nouveau`; `libdrm_macros.h` (in both, byte-identical) is kept once. `tests/host/test_nv30_port.py` and `tests/host/test_gallium_r300.py` verify `SHA256SUMS`.

## radeon subset (fx-r300)

**No upstream file is modified** (fx-r300 round 1, 2026-11-25). The files are
byte-exact members of `libdrm-2.4.110.tar.xz` (SHA-256
`eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737`,
<https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz>), listed in
`SHA256SUMS`. `radeon/radeon_surface.c` is the only libdrm_radeon code the
Mesa 21.3.9 radeon winsys calls (`radeon_surface_manager_new`,
`radeon_surface_init`, `radeon_surface_best`,
`radeon_surface_manager_free`); the libdrm core (`xf86drm`) personality is
fx-gpuplat's. Compiled from round 3.

## fx-r300 round 2 (2026-11-25)

Still **no upstream byte changed**. Added from the same archive:
`include/drm/drm.h`, `include/drm/drm_mode.h`, `xf86drm.h` and
`radeon/r600_pci_ids.h`, the headers `radeon_surface.c` and the Mesa radeon
winsys include. `radeon_surface.c` is now compiled into the Gallium module
(`sdk/gallium/build.py`, `LIBDRM_RADEON`) with libdrm's own meson flags and
`config.h` (taken from a meson 1.3.2 build of this archive with
`-Dradeon=true`); the Mesa r300/radeon-winsys units find these headers where
the oracle host used `/usr/include/libdrm`. The r300 path never calls the
surface allocator at run time (`radeon_drm_winsys.c` creates the surface
manager only for `gen >= DRV_R600`), but the winsys references it, so it is
linked unchanged rather than stubbed. The xf86drm *functions* are not taken
from libdrm: the module's personality (`sdk/gallium/drm_thin.c`) implements
the subset the winsys calls on CiukiOS DRM devices.

## nouveau subset (fx-nv30)

None. Every file is byte-identical to the upstream archive; `SHA256SUMS` records the upstream bytes and `tests/host/test_nv30_port.py` verifies them.

The CiukiOS libdrm personality these units call (`drmIoctl`, `drmCommand*`, `drmGetVersion`, `drmCloseBufferHandle`, `drmPrime*`, `drmOpen`/`drmClose`) is the shared personality `sdk/gallium/libdrm.c` (fx-gpuplat; fx-nv30 round 2 had its own `sdk/gallium/nouveau/drm.c`, deleted in round 4 decision 7); `sdk/gallium/drm_platform.h`, forced into these four units only, binds `drm_mmap`/`drm_munmap` (`libdrm_macros.h:57-60`) to it. libdrm's generated `config.h` is spelled out as defines in `sdk/gallium/build.py` (`LIBDRM_NOUVEAU`). None of this changes these files.
