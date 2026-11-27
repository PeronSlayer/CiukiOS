# fx-iconaudit: icon and Start menu audit (2026-11-19)

Directive: [docs/directives/fx-iconaudit.md](../directives/fx-iconaudit.md). Owner
report (test build a92b2aa0): in Start > Programs > Accessories > System Tools,
Files, Backup, Disk Cleanup, Disk Defragmenter and Drive Converter (FAT32) all
showed the same brown Files cabinet; Clipboard Viewer, Log Viewer, Hardware
Report, Resource Meter and System Monitor showed icons that do not say what the
program is; Programs mixed user programs with developer and demo entries and
ended with "More... Open Folder".

## Causes found in the code

| Symptom | Cause |
| --- | --- |
| Backup, Disk Cleanup, Disk Defragmenter, Drive Converter show the Files cabinet | The seeded shortcuts target `/Programs/files --disk-tool=<name>`; `customize_io.h sh_item_icon` and `fileicon.c target_icon` took the icon from the target program only (`program:files`). The built-in menu drew all four as `drive-harddisk`. |
| ScanDisk, Disk Management (and the hidden Disk Maintenance) share `drive-harddisk`; Solitaire and FreeCell share `applications-games`; Briefcase is the plain folder | Shared subjects accepted in `icon_map.c` (fx-icons, fx-diskmgmt) and pinned by `test_icons.py`. |
| Log Viewer, Resource Meter, System Monitor, System Information, Registry Editor unclear | Haiku supplements (Server_Syslog, App_Chart, App_Pulse, Prefs_Devices, App_ResourceEdit) whose subjects do not read as the program at 16 px. |
| Program icons equal to file-type, device or applet icons | Media Player = `.avi`, Music Player = `.wav`, Image Viewer = `.png`, CD Player = CD-ROM drive, DOS Box = floppy drive, Welcome = Notifications applet, Task Manager = Performance applet, Hardware Report = Add New Hardware applet, Direct Cable Connection = Network applet, Phone Dialer = Telephony applet, libc smoke test = Drivers applet, DOS games = Game controllers applet. |
| Ciuki Demo, Lua, Control Panel, Printers, Task Manager, DCC, Serial Terminal, Telnet, Media Player, Music Player at the Programs root | `customize_runtime.inc custom_seed` mapped only the categories accessories, system-tools, developer and games to folders; every other category (programs, communications, entertainment) went to the root. Sound Recorder and Network Neighborhood and Sharing had no `programs[]` row and went to Developer. |
| "More... Open Folder" | `sh_folder_scan` stopped at 24 entries per folder (`SH_FOLDER_ITEMS`) and `custom_folder_items` added the overflow row; the cluttered root had more than 24 entries. |
| English names in an Italian session | Seeded shortcut and folder names are English labels on disk and were shown as they are. |

## Research

