# Native CiukiOS filesystem layout

L0 follow-up: the lead approved D1–D4 with the amendments in
[fx-nativelayout-l0](../directives/fx-nativelayout-l0.md). The exact private
formats, folder table and policy budget now live in
[native-layout-contract](native-layout-contract.md); implementation lane
drafts are in [native-layout-lanes](native-layout-lanes.md). The phase 1
proposal below remains the rationale and acceptance catalogue, not a runtime
switch authorization.

Phase 1 proposal for lead review, 2026-11-14. Implements the design and
inventory requirements of [fx-nativelayout](../directives/fx-nativelayout.md).
It does not authorize a production layout switch or claim migration evidence.
The owner has selected `C:\CiukiOS`, readable account folders and English base
names. The mechanisms below are proposed implementation contracts; decisions
requiring approval are listed in section 10.

## 1. Research and compatibility boundary

The following are primary author sources. Historical Microsoft publications
hosted by an archive are identified as mirrors. Modern API documentation is
used for that API's contract, not as evidence of Windows 98 internals.

| Source | Observed contract and resulting CiukiOS proposal |
| --- | --- |
| [Microsoft Windows 3.0 SDK Programmer's Reference, GetWindowsDirectory](https://www.pcjs.org/documents/books/mspl13/win/w3sdkr1/#getwindowsdirectory), Microsoft Programmer's Library mirror | The Win16 function returns an ANSI pathname for applications, initialization and help files, a length excluding NUL, zero on failure and required capacity on insufficient space; no final separator except at a drive root. Preserve the 16-bit argument/return widths, buffer limits and usable Windows directory. Do not return a native profile or settings directory. |
| [Microsoft Win32 GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya), [GetSystemDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemdirectorya) | Return usable directory paths with documented buffer semantics. Keep `C:\WINDOWS` and the existing `C:\WINDOWS\SYSTEM` result, including A/W variants. `SYSTEM32` remains a compatibility view; changing to it is not part of this layout work. |
| [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl), [SHGetFolderPathA](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha) | Personal and common folders have separate IDs; desktop namespace and desktop storage are distinct. Resolve real folders from the user's committed profile; honor creation/default flags, access and buffer contracts. A filesystem-path API must fail for virtual-only folders. |
| [Microsoft Known Folders](https://learn.microsoft.com/en-us/windows/win32/shell/known-folders) | GUID folder IDs supersede CSIDL starting with Vista. Map any implemented GUID facade to the same locations without presenting Vista machinery as a Windows 98 requirement. Missing exports are acceptance work, not evidence that the current implementation already provides them. |
| [Microsoft, The long and sad story of the Shell Folders key](https://devblogs.microsoft.com/oldnewthing/20031103-00/?p=41973%2F) | Programs read the old registry shadow directly despite the API recommendation. Keep both registry views coherent with the folder resolver. New native code must not treat either registry string as ownership authority. |
| [Microsoft Outlook troubleshooting: User Shell Folders Cache](https://learn.microsoft.com/en-us/troubleshoot/outlook/performance/outlook-could-not-create-the-work-file-error-when-starting) | A real application depends on an expandable per-user cache location. Publish `User Shell Folders` as `REG_EXPAND_SZ` where variables are used and expanded `Shell Folders` as `REG_SZ`; validate accesses under the caller's credentials. This is modern application evidence, not a Win98 default-path claim. |
| [Microsoft GetPrivateProfileStringA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa) | A nonabsolute INI filename is searched in the Windows directory. Keep INI API reads/writes and direct opens coherent. NT IniFileMapping behavior must not silently be attributed to Win9x. |
| [Microsoft Windows Installer WindowsFolder](https://learn.microsoft.com/en-us/windows/win32/msi/windowsfolder), [SystemFolder](https://learn.microsoft.com/en-us/windows/win32/msi/systemfolder) | Installers obtain OS directories as properties. Compatibility paths must support installation, file replacement, discovery and uninstall, not just return plausible strings. These documents describe MSI; they do not prove InstallShield 3/5 behavior. |
| [Microsoft FAT Specification, sections 6 and 7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf), Microsoft publication mirrored at MIT | FAT directories and LFN slots use short-name entries, UTF-16 components, ordinal/checksum validation and ordinary directory parent links. There is no on-media junction format or crash-atomic directory relocation guarantee. Add recoverable namespace operations before moving profiles. |
| [Microsoft Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file), [Hard Links and Junctions](https://learn.microsoft.com/en-us/windows/win32/fileio/hard-links-and-junctions) | Case-insensitive matching, reserved device names, invalid characters and short aliases affect collisions. NTFS reparse-point junctions cannot simply be placed on FAT32. Compatibility views must be implemented by CiukiOS resolution and retain object policy. |
| [Microsoft desktop.ini guidance](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini) | A display label can differ from the physical folder name. Native localization should use stable folder IDs and trusted language resources; translating display names must not rename folders or alter returned filesystem paths. |
| [id Software WinQuake sys_win.c, WinMain](https://github.com/id-Software/Quake/blob/master/WinQuake/sys_win.c#L661) | The released game's source takes `basedir` from the current directory. Preserve game working directories, relative resource paths and shortcut working-directory fields during migration. This is source evidence, not a run of that game on a migrated image. |

The Windows 98 Resource Kit was read in place at the supplied read-only
`build/rskt` tree of the main clone. No book text or commercial payload is
copied into the worktree:

- `wrkc07_3.htm:12–52`: profiles contain User.dat, Application Data,
  Desktop, Favorites, Recent and Start Menu, with optional personalization.
- `wrkc07_4.htm` and `wrkc08_6.htm`: application installation and custom shell
  folders. These do not establish automatic common-folder merging. CiukiOS
  retains its approved common merge, as [the existing contract](ciukios-update.md#shared-shell-links-fx-commondesktop-lead-round-2-amendment) requires.
- `wrkc10_7.htm:57–96`: Unicode LFNs, case preservation with insensitive
  lookup, unique 8.3 aliases and path limits; alias numbering cannot be assumed.

Existing installer observations are evidence about the old layout only:
[f5-15b installer record](../validation/f5-15b-installers.md) records
InstallShield 5 extraction into `C:\WINDOWS\TEMP`, and
[Win16 compatibility record](../validation/fx-bc-w16c.md) records temporary
drive/name, SYSTEM DLL version checks and INI operations. The production
comment in `apps/desktop/profile.h:41–56` documents the Half-Life
InstallShield 5 failure when a newly provisioned profile lacked its TEMP
directory. Therefore private TEMP must exist before starting an installer.
These observations and vendor contracts motivate the acceptance cases; full
functionality still needs the later real-installer/game runs by the lead.
No NT Terminal Server redirection or NTVDM design is used to explain Win9x DOS.

## 2. Current implementation and reproducible inventory

Run the read-only inventory, from any directory, with:

```sh
nice -n 19 python3 -B scripts/native_layout_inventory.py
nice -n 19 python3 -B scripts/native_layout_inventory.py --format json
nice -n 19 python3 -B scripts/native_layout_inventory.py --include-docs --summary
```

It lists exact source lines and all matched tags, sorted by subsystem, relative
filename and line number. One line with several paths counts once; counts are
review candidates, not defects. JSON includes rule expressions, excluded
inputs and a SHA-256 over ordered input names and content hashes. It has no
timestamp, absolute host pathname or dependency on Git's listing order.
Tracked and nonignored untracked files in the explicit source/configuration/
asset/patch/test scopes are included. Optional design/directive/validation
coverage is separate. Generated build products, ignored private media,
third-party distributions, historical zip archives and diary entries are not
inputs. Historical `src/com` and floppy source and imported Wine spec tables
are reference buckets; they are not migration targets. Opaque binary extensions,
NUL-containing content and symlinks are listed as exclusions. Other text
includes import tables, translations and extensionless commands. The tool's own
rule definitions are excluded to avoid counting its search expressions.
Unreadable selected source is a failure, not a silently incomplete report.

This deliberately broad lexical inventory includes comments and component
tokens as well as literals and key validators. It cannot prove absence of
computed paths, concatenations in unknown formats, installer payload strings
or semantic assumptions with no recognizable token. The lane owners must
review callers of the following anchors before claiming complete migration;
do not perform a global search/replace on its findings.

| Lane | Repository anchors checked and implication |
| --- | --- |
| ACCOUNT/OWNER | `apps/accounts/codec.c:16,54`, `owner_kernel.c:387,431,462`, `src/kernel/fs/owner_wire.c:5,102`: 31-byte ASCII account names, fixed numeric-root validators, skeleton creation and imported old-root formatting. Persist the allocation instead of recomputing a pathname from uid or display name. |
| Kernel sessions/security | `src/kernel/proc/security.c:285`, `spawn.c:392,617`, `src/kernel/fs/security_policy.c:34,104`, `security_policy.h:13`: 64-byte profile root, 112-byte descriptor, prefix offsets, remote synthetic root and root-depth-dependent boot checks; bounded 48-node policy trie. Prefix edits alone are unsafe. |
| Native shell | `apps/desktop/users.c:139`, `profile.h:10,27`, `apps/w32srv/storage.c:189`: desktop currently lives in `Documents/Desktop`; profile-less fallbacks use `/Documents`; registry folders are generated separately. Remove divergence through one folder-ID resolver. |
| Win32/Win16 | `sdk/win32/shell/folders.c:73,107`, `kernel32/files.c:468`, `kernel32/profile.c:86`, `sdk/win16/ui/export_table.inc:145`, `sdk/win16/host/main.c:203`: fixed directory paths, personal suffixes, INI search and Win16 forwarding. Preserve directory/INI/load semantics and test the thunk boundary. |
| DOS and devices | `src/kernel/vm/dos_identity.c:37,62,173`, `src/kernel/drivers/joystick_storage.c:131`: profile-prefix validation, DOS save/COW/export paths and per-user device settings. Include native-to-DOS spelling and inherited VM identity, not just shell paths. |
| Setup/builder/links | `scripts/build_image.py:412,1118,1219`, `scripts/setup_components.py:10`, `scripts/shell_links.py:12`: directory maps, executable exclusion from shared Documents, SFC/Setup manifests and builder-owned common link catalogues. Fresh installs, repair and updates must agree. |
| Update/recovery | `scripts/make_update.py:73`, `src/kernel/fs/update_manifest.c:9`, [update contract sections 3.3 and 6](ciukios-update.md): the package format excludes user data/settings and applies file payloads, not profile relocations. A typed, bounded layout operation and compatible rollback kernel are required. |
| FAT/boot | `src/kernel/fs/fat.c:2245`, [storage publication groups](vfs-storage-contract.md#publication-groups): cross-parent rename removes the source before publishing the destination; a cut can detach a chain. The migration journal must run before orphan reclamation. |

The generated report in `build/codex/fx-nativelayout-report.md` records counts,
commands, limitations and the source-state digest for this phase.

## 3. Canonical tree and folder identity

`C:` below is the mounted system volume, identified by the existing volume
identity, not by trusting a caller-provided drive letter. Native absolute
paths use `/CiukiOS/...`; Win32/DOS spell them `C:\CiukiOS\...`. The drive
mapper still handles other volumes. Physical names remain English in every
language. Proposed tree:

```text
C:\
  CiukiOS\
    Users\<name>\
      Desktop\
      Documents\Saves\
      Pictures\
      Music\
      Videos\
      Downloads\
      Start Menu\Programs\StartUp\
      AppData\Roaming\
      AppData\Local\Temp\
      AppData\Local\CiukiOS\Logs\
      Favorites\  Recent\  SendTo\  Templates\  NetHood\  PrintHood\
      Settings\Registry\  Settings\Restart\  Settings\DOS\
      Settings\desktop.cfg
    Shared\
      Desktop\
      Start Menu\Programs\StartUp\
      Documents\  Pictures\  Music\  Videos\
      Favorites\  Templates\  AppData\
    System\
      Commands\                 # former WINDOWS\COMMAND native tools
      Applications\             # bundled native /Programs applications
      Services\  Drivers\  Settings\  Security\  Registry\
      Assets\  Icons\  Fonts\  Locale\  Licenses\
      Sounds\  Cursors\  Wallpapers\  Hardware\  Firmware\  Cache\
      Logs\  Update\  Rollback\  SysBckup\  Temp\  Spool\
      DOS\  Win16\  Win32\  Web\  NetSurf\  Rescue\
      Profiles\Default\         # noninteractive profile template
      VMM.ELF  SFC.LST  SETUP.LST # and remaining native system records
      Compat\Windows\           # Windows-format files/application payloads
        SYSTEM\  FONTS\  INF\  HELP\  ...
        WIN.INI  SYSTEM.INI       # genuine compatibility data, not native prefs
  Programs\                     # installed third-party programs
  WINDOWS\                      # logical compatibility namespace, section 6
  Program Files\                # compatibility view of Programs
  BOOT.CFG  CIUKILDR             # fixed bootstrap ABI, see decision D4
```

Root boot names needed before the filesystem resolver starts are an explicit
bootstrap exception, pending D4. Root DOS boot compatibility entries, volume
metadata and `/RECYCLER`/`RECYCLED` remain protocol/format interfaces, with
existing isolation. They are inventoried rather than being silently moved.
All ordinary bundled system programs, settings, assets and services move
under `CiukiOS\System`. Third-party machine installations use `Programs`;
per-user installations can use `AppData\Local\Programs`. Old `/Programs`
bundled executable names require per-entry aliases, so a blanket redirect of
the old directory would collide with the retained third-party location.
Reserve the old bundled names in that container during transition.

Folder IDs, uid, volume identity and OWNER key identify folders. Do not infer
identity from basename `Desktop`, from an environment variable or from a
translated label. A shared private resolver returns canonical location,
display resource ID, compatibility spellings and access classification.
Kernel lookup consumes the committed mapping; SDK/native consumers obtain
locations through their appropriate existing service. No public ABI change
is made in phase 1. Later ABI additions require one field per line, the
`abi_layout_test.c` oracle, ABI tests and API-reference regeneration.

The shell maps stable IDs to trusted locale resources, e.g. Users -> Utenti,
Documents -> Documenti, while copy dialogs and path editors can show the
physical spelling. UI copy defaults to English. Optional desktop.ini metadata
for Windows callers is derived from the same IDs and is presentation only;
untrusted labels/icons cannot redirect storage, ownership, or execute code.
Ciuki's approved portrait and tagline are unaffected.

### FAT naming and path budgets

Case is preserved, but lookup, collision checks and alias matching use the
same filesystem fold. An ASCII spelling change alone does not create another
account/folder. System components are validated as LFNs (maximum 255 UTF-16
units) with correct ordinal/checksum sets and one owning SFN. The root
`CiukiOS`, `Users`, `Shared`, `System`, `Desktop`, `Pictures`, `Music` and
`AppData` have direct 8.3 spellings; `Documents`, `Start Menu`, long account
names and other components use their actual persisted aliases. Never assume
`DOCUME~1` or `STARTM~1`; enumerate and query the existing alias. Reserve
both long and short names before publication and preserve assigned aliases
and case through resume/rollback whenever the parent permits it.

New profile roots fit the existing 64-byte field: 15 bytes for
`/CiukiOS/Users/`, plus at most 31 for an ordinary account or 40 for a
collision-suffixed imported folder, plus NUL = at most 56 bytes. Do not widen
the descriptor by accident. Audit every suffix buffer, 96/128-byte local
array, fixed prefix length, policy component count and DOS environment limit.
Runtime paths must fit each consumer, including Win32's 260-character buffers
and Win16/DOS SFN callers. A dry run lists paths that fit the old tree but
would exceed any new consumer's limit; block affected relocation rather than
truncate. Longer-path application support is a separate decision.

## 4. Account-to-folder allocation

Keep the current login grammar, `[A-Za-z0-9_-]{1,31}`, and its case-insensitive
uniqueness. This phase does not add Unicode login names. A new account normally
gets its exact stored account spelling, e.g. `Alice` -> `Users\Alice`.
Built-ins retain their stored names (`CiukiAdministrator`, `CiukiUser`, Guest)
and existing uids; SYSTEM has no interactive profile.

Validate every component before allocating: reject empty names, `.`/`..`,
separators, control/NUL, `< > : " | ? *`, trailing dot/space, device names
`CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`, including extensions,
and reserved special aliases such as `CONIN$`/`CONOUT$`. The ASCII grammar also
excludes superscript device digits and FAT ambiguous characters. Login
reserved-name checks and filesystem device checks are distinct; existing
valid accounts named e.g. `CON` must be imported without losing their identity.

For migration, enumerate committed accounts in uid order. Inspect real entries,
all case/SFN collisions, templates and active/retained alias reservations. If
the account spelling is unavailable or a DOS device name, use
`<account>-<uid as eight lowercase hex digits>` (at most 40 bytes); for example
`CON-000003e9`. A preexisting unrelated object at that fallback blocks migration
and is reported; never overwrite it or invent a nondeterministic suffix. Both
choices remain readable. Invalid legacy account records require the existing
authenticated account recovery/enrollment process; do not silently sanitize
names or change passwords, SIDs, roles or uids.

Store the exact allocation in ACCOUNT/OWNER metadata. Ordinary account rename
changes login/display name and keeps the allocated folder; a case-only rename
also keeps it. This avoids breaking applications' stored paths. An explicit
offline folder rename, if later requested, uses the same migration transaction
and keeps the previous path as an alias. Deleted account folders and aliases
are quarantined/reserved to the old ownership identity; creating the same
login again cannot inherit its data. An administrator may export/remove them
through the existing controlled deletion flow. D1 asks the owner to approve
the stable-on-rename behavior and exceptional suffixes.

## 5. OWNER and path policy

The authority tuple remains `(machine SID, system-volume identity, uid,
OWNER key, generation)`; the new pathname is a committed attribute of that
binding. Generation changes invalidate cached labels and old session
descriptors. All sessions/VMs/remote shells must be drained before relocation.
No uid parsing from a folder, environment trust or default public profile.

| Canonical object | Required mapping |
| --- | --- |
| `CiukiOS`, `Users`, `System`, profile/template roots and view anchors | SYSTEM maintains anchors and protects their ancestors from replacement. Users may enumerate permitted account names but cannot acquire another profile by creating a matching directory. |
| `Users/<name>` | OWNER-backed `POLICY_PROFILE`; owner modifies ordinary files, other users/Guest denied; administrators retain the existing explicit cross-profile data access. Renaming the root is SYSTEM-only. |
| Profile `Settings/Registry` and `Settings/Restart` | Retain existing secret/sealed broker/continuation restrictions; owner access to ordinary profile data does not grant raw hive access. |
| `System/Security`, `System/Registry`, `System/Logs`, `SysBckup`, pagefile, retained secret records | Preserve `POLICY_SECRET`; SYSTEM access through controlled services only. Do not downgrade to a generic program subtree. |
| `System/Services`, `Drivers`, boot/config/SFC/Setup trust inputs, `Update`, `Rollback`, migration intent and view tables | `POLICY_SEALED`, with more-specific SECRET for secrets; privileged changes only through their current service. Native apps/assets are `POLICY_PROGRAM` unless already sealed. |
| `Shared/Documents`, Pictures/Music/Videos | `POLICY_SHARED` and existing creator records. Retain the no-shipped-executable policy; user-created data does not become SYSTEM-trusted executable input. |
| `Shared/Desktop` and `Shared/Start Menu` | System launcher content uses `POLICY_PROGRAM`; administrator installation and the SYSTEM catalogue publisher update it. Imported ordinary files from the previously writable `/Documents/Desktop` retain their recorded shared/creator permissions through explicit per-object policy; do not relabel all data as programs. Preserve foreign/user-added entries under existing catalogue provenance rules. Personal links remain owner-writable. |
| `Programs` and machine Windows compatibility payload | Existing `POLICY_PROGRAM`, plus specific sealed/secret overrides. Administrator installs still work; ordinary users install in their own profiles. |
| `POLICY_PUBLIC`/removable/creator fallbacks | Keep current access rules; never use PUBLIC as a fallback for missing OWNER, missing translation or failed recovery. |

The existing policy table already distinguishes shared writable data from
programs and protected boot inputs. Recompute trie occupancy against
`POLICY_RULES=48` before proposing a capacity change; nesting `CiukiOS` costs
nodes and breaks `node_named`'s present root-depth assumptions. Tests must
check the complete rule set, including ancestor anchors and name-based hive
protection. Preserve the existing offline-FAT limitation: foreign operating
systems do not enforce CiukiOS path policy.

## 6. Compatibility namespace and APIs

Use a SYSTEM-owned, versioned VFS component-view table, not FAT hard links,
NTFS junctions, shell-only shortcuts, or two writable copies. Entries bind
volume/OWNER identities to targets. The resolver handles longest exact
component matches, insensitive case, SFNs, DOS drive maps, traversal and
enumeration; `WindowsOld` must not match `Windows`. Alias anchors cannot be
deleted/renamed by installers. Descendant operations have the target's normal
semantics, including create, delete, replace, locking, attributes, timestamps,
change notifications and current-directory resolution.

Resolve views before authorization, but check real traversal on both the
source view and target chain under the same subject. Never collapse `..`
before traversal checks. After entering a view, `..` returns to the logical
parent of the view; target identities still determine authorization.
Enumerate aliases once, hide backing implementation entries from the logical
view, bound expansions (reject cycles at install time), preserve opened-object
identity and invalidate pathname caches on generation change. There must be
one implementation below native, Win32, Win16, DOS INT 21h/LFN, SSH and update
access; SDK-only string replacement cannot satisfy the security contract.

| Logical compatibility path | Backing object or synthesis |
| --- | --- |
| `C:\WINDOWS` ordinary files/directories | `CiukiOS\System\Compat\Windows`, containing only compatibility files/application-installed content; enumerate the named overrides below together with ordinary children. Unknown installer-created descendants remain persistent here. No arbitrary writes redirect into native Settings. |
| `WINDOWS\SYSTEM` | Compatibility SYSTEM files and built-in DLL facade/loader catalogues. Keep `GetSystemDirectory` = this path. Native engine files remain in `System\Win32`/`Win16`; present loadable module/file facades where legacy loaders require them. |
| `WINDOWS\SYSTEM32` | Same 32-bit-compatible module view where currently required; explicit collision routing for a genuine same-basename 16/32-bit pair. Do not introduce WOW64 or replace an NE file with a PE file. |
| `WINDOWS\FONTS`, `INF`, `HELP`, `MEDIA`, `CURSORS` | Windows-format fonts/INF/help/media compatibility content. Native fonts/resources remain under System; only shared compatible assets use explicit views. Preserve installed custom content. |
| `WINDOWS\SPOOL`, `WINDOWS\CRASH` | Spool operations resolve to the native `System\Spool` service store; preserve its service-mediated access. Crash operations use the existing diagnostic service's per-user or SYSTEM Logs classification. Do not expose raw crash/print-job bytes through a less protected compatibility alias. |
| `WINDOWS\WIN.INI`, `SYSTEM.INI`, other `.INI`, `WININIT.INI`/`.BAK` | Real Windows-format files in compatibility backing, with INI API/direct-file coherence and existing configuration handlers. Preserve unknown sections, encoding and application updates. Preboot rename processing must interpret paths through the same resolver and respect policy. |
| `WINDOWS\SYSTEM.DAT`, `USER.DAT`, existing `SYSTEM.CRG`/`USER.CRG` spellings | Preserve registry API roots, HKCU per-user selection and import/export formats. CRG backing remains SECRET and broker-owned. No fake DAT file masquerading as a valid Windows hive: implement a genuine documented file/import view where required, or report that compatibility gap and block its acceptance case. Layout work must not expose live hives. |
| `WINDOWS\COMMAND` | Per-entry compatibility views of native `System\Commands` plus persistent Windows/DOS-format tools. `.COM`/`.EXE` entries must actually execute in their correct layer; names alone are insufficient. `COMSPEC` targets the unified DOS shell, not a native ELF file. |
| `WINDOWS\Profiles\<old numeric/id/name>` | Explicit persisted old-root -> OWNER binding from the migration manifest, then new canonical profile. No arbitrary numeric uid decoding. Default/All Users map to the template/shared roots where applicable. Tombstone mappings after deletion; never reassign another account's old path. |
| `WINDOWS\Desktop`, `WINDOWS\Start Menu` | `CiukiOS\Shared\Desktop` / `Shared\Start Menu`, with current common merge behavior. |
| `WINDOWS\TEMP` | Per-session view of the committed user's `AppData\Local\Temp`; profile-less SYSTEM tools use `System\Temp`. An administrator installer retains the invoking user's profile even when running a privileged helper. No cross-user TEMP leakage or global fallback on failure. |
| `WINDOWS\Application Data`, Recent/Favorites/SendTo/Templates and Internet cache/Cookies/History | Session personal folder resolver for legacy single-user hardcodes; machine/common folder APIs explicitly select Shared. Persist data according to its existing owner, never arbitrarily merge one user's data into another's. |
| `/Documents` and `C:\Documents` | Retain shared-data meaning -> `CiukiOS\Shared\Documents`, independent of session. Special `/Documents/Desktop` -> Shared Desktop preserves its old separate meaning. Native personal home callers use the profile folder ID instead. |
| Old `/System`, `/tmp`, former bundled `/Programs/<tool>` | Durable exact views to the new system/temp/application locations for old packages, links and rollback. `/Program Files` -> third-party `/Programs`; retain App Paths and Common Files. Avoid the bundled-name collisions described in section 3. |

Before presenting a view, enumerate its physical legacy directory. Unknown
preexisting content is classified in the dry run and retained, not hidden by
a new mount. Ambiguous shared versus personal content blocks the relevant
step and requires an explicit destination decision. All aliases are persistent
for the first release; automatic expiry requires a later evidence-based policy.
In particular the two previously distinct common Desktop roots can contain
same-named, different files. Never concatenate or merge those trees blindly:
the dry run must show both identities and propose a nonconflicting visible
name or retain distinct backing views pending resolution. Preserve the old
path-to-object binding and per-object permissions whichever presentation is
approved. The old `System/hwids` path maps explicitly to
`CiukiOS/System/Hardware/hwids`; all other old system children keep their
relative spelling unless listed in the signed plan.

### Folder API and registry map

Let `P = C:\CiukiOS\Users\<allocated name>`, `S = C:\CiukiOS\Shared`.
The same mapping drives SDK results, shell defaults and HKCU/HKLM
`Software\Microsoft\Windows\CurrentVersion\Explorer\{User Shell Folders,Shell Folders}`.
HKCU is the calling user's broker-selected hive; HKLM holds common locations.

| CSIDL / known-folder equivalent | Canonical result | Registry value |
| --- | --- | --- |
| DESKTOPDIRECTORY / Desktop | `P\Desktop` | HKCU Desktop |
| PROGRAMS / Programs | `P\Start Menu\Programs` | HKCU Programs |
| STARTMENU / StartMenu | `P\Start Menu` | HKCU Start Menu |
| STARTUP / Startup | `P\Start Menu\Programs\StartUp` | HKCU Startup |
| PERSONAL (MYDOCUMENTS) / Documents | `P\Documents` | HKCU Personal |
| MYPICTURES, MYMUSIC, MYVIDEO / Pictures, Music, Videos | `P\Pictures`, `P\Music`, `P\Videos` | HKCU My Pictures, My Music, My Video |
| APPDATA / RoamingAppData | `P\AppData\Roaming` | HKCU AppData |
| LOCAL_APPDATA / LocalAppData | `P\AppData\Local` | HKCU Local AppData |
| FAVORITES, RECENT, SENDTO, TEMPLATES, NETHOOD, PRINTHOOD | Corresponding named child of `P` | HKCU Favorites, Recent, SendTo, Templates, NetHood, PrintHood |
| INTERNET_CACHE, COOKIES, HISTORY | `P\AppData\Local\{Temporary Internet Files,Cookies,History}` | HKCU Cache, Cookies, History |
| PROFILE / Profile | `P` | Committed profile, not a writable registry authority |
| COMMON_DESKTOPDIRECTORY, COMMON_STARTMENU, COMMON_PROGRAMS, COMMON_STARTUP | Corresponding child of `S` | HKLM Common Desktop, Common Start Menu, Common Programs, Common Startup |
| COMMON_APPDATA, COMMON_DOCUMENTS, COMMON_TEMPLATES, COMMON_FAVORITES | `S\AppData`, `S\Documents`, `S\Templates`, `S\Favorites` | Corresponding HKLM Common value |
| COMMON_PICTURES, COMMON_MUSIC, COMMON_VIDEO / PublicPictures, PublicMusic, PublicVideos | Corresponding child of `S` | Matching supported common values |
| WINDOWS, SYSTEM, FONTS | `C:\WINDOWS`, `C:\WINDOWS\SYSTEM`, `C:\WINDOWS\FONTS` | Compatibility results, not native System paths |
| PROGRAM_FILES, PROGRAM_FILES_COMMON | `C:\Programs`, `C:\Programs\Common Files` | HKLM ProgramFilesDir/CommonFilesDir and matching API defaults |
| DESKTOP namespace, DRIVES, CONTROLS, NETWORK and other virtual-only IDs | Typed namespace/PIDL object; no invented physical directory | SHGetFolderPath fails for IDs lacking a filesystem path; desktop namespace ID can resolve to its documented storage path where that API permits it |

GUID Download/Downloads maps to `P\Downloads` when that API is provided.
Other exported folder IDs keep their documented virtual/error behavior;
unsupported IDs fail explicitly, never fall back to Shared or another user.
Token/default-user lookups require the appropriate authorization and template,
not a newly created anonymous profile. `CSIDL_FLAG_CREATE` is idempotent and
credential-checked. Preserve supported caller-selected folder redirections:
validated expandable `User Shell Folders` locations take precedence over
defaults, their expanded `Shell Folders` shadow updates together, and the
legacy direct `Shell Folders` writes remain observable through a validated
broker update. External redirected storage is reported and left in place.
No registry value grants access the caller did not already have.

`User Shell Folders` defaults use `%USERPROFILE%\...` / `%ALLUSERSPROFILE%\...`
(`REG_EXPAND_SZ`); `Shell Folders` holds the expanded DOS paths (`REG_SZ`).
Refresh the pair and API cache at session start and folder-generation changes.
Do not overwrite arbitrary application registry values containing old paths;
compatibility aliases preserve those references.

### Environment, DOS and old per-profile suffixes

Win32/Win16 sessions receive `USERPROFILE=P`, `ALLUSERSPROFILE=S`,
`APPDATA=P\AppData\Roaming`, `LOCALAPPDATA=P\AppData\Local`,
`TEMP=TMP=P\AppData\Local\Temp`, `HOMEDRIVE=C:` and
`HOMEPATH=\CiukiOS\Users\<name>`. `windir`, `SystemRoot` and `winbootdir`
remain `C:\WINDOWS`. Compatibility PATH retains usable SYSTEM, WINDOWS and
COMMAND entries; native PATH uses System/Commands and System/Applications.
Native HOME remains the personal Documents directory, USERPROFILE/CIUKI_PROFILE
identify the committed root, and TMPDIR points at private Temp. Credentials
and OWNER verify all of these; process-modified strings do not rebind identity.
The kernel, native libc passwd adapters, SSH spawn and Win32 startup must agree.

DOS VMs use real 8.3 forms where their shell/API requires them; `COMSPEC`
continues to reach the unified DOS COMMAND.COM through the compatibility path.
Do not rewrite the embedded DOS disk's `C:` as though it were host C:; record
drive bindings and preserve VM COW/save keys under `P\Settings\DOS` and
exports under `P\Documents\Saves`. Test INT 21h short and LFN operations,
FCB opens and child environment inheritance through the same policy boundary.

Inside each old-root compatibility view also translate the old suffixes:
`Documents/Desktop` -> `Desktop`, `Application Data` -> `AppData/Roaming`,
`Local Settings/Application Data` -> `AppData/Local`, `Local Settings/Temp`
-> `AppData/Local/Temp`, and cache/Cookies/History -> the Local children above.
When present and actually relocated, old `Documents/Pictures`,
`Documents/Music` and `Documents/Videos` map to the respective profile siblings;
the shared equivalents under `/Documents` map to their Shared siblings too.
Old root-level `desktop.cfg`/`desktop.new` from a retained G32 import map to
the chosen Settings records only after resolving any same-named newer records
in preflight. The plan records which object wins; preserve both on conflict.
Keep the source view's logical parent on `..`. Native Settings/DOS and protected
Settings/Registry preserve their contents and access class. This nested
mapping is necessary: redirecting only the old profile root breaks old
shortcuts and saved TEMP/application paths.

## 7. Installed-system migration and update-agent integration

Img49/img50 are input families to qualify, not proof that the owner's actual
disk equals a pristine build. Match installed build identity, ACCOUNT/OWNER
versions, system-volume identity and measured on-disk contents. An unknown or
damaged baseline goes to authenticated recovery. Never require reinstall or
restore a factory image over user data.

### Preflight and dry run

The later SYSTEM update service produces a versioned, hash-bound plan before
changing the installed namespace. A dry run must not create directories,
reserve OWNER names, rewrite INI/registry/shortcuts or arm a pending update.
It reports:

- Installed/from/to build and layout versions, volume identity, account/OWNER
  generations and allocated readable roots (including profiles not yet created).
- Per-object source/destination, kind, size, attributes, timestamps, hash,
  actual SFN, owner/security class, planned operation and inverse. Detect
  unowned/orphan profiles, hidden/system content, destination/SFN/case
  collisions, retained deleted accounts, imported numeric roots and redirects.
- Every old root and nested suffix alias; physical content that would be
  shadowed; link/MRU handling; path-length failures and unresolved decisions.
- Cluster-rounded free space, planned peak, directory/LFN growth, journal,
  metadata slots, package/system rollback, bounded rewrite backups and reserve.
  Use checked arithmetic; do not trust FSInfo alone or count space only freed
  after confirmation. Report both minimum required and measured available.
- Exact blockers and a plan digest. A plan can be staged only after rechecking
  its identities, destination occupancy and generation; stale plans fail.

Prefer a same-volume metadata relocation of each whole profile root, then the
few internal Desktop/AppData directory moves. Keep data clusters, hashes and
metadata; a large save file does not require a second full copy. Cross-volume
moves are not automatic: retain the external redirect or stage a verified
copy on the destination with source intact, sufficient rollback space and an
explicit mapping. Never delete source data before verification/publication.
Do not recurse into aliases, network mounts or foreign media.

### Required recovery primitive before any move

**Today's `fat_rename` is insufficient.** It can durably unlink the source
before publishing the destination and updating parent information. A reboot
may reclaim the detached chain. `fsync` before/after that call and a JSON
progress marker cannot make this power-cut safe.

Add a bounded, typed migration-intent facility, reviewed with the storage and
OWNER leads. Before modifying directory slots, durably record volume/device
identity, sequence, source/destination parent and slot identity, SFN/LFN slot
before/after images, first cluster, size/attributes, directory `..`, destination
capacity reservation, operation/inverse and checksums. Pin the chain against
reclamation and prohibit reuse of those slots until settlement. There must
never be two durable ordinary entries owning the same FAT chain.

Replay happens **at mount before orphan scan/reclamation and before admitting
normal VFS clients**. The journal has a fixed bootstrap location discoverable
without following a directory being moved; it initially stays at the existing
sealed Update location. Use bounded records and preallocated payload extents,
two independently checksummed generation/checkpoint records and the storage
contract's qualified durability barriers. A valid older checkpoint plus the
last prepared intent must be sufficient after a torn final write; CRC/hash
alone does not establish atomicity. Do not move/reclaim the journal's bootstrap
anchor while migration or its rollback is outstanding.

For each intent, validate current slots and chain against recorded identities;
recover the old or new owning entry and parent link, preserving unrelated
entries in the sector. Do not restore a stale whole sector over another
operation. Settle the intent durably before releasing pins. If identity or
both checkpoints are invalid, keep the volume in controlled read-only recovery,
preserve all data and explain the failing step; no panic or PUBLIC fallback.
No allocator repair/reclamation may run first. This storage primitive must
pass its own cut-at-every-write tests before the update agent can use it.

### Transaction states and restart behavior

| Durable state | Work and recovery/rollback obligation |
| --- | --- |
| OLD / PLANNED | Ordinary old kernel/layout; dry-run output only. Aborting has no filesystem effect. |
| BRIDGE_STAGED | Signed code update installs readers for both layout versions plus mount recovery, view resolver and rollback support. Boot and confirm the bridge with the old layout first. A code-only old kernel is no longer a permitted fallback once relocation starts. |
| PREPARED | Recheck hashes/generations/space; drain native, DOS, Win16/32, SSH and background writers; close session handles; reserve all source/destination anchors through OWNER. Write durable operation/inverse log, previous policy/view/account metadata and recovery kernel selection. Reboot into maintenance before moving anything. |
| MOVING | Every profile/system/suffix relocation uses a prepared intent and durable receipt. Reboot replays outstanding intent first, then continues from validated receipts. No interactive logon, installer, account edit or automatic reclaim is admitted. Error selects inverse replay or authenticated recovery; never run a mixed namespace. |
| METADATA_READY | Write new ACCOUNT/OWNER root records, policy rules, view mappings, folder metadata and registry default/shadow updates into detached versioned slots. Verify all moved content, ownership and namespace invariants. They remain unpublished. |
| TRIAL_NEW | One generation selector publishes the coherent layout/account/OWNER/policy/view bundle after all references are durable. Boot only a bridge/new kernel capable of recovering it. Interrupted selector publication chooses a validated complete old or new generation and replays the corresponding operations before logon. |
| CONFIRMED_NEW | Confirm only after the acceptance checks below. Keep old aliases and inverse data/metadata; purge redundant system package copies through the normal confirmed-update policy. Retain the bridge/recovery reader while rollback remains offered. |
| ROLLBACK_REQUESTED / ROLLING_BACK | Quiesce writers and replay inverse intents in reverse dependency order, restoring old folder structure, OWNER roots, views, policy and registry projections as one generation. Only after the old physical layout is restored may an img49/img50-era kernel be selected. Cuts during rollback resume just like forward moves. |

The selector belongs to a bootstrap record readable by the loader/bridge before
moving `System/VMM.ELF`, boot settings, SFC, Update and Rollback. It names a
complete metadata generation; it is not a filesystem rename assumed atomic.
Specify exact two-slot bytes, compatible boot selection and barriers in the
implementation directive, with no public ABI change unless necessary. During
transition the physical old kernel/rollback bootstrap and journal stay pinned;
their new System paths can initially be views. Finish relocation of these last
anchors only in a separately recoverable, confirmed finalization. D4 covers
the minimal fixed boot exception and bridge sequence.

The current `cup=1/2` file allowlist must remain unable to write user data,
settings or arbitrary rename operations. A new explicit signed layout-operation
capability/version is required, matched to supported from/to layout and bridge
build identities, independently checked by the kernel. It invokes the typed
planner above; it is not an unrestricted path pair list, script or permission
to package documents. Make_update/inspect, SFC, SETUP.LST, recovery and driver
services all recognize the new canonical system locations and old aliases.
Refuse unsupported migration packages before staging. Do not hide this
operation in a common-link update or relax the forbidden-prefix list.

### No data loss during rollback

User files move with their directories; current content (including files made
during a new-layout trial) moves back on rollback. A system-package rollback
must never overwrite them from a pre-migration backup. Preserve changed user
metadata and current app registry values; regenerate only managed folder
projections. Back up any exact link/config rewrites in bounded side records,
but restore a backup only if its post-rewrite hash still matches. Otherwise
keep the user's edited version and a compatible alias, reporting the conflict.

Block concurrent account/folder rename/delete and overlapping updates until
the offered layout rollback has been settled. If a later rollback would
encounter a nonempty old-path destination or a post-trial folder split with
name conflicts, preserve both trees in their ownership-protected locations,
produce an explicit conflict manifest, and leave the capable bridge in
recovery. Do not overwrite or merge arbitrary same-named files. An old kernel
cannot be selected while any conflict makes its layout incomplete.

Rollback is offered until explicitly finalized through the update service;
report its retained-space cost. D3 asks for approval of this retention and
maintenance restriction. Repeated boots or a full disk must not implicitly
discard rollback or the last complete data reference.

### Links, recent files and external references

Regenerate builder-owned shared `.lnk` files from the signed catalogue with
new target, icon and working-directory paths. Preserve its ownership ledger,
deleted/foreign link behavior and both public/private provenance sets.
For personal `.lnk`, `.url`, PIF, text configs and MRUs, rewrite only supported,
structured fields with exact old-component matches and a verified backup;
never byte-replace arbitrary files, opaque PIDLs or application databases.
Resolve Shell Link target/relative path/working directory/icon and LinkInfo
consistently, including old SFNs. DDE/PROGMAN-created program groups must use
the folder resolver. Rebuild known shell recent-file indices without changing
their referenced files. Preserve unknown/binary lists unmodified and use the
old aliases, including nested suffix mappings, to keep them working.
Old external shortcuts/removable media references stay valid through those
aliases. Fail visibly on corrupt links; never silently delete them.

## 8. Implementation lanes and ordering

Each lane requires a later written directive and cross-review. Phase 1 stops
after this design, the source inventory, its host tests and the report.

| Order / lane | Deliverable and dependencies | Host gates before integration |
| --- | --- | --- |
| L0: contract review | Resolve D1–D4, classify inventory hits as move/view/retain/reference, define exact layout/journal/selector bytes and old-kernel recovery floor. | Reviewed coverage matrix and dry-run schema; no runtime switch. |
| L1: identity/folder model | Allocation rules, persisted root selection, canonical folder-ID defaults, old-root/suffix alias model, policy-table budgeting. Legacy and new data decode together. | Account rename/collision/device tests; descriptor/OWNER codec round trips; full trie and root-depth tests. |
| L2: storage recovery | Typed intent, reserved chains/slots, mount-before-reclaim replay and rollback of directory moves; bootstrap selector. Requires L0 formats. | Real FAT/VFS fake-media fixtures; cut each data/metadata/barrier event forward and reverse, including torn sectors/checkpoints. |
| L3: common resolver/security | Component views, enumeration, cwd/`..`, SFNs, handle/label identity and invalidation; all native/DOS/Win16/Win32 paths. Depends on L1. | Existing file enforcement, OWNER, DOS identity, process credentials and new view-bypass tests; no PUBLIC fallback. |
| L4: Setup/build/update | New directory maps, SFC/SETUP manifests, tools/commands/boot mapping, dry-run/migration capability, bridge/rollback coordinator. Depends on L1–L3. | Existing provisioning, shell-link and update-package/apply suites plus old->bridge->new and interrupted rollback fixtures. |
| L5: shell/SDK/services | Personal Desktop relocation, localized labels, registry projections, environment/passwd/SSH, common merge, PIF/links/MRU and device/DOS saves. Requires shared resolver contract; may develop alongside L2/L4 using fixtures. | Identity facades, registry broker, native shell/profile, Win16 thunk, DOS and installer path tests. Any public ABI changes update the oracle and generated API reference. |
| L6: integration/qualification (lead) | Confirm bridge in old layout, migrate img49/img50 fixtures, run approved acceptance and installer/game cases, hardware only after the lead's required gates. | All host suites and canonical build run by lead; QEMU/hardware evidence per authorized policy, image SHA-256 and migration-plan digest. Codex does none of those runs in this phase. |

The inventory tool remains a source/validation utility under scripts; no
one-off diagnosis helper or production migration implementation is added now.
Maintain its rule coverage when lanes discover an unrecognized assumption.

## 9. Fixtures and acceptance

Use synthetic or redistributable fixtures reflecting committed real profile
structures from img49 and img50, not an empty directory caricature. Do not
copy private user data or game payloads into tracked fixtures. Include
CiukiUser, CiukiAdministrator, Guest, two ordinary users, dormant accounts,
deleted retained profiles and a G32 import whose old folder differs from uid;
populated nested Documents/Desktop, LFN/SFN collisions, UTF-16 user filenames,
mixed case, hidden/system/read-only files, ordinary and protected registry
data, DOS COW/saves, browser data, Temp and startup/common links. Record hashes,
metadata, ownership and file counts before/after. A separate fixture has an
external redirected folder and foreign entries under each would-be view.

| Case | Required result / evidence |
| --- | --- |
| A1 Fresh install | Bundled system content only under CiukiOS except reviewed bootstrap interfaces; readable allocated profile roots; native Desktop/Start Menu/settings use native folders. English physical names with localized labels; changing language leaves disk names and API paths unchanged. |
| A2 Dry run | Two runs on unchanged state yield the same plan/digest; zero disk/OWNER/registry writes. Exact space/blocked-path report; changed generation/hash invalidates staging. |
| A3 Allocation | Alice/alice duplicate, reserved DOS devices, 31-byte login, occupied long/SFN fallback, built-ins, account rename/recreation and malformed old records exercise the rules in section 4. No changed uid/password/SID or transferred ownership. |
| A4 Migration | Each img49/img50 fixture migrates once and again idempotently; same user content/hash/attributes/time, same-volume file clusters retained, skeleton Temp ready before first application. Interrupted restart never exposes mixed-generation profiles. |
| A5 Power cut | Enumerate every write/flush/receipt/selector event of forward and inverse operations; cut once at each boundary and inject torn writes to both records and sector metadata. Replay before orphan scan, then converge; no lost/reused chain, dual owner, incorrect `..`, orphan LFN accepted, or FAT-copy divergence. Repeat cuts during resume/rollback, not only a clean first attempt. |
| A6 Space/failure | Test one cluster below/at/above each computed peak, directory growth, 0-byte file, >4 GiB planning overflow, read-only/failed flush, stale volume identity, damaged journal/hash, full metadata table and disconnected redirects. Nothing mutates on failed preflight; later errors resume/roll back or remain in explained recovery without panic. |
| A7 Isolation | Owner/other/Guest/admin/SYSTEM checks through canonical, old-root, old-SFN, SYSTEM32, `/Documents`, relative and mixed-slash/case paths; `..`, ancestor rename, malicious caller environment/registry, stale handles/labels, cross-volume aliases and alias cycles cannot bypass SECRET/SEALED/OWNER. |
| A8 Shell APIs | CSIDL/known-folder, PIDL/physical distinctions, A/W and Win16 ordinal 134 buffers (zero, short, exact, sufficient), token/default lookup and creation flags. Both registry key families and env agree; private Temp and common locations stay distinct. Supported redirections survive migration. |
| A9 Installer lifecycle | Lead runs real authorized Win16 InstallShield 3, Win32 InstallShield 5 and MSI directory-query scenarios, INI read/write/direct reopen, NE/PE SYSTEM DLL discovery/version/replacement, reboot file operations, machine/per-user install, repair and uninstall. Include explicit attempts to write `WINDOWS\new-app-dir` and legacy profile paths; accepted writes survive reboot and aliases, denied writes report access correctly. Missing DAT/import functionality blocks that case. |
| A10 DOS/game lifecycle | Unified COMMAND.COM, COMSPEC/PATH, 8.3 and LFN enumeration/open/rename/delete/FCB, child env and vm drive mapping; open existing saves, make a new save and export. Launch a game whose basedir is cwd through a migrated shortcut; record actual resource/save reads and writes. |
| A11 Links/MRU/common merge | Existing shared and personal links, Unicode target/SFN, working directory and icon, modified/deleted/catalogue/foreign links, DDE groups, recent documents and opaque lists work. New links target native folders; old references still resolve with the same owner. No duplicated Desktop items. |
| A12 Rollback with live data | Edit/save/create files and preferences after new-layout logon, then request rollback; all current user bytes survive. Inject a destination conflict and edits to rewritten links; retain both, report and withhold old-kernel boot until complete. Cut every inverse step and repeat rollback idempotently. |
| A13 Recovery/boot | Rollback selection during every migration state, loader fallback, Safe Mode, Setup repair and missing/corrupt metadata select a capable bridge and complete namespace, never an incapable old kernel. New update packages reject unsupported layouts before touching user data. SFC checks the canonical set and recognizes compatibility views. |

These are future implementation gates, not completed tests. No phase 1 code
implements a migration, junction, new API, package capability or boot change.
Acceptance must record actual binaries/images and plan hashes, not only a
successful mock or a directory-string assertion.

## 10. Decisions for lead/owner review

| ID | Proposed default | Decision needed before implementation |
| --- | --- | --- |
| D1 Profile names | Existing login grammar; readable stored spelling; keep folder on ordinary account rename; deterministic uid suffix only for imported reserved/colliding names; no automatic alias expiry. | Approve stability versus automatically renaming the folder with the account, and the visible exceptional suffix. |
| D2 Native/common/program locations | System Commands/Applications under CiukiOS; shared launcher roots administrator-managed; `/Documents` keeps shared meaning; third-party `Programs`, `Program Files` view; AppData Roaming/Local split. | Approve these exact physical names and handling of ambiguous legacy shared/personal data before the planner classifies it. |
| D3 Rollback lifetime | Keep bridge reader, alias table and inverse metadata until explicit update-service finalization; maintenance blocks account/layout changes that cannot be reversed losslessly. | Approve retention/finalization policy and supported conflict-recovery procedure. No time-based deletion or silent loss of rollback. |
| D4 Storage/boot/package contract | Typed recoverable moves before orphan reclamation, a coherent generation selector, confirmed bridge-first update and minimal fixed bootstrap ABI exceptions. Keep cup=1/2 exclusions intact; version a migration capability. | Lead must approve exact on-disk record/boot placement and cross-review the storage/OWNER/update design before production code. If fixed root boot names must also disappear, loader/bootstrap redesign is required before this plan can switch. |

The native-root owner decision itself is settled. Primary-source research does
not resolve these CiukiOS policy choices. Phase 1 makes them reviewable and
leaves production behavior unchanged.
