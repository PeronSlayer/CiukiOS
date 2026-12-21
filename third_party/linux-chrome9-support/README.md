# Linux sources for the Chrome9 module port

The CiukiOS port of the VIA Chrome9 HD kernel module (rxrbln/via-chrome9
`f27a5925`, `third_party/via-chrome9-f27a5925`) is compiled by
`src/kernel/drivers/video/unichrome/chrome9/build.py` beside the shared Linux
6.1.100 DRM layer (`src/kernel/drivers/video/linuxdrm`). These are the Linux
units that layer does not carry and the module needs. They are pristine:
none is edited, and `UPSTREAM.json` / `SHA256SUMS` record the URL, the Git
blob, the size and the SHA-256 of each one. Every Git blob was checked on
2026-12-21 against the GitHub contents API at the tag.

| Tree | Repository and tag | Files |
| --- | --- | --- |
| `linux-6.1.100/` | <https://github.com/gregkh/linux/tree/v6.1.100> | the shmem and DMA GEM helpers (`drm_gem_shmem_helper.c/.h`, `drm_gem_dma_helper.c/.h`), `lib/xxhash.c` with `linux/xxhash.h`, `linux/iopoll.h`, `linux/align.h`, `linux/aperture.h`, `video/vga.h` |
| `linux-7.2/` | <https://github.com/torvalds/linux/tree/v7.2> | `drm_exec.c/.h` (no 6.1.100 counterpart), `drm_dumb_buffers.c/.h` (the 7.2 `drm_mode_size_dumb` the module's dumb-buffer path calls), and the headers `drm_fbdev_shmem.h` and `clients/drm_client_setup.h` the driver unit includes |

The build compiles `drm_dumb_buffers.c` with its entry points renamed to
`ciuki_chrome9_v72_*` (preprocessor definitions in `build.py`), so the 6.1.100
core's own `drm_mode_create_dumb` stays the one the layer runs; no source
line changes. The overlay `include/ciuki_chrome9_overlay.h` lists every
7.2-to-6.1.100 interface difference the module meets, and
`third_party/via-chrome9-f27a5925/PATCHES.md` ("fx-chromeh6 part 2") records
each one with its reason.

## Licences

Each file keeps its own notice. SPDX identifiers: `drm_gem_shmem_helper.c/.h`,
`drm_gem_dma_helper.h`, `align.h` GPL-2.0; `drm_gem_dma_helper.c`
GPL-2.0-or-later; `iopoll.h` GPL-2.0-only; `aperture.h`, `drm_dumb_buffers.h`,
`drm_fbdev_shmem.h`, `clients/drm_client_setup.h` MIT; `drm_exec.c/.h`
GPL-2.0 OR MIT. Without an SPDX line: `lib/xxhash.c` and `linux/xxhash.h`
(Yann Collet, BSD-2-Clause, dual-licensed with GPL-2.0 in the kernel tree),
`video/vga.h` (Jeff Garzik, kernel GPL-2.0), `drm_dumb_buffers.c` (Intel/Red
Hat permissive notice in the file). The licence texts are in
`third_party/linux-drm-6.1.100/LICENSES/`.
