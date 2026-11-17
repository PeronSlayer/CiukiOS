# fx-winunits — sizes shown as Windows does: KB, MB, GB (never KiB/MiB/GiB in the UI)

Owner 2026-11-17 11:12: "le unità di misura non devono essere in MiB ma in MB come in Windows".

Windows 98/ME/XP show sizes with the labels bytes / KB / MB / GB / TB on a binary base (1 KB = 1024 bytes), formatted
by Shell `StrFormatByteSize` / `StrFormatKBSize` (research and cite: Microsoft docs for StrFormatByteSizeA/W and
StrFormatKBSize, Windows 98 Explorer status bar, Properties dialogs, Disk Management/FDISK, System Properties
"128,0 MB RAM"). In Italian Windows the decimal separator follows the locale (comma).

Required:
1. Every user-visible size in CiukiOS (all apps under apps/, SDK libraries that format sizes, Setup, Disk Management,
   Files/Properties, Control Panel incl. System/Performance/Display/Internet, Task Manager, Music, Recorder, Quick View,
   WordPad, CiukNote, terminal/DOS tools output such as DIR/CHKDSK/MEM/ScanDisk screens, loader and boot ScanDisk text,
   setting-search index, l10n catalogs it.po) uses KB/MB/GB/TB, never KiB/MiB/GiB/TiB. Where a value is printed raw in
   KiB with a large number, use the Windows formatter style (largest sensible unit, 3 significant digits) through one
   shared helper in the SDK, locale-aware decimal separator; keep input fields that take sizes labelled "KB"/"MB".
2. Do not change kernel/diagnostic log records, ABI names, code comments or docs (they are not UI); do not change
   numeric semantics (still 1024-based).
3. Update the l10n catalogs (English source + Italian), the bilingual setting-search index, and re-record any golden
   frame that changes ONLY because of the unit text (look at each before/after image; list them in the report).
4. Host suites for every touched app + `scripts/l10n.py check`; a guard test that fails if a UI string (marked _() or
   catalog) contains KiB/MiB/GiB/TiB. No QEMU, no image builds, no commits. Report: build/codex/fx-winunits-report.md.
