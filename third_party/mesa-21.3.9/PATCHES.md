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

## fx-svga round 2: the svga pipe driver and the svga/drm winsys

The VMware SVGA3D lane (`docs/directives/fx-svga.md`, round 2) builds the
`svga` pipe driver (`libsvga`, 57 units) and its DRM winsys (`libsvgadrm`,
13 units) from this tree. Its former lane copy `third_party/mesa-21.3.9-svga`
is gone: the manifest entries of both libraries come from a meson build of
the archive with `-Dgallium-drivers=swrast,svga` and otherwise the round-1
oracle options (`sdk/gallium/derive_manifest.py` docstring), re-derived with
`--libraries <the 14 core libraries> libsvga libsvgadrm`; the 14 core
library entries, the host profile and the 49 generators are unchanged. The
re-derivation vendored 127 more files (125 under `src/gallium/drivers/svga/`
and `src/gallium/winsys/svga/`, plus `src/gallium/auxiliary/os/os_mman.h`
and `src/gallium/auxiliary/util/u_debug_flush.h`), byte for byte from the
archive; `UPSTREAM.json` and `NOTICE.txt` are the tool's output.

Changes to upstream files: none.

Build-time adaptations (outside the vendored bytes):

| Adaptation | Where | Why |
| --- | --- | --- |
| `libsvga`, `libsvgadrm` in the module link | `sdk/gallium/build.py` `LINK_ORDER` | Mesa links them into `libgallium_dri` for `-Dgallium-drivers=svga`; here the `CG_FAMILY_SVGA` family (`sdk/gallium/svga.c`) references `svga_screen_create` and `svga_drm_winsys_screen_create`. |
| Forced include `sdk/gallium/drm_platform.h` in every C unit of `libsvgadrm` | `sdk/gallium/build.py` `LIBRARY_FORCED_INCLUDES` | The rule of `docs/design/gpu-platform-complete.md` 7.4 (fx-gpuplat round 2): the winsys maps buffer objects with `os_mmap`/`os_munmap` on its DRM descriptor (`vmw_screen_ioctl.c:691`, `:664`, `:717`; `src/gallium/auxiliary/os/os_mman.h` inlines `mmap`/`munmap`), which the header binds to the module's libdrm personality (`cg_drm_mmap`/`cg_drm_munmap`, `sdk/gallium/libdrm.c`): a DRM descriptor's mapping becomes a `CG_DRM_IOCTL_MAP`/`UNMAP` request of its display, every other mapping stays the C library's. The winsys' other descriptor calls (`fstat`, `os_dupfd_cloexec`, `close`: `vmw_screen.c:138`, `:153`, `:190`, `:207`) act on the personality's real descriptor unchanged. |
| svga glue include directories (`src/gallium/drivers/svga`, `.../svga/include`) | `sdk/gallium/build.py` `glue_command` | `svga.c` needs `svga_winsys.h` (`sws->have_coherent`, `sws->destroy`). |
| `sws->have_coherent` cleared by the family before `svga_screen_create` | `sdk/gallium/svga.c` | The winsys sets it for every vmwgfx >= 2.16 (`vmw_screen_ioctl.c:1142-1143`); the driver then reports `PIPE_CAP_BUFFER_MAP_PERSISTENT_COHERENT` (`svga_screen.c:366-367`) and creates persistently mapped buffers as coherent surfaces (`svga_resource_buffer_upload.c:193-199`). The CiukiOS vmwgfx port refuses coherent buffer objects (no write-protect dirty tracking of client mappings yet, fx-gpuplat D2), so the family runs the winsys in its pre-2.16 state. No vendored byte changes. |
| ASan stack redzones off for `src/mesa/state_tracker/st_program.c` (sanitizer tier only) | `sdk/gallium/build.py` `UNIT_SANITIZE` (`-mllvm -asan-stack=0`) | Upstream over-read, recorded below; without redzones in that unit the 32 bytes read past the array stay inside the same frame and every other access of the unit stays checked. Not applied to the plain tier or the CiukiOS profile. |

Upstream behaviour recorded, not changed:

- `st_translate_fragment_program` passes its `inputMapping[VARYING_SLOT_MAX]`
  (`src/mesa/state_tracker/st_program.c:1058`) as `attrToIndex` to
  `st_translate_program`, which copies `sizeof` its own
  `inputMapping[VARYING_SLOT_TESS_MAX]` from it
  (`src/mesa/state_tracker/st_glsl_to_tgsi.cpp:6669`, `:6705`): 96 bytes from a
  64-byte array on every TGSI fragment program (ASan: stack-buffer-overflow,
  `READ of size 96`, reached by the svga family's first `glClear`; softpipe
  takes NIR and never reaches it). The extra bytes land in the copy's patch
  varying slots (`VARYING_SLOT_PATCH0` and up), which a fragment program never
  indexes, and the read stays inside the caller's frame. Introduced by
  "st: Fix 64-bit vertex attrib index for TGSI path" (staging/21.3 backport,
  <https://lists.freedesktop.org/archives/mesa-commit/2021-October/125233.html>;
  main: <https://lists.freedesktop.org/archives/mesa-commit/2021-October/125217.html>).
- The svga target leaks the winsys when `svga_screen_create` fails
  (`svga_screen.c:1127-1130`, `drm_helper.h:242-253`; the family destroys it).
- `vmw_ioctl_command` retries `DRM_VMW_EXECBUF` forever on
  `-EBUSY`/`-ERESTART` and calls `abort()` on any other error
  (`vmw_screen_ioctl.c:570-578`).
- With a kernel older than vmwgfx 2.17, `vmw_svga_winsys_host_log` uses the
  VMware backdoor port from user mode (`vmw_msg.c:451-466`, reached from
  `svga_screen_create`), so the family refuses such kernels before the winsys
  runs.
