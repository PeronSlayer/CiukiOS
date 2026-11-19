# fx-gap61 formats, row XF-6: ZIP reader for installers

Scope: `sdk/libzip/` (new), `tests/host/zip/` (new), `docs/licenses/zlib-1.3.1-minizip-NOTICES.txt`. Host evidence only; the SDK
family wiring and every guest/QEMU use are the lead's.

## Sources

- zlib 1.3.1 inflate side: https://github.com/madler/zlib/tree/v1.3.1 (adler32, crc32, inflate, inffast, inftrees, zutil, headers).
- minizip `unzip.c`, `ioapi.c` and headers, `contrib/minizip` of the same tag: https://github.com/madler/zlib/tree/v1.3.1/contrib/minizip
  (zip64 by Mathias Svensson; `MiniZip64_info.txt`). The local copy compared byte for byte with the pinned
  `zlib-1.3.1.tar.gz` (sha256 `9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23`).
- Format: PKWARE APPNOTE https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT (local headers, data descriptor 4.3.9, zip64 4.3.14-4.3.15,
  traditional encryption 6.1, compression methods 4.4.5; offsets are relative to the start of the zip data, which is why a prepended
  stub is legal and why minizip computes `byte_before_the_zipfile`).
- Info-ZIP UnZip 6.0, https://infozip.sourceforge.net/UnZip.html (`unshrink.c`, `unreduce.c`, `explode.c`, also deflate64 and bzip2):
  the reference for the legacy methods discussed below. (Cited from knowledge of the 6.0 source; the page was not re-fetched in this session.)

## Decision

Port minizip's reader and zlib's inflate whole, add only glue. minizip is the reader NetSurf-class and installer code already links, it covers
zip64, data descriptors, the SFX central-directory offset and traditional encryption, and it is compact; zlib 1.3.1 is the version already pinned for
the SDK. A hand-written reader or a partial inflate would repeat what AGENTS.md rule 3 and the fx-areas method forbid. The upstream files are verbatim
except one three-line removal in `unzip.c` that re-enables the shipped decryption (`sdk/libzip/UPSTREAM.md`: checksums, the change list and the
upstream behaviours the glue works around). The design needs only `malloc/free/memcpy/strlen`, no `FILE`, no system zlib: it can be added to the SDK as
plain `.c` files (host flags used: `-std=gnu17 -Wall -Wextra -Werror -DUSE_FILE32API`; `ioapi.c` references `fopen/ftell/fseek` only to compile its
unused default ioapi, the glue installs its own positional callbacks).

## What the glue adds (`sdk/libzip/ciukizip.[ch]`)

- Sources: memory buffer or caller positional `read(ctx, offset, buf, len)` plus total size (a stub counts in the size).
- Enumeration (name up to 1024 bytes, sizes 64 bit, crc, method, flags, DOS date and decoded fields, attributes, directory, encrypted, safe flag),
  `locate` (case sensitive or not), archive comment, entry count.
- Extraction into a caller buffer: method check, per-entry size limit, per-handle total budget, expansion ratio bound (default 1100; genuine deflate
  cannot exceed about 1032:1, so the default only trips on forged headers, installers may set a tighter value), buffer bound, CRC-32 verified, short
  or damaged stream rejected.
