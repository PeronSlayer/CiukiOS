# XF-6 runtime ZIP consumers

## Research and implementation basis

The directive requests the ME/XP compressed-folder interaction. Stock Windows 98
did not include it; Plus! 98 added it. Microsoft's historical
[MS02-054](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2002/ms02-054)
describes ZIPs treated as folders on Plus! 98, ME and XP, and documents the
incorrect extraction target vulnerability. CiukiOS therefore uses a read-only
namespace and extracts only into a newly created destination, refusing unsafe
names, links and existing destinations. This is a product choice required by
fx-xf6, not a claim about stock Windows 98.

[Microsoft's extraction instructions](https://support.microsoft.com/en-us/windows/experience/storage-filemanagement/zip-and-unzip-files)
provide the Open / Extract All interaction. Encrypted archives are refused by
this consumer; the underlying library retains its password API.

The format remains the existing whole-reader port, checked against
[PKWARE APPNOTE 6.3.10](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT)
(central attributes, encryption flags, stored/deflate and ZIP64),
[minizip 1.3.1 unzip.c](https://raw.githubusercontent.com/madler/zlib/v1.3.1/contrib/minizip/unzip.c)
and [ioapi.h](https://raw.githubusercontent.com/madler/zlib/v1.3.1/contrib/minizip/ioapi.h).
The [zlib inflate source](https://raw.githubusercontent.com/madler/zlib/v1.3.1/inflate.c)
retains its upstream allocation and CRC behavior; no `Z_SOLO` build is used.
[Info-ZIP UnZip](https://infozip.sourceforge.net/UnZip.html) is the reference for
legacy methods that this port explicitly refuses. No new decompressor is added.

Repository inspection found host ZIP transforms in `scripts/build_games_disk.py`
(`zip_members`, nested original payloads), `scripts/test/dos_titles.py` (`files`,
installer `/MEDIA` staging), `scripts/test/dos_game_extract.py`, and
`scripts/test/win32_fixtures.py` (`disc_image`, BIN/CUE-to-ISO). Build-tool source
unpacking in `build_nsis*.py` is not a guest installer. A guest Files extraction
entry point can stage ZIP installers using the native library; changing the DOS
conformance fixture disk contract or host BIN/CUE media conversion requires lead
integration and cannot be inferred from a ZIP-reader change.

The owner's read-only Windows 98 Resource Kit text, `wrkc02_1.htm` (Setup
Overview, cabinet-file discussion), describes CAB-backed Windows Setup. It does
not establish a generic ZIP installer path. CAB and ZIP remain separate formats.

## Implemented behavior

- `sdk/build_sdk.py` installs `ciukizip.h`, builds `libzip.a` with
  `-DUSE_FILE32API`, records the backend and retained licence, and links the new
  `sdk/tests/zip_smoke.c` in its normal SDK checks. Like `-lfont` and `-lreg`,
  `-lzip` is explicit; the existing wrapper already handles it. The generated
  developer API includes the installed header. Every exposed ZIP constant and
  record field has a literal i686 oracle in `abi_layout_test.c`.
- Files opens `.zip` through its namespace provider, on the existing scan worker.
  The archive and its implicit subdirectories are read-only. Members are never
  executed from the archive. Open on a file explains how to extract it. The ZIP
  background/item context menu offers **Extract All...**; the destination dialog
  accepts the normal Windows drive notation. A worker performs the extraction
  and opens the resulting ordinary folder on success.
- `files --extract-zip <archive> <new-absolute-native-directory>` is a non-GUI
  installer staging consumer. It runs before opening a desktop channel and exits
  nonzero on failure. No archive is auto-executed. It shares the exact extraction
  function tested by the Files UI and synthetic installer corpus.
- Input uses buffered stdio and 64-bit `fseeko`/`ftello`, checked by the target
  compile. Preflight checks all names, methods, attributes and aggregate sizes
  before creating anything. Unix links/special nodes, encrypted entries, unsafe
  paths, Windows trailing-dot/space aliases, duplicate case-insensitive names and
  file/directory conflicts are refused. ZIP64 stored/deflated entries use the
  existing reader. Default library limits are retained: 65,536 entries, 256 MiB
  per member, 1 GiB aggregate and expansion ratio 1100. No memory policy changes.
- Extraction requires a fresh destination and exclusive file creation; existing
  destinations are left untouched. CRC verification precedes publication of each
  file. Short writes are retried; read/decode/write/sync/close errors trigger
  reverse-order cleanup of this operation's created objects. Cleanup is best
  effort if the output filesystem itself is no longer writable. Archive file
  metadata is not applied. There is no new panic path.
- Error copy and the new interactions have English message IDs and Italian
  translations. `files-zip-goldens.json` pins nine states in each language
  (folder, subfolder, extraction menu/dialog/result, read-only prompt, encrypted,
  invalid and unsafe errors). Incremental/full redraw equivalence is asserted.

The consumer buffers one uncompressed member at a time, as required by the
existing bounded library API; allocation failure is recoverable. This is not a
streaming extraction API or an overwrite/merge wizard. Cancellation while a
member is being decoded and persistent power-loss recovery are not implemented.

Verification and remaining integration evidence are recorded in
`build/codex/xf6-report.md`.
