# nlclass2: native layout classes after the tdfx/mach64/nouveau, shutdown and WAB merges

Sources: scripts/native_layout_inventory.py (rules and fingerprint gate),
config/native-layout-folders.json (folder IDs), the native-layout design
documents it names, and the method of docs/validation/kredfix.md.

## Defect

The manifest keys each hit by (path, sha256 of line text and tags). The merges
of the night added 406 hits with no entry and edited 27 recorded lines, so
`--check-classes` failed (406 unclassified, 27 stale).

## Decision

Stale fingerprints (edited or removed lines) were dropped; recorded line
numbers of retained fingerprints were refreshed only where the occurrence count
changed. Every new hit was classified by what its line does, with explicit
path-literal overrides applied before the generic rules:

- `/system/licenses/...` (build_image.py TDFX, Glide3x and Mach64 notices): move, LICENSES.
- `C:/system/settings/...` attempt files in the tdfx and mach64 drivers: move, SETTINGS.
- `/System/Security/machine.sid` (registry comments): move, SECURITY.
- `/System/Win32/Fixtures/...` (w32core fixture, area-selftest): move, WIN32.
- `/Programs/<name>`, `/Games` launches and comments: move, APPLICATIONS and PROGRAM_FILES.
- `/Windows/ShellIconCache`: view, COMPAT_WINDOWS (the Windows 98 spelling).
- `WIN.INI`, `SYSTEM.DAT`, `.lnk`: retain, COMPAT_WINDOWS (Windows formats).
- Registry keys (`HKLM\System\...`, `Software\CiukiOS`), URLs, `WINDOWS/SYSTEM` in comments: reference (not filesystem operations).
- profile buffers and helpers (`profile_temp`, `profile_folder_id`, `char profile[64]`): move, PROFILE (folder-ID helper consumers).
- Remaining hits are lexical: the words desktop, command, startup, recent, profile in
  comments, command-FIFO and DRM command code, the NetSurf profile-history API and the
  WAB `startup` function pointer. They are reference, with the incidental reason for
  comments and the vocabulary reason for code.

No entry was bulk-marked: each hit went through the rule that matches its text, and
the lexical default is limited to lines whose only tags are layout-component,
environment and profile-folders.
