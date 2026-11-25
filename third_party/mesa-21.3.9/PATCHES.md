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
| CiukiOS i686 profiles (`ciuki-i686`, `pe`): one decision per meson configure probe, CiukiOS defines (`DETECT_OS_UNIX=1`), flags removed/replaced, units replaced (`src/util/os_misc.c` → `platform/os_misc.c`) or excluded (PE: `src/gallium/auxiliary/util/u_network.c`), the SSE4.1 library omitted | `sdk/gallium/profiles.py` (`PROBES`, `PROFILE_DEFINES`, `REPLACED_UNITS`, `EXCLUDED_UNITS`, `REMOVED_FLAGS`, `OMITTED_LIBRARIES`) | The upstream units compile unchanged for the i686 baseline; every difference from the host oracle's configuration is listed there with its reason (`docs/design/gpu-platform-complete.md` 13.3). |
| Platform headers and units of the i686 profiles | `sdk/gallium/compat/ciuki/`, `sdk/gallium/compat/pe/`, `sdk/gallium/compat/cxx/`, `sdk/gallium/platform/` | The C library, POSIX and C++ library names the units call that the CiukiOS SDK sysroot or the existing `msvcrt.dll` do not provide; each file names the upstream lines it serves. |
| `include/GLES/glplatform.h` vendored (byte-identical archive member, SHA-256 `857bf0685ecb0dddf692157ea9ef98c95e9f58b5ed0c41b26fd3fe51ed1a3624`) | `third_party/mesa-21.3.9/include/GLES/` | Only the i686 profiles read it: `src/mapi/glapi/glapi_dispatch.c:44` compiles the C dispatch (which includes it at line 94) when `USE_X86_64_ASM` is off; the host profile's x86-64 assembly dispatch never includes it, so the meson-derived `vendor` list does not name it. |
