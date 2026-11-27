# Native document round trips

## Sources and decisions

The original reopen error occurs before format detection. WordPad's
`load_file()` and its command-line worker request `WP_FILE_MAX + 1`
(16 MiB + 1) through `cn_native_fs()->load()`. That loader requests the
remaining capacity from `read()`. The original libc wrapper forwards it
unchanged; `src/kernel/proc/syscalls_file.c` rejects requests above
`CIUKI_IO_MAX` (1 MiB), even for an empty file. CiukNote and CiukIDE share
that loader. Mail and newlib's direct stdio transfers also cross this limit.

Keep the kernel ABI and memory limits. Bound libc's `read`, `write`, `pread`
and `pwrite` requests to the existing limit and return a permitted short
transfer. Do not loop in libc: retain interruption/nonblocking semantics and
positioned offsets. The actual application loops and upstream newlib
[`fread`](https://raw.githubusercontent.com/mirror/newlib-cygwin/master/newlib/libc/stdio/fread.c)
and [`__sfvwrite_r`](https://raw.githubusercontent.com/mirror/newlib-cygwin/master/newlib/libc/stdio/fvwrite.c)
complete short transfers. The Open Group's
[read](https://pubs.opengroup.org/onlinepubs/9799919799/functions/read.html) and
[write](https://pubs.opengroup.org/onlinepubs/9799919799/functions/write.html)
URLs returned HTTP 403 to automated retrieval; no claim is made to have
retrieved their complete text in this run.

A second shared defect is publication of an updated file. The native
`fat_rename()` called by `vfs_rename()` refuses an existing destination with
EEXIST. Host [POSIX rename](https://man7.org/linux/man-pages/man2/rename.2.html)
replaces it, hiding this failure in ordinary host filesystem tests. Share the
existing accessory backup/publication/rollback implementation with CiukNote
(and therefore WordPad/CiukIDE), Paint and Mail. This preserves complete
old bytes on recoverable failure without changing kernel semantics. Two
renames are not an atomic namespace replacement and this helper is not a
power-loss journal. A failed rollback retains a sibling backup. Regression
adapters refuse all rename replacements, and inject failed publication.

The editor resolver also refused absolute Windows names such as
`E:\Documents\Lettera città.rtf` with EINVAL. Reuse the accessory's existing
native path conversion in `cn_resolve()`: C maps to `/`, other drives to
`/mnt/<letter>`, with `..` bounded by that drive root. Bare invalid colons,
unsupported UNC names and drive-relative names still fail. Microsoft
[path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
distinguishes absolute drive paths from drive-relative names. The mapping
is CiukiOS's existing convention, not a Windows filesystem emulation.

## Document formats

- Microsoft [RTF 1.5, GC0165](https://www.biblioscape.com/rtf15_spec.htm):
  Windows-1252 hexadecimal escapes, signed UTF-16 `\uN` and scoped `\ucN`,
  paragraph terminators, pictures, objects and document page properties.
  Preserve page geometry with the standard paper/margin/orientation controls.
- Microsoft [Word 6 binary specification, maintained by wv2](https://raw.githubusercontent.com/KDE/calligra/master/filters/words/msword-odf/wv2/src/generator/generator_wword6.htm):
  FIB, CHPX/PAPX, bin tables, pictures, Plcfsed/SED and SEPX. The Word 6
  section properties use SPRMs 162 and 164–169. The single-section model
  preserves the first section; this work does not add multisection layout.
- Microsoft [Windows 3.1 SDK, Programmer's Reference volume 4, chapter 8](https://bitsavers.trailing-edge.com/pdf/microsoft/windows_3.1/Microsoft_Windows_3.1_SDK_1992/PC30211-0492_Programmers_Reference_Volume_4_199204.pdf):
  Write headers, 128-byte pages, FODs and section properties. Indexed chapter
  text and its [HTML reproduction](https://www.moon-soft.com/program/FORMAT/windows/wri.htm)
  were consulted: custom properties require SEP plus SETB, with two SEDs
  (the second a dummy with fcSep=-1). Emit cch=16 for the documented page
  fields and retain defaults beyond cch on import. Full PDF retrieval hit
  the browser size limit; the HTML endpoint returned 403 when opened
  directly. [AbiWord's upstream importer](https://raw.githubusercontent.com/AbiWord/abiword/master/plugins/mswrite/xp/ie_imp_MSWrite.cpp)
  independently confirms offsets and property defaults. The older msxnet
  endpoint was unavailable.
- Microsoft [Unicode BOM guidance](https://learn.microsoft.com/en-us/windows/win32/intl/using-byte-order-marks)
  and [Microsoft CP850 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP850.TXT):
  Unicode Text saves UTF-16LE with a BOM; automatic Open also accepts BE
  and surrogate pairs. Existing Text remains UTF-8/ANSI autodetection. DOS
  text uses CP850 selected explicitly in Open, because an untagged byte
  stream cannot distinguish CP850 from Windows-1252. Unrepresentable DOS
  characters cause a descriptive refusal before replacing the target.
- Microsoft [MS-OLEDS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-oleds/85583d21-c1cf-4afe-a35f-d6701c5fbb6f):
  retained object bytes and ANSI link names. Decode all Windows-1252
  characters in those names, including typographic quotes.

WordPad's Open/Save As offers RTF, Word 6, Write, Text, Unicode Text and
MS-DOS Text alongside its automatic extension filter. Rich Text keeps
picture/object bytes; legacy format restrictions are reported before
publication. Text formats deliberately omit formatting/pictures after the
existing warning. Saved files larger than the reader's limit are refused.
Both command-line and interactive errors identify the file and a reason,
translated in the Italian catalog. Long paths retain their beginning and
final filename while leaving room for the reason.

## Other native stores

Paint's [BMP](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage),
[PNG](https://www.w3.org/TR/png/),
[GIF](https://www.w3.org/Graphics/GIF/spec-gif89a.txt) and JPEG paths are
exercised through the production codecs. BMP8/BMP24/PNG/GIF are compared
exactly for representable input; JPEG uses a pixel error bound. PCX is not
offered by this branch. Recorder uses the production
[RIFF/WAV](https://learn.microsoft.com/en-us/windows/win32/xaudio2/resource-interchange-file-format--riff-)
reader/writer, with exact PCM equality and the supported lossy encodings.
Registry export/import uses the project's UTF-8 registry dialect, not a
claim of compatibility with all Microsoft .reg encodings.

Control Panel exports certificates and Accessibility Wizard .acw files.
Certificate export/reimport compares DER bytes and identity; existing
accessibility tests cover the UI export, parser and confirmed reapplication.
The read-only Windows 98 Resource Kit `wrkapph_4.htm` explicitly describes
saving accessibility settings for another computer; `wrkappd_3.htm` lists
Paint and WordPad as accessories. No private media is copied.

Calculator has no persisted memory/settings path. Character Map's output is
its UTF-8 clipboard, covered by the existing Italian accented-letter test.
Files and Briefcase preserve document bytes; the tests close/reopen the
Briefcase catalogue and decode its saved member. Mail messages and flags
are persisted; a 2 MiB Drafts message is compared byte-for-byte, with
repeated flag updates under non-replacing rename semantics. There is no
Telegram source or download implementation in this worktree's app/SDK
inventory; association testing for a separate Telegram client needs that
client from the lead.

Exact commands, outcomes and verification limits are recorded in
`build/codex/fx-roundtrip-report.md`. Host scratch C/E directories are
filesystem fixtures, not mounted FAT volumes or hardware evidence.
