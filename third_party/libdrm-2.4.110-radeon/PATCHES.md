# libdrm 2.4.110 radeon_surface in CiukiOS: changes to upstream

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
