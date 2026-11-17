# fx-winunits: sizes shown as Windows does (KB, MB, GB, TB)

Owner request 2026-11-17: sizes must read KB/MB as in Windows, not KiB/MiB.

## Sources

- Microsoft, StrFormatByteSizeW (shlwapi): <https://learn.microsoft.com/en-us/windows/win32/api/shlwapi/nf-shlwapi-strformatbytesizew>.
  Labels bytes/KB/MB/GB, three significant digits, truncated; examples 532 -> "532 bytes", 1340 -> "1.30 KB",
  23506 -> "22.9 KB", 2400016 -> "2.28 MB", 2400000000 -> "2.23 GB". The page notes that only Windows 10 moved
  to base 10; Windows 95/98/ME/XP, the model for CiukiOS, use 1 KB = 1024 bytes.
- StrFormatKBSize (same header): values given in KB, same labels. The decimal separator follows the locale
  (comma in Italian Windows).

## Decision

- One shared formatter, header-only: `sdk/sysroot-overlay/include/ciuki/sizefmt.h`
  (`ciuki_format_size`, `ciuki_format_size_as` with the translated "%llu bytes" format, `ciuki_format_size_kb`).
  Uses `localeconv()->decimal_point`; apps include it by relative path so host tests and the SDK build share it.
  `files_size_text` (Files, Properties, status bar) now calls it; its output is unchanged.
- Values of unbounded size (video memory, RAM in the device summary, resident memory of the low-memory notice,
  Disk Management list and disk titles) go through the helper; their msgids take `%s`.
- Fixed limits and input-field labels are plain KB/MB/GB text (Size (MB), Minimum (KB), find size in KB, limits
  in dialogs); numeric semantics are unchanged (still 1024-based).
- Catalogs (apps/*/po/it.po, sdk/netsurf/po/it.po), the bilingual setting-search index and the NetSurf message
  supplements follow. NetSurf upstream says KiB/MiB/GiB in its Messages: `UNIT_KEYS` in `sdk/netsurf/build.py`
  makes the supplement replace those lines.
- Not changed: kernel/diagnostic logs, ABI names, code comments, docs, the old floppy-line sources in src/com.

## Tests

`tests/host/test_winunits.py`: no KiB/MiB/GiB/TiB in any string literal of apps/ and sdk/, in any catalog, and
the NetSurf labels; the formatter is compiled and checked against the Microsoft table.
