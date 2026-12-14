# sdk/libzip upstream record

CiukiOS ZIP reader for installers (directive fx-gap61, row XF-6). Whole upstream code, plus a small CiukiOS glue.

- zlib 1.3.1 (inflate side): https://github.com/madler/zlib/tree/v1.3.1 , release tarball
  `zlib-1.3.1.tar.gz` sha256 `9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23`
  (the tarball already pinned in `config/netsurf.json`; the files below were compared byte for byte with it).
- minizip (unzip side): `contrib/minizip/` of the same tag, 1.3.1: https://github.com/madler/zlib/tree/v1.3.1/contrib/minizip
  (MiniZip 1.1 by Gilles Vollant, zip64 by Mathias Svensson, 2009-2010 and later maintenance by Mark Adler).
- Licence: zlib licence (`LICENSE` here), notice in `docs/licenses/zlib-1.3.1-minizip-NOTICES.txt`.
- Format reference: PKWARE APPNOTE https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT

## Files and checksums

`upstream sha256` is the file in the 1.3.1 tree; `local sha256` is the file in this directory.
They are equal except for `unzip.c` (change 1 below).

| file | origin | upstream sha256 | local sha256 |
| --- | --- | --- | --- |
| adler32.c | zlib 1.3.1 | 9cd1443a24ff2a3053961695bd432035c58347386a420d3388232376ebabe211 | 9cd1443a24ff2a3053961695bd432035c58347386a420d3388232376ebabe211 |
| crc32.c | zlib 1.3.1 | 8fd16f0a7714d51c89c2eb37eb98ec15e8a4dc57ba343e7b7398b19144039fda | 8fd16f0a7714d51c89c2eb37eb98ec15e8a4dc57ba343e7b7398b19144039fda |
| crc32.h | zlib 1.3.1 | 9a2223575183ac2ee8a247f20bf3ac066e8bd0140369556bdbdffc777435749e | 9a2223575183ac2ee8a247f20bf3ac066e8bd0140369556bdbdffc777435749e |
| deflate.c | zlib 1.3.1 | 3b956337350f94c34987750f785587ef33d9c89ceaebb7c2afb189c956360cbe | 3b956337350f94c34987750f785587ef33d9c89ceaebb7c2afb189c956360cbe |
| deflate.h | zlib 1.3.1 | 48baf016326d8d5e3e32ac8153cc7e22f854b8e6834830b167b998a7fb1e7989 | 48baf016326d8d5e3e32ac8153cc7e22f854b8e6834830b167b998a7fb1e7989 |
| gzguts.h | zlib 1.3.1 | 716fa648aca1bb06c219d7b97ad4846d8479206143bc39557bfd8283f5783e04 | 716fa648aca1bb06c219d7b97ad4846d8479206143bc39557bfd8283f5783e04 |
| inffast.c | zlib 1.3.1 | e6ef64ce5dc0a4cd5c7ad08ceeb2b2a698b8447f6bd156057caeb2edab68c0cb | e6ef64ce5dc0a4cd5c7ad08ceeb2b2a698b8447f6bd156057caeb2edab68c0cb |
| inffast.h | zlib 1.3.1 | 05cc5dc9ff1da7b8b52a4bd8bda0d8a5c236a2f39efe84b941516ea13857e6c5 | 05cc5dc9ff1da7b8b52a4bd8bda0d8a5c236a2f39efe84b941516ea13857e6c5 |
| inffixed.h | zlib 1.3.1 | 237ba710f090e432b62ebf963bee8b302867e9691406b2d3f8ee89ee7bfef9b0 | 237ba710f090e432b62ebf963bee8b302867e9691406b2d3f8ee89ee7bfef9b0 |
| inflate.c | zlib 1.3.1 | 34c998ce0037c0537c04b03b276f680b945f9b2c9d1e01b287605bd6879f7fd2 | 34c998ce0037c0537c04b03b276f680b945f9b2c9d1e01b287605bd6879f7fd2 |
| inflate.h | zlib 1.3.1 | e8d4a51b07694bf48cb91979c19974cf6a5ab0b8a09d26ec0d14df349230673e | e8d4a51b07694bf48cb91979c19974cf6a5ab0b8a09d26ec0d14df349230673e |
| inftrees.c | zlib 1.3.1 | 5d4f335221d2dc76f17abd2577d92c2d7baf68fa6d7f23373b360830493d1563 | 5d4f335221d2dc76f17abd2577d92c2d7baf68fa6d7f23373b360830493d1563 |
| inftrees.h | zlib 1.3.1 | 0a0fcaf2ae2fae57426bdc06637270e9bba974f35202cadbdba479d946e6409d | 0a0fcaf2ae2fae57426bdc06637270e9bba974f35202cadbdba479d946e6409d |
| zconf.h | zlib 1.3.1 | f5134250a67d57459234b63858f0d9d3ef8dcc48e9e1028d3f4fdcf6eae677ae | f5134250a67d57459234b63858f0d9d3ef8dcc48e9e1028d3f4fdcf6eae677ae |
| zlib.h | zlib 1.3.1 | 8a5579af72ea4f427ff00a4150f0ccb3fc5c1e4379f726e101133b1ab9fc600c | 8a5579af72ea4f427ff00a4150f0ccb3fc5c1e4379f726e101133b1ab9fc600c |
| zutil.c | zlib 1.3.1 | 8ced40d8c88588811edd2bdb35b7439983d5e1f8e9e32b8a3b244731f3c317b7 | 8ced40d8c88588811edd2bdb35b7439983d5e1f8e9e32b8a3b244731f3c317b7 |
| zutil.h | zlib 1.3.1 | dddb2dc7a1dc339ecf2c8e089b366f08bb731c0839c7110240d17ce731bb4fea | dddb2dc7a1dc339ecf2c8e089b366f08bb731c0839c7110240d17ce731bb4fea |
| trees.c | zlib 1.3.1 | f63c68c16c05fcd196050529d1a0e7657960e4136b9987d90a6ac3e58a964b0f | f63c68c16c05fcd196050529d1a0e7657960e4136b9987d90a6ac3e58a964b0f |
| trees.h | zlib 1.3.1 | bb0a9d3ca88ee00c81adb7c636e73b97085f6ef1b52d6d58edbe2b6dc3adeb4d | bb0a9d3ca88ee00c81adb7c636e73b97085f6ef1b52d6d58edbe2b6dc3adeb4d |
| LICENSE | zlib 1.3.1 | 845efc77857d485d91fb3e0b884aaa929368c717ae8186b66fe1ed2495753243 | 845efc77857d485d91fb3e0b884aaa929368c717ae8186b66fe1ed2495753243 |
| crypt.h | contrib/minizip | 5c978923cff1e80f76baf437eed699d5b4ad1bf515008d669475d3dd0d89ef70 | 5c978923cff1e80f76baf437eed699d5b4ad1bf515008d669475d3dd0d89ef70 |
| ioapi.c | contrib/minizip | 6dff11ded396f5e3147c632a639423e80ced6705bf7bf75d21cda0c571fdf86b | 6dff11ded396f5e3147c632a639423e80ced6705bf7bf75d21cda0c571fdf86b |
| ioapi.h | contrib/minizip | 6d2f2c3520dfc3061ea9128a1afb843f5cfe8d7317adcefe3a45884bc06e06a1 | 6d2f2c3520dfc3061ea9128a1afb843f5cfe8d7317adcefe3a45884bc06e06a1 |
| unzip.c | contrib/minizip | 10881ab576f49fe0825a21f77e322ece6ee88d34ed66fb3a3ce7a22f4b6cd2d9 | fb81fb5d8b7157e3e7f83bd655e13880ec86a2a0b0e14b16da28c34fc438e255 |
| unzip.h | contrib/minizip | 2ff9df0b1da7499adc806bc0ec098ef1c7b9d361a8fd5b08a98299a1a4e88399 | 2ff9df0b1da7499adc806bc0ec098ef1c7b9d361a8fd5b08a98299a1a4e88399 |