- Windows 98 Resource Kit (owner's media, `build/rskt`): "Start, point to
  Programs, Accessories, System Tools, and then click Drive Converter (FAT32)"
  (wrkc10_9); Maintenance Wizard and Scheduled Tasks (wrkc27_2); Sound Recorder
  and Volume Control under Accessories > Entertainment (wrkc12_2, wrkc12_5);
  HyperTerminal and Phone Dialer under Accessories > Communications (wrkc21_2);
  "The Start menu and menus displayed by Windows Explorer are now custom
  scrolling menus. This allows you to have more menu commands than fit on the
  screen" (wrkapph_5), so there is no overflow entry. Control Panel and Printers
  are under Start > Settings; Windows Update and Help are on the Start menu.
- [Tango Icon Theme 0.8.90](https://tango.freedesktop.org/releases/) (Public
  Domain, pinned in `assets/icons/upstream`) and the
  [freedesktop Icon Naming Specification](https://specifications.freedesktop.org/icon-naming/latest/)
  for `utilities-system-monitor`, `start-here`, `drive-harddisk`, `edit-clear`,
  `system-search` and the other names used below.
- Display names for files kept under a fixed on-disk name: Windows' desktop.ini
  `LocalizedFileNames` / `LocalizedResourceName` (described in
  [SANS ISC, "Desktop.ini as a post-exploitation tool"](https://isc.sans.edu/diary/Desktop.ini+as+a+post-exploitation+tool/25912);
  Microsoft names their role for localized folder names in
  [this June 2026 support note](https://support.microsoft.com/topic/f105e47a-3bfb-4e64-b757-767cfcdce07a)).
  CiukiOS keeps one English All Users tree for every user and shows the seeded
  names in the session's language.

## Decisions implemented

1. **Composite icons** (`apps/desktop/system_icons.py` `COMPOSITES`). Where Tango
   0.8.90 has no exact subject, a `tango-*` store entry is the Tango base icon
   at the store size with a second Tango icon (its largest PNG, area-filtered
   to 5/8 of the size) over the bottom-right corner: the geometry of the
   existing Computer + portrait composite. Integer source-over, straight alpha,
   rounding half up; recipes and member hashes are in `system-store.json` and
   `MANIFEST.JSON`. No artwork is drawn or invented, and composites take Tango
   sources only (the builder refuses a Haiku or composite part). All four store
   sizes (16, 22, 32, 48) are generated; staging emits 16/32/48 PNGs. Badges
   keep one meaning: `system-search` view/inspect, `media-floppy` MS-DOS,
   `network-wired` cable link, `audio-*` sound, `view-refresh`
   synchronise/reorder.
2. **Haiku supplements reduced to two** (Clock, Minesweeper: no Tango subject).
   Log Viewer, Resource Meter, System Monitor, System Information, Registry
   Editor and Serial Terminal now use Tango composites. Their Haiku exports
   leave the store; the archive and its MIT notice stay.
3. **One icon per subject**: `icon_map.c`, `catalog.h` and `shell.c programs[]`
   agree (`test_icons.py`). Disk tools are `tool:<name>` objects, resolved by
   the menu scan, the file icon resolver (Files) and the window icon (caption,
   taskbar, Alt+Tab).
4. **Windows 98 Start menu** (`programs[]` sixth field `group`,
   `apps/desktop/start_layout.h`). The Programs root holds Accessories,
   Developer, Games and StartUp, then DOS Box, Files, Mail and News, NetSurf
   and Terminal. Accessories holds Communications, Entertainment and System
   Tools, then Briefcase, Calculator, CiukNote, CiukPaint, Clock, Image Viewer
   and WordPad. Control Panel, Printers and Task Manager are only under
   Settings; CiukiOS Help and Update only on the Start menu; Network
   Neighborhood and Sharing only on the desktop; demos and developer tools
   only in Developer. Groups come before shortcuts, sorted by the shown name
   unless the folder has the user's own `.order`.
5. **No overflow row** in ordinary folders: a folder scans and shows up to
   `SH_MENU_FOLDER_ITEMS` (72) entries in one scrolling menu. "More... Open
   Folder" remains only for a folder beyond that capacity.
6. **Existing profiles** are migrated once (`.fx-iconaudit-layout` marker).
   Only shortcuts the seed wrote, matched by their seeded name and folder, are
   moved, and a destination name that is already taken is left alone. Seeded
   shortcuts of programs that no longer have one (Control Panel, Printers,
   Task Manager, Help) are removed only when they still point at that program.
   Phone Dialer is added.
7. **EN/IT names**: the seeded groups, program shortcuts and disk tools are
   written in English and shown translated (`shell.c seeded_label`); the new
   msgid `StartUp` is "Esecuzione automatica". The disk-tool shortcuts are now
   seeded with their English names, like the other shortcuts.

## Inventory: programs

The Start-menu location is the seeded All Users tree, which a normal session
shows. The built-in gate menu (`category`; test sessions only, modelled by
`tests/host/desktop/shell_menu.py` for the scripted QEMU cases) is unchanged.

| Program | Label | Icon before | Icon now | Start menu before | Start menu now |
| --- | --- | --- | --- | --- | --- |
| ciuknote | CiukNote | accessories-text-editor | accessories-text-editor | (Programs root) | Accessories |
| files | Files | system-file-manager | system-file-manager | (Programs root) | (Programs root) |
| netsurf | NetSurf | internet-web-browser | internet-web-browser | (Programs root) | (Programs root) |
| tasks | Task Manager | utilities-system-monitor | tango-task-manager (preferences-system-windows + utilities-system-monitor) | (Programs root) | (none: Settings/Start/Run) |
| dosbox | DOS Box | media-floppy | tango-dos-prompt (utilities-terminal + media-floppy) | (Programs root) | (Programs root) |
| demo | Ciuki Demo | input-keyboard | tango-input-demo (input-keyboard + input-mouse) | (Programs root) | Developer |
| lua | Lua | weather-clear-night | weather-clear-night | (Programs root) | Developer |
| printers | Printers | printer | printer | (Programs root) | (none: Settings/Start/Run) |
| control | Control Panel | preferences-desktop | preferences-desktop | (Programs root) | (none: Settings/Start/Run) |
| mplayer | Media Player | video-x-generic | tango-media-player (applications-multimedia + media-playback-start) | (Programs root) | Accessories/Entertainment |
| music | Music Player | audio-x-generic | tango-music-player (audio-x-generic + audio-volume-high) | (Programs root) | Accessories/Entertainment |
| viewer | Image Viewer | image-x-generic | tango-image-viewer (image-x-generic + system-search) | Accessories | Accessories |
| paint | CiukPaint | applications-graphics | applications-graphics | (Programs root) | Accessories |
| terminal | Terminal | utilities-terminal | utilities-terminal | (Programs root) | (Programs root) |
| mail | Mail and News | internet-mail | internet-mail | (Programs root) | (Programs root) |
| cdplayer | CD Player | media-optical (own PE icon when CDPLAYER.EXE has one) | tango-cd-player (media-optical + audio-x-generic) | Accessories | Accessories/Entertainment |
| calc | Calculator | accessories-calculator | accessories-calculator | Accessories | Accessories |
| gfxdemo | Graphics Demo | video-display | tango-graphics-demo (video-display + applications-graphics) | Accessories | Developer |
| charmap | Character Map | accessories-character-map | accessories-character-map | Accessories | Accessories/System Tools |
| wordpad | WordPad | x-office-document | tango-wordpad (x-office-document + format-text-bold) | Accessories | Accessories |
| briefcase | Briefcase | folder | tango-briefcase (folder + view-refresh) | Accessories | Accessories |
| clock | Clock | haiku-clock | haiku-clock | Accessories | Accessories |
| help | CiukiOS Help | help-browser | help-browser | Accessories | (none: Settings/Start/Run) |
| mixer | Volume Control | audio-volume-high | audio-volume-high | Accessories | Accessories/Entertainment |
| dialer | Phone Dialer | x-office-address-book | tango-phone-dialer (x-office-address-book + network-transmit-receive) | (not seeded; built-in menu only) | Accessories/Communications |
| serial | Serial Terminal | haiku-serial | tango-serial-terminal (utilities-terminal + network-wired) | (Programs root) | Accessories/Communications |
| dcc | Direct Cable Connection | network-wired | tango-direct-cable (computer + network-wired) | (Programs root) | Accessories/Communications |
| telnet | Telnet | applications-internet | tango-telnet (utilities-terminal + applications-internet) | (Programs root) | Accessories/Communications |
| mines | Minesweeper | haiku-mines | haiku-mines | Games/Classic Games | Games/Classic Games |
| solitaire | Solitaire | applications-games | applications-games | Games/Classic Games | Games/Classic Games |
| freecell | FreeCell | applications-games | tango-freecell (applications-games + face-glasses) | Games/Classic Games | Games/Classic Games |
| hearts | Hearts | emblem-favorite | tango-hearts (applications-games + emblem-favorite) | Games/Classic Games | Games/Classic Games |
| hwreport | Hardware Report | preferences-desktop-peripherals | tango-hardware-report (preferences-desktop-peripherals + x-office-document) | Accessories/System Tools | Accessories/System Tools |
| scandisk | ScanDisk | drive-harddisk | tango-scandisk (drive-harddisk + system-search) | Accessories/System Tools | Accessories/System Tools |
| msconfig | System Configuration | preferences-system | tango-system-configuration (text-x-generic + preferences-system) | Accessories/System Tools | Accessories/System Tools |
| logview | Log Viewer | haiku-log-viewer | tango-log-viewer (text-x-generic + system-search) | Accessories/System Tools | Accessories/System Tools |
| clipbrd | Clipboard Viewer | edit-paste | tango-clipboard-viewer (edit-paste + system-search) | Accessories/System Tools | Accessories/System Tools |
| resmeter | Resource Meter | haiku-resource-meter | tango-resource-meter (computer + battery) | Accessories/System Tools | Accessories/System Tools |
| schedtask | Scheduled Tasks | x-office-calendar | x-office-calendar | Accessories/System Tools | Accessories/System Tools |
| diskmgmt | Disk Management | drive-harddisk | tango-disk-management (drive-harddisk + preferences-system) | Accessories/System Tools | Accessories/System Tools |
| sysinfo | System Information | haiku-system-info | tango-system-information (computer + dialog-information) | Accessories/System Tools | Accessories/System Tools |
| sysmon | System Monitor | haiku-system-monitor | tango-system-monitor (utilities-system-monitor + applications-system) | Accessories/System Tools | Accessories/System Tools |
| welcome | Welcome to CiukiOS | dialog-information | start-here | Accessories/System Tools | Accessories/System Tools |
| update | CiukiOS Update | system-software-update | system-software-update | (none) | (none: Settings/Start/Run) |
| regedit | Registry Editor | haiku-registry | tango-registry-editor (emblem-system + accessories-text-editor) | Accessories | Accessories/System Tools |
| hello | Hello | face-wink | face-wink | Developer | Developer |
| ciukide | CiukIDE | applications-development | applications-development | Developer | Developer |
| tcc | Tiny C Compiler | text-x-script | tango-c-compiler (text-x-script + applications-development) | Developer | Developer |
| libc_smoke | libc smoke test | package-x-generic | tango-library-test (package-x-generic + system-search) | Developer | Developer |
| recorder | Sound Recorder | audio-input-microphone | tango-sound-recorder (audio-input-microphone + media-record) | Developer | Accessories/Entertainment |
| netshare | Network Neighborhood and Sharing | network-workgroup | network-workgroup | Developer | (none: Settings/Start/Run) |
| sectest | Security Test | emblem-readonly | emblem-readonly | (none) | (none: Settings/Start/Run) |
| diskmaint | Disk Maintenance | drive-harddisk | tango-disk-maintenance (drive-harddisk + emblem-system) | (none) | (none: Settings/Start/Run) |
| quickview | Quick View | document-print-preview | document-print-preview | (none) | (none: Settings/Start/Run) |

| Disk tool (Files --disk-tool=) | Icon before | Icon now |
| --- | --- | --- |
| backup | system-file-manager (Files) in the seeded menu, drive-harddisk in the built-in menu | tango-backup (drive-harddisk + package-x-generic) |
| cleanup | system-file-manager (Files) in the seeded menu, drive-harddisk in the built-in menu | tango-disk-cleanup (drive-harddisk + edit-clear) |
| convert | system-file-manager (Files) in the seeded menu, drive-harddisk in the built-in menu | tango-drive-converter (drive-harddisk + go-jump) |
| defrag | system-file-manager (Files) in the seeded menu, drive-harddisk in the built-in menu | tango-defragmenter (drive-harddisk + view-refresh) |

Bundled DOS games (`catalog.h desk_games`, Programs > Games) used
`input-gaming` and now use `tango-dos-game` (input-gaming + media-floppy):
one class icon for the five shareware and demo games, distinct from the Game
controllers applet. Installed games and user shortcuts keep their own icon
(fx-exeicons).

## Inventory: Start menu, Settings and Control Panel

| Entry | Icon | Note |
| --- | --- | --- |
| Start button, About CiukiOS | ciuki (approved portrait) | identity |
| CiukiOS Update | system-software-update | Start and Settings, one program |
| Programs | applications-other | |
| Favorites, groups in Programs | folder | Windows 98 groups use the folder icon |
| Documents | document-open | |
| Settings | preferences-system | |
| Find | system-search | |
| Help | help-browser | CiukiOS Help |
| Run... | go-jump | |
| Log Off | account picture, else system-log-out | |
| Lock | system-lock-screen | |
| Shut Down... | system-shutdown | same as the Power Management applet; reported to cpaudit |
| Settings > Control Panel | preferences-desktop | same as the Accessibility Wizard applet; reported to cpaudit |
| Settings > Printers | printer | same subject as the Printers applet |
| Settings > Taskbar & Start Menu, Folder Options | preferences-system-windows, folder | |
| Settings > Task Manager | tango-task-manager (was utilities-system-monitor) | |

Control Panel applets and categories (`apps/desktop/settings_catalog.h`)
belong to the cpaudit lane and were not changed here. Their icons are all
distinct from one another. The following are pending and reported to cpaudit.
They are listed in `test_iconaudit.py` `CPAUDIT_PENDING`; the test fails if one
is fixed and still listed, or if any other pair appears.

| Applet | Icon | Equal to |
| --- | --- | --- |
| Accessibility Wizard | preferences-desktop | Control Panel itself |
| Internet Options | internet-web-browser | NetSurf |
| Visual Effects | applications-graphics | CiukPaint |
| Power Management | system-shutdown | Start > Shut Down |
| Default Programs | application-x-executable | the generic program icon (`CPAUDIT_GENERIC`) |

Categories show the icon of a representative applet (Hardware and Sound uses
System Sounds', Network and Internet uses Network's, and so on); they are
submenus.

## Inventory: desktop icons and file types

Desktop icons are unchanged: My Computer `ciuki-computer` (Tango computer +
approved portrait), My Documents `user-home`, Recycle Bin
`user-trash`/`user-trash-full`, Network Neighborhood `network-workgroup` and
Pictures `folder`. File types (`icon_map.c type:*`) keep one icon per family
(text, configuration, script, executable, image, audio, video, archive, font,
disk image, office document, certificate). A document with a default program
in `catalog.h` shows that program's icon on the desktop (unchanged rule), so
`.png` now shows the Image Viewer composite and `.rtf` WordPad's. Generic
fallbacks (`program:*`, `type:*`) remain only for unknown programs and files.

## Verification

`tests/host/desktop/test_iconaudit.py` (new) seeds the real layout, scans it
with the production snapshot and records 36 frames at 1024x768 in English and
Italian: Start, Programs, Accessories, Communications, Entertainment, System
Tools, Games, Classic Games, Developer, Settings and the 8 Control Panel
categories. It fails when:

- two different subjects share an icon (outside the DOS game class, the Ciuki
  identity and the pending cpaudit pairs);
- a program or applet uses a generic icon;
- the layout differs from the one above;
- a frame changes (`iconaudit-goldens.json`).

Every frame was viewed before recording. Commands and results are in
`build/codex/iconaudit-report.md`.

## Not changed / open

- Games stays a Programs group. Windows 98 has Accessories > Games, but
  `scripts/build_games_edition.py`, `scripts/test/dos_games.py` and
  `scripts/test/dos_extender_matrix.py` stage `Programs\Games`, and about 25
  `acc-t23` acceptance key routes (`ctrl+esc p g ...`) reach it. Moving it
  needs those routes re-run on QEMU; this is a decision for the lead or owner.
- The built-in gate menu (QEMU test sessions) keeps its category layout so the
  scripted QEMU launch routes (`shell_menu.py`) stay valid.
- The bundled DOS games share one class icon, because no per-game artwork
  exists.
