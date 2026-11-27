# libdrm 2.4.110 in CiukiOS: changes to upstream

**No upstream file is modified.** One tree since fx-nv30 round 8 (directive "Round 8"): the radeon subset of fx-r300 and the nouveau subset of fx-nv30, formerly `third_party/libdrm-2.4.110-radeon` and `third_party/libdrm-2.4.110-nouveau`; `libdrm_macros.h` (in both, byte-identical) is kept once. fx-i915 round 9 added the intel subset of the former `third_party/libdrm-2.4.110-intel`; its six files in common with this tree were byte-identical and are kept once. `tests/host/test_nv30_port.py` and `tests/host/test_gallium_r300.py` verify `SHA256SUMS`.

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

## intel subset (fx-i915)

**No upstream file is modified** (fx-i915 round 4, 2026-11-25; one tree since round 9). The files are
byte-exact members of `libdrm-2.4.110.tar.xz` (SHA-256
`eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737`,
<https://dri.freedesktop.org/libdrm/libdrm-2.4.110.tar.xz>), listed with their
hashes in `SHA256SUMS` and `UPSTREAM.json`.

The six units of libdrm's own `intel/meson.build` (`intel_bufmgr.c`,
`intel_bufmgr_fake.c`, `intel_bufmgr_gem.c`, `intel_decode.c`, `mm.c`,
`intel_chipset.c`) are compiled into the CiukiOS Gallium module
(`sdk/gallium/build.py`, `LIBDRM_INTEL`) with the compiler arguments and the
`config.h` of a meson 1.3.2 build of this archive with `-Dintel=true` (every
other driver off). They are the buffer manager the Mesa 21.3.9 Gallium i915
DRM winsys calls (gen3: 915G/915GM/945G/945GM).

What CiukiOS supplies around the unchanged files (build-level only, no byte
of a vendored file changes):

- **Forced includes** (`-include`, `sdk/gallium/build.py`
  `LIBRARY_FORCED_INCLUDES['libdrm_intel']`):
  - `sdk/gallium/drm_platform.h`: `drm_mmap`/`drm_munmap` of a DRM descriptor
    (`intel_bufmgr_gem.c` GTT/CPU maps, 1160-1169, 1258-1268, 1515, 3423)
    become requests on the module's DRM personality (`cg_drm_mmap`,
    `cg_drm_munmap`), any other descriptor is the C library's;
  - `sdk/gallium/drm_platform_ioctl.h`: the direct `ioctl(2)` of
    `intel_bufmgr_gem.c:2509` (`DRM_IOCTL_I915_GEM_SET_TILING`, open-coded
    instead of `drmIoctl`) is bound to `cg_drm_ioctl`.
- **xf86drm functions** (`drmIoctl`, `drmCommand*`, `drmGetVersion`, ...) are
  not libdrm's `xf86drm.c`: they are the module's one libdrm personality
  (`sdk/gallium/libdrm.c`).
- **libpciaccess** is not vendored: `intel_bufmgr.c` includes
  `<pciaccess.h>` for `drm_intel_probe_agp_aperture_size` (327-352);
  `sdk/gallium/compat/i915/pciaccess.h` declares the four functions and the
  members it reads, and `sdk/gallium/i915.c` answers them as a system
  without PCI access (`pci_system_init` fails, so upstream reports no
  mappable aperture and the helper uses its 64 MiB minimum, 373-374).

fx-viadrm Round 2 adds xf86drmMode.h unchanged from the same pinned archive for OpenChrome via_dri.c declarations.

## Nouveau DDX KMS source prerequisites (fx-ddxnouveau)

Added pristine `xf86drmMode.c` and `xf86drmMode.h` from the same pinned
2.4.110 archive, with hashes in `SHA256SUMS` and paths in `UPSTREAM.json`.
Their per-file MIT notices are retained. No upstream byte changes. The
header is consumed by the complete DDX source-compilation gate; the C unit
is retained for the pending owner-backed native KMS transport, not added to
Gallium or the current kernel. There is no second active libdrm core.

Round 2 also imports pristine `include/drm/drm_fourcc.h` from that exact
archive. The DDX now compiles all four nouveau units and `xf86drmMode.c`
through its `ciuki/libdrm_*.c` include wrappers. `native_libc.h` binds only
those compilation units to native allocation/errno/mmap/logging and the
serialized display-owner mutex personality. `libdrm_mode.c` parses platform
headers first, then disables the Linux sysfs branch and renames
`drmCheckModesettingSupported`/`drmHandleEvent` to private unused names;
the active implementations are checked native functions in `xddx/drm.c`.
Nothing changes in the Gallium build or the original libdrm source bytes.
The DDX target test links all definitions before localization and runs nm
to detect duplicate globals, including these included-C units.
