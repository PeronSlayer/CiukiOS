# fx-settings-save: Control Panel settings save for a standard user (per-user, Windows 98/XP model)

Directive: `docs/directives/fx-settings-save.md` (2026-11-10). Base: `wt/beta-img34it`.
Owner report (real hardware, 2026-11-09 and 2026-11-10): after a theme change and Apply the
settings were not kept; Display Properties > Themes said "The theme sound scheme could not be
saved."

## Root cause

1. `save_sounds` (`apps/control/main.c`) called `sound_save_at(&s, REG_DIRECTORY)`, which
   staged its import file as `/System/Registry/sounds.cpl` (and `mkdir`ed `/System/Registry`)
   before importing into the Desktop root. `/System/Registry` is `POLICY_SECRET`
   (`src/kernel/fs/security_policy.c`): a standard user (and even an administrator outside the
   registry broker) may not create a file there, so the save failed with `EACCES` for every
   session.
2. The Control Panel is started by the desktop with `CIUKI_SETTINGS=<profile>/Settings/desktop.cfg`
   but without `CIUKI_PROFILE_SETTINGS` (the kernel generates that variable only for LOGON's
   launches, `src/kernel/proc/spawn.c` `credential_environment`). libreg's Desktop-root
   redirect (`sdk/libreg/registry.c`) read only `CIUKI_PROFILE_SETTINGS`, so in the Control
   Panel every `reg_open_root_at("Desktop", REG_DIRECTORY)` failed with `EACCES`: the sound
   scheme load (the panel showed only the image defaults), the Startup programs choice and
   the AutoPlay preferences too.
3. `cp_display_store` (`apps/control/app.c`) saved the theme's sound scheme first and returned
   at its failure, so the theme's wallpaper, colours, pointers, saver and icons
   (`desktop.cfg`) were never written: the whole theme was lost because of one item.

The same class (a per-user setting written to, or read only from, a machine location) was
found in other writers and readers; the audit below lists every one.

## Research (Windows 98 / Windows XP)

Every fact was read on the page cited; non-Microsoft pages are marked "secondary".

