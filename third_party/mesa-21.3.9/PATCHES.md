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
| `/usr/include/libdrm/nouveau` → `third_party/libdrm-2.4.110-nouveau/nouveau` and `include/drm` (fx-nv30) | `sdk/gallium/build.py` `SYSTEM_INCLUDES` | The oracle compiled the nouveau driver and winsys against the host's libdrm_nouveau (pkg-config `-I.../libdrm/nouveau`); the pinned libdrm 2.4.110 headers stand for it (`nouveau.h`, `nvif/*.h`; `nouveau_drm.h` from its `include/drm`). |
| libdrm 2.4.110 `config.h` spelled out as `-D` defines; `-include sdk/gallium/nouveau/platform.h` (fx-nv30) | `sdk/gallium/build.py` `LIBDRM_NOUVEAU` | libdrm's meson build forces its generated `config.h` (`meson.build:205-296`); the recipe never runs libdrm's configure. `platform.h` binds `drm_mmap`/`drm_munmap` (`libdrm_macros.h:57-60`) to the CiukiOS personality; the libdrm files are unchanged (`third_party/libdrm-2.4.110-nouveau/PATCHES.md`). |
| `-fno-sanitize=nonnull-attribute` for the four libdrm_nouveau units (sanitizer tier, fx-nv30) | `sdk/gallium/build.py` `libdrm_nouveau_commands` | `nouveau.c:277-279` copies class data with `memcpy(dst, NULL, 0)` for objects created without data (`nv30_screen.c:632`). |
| `-fsanitize-ignorelist=sdk/gallium/compat/sanitize-ignorelist.txt` for `src/mesa/state_tracker/st_glsl_to_tgsi.cpp` (sanitizer tier, fx-nv30) | `sdk/gallium/build.py` `UNIT_SANITIZE` | Upstream defect, not changed here: `st_glsl_to_tgsi.cpp:6669/6705` copies `VARYING_SLOT_TESS_MAX` bytes from the `VARYING_SLOT_MAX`-byte `inputMapping` of `st_program.c:1058` (a 32-byte stack over-read into tessellation slots a fragment program never uses), unchanged in mesa-22.0.0 and 22.1.0 until `glsl_to_tgsi` was removed; only TGSI drivers (nv30, r300, i915g, svga) reach it. The ignore list names that one function; a byte fix in this shared tree is a decision for the lead (docs/design/f7-family-nvidia-nv30.md, round 2). |
| `libgalliumvl_stub` linked instead of `libgalliumvl` (fx-nv30) | `sdk/gallium/build.py` `LINK_ORDER`, `sdk/gallium/manifest.json` | The nouveau driver references the video layer (`vl_*`); upstream links `libgalliumvl_stub` (`src/gallium/auxiliary/meson.build:547-556`) into targets without a video front end (xa, d3dadapter9). The CiukiOS module has no VA/VDPAU/XvMC front end. |
