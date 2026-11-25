# Mesa 21.3.9 — changes to upstream (fx-gpuplat)

Source: the official archive `mesa-21.3.9.tar.xz`
(<https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz>), SHA-256
`91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`, as published
in the [release notes](https://docs.mesa3d.org/relnotes/21.3.9.html). The
vendored files are a byte-for-byte subset of that archive; `UPSTREAM.json`
lists each one with its SHA-256 and `tests/host/test_gallium_core.py` checks
them. The subset is the `vendor` list of `sdk/gallium/manifest.json`, which
`sdk/gallium/derive_manifest.py` derives from Mesa's own meson build of the
OSMesa/softpipe libraries (every file compiled, included or read by a
generator).

## Changes to upstream files

None. No vendored byte differs from the archive.

## Build-time adaptations (outside the vendored bytes)

All of them live in `sdk/gallium/` and are applied by `sdk/gallium/build.py`
or the profile compat directories; each one names the upstream line it
answers.

| Adaptation | Where | Why |
| --- | --- | --- |
| `-include compat/host_glibc_c11.h` (C units, host profile) | `sdk/gallium/compat/host_glibc_c11.h` | glibc 2.43+ declares C23 `call_once`/`once_flag` in `<stdlib.h>` under `_GNU_SOURCE`; Mesa's `include/c11/threads_posix.h` defines its own. The header renames Mesa's pair after glibc's declaration. |
| `-Wno-error=incompatible-pointer-types-discards-qualifiers` (C units, host profile) | `sdk/gallium/build.py` `HOST_C_EXTRA` | glibc 2.43+ makes `memchr`/`strchr` const-preserving in C23 mode; upstream assigns their results to non-const pointers (e.g. `src/util/blob.c:352`) under its own `-Werror=incompatible-pointer-types`. |
| `/usr/include/libdrm` → `third_party/libdrm-headers` | `sdk/gallium/build.py` `SYSTEM_INCLUDES` | The oracle host compiled `renderonly.c` against the system libdrm; the recipe never reads host headers beyond the toolchain and C library. |
| Generators run with `PYTHONPATH=third_party/python-mako`, `PYTHONDONTWRITEBYTECODE=1` | `sdk/gallium/build.py` | Mesa's generators import Mako; no bytecode is written into `third_party`. Outputs are identical to the meson build's (`--oracle` check). |
| Sanitizer tier exemptions (`-fno-sanitize=null,object-size` for upstream units; `alignment` for `rtasm_x86sse.c`) | `sdk/gallium/build.py` `UPSTREAM_SANITIZE`, `UNIT_SANITIZE` | `src/util/list.h:178-192` computes member offsets through a NULL sample pointer; `src/gallium/auxiliary/rtasm/rtasm_x86sse.c:194-199` stores 32-bit immediates at byte offsets of generated x86 code. |
| `<endian.h>` forwarding to `<machine/endian.h>` (CiukiOS i686 profile) | `sdk/gallium/compat/ciuki/endian.h` | The CiukiOS sysroot (newlib) has no `<endian.h>`; `src/util/u_endian.h` needs it under `HAVE_ENDIAN_H`. |
| Lane libraries' `/usr/include/libdrm` (and the default-path `xf86drm.h`) → `third_party/libdrm-2.4.110-radeon` (`radeon`, `include/drm`, root) | `sdk/gallium/build.py` `LANE_SYSTEM_INCLUDES` (fx-r300) | The oracle host compiled `libr300`/`libradeonwinsys` against its libdrm_radeon development files; the recipe uses the pinned libdrm 2.4.110 copies. Core units keep `SYSTEM_INCLUDES`. |
| ASan lifted for `st_translate_program` only (`compat/asan-ignorelist.txt`, host sanitizer tier) | `sdk/gallium/build.py` `UNIT_SANITIZE` (fx-r300) | `src/mesa/state_tracker/st_glsl_to_tgsi.cpp:6704` copies 96 bytes from the fragment caller's 64-byte `inputMapping` (`st_program.c:1058`); reached only by TGSI drivers (r300). Upstream defect, bytes 64-95 unused for fragment programs. |
| UBSan `nonnull-attribute` off for `libr300` (host sanitizer tier) | `sdk/gallium/build.py` `LIBRARY_SANITIZE` (fx-r300) | `src/gallium/drivers/r300/compiler/radeon_code.c:71` and similar list growth copy zero bytes from a NULL list. |
| `-include sdk/gallium/drm_platform.h` for `libradeonwinsys` (every profile) | `sdk/gallium/build.py` `LIBRARY_FORCED_INCLUDE` (fx-r300, round 3) | `src/gallium/winsys/radeon/drm/radeon_drm_bo.c:473` maps a buffer object with `os_mmap` (= `mmap`, `src/gallium/auxiliary/os/os_mman.h:61-62`) on its DRM descriptor and unmaps it at 373 and 605; fx-gpuplat's `drm_platform.h` binds `mmap`/`munmap` to the module's libdrm personality (`cg_drm_mmap`/`cg_drm_munmap`, a `CG_DRM_IOCTL_MAP`/`UNMAP` request for a DRM descriptor, the C library's call otherwise). `libr300` and libdrm's `radeon_surface.c` map nothing. |

## fx-r300 lane (2026-11-25)

`sdk/gallium/derive_manifest.py` re-run on a meson oracle configured with
`-Dgallium-drivers=swrast,r300` added the libraries `libr300`,
`libradeonwinsys` and `libgalliumvl_stub` (62 units) and 139 files (the r300
driver and its shader compiler, the radeon winsys, `vl/vl_stubs.c`,
`include/pci_ids/{r300,r600,radeonsi}_pci_ids.h`, the AMD/vl headers they
include, and Mesa's r300 compiler unit tests). The core entries of the
manifest (host profile, the 14 core libraries, the 49 generators) are
identical to the gpuplat import; `derive_manifest.py` now refuses to write a
manifest whose core differs (`core_identity`). No vendored byte differs from
the archive. Upstream defects found by the lane's host tests and not patched:
the over-read above, and a 24-byte leak per pre-R500 context
(`r300_render_stencilref.c:130` allocates `r300->stencilref_fallback`, which
`r300_destroy_context` never frees; suppressed by name in
`tests/host/test_gallium_r300.py`).

Round 3 (2026-11-25): the lane's thin libdrm personality (`sdk/gallium/drm_thin.[ch]`) is
removed; `sdk/gallium/r300.c` opens its device through fx-gpuplat's `libdrm.c`/`cg_drm.h`, and
the radeon winsys maps buffer objects through it (the forced include above). No vendored byte
differs from the archive.
