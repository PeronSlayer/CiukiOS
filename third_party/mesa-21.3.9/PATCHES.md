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

No vendored byte differs from the archive. Listed changes are unified diffs
in `sdk/gallium/patches/`, applied exactly (`patch --fuzz=0`) by
`sdk/gallium/build.py` (`PATCHES`) to a copy in
`build/external/mesa-21.3.9-ciuki/`, which every profile and sanitizer tier
compiles instead of the vendored file:

| Patch | File | Change | Why |
| --- | --- | --- | --- |
| `0001-st-glsl-to-tgsi-bound-the-input-mapping-copy.patch` (fx-svga round 3, decision S11.13) | `src/mesa/state_tracker/st_glsl_to_tgsi.cpp` | `st_translate_program` copies from `attrToIndex` only the entries its caller's array has: `VERT_ATTRIB_MAX` for vertex programs, `VARYING_SLOT_MAX` for fragment programs, `sizeof(inputMapping)` (`VARYING_SLOT_TESS_MAX`) for the other stages | Upstream copied `sizeof` its own `inputMapping[VARYING_SLOT_TESS_MAX]` (96 bytes, `:6705`) from the vertex caller's `input_to_index[VERT_ATTRIB_MAX]` (32 bytes, `st_program.c:626`) and the fragment caller's `inputMapping[VARYING_SLOT_MAX]` (64 bytes, `st_program.c:1058`): a stack over-read on every TGSI vertex and fragment program (svga; softpipe takes NIR). See "fx-svga round 3" below for the provenance. |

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
| CiukiOS i686 profiles (`ciuki-i686`, `pe`): one decision per meson configure probe, CiukiOS defines (`DETECT_OS_UNIX=1`), flags removed/replaced, units replaced (`src/util/os_misc.c` → `platform/os_misc.c`) or excluded (PE: `src/gallium/auxiliary/util/u_network.c`), the SSE4.1 library omitted | `sdk/gallium/profiles.py` (`PROBES`, `PROFILE_DEFINES`, `REPLACED_UNITS`, `EXCLUDED_UNITS`, `REMOVED_FLAGS`, `OMITTED_LIBRARIES`) | The upstream units compile unchanged for the i686 baseline; every difference from the host oracle's configuration is listed there with its reason (`docs/design/gpu-platform-complete.md` 13.3). |
| Platform headers and units of the i686 profiles | `sdk/gallium/compat/ciuki/`, `sdk/gallium/compat/pe/`, `sdk/gallium/compat/cxx/`, `sdk/gallium/platform/` | The C library, POSIX and C++ library names the units call that the CiukiOS SDK sysroot or the existing `msvcrt.dll` do not provide; each file names the upstream lines it serves. |
| `include/GLES/glplatform.h` vendored (byte-identical archive member, SHA-256 `857bf0685ecb0dddf692157ea9ef98c95e9f58b5ed0c41b26fd3fe51ed1a3624`) | `third_party/mesa-21.3.9/include/GLES/` | Only the i686 profiles read it: `src/mapi/glapi/glapi_dispatch.c:44` compiles the C dispatch (which includes it at line 94) when `USE_X86_64_ASM` is off; the host profile's x86-64 assembly dispatch never includes it, so the meson-derived `vendor` list does not name it. |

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

Upstream behaviour recorded, not changed:

- The svga target leaks the winsys when `svga_screen_create` fails
  (`svga_screen.c:1127-1130`, `drm_helper.h:242-253`; the family destroys it).
- `vmw_ioctl_command` retries `DRM_VMW_EXECBUF` forever on
  `-EBUSY`/`-ERESTART` and calls `abort()` on any other error
  (`vmw_screen_ioctl.c:570-578`).
- With a kernel older than vmwgfx 2.17, `vmw_svga_winsys_host_log` uses the
  VMware backdoor port from user mode (`vmw_msg.c:451-466`, reached from
  `svga_screen_create`), so the family refuses such kernels before the winsys
  runs.

## fx-svga round 3: the TGSI input-mapping over-read (decision S11.13)

Round 2 built `st_program.c` without ASan stack redzones (`UNIT_SANITIZE`)
because `st_translate_program` (`src/mesa/state_tracker/st_glsl_to_tgsi.cpp:6669`,
`:6705`) copies `sizeof` its own `inputMapping[VARYING_SLOT_TESS_MAX]` (96
bytes) from the caller's array: `input_to_index[VERT_ATTRIB_MAX]` (32 bytes,
`st_program.c:626`) for vertex programs and `inputMapping[VARYING_SLOT_MAX]`
(64 bytes, `st_program.c:1058`) for fragment programs (ASan:
`stack-buffer-overflow`, `READ of size 96`, at the svga family's first
`glClear`). The lead's decision S11.13 (2026-11-25) asked for the upstream fix
"st: Fix 64-bit vertex attrib index for TGSI path" as a listed backport and
no sanitizer exemption. That commit is not a fix of this read: it is the
commit that introduced it (be6d584de43966ee58bf1fcac156ebf8040081d1, Neha
Bhende, 2021-10-14, main and staging/21.3, Part-of
<https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/13363>; the patch
text, read from a mirror of the repository because gitlab.freedesktop.org
and lists.freedesktop.org refused the automated fetches, adds exactly the
`inputMapping[VARYING_SLOT_TESS_MAX]` copy and the `memcpy`), and it is
already part of 21.3.9. Upstream never bounded the copy afterwards: 21.3.9 is
the last 21.3 release, and Mesa 22.2 removed the GLSL-to-TGSI path (GLSL is
always translated to NIR, TGSI drivers use `nir_to_tgsi`). There is therefore
no upstream fix to backport. The listed patch above is the minimal CiukiOS
change with the decision's intent (a listed change in the shared tree, no
sanitizer exemption): the copy takes only the entries each caller supplies,
so the result is unchanged for every index a program reads
(`t->inputMapping[attr]` with `attr` below the caller's bound). The
`UNIT_SANITIZE` entry of round 2 is gone. This deviation from the wording of
S11.13 is reported to the lead (fx-svga round 3 report).

