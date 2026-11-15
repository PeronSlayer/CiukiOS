# Fresh Setup native layout and classification review

Research and source review recorded after `date` returned
`Sun Nov 15 21:47:42 CET 2026`.

## Sources and decision

- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  keep ordinary owning FAT entries and the bootstrap directory's hidden/system
  attributes. Compatibility views are kernel metadata, not another payload tree.
- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  compare complete folded components; use the shared planner for the source
  inventory and physical file placement instead of a second Setup mapping.
- [CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl) and
  [GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya):
  personal/common folder identity differs from pathname spelling; Windows
  compatibility names must remain usable. Classification distinguishes these
  interfaces from the physical native backing and incidental API vocabulary.
- [Microsoft Desktop.ini](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini):
  customization records and their attributes belong to the selected folder,
  including unmanaged user folders; the format name is retained.
- The owner's read-only Windows 98 Resource Kit, `wrkc07_3.htm:12–52`
  (profile contents) and `wrkc10_7.htm:57–100` (preserved case, folded lookup
  and generated unique short names), checked in place. No book text is copied.
- Binding repository rules: [native layout contract](../design/native-layout-contract.md#dry-run-plan-and-inventory-gate)
  and [fx-layout R3-1/R3-4/R3-8](fx-layout.md). The private classification
  decisions are an audit, never permission to relocate an installed object.

The directive's layout-0 Setup warning repeats the earlier img53L report.
The implementation already present in this worktree contradicts that warning:
`config/native-layout-image.json` selects 1; `build_cd.build()` extracts the
source image by its manifest placement, copies its active layout into the CD
manifest and invokes `native_boot_payloads()` for layout 1. That helper calls
`native_layout_image.plan()` and regenerates the sealed baseline marker with
CD-only Setup views. `libsetup` copies by physical path, writes configuration
and origin-2 provisioning in the native tree and publishes the marker last.
No additional production selection change is required for a CD built from
the current native image. Old layout-0 source media still use the existing
legacy route. No Setup migration or upgrade behavior has been added.

New host oracles compare the helper with the image planner on the same payload
map and both logical and native source directory inventories. They compare
all physical files/directories, exact marker bytes/views, logical and physical
manifest names and the hidden/system bootstrap attributes. The map includes
bundled and third-party programs, a native command, DOS/Windows compatibility
files, shared files and the provisioning directory skeleton. A separate
refusal test rejects installed personal data without modifying it or publishing
a marker: migration remains the authenticated maintenance executor's work.
Existing real FAT/libsetup and CD media fixtures exercise publication and the
production mount/view reader; these are host fixtures, not OS image builds or
runtime qualification. No production/SDK/ABI header changes are needed.

## Review boundary and results

The merge `54f592966` introduced 234 fingerprints in files absent from its
layout-lane parent's classification manifest (`00a5499bc`): exactly **236
source-line occurrences**, matching the img53L subsystem-fallback count.
Every fingerprint still matches the current source. The table below records
the reviewed current source lines, action and canonical folder context. It
covers the complete fallback set, not the other 474 newly inherited merge
fingerprints. **105 occurrences have corrected actions and/or folder IDs**;
all 236 now have reviewed rationales in the manifest. Includes, declarations,
diagnostics and incidental UI prose remain references where appropriate.

Live CAFR/profile repair and native Setup state are `move`; the pinned native
marker is `retain`; registered help/DOS/Windows module paths are `view`;
folder-local `desktop.ini` retains its format at arbitrary user folders.
Personal Documents/Desktop, shared printer output and system settings use
their actual folder IDs. Managed link/Recent repair, OWNER rebind, SoundFont
and help deployment entries are no longer discarded as incidental text.

The inventory tests include independent semantic examples for these cases;
coverage and stale detection remain the existing whole-source inventory gate.
A green inventory gate proves coverage of lexical findings, not migration or
installer compatibility. Verification commands and unresolved environment
limits are recorded in `build/codex/fx-setupL-report.md`.

## Complete fallback review

Line numbers below refer to the current source. Fingerprints bind exact text
and tags in `config/native-layout-classes.json`; stored line numbers are advisory.

| Source | Lines | Action | Folder context |
| --- | --- | --- | --- |
| `apps/accounts/account_rules.h` | 22 | reference | PROFILE |
| `apps/accounts/allocation_store.inc` | 45, 74, 121, 125 | move | PROFILE, USERS |
| `apps/accounts/profile_fixup.h` | 7 | reference | SYSTEM |
| `apps/accounts/profile_fixup.h` | 31, 32, 33 | move | RECENT, PROFILE |
| `apps/logon/keyboard.h` | 7 | reference | SYSTEM |
| `scripts/win32/help_fixture.py` | 9 | move | WIN32 |
| `scripts/win32/help_fixture.py` | 15, 34 | reference | SYSTEM |
| `scripts/win32/wine9_d3d.py` | 92 | reference | SYSTEM |
| `scripts/win32/wine_help.py` | 21, 174, 176 | view | COMPAT_WINDOWS |
| `scripts/win32/wine_help.py` | 25, 34, 35, 315, 321, 323, 325 | reference | SYSTEM |
| `scripts/win32/wine_help.py` | 302, 303, 305 | move | WIN32 |
| `scripts/win32/wine_help.py` | 306 | move | COMPAT_SYSTEM |
| `scripts/win32/wine_help.py` | 307 | move | LICENSES |
| `src/kernel/vm/dosvm_vga_vbe.c` | 145, 405 | reference | SYSTEM |
| `src/kernel/fs/owner_layout_roots.c` | 183 | move | SECURITY |
| `src/kernel/fs/owner_layout_roots.c` | 210, 227, 231, 256, 259, 284, 301, 325 | move | PROFILE, USERS |
| `src/kernel/fs/owner_layout_roots.c` | 269 | move | USERS, PROFILE |
| `src/kernel/audio/midi_service.c` | 3 | reference | SYSTEM |
| `src/kernel/drivers/video/batch.c` | 154 | reference | SYSTEM |
| `src/kernel/proc/thread.c` | 161, 163, 166, 167, 169 | reference | SYSTEM |
| `apps/accessories/help_launch.h` | 3, 10 | reference | SYSTEM |
| `apps/accessories/help_launch.h` | 25, 27 | view | COMPAT_WINDOWS |
| `apps/control/midisf.h` | 5, 6 | reference | SYSTEM |
| `apps/control/preferences.inc` | 5, 143, 145, 228, 271, 295 | reference | SYSTEM |
| `apps/dosbox/fields.h` | 38, 58 | reference | SYSTEM |
| `apps/dosbox/properties.h` | 2, 7, 10, 12, 13, 14 | reference | SYSTEM |
| `apps/dosbox/realmode_views.h` | 87 | reference | DOS |
| `apps/dosbox/realmode_views.h` | 91 | retain | UPDATE |
| `apps/dosbox/realmode_views.h` | 95 | move | PROFILE |
| `apps/dosbox/realmode_views.h` | 127 | view | COMPAT_WINDOWS |
| `apps/dosbox/realmode_views.h` | 129 | view | TEMP, COMPAT_WINDOWS |
| `apps/libdeskui/commdlg.c` | 9 | reference | SYSTEM |
| `apps/libdeskui/commdlg.c` | 1168, 1177 | reference | DESKTOP, DOCUMENTS |
| `apps/libdeskui/commdlg.c` | 1178, 1179 | move | DESKTOP |
| `apps/libdeskui/list.c` | 4 | reference | SYSTEM |
| `apps/systools/sectest_profile.h` | 10, 11, 16 | move | USERS, PROFILE |
| `sdk/libdisk/disk.c` | 221, 602, 608, 665 | move | SYSTEM |
| `sdk/netsurf/port/help_embed.c` | 3, 13 | reference | SYSTEM |
| `apps/desktop/builtin_link.h` | 16 | move | USER_SETTINGS, SETTINGS |
| `apps/desktop/builtin_link.h` | 23 | view | APPLICATIONS, PROGRAM_FILES |
| `apps/desktop/documents.h` | 8, 12 | move | USER_SETTINGS |
| `apps/desktop/documents.h` | 25 | move | DOCUMENTS, USER_SETTINGS |
| `apps/desktop/midi_runtime.c` | 1, 77, 191, 233 | reference | SYSTEM |
| `apps/desktop/midi_synth.c` | 2 | reference | SYSTEM |
| `apps/desktop/midi_synth.h` | 2, 25 | reference | SYSTEM |
| `apps/desktop/profile_folders.h` | 3, 4, 6, 8, 9, 10, 13, 18, 21, 22, 32, 40, 45, 47, 48 | reference | SYSTEM |
| `apps/desktop/profile_folders.h` | 26, 31, 34, 50, 55, 57, 59, 66, 68, 70, 71, 72, 77, 79 | move | PROFILE |
| `apps/desktop/profile_folders.h` | 27, 36, 37 | move | DOCUMENTS, DESKTOP, PICTURES, MUSIC, VIDEOS |
| `apps/desktop/profile_folders.h` | 28 | move | FAVORITES, ROAMING, RECENT, SENDTO, TEMPLATES |
| `apps/desktop/profile_folders.h` | 29, 53 | move | START_MENU, USER_PROGRAMS, STARTUP |
| `apps/desktop/profile_folders.h` | 51 | move | DOCUMENTS, DESKTOP, PICTURES, MUSIC, VIDEOS, DOWNLOADS |
| `apps/desktop/profile_folders.h` | 52 | move | FAVORITES, APPDATA, ROAMING, RECENT, SENDTO, TEMPLATES |
| `apps/desktop/shell_text_controls.inc` | 4, 16, 27, 55, 67, 73, 80, 94, 100, 108, 134, 140 | reference | SYSTEM |
| `apps/desktop/soundfont.c` | 2 | reference | SYSTEM |
| `apps/desktop/soundfont.c` | 206 | move | SETTINGS |
| `apps/desktop/soundfont.h` | 2 | reference | SYSTEM |
| `apps/desktop/soundfont.h` | 15 | move | SYSTEM |
| `apps/desktop/soundfont.h` | 16 | view | COMPAT_SYSTEM |
| `apps/desktop/soundfont.h` | 48 | reference | ROAMING, SYSTEM |
| `apps/files/builtin_source.h` | 8 | reference | SYSTEM |
| `apps/files/dos_page.inc` | 8, 9, 35, 37, 38, 39, 40, 42, 44, 142, 171, 195, 196, 197, 199 | reference | SYSTEM |
| `apps/files/folder_custom.inc` | 4, 5, 7, 12, 13 | reference | SYSTEM |
| `apps/files/folder_custom.inc` | 140, 218, 220 | retain | PUBLIC |
| `apps/files/folder_options.inc` | 3, 27, 66, 67, 82 | reference | SYSTEM |
| `apps/files/namespace.inc` | 4, 5, 10, 18, 38, 58, 75 | reference | SYSTEM |
| `apps/files/namespace.inc` | 39, 43, 44, 61, 62, 63, 207 | move | DESKTOP |
| `apps/files/namespace.inc` | 76, 111, 119, 152 | view | APPLICATIONS |
| `apps/files/namespace.inc` | 94 | move | COMMON_DOCUMENTS, SPOOL |
| `apps/files/namespace.inc` | 136 | move | PROFILE |
| `apps/files/object_summary.h` | 7, 8 | reference | SYSTEM |
| `apps/files/shortcut_page.inc` | 4, 38, 112 | reference | SYSTEM |
| `apps/files/shortcut_page.inc` | 10 | view | APPLICATIONS |
| `apps/w32srv/help_defaults.inc` | 8, 56 | view | COMPAT_WINDOWS |
| `apps/w32srv/help_defaults.inc` | 11, 18, 25, 31, 37, 43, 50, 74, 103 | view | COMPAT_SYSTEM |
| `sdk/win32/ddraw/native.c` | 244 | reference | SYSTEM |
| `sdk/win32/help/help_browser.c` | 5 | reference | SYSTEM |
| `sdk/win32/help/help_browser.c` | 446 | view | APPLICATIONS, NETSURF |
| `sdk/win32/help/winhelp_remote.c` | 174, 176, 177, 191, 219, 243 | reference | SYSTEM |
| `sdk/win32/help/winhelp_wire.h` | 12, 45, 52, 57, 62 | reference | SYSTEM |
| `sdk/win32/user32/winevent.c` | 8 | reference | SYSTEM |

## Current-tree classification drift

The first current-tree gate also exposed **81 unclassified source occurrences
and 21 stale fingerprint entries** from the img53L follow-up fixes after the
merge snapshot. These are separate from the 236 fallback occurrences above.
They were reviewed explicitly to restore the required zero/zero gate. Old
fingerprints were removed only when absent from the current findings; matching
classifications outside this review remain intact. This refresh adds no
subsystem default or auto-classification mechanism.

Early boot and offline SSH machine settings are SETTINGS consumers; the marker
stays UPDATE. SSH profile/home lookup, registry, browser and desktop follow the
personal folder IDs; the existing shared SSH fallback is classified separately.
Host-only test adapters and diagnostics stay references. This records the
current behavior without changing any consumer, upgrade or migration policy.

| Source | Lines | Action | Folder context |
| --- | --- | --- | --- |
| `apps/accounts/allocation_store.inc` | 82 | move | PROFILE, USERS |
| `scripts/build_image.py` | 799 | reference | SYSTEM |
| `scripts/build_image.py` | 804, 805, 814 | retain | DOS |
| `scripts/build_image.py` | 881 | reference | BOOT |
| `scripts/ciuki_ssh_setup.py` | 14, 90, 91, 157 | reference | SETTINGS |
| `scripts/ciuki_ssh_setup.py` | 95 | move | SETTINGS |
| `src/kernel/core/system_settings.c` | 89, 91, 93, 95 | reference | SETTINGS, BOOT, UPDATE |
| `src/kernel/core/system_settings.c` | 98, 102 | move | SETTINGS |
| `src/kernel/core/system_settings.c` | 99 | retain | UPDATE |
| `apps/sshd/port/ciuki_auth.c` | 9, 10, 42, 43, 44, 45, 50 | reference | PROFILE, COMMON_DOCUMENTS |
| `apps/sshd/port/ciuki_auth.c` | 57, 58, 62, 63, 64, 69 | move | PROFILE, USERS, DOCUMENTS |
| `apps/sshd/port/ciuki_auth.c` | 72 | view | COMMON_DOCUMENTS |
| `apps/sshd/port/ciuki_port.h` | 123, 124 | reference | PROFILE, COMMON_DOCUMENTS |
| `apps/sshd/shell/paths.c` | 20, 102, 103 | reference | PROFILE, SYSTEM |
| `apps/sshd/shell/paths.c` | 108 | view | COMPAT_WINDOWS |
| `apps/sshd/shell/paths.c` | 109 | view | APPLICATIONS, PROGRAM_FILES |
| `apps/sshd/shell/paths.c` | 110 | view | COMMON_DOCUMENTS |
| `apps/sshd/shell/paths.c` | 111 | view | SYSTEM |
| `apps/sshd/shell/paths.c` | 112 | view | USERS, PROFILE |
| `sdk/libreg/registry.c` | 374, 375, 377, 378 | reference | USER_SETTINGS, PROFILE |
| `sdk/libreg/registry.c` | 384, 385, 388, 407 | move | USER_SETTINGS, PROFILE |
| `sdk/netsurf/port/chrome.c` | 202 | move | PROFILE, ROAMING, USER_LOGS |
| `sdk/netsurf/port/trust_store.h` | 40 | reference | USER_SETTINGS, PROFILE |
| `sdk/netsurf/port/trust_store.h` | 42 | move | USER_SETTINGS, PROFILE |
| `apps/desktop/desktop.c` | 3372 | reference | PROFILE, USER_SETTINGS |
| `apps/desktop/desktop.c` | 3374 | move | USER_SETTINGS, USER_PROGRAMS |
| `apps/desktop/run_ui.inc` | 44, 45, 46, 49, 71 | reference | SYSTEM |
| `scripts/test/browser_download.py` | 94 | reference | COMMON_DOCUMENTS |
| `scripts/test/dos_games.py` | 789, 790, 793, 794, 820, 900, 901, 994, 995 | reference | DOS, PROFILE |
| `scripts/test/native_paths.py` | 5, 6, 7, 15, 16, 27, 29, 32, 34, 106 | reference | DOS, PROFILE, UPDATE |
| `scripts/test/run.py` | 2932 | reference | DOS |
