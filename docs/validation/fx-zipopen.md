# fx-zipopen implementation basis

Research checked before implementation:

- [PKWARE APPNOTE](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT),
  sections 4.4.8–9, 4.4.21–24 and 4.5.3 define ZIP32 fields and ZIP64
  replacements. Neither expanded byte totals nor compression ratios are format
  limits. The existing minizip reader already supports ZIP64.
- [Upstream minizip 1.3.1](https://raw.githubusercontent.com/madler/zlib/v1.3.1/contrib/minizip/unzip.c)
  exposes incremental `unzReadCurrentFile` and checks CRC at close. Use that
  reader with bounded chunks; retain an independent incremental plaintext CRC
  for traditional encrypted entries, as the existing buffer API does.
- [Microsoft file types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types)
  and [verbs](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs)
  describe HKCR extension-to-ProgID registration and quoted verb commands.
  The owner's Windows 98 Resource Kit, `wrkc25_3.htm`, “Associating File Types
  with Applications,” confirms installer registration and changing the Open
  action. Desktop and Run already share `fm_launch_resolve_ex`; Start Documents
  reaches `files_open_document`, whose ZIP shortcut currently bypasses it.
- [Microsoft MS02-054](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2002/ms02-054)
  identifies Compressed Folders in Plus! 98/ME/XP and an extraction target
  vulnerability. Preserve traversal, link, alias and destination checks.

Decision required by fx-zipopen: remove implicit library entry-count, expanded
size and ratio budgets. Zero-initialized limits mean no caller-imposed budget;
explicit nonzero caller budgets remain available. Name/path safety and actual
integer/allocation bounds remain. Files lists metadata only and streams output
to its VFS. Output errors retain their actual errno and roll back created
objects. Register `.zip` as `CompressedFolder` only through the registry's
existing one-time component installation mechanism, preserving installer
overrides. Built-in opening is an explicit `zip:` namespace command; ordinary opening always
resolves the registered default verb.


Implementation details and validation scope:

- The listing allocates member/name metadata from central-directory entry count,
  with checked multiplication and recoverable ENOMEM for unrepresentable arrays.
  It does not sum expanded lengths or convert them to `size_t`.
- `ciukizip_extract_stream` shares the buffer API's checks and uses 64-bit byte
  counts, a 64 KiB heap buffer and incremental CRC. The original buffer API still
  checks its caller's actual buffer capacity. Nonzero explicit library budgets
  are opt-in API policy, never used by Files; zero/NULL no longer enables caps.
- Extraction streams into exclusively created files in a new destination. A
  decode/CRC/write/sync/close failure removes all created output in reverse order;
  CRC is checked after streaming, so the destination is partial until success.
  ENOSPC, ENOMEM and filesystem EFBIG remain recoverable errors.
- `.zip` defaults to `CompressedFolder`, whose Open command is
  `"/Programs/files" "zip:%1|"`. The one-time component table also reaches an old
  hive and preserves existing values. Ordinary Files item/document opening no
  longer special-cases ZIP. Explicit context-menu and Open With choices still
  enter the ZIP namespace; “Always use” selects the CompressedFolder class.
- Desktop shortcuts and Run use the existing shared resolver; Start Documents
  uses `files --open=...` and `files_open_document`, which now uses that resolver
  through the normal shell-open path. No separate ZIP rule remains in those
  entry points. The default verb is read from the class, falling back to Open as
  the existing resolver already did.
- Regression fixtures stream 1,073,741,828 zero bytes into about 1 MiB of
  compressed input, then discard/count/validate extracted chunks. No expanded
  fixture is stored on disk. Tests also retain path safety and rollback checks,
  exercise ZIP64 metadata beyond `SIZE_MAX` on i686, and register WinRAR's HKCR
  layout and an alternate default verb through the real registry server.

The verification table and exact outside-sandbox reruns are in
`build/codex/zipopen-report.md`. The changes supersede the size-policy and
whole-member-buffer descriptions in `fx-xf6.md`; upstream source is unchanged.

The ordinary association path records ZIP opening in navigation history, exposing
an existing navigation persistence mismatch: `fm_folder_view` accepts `zip:`
locations, but `nav_string` rejects them when saving. Permit the same ZIP
namespace syntax in saved folder/address records and cover its round trip.
This removes the misleading saved-view error while opening a valid ZIP folder.

The ZIP UI regression has 11 reviewed frames in each language, including the
explicit context action after a WinRAR takeover and the selected Compressed
Folders row in Open With. Existing folder, subfolder, extract dialog/result,
read-only and refusal states retain full/incremental redraw equivalence.
The committed pins use the real registry metadata and omit the corrected
saved-navigation warning. Review PNGs are temporary; the pins retain evidence.
