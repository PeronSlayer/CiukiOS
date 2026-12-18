# Native layout contract, revision 1 (L0)

This delivers [fx-nativelayout-l0](../directives/fx-nativelayout-l0.md) on
phase 1 commit 737b1952f. The lead's D1–D4 amendments supersede the open
decisions in [native-filesystem-layout](native-filesystem-layout.md).
L0 changes no production pathname, policy capacity, loader, update parser or
public ABI. These are private disk formats. L1–L5 require lead review.

## Binding choices and research

Allocate the readable profile folder once, with stored account spelling.
Ordinary rename keeps it. Imported device/colliding names use the approved
eight-hex uid suffix; an occupied fallback blocks migration. Aliases never
expire automatically. English physical components, Italian display resources,
System Commands/Applications, Shared, AppData Roaming/Local and third-party
`/Programs` are the approved phase 1 names.

These primary sources were rechecked; they bind compatibility behavior,
not CiukiOS private wire bytes or evidence of a successful migration:

| Source | Decision checked against the repository |
| --- | --- |
| [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl), [SHGetFolderPath](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha) | Separate personal/common identities, real-folder results, authorized creation and current/default/token lookup. `sdk/win32/shell/folders.c` and `apps/w32srv/storage.c` must use one committed map. |
| [Microsoft Known Folders](https://learn.microsoft.com/en-us/windows/win32/shell/known-folders) | Map implemented GUID facades to the same IDs; Vista machinery is not a Windows 98 requirement. |
| [Microsoft Shell Folders history](https://devblogs.microsoft.com/oldnewthing/20031103-00/?p=41973/) | Keep expanded registry shadows coherent; strings cannot establish OWNER authority. |
| [Microsoft Windows 3.0 SDK GetWindowsDirectory](https://www.pcjs.org/documents/books/mspl13/win/w3sdkr1/#getwindowsdirectory), Microsoft text mirrored by PCjs | Preserve Win16 widths, ANSI buffer/length semantics and a usable Windows directory. |
| [Microsoft GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya), [GetSystemDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemdirectorya) | Keep `C:\WINDOWS` and `C:\WINDOWS\SYSTEM` results. NT Terminal Services behavior does not describe Win9x DOS. |
| [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf), Microsoft publication mirrored by MIT | Preserve owning SFN, LFN ordinal/checksum and directory parent links. FAT has no junction or atomic cross-parent move. Current `fat.c` removes the source first. |
| [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file) | Reserve devices and both folded long/actual short aliases; never assume `~1`. |
| [Microsoft desktop.ini](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini) | Localized labels are presentation; trusted resources do not rename disk components. |
| [Microsoft INI lookup](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa) | Relative INI names and direct opens stay coherent in Windows compatibility storage. |
| [Microsoft WindowsFolder](https://learn.microsoft.com/en-us/windows/win32/msi/windowsfolder), [SystemFolder](https://learn.microsoft.com/en-us/windows/win32/msi/systemfolder) | Installer properties describe usable paths, not just strings. This is not InstallShield 3/5 evidence. |
| [id Software WinQuake](https://github.com/id-Software/Quake/blob/master/WinQuake/sys_win.c#L661) | Preserve working directories and relative game resource/save lookup. |

The supplied read-only Windows 98 Resource Kit at main-clone `build/rskt` was
checked: `wrkc07_3.htm:12–52` (profile content), `wrkc10_7.htm:57–96` (case,
LFN/SFN aliases and path limits). No book text or private payload is copied.
Phase 1 installer observations remain old-layout evidence. Private Temp must
exist before starting an installer.

## Folder IDs and projections

[config/native-layout-folders.json](../../config/native-layout-folders.json)
is the normative machine-readable table. Positive u32 IDs are immutable;
deleted IDs remain reserved. They are not CSIDL numbers, GUIDs or permissions.
`P` is the committed profile, `S=/CiukiOS/Shared`, `Y=/CiukiOS/System`,
`OLD` an explicit historical OWNER-bound profile. Native slash paths project
to DOS paths with the mounted system drive, persisted case and backslashes.
UID is never parsed from a component.

Italian resource keys are trusted display metadata. `-` means no projection.
The API column omits CSIDL_/FOLDERID_ prefixes. Registry values below belong
under HKCU/HKLM `Software\Microsoft\Windows\CurrentVersion\Explorer` in both
`User Shell Folders` (expandable defaults) and `Shell Folders` (expanded
shadow). ProgramFilesDir/CommonFilesDir instead live directly under HKLM
`Software\Microsoft\Windows\CurrentVersion`. Windows/system/fonts APIs return
their compatibility spellings, not the physical backing path.

`view_kind` is enumeration metadata: `machine` identifies machine compatibility
folders and bundled applications; `data` identifies user/shared aliases and
other links (including profile templates). The generated target-prefix table
classifies built-in and marker views; session/user views always remain data
links and unknown targets default to data. DOS/Win32 wildcard searches list
machine views and omit data views, while exact data-view names still resolve.
Native browsers retain aliases with link annotations; recursive walkers skip
them. Physical session placeholders receive the same treatment. See
[the view policy and primary sources](../validation/fx-viewpolicy.md).

<!-- folder-table -->

| ID / key | Physical path | English display | Italian resource / display | Owner/policy | Compatibility spellings | CSIDL / known folder | Registry / environment | View kind |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 `VOLUME` | `/` | System volume | `folder.volume` / Volume di sistema | ROOT | - | - / - | -; - | data |
| 2 `NATIVE` | `/CiukiOS` | CiukiOS | `folder.native` / CiukiOS | SEALED | - | - / - | -; - | data |
| 3 `USERS` | `/CiukiOS/Users` | Users | `folder.users` / Utenti | PROFILES | `/Windows/Profiles` | - / - | -; - | data |
| 4 `PROFILE` | `P` | User profile | `folder.profile` / Profilo utente | PROFILE | `/Windows/Profiles/<committed-old-name>` | PROFILE / Profile | -; USERPROFILE, CIUKI_PROFILE, HOMEDRIVE, HOMEPATH | data |
| 5 `DESKTOP` | `P/Desktop` | Desktop | `folder.desktop` / Desktop | PROFILE | `OLD/Documents/Desktop` | DESKTOPDIRECTORY / Desktop | HKCU:Desktop; - | data |
| 6 `DOCUMENTS` | `P/Documents` | Documents | `folder.documents` / Documenti | PROFILE | - | PERSONAL / Documents | HKCU:Personal; HOME | data |
| 7 `SAVES` | `P/Documents/Saves` | Saved games | `folder.saves` / Salvataggi | PROFILE | - | - / - | -; - | data |
| 8 `PICTURES` | `P/Pictures` | Pictures | `folder.pictures` / Immagini | PROFILE | `OLD/Documents/Pictures` | MYPICTURES / Pictures | HKCU:My Pictures; - | data |
| 9 `MUSIC` | `P/Music` | Music | `folder.music` / Musica | PROFILE | `OLD/Documents/Music` | MYMUSIC / Music | HKCU:My Music; - | data |
| 10 `VIDEOS` | `P/Videos` | Videos | `folder.videos` / Video | PROFILE | `OLD/Documents/Videos` | MYVIDEO / Videos | HKCU:My Video; - | data |
| 11 `DOWNLOADS` | `P/Downloads` | Downloads | `folder.downloads` / Download | PROFILE | - | - / Downloads | -; - | data |
| 12 `START_MENU` | `P/Start Menu` | Start Menu | `folder.start_menu` / Menu Avvio | PROFILE | - | STARTMENU / StartMenu | HKCU:Start Menu; - | data |
| 13 `USER_PROGRAMS` | `P/Start Menu/Programs` | Programs | `folder.user_programs` / Programmi | PROFILE | - | PROGRAMS / Programs | HKCU:Programs; - | data |
| 14 `STARTUP` | `P/Start Menu/Programs/StartUp` | Startup | `folder.startup` / Esecuzione automatica | PROFILE | - | STARTUP / Startup | HKCU:Startup; - | data |
| 15 `APPDATA` | `P/AppData` | Application data | `folder.appdata` / Dati applicazioni | PROFILE | - | - / - | -; - | data |
| 16 `ROAMING` | `P/AppData/Roaming` | Roaming application data | `folder.roaming` / Dati applicazioni mobili | PROFILE | `OLD/Application Data` | APPDATA / RoamingAppData | HKCU:AppData; APPDATA | data |
| 17 `LOCAL` | `P/AppData/Local` | Local application data | `folder.local` / Dati applicazioni locali | PROFILE | `OLD/Local Settings/Application Data` | LOCAL_APPDATA / LocalAppData | HKCU:Local AppData; LOCALAPPDATA | data |
| 18 `TEMP` | `P/AppData/Local/Temp` | Temporary files | `folder.temp` / File temporanei | PROFILE | `OLD/Local Settings/Temp` | - / - | -; TEMP, TMP, TMPDIR | data |
| 19 `USER_LOGS` | `P/AppData/Local/CiukiOS/Logs` | Logs | `folder.user_logs` / Registri | PROFILE | - | - / - | -; - | data |
| 20 `CACHE` | `P/AppData/Local/Temporary Internet Files` | Internet cache | `folder.cache` / Cache Internet | PROFILE | `OLD/Temporary Internet Files` | INTERNET_CACHE / InternetCache | HKCU:Cache; - | data |
| 21 `COOKIES` | `P/AppData/Local/Cookies` | Cookies | `folder.cookies` / Cookie | PROFILE | `OLD/Cookies` | COOKIES / Cookies | HKCU:Cookies; - | data |
| 22 `HISTORY` | `P/AppData/Local/History` | History | `folder.history` / Cronologia | PROFILE | `OLD/History` | HISTORY / History | HKCU:History; - | data |
| 23 `FAVORITES` | `P/Favorites` | Favorites | `folder.favorites` / Preferiti | PROFILE | - | FAVORITES / Favorites | HKCU:Favorites; - | data |
| 24 `RECENT` | `P/Recent` | Recent | `folder.recent` / Recenti | PROFILE | - | RECENT / Recent | HKCU:Recent; - | data |
| 25 `SENDTO` | `P/SendTo` | SendTo | `folder.sendto` / Invia a | PROFILE | - | SENDTO / SendTo | HKCU:SendTo; - | data |
| 26 `TEMPLATES` | `P/Templates` | Templates | `folder.templates` / Modelli | PROFILE | - | TEMPLATES / Templates | HKCU:Templates; - | data |
| 27 `NETHOOD` | `P/NetHood` | NetHood | `folder.nethood` / Risorse di rete | PROFILE | - | NETHOOD / NetHood | HKCU:NetHood; - | data |
| 28 `PRINTHOOD` | `P/PrintHood` | PrintHood | `folder.printhood` / Stampanti | PROFILE | - | PRINTHOOD / PrintHood | HKCU:PrintHood; - | data |
| 29 `USER_SETTINGS` | `P/Settings` | Settings | `folder.user_settings` / Impostazioni | PROFILE | - | - / - | -; - | data |
| 30 `USER_REGISTRY` | `P/Settings/Registry` | Registry | `folder.user_registry` / Registro | SECRET | - | - / - | -; - | data |
| 31 `RESTART` | `P/Settings/Restart` | Restart state | `folder.restart` / Stato riavvio | SECRET | - | - / - | -; - | data |
| 32 `USER_DOS` | `P/Settings/DOS` | DOS state | `folder.user_dos` / Stato DOS | PROFILE | - | - / - | -; - | data |
| 33 `SHARED` | `/CiukiOS/Shared` | Shared | `folder.shared` / Condivisi | PROGRAM | `/Windows/Profiles/All Users` | - / - | -; ALLUSERSPROFILE | data |
| 34 `COMMON_DESKTOP` | `S/Desktop` | Desktop | `folder.common_desktop` / Desktop | PROGRAM | `/Windows/Desktop`, `/Documents/Desktop` | COMMON_DESKTOPDIRECTORY / PublicDesktop | HKLM:Common Desktop; - | data |
| 35 `COMMON_START_MENU` | `S/Start Menu` | Start Menu | `folder.common_start_menu` / Menu Avvio | PROGRAM | `/Windows/Start Menu` | COMMON_STARTMENU / CommonStartMenu | HKLM:Common Start Menu; - | data |
| 36 `COMMON_PROGRAMS` | `S/Start Menu/Programs` | Programs | `folder.common_programs` / Programmi | PROGRAM | - | COMMON_PROGRAMS / CommonPrograms | HKLM:Common Programs; - | data |
| 37 `COMMON_STARTUP` | `S/Start Menu/Programs/StartUp` | Startup | `folder.common_startup` / Esecuzione automatica | PROGRAM | - | COMMON_STARTUP / CommonStartup | HKLM:Common Startup; - | data |
| 38 `COMMON_DOCUMENTS` | `S/Documents` | Documents | `folder.common_documents` / Documenti | SHARED | `/Documents` | COMMON_DOCUMENTS / PublicDocuments | HKLM:Common Documents; - | data |
| 39 `COMMON_PICTURES` | `S/Pictures` | Pictures | `folder.common_pictures` / Immagini | SHARED | - | COMMON_PICTURES / PublicPictures | HKLM:CommonPictures; - | data |
| 40 `COMMON_MUSIC` | `S/Music` | Music | `folder.common_music` / Musica | SHARED | - | COMMON_MUSIC / PublicMusic | HKLM:CommonMusic; - | data |
| 41 `COMMON_VIDEOS` | `S/Videos` | Videos | `folder.common_videos` / Video | SHARED | - | COMMON_VIDEO / PublicVideos | HKLM:CommonVideo; - | data |
| 42 `COMMON_FAVORITES` | `S/Favorites` | Favorites | `folder.common_favorites` / Preferiti | SHARED | - | COMMON_FAVORITES / Favorites | HKLM:Common Favorites; - | data |
| 43 `COMMON_TEMPLATES` | `S/Templates` | Templates | `folder.common_templates` / Modelli | SHARED | - | COMMON_TEMPLATES / CommonTemplates | HKLM:Common Templates; - | data |
| 44 `COMMON_APPDATA` | `S/AppData` | Application data | `folder.common_appdata` / Dati applicazioni | SHARED | - | COMMON_APPDATA / ProgramData | HKLM:Common AppData; - | data |
| 45 `SYSTEM` | `/CiukiOS/System` | System | `folder.system` / Sistema | PROGRAM | `/System` | - / - | -; - | machine |
| 46 `COMMANDS` | `Y/Commands` | Commands | `folder.commands` / Comandi | PROGRAM | `/Windows/COMMAND` | - / - | -; - | machine |
| 47 `APPLICATIONS` | `Y/Applications` | Applications | `folder.applications` / Applicazioni | PROGRAM | `/Programs/<bundled-entry>` | - / - | -; - | machine |
| 48 `SERVICES` | `Y/Services` | Services | `folder.services` / Servizi | SEALED | `/System/Services` | - / - | -; - | machine |
| 49 `DRIVERS` | `Y/Drivers` | Drivers | `folder.drivers` / Driver | SEALED | `/System/Drivers` | - / - | -; - | machine |
| 50 `SETTINGS` | `Y/Settings` | Settings | `folder.settings` / Impostazioni | PROGRAM | `/System/Settings` | - / - | -; - | machine |
| 51 `SECURITY` | `Y/Security` | Security | `folder.security` / Sicurezza | SECRET | `/System/Security` | - / - | -; - | machine |
| 52 `REGISTRY` | `Y/Registry` | Registry | `folder.registry` / Registro | SECRET | `/System/Registry` | - / - | -; - | machine |
| 53 `ASSETS` | `Y/Assets` | Assets | `folder.assets` / Risorse | PROGRAM | `/System/Assets` | - / - | -; - | machine |
| 54 `ICONS` | `Y/Icons` | Icons | `folder.icons` / Icone | PROGRAM | `/System/Icons` | - / - | -; - | machine |
| 55 `FONTS` | `Y/Fonts` | Fonts | `folder.fonts` / Caratteri | PROGRAM | `/System/Fonts` | - / - | -; - | machine |
| 56 `LOCALE` | `Y/Locale` | Locale | `folder.locale` / Lingue | PROGRAM | `/System/Locale` | - / - | -; - | machine |
| 57 `LICENSES` | `Y/Licenses` | Licenses | `folder.licenses` / Licenze | PROGRAM | `/System/Licenses` | - / - | -; - | machine |
| 58 `SOUNDS` | `Y/Sounds` | Sounds | `folder.sounds` / Suoni | PROGRAM | `/System/Sounds` | - / - | -; - | machine |
| 59 `CURSORS` | `Y/Cursors` | Cursors | `folder.cursors` / Puntatori | PROGRAM | `/System/Cursors` | - / - | -; - | machine |
| 60 `WALLPAPERS` | `Y/Wallpapers` | Wallpapers | `folder.wallpapers` / Sfondi | PROGRAM | `/System/Wallpapers` | - / - | -; - | machine |
| 61 `HARDWARE` | `Y/Hardware` | Hardware | `folder.hardware` / Hardware | SEALED | `/System/hwids` | - / - | -; - | machine |
| 62 `FIRMWARE` | `Y/Firmware` | Firmware | `folder.firmware` / Firmware | PROGRAM | `/System/Firmware` | - / - | -; - | machine |
| 63 `SYSTEM_CACHE` | `Y/Cache` | Cache | `folder.system_cache` / Cache | PROGRAM | `/System/Cache` | - / - | -; - | machine |
| 64 `LOGS` | `Y/Logs` | Logs | `folder.logs` / Registri | SECRET | `/System/Logs` | - / - | -; - | machine |
| 65 `UPDATE` | `Y/Update` | Update | `folder.update` / Aggiornamenti | SEALED | `/System/Update` | - / - | -; - | machine |
| 66 `ROLLBACK` | `Y/Rollback` | Rollback | `folder.rollback` / Ripristino | SEALED | `/System/Rollback` | - / - | -; - | machine |
| 67 `SYSBCKUP` | `Y/SysBckup` | SysBckup | `folder.sysbckup` / Backup registro | SECRET | `/System/SysBckup` | - / - | -; - | machine |
| 68 `SYSTEM_TEMP` | `Y/Temp` | Temp | `folder.system_temp` / File temporanei | PROGRAM | `/tmp` | - / - | -; - | machine |
| 69 `SPOOL` | `Y/Spool` | Spool | `folder.spool` / Coda di stampa | PROGRAM | `/Windows/SPOOL` | - / - | -; - | machine |
| 70 `DOS` | `Y/DOS` | DOS | `folder.dos` / DOS | SEALED | `/System/DOS` | - / - | -; - | machine |
| 71 `WIN16` | `Y/Win16` | Win16 | `folder.win16` / Win16 | PROGRAM | `/System/Win16` | - / - | -; - | machine |
| 72 `WIN32` | `Y/Win32` | Win32 | `folder.win32` / Win32 | PROGRAM | `/System/Win32` | - / - | -; - | machine |
| 73 `WEB` | `Y/Web` | Web | `folder.web` / Web | PROGRAM | `/System/Web` | - / - | -; - | machine |
| 74 `NETSURF` | `Y/NetSurf` | NetSurf | `folder.netsurf` / NetSurf | PROGRAM | `/System/NetSurf` | - / - | -; - | machine |
| 75 `RESCUE` | `Y/Rescue` | Rescue | `folder.rescue` / Soccorso | PROGRAM | `/System/Rescue` | - / - | -; - | machine |
| 76 `DEFAULT_PROFILE` | `Y/Profiles/Default` | Default | `folder.default_profile` / Profilo predefinito | PROGRAM | `/Windows/Profiles/Default` | - / - | -; - | data |
| 77 `COMPAT_WINDOWS` | `Y/Compat/Windows` | Windows compatibility | `folder.compat_windows` / Compatibilità Windows | PROGRAM | `/Windows` | WINDOWS / Windows | -; windir, SystemRoot, winbootdir | machine |
| 78 `COMPAT_SYSTEM` | `Y/Compat/Windows/SYSTEM` | SYSTEM | `folder.compat_system` / Sistema compatibile | PROGRAM | `/Windows/SYSTEM` | SYSTEM / System | -; - | machine |
| 79 `COMPAT_FONTS` | `Y/Compat/Windows/FONTS` | FONTS | `folder.compat_fonts` / Caratteri compatibili | PROGRAM | `/Windows/FONTS` | FONTS / Fonts | -; - | machine |
| 80 `COMPAT_INF` | `Y/Compat/Windows/INF` | INF | `folder.compat_inf` / Informazioni installazione | PROGRAM | `/Windows/INF` | - / - | -; - | machine |
| 81 `COMPAT_HELP` | `Y/Compat/Windows/HELP` | HELP | `folder.compat_help` / Guida | PROGRAM | `/Windows/HELP` | - / - | -; - | machine |
| 82 `COMPAT_MEDIA` | `Y/Compat/Windows/MEDIA` | MEDIA | `folder.compat_media` / Contenuti multimediali | PROGRAM | `/Windows/MEDIA` | - / - | -; - | machine |
| 83 `COMPAT_CURSORS` | `Y/Compat/Windows/CURSORS` | CURSORS | `folder.compat_cursors` / Puntatori compatibili | PROGRAM | `/Windows/CURSORS` | - / - | -; - | machine |
| 84 `COMPAT_COMMAND` | `Y/Compat/Windows/COMMAND` | COMMAND | `folder.compat_command` / Comandi DOS compatibili | PROGRAM | `/Windows/COMMAND` | - / - | -; COMSPEC | machine |
| 85 `PROGRAM_FILES` | `/Programs` | Programs | `folder.program_files` / Programmi | PROGRAM | `/Program Files` | PROGRAM_FILES / ProgramFiles | HKLM:ProgramFilesDir; - | machine |
| 86 `COMMON_FILES` | `/Programs/Common Files` | Common Files | `folder.common_files` / File comuni | PROGRAM | `/Program Files/Common Files` | PROGRAM_FILES_COMMON / ProgramFilesCommon | HKLM:CommonFilesDir; - | machine |
| 87 `BOOT` | `/` | Boot interfaces | `folder.boot` / Interfacce di avvio | SEALED | `/BOOT.CFG`, `/CIUKILDR` | - / - | -; - | data |
| 88 `RECYCLE` | `/RECYCLER` | Recycle Bin | `folder.recycle` / Cestino | RECYCLERS | `/RECYCLED` | - / - | -; - | data |
| 89 `PUBLIC` | `/<unmanaged-root>` | Unmanaged data | `folder.public` / Dati non gestiti | PUBLIC | - | - / - | -; - | data |
| 90 `MODULES` | `Y/Modules` | Modules | `folder.modules` / Moduli | SEALED | `/System/Modules` | - / - | -; - | machine |

Template lookup substitutes Y/Profiles/Default for P under authorization;
SYSTEM has no personal profile. HOME is personal Documents; USERPROFILE and
CIUKI_PROFILE are P. HOMEDRIVE/HOMEPATH describe the mounted drive/root.
Native PATH uses Commands/Applications. Compatibility PATH retains working
WINDOWS/SYSTEM/COMMAND entries; COMSPEC executes unified DOS COMMAND.COM,
never a renamed ELF. User Shell Folders defaults expand USERPROFILE/
ALLUSERSPROFILE; TEMP/TMP/TMPDIR use private Temp. Caller strings cannot
rebind credentials. Supported broker-validated external redirections remain.

**fx-instexit amendment (lead decision 2026-11-27).** The sentence above is
the native block (the kernel launch, native programs: unchanged). A Win32
program of a native-layout logon session reads TMP and TEMP as
`C:\WINDOWS\TEMP`, and `GetTempPath` answers `C:\WINDOWS\TEMP\`, as on
Windows 98 (Resource Kit chapter 5: "The default Windows 98 environment
includes the following: tmp=c:\windows\temp temp=c:\windows\temp"; chapter
7 lists the contents of a Windows 98 user profile folder, with no temporary
folder). It is the same directory: the WINDOWS TEMP view below selects the
committed session user's private Temp. `sdk/win32/services/start.c` converts
a TMP/TEMP that names that private Temp in the native spelling and supplies
the value when the name is absent; any other inherited value, a Win32
parent's own block and TMPDIR are passed as before; a layout-0 profile
session keeps its private spelling (it has no such view). The desktop's
`%TEMP%`/`%TMP%` expansion of a registered command follows the same rule.
Record: `docs/validation/fx-instexit.md`, Round 2.

SYSTEM32 is an explicit compatible module view, not a new GetSystemDirectory
default or WOW64. Resolve NE/PE same-name conflicts without replacing one
with the other. WINDOWS TEMP, Application Data, cache/Cookies/History,
Recent/Favorites/SendTo/Templates select the committed session user.
Unknown installer-created WINDOWS descendants persist in compatibility
backing. SPOOL and CRASH use the existing native service classifications.
DAT import/export remains an acceptance gate; no fake DAT hive or raw CRG
disclosure. Virtual-only folder IDs retain typed namespace/PIDL semantics;
filesystem path queries fail where no real folder exists.

Persist nested OLD suffix aliases: Documents/Desktop -> P/Desktop,
Application Data -> Roaming, Local Settings/Application Data -> Local,
Local Settings/Temp -> private Temp, and relocated Pictures/Music/Videos,
cache/Cookies/History. Map legacy desktop.cfg/desktop.new only after conflict
resolution. `/Documents` stays shared; its Desktop child has its own alias.
Ambiguous ownership or divergent common Desktop objects block preflight.
Old bundled Programs entries need exact aliases/name reservations; redirecting
all of Programs would collide with retained third-party installations.

One resolver below native/Win16/Win32/DOS/remote access matches complete folded
components and actual SFNs. Bound expansion to 16 views and 32 logical path
components per lookup, rejecting cycles at publication. Check both source
and target traversal under the same credentials before processing `..`.
At a view root `..` returns the logical parent. Enumerate once; explicit
views cannot hide foreign physical entries without a preflight decision.
Handles retain object identity; a generation change invalidates path/label/
folder caches. Missing bindings fail closed, never PUBLIC.

## Complete policy and measured capacity

[config/native-layout-policy.json](../../config/native-layout-policy.json)
is the entire static prefix set. Ancestors of anchors cannot be replaced.
PUBLIC on intermediate trie nodes means inherit. uid/admin/Guest permission
semantics remain those in `security_policy.c:242–278`.

<!-- policy-table -->
| Canonical prefix | Kind |
| --- | --- |
| `/RECYCLER` | RECYCLERS |
| `/RECYCLED` | LEGACY_BIN |
| `/CiukiOS` | SEALED |
| `/CiukiOS/Users` | PROFILES |
| `/CiukiOS/System` | PROGRAM |
| `/CiukiOS/System/Security` | SECRET |
| `/CiukiOS/System/Services` | SEALED |
| `/CiukiOS/System/Drivers` | SEALED |
| `/CiukiOS/System/Registry` | SECRET |
| `/CiukiOS/System/Settings` | PROGRAM |
| `/CiukiOS/System/Logs` | SECRET |
| `/CiukiOS/System/Settings/Hardware` | SEALED |
| `/CiukiOS/System/Settings/ShellLinks` | SEALED |
| `/CiukiOS/System/Settings/users.dat` | SECRET |
| `/CiukiOS/System/Settings/users.new` | SECRET |
| `/CiukiOS/System/Settings/users.lock` | SECRET |
| `/CiukiOS/System/PAGEFILE.SWP` | SECRET |
| `/CiukiOS/System/VMM.ELF` | SEALED |
| `/CiukiOS/System/BOOT.CFG` | SEALED |
| `/CiukiOS/System/SFC.LST` | SEALED |
| `/CiukiOS/System/Update` | SEALED |
| `/CiukiOS/System/Rollback` | SEALED |
| `/CiukiOS/System/SETUP.LST` | SEALED |
| `/CiukiOS/System/SFC.CMP` | SEALED |
| `/CiukiOS/System/SysBckup` | SECRET |
| `/CiukiOS/System/DOS` | SEALED |
| `/CiukiOS/System/Hardware` | SEALED |
| `/CiukiOS/System/Compat/Windows` | PROGRAM |
| `/CiukiOS/System/Compat/Windows/USER.CRG` | SECRET |
| `/CiukiOS/System/Profiles/Default` | PROGRAM |
| `/CiukiOS/System/Applications` | PROGRAM |
| `/CiukiOS/System/Applications/setup` | SEALED |
| `/CiukiOS/Shared` | PROGRAM |
| `/CiukiOS/Shared/Desktop` | PROGRAM |
| `/CiukiOS/Shared/Start Menu` | PROGRAM |
| `/CiukiOS/Shared/Documents` | SHARED |
| `/CiukiOS/Shared/Pictures` | SHARED |
| `/CiukiOS/Shared/Music` | SHARED |
| `/CiukiOS/Shared/Videos` | SHARED |
| `/CiukiOS/Shared/Favorites` | SHARED |
| `/CiukiOS/Shared/Templates` | SHARED |
| `/CiukiOS/Shared/AppData` | SHARED |
| `/Programs` | PROGRAM |
| `/Program Files` | PROGRAM |
| `/CIUKILDR` | SEALED |
| `/BOOT.CFG` | SEALED |
| `/System` | SEALED |
| `/System/Update` | SEALED |

The 46 rules require **49 nodes including node zero**. At 48 the production
policy_rule_add refuses ENOSPC and restores the pre-call count. The minimal
capacity is 49; L0 leaves the runtime at 48. L1 must change it before native
policy admission. Target i686 measurements: sizeof(policy_rule)=68,
sizeof(policy_volume)=3304 at 48 and 3372 at 49. Cost is **68 bytes per
policy_volume**, plus **2 bytes** in policy_rule_add's automatic u16 node
array. No per-account rule array. Host x86-64 padding is measured separately.
L1 lead amendment: the runtime capacity is **64 nodes**. The 49-node minimum
remains an admission test; 48 must refuse atomically. The target measurements
are 68-byte rules, 4392-byte volumes and a 128-byte automatic node array at
64, versus 3304/96 bytes at 48: **1088 resident bytes per volume and 32 stack
bytes** additional. Host x86-64 volume size at 64 is 4400 bytes. Only the
legacy table is installed by production initialization.

Round 3 amendment (fx-layout R3-1): the pinned bootstrap anchor `/System`
(loader inputs, `Update`, `Rollback`) is SEALED, so the set is **47 rules and
50 nodes**; the 64-node capacity and the measured structure sizes above are
unchanged.

fx-isoresize Round 2 adds the SEALED `/CiukiOS/System/fatresz` executable:
**48 rules and 51 nodes**. Capacity and resident/stack sizes stay unchanged.
The legacy table now uses 42 nodes with OWNER present (including the
previous Point and Print addition and both pre-mount helper load paths).

fx-updatedist round 8 adds the SEALED `/System/Update` node, layout 1's
physical update folder (the folder `/System/Update` and
`/CiukiOS/System/Update` are views onto), so that `policy_child` makes its
entries but `NATIVE.LAY` SECRET on layout 1 too: **49 rules and 52 nodes**.
Capacity and resident/stack sizes stay unchanged.

This is not measured free hardware memory or authority to change memory
limits. The host experiment also records the installed legacy table count.
That table uses 37 nodes with the system-volume OWNER store present. Host
x86-64 policy_volume sizes are 3312/3384 at capacities 48/49; their 72-byte
padding delta is not the i686 cost.

Semantic rules below consume no extra trie nodes and are mandatory:

- Users children require committed ACCOUNT/OWNER allocation (PROFILE).
  Unknown/missing/contradictory records deny admission; retained deleted
  roots and aliases remain reserved to their original identity.
- PROFILE/Settings/Registry and Settings/Restart are SECRET.
  USER.CRG/SYSTEM.CRG and .0/.1 slots are SECRET in profile roots and
  compatibility Windows backing, including SFN access.
- System HWPROF.CFG, DOSBOOT.CFG, DOS, SFC.PND/SFC.PNT/SFC.CPN are SEALED.
  System/Settings performance.cfg, hwprofiles.cfg, ipx.cfg, clock.cfg,
  power.cfg, accel*.cfg and driver-declared attempt files are SEALED.
  Resolve by folder/parent identity: current root-depth node_named and
  Windows checks cannot be reused unchanged.
- View anchors and source/target ancestors are SYSTEM-maintained.
  Only one generation's table is installed, never a legacy/native union.
  Pinned old bootstrap objects cannot be reached as ordinary raw backing.
- Shared data preserves SHARED/creator labels. Shared Desktop/Start Menu
  catalogue content is PROGRAM. Imported writable foreign files require a
  protected per-object exception map preserving prior shared/creator access.
  L3 must qualify it before L4 stages such a move, or preflight blocks it.
  This is not a per-path trie expansion.
- Unmanaged roots retain PUBLIC plus existing OWNER creator checks;
  unavailable OWNER denies access. Readonly/removable/recycle rules remain.
  Games, foreign volumes and DOS drive bindings are not implicitly migrated.

Ordinary System children inherit PROGRAM; ordinary profile children inherit
PROFILE. CiukiOS/Users/System anchors remain SYSTEM-maintained; the System
PROGRAM subtree retains current administrator installation semantics.

## Disk format and placement

### L1 implementation research and boundary

The L1 reader checks the sources above against the existing ACCOUNT v2 and
OWNER checkpoint v1/v2 codecs. ACCOUNT has no path field: the immutable CAFR
table and CBND digests bind its identity to the OWNER path rather than changing
ACCOUNT bytes. Native generation readers remain private and uninstalled;
the existing legacy validators and writers keep their original defaults.
The credential-bound folder lookup is a location query, not a path-policy
authorization or a registry/environment setter. L3 supplies view traversal.

[Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
requires folded long-name and actual short-name reservations and device-name
rejection. Allocation therefore queries the actual directory/reservation
provider for both namespaces, never predicts an SFN. Ordinary renames retain
the allocation; deleted allocations remain reserved. Imported device/collision
names use only the approved eight-hex uid suffix.
[CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl) and
[SHGetFolderPath](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha)
support stable personal/common identities; native folder IDs stay separate
from API numbers and missing identity fails closed.
[desktop.ini guidance](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini)
supports presentation metadata without changing physical paths. The supplied
Resource Kit `wrkc07_3.htm:12–52` and `wrkc10_7.htm:57–96` were checked in
place for profile contents, case preservation, unique aliases and path limits.
No Resource Kit text is copied. The remaining compatibility sources above
continue to constrain later lanes; L1 changes no Windows API result.

L1's private handoff is `acct_layout_generation`: its caller supplies sealed,
immutable CBND and six referenced blobs, an expected volume/transaction/
generation, and a bounded allocator. It verifies the ACCOUNT codec, either
CIUKIOWN v1 or CIUKIOCP v1/v2, CAFR ownership/digests and table envelopes before
returning a borrowed `nl_generation`. The caller retains the blobs and excludes
generation changes for the entire lookup. This metadata result is not mount
admission: L2 verifies durable selection, L3 verifies views/object exceptions,
and L6 owns activation. No live service calls this preparation API in L1.
`acct_layout_allocate` requires the actual collision-checked SFN from its
directory/reservation provider; it emits CAFR bytes without choosing a durable
publication protocol. L2/L4 supply that protocol. Renames keep the original
CAFR login/folder allocation even when ACCOUNT's current login changes.

The root-depth and buffer audit keeps the following gates explicit:

| Current caller | L1 result / later activation prerequisite |
| --- | --- |
| ACCOUNT `codec`, `service`, `store`, `migration`, `enrollment`, `recovery`, `owner_kernel` | Existing `u` + eight-hex root allocation and 18-byte legacy prefix checks stay layout-zero-only. The new reader never feeds native paths into those writers. PROFILE's 64-byte root and 96-byte Documents result fit the 55-byte maximum allocated root plus suffix/NUL. Staging/tree joins already return errors at their 520-byte limit. |
| OWNER `wire`, `store`, `checkpoint` | Legacy entry points retain their validators. Explicit detached layout-aware request codecs accept native paths; snapshot validation joins them to CAFR without loading/publishing the live store. OWNER root transactions are single-component unmanaged roots, not profile-prefix parsers. |
| `proc/security.c:profile_template` | The 112-byte descriptor and zero-tailed 64-byte path stay unchanged. Its numeric/hex legacy syntax gate remains closed to native sessions pending the L3/L5 credential-bound integration. |
| `proc/spawn.c`, `vm/dos_identity.c`, `drivers/joystick_storage.c` | Remote synthetic numeric root, DOS profile prefix and joystick prefix are retained blockers for L3/L5; they are not made authoritative by accepting new record syntax. |
| `apps/desktop/profile.h`, SDK/service consumers | The 18-byte prefix tests, 96/128-byte root/settings buffers, private Temp/Logs suffixes and environment bounds remain on the classified L5 checklist. New location queries use bounded 160-byte outputs; the maximum approved root is 55 bytes and no suffix is truncated. |

The classified inventory covers all new definition/reader lines as retained
private metadata and records the unchanged legacy consumers separately. The
location query rejects missing, reserved, retired or foreign-user allocations;
it does not infer an OWNER key from a login, path, translated label or env var.

All integers are unsigned little-endian. UTF-8 strings are NUL terminated
with zero tails; byte limits include NUL. Login grammar remains ASCII
`[A-Za-z0-9_-]{1,31}`. Paths are canonical absolute native paths, no drives,
dot components, trailing slash or manufactured SFNs. Short names are exact
11 raw directory bytes. Every unlisted/reserved byte is zero. No native C
struct is serialized. Sequence/generation counters must never wrap.

Every record has this envelope:

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | Magic in the record table |
| 4 | 2 | Version 1; refuse unknown versions |
| 6 | 2 | Header size 64 |
| 8 | 4 | Exact total record bytes |
| 12 | 4 | Flags zero; refuse unknown bits |
| 16 | 8 | Nonzero monotonically increasing sequence |
| 24 | 8 | Nonzero existing system-volume identity |
| 32 | 8 | Transaction; zero only for baseline bundle/table records |
| 40 | 8 | Nonzero coherent metadata generation |
| 48 | 4 | CRC-32 of whole record, with this field zero |
| 52 | 4 | Payload span: last body field end minus 64, including body holes |
| 56 | 8 | Reserved zero |

CRC is standard reflected IEEE polynomial 0xedb88320, as zlib.crc32;
CRC32("123456789")=0xcbf43926. SHA-256 is 32 raw bytes. Neither checksum
provides atomicity/authentication; SYSTEM controls the sealed backing and
update signatures authorize operations.

Placement relative to the existing physical `/System/Update`:

| File | Content |
| --- | --- |
| NLAY/SELECT.0 and SELECT.1 | Each preallocated 512-byte CLAY in separate sector/chain |
| NLAY/CHECK.0 and CHECK.1 | Each preallocated 512-byte CJCP, separate sector/chain |
| NLAY/INTENT.0 and INTENT.1 | Redundant preallocated 65536-byte CINT copies |
| NLAY/LOG0 and LOG1 | Redundant preallocated immutable CINT sequences; at most 4096 intents; actual required space reserved in preflight |
| NLAY/G<16-lowercase-hex>/BUNDLE | Immutable 4096-byte CBND for the selected generation |
| Same directory: ACCOUNT, OWNER, ALIASES, FOLDERS, POLICY, PROJ | The six referenced snapshots/tables |

The canonical identity is UPDATE, initially a view onto this pinned physical
anchor. Resolve/reserve chains and actual short aliases in bridge preparation;
mount recovery must discover these without traversing a moving directory.
Root BOOT.CFG and CIUKILDR stay. Today's CIUKILDR also searches physical
/System/VMM.ELF, /System/BOOT.CFG and /System/Rollback/System/VMM.ELF:
pin these until recovery/finalization is qualified; new paths are initially
views. L4 may add validated selector reading to the existing loader, without
a general loader redesign or changed root names.

Finalizing this anchor requires a separately qualified native-anchor reader,
no pending intent/offered inverse depending on it, and durable publication of
new bootstrap selection through the same two-slot protocol. Until then keep
the physical legacy anchor. Space pressure, elapsed time or repeated boots
cannot implicitly delete aliases, inverse records or the recovery reader.

### Amendment 2026-11-15 (fx-layout-exec): the journal is the move journal only

Lead decisions of 2026-11-15 (11:20 and 12:00) and the executor lane
(`docs/validation/fx-layout-exec.md`) change this section as follows.

- `NLAY` holds SELECT.0/1, CHECK.0/1, INTENT.0/1, LOG0 and LOG1 and nothing
  else. The generation directory, the CBND bundle and the CTBL/CALI/CAFR/
  CPOL/CPRJ tables are retired: they are neither written nor read. The views
  are the rows of the sealed marker `/System/Update/NATIVE.LAY`; the profile
  roots are OWNER's committed records.
- Selector `bundle_sha256` (offset 96) is the SHA-256 of the marker bytes;
  it is verified against `NATIVE.LAY` whenever a layout-1 selector is opened
  or published. `bridge_sha256` (160) is the digest of the run identity
  (volume, ACCOUNT and OWNER generations, update identity) and
  `recovery_sha256` (192) the digest of the run record `MIGRATE.RUN`; the two
  path fields name `/System/VMM.ELF` and that record. The loader reads none
  of these.
- Checkpoint `log_sha256` (136) is a chain: SHA-256("") for an empty log,
  then SHA-256(previous || record) per appended intent.
- A rollback intent may carry `inverse_sequence` 0: it returns an object
  created during the trial, which has no forward record.
- The trigger is the sealed request `MIGRATE.REQ` written by the update agent
  when it confirms an update whose manifest carries
  `capability=layout-migration=nlm1`; cup=3 and the `nlplan-1` plan file are
  retired. `plan_sha256` is the digest of the kernel's `nlmove-1` dry run.

The record tables below for alias, allocation, table, policy, projection and
bundle are kept as the historical L0 text only.

### Exact record fields

The host-only wire oracle is
[scripts/native_layout_schema.py](../../scripts/native_layout_schema.py).
Offsets include the envelope. All remaining bytes to record end are zero.
Envelope identity fields are repeated to check each record's offsets.

<!-- wire-table -->

| Record | Magic | Bytes |
| --- | --- | --- |
| selector | CLAY | 512 |
| checkpoint | CJCP | 512 |
| intent | CINT | 65536 |
| alias | CALI | 512 |
| allocation | CAFR | 512 |
| table | CTBL | 512 |
| policy | CPOL | 512 |
| projection | CPRJ | 512 |
| bundle | CBND | 4096 |

| Record | Offset | Bytes | Field |
| --- | --- | --- | --- |
| selector | 16 | 8 | `sequence` |
| selector | 24 | 8 | `volume` |
| selector | 32 | 8 | `transaction` |
| selector | 40 | 8 | `generation` |
| selector | 64 | 4 | `layout` |
| selector | 68 | 4 | `recovery_floor` |
| selector | 72 | 4 | `state` |
| selector | 76 | 4 | `direction` |
| selector | 80 | 8 | `journal_sequence` |
| selector | 88 | 8 | `previous_generation` |
| selector | 96 | 32 | `bundle_sha256` |
| selector | 128 | 32 | `plan_sha256` |
| selector | 160 | 32 | `bridge_sha256` |
| selector | 192 | 32 | `recovery_sha256` |
| selector | 224 | 64 | `kernel_path` |
| selector | 288 | 64 | `recovery_path` |
| checkpoint | 16 | 8 | `sequence` |
| checkpoint | 24 | 8 | `volume` |
| checkpoint | 32 | 8 | `transaction` |
| checkpoint | 40 | 8 | `generation` |
| checkpoint | 64 | 4 | `from_layout` |
| checkpoint | 68 | 4 | `to_layout` |
| checkpoint | 72 | 4 | `state` |
| checkpoint | 76 | 4 | `direction` |
| checkpoint | 80 | 8 | `pending_sequence` |
| checkpoint | 88 | 8 | `settled_sequence` |
| checkpoint | 96 | 4 | `inverse_count` |
| checkpoint | 100 | 4 | `intent_count` |
| checkpoint | 104 | 32 | `plan_sha256` |
| checkpoint | 136 | 32 | `log_sha256` |
| checkpoint | 168 | 32 | `bundle_sha256` |
| intent | 16 | 8 | `sequence` |
| intent | 24 | 8 | `volume` |
| intent | 32 | 8 | `transaction` |
| intent | 40 | 8 | `generation` |
| intent | 64 | 4 | `operation` |
| intent | 68 | 4 | `inverse_operation` |
| intent | 72 | 4 | `status` |
| intent | 76 | 4 | `patch_count` |
| intent | 80 | 8 | `owner_key` |
| intent | 88 | 8 | `locator` |
| intent | 96 | 4 | `first_cluster` |
| intent | 100 | 4 | `file_size` |
| intent | 104 | 4 | `source_parent` |
| intent | 108 | 4 | `target_parent` |
| intent | 112 | 8 | `reservation` |
| intent | 120 | 8 | `inverse_sequence` |
| intent | 128 | 160 | `source_path` |
| intent | 288 | 160 | `target_path` |
| intent | 448 | 32 | `object_sha256` |
| intent | 480 | 32 | `patches_sha256` |
| intent | 512 | 62720 | `patches` |
| alias | 16 | 8 | `sequence` |
| alias | 24 | 8 | `volume` |
| alias | 32 | 8 | `transaction` |
| alias | 40 | 8 | `generation` |
| alias | 64 | 160 | `source_path` |
| alias | 224 | 160 | `target_path` |
| alias | 384 | 4 | `uid` |
| alias | 388 | 4 | `folder_id` |
| alias | 392 | 8 | `owner_key` |
| alias | 400 | 8 | `owner_generation` |
| alias | 408 | 8 | `source_volume` |
| alias | 416 | 8 | `target_volume` |
| alias | 424 | 4 | `scope` |
| alias | 428 | 4 | `alias_flags` |
| allocation | 16 | 8 | `sequence` |
| allocation | 24 | 8 | `volume` |
| allocation | 32 | 8 | `transaction` |
| allocation | 40 | 8 | `generation` |
| allocation | 64 | 4 | `uid` |
| allocation | 68 | 4 | `state` |
| allocation | 72 | 8 | `owner_key` |
| allocation | 80 | 8 | `owner_generation` |
| allocation | 88 | 8 | `account_generation` |
| allocation | 96 | 12 | `sid` |
| allocation | 108 | 32 | `login_at_allocation` |
| allocation | 140 | 41 | `folder_name` |
| allocation | 181 | 11 | `short_name` |
| allocation | 192 | 64 | `root_path` |
| allocation | 256 | 64 | `old_root_path` |
| allocation | 320 | 32 | `account_sha256` |
| table | 16 | 8 | `sequence` |
| table | 24 | 8 | `volume` |
| table | 32 | 8 | `transaction` |
| table | 40 | 8 | `generation` |
| table | 64 | 4 | `record_magic` |
| table | 68 | 4 | `count` |
| table | 72 | 4 | `record_bytes` |
| table | 80 | 8 | `data_bytes` |
| table | 88 | 32 | `data_sha256` |
| policy | 16 | 8 | `sequence` |
| policy | 24 | 8 | `volume` |
| policy | 32 | 8 | `transaction` |
| policy | 40 | 8 | `generation` |
| policy | 64 | 160 | `path` |
| policy | 224 | 4 | `kind` |
| policy | 228 | 4 | `scope` |
| policy | 232 | 4 | `uid` |
| policy | 240 | 8 | `owner_key` |
| policy | 248 | 8 | `owner_generation` |
| policy | 256 | 32 | `object_sha256` |
| projection | 16 | 8 | `sequence` |
| projection | 24 | 8 | `volume` |
| projection | 32 | 8 | `transaction` |
| projection | 40 | 8 | `generation` |
| projection | 64 | 4 | `uid` |
| projection | 68 | 4 | `folder_id` |
| projection | 72 | 4 | `scope` |
| projection | 80 | 160 | `path` |
| bundle | 16 | 8 | `sequence` |
| bundle | 24 | 8 | `volume` |
| bundle | 32 | 8 | `transaction` |
| bundle | 40 | 8 | `generation` |
| bundle | 64 | 64 | `accounts_path` |
| bundle | 128 | 32 | `accounts_sha256` |
| bundle | 160 | 8 | `accounts_bytes` |
| bundle | 168 | 64 | `owners_path` |
| bundle | 232 | 32 | `owners_sha256` |
| bundle | 264 | 8 | `owners_bytes` |
| bundle | 272 | 64 | `aliases_path` |
| bundle | 336 | 32 | `aliases_sha256` |
| bundle | 368 | 8 | `aliases_bytes` |
| bundle | 376 | 64 | `allocations_path` |
| bundle | 440 | 32 | `allocations_sha256` |
| bundle | 472 | 8 | `allocations_bytes` |
| bundle | 480 | 64 | `policy_path` |
| bundle | 544 | 32 | `policy_sha256` |
| bundle | 576 | 8 | `policy_bytes` |
| bundle | 584 | 64 | `projections_path` |
| bundle | 648 | 32 | `projections_sha256` |
| bundle | 680 | 8 | `projections_bytes` |

CBND's six 104-byte descriptors are ordered accounts, owners, aliases,
allocations, policy, projections: path64, SHA25632, u64 bytes. The account and
owner blobs keep their existing versioned codecs (`apps/accounts/codec.c`,
`src/kernel/fs/owner_{wire,store,checkpoint}.c`); these are references to
snapshots, not reinterpretations of their bytes. L1 must validate their
generation/digest agreement before publication. Credentials/SIDs/uids stay.

The other four descriptors reference CTBL followed by exactly count records,
without trailing bytes. record_magic is CALI/CAFR/CPOL/CPRJ,
record_bytes=512, data_bytes=count*512. data_sha256 covers ordered record
bytes. CBND's descriptor digest covers the entire table including CTBL.
Every contained record must share the envelope volume/transaction/generation.
Empty tables are legal; zero allocation/OWNER metadata cannot authorize logon.

CAFR state: 1 active, 2 retained-deleted, 3 reserved allocation before profile
materialization. login_at_allocation stores original spelling, not a renamed
login. folder_name <=40 bytes; root_path <=63. sid is the existing three u32
machine words. account_sha256 binds the matching ACCOUNT snapshot. Both LFN
and SFN reservations persist; another account cannot inherit a retired key.

CALI scope: 1 machine/global (uid/key zero for nonpersonal folders), 2 fixed
OWNER-bound user (nonzero key), 3 session-relative template. Scope 3 target
uses the literal component {profile}, substituted from authenticated allocation
only; no environment expansion. Bind actual source/target volume identities.
alias_flags bit 0 is a tombstone (deny; no target traversal), bit 1 a suffix
override; reject other bits. Sort by folded source path, scope, uid, owner key.
Longest complete-component match wins. Missing/mismatched identities, cycles,
duplicate keys or unexplained physical shadowing withhold admission.
Retained SFNs that no longer exist physically get explicit aliases.
Tombstones never permit reassigning an old spelling to another owner.

CPOL kind matches private policy_kind enum PUBLIC=0 through DENY=14.
The complete policy is the table above plus semantic child protections.
CPOL scope 1 is a static prefix: uid/key/owner_generation/object_sha256 are
zero. Scope 2 is a retained object exception, restricted to SHARED=7 or
CREATOR=8 with a nonzero retained key, owner generation and object proof.
For SHARED uid is zero; for CREATOR it is the recorded creator. Bind the
path to the resolved live object's proof before granting the exception;
replacement, alias or ancestor rename cannot transfer it. These records
share the POLICY table but occupy a separate bounded object map (maximum
4096 records, preflight rejects overflow), not trie nodes. They cannot grant
PROGRAM trust or weaken SECRET/SEALED/PROFILE. L3 must qualify persistence,
lookup and stale-proof refusal before admitting imported foreign launchers.
At 512 bytes per on-disk CPOL record, 4096 exceptions occupy 2097152 bytes
plus the table header/prefix records. L0 mandates no resident 4096-element
array; L3 must measure its chosen bounded index/cache before allocation.
CPRJ scope: 1 per-user, 2 common (uid zero); folder_id selects an immutable
ID, path its broker-validated default/redirect. It drives the managed
registry/environment projections before logon, not whole-hive rollback.
Application values and external redirected data remain intact.

CLAY layout: 0 legacy, 1 native. recovery_floor=1 means the qualified bridge
capability, not a build number. Kernel digests hash executable bytes, not SFC
identities. kernel_path/recovery_path are physical bootstrap paths <=63 bytes
that require no view resolution. bundle_sha256 binds the full CBND in the
selected generation. previous_generation retains its inverse bundle.
journal_sequence identifies the durable checkpoint authorizing this selection.

CLAY and CJCP share these states:

| Value | State | Admission / recovery |
| --- | --- | --- |
| 1 | OLD | Complete legacy, no outstanding move |
| 2 | BRIDGE_STAGED | Confirm bridge on legacy layout before arming relocation |
| 3 | PREPARED | Writers drained, reservations/inverse space durable, maintenance only |
| 4 | MOVING | Replay before reclaim or clients |
| 5 | METADATA_READY | New detached bundle validated; maintenance only |
| 6 | TRIAL_NEW | Publish coherent native generation |
| 7 | CONFIRMED_NEW | Acceptance passed; retain inverse/aliases |
| 8 | ROLLBACK_REQUESTED | Drain/reserve inverse destinations |
| 9 | ROLLING_BACK | Reverse dependency order with current user bytes |
| 10 | FINALIZED | Explicit update-service decision; no offered inverse |

direction: 0 idle, 1 forward, 2 inverse. L4 rejects contradictory state/
direction/layout combinations. CJCP from_layout=0/to_layout=1 even during
inverse replay. pending_sequence is zero or the one immutable armed CINT.
settled_sequence marks the last durable receipt. intent_count/inverse_count
are <=4096. The log hash covers the entire referenced prefix in both copies;
the checkpoint cannot refer beyond verified durable records.

### Typed intent payload and write protocol

CINT status=1 (immutable PREPARED); completion is a new CJCP, not a record
rewrite. operation=inverse_operation: 1 relocation, 2 destination capacity
growth, 3 planned managed-metadata rewrite. Inverse records describe the
reverse placement; inverse_sequence references the original intent. The internal
planner verifies typed folder IDs, proof/OWNER binding, first cluster/size,
parents and lease. Package-supplied arbitrary path pairs/scripts are forbidden.
source_parent/target_parent are real directory first clusters; the system
root uses its actual cluster. locator is retained identity, reservation a
nonzero OWNER lease, not guessed FAT inode numbers.

The original intent supplies inverse placement/dependencies, not permission
to restore stale user metadata. After a native trial, construct and durably
arm a new inverse CINT from the same retained live object's current chain,
size, attributes and timestamps. Its inverse_sequence binds the original
forward record; its before/after sectors describe the current inverse move.
Then cuts during that inverse replay this newly prepared record. All current
user files, including post-trial creations, move with their directories;
never copy a pre-trial backup over them. object_sha256 is the retained
identity proof, not an assertion that mutable user content never changed.
Recheck current content separately for any managed rewrite. Restore a link/
configuration backup only when its recorded post-rewrite hash still matches;
otherwise preserve the edited version and its alias, reporting the conflict.
Occupied inverse destinations preserve both protected trees and withhold an
old kernel. Account/folder renames/deletions and overlapping layout updates
stay fenced while their offered inverse cannot be preserved losslessly.

patch_count=1..56. Each active patches entry is exactly 1120 bytes; unused
entries/tail are zero. patches_sha256 covers only patch_count*1120 bytes.

| Patch offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 8 | Unique nonzero absolute device LBA, within the bound volume |
| 8 | 4 | Role: 1 directory slots, 2 parent link, 3 FAT capacity, 4 FSInfo hint |
| 12 | 4 | Sector bytes=512; other geometries refuse migration v1 |
| 16 | 64 | Byte mask; bit i%8 of byte i/8 reserves sector byte i |
| 80 | 16 | Reserved zero |
| 96 | 512 | Before-sector evidence |
| 608 | 512 | After-sector evidence |

Every changed byte must be masked. L2 restricts masks to validated SFN/LFN
slots, `..`, directory growth/zeroing and exact FAT/FSInfo fields of that
typed operation. Reject duplicate/out-of-volume LBAs and identity changes.
Unmasked before/after bytes must agree. Replay modifies only reserved bytes
after verifying other live bytes still match; never restore a stale sector
over unrelated data. Unexpected unrelated changes mean controlled read-only
recovery. Qualified atomic-sector cuts must converge. Arbitrary torn-sector
damage outside reserved bytes may need authenticated recovery; checksums
cannot recover already destroyed data outside the operation.

A move covers all SFN/LFN slots and parent links. Source owner removal and
barrier precede destination owner publication: zero or one durable owning
SFN, never two. Capacity growth is separate bounded typed work covering all
FAT copies and zeroed directory allocation. More than 56 sector patches must
split before mutation into bounded independently invertible operations or
preflight refuses. FSInfo is never space/ownership authority.

A barrier is the qualified storage-contract barrier including FAT/directory
and device-cache durability, not merely file close. Order:

1. Revalidate occupancy, aliases, identities, chain and space; pin chains,
   sectors/slots and destination reservations against allocation/reclamation.
2. Write, flush and verify both INTENT copies and both append-only inverse
   logs; barrier. Write inactive CJCP with pending_sequence and log hash;
   flush/barrier/read-validate. Only then modify filesystem sectors.
3. Apply masked changes with ordered barriers and single SFN ownership.
   Uncertain I/O exits normal admission and reopens through replay. Verify
   content/chain/parent/OWNER evidence.
4. Publish inactive CJCP with settled_sequence/pending_sequence=0; flush,
   barrier and verify. Then release transient pins; retain inverse records
   and protected rollback destinations until finalization.
5. Write detached metadata/tables and CBND; flush/barrier/verify all digests.
   Publish only inactive CLAY, flush/barrier/verify. Never overwrite the last
   valid slot in the same publication.

Newest valid sequence wins; no wrapping. Equal sequence with different bytes,
foreign volume, unknown version or invalid dependency/hash means controlled
read-only recovery. A previous checkpoint plus prepared intent must recover
source or destination before orphan scan. An older selector after a torn
publication cannot allow old logon immediately: replay/invert to its complete
generation first. If both records are invalid, preserve logs/chains and deny
ordinary mount. No panic, reclaim-first, incapable-kernel or PUBLIC fallback.
The host codec proves bytes/rejections, not mount replay or power-cut safety.

## Recovery floor and update capability

| Kernel family | Complete legacy | Moving/mixed | Native |
| --- | --- | --- | --- |
| img49/img50 / floor 0 | Only after verified complete physical rollback and legacy ACCOUNT/OWNER | Forbidden | Forbidden |
| Qualified floor 1 bridge | Verify journal, then boot | Maintenance replay/inverse before reclaim | Require complete matching bundle/views/metadata/kernel hashes |
| Future kernel | Explicit floor-1/layout-0 support while inverse offered | Same | Explicit floor-1/layout-1 support |

The old reader need not understand these records: it must never be selected
once PREPARED is durable. The bridge update qualifies primary/fallback
readers and confirms a legacy boot before arming migration. All boot menu,
automatic fallback, Safe Mode and repair paths obey the floor; old system
rollback stays fenced. Missing records imply baseline OLD only before any
migration was armed and after proving complete legacy roots/ACCOUNT/OWNER
and absence of journal evidence. Missing/corrupt armed records mean recovery.
The lead assigns actual floor-1 executable hashes at qualification; there is
no invented future build ID. Foreign boot/repair tools bypass this enforcement.

A qualified kernel advertises exact ASCII `layout-migration=nlm1`.
Migration packages retain CUP1 framing and ECDSA-P256/SHA-256, but use
**cup=3** so current parsers reject them. A capability in cup=1/2 is unsafe
because those parsers tolerate unknown keys. cup=1/2 allowlists/exclusions
remain unchanged and never grant relocation or user/settings payload writes.
A native-aware agent also checks resolved canonical/view targets.

The migration-only manifest is ASCII/LF in exactly this order, no duplicate/
unknown keys, file records or payload bytes:

```text
cup=3
version=<existing build version string>
created=<actual UTC ISO-8601 time from signing tool>
base_image_sha256=<64 lowercase hex or unknown>
base_identity=<64 lowercase hex installed SFC identity>
target_identity=<64 lowercase hex confirmed bridge SFC identity>
capability=layout-migration=nlm1
layout_schema=1
layout_from=0
layout_to=1
recovery_floor=1
bridge_sha256=<64 lowercase hex executable digest>
recovery_sha256=<64 lowercase hex executable digest>
system_volume=<16 lowercase hex nonzero identity>
account_generation=<nonzero u64 decimal, no leading zero>
owner_generation=<nonzero u64 decimal, no leading zero>
plan_sha256=<64 lowercase hex local dry-run plan digest>
operation=profile-layout-v1
```

Code updates precede this request: target_identity must equal the confirmed
bridge base_identity. Kernel verification independently checks signature,
capability/floor, build/executable/volume/account/OWNER matches and recomputed
plan digest before staging/reservation. No wildcard base, user-file payload,
arbitrary rename list, script or common-link loophole. Unsupported agents
refuse before staging. Make_update/inspect display capability and refusal
reason. Existing manifest/signature/container size limits still apply.
Rollback/finalization are authenticated update-service actions.

## Dry-run plan and inventory gate

The internal plan schema is `nlplan-1`: UTF-8 JSON, sorted keys, compact
comma/colon separators, ASCII escaping, one terminal LF, no floats/NaN.
Its SHA-256 is external, not embedded in the hashed object. Reject unknown/
duplicate keys and unsupported versions. All counters use checked u64; FAT
sizes are u32. This is a lane schema, not an implemented L0 planner.

Required top-level fields: schema; volume; machine_sid (three u32);
installed_identity; bridge_sha256; recovery_sha256; from_layout=0;
to_layout=1; account_generation; owner_generation; allocations; operations;
aliases; projections; space; blockers. Digests are lowercase 64-hex; volume
16-hex. allocations are uid-sorted CAFR logical records, excluding envelope;
aliases/projections use the corresponding body fields, path strings as UTF-8,
other raw bytes as lowercase hex.

Each dependency-ordered operation has ordinal, operation (1..3),
source_folder_id, target_folder_id, uid, owner_key, locator, source_volume,
target_volume, source_path, target_path, source_sfn, target_sfn (22 hex),
attributes, timestamps (raw FAT date/time words), first_cluster, file_size,
content_sha256, inverse_ordinal, patch_sector_count, reservation_bytes,
dependencies (earlier ordinals). Never derive uid/key from paths. Cross-volume
work blocks unless an authenticated redirect/copy decision preserves source
and sufficient inverse space.

space fields: cluster_bytes, available_clusters (measured from FAT),
metadata_clusters, destination_growth_clusters, journal_clusters,
inverse_clusters, package_rollback_clusters, rewrite_backup_clusters,
reserve_clusters, peak_required_clusters. Blockers name code, path, ownership
identity and required resolution. Count dormant/deleted profiles, LFN growth,
both logs/copies, bounded link rewrite backups and actual retained rollback
space; never count source clusters only freed after confirmation. Recheck
identities, occupancy, hashes/generations and space immediately before
staging. Identical state yields identical plan bytes. Dry run creates no
directory, reservation, pending update or registry/OWNER mutation.

The gate is `scripts/native_layout_inventory.py --check-classes --summary`.
[config/native-layout-classes.json](../../config/native-layout-classes.json)
contains explicit assessments grouped by file/action/folder IDs. Fingerprints
are SHA-256 of ASCII compact JSON `[exact line text, ordered tags]`; occurrence
count is binding, stored line numbers advisory. No runtime inference or
catch-all. New/changed/extra occurrences and stale removed entries fail.
Changing the snapshot needs lane review.

move means native backing/consumer follows folder IDs; view retains a usable
compatibility spelling; retain preserves format/bootstrap/identity spelling;
reference is incidental vocabulary, documentation, upstream/translated text
or test infrastructure. Multi-target lines require caller review, not merging
permission. Personal/shared and bundled/third-party ambiguity blocks preflight.
A reference's folder ID denotes its contract context, not a relocation target.

Tests, historical src/com/floppy, imported test specs and optional docs remain
visible separate buckets outside the source gate. Explicitly excluded
definition inputs are the inventory, wire oracle and class/folder/policy
manifests, avoiding recursive self-inventory; contract tests cover them.
The phase 1 lexical limitations remain: unrecognized indirect/computed paths
need caller audits. A green gate proves classification coverage of observed
hits, not production migration, API completeness or installer compatibility.