- `ciukizip_safe_name()`: rejects empty, absolute (`/`, `\`), drive letters and any `:`, `..` and components made only of dots (Windows 9x treats `...`
  as a parent), control characters, `* ? " < > |`, DOS device names (CON PRN AUX NUL COM1-9 LPT1-9, with or without extension, trailing spaces ignored),
  names over 1024 bytes and names with an embedded NUL. Unsafe names are refused by default at enumeration, locate and extract.
- Distinct errors: `CIUKIZIP_E_LEGACY_METHOD` (shrink, reduce 1-4, implode: methods 1-6), `CIUKIZIP_E_METHOD` (deflate64 9, bzip2 12, lzma 14, AES 99,
  strong encryption and every other method), `E_ENCRYPTED` (no password), `E_BADPASSWORD`, `E_CRC`, `E_BOMB`, `E_TOOBIG`, `E_LIMIT`, `E_UNSAFE_NAME`,
  `E_FORMAT`, `E_IO`.

## Change list against upstream

One: `unzip.c`, lines 71-73 removed (`#define NOUNCRYPT`). No other upstream file differs from the 1.3.1 tree.

## Limits (documented, not hidden)

- Methods 1-6: not supported, refused with `E_LEGACY_METHOD`. They are what PKZIP 0.9-1.x (shrink, implode) and a few pre-1993 archives used; archives
  produced for Windows 95/98 era installers (PKZIP 2.04g, WinZip, Info-ZIP zip, InstallShield `.z`/CAB are different formats) use stored and deflate.
  Info-ZIP unzip 6.0 does have them (`unshrink.c`, `unreduce.c`, `explode.c`, about 1,000 lines together); porting them whole was judged out of scope
  for XF-6 and is recorded here as an explicit limit. Deflate64 (needs `infback9`), bzip2 and lzma are likewise refused with `E_METHOD`; no installer in the
  Windows 98 corpus audited for XF-6 needs them (not re-audited in this change).
- AES (WinZip) and PKWARE strong encryption are refused; only traditional encryption is read. The ZipCrypto check byte is not verified by minizip, a wrong
  password is reported through the inflate/CRC failure.
- Multi-disk archives and a zip64 end record with extensible data larger than the 64 KiB tail window behind a stub are not handled (they fail with `E_FORMAT`).
- A deflate stream longer than the declared size is truncated at the declared size by minizip (the CRC then fails); the output never exceeds the buffer.
- The read callback is called for every small header field (minizip reads field by field): the caller should cache.
- Name encoding is returned as stored (UTF-8 flag bit 11 is exposed in `flags`; no OEM to UTF-8 conversion).

## Row before/after

| Row | Before | After (host) |
| --- | --- | --- |
| XF-6 ZIP consumers used by installers | missing: no generic reader in the tree | `sdk/libzip`: whole minizip + zlib inflate, bounded API, safe names, limits; 21 host tests, ASan/UBSan clean. Not in the SDK build and not used at runtime yet, so the inventory row stays at the lead's decision until the wiring and the guest check exist. |

## Tests (`tests/host/zip/`, all authored here, no third party bytes)

`nice -n 19 python3 -I tests/host/zip/test_zip.py` builds `ziptool.c` with every `sdk/libzip/*.c` (`-Wall -Wextra -Werror`, so the glue must be
warning-clean), authors fixtures (`zipfixtures.py`: python `zipfile` for conventional archives, a hand-written APPNOTE builder for zip64, stubs, ZipCrypto,
legacy methods, lying headers, hostile names) and cross-checks every extracted byte against the python originals. "Fails on old code" for a new reader means:
without `sdk/libzip` the tool does not build and all 21 tests error out; in addition the work found and fixed two upstream defects through tests
(truncated end record opening as an empty archive: before the guard the prefix fuzz opened 29 of the 582 prefixes of a 581 byte archive, now 1;
zip64 behind an unadjusted stub failing with `E_FORMAT`).

Covered: stored and deflate (empty, text, random, mixed, 1 MiB zeros), unicode names, directories, DOS dates, attributes, archive comment (classic and
zip64), bit 3 streamed archives (python streams), forced local zip64 extras, hand-built zip64 central records and end record, 65 540 entries (zip64 end
record; default 65 536 entry limit refuses it), stubs of 1, 512, 70 001 bytes and one containing fake `PK` signatures, with both offset conventions
(relative and absolute) in classic and zip64 form, python-written archive after a stub, empty archive, comment-only archive, non-zip inputs, truncation,
flipped CRCs and corrupted data, size lies, 14 hostile names and 6 benign ones plus a 51-name `safe_name` table (17 safe, 34 unsafe), ZipCrypto (stored, deflate, bit 3,
empty; no password, right password, wrong password; fixtures also decrypted by python), methods 1, 2, 5, 6, 9, 12, 14, 99 and strong encryption flag,
limits (ratio, entry size, buffer, total budget, forged huge size, entry count, over-long name), locate (case, long names, miss keeps the current entry),
the file-backed callback source with read-failure injection at 18 points, and the fuzz loop over every prefix length and three single-byte flips
(0xff, 0x01, 0x80) of four small archives (plain+comment+encrypted+descriptor 581 bytes, zip64 452, two stubs 292 and 368): 582+453+293+369 prefixes and
1743+1356+876+1104 flips, each opened, enumerated, extracted with and without password and located, no crash, no hang.

Results (host, 2026-11-19): `nice -n 19 python3 -I tests/host/zip/test_zip.py` 21 tests OK in about 3 s;
`ZIP_SANITIZE=1 nice -n 19 python3 -I tests/host/zip/test_zip.py` (`-fsanitize=address,undefined -fno-sanitize-recover=undefined`, leak detection on)
21 tests OK in about 7 s. `clang -std=gnu17 -Wall -Wextra -Werror -pedantic -c sdk/libzip/ciukizip.c` and the same with gcc are clean.

## Still open for the lead

- Add `sdk/libzip` as a family to `sdk/build_sdk.py` (compile with `-DUSE_FILE32API`, check that the newlib sysroot provides the headers `zconf.h`/`gzguts.h` expect,
  notably `unistd.h` through `Z_HAVE_UNISTD_H`, then clang `-Werror -nostdinc`; not tried here).
- Runtime users (installers, staged-package extraction) and a guest check in `fx-area-selftest`; a cached read callback over the disk layer.
- Inventory row XF-6 status change after the two items above.
