# fx-gap61 group G6: formats XF-1..XF-6

Host evidence only (no QEMU, no image, no hardware, no Windows 98 differential
run). Per-row detail for XF-3/XF-4 and XF-6 is in
[fx-gap61-formats-xf3-xf4](fx-gap61-formats-xf3-xf4.md) and
[fx-gap61-formats-xf6](fx-gap61-formats-xf6.md); XF-1, XF-2 and XF-5 are below.

## Per-row table

| Row | Before | After | Status |
| --- | --- | --- | --- |
| XF-1 COREHEADER and RLE BMP input | The inventory said "no COREHEADER or RLE decoder": stale. `apps/libdeskui/dibparse.h` and the GDI input API already decoded CORE and RLE4/RLE8 (covered by `engine_test`). The real gap was the file/resource path: `LoadImage(LR_LOADFROMFILE)` required `n > 54` (a 1x1 CORE 24-bit file is 30 bytes), ignored `bfOffBits`, and `dib_to_bitmap` refused RLE. | `sdk/win32/user32/bmpfile.h` frames the file as Wine 10.0 `cursoricon.c` does (pixels at `bfOffBits` when set), admits RLE4/RLE8 (stream length is `biSizeImage`, or the data after the pixel offset when an encoder left it zero, patched into a private copy for GDI). | done (host) |
| XF-2 Extended ICO/CUR DIB layouts | Native iconx rejected every `biCompression != 0` (no BI_BITFIELDS 16/32-bit, no alpha mask, 16-bit always 5-5-5); USER `from_bits` ignored the 32-bit alpha channel and rejected PNG images (its PNG hook was not installed). | iconx: BI_BITFIELDS with masks after a 40-byte header or inside V3/V4/V5 (alpha mask from V3), arbitrary channel masks at 16/32 bpp. USER: 32-bit alpha DIBs (XP rule or alpha mask) replace the AND mask, PNG-compressed RT_ICON/RT_CURSOR images and PNG hotspots decode through `sdk/win32/user32/iconpng.c` (stb_image 2.30 PNG, same file the native shell uses, with USER's allocator) in `from_bits`, group extraction, cursor files and executable icons. | done (host) |
| XF-3 SMF type 2 | formats 0/1 only | see xf3-xf4 fragment | done (host) |
| XF-4 AVI layouts | bounded tables and layout restrictions | see xf3-xf4 fragment | done (host) |
| XF-5 .reg / hive interchange | native grammar only; `REG IMPORT` of a Windows file failed with EINVAL | REGEDIT4 and Version 5.00 text, Windows 9x CREG hive, in libreg (`reg_import` detects by content, `reg_export_as`, `reg_import_creg`, `reg_file_kind`) and regedit (file-type filters, hive merges at the selected key) | partial |
| XF-6 ZIP reader | none | `sdk/libzip` (zlib 1.3.1 inflate + minizip unzip, unmodified apart from one line group) | partial |

## Sources

- XF-1: Microsoft [bitmap header types](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-header-types), [bitmap compression](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-compression); Wine 10.0 `dlls/user32/cursoricon.c` `load_image` (bits at `bfOffBits - 14` when non-zero, otherwise after header and colour table). Pillow 13.0 `BmpImagePlugin` as the independent decoder of the authored files.
- XF-2: [BITMAPV4HEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapv4header), [BITMAPV5HEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapv5header); Wine 10.0 `dlls/user32/cursoricon.c` (icon decoder, PNG icon entries); stb_image 2.30 PNG (already vendored, `third_party/stb`). Vista PNG icons are post-Win98 and are accepted as an extension, as Wine does.
- XF-5: Microsoft KB310516 (.reg file syntax), Windows 98 Resource Kit REGEDIT chapter (`build/rskt`, `wrkc31_2.htm`), Wine 10.0 `programs/regedit/regproc.c` (escapes, `hex(N)`, continuation, `[-key]`, `"name"=-`, UTF-16LE with BOM), libyal libcreg "[Windows 9x Registry File (CREG) format](https://github.com/libyal/libcreg/blob/main/documentation/Windows%209x%20Registry%20File%20(CREG)%20format.asciidoc)".

## XF-5 decisions

- Native types are string, int32, bool, binary. `REG_SZ` maps to string (UTF-8; ANSI Windows-1252 for REGEDIT4, UTF-16LE for 5.00), `REG_DWORD` to int32, every other type (`REG_EXPAND_SZ`, `REG_MULTI_SZ`, QWORD, resource lists) is kept as binary bytes and exports as `hex:` (the type tag is lost; Windows 9x itself only has string, binary and DWORD). A native bool exports as a DWORD.
- Windows keys keep their `HKEY_*` first component below the open root (`System\HKEY_LOCAL_MACHINE\Software\X`), so an imported file round-trips exactly. A native key without such a component exports under `HKEY_LOCAL_MACHINE\SOFTWARE\CiukiOS\<native path>` and import recognises and strips that prefix. The unnamed (default) value is the native empty name.
- REGEDIT4 export converts to Windows-1252 and writes `?` for characters it lacks; strings with control characters travel as `hex(1)`; hex lines wrap at 80 columns with `\`.
- CREG import merges the hive root at the chosen key (root key for `reg_import`); CREG export writes a branch as the hive root, entries 8-byte aligned, 64 KiB RGDB blocks, hashes per the spec. Only types 1, 3 and 4 are written (others: ENOTSUP). Unknown header fields are written as zero. **A real Windows 98 load of the file is not verified.**
- Native limits stay in force and an import beyond them is refused whole (E2BIG/EINVAL; 1024 keys, 4096 values, 4096 data bytes, 64-character names, depth 16, 256 KiB native text, 4 MiB Windows file): a complete System.dat does not fit the native registry, a game's keys do. Import is one root transaction; after a failed import the in-memory tree is dropped so the next access reloads the committed disk state.
- `[-key]` and `"name"=-` are honoured; deleting the root is EACCES.
- The implementation lives in `sdk/libreg/winreg.inc`, included by `registry.c` with static linkage, so every libreg instance (including the desktop's private master copy, whose rename list gained the three new entry points) stays self-contained and no existing link line changes.
- Not done: the Win32 `RegLoadKey`/`RegSaveKey`/`RegReplaceKey`/`RegRestoreKey` over the w32srv registry (needs a protocol opcode and the w32srv typed tree as source/target; the parser/emitter pair is reusable), and `REG EXPORT` in Terminal for Windows formats (regedit has them).

## Tests and results

| Test | Command | Result |
| --- | --- | --- |
| XF-1 | `nice -n 19 python3 -m unittest tests.host.win32.formats.test_xf1_bmp` | 5 tests OK (Pillow cross-check of 11 authored files, literal-pixel oracle, zero `biSizeImage`, `bfOffBits` gap, 4 malformed files, every truncation) |
| XF-2 | `nice -n 19 python3 -m unittest tests.host.win32.formats.test_xf2_icons` | 6 tests OK (iconx layouts, half alpha, PNG scale-down, malformed, truncation, USER alpha/PNG under ASan+UBSan) |
| XF-2 regressions | `tests.host.desktop.test_file_icons` | 20 tests OK, 1 skipped (`test_freestanding_core` also checks that iconx stays libc/64-bit-division free) |
| XF-2 USER | `tests.host.win32.user32.test_user32` | 6 tests OK (production USER including `dialog.c`/`icons.c`/`iconpng.c`, `test_rectangular_icon_parser` relinked with iconx and iconpng) |
| XF-5 | `nice -n 19 python3 -m unittest tests.host.win32.formats.test_xf5_registry` | 12 tests OK under ASan+UBSan (REGEDIT4/5 import, deletions, atomic failures, truncation sweeps, CREG at root/key/one block, independent python readers of the exports, text and CREG round trips, large hive in several blocks) |
| libreg | `tests.host.test_registry`, `tests.host.test_registry_rollback`, `tests.host.desktop.test_regedit` | OK |
| XF-3/XF-4 | `tests.host.win32.media.test_media` (17), `tests.host.win32.codecs.test_codecs` (40) | OK (see fragment) |
| XF-6 | `python3 -I tests/host/zip/test_zip.py` (also `ZIP_SANITIZE=1`) | 21 tests OK |

"Fails on the old code": XF-2 iconx fixtures were run against `git show HEAD:apps/libdeskui/iconx.c` (all five BI_BITFIELDS layouts and the bitfield ICO reject with -2; the PNG fixtures decoded already natively); the USER test fails to compile or assert on the old `icons.c` (no PNG/alpha path). XF-1: the old `bitmap_file` guard `n > 54` rejects the 30-byte CORE file and RLE is refused by `dib_to_bitmap`; `bmpfile.h` is new, so its test cannot run on the old tree. XF-5: `reg_export_as`, `reg_import_creg` and Windows detection did not exist.

## Left for QEMU or hardware evidence

See the report: `LoadImage` of a RLE .bmp and a PNG icon in the guest, regedit import of a .reg and a CREG file and export in the four formats, MIDI type 2 output, AVI playback of the new layouts.

## fx-rtfm round 3 (2026-11-22): XF-5 from the command line

Registry Editor now takes the Windows 98 command line without opening its window (`apps/regedit/cmdline.c`):
`REGEDIT [/S] file...` merges files (the root is the one their sections name: native `[Root\...]`, or the
`HKEY_LOCAL_MACHINE\SOFTWARE\CiukiOS\<Root>\` prefix of a CiukiOS export; other Windows keys go to System; two roots in
one file are refused), `REGEDIT [/S] /E file regpath` exports a branch as REGEDIT4, `REGEDIT [/S] /D regpath` deletes a
key. `/C` is refused (it would replace the whole registry), `/L:` and `/R:` are accepted and ignored, `/E` needs a
regpath (an import is one root's transaction, so a whole-registry file could not be imported back), and without `/S`
the messages go to standard output instead of message boxes. Host test: `tests.host.desktop.test_regedit`
(`cmdline_tests`); runtime check: the area self-test's `xf.reg_cmdline` (`docs/design/area-selftest.md` section 10).

## fx-rtfm round 4 (2026-11-22): .reg files merge from Files, with the Windows confirmation

- Association: the Win32 registry's `RegFile` component (`apps/w32srv/defaults.c`, installed once on a new or an
  existing hive, a user's own association kept) registers `.reg` = `regfile` ("Registration Entries"), default verb
  `open` displayed `Mer&ge` running `"/Programs/regedit" "%1"`, and `edit` running Notepad. Windows 98 Resource Kit
  ch. 31 (`build/rskt/wrkc31_3.htm`): "You can also just double-click a filename.reg file. The extension is associated
  with Regedit"; the key layout follows ReactOS `boot/bootdata/hivecls.inf` (`.reg`, `regfile`, `shell\open` =
  MERGE, `shell\edit`). Files shows the item popup's default item of such a file as `Mer&ge` (Italian `&Unisci`).
- Registry Editor without `/S`, inside a desktop session: before each file "Are you sure you want to add the
  information in <file> to the registry?" (Yes/No; No leaves the file alone and is not a failure), then "Information
  in <file> has been successfully entered into the registry." or the error, each in a message box that is the
  program's only window (libdeskui `du_message_window`, the MessageBox(NULL) model). The texts and the path as given
  are Microsoft KB 310516's (<https://support.microsoft.com/kb/310516>). With `/S` nothing is shown (failures still
  reach standard error); without a desktop on the channel (a console) nothing is asked and the messages go to standard
  output and error, as before (and as Wine's regedit, which never asks).
- Host tests: `tests.host.desktop.test_regedit` (`box_tests`: confirmation No/Yes, completion and error boxes, two
  files, `/S`, console fallback, the box laid out as the whole client area), `tests.host.win32.test_registry`
  (`regfile_component`), `tests.host.desktop.test_file_operations` (the association, and the Files popup's `Mer&ge`
  item launching the Registry Editor). Not run on a desktop yet: the message-box window itself (glue) is target code.
