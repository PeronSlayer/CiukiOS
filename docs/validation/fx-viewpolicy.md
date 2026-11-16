# Native layout view enumeration policy

Research checked on 2026-11-16 before implementation. The binding policy is
`docs/directives/fx-viewpolicy.md`; these sources describe the underlying APIs,
not CiukiOS's synthetic view classes:

- [Microsoft FindFirstFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea)
  specifies retained searches of long and short names. Preserve name matching,
  attributes, aliases and search state while filtering data aliases.
- [Microsoft MS-DOS Encyclopedia, INT 21h 4Eh/4Fh](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/#interrupt-21h-33-function-4eh-78)
  specifies DTA-based continuation and directory/hidden/system attribute masks.
  Machine compatibility views must participate in these searches.
- [Microsoft hard links and junctions](https://learn.microsoft.com/en-us/windows/win32/fileio/hard-links-and-junctions)
  describes NTFS links. CiukiOS's FAT namespace views are a project facility;
  preserve target contents by retaining existing native link annotations and
  refusing recursive descent through aliases.
- Windows 98 Resource Kit, read in place at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc10_7.htm`, lines 57–96,
  describes case-insensitive access and generated 8.3 aliases. `wrkc07_3.htm`,
  lines 23–43, identifies personal Desktop, application data and Start Menu
  folders. No Resource Kit material is copied into the repository.

The previous VFS wildcard guard drops every DOS view. Win32 instead lists
every view. Native recursive consumers already skip `CIUKI_DIRENT_VIEW` and
`CIUKI_FILE_INFO_NAMESPACE_VIEW` (Files, Recycle Bin, Find, backup, uninstall,
and SCP). Keep those annotations for both classes so a native volume walk
cannot visit machine data twice either.

Every folder record declares `view_kind`: `machine` for machine compatibility
trees, `data` for user/shared trees and other links. Generated physical-target
prefix rules classify marker additions (including bundled program entries),
with the most specific folder winning and unknown targets defaulting to data.
Session and user views are always data links. Pinned `/System` loader targets
use SYSTEM's classification. This is enumeration policy, never authority.

Native root listings include the visible machine compatibility roots with
`CIUKI_DIRENT_VIEW`, using the same root shadow rules as VFS searches.
DOS and Win32 wildcard searches omit data views; exact-name lookup remains
available. Physical placeholders covered by a session data view must also be
filtered, otherwise `Windows/TEMP` could redirect a recursive walk into a
profile. Native listings retain link flags, and Files displays view folders
with the shortcut type and overlay. Existing recursive callers keep skipping
all aliases, including machine aliases.

The CP850 IFS matcher temporarily scans `*` and then filters OEM names. VFS
retains the original leaf's wildcard policy separately, including on the first
result; an exact data-alias request must not become a wildcard request during
this scan. Existing callers use the unchanged `vfs_find_first` wrapper.

This decision supersedes the blanket DOS wildcard exclusion in
`fx-revfix-layout.md` and the unconditional data-view listings in
`fx-layoutfind.md`. Verification commands and results belong to
`build/codex/fx-viewpolicy-report.md`; no image or guest validation is claimed.
