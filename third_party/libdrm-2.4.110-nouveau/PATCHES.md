# Changes to the upstream files of libdrm-2.4.110-nouveau

None. Every file is byte-identical to the upstream archive; `SHA256SUMS` records the upstream bytes and `tests/host/test_nv30_port.py` verifies them.

The CiukiOS libdrm personality these units call (`drmIoctl`, `drmCommand*`, `drmGetVersion`, `drmCloseBufferHandle`, `drmPrime*`, `drmOpen`/`drmClose`) is platform glue in `sdk/gallium/nouveau/drm.c` (fx-nv30 round 2); `sdk/gallium/nouveau/platform.h`, forced into these four units only, binds `drm_mmap`/`drm_munmap` (`libdrm_macros.h:57-60`) to it. libdrm's generated `config.h` is spelled out as defines in `sdk/gallium/build.py` (`LIBDRM_NOUVEAU`). None of this changes these files.
