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

## Round 2 (fx-winunits2, 2026-12-01, lead)

Found during the upd12z integration: the copy, move and extract progress dialogs printed sizes as raw byte counts
("Bytes: 314572800 of 1073741824"), against the owner's rule. Audit of the class (every user-visible size printed
with `%llu`/`%u`/`%zu bytes` in `apps/` and the NetSurf port) and the decision per kind:

- **Progress and status text** shows sizes as StrFormatByteSize does (`ciuki_format_size_as` with the translated
  "%llu bytes"): Files copy/move/count progress (`apps/files/transfer_ui.h`, shared with the desktop's folder
  host), the Extract All progress, the rate ("Rate: 1.25 MB/s"), the NetSurf download dialog ("(1.25 MB of 4.50 MB
  copied)", as Internet Explorer's download box), Disk Cleanup's progress and summary, Quick View's partial-preview
  note, Log Viewer's status line, the desktop's game-data line.
- **Exact byte counts** stay where Windows prints them, grouped with the locale's separator (Regional Settings in
  the guest, `sdk/libciuki/locale.c`): Properties "1.30 KB (1,340 bytes)", "Allocated bytes", the drive General
  page "2,146,467,840 bytes   1.99 GB" (the right column is StrFormatByteSize, not always megabytes: 100 KB read
  "0 MB" before), Format results (capacity and allocation unit), Backup's processed bytes.
- **Not changed:** technical fields (scanline pitch, image and section sizes, clipboard format sizes, driver
  details, serial transfer counters), terminal and SSH commands (DOS-style output), WordPad's object size (already
  KB as WordPad prints it), small fixed limits.

Sources: Microsoft StrFormatByteSizeW (above); Windows 98 FORMAT results as printed by Windows 98
(<https://thestarman.pcministry.com/asm/mbr/FORMAT98.htm>: "836,452,352 bytes total disk space", "4,096 bytes in
each allocation unit") and Microsoft KB 245436 (allocation unit in bytes,
<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/245/436.HTM>); the Internet Explorer download box
of the period ("Estimated time left: 2 minutes - 2.57MB copied",
<https://discmaster.textfiles.com/file/23861/010307_0816.iso/HSCREEN/006JUL98.HTM>).

Two corrections of the shared formatter in the same round:

- **Unit change at 1000.** The formatter kept a unit up to 1023 of it ("1016 MB", "1000 KB"). Shlwapi's table changes
  unit at 1000 (Wine 10.0 `dlls/shlwapi/string.c`, `bfFormats`: KB below 1,024,000 bytes, MB below 1000 MB, ...,
  truncating), so 1,024,000 bytes is "0.97 MB" and 1016 MB is "0.99 GB". `test_winunits` now checks Microsoft's five
  examples (532, 1340, 23506, 2400016, 2400000000) and the two boundary values.
- **Decimal separator of the user.** StrFormatByteSize uses the user's Regional Settings whatever the program's C
  library locale. Only Files opted into the user's formats (`setlocale(LC_ALL, "")`); the desktop, Control Panel,
  Disk Management, the accessories, NetSurf and the terminal printed "1.25 MB" in Italian. A program cannot simply
  opt in (its own `printf`/`strtod` of decimals would change), so libciuki gives the formatter the user's decimal
  separator: `__ciuki_user_decimal_point()` (`sdk/libciuki/locale.c`) returns the opted-in separator, else the
  session's regional settings read once (machine defaults, then the user's own values, as `setlocale` reads them).
  Host builds keep `localeconv()`.

Tests: the frames of the touched dialogs re-pinned after visual review (English and Italian); the drive-row
expectations of `files_properties_test.c` (C locale on the host: no separator); `test_winunits`; `l10n.py check`.

## Round 3 (2026-12-01, lead): sites found by the Italian frame review

The review of the Italian Control Panel and Printers frames found more quantities printed without the user's formats:

| Site | Before | Now |
| --- | --- | --- |
| Printers queue, Size column (`apps/printers/main.c`) | bytes ("4096"); Status "Paused (0/4096)" | StrFormatByteSize ("4,00 KB"), "sent/total" while a job is sent, as the Windows print queue; Status is the state only |
| MIDI SoundFonts list, size (`apps/control/midisf.inc`) | own rounding "%u.%u MB" | StrFormatByteSize |
| Accessibility FilterKeys delays (`apps/control/access.inc`) | "1.0 s" | user's decimal separator ("1,0 s") |
| Sound Recorder position and file details (`apps/accessories/recorder.c`) | "0.00 / 2.50 s", "2.500 seconds" | user's decimal separator |
| Page Setup lengths (`apps/libprint/dialog.c`) | "12.7" | user's decimal separator; the parser already reads "." and "," |

The separator comes from `CIUKI_SIZEFMT_DECIMAL()` (`ciuki/sizefmt.h`): `__ciuki_user_decimal_point()` on CiukiOS,
`localeconv()` in host builds. Kept: Glide gamma values, refresh rates, IP addresses and version numbers (technical
values, written as Windows writes them).
