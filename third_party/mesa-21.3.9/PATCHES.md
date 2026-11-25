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
