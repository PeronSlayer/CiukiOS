# libtxc_dxtn (S3TC / DXTn)

`texcompress_s3tc_tmp.h` is a byte-identical copy of
`src/mesa/main/texcompress_s3tc_tmp.h` from the official Mesa 21.3.9 archive
(`https://archive.mesa3d.org/mesa-21.3.9.tar.xz`, SHA-256 in `UPSTREAM.json`).
It is Roland Scheidegger's libtxc_dxtn 1.0, the external S3TC library that
Mesa 7.11.2 opens as `libtxc_dxtn.so` (`src/mesa/main/texcompress_s3tc.c`,
`_mesa_init_texture_s3tc`), imported into Mesa itself for Mesa 17.3 (commit
04396a134f003aece573df593acfa1ab4418ffe8 and the follow-up that combined the
sources into this header). Licence: MIT, the notice at the top of the file.

CiukiOS links it into the Mesa 7.11.2 library instead of loading a shared
object: `sdk/mesa/dxtn.c` answers Mesa's unchanged `_mesa_dlopen` /
`_mesa_dlsym` lookups for `libtxc_dxtn.so` with the library's five entry
points (`fetch_2d_texel_rgb_dxt1`, `fetch_2d_texel_rgba_dxt1`,
`fetch_2d_texel_rgba_dxt3`, `fetch_2d_texel_rgba_dxt5`, `tx_compress_dxtn`).
With the library present Mesa sets `ctx->Mesa_DXTn`, and the drivers with
S3TC hardware expose it as upstream does: Savage (`GL_S3_s3tc`, and
`GL_EXT_texture_compression_s3tc` on Savage4-class chips), Radeon R100/R200.
Design record: `docs/design/direct3d-savage-qualification.md`.
