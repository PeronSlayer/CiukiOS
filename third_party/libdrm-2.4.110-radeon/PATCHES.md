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
