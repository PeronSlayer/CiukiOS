# libdrm 2.4.110 libdrm_intel in CiukiOS: changes to upstream

**No upstream file is modified** (fx-i915 round 4, 2026-11-25). The files are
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