CiukiOS files (not upstream): `ciukizip.c`, `ciukizip.h` (glue, bounded API), this file.

`gzguts.h` is copied only because upstream `zutil.c` includes it unless `Z_SOLO` is defined; `Z_SOLO` cannot be
used because it removes `zcalloc`/`zcfree` and `inflateInit2` then refuses `zalloc == NULL`, which minizip passes.
Not copied: gz*, infback, compress/uncompress, minizip's zip.c, iowin32.c, mztools, the minizip command line tools.

fx-explorerperf round 5 (2026-11-30): the deflate side (`deflate.c`, `deflate.h`, `trees.c`, `trees.h`) is added,
unmodified, from the same pinned tarball (sha256 above), so Files writes compressed (zipped) folders as Windows XP
does (method 8, APPNOTE.TXT 4.4.5). Files drives it with `deflateInit2(..., -15, ...)` (raw DEFLATE, RFC 1951) from
its own ZIP writer (`apps/files/zip_write.inc`); minizip's `zip.c` is not used.

## Changes to upstream code

1. `unzip.c`: three lines deleted (lines 71-73 of upstream):

   ```
   #ifndef NOUNCRYPT
           #define NOUNCRYPT
   #endif
   ```

   Upstream 1.3.1 unconditionally defines `NOUNCRYPT` here, which compiles out the traditional PKWARE decryption
   in `unzOpenCurrentFile3`/`unzReadCurrentFile` (`crypt.h`) and makes a non-NULL password return
   `UNZ_PARAMERROR`. Without this change encrypted entries cannot be read; with it the upstream `crypt.h`
   (already shipped, unmodified) is used. Nothing else is touched.