- **Windows 98 Resource Kit, chapter 31** (local copy `build/rskt/wrkc31_5.htm` of the main
  tree, read in place, never committed): Table 31.11 lists the `HKEY_CURRENT_USER` subkeys,
  including **AppEvents** ("the path and file name of the system sound files that play when
  specific system events occur ... The Schemes subkey contains the wave file for the sounds"),
  **Control Panel** ("Control Panel settings, including information stored in Win.ini and
  Control.ini") and **Software** (the user's application settings). `HKEY_LOCAL_MACHINE` holds
  "the configuration data for the local computer ... regardless of which user is logged on"
  (Table 31.12: Config/hardware profiles, Enum, Hardware, Network). On `HKEY_USERS`: "Whenever
  similar data exists in HKEY_LOCAL_MACHINE and HKEY_CURRENT_USER, the data in
  HKEY_CURRENT_USER takes precedence"; the Default subkey "is used to create the user profile
  for a user who logs on without a user profile".
- **Resource Kit `wrkc31_3.htm`** ("Using Per User Settings for User Profiles"): "In general,
  user settings are put in the HKEY_CURRENT_USER key, and machine settings go under
  HKEY_LOCAL_MACHINE"; each profile has its own `User.dat`. Table 31.8: Win.ini `[desktop]`
  and `[Windows]` migrated to `HKCU\Control Panel\Desktop`, `[sounds]` to
  `HKCU\AppEvents\Schemes\Apps\event\current`.
- **Resource Kit chapter 7** (`wrkc07_1.htm`, `wrkc07_3.htm`): a user profile is the
  user-specific `User.dat` plus the Desktop, Start Menu, Recent, History, Application Data
  folders; "Multiple users on a computer can retain their personal settings".
- **Sound schemes:** `HKCU\AppEvents\Schemes\Apps\.Default\<event>\.Current` holds each event's
  sound ([Hey, Scripting Guy!, Microsoft Devblogs](https://devblogs.microsoft.com/scripting/hey-scripting-guy-how-can-i-randomly-assign-a-sound-to-a-sound-event/));
  named schemes are subkeys of `HKCU\AppEvents\Schemes\Names` (secondary:
  [CodeProject summary](https://www.codeproject.com/Messages/694721/Good-summary));
  an administrator copies one user's scheme to `HKEY_USERS\.DEFAULT` to give it to new users
  ([Microsoft Q&A](https://learn.microsoft.com/en-us/answers/questions/28685/how-can-i-make-one-users-sound-settings-the-defaul.html)).
- **Regional settings:** `HKCU\Control Panel\International` (`sShortDate` etc.) per user,
  `HKEY_USERS\.DEFAULT` for the default profile
  ([Windows Server 2003 registry reference, sShortDate](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc781252(v=ws.10));
  [KB 102978 mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/102/978.HTM)).
- **Internet Options:** zone settings are read from HKCU unless the policy
  `Security_HKLM_only` ("Security Zones: Use only machine settings") is set; it is absent by
  default ([KB 182569](https://support.microsoft.com/kb/182569/);
  [IE explicit zone mappings, Microsoft blog archive](https://learn.microsoft.com/en-us/archive/blogs/fdcc/internet-explorers-explicit-security-zone-mappings));
  the proxy is per user unless `ProxySettingsPerUser=0`
  ([HKLMProxyEnable](https://learn.microsoft.com/en-us/previous-versions/windows/embedded/gg730791(v=winembedded.60))).
  Content Advisor keeps its policy and supervisor password in
  `HKLM\Software\Microsoft\Windows\CurrentVersion\Policies\Ratings` (secondary:
  [Computer Hope](https://computerhope.com/issues/ch000523.htm),
  [NirSoft](https://www.nirsoft.net/utils/conadvpass.html)).
- **System time / time zone:** a user right that only administrators and power users have by
  default ([KB 300022 mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/300/022.HTM);
  [Aaron Margosis, Microsoft](https://learn.microsoft.com/en-us/archive/blogs/aaron_margosis/changing-the-system-date-time-andor-time-zone)).
- XP profile layout (`Local Settings\Application Data`, per-user Start Menu `CSIDL_PROGRAMS`)
  as already recorded in `docs/validation/sec-sysvc2.md` and `sec-user-05.md`.

This is the Windows 98-with-profiles / XP model for an interactive session; nothing here is
NT NTVDM behaviour.

## Decisions

- **Per-user location.** The repository's HKCU equivalent is the profile's `Settings` folder
  (`<profile>/Settings/desktop.cfg` and the personal Desktop root `Desktop.reg` beside it,
  fx-endsave). Every process of a session finds it the same way
  (`apps/desktop/personal_dir.h`): `CIUKI_PROFILE_SETTINGS` (session desktop), else
  `CIUKI_SETTINGS` (programs the desktop starts), never `/system/...`. libreg's Desktop
  redirect gained the same `CIUKI_SETTINGS` fallback, so Startup and AutoPlay in the Control
  Panel reach the user's root as well.
- **Readers: user first, then machine default.** Sound scheme: image `scheme.cfg` and the 0.8
  `sounds.cfg` are the defaults, the user's Desktop root overrides them (desktop sound player,
  Control Panel, logon sound). Named sound schemes: user folder, then the machine folder.
  Control Panel size: user, then machine. Internet Options: machine file as defaults and
  Content Advisor policy, user file for everything else. Regional formats (native
  `setlocale(LC_ALL, "")` and Win32 `GetLocaleInfo`/`GetDateFormat`): the machine
  `desktop.cfg`, then the user's `desktop.cfg` over it (they read only the machine file
  before).
- **Migration on first read.** The first read in a profile adopts a machine-level value into
  the user's location and writes it there: a sound scheme found in a machine Desktop root, the
  machine `control.size`, the machine `internet.cfg`. Named machine schemes stay listed (no
  copy needed). On CiukiOS the machine Desktop root is not readable by a session (and libreg
  redirects it), so the scheme migration only matters for hosts and the profile-less layout.
- **Machine settings** stay on their administrator-only paths: HWPROF.CFG, performance,
  power buttons, acceleration retry, IPX frame through the SYSTEM setting service; fonts, DOS
  title port settings, Content Advisor, Add/Remove Programs, accounts, drivers through their
  services or the kernel. A refusal now shows "You must be an administrator to change this
  setting." (Windows wording) where an errno text was shown before (hardware profiles, fonts,
  DOS game ports, machine sound schemes, All Users Start menu items).
- **Apply writes all it can.** Display Properties saves `desktop.cfg` even when the theme's
  sound scheme fails, names the failed item and its reason in the status line and a warning
  box ("Theme partly applied"), keeps the scheme pending (Apply enabled) and does not close on
  OK. Internet Options saves a standard user's own options and refuses only the Content
  Advisor change, saying so.
- **Start menu and Recent.** Taskbar Properties > Start Menu Programs adds to and lists the
  user's own `<profile>/Start Menu/Programs` beside All Users'; Advanced opens the user's
  Start Menu. The recent-documents list that Clear empties and the desktop merges is the
  session's `$HOME/recent.lst` (the file libdeskui programs write), not `/Documents/recent.lst`.

## Audit: every Control Panel applet and desktop setting writer

"Before" = can a standard user's session save it on the base revision; "After" = this change.
Rights: K = kernel policy (`security_policy.c`): `/System/Registry` SECRET (no direct access),
`/System/Settings`, `/System`, `/Windows` PROGRAM (administrators write), profile = owner.

| File:line (after) | Applet / setting | Written where | Windows class | Before | After |
| --- | --- | --- | --- | --- | --- |
| `apps/control/main.c:344` `save` (cfg writer) | Display, Appearance, screen saver, Mouse, Keyboard, Accessibility, Notifications, Taskbar options, Regional, Power (user timeouts), Multimedia preferred devices, language | `<profile>/Settings/desktop.cfg` (`CIUKI_SETTINGS`) | HKCU Control Panel | yes | yes |
| `apps/control/main.c:625` `save_sounds` -> `apps/desktop/sound_storage.c:72` | Sounds, theme sound scheme | staged in `/System/Registry` (K: SECRET), Desktop root | HKCU AppEvents | **no** (EACCES) | yes, personal root, staged beside it |
| `apps/control/main.c:617` `sound_scheme` -> `sound_storage.c:206` | Sounds > Save As / Delete scheme | `/system/settings/sound-schemes` (K: PROGRAM) | HKCU AppEvents\Schemes\Names | **no** | yes, `<profile>/Settings/sound-schemes`; machine schemes listed, deleting one needs an administrator |
| `apps/control/main.c:328` `remember_size` | Control Panel window size | `/system/settings/control.size` (PROGRAM) | HKCU (window placement) | **no** (silent) | yes, `<profile>/Settings/control.size` |
| `apps/control/main.c:134` `startup_enable` -> `apps/desktop/startup.c:36` | System > Startup programs | Desktop root via libreg redirect | HKCU Run choice | **no** (redirect EACCES without `CIUKI_PROFILE_SETTINGS`) | yes (`registry.c:386` fallback) |
| `apps/control/main.c:780` `autoplay_forget` -> `apps/desktop/autoplay_registry.c:22` | AutoPlay preferences | Desktop root via redirect | HKCU AutoplayHandlers | **no** in the panel (redirect) | yes |
| `apps/control/main.c:1650` `internet_write` -> `internet_storage.h:155` | Internet Options | `/system/settings/internet.cfg` (PROGRAM) + profile `Proxy.cfg` | HKCU Internet Settings; Content Advisor HKLM | **no** | yes, `<profile>/Settings/internet.cfg`; Content Advisor stays machine (administrator) |
| `apps/control/rating_storage.h:31` | Content Advisor rating services (.rat) | `/system/settings/ContentAdvisor*.rat` | HKLM Ratings | no (administrator only) | unchanged, administrator only |
| `apps/control/main.c:1641` `internet_clear` | Internet history | profile `Application Data/NetSurf` | HKCU / profile | yes | yes |
| `apps/control/main.c:893` `dialup_work` -> `dialup.c:41` | Dial-Up Networking | profile `Application Data/DialUp` | HKCU RemoteAccess | yes | yes |
| `apps/control/certificates.c:7` | Certificates | profile `Settings/Security` | HKCU SystemCertificates | yes | yes |
| `apps/control/setup_io.inc:45` | Windows Setup retry state | `<profile>/Settings/desktop.cfg.*` | per user | yes | yes |
| `apps/control/main.c:263` `power_machine_save` | Power buttons | SYSTEM setting service -> `power.cfg` | HKLM | administrator; message existed | unchanged |
| `apps/control/main.c:441` `hw_save` | Hardware profiles, Device Manager state | SYSTEM setting service -> `HWPROF.CFG` | HKLM Config | administrator; errno text | Windows message (`hardware.inc:174`) |
| `apps/control/main.c:471` `perf_save` | Performance, virtual memory | SYSTEM setting service | HKLM | administrator; message existed | unchanged |
| `apps/control/main.c:391` `boot_save` | Startup and Recovery (BOOT.CFG) | SYSTEM boot-configuration service | machine | administrator | unchanged |
| `apps/control/main.c:794` `accel_retry` | Display > hardware acceleration retry | SYSTEM setting service | HKLM | administrator; message existed | unchanged |
| `apps/control/network_io.inc:62` | Network IPX frame | SYSTEM setting service | HKLM | administrator; message existed | unchanged |
| `apps/control/main.c:860` `network_admin_start`, `main.c:818` `network_begin` | Network clients/bindings, adapter | kernel/provider services | HKLM | administrator; message existed | unchanged |
| `apps/control/main.c:1124` `time_zone` | Date/Time, time zone | kernel `ciuki_time_zone` | machine (privilege) | administrator; Windows message existed (`datetime.inc:282`) | unchanged |
| `apps/control/main.c:1134` `font_install` | Fonts install/remove | `HKLM\...\Fonts` through the Win32 registry broker | HKLM | administrator; errno text | Windows message (`fonts.c:233`) |
| `apps/control/main.c:746` `game_work` (`dosbox/port_settings.h`) | Game Controllers > DOS game ports | `/system/settings/dos-game-N-ports.*.ini`, read by the kernel at the title's start | machine per title (PIF analogue) | administrator; generic text | Windows message (`game_properties.inc:90`) |
| `apps/control/main.c:772` `joystick_save_game` | Game Controllers routes | kernel gameport store via the desktop | machine (hardware) | delegated by the desktop | unchanged |
| `apps/control/main.c:1022` `audio_line` -> `apps/desktop/mixer_worker.h:6` | Multimedia levels | desktop worker -> personal `Desktop\Audio` | HKCU (mixer levels) | yes (desktop has `CIUKI_PROFILE_SETTINGS`) | yes; also from any desktop child (`master_storage.c:107`) |
| `apps/control/main.c:568` `pack_install` | Driver packs | SYSTEM driver-pack service | HKLM | administrator; message existed | unchanged |
| `apps/control/main.c:168/222` `user_begin`, `accounts_begin` | Users, Passwords | SYSTEM account service | SAM (machine) | own password yes; others administrator | unchanged |
| `apps/control/main.c:1304/1250/1323` | Add/Remove Programs, uninstall registry, bundled games | Programs root via the registry broker | HKLM Uninstall | administrator; message existed | unchanged |
| `apps/control/components.c:196` | Windows Setup components | system volume via setup service | HKLM | administrator; message existed | unchanged |
| `apps/control/start_menu_io.inc:13`, `app.c:895` | Taskbar > Start Menu Programs Add/Remove/Advanced | `/Windows/Start Menu` (PROGRAM) | HKCU/profile Start Menu (`CSIDL_PROGRAMS`), All Users = machine | **no** | yes, the user's `<profile>/Start Menu`; All Users items need an administrator (message) |
| `apps/desktop/customize_io.h:278` | Start Menu > Clear recent documents; desktop recent merge | `/Documents/recent.lst` while programs write `$HOME/recent.lst` | per user (Recent) | cleared the wrong list | the session's `$HOME/recent.lst` |
| `apps/desktop/settings_io.c:35` | Desktop's own settings snapshot (log-off save) | profile `desktop.cfg` | HKCU | yes | yes |
| `apps/desktop/sound_runtime.c:117` | Desktop sound player (reader) | Desktop root at `REG_DIRECTORY` (redirected) | HKCU | read the user's root | reads the personal root explicitly, machine defaults under it |
| `apps/desktop/logon_session.c:99` | Logon session profile (repair, temp) | profile | per user | yes | unchanged; the logon sound comes from the user's scheme through the player above |
| `apps/desktop/schedsvc.c:46` | Scheduled Tasks state | `/system/settings/schedule.cfg` | machine (Tasks folder) | **no** for a session desktop | not changed here (not a Control Panel setting; follow-up below) |
| `apps/desktop/desktop.c:1683` | Wallpaper render cache | `/System/cache/wallpaper` (PROGRAM) | per-user cache on XP | cache misses only | not changed (cache, not a setting; follow-up below) |
| `sdk/libciuki/locale.c:27`, `sdk/win32/kernel32/regional_io.h:35` | Regional formats readers | read only `/system/settings/desktop.cfg` | HKCU Control Panel\International | user choice ignored | machine defaults, user over them |
| `sdk/libreg/registry.c:386` | Desktop root redirect | `CIUKI_PROFILE_SETTINGS` only | HKCU | children failed | `CIUKI_SETTINGS` fallback |

Outside the directive's folders and recorded only: `apps/files` (`recycle.cfg`, `files.undo`,
`files.clip`/`files.drag`), `apps/wordpad` (`wordpad.cfg`), `apps/systools` (`schedule.cfg`),
`apps/netshare` (`sharing.cfg`, machine) and `apps/paint` write under `/system/settings`; the
per-user ones among them (Recycle Bin size is per drive/machine on Windows; WordPad, Paint,
Files undo/clipboard are per user) fail for a standard user in the same way and need the same
`personal_dir.h` treatment in a follow-up directive.

## Host verification

See `build/codex/fx-settings-save.md` (worktree report) for the commands and numbers.
New tests (`tests/host/desktop/test_settings_save.py`):

- `settings_save_test.c`: machine folders made read-only (0555) and fingerprinted; the Control
  Panel environment (`CIUKI_SETTINGS`) saves the sound scheme (with first-read migration of a
  machine copy), named schemes (user's own, shadowing and deleting, a machine scheme refused),
  the window size (migrated), Internet Options (migrated, saved; Content Advisor change refused
  with `EACCES`), regional formats and mixer levels; logoff/logon as the session desktop
  (`CIUKI_PROFILE_SETTINGS`) and a new Control Panel reads every value back; a second user
  starts from the machine defaults; the machine fingerprint never changes. It fails on the base
  `sound_save_at` (no personal root is written).
- `theme_apply_test.c`: Display Properties > Themes > Apply through the real Control Panel code
  and the production storage hooks, standard user: theme and scheme saved; a scheme failure
  (`ENOSPC`) keeps the theme, reports the item and reason, blocks OK, the next Apply saves it;
  logoff/logon reads both. On the base code it fails with exactly the owner's message "The
  theme sound scheme could not be saved." and the theme not saved; with the base storage it
  fails at the first save (`EACCES`).
- A static check pins the class (no staging in the machine registry folder, the redirect
  fallback, both regional readers).

## What still needs QEMU or hardware evidence

On the canonical image, log on as a standard user (CiukiUser), change the theme in Display
Properties > Themes and press OK, log off and on: the theme and its sounds are kept, and
`<profile>/Settings/Desktop.reg` holds `[Desktop\Sounds]`. Change Sounds, Internet Options
(home page), Regional Settings (short date: a Win32 program and a native program show it),
Taskbar > Start Menu Programs > Add, Startup programs and the Control Panel size; each is kept
after logoff/logon, and no new file appears under `C:\SYSTEM\SETTINGS` or `C:\SYSTEM\REGISTRY`.
