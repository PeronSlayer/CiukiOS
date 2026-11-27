# stb image codecs

`stb_image.h` is the upstream single-file image loader by Sean Barrett,
version 2.30, from <https://github.com/nothings/stb> at commit
`f58f558c120e9b32c217290b80bad1a0729fbb2c`
(`https://raw.githubusercontent.com/nothings/stb/f58f558c120e9b32c217290b80bad1a0729fbb2c/stb_image.h`).
SHA-256 of the upstream file: `594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3`
(the same bytes are shipped by the Arch Linux `materialx` package, which was
used to cross-check the download).

Local change (fx-bc-mm): the three `<stdlib.h>`/`<string.h>` includes are
wrapped in `#ifndef STBI_NO_LIBC`, so the freestanding ActiveMovie codec DLL
(`sdk/win32/codecs/active_movie.c`, JPEG only, its own allocator and memory
routines) can use the decoder without a C library. Without `STBI_NO_LIBC`
the file behaves exactly as upstream. SHA-256 of the vendored file:
`aaf6298f81054b7641c54d5d3b192edf285ce0649810ceba8be007f16a2ac0bd`.

The file is dual licensed, at the user's choice, under the MIT licence or as
Public Domain (Unlicense); the full text is in `LICENSE` and at the end of the
header. CiukiOS uses it under the MIT alternative and installs the notice as
`/system/licenses/stb_image.txt`.

Use in CiukiOS: `apps/desktop/image.c` compiles the PNG, JPEG (baseline and
progressive) and BMP decoders only (`STBI_ONLY_PNG`, `STBI_ONLY_JPEG`,
`STBI_ONLY_BMP`, `STBI_NO_STDIO`, `STBI_NO_LINEAR`, `STBI_NO_HDR`,
`STBI_NO_SIMD`, `STBI_NO_THREAD_LOCALS`) for desktop wallpapers. The desktop
reads the file itself, checks the dimensions with `stbi_info_from_memory`
before decoding and refuses images above 4096 x 4096 or 16 Mpixel.

`apps/libdeskui/fileicon.c` includes `iconpng.inc` for PNG-compressed icon
entries. This PNG-only, static decoder uses the same header and MIT notice;
it caps source bytes and each decoder allocation at 1 MiB and dimensions at
256 x 256. The icon core's positional reader and read budget still apply.

## stb_image_write

`stb_image_write.h` is Sean Barrett's upstream version 1.16, vendored from
`/usr/include/MaterialXRender/External/StbImage/stb_image_write.h` (the Arch
Linux MaterialX package). Original SHA-256:
`cbd5f0ad7a9cf4468affb36354a1d2338034f2c12473cf1a8e32053cb6914a05`.
The file retains its complete MIT/Unlicense text. The CiukiOS patch propagates
PNG compressor allocation failures through checked buffer growth, releases
partially built hash lists/output on error, and frees the compression buffer
if the final PNG allocation fails. It introduces no allocator globals or
longjmp paths. Successful encoding is unchanged. Patched SHA-256:
`74784c1a723c8f2004ede16947eb0343f96ee30e1edd55f78beaf3ad0d7dee96`.
Upstream API:
<https://github.com/nothings/stb/blob/f58f558c120e9b32c217290b80bad1a0729fbb2c/stb_image_write.h>.
The MIT alternative and copyright notice in `LICENSE` apply to both headers;
CiukPaint installs a separate copy as `/system/licenses/stb_image_write.txt`.

`apps/paint/stb.c` compiles PNG/BMP decoding and callback-based writing
(`STBI_WRITE_NO_STDIO`). `apps/paint/io.c` exports RGB PNG and 24-bit BMP
with the writer; original 8-bit BMP retains the legacy file layout. Both
input dimensions and the pixel count are checked before allocation.

## stb_vorbis

`stb_vorbis.c` v1.22 is an exact copy of the existing
`third_party/audio/stb/stb_vorbis.c`, pinned to upstream commit
`2c980bb59875b0d32144a71867fbdebb2f77cd20`:
https://github.com/nothings/stb/blob/2c980bb59875b0d32144a71867fbdebb2f77cd20/stb_vorbis.c
SHA-256: `4c7cb2ff1f7011e9d67950446b7eb9ca044f2e464d76bfbb0b84dd2e23e65636`.
Music Player uses the streaming stdio interface and the MIT alternative;
the complete notice is in this directory's `LICENSE`, installed separately
as `/system/licenses/stb_vorbis.txt`. Upstream source remains unmodified.