No other upstream file is modified. Build definitions (not code changes): `-DUSE_FILE32API` so `ioapi.c`
maps its `fopen64/ftello64/fseeko64` helpers to plain `fopen/ftell/fseek` (newlib has no `*64` stdio names;
the glue never calls them, it installs its own positional ioapi). Upstream files compile warning-free with
`clang`/`gcc -std=gnu17 -Wall -Wextra -Werror` on the host.

## Upstream behaviours the glue works around (without editing upstream)

- A truncated end-of-central-directory record is read as zero fields (`unz64local_getShort/getLong` return
  `UNZ_EOF`, which is `0 == UNZ_OK`); an archive cut inside that record or inside the archive comment opens
  as a bogus empty archive. `ciukizip_open` validates the last `PK\5\6` record (and its whole comment) first.
- zip64 end record behind a prepended stub: minizip seeks to the offset stored in the zip64 locator without
  adding the stub length (it does so for the classic record only). The glue computes the stub length from the
  real position of the zip64 end record and presents the archive to minizip shifted by that amount.
- The global comment is reported as empty for zip64 archives (`us.gi.size_comment = 0` in the zip64 branch);
  the glue reads the comment from the end record itself.
- `unzLocateFile` copies names into a 256 byte buffer without terminating a name of 256 bytes or more; the
  glue implements locate over its own bounded enumeration.
- Methods other than 0/8 are not refused by `unzOpenCurrentFile3` (bzip2 without `HAVE_BZIP2` is silently
  opened in raw mode and would return compressed bytes); the glue checks the method first.
- With a non-NULL password `unzOpenCurrentFile3` treats any entry as encrypted; the glue passes the password
  only for entries whose bit 0 is set.
- The ZipCrypto 12-byte header check byte is not verified by minizip; a wrong password is detected through
  the inflate/CRC failure (`CIUKIZIP_E_BADPASSWORD`).
- minizip issues tiny reads (one `ZREAD` per header field): a read callback should be buffered or cached.


## fx-zipopen runtime policy

The CiukiOS glue defaults to no caller-imposed entry-count, expanded-size or
ratio budgets (zero fields in `ciukizip_limits`). Name safety remains enabled.
`ciukizip_extract_stream` uses a 64 KiB heap buffer and incremental CRC; the
buffer API still enforces the actual caller buffer capacity. Signed positional
I/O accepts representable offsets and checks seek arithmetic before addition.
See `docs/validation/fx-zipopen.md` for primary-source research and consumer
behavior. This changes only CiukiOS glue, not the upstream source inventory.
