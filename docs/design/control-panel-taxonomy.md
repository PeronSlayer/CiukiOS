# Control Panel taxonomy

Directive: fx-cpia. This document records the inventory and implementation
decision before changing the navigation. It uses the CiukiOS design language;
the reference systems supply information architecture, not artwork.

## Rule and reference comparison

A category is an area of responsibility, an applet is one topic, and a tab is
one sub-topic. Search and task links are alternative routes to those same
settings; they do not duplicate a setting or create a second storage owner.

Primary references consulted:

* Microsoft, [Control Panel command tools](https://support.microsoft.com/en-gb/servicing/os/windows/2017/01/how-to-run-control-panel-tools-by-typing-a-command):
  Windows 95/98/ME applet boundaries, including separate Display, Sounds,
  Multimedia, Fonts, Internet, Regional, Power and Printers entry points.

* Microsoft, [Windows XP accessibility test plan](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/dnacc/testing-assistive-technology-for-compatibility-with-microsoft-windows-xp):
  category tasks and testing both pages and their subordinate dialogs.
* Microsoft, [Assigning Control Panel Categories](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/legacy/cc144183(v=vs.85)):
  the side-by-side Windows XP, Vista and Windows 7 category table.
* Microsoft, [Control Panel UX](https://learn.microsoft.com/en-us/windows/win32/shell/user-experience-guidelines):
  home tasks, less frequent spoke pages and independent applets.
* Apple, [Preference Pane Programming Guide](https://developer.apple.com/library/archive/documentation/UserExperience/Conceptual/PreferencePanes/PreferencePanes.html)
  and [Cocoa application layer](https://developer.apple.com/library/archive/documentation/MacOSX/Conceptual/OSX_Technology_Overview/CocoaApplicationLayer/CocoaApplicationLayer.html):
  each Show All icon represents one preference pane; Desktop & Screen Saver
  is distinct from other panes. The historical 10.6–10.14 comparison below
  describes the grouped System Preferences model, not modern System Settings.
* GNOME, [User & system settings](https://help.gnome.org/gnome-help/prefs.html)
  and [keyboard settings](https://help.gnome.org/gnome-help/keyboard-shortcuts-set):
  topic panes, sidebar selection and searching within settings. The upstream
  [search model](https://github.com/GNOME/gnome-control-center/blob/main/shell/cc-shell-model.c)
  matches normalized names, descriptions and keywords; CiukiOS uses its
  existing Latin case-folding helper over a generated English/Italian index.
* KDE, [System Settings categories and modules](https://docs.kde.org/trunk_kf6/en/systemsettings/systemsettings/general.html):
  appearance/workspace/hardware grouping and keyword search across modules.
* Windows 98 Resource Kit, owner's read-only local text at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkappa_2.htm` (Keyboard
  versus Regional Settings), `wrkc04_2.htm` (Add/Remove Programs),
  `wrkc05_2.htm` (Add New Hardware), `wrkc05_8.htm` (System/Device Manager
  and Startup Disk). No private media is copied into the repository.

The following is a design comparison, not an assertion of binary compatibility.

| Area | Windows 98 applets | Windows XP category | Windows 7 category/tasks | Mac OS X 10.6–10.14 panes/groups | GNOME | KDE Plasma | CiukiOS choice and reason |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Desktop look | Display, Desktop Themes, Fonts | Appearance and Themes | Appearance and Personalization; change theme | Personal: Desktop & Screen Saver, Appearance/General | Appearance, Background, Displays | Appearance: themes, colors, fonts; Workspace effects | Appearance and Personalization; Display, Desktop Themes, Visual Effects, Fonts, Taskbar and Notifications; distinguish a complete theme from display hardware |
| Audio and input | Sounds, Multimedia, Mouse, Keyboard, Game Controllers | Sounds/Speech/Audio; Printers/Other Hardware | Hardware and Sound | Hardware: Sound, Keyboard, Mouse | Sound, Keyboard, Mouse & Touchpad | Hardware/Input Devices, Audio | Hardware and Sound; System Sounds for events; Sounds and Audio Devices for endpoint routing, MIDI and SoundFonts |
| Connectivity | Internet Options, Network, Modems, Telephony | Network and Internet Connections | Network and Internet | Internet & Wireless: Network, Sharing, online services | Network, Sharing | Network | Network and Internet; Desktop Web is a spoke of Internet Options, never a Display tab |
| Accounts | Users, Passwords | User Accounts | User Accounts | System: Accounts/Users & Groups, Security | Users, Privacy | System Administration/Users | User Accounts and Security; retain the existing own-password alias |
| Locale and clock | Regional Settings, Date/Time | Date/Time/Language/Regional | Clock, Language and Region | Personal: Language & Text; System: Date & Time | Region & Language, Date & Time | Regional Settings, Date & Time | Clock, Language and Region; keyboard layouts stay with Keyboard |
| Accessibility | Accessibility Options | Accessibility Options | Ease of Access | System: Universal Access/Accessibility | Accessibility | Accessibility | Accessibility; a dedicated category, not hidden in Input |
| Software | Add/Remove Programs | Add or Remove Programs | Programs; uninstall | Per-application preferences; no equivalent uninstall pane | Applications | Applications | Programs; installed programs, components, startup disk keep the existing applet boundary |
| Maintenance | System, Power Management, Printers | Performance/Maintenance | System/Security; Hardware/Sound | Hardware: Energy Saver, Print & Fax; System: information | System, Power, Printers | System/Hardware | System and Maintenance for diagnostics; power, storage, hardware installation and printers in Hardware and Sound |

## Complete pre-change inventory and storage ownership

`U` means the current user's profile, `M` machine or service authority,
`R` a read-only/runtime view, and `A` an action with no persistent setting.
`cfg` means the existing profile `desktop.cfg`; field names below are the
serializer's existing setting families, not newly invented keys. Unknown
keys survive the existing merge functions. The source control index at the
end enumerates individual controls, including dialogs and conditional views.

| Old applet / page or dialog | Controls and settings | Stored keys / owner | Scope |
| --- | --- | --- | --- |
| Display / Background | picture inventory and Browse, position, pattern, color swatches and RGB, desktop icons | cfg: `wallpaper`, `wallpaper_mode`, `wallpaper_pattern`, `desktop_color`, `desktop_icons` | U |
| Display / Appearance | scheme list (including its skin), Save As/Delete, item, color, size, font, bold/italic, icon appearance and installed fonts links | cfg: `theme`, `scheme`, `appearance`, `appearance_scheme`, `appearance_savedN` | U |
| Display / icon appearance | horizontal/vertical spacing, caption font | cfg: `icon_spacing_x`, `icon_spacing_y`, `icon_font` | U |
| Display / Settings | color depth, resolution, refresh, adapter/monitor/2D/3D information | cfg: `display_mode`, `display_refresh`; display service | U/M/R |
| Display / Advanced | general text size, adapter, monitor refresh, performance/acceleration, restart/retry actions | existing appearance DPI, display refresh, driver/service state | U/M/A |
| Display / Screen Saver | kind, settings, preview, wait, secure resume, password change, monitor power link | cfg: `saver_*`, `secure_saver`; account password service; legacy named profile | U/M/A |
| Display / Effects | large icons, drag contents, smooth fonts, animate menus; Documents and Recycle Bin icon choice | cfg: appearance effects, `document_icon`, `recycle_icon` | U |
| Display / Themes | complete theme, Save As/Delete and previous settings | cfg: `desktop_theme_name`, `desktop_themeN.*`; theme sound scheme | U |
| Display / Web | enable, item list, URL, x/y/width/height, remove, refresh | cfg: `web_enabled`, `web_revision`, `webN_url`, `webN_x`, `webN_y`, `webN_width`, `webN_height` | U |
| Mouse / Buttons and Motion | speed, double-click and test, swapped buttons, trails, wheel, touchpad tapping/scrolling | cfg: `mouse_*`, `double_click_ms`, `wheel_lines`, `touchpad_*` | U |
| Mouse / Pointers | scheme and role lists, Browse, Save As/Delete, restore default | cfg: `pointer_scheme`, `pointer_name`, `pointer_file_*`, `pointer_saved_*` | U |
| Keyboard | installed/default layout, Add/Remove/Properties, switch shortcut, indicator, hardware; repeat delay/speed, caret blink, test field | cfg: `keyboard*`, `layout_switch`, `language_indicator`, `repeat_*`, `cursor_blink_ms`; test text transient | U/A |
| Sounds and Audio | master volume/mute, event list, enable, sound scheme, Browse/None/Test, save/delete, hardware and audio links | mixer state; user sound `scheme.cfg`: enabled, volume and event paths | U/M/A |
| Multimedia / Audio | playback, recording and MIDI endpoint, recording gain, Volume Control/Recorder/Music/CD links | cfg: `audio_preferred[0..2]`; mixer lines | U/M/A |
| Multimedia / MIDI | single/custom routing, device, scheme, Configure/New/Delete, channel instrument map and port definition wizard | existing MIDI mapper configuration; `mc_config` single/custom/schemes/instruments | U |
| Multimedia / SoundFonts | installed banks, default, Add/Remove, properties, gain/reverb/chorus | profile `midi.cfg` / existing SoundFont service (`sf_options`: path/gain/reverb/chorus) | U/M |
| Multimedia / Advanced, controllers, codecs | installed modules, properties/configure/install/refresh, device manager; audio/video codec and decoder choices | existing codec registry and multimedia driver service | U/M/R/A |
| Date and Time / Date & Time | calendar previous/next/day, time, 24-hour clock, seconds | time service; cfg: `clock_24h`, `clock_seconds` | M/U |
| Date and Time / Time Zone | map/list, daylight saving | time service zone/DST configuration | M |
| Date and Time / Internet Time | automatic sync, server, Update Now, status | existing SNTP service configuration | M/R/A |
| Regional Settings / Region | locale preset, UI language, measurement | cfg regional fields; locale preference | U |
| Regional Settings / Number | decimal/grouping symbol, digits, negative format, grouping size, sample | existing `regional` number fields | U/R |
| Regional Settings / Currency | symbol, decimal/grouping, digits, negative format, symbol position, sample | existing `regional` currency fields | U/R |
| Regional Settings / Time, Date | time format, AM/PM; short/long date, samples | existing `regional` time/date fields | U/R |
| Internet / General | home/default/blank, proxy host/port, cache, search, Colors/Fonts/Languages/Accessibility dialogs | personal `internet.cfg`: home/proxy/port/cache_mb/search, colors/font/language/accessibility fields | U |
| Internet / History | retention days, clear history/cache | internet.cfg: history_days; history/cache services | U/A |
| Internet / Security | zone, trusted/restricted sites, scripting; custom level, cookies/forms/download/logon, reset | internet.cfg: trusted/restricted, scripts/cookies/forms/downloads/logon arrays | U |
| Internet / Connections | proxy authentication/bypass, LAN settings, secure proxy/exceptions; dial-up list/new/edit/delete/connect/hangup | internet.cfg proxy fields; existing Dial-Up service entries | U/M/A |
| Internet / Programs | default handlers and reset | existing program associations | U |
| Internet / Content | blocked hosts, advisor enable/password/ratings/unrated/approved sites and rating systems; certificates list/import/remove/details | internet.cfg content policy; existing rating storage; certificate service stores | U/M |
| Internet / Advanced | pictures, animations, print backgrounds, link underlining, address search, reset | internet.cfg show_pictures/play_animations/print_backgrounds/underline_links/address_search | U |
| Network / root and adapter | components, primary logon, identification, access control, providers/order; adapter properties/TCP-IP/status/IPX-SPX | existing network administrative service: identity, bindings, address/mask/gateway/DNS/DHCP, IPX; provider service | M/R |
| Power / Power Schemes | scheme add/save/delete, monitor/disk/standby timeouts on AC/battery | cfg `power_*` personal schemes | U |
| Power / Alarms, Meter | low/critical levels and actions, battery bay/details, meter display | personal power policy; power service measurements | U/M/R |
| Power / Advanced, Hibernate | tray icon, secure resume, buttons/lid actions, hibernation capability/enable | personal policy/secure resume; `/system/settings/power.cfg` machine actions and power service | U/M |
| System / General | version/registration, CPU/memory, serial/build, display information | service/system identity | R |
| System / Device Manager | tree/type/connection views, properties/resources, disable/remove/refresh/reinstall/update, firmware/boot log | device/driver services; boot log | M/R/A |
| System / Hardware Profiles | profile list/copy/rename/delete/properties and boot selection | hardware-profile service | M |
| System / Drivers | inventory, properties, driver packs install/remove/location/preview/confirmation/files | driver service/pack store | M/R/A |
| System / Performance | memory/filesystem/graphics status and virtual memory/cache settings | existing system settings service | M/R |
| System / Configuration, Startup | boot flags/options, serial diagnostics, apply, startup item enable/refresh; disk management link | existing system configuration and startup services | M/U/A |
| Storage and removable devices | removable inventory/properties, AutoPlay remembered choices, remove/reset | existing AutoPlay preference service | U/M/R/A |
| Add/Remove Programs / Install-Uninstall | installed list/filter/refresh, details, remove, installer browse, owned files | uninstall registry, owned registrations, existing installer service | U/M/A |
| Add/Remove Programs / Windows Setup | components/details, install/remove/apply, source media/refresh | component state service and packages | M |
| Add/Remove Programs / Startup Disk | source/target, format/create/confirm, progress | startup-disk service | M/A |
| Game controllers | controller list, properties/test/calibrate/capture; port/routing/mode; per-game select/save/default/second device | game port service and existing per-game property store | U/M/R |
| User Accounts and Passwords alias | list, create/rename/password/picture/type/disable/delete, own-password task, permissions/capacity/error dialogs | account service and existing profile store | M/U |
| Add New Hardware | detection/select/class/device/resource wizard, back/next/finish, driver pack | device/driver service | M/A |
| Accessibility / Keyboard | StickyKeys, FilterKeys, ToggleKeys, hotkeys/sound/confirmation/indicators; filter timings and test | cfg `access_*` flag/timing fields | U |
| Accessibility / Sound, Display | SoundSentry/ShowSounds and effect; High Contrast scheme/hotkey; Magnifier level/follow/invert/dock/size | cfg `access_*` | U |
| Accessibility / Mouse, General | MouseKeys speed/acceleration/modifiers/NumLock; timeout, feedback/status/floating/size, SerialKeys port/baud | cfg `access_*` | U |
| Accessibility Wizard and ACW file | text size, display, options, colors, sound, keyboard, mouse, timeout, finish/save/load | same access fields plus appearance DPI/mouse swap; explicit .acw export | U/A |
| Taskbar & Start Menu | clock, quick launch, top, autohide, small icons; Start menu customize/add/remove/advanced/clear recent | cfg `taskbar_*`, `quick_launch`, `start_small`, recent entries; shortcut service | U/A |
| Modems Properties, Dialing Properties | open native Win32 modem/telephony sheets; modem/port/line and dialing-location settings | existing TAPI service; no duplicate native store | M/U |
| Notifications | show, sounds, full-screen DND, hidden-app list/show again | cfg `notify_off`, `notify_silent`, `notify_fullscreen`, `notify_mute_*` | U |
| Fonts (direct launch only) | installed fonts, preview, hide variations/similarity/reference, install/delete with picker/confirmation | existing font registration/store | U/M/R/A |

All pages retain their existing Apply/OK/Cancel or immediate-action semantics.
Read-only fields and action buttons have no invented stored key. Aliases
`adapter`, `devices`, `drivers`, `passwords`, `autoplay`, `power-meter` and
`accwiz` remain valid.

## Mapping and implementation decision

### Category and title audit (fx-cpia3)

Research checked the Microsoft [category assignments](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/legacy/cc144183(v=vs.85)),
[canonical item/task names](https://learn.microsoft.com/en-us/windows/win32/shell/controlpanel-canonical-names)
and [Control Panel UX](https://learn.microsoft.com/en-us/windows/win32/shell/user-experience-guidelines)
against the constructors and event routes in `apps/control`. Categories remain
areas of responsibility; a catalog entry may navigate to an existing spoke.
The Resource Kit `wrkc05_8.htm` explicitly keeps Startup Disk under Add/Remove
Programs; `wrkappa_2.htm` keeps installed keyboard layouts under Keyboard.
Those boundaries and existing persistence owners stay intact.

| Existing function / dialog family | Category route | Audit decision |
| --- | --- | --- |
| Display background, appearance, icon spacing/font, screen settings, Advanced, saver settings/password/power | Appearance and Personalization > Display | Keep four tabs and their dialogs; breadcrumb uses Display, window uses Display Properties |
| Complete themes; effects and document/recycle icons; fonts and preview/install/delete | Appearance and Personalization > Desktop Themes; Visual Effects; Fonts | Three existing independent items |
| Taskbar, Start menu customization/shortcut wizard; notification visibility/sounds/quiet time | Appearance and Personalization > Taskbar & Start Menu; Notifications | Retain both items and every subordinate dialog |
| Mixer/event schemes; multimedia endpoint, recording, MIDI mapper/port wizard, SoundFonts, codecs/controllers | Hardware and Sound > System Sounds; Sounds and Audio Devices | Retain the existing service owners and subordinate dialogs |
| Keyboard layouts, repeat/caret and hardware; Mouse buttons/motion/pointer schemes; game calibration/routing/per-game properties | Hardware and Sound > Keyboard; Mouse; Game controllers | Independent existing items; Keyboard uses upstream Tango preferences-desktop-keyboard-shortcuts for readable contrast |
| Printer launcher; power schemes/alarms/meter/bay/buttons/hibernate; hardware detection/resource wizard | Hardware and Sound > Printers; Power Management; Add New Hardware | Keep existing items and launch routes |
| Removable inventory and remembered AutoPlay choices | Hardware and Sound > Storage and removable devices | One function, one item; do not add an AutoPlay duplicate |
| Browser/general/formatting, history/cache, zones/custom security/sites, connections/LAN/dial-up, content advisor/ratings/certificates, advanced | Network and Internet > Internet Options | Existing tabs and dialogs remain reachable; certificates and Content Advisor are subordinate Internet functions |
| Web desktop items and geometry | Network and Internet > Desktop Web | Keep its Internet Options parent link |
| Default browser and file associations/Open With | Programs > Default Programs | Add a catalog route to existing Internet Options > Programs; same handlers and state |
| Network adapter/TCP-IP/IPX, bindings/providers/password and identity/access control; modems and dialing locations | Network and Internet > Network; Modems; Telephony | Retain existing items and all dialogs |
| Account creation/rename/picture/type/permissions/enable/delete, own/other/network password forms | User Accounts and Security > User Accounts | Passwords is a merged own-password task (sec-user-04), not a separate applet; retain category task and launch alias |
| Clock/calendar/time zone/SNTP; regional number/currency/time/date/UI language | Clock, Language and Region > Date and Time; Regional Settings | Retain both items |
| Sticky/Filter/ToggleKeys, SoundSentry/ShowSounds, contrast/magnifier, MouseKeys, reset/feedback/SerialKeys and their dialogs | Accessibility > Accessibility Options | Keep existing tabs and dialog families |
| Accessibility Wizard and ACW save/load | Accessibility > Accessibility Wizard | Add a catalog route to the existing wizard, sharing its settings transaction |
| Install/remove/details/owned files; system components/media/details; Startup Disk confirmation/progress | Programs > Add/Remove Programs | Keep three existing tabs; no second Startup Disk/component implementation |
| Version/registration, CPU/RAM, logs/serial/BOOT.CFG, hardware profiles/copy/rename/delete/properties, startup entries, Disk Management launcher | System and Maintenance > System | Keep tabs and existing launch link; hardware profiles are a subordinate System function |
| Device tree/properties/resources/firmware, disable/enable/remove/update/reinstall/report, driver-pack install/remove/files | System and Maintenance > Device Manager | Expose existing devices entry directly |
| Driver inventory/properties/configuration/resource leases and packs | System and Maintenance > Drivers | Expose existing drivers entry directly |
| Performance, filesystem/cache, virtual memory, graphics status/settings | System and Maintenance > Performance | Add a catalog route to existing System > Performance |
| Scheduled tasks and other maintenance applications | Outside apps/control | No constructors or dialogs in this applet; do not invent settings or duplicate the shell's System Tools menu |

Search clears every category selection while retaining the previous browser
category, including after visiting a result in another category. Clearing the
query restores that category. Titles use property-sheet names where applicable
(Display/Mouse/Keyboard/System Properties); catalog and breadcrumb names remain
the short applet names. Descriptions are short sentences ending in a period in
both languages. New navigation tokens append to the private settings catalog;
existing launch values, system ABI and stored settings do not change.

The mandatory Background amendment keeps wallpaper and pattern separate, as
Microsoft's [SystemParametersInfo desktop parameters](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfow)
do (`SPI_SETDESKPATTERN` versus `SPI_SETDESKWALLPAPER`). Only the Pattern
combo selects patterns, enabled for no wallpaper or Center placement. The old
eight `pattern:N` rows wrote a wallpaper spec accepted by the parser and pure
renderer but rejected by the desktop worker's non-file allowlist (`EINVAL`).
Normalize these saved values after parsing the whole file, including saved
desktop themes, to `wallpaper=none` and an appended named pattern. Preserve
the eight old masks and shaded colours; the six existing pattern indices and
names retain their values. This is a compatible normalization using the same
two stored keys. Use one bounded wallpaper index-to-spec helper for selection
and synchronization; ignore out-of-range events. Browse-added files, refreshed
inventories and the full file list use that same mapping.

### Home visual review (fx-cpia2, 2026-11-16)

The [Microsoft Control Panel UX reference](https://learn.microsoft.com/en-us/windows/win32/shell/user-experience-guidelines)
uses home tasks as navigation to existing settings. The Windows 7
[Links guidelines](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-links)
describe text links as lightweight navigation, with link colour and hover
underlining. Apply that presentation to the two existing category tasks:
left-aligned text with a small Tango `go-next` icon in a translated Tasks
group, with keyboard focus and Enter/Space activation. Reuse the theme's
selection colour for readable navigation text (the tan accent is intended
for control marks); use the scheme's focus ring or dotted rectangle.
Keep their existing destinations and persistence semantics.

The [XP/Vista/7 category table](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/legacy/cc144183(v=vs.85))
supports the existing responsibilities; this polish changes no category.
Inspection found hard-coded single-column tiles and insufficient trailing
space in the category tree. Measure tree names with a 54 px allowance for
indent, icon and margins; constrain selection rectangles to the tree body.
Tile columns are chosen from the longest translated name or description,
reserving the scrollbar, so a wide pane uses multiple columns without
truncating captions. Narrow panes retain one column.

Use distinct existing [Tango 0.8.90](https://tango.freedesktop.org/releases/)
subjects for every applet: Visual Effects uses `applications-graphics` and
Desktop Web uses `user-desktop`. Themes retains `preferences-desktop-theme`;
only System uses the exact approved Ciuki portrait. No asset is redrawn.

| Old location | New location | Reason / storage |
| --- | --- | --- |
| Appearance > Display > Themes | Appearance and Personalization > Desktop Themes | One complete-theme topic; same Display transaction and theme keys |
| Appearance > Display > Effects | Appearance and Personalization > Visual Effects | Separate effects/icons from monitor setup; same appearance/icon keys |
| Appearance > Display > Web | Network and Internet > Internet Options > Desktop Web | Internet content belongs with Internet options; shared existing desktop.cfg transaction |
| Display direct Fonts link | Appearance and Personalization > Fonts (also retain link) | Fonts become discoverable; same font service |
| Appearance > Display remaining tabs | Appearance and Personalization > Display | Background, appearance, screen settings, screen saver remain coherent display sub-topics |
| Appearance > Taskbar | Appearance and Personalization > Taskbar & Start Menu | Same topic and shortcut data |
| System > Notifications | Appearance and Personalization > Notifications | Controls interruption and desktop presentation, not maintenance |
| Sound > Sounds and Audio | Hardware and Sound > System Sounds | Event schemes and volume have an explicit name; same scheme/mixer |
| Sound > Multimedia | Hardware and Sound > Sounds and Audio Devices | Audio devices, MIDI and SoundFonts remain explicit tabs; codec/controller spokes retained |
| Input > Keyboard, Mouse, Game controllers | Hardware and Sound > respective applet | Input hardware belongs together |
| Input > Accessibility Options | Accessibility > Accessibility Options | Accessibility is independently discoverable |
| Time > Date and Time, Regional Settings | Clock, Language and Region > respective applet | Make locale discoverable without guessing Time |
| Connections > Internet, Network, Modems, Telephony | Network and Internet > Internet Options, Network, Modems, Telephony | Names identify the setting area; existing stores |
| Power and devices > Power | Hardware and Sound > Power Management | Established applet boundary; same policy |
| Power and devices > Storage, Add New Hardware | Hardware and Sound > same applets | Same device area and services |
| System > User Accounts | User Accounts and Security > User Accounts | Identity is a separate responsibility |
| System > Add/Remove Programs | Programs > Add/Remove Programs | Software lifecycle is independently discoverable |
| System > System | System and Maintenance > System | Diagnostic and system-administration sub-topics remain together |
| Separate Printers application | Hardware and Sound > Printers launch link | Reuse existing program; do not clone printer settings. Files retains its existing Printers folder junction and does not add a duplicate applet |

The category home uses the existing header band and theme tokens, a category
tree, task links, and an icon tile applet list with a one-line description.
Eight categories follow the common XP/7 responsibilities. Bilingual search
is independent of the active category and indexes applets, tabs, dialogs and
individual setting names. Results return to their owning applet; keywords are
English and Italian even in an English session. Breadcrumbs identify the
category and applet; Control Panel returns to the selected category/search. Desktop Web
has an Internet Options parent link. Stable launch tokens keep old shortcuts
working and the shared catalog also drives Start > Settings.

No stored key, system ABI record, memory limit, installed payload, mascot
or icon source changes. The toolkit appends `DU_TILES` to its public view
enum, with an ABI oracle assertion and regenerated API reference; existing
view values and record offsets are unchanged. No migration is necessary. Host evidence is not a
claim of hardware or QEMU validation.


## Start of the Home page (fx-animfluid round 4)

Windows needs only each item's name, icon and description to show the
Control Panel's list, and an item works on its own state when the user
chooses it: "The CPL_INQUIRE message provides information in a form that
Windows can cache, which results in much better performance", and
CPL_DBLCLK is the "notification that the user has chosen the icon ... The
function should display the corresponding dialog box" (Microsoft Learn,
"Control Panel Message Processing",
<https://learn.microsoft.com/en-us/windows/win32/shell/message-processing>,
fetched 2026-11-21). The CiukiOS panel keeps the same split on its Home page:
the list from what the program already holds, each page's state when the
page is opened:

- `cp_attach` with `host.deferred_start` (set by `apps/control/main.c`; the
  harnesses attach complete) and the Home page builds the window, the
  categories, the tasks and the applet tiles from the tables in the program
  and reads nothing: no settings file, no device inventory, no hardware
  profiles, no sound scheme, no mixer, no icon file. The tiles and the tree
  keep fixed icon gutters, so no text moves when the icons arrive.
- After that frame has been rendered and its damage has left for the desktop,
  `startup_poll` (main.c) runs `cp_startup_step` once a turn: the Home page's
  icons first (the only load the user sees), then the settings, the device
  inventory, the hardware profiles, the sound scheme and the mixer. Input is
  served between the steps; no step runs under a captured pointer or a
  dialog.
- The theme of the first frame is the one the toolkit already follows for
  the session; the settings step switches only when the profile's effective
  theme is another one.
- Any navigation away from Home (`cp_open`, a game's properties sheet) first
  runs what is left, so every page is built from the state it was built from
  before. A start on any other page (`--panel=`) reads its state ahead of the
  page, as before.
- Records: `[control] startup-detail ... deferred=1` (the steps before the
  first frame, all 0 for a deferred start, and `page_us`), then
  `[control] startup-deferred icons_us= settings_us= inventory_us=
  hardware_us= sounds_us= mixer_us= total_us= first_frame_us= done_us=
  forced= icon_reads= icons_decoded=` when the loads are complete
  (`first_frame_us`: from the program's start to the first frame's
  departure; `forced=1`: a navigation ran the rest at once).

Test: `tests/host/desktop/control_startup_test.c`
(`python3 -m unittest tests.host.desktop.test_control_startup`): no host call
and no icon read for the first frame, one load a step in that order, the
finished frame byte-identical to a complete start.

## Retained control source index

The inventory above gives the stored key family and user/machine scope for
all controls in each topic. The following index enumerates each retained
control construction site, including dialog controls, loop-generated controls
and service-dependent controls. Array expressions denote every member of that
array; their names are in the bilingual setting index. Static labels and
status/progress fields have no stored key; command/navigation controls are
`A`, and edit/choice controls inherit the storage and scope of their inventory
row. The source links identify the exact event handlers and data models for
review without reproducing private service data.

### `app.c`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 110](../../apps/control/app.c#L110) | `id` | `DU_TRACKBAR` | `""` |
| [line 153](../../apps/control/app.c#L153) | `CP_OK` | `DU_BUTTON` | `"OK"` |
| [line 157](../../apps/control/app.c#L157) | `CP_CANCEL` | `DU_BUTTON` | `_("Cancel")` |
| [line 159](../../apps/control/app.c#L159) | `apply_id` | `DU_BUTTON` | `_("Apply")` |
| [line 446](../../apps/control/app.c#L446) | `D_INFO` | `dialog` | `_("Theme partly applied")` |
| [line 565](../../apps/control/app.c#L565) | `D_INFO` | `dialog` | `_("Settings not saved")` |
| [line 930](../../apps/control/app.c#L930) | `899` | `dialog` | `_("Test audio hardware")` |
| [line 1122](../../apps/control/app.c#L1122) | `CP_ADD_TARGET` | `dialog` | `_("Create Shortcut - select a program or document")` |
| [line 1128](../../apps/control/app.c#L1128) | `CP_ADD_ARGS` | `dialog` | `_("Create Shortcut")` |
| [line 1134](../../apps/control/app.c#L1134) | `CP_ADD_FOLDER` | `dialog` | `_("Select Program Folder")` |
| [line 1143](../../apps/control/app.c#L1143) | `CP_ADD_NAME` | `dialog` | `_("Select a Title")` |
| [line 1154](../../apps/control/app.c#L1154) | `CP_REMOVE_CONFIRM` | `dialog` | `_("Remove Shortcuts/Folders")` |
| [line 1190](../../apps/control/app.c#L1190) | `4190` | `DU_LABEL` | `_("Scheme:")` |
| [line 1191](../../apps/control/app.c#L1191) | `A_SCHEME` | `DU_LISTVIEW` | `""` |
| [line 1198](../../apps/control/app.c#L1198) | `A_SAVE` | `DU_BUTTON` | `_("Save As...")` |
| [line 1199](../../apps/control/app.c#L1199) | `4132` | `DU_BUTTON` | `_("Installed Fonts...")` |
| [line 1200](../../apps/control/app.c#L1200) | `A_DELETE` | `DU_BUTTON` | `_("Delete")` |
| [line 1202](../../apps/control/app.c#L1202) | `4191` | `DU_LABEL` | `_("A package includes appearance, wallpaper, sounds, pointers,")` |
| [line 1203](../../apps/control/app.c#L1203) | `4192` | `DU_LABEL` | `_("screen saver and icon sizes. Save As captures current choices.")` |
| [line 1207](../../apps/control/app.c#L1207) | `A_ITEMS` | `DU_LISTVIEW` | `""` |
| [line 1218](../../apps/control/app.c#L1218) | `4193+i` | `DU_LABEL` | `labels[i]` |
| [line 1220](../../apps/control/app.c#L1220) | `A_COLOUR+i` | `DU_EDIT` | `value` |
| [line 1222](../../apps/control/app.c#L1222) | `4196` | `DU_LABEL` | `value` |
| [line 1228](../../apps/control/app.c#L1228) | `4184` | `DU_LABEL` | `_("&Font:")` |
| [line 1229](../../apps/control/app.c#L1229) | `A_FONT` | `DU_COMBO` | `""` |
| [line 1230](../../apps/control/app.c#L1230) | `4197` | `DU_LABEL` | `value` |
| [line 1232](../../apps/control/app.c#L1232) | `A_BOLD` | `DU_CHECKBOX` | `_("&Bold")` |
| [line 1233](../../apps/control/app.c#L1233) | `A_ITALIC` | `DU_CHECKBOX` | `_("Ita&lic")` |
| [line 1263](../../apps/control/app.c#L1263) | `A_SAVE_NAME` | `dialog` | `_("Save Scheme")` |
| [line 1312](../../apps/control/app.c#L1312) | `CP_WEB_ENABLE` | `DU_CHECKBOX` | `_("View Web content on the desktop")` |
| [line 1314](../../apps/control/app.c#L1314) | `CP_WEB_LIST` | `DU_LISTVIEW` | `""` |
| [line 1317](../../apps/control/app.c#L1317) | `6210` | `DU_LABEL` | `_("Web page (http://, https:// or file:///):")` |
| [line 1318](../../apps/control/app.c#L1318) | `CP_WEB_URL` | `DU_EDIT` | `item->url` |
| [line 1319](../../apps/control/app.c#L1319) | `6211` | `DU_LABEL` | `_("Left Top Width Height")` |
| [line 1321](../../apps/control/app.c#L1321) | `CP_WEB_X+(int)i` | `DU_EDIT` | `value` |
| [line 1322](../../apps/control/app.c#L1322) | `CP_WEB_REMOVE` | `DU_BUTTON` | `_("Remove item")` |
| [line 1323](../../apps/control/app.c#L1323) | `CP_WEB_REFRESH` | `DU_BUTTON` | `_("Refresh Web items")` |
| [line 1459](../../apps/control/app.c#L1459) | `4134` | `dialog` | `_("Advanced Display Properties")` |
| [line 1462](../../apps/control/app.c#L1462) | `4150` | `DU_LABEL` | `_("Font size:")` |
| [line 1464](../../apps/control/app.c#L1464) | `A_SMALL` | `DU_BUTTON` | `_("Small Fonts (96 dpi)")` |
| [line 1465](../../apps/control/app.c#L1465) | `A_LARGE` | `DU_BUTTON` | `_("Large Fonts (120 dpi)")` |
| [line 1466](../../apps/control/app.c#L1466) | `A_DPI` | `DU_TRACKBAR` | `""` |
| [line 1469](../../apps/control/app.c#L1469) | `4151` | `DU_LABEL` | `label` |
| [line 1470](../../apps/control/app.c#L1470) | `4152` | `DU_LABEL` | `_("Reopen windows after applying the new font size.")` |
| [line 1471](../../apps/control/app.c#L1471) | `4153` | `DU_LABEL` | `_("Hardware acceleration (changes take effect after restart):")` |
| [line 1472](../../apps/control/app.c#L1472) | `4154` | `DU_TRACKBAR` | `""` |
| [line 1474](../../apps/control/app.c#L1474) | `4155` | `DU_BUTTON` | `_("Change adapter driver...")` |
| [line 1484](../../apps/control/app.c#L1484) | `4156` | `DU_LABEL` | `_("Refresh rate:")` |
| [line 1485](../../apps/control/app.c#L1485) | `4157` | `DU_COMBO` | `""` |
| [line 1493](../../apps/control/app.c#L1493) | `4160+(int)i` | `DU_LABEL` | `label` |
| [line 1496](../../apps/control/app.c#L1496) | `4165` | `DU_LABEL` | `label` |
| [line 1497](../../apps/control/app.c#L1497) | `4166` | `DU_LABEL` | `_("Software version: not reported by the driver")` |
| [line 1498](../../apps/control/app.c#L1498) | `4167` | `DU_LABEL` | `_("Current files: built into VMM.ELF")` |
| [line 1499](../../apps/control/app.c#L1499) | `4168` | `DU_LABEL` | `a->engine_line` |
| [line 1500](../../apps/control/app.c#L1500) | `4169` | `DU_LABEL` | `a->render3d_line` |
| [line 1501](../../apps/control/app.c#L1501) | `4170` | `DU_LABEL` | `a->monitor_line` |
| [line 1505](../../apps/control/app.c#L1505) | `4171` | `DU_LABEL` | `source` |
| [line 1508](../../apps/control/app.c#L1508) | `4172` | `DU_LABEL` | `label` |
| [line 1511](../../apps/control/app.c#L1511) | `4173` | `DU_LABEL` | `label` |
| [line 1512](../../apps/control/app.c#L1512) | `4174` | `DU_LABEL` | `a->refresh_line` |
| [line 1513](../../apps/control/app.c#L1513) | `976` | `DU_BUTTON` | `_("Retry after restart")` |
| [line 1515](../../apps/control/app.c#L1515) | `4176` | `DU_LABEL` | `C_("acceleration","None")` |
| [line 1517](../../apps/control/app.c#L1517) | `4177` | `DU_LABEL` | `C_("acceleration","Full")` |
| [line 1519](../../apps/control/app.c#L1519) | `4178` | `DU_LABEL` | `_(levels[system_graphics_position(a->perf_settings.graphics)])` |
| [line 1520](../../apps/control/app.c#L1520) | `4179` | `DU_LABEL` | `_("Reduce acceleration to troubleshoot display problems. Full uses all available hardware features.")` |
| [line 1524](../../apps/control/app.c#L1524) | `4180` | `DU_LABEL` | `label` |
| [line 1625](../../apps/control/app.c#L1625) | `C_POINTER_FILE` | `dialog` | `_("Choose a cursor (.cur or .ani)")` |
| [line 1648](../../apps/control/app.c#L1648) | `C_POINTER_NAME` | `dialog` | `_("Save Pointer Scheme")` |
| [line 1705](../../apps/control/app.c#L1705) | `987` | `dialog` | `_("Remove program")` |
| [line 1735](../../apps/control/app.c#L1735) | `988` | `dialog` | `_("Install a program from removable media or CD-ROM")` |
| [line 1876](../../apps/control/app.c#L1876) | `CP_SAVER_SETTINGS` | `dialog` | `_("Screen Saver Settings")` |
| [line 2137](../../apps/control/app.c#L2137) | `D_MM_ADVANCED` | `dialog` | `_("Multimedia devices")` |
| [line 2158](../../apps/control/app.c#L2158) | `D_SOUND_BROWSE` | `dialog` | `_("Choose a PCM WAV sound (22050 Hz, mono, 16-bit, up to 2 seconds)")` |
| [line 2173](../../apps/control/app.c#L2173) | `D_SCHEME_SAVE` | `dialog` | `_("Save sound scheme")` |
| [line 2478](../../apps/control/app.c#L2478) | `D_FIRMWARE` | `dialog` | `_("Firmware devices")` |
| [line 2541](../../apps/control/app.c#L2541) | `D_PROPERTIES` | `dialog` | `title` |
| [line 2562](../../apps/control/app.c#L2562) | `D_INFO` | `dialog` | `title` |
| [line 2576](../../apps/control/app.c#L2576) | `C_TREE` | `DU_TREE` | `""` |
| [line 2578](../../apps/control/app.c#L2578) | `C_PROPERTIES` | `DU_BUTTON` | `_("Properties...")` |
| [line 2579](../../apps/control/app.c#L2579) | `H_DM_DISABLE` | `DU_BUTTON` | `_("Disable")` |
| [line 2580](../../apps/control/app.c#L2580) | `H_DM_ENABLE` | `DU_BUTTON` | `_("Enable")` |
| [line 2581](../../apps/control/app.c#L2581) | `H_DM_REMOVE` | `DU_BUTTON` | `_("Remove")` |
| [line 2582](../../apps/control/app.c#L2582) | `C_FIRMWARE` | `DU_BUTTON` | `_("Firmware...")` |
| [line 2583](../../apps/control/app.c#L2583) | `H_DM_UPDATE` | `DU_BUTTON` | `_("Update Driver...")` |
| [line 2584](../../apps/control/app.c#L2584) | `H_DM_PRINT` | `DU_BUTTON` | `_("Print...")` |
| [line 2586](../../apps/control/app.c#L2586) | `C_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 2587](../../apps/control/app.c#L2587) | `CP_PACK_INSTALL` | `DU_BUTTON` | `_("Install driver from pack...")` |
| [line 2588](../../apps/control/app.c#L2588) | `CP_PACK_REMOVE` | `DU_BUTTON` | `_("Remove driver package...")` |
| [line 2598](../../apps/control/app.c#L2598) | `C_SYS0` | `DU_LABEL` | `_("Built-in drivers (kernel build; bindings and boot policy)")` |
| [line 2599](../../apps/control/app.c#L2599) | `C_DRIVERS` | `DU_LISTVIEW` | `""` |
| [line 2604](../../apps/control/app.c#L2604) | `C_SYS1` | `DU_LABEL` | `_("Loader, firmware and native resource leases")` |
| [line 2612](../../apps/control/app.c#L2612) | `C_LEASES` | `DU_LISTVIEW` | `""` |
| [line 2616](../../apps/control/app.c#L2616) | `C_DETAILS` | `DU_BUTTON` | `_("Details...")` |
| [line 2617](../../apps/control/app.c#L2617) | `C_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 2635](../../apps/control/app.c#L2635) | `C_SYS0` | `DU_LABEL` | `_("Programs run when the desktop starts. Hold Shift to skip once.")` |
| [line 2636](../../apps/control/app.c#L2636) | `CP_STARTUP_LIST` | `DU_LISTVIEW` | `""` |
| [line 2646](../../apps/control/app.c#L2646) | `CP_STARTUP_ENABLED` | `DU_CHECKBOX` | `_("Enable selected startup item")` |
| [line 2649](../../apps/control/app.c#L2649) | `CP_STARTUP_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 2650](../../apps/control/app.c#L2650) | `CP_STARTUP_NOTE` | `DU_LABEL` | `a->startup_count<0 ? _("Startup list unavailable. Check registry and shortcuts.") : a->startup_count ? _("Changes take effect at the next desktop start.") : _("No startup programs.")` |
| [line 2652](../../apps/control/app.c#L2652) | `C_SYS0` | `DU_LABEL` | `line` |
| [line 2653](../../apps/control/app.c#L2653) | `C_SYS1` | `DU_LABEL` | `line` |
| [line 2655](../../apps/control/app.c#L2655) | `C_REGISTERED` | `DU_LABEL` | `_("Registered to:")` |
| [line 2656](../../apps/control/app.c#L2656) | `C_REGISTERED + 1` | `DU_LABEL` | `a->host.registered_owner` |
| [line 2657](../../apps/control/app.c#L2657) | `C_REGISTERED + 2` | `DU_LABEL` | `a->host.registered_organization` |
| [line 2659](../../apps/control/app.c#L2659) | `C_SYS4` | `DU_LABEL` | `"Classic computing, one woof at a time."` |
| [line 2661](../../apps/control/app.c#L2661) | `C_CPU` | `DU_LABEL` | `line` |
| [line 2663](../../apps/control/app.c#L2663) | `C_SYS2` | `DU_LABEL` | `a->devices_ok ? line : _("CPU details unavailable.")` |
| [line 2666](../../apps/control/app.c#L2666) | `C_SYS3` | `DU_LABEL` | `line` |
| [line 2667](../../apps/control/app.c#L2667) | `C_UPTIME` | `DU_LABEL` | `_("Uptime unavailable.")` |
| [line 2668](../../apps/control/app.c#L2668) | `CP_SUMMARY` | `DU_LABEL` | `""` |
| [line 2669](../../apps/control/app.c#L2669) | `CP_DISK_MANAGEMENT` | `DU_BUTTON` | `_("Disk Management...")` |
| [line 2671](../../apps/control/app.c#L2671) | `C_FLAGS` | `DU_LABEL` | `a->devices_ok ? line : _("Boot flags unavailable.")` |
| [line 2672](../../apps/control/app.c#L2672) | `C_SYS0` | `DU_LABEL` | `a->devices_ok ? line : _("Input policy unavailable.")` |
| [line 2673](../../apps/control/app.c#L2673) | `C_SYS1` | `DU_LABEL` | `_("Boot options:")` |
| [line 2674](../../apps/control/app.c#L2674) | `C_BOOT_OPTIONS` | `DU_LABEL` | `a->devices_ok ? a->devices.boot_options : _("Unavailable")` |
| [line 2689](../../apps/control/app.c#L2689) | `C_SERIAL` | `DU_CHECKBOX` | `_("Serial log at next boot")` |
| [line 2690](../../apps/control/app.c#L2690) | `C_BOOT_APPLY` | `DU_BUTTON` | `_("Apply to BOOT.CFG")` |
| [line 2691](../../apps/control/app.c#L2691) | `C_SYS2` | `DU_LABEL` | `a->boot_ok ? _("Serial logging changes take effect after restarting CiukiOS.") : _("BOOT.CFG is unavailable; the log view remains read-only.")` |
| [line 2693](../../apps/control/app.c#L2693) | `CP_LOG_STATUS` | `DU_LABEL` | `a->log_status` |
| [line 2696](../../apps/control/app.c#L2696) | `CP_LOG_PREV` | `DU_BUTTON` | `_("Previous")` |
| [line 2697](../../apps/control/app.c#L2697) | `CP_OPEN_LOG` | `DU_BUTTON` | `_("Refresh log")` |
| [line 2698](../../apps/control/app.c#L2698) | `CP_LOG_NEXT` | `DU_BUTTON` | `_("Next")` |
| [line 2704](../../apps/control/app.c#L2704) | `CP_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 2861](../../apps/control/app.c#L2861) | `C_TABS` | `DU_TABS` | `""` |
| [line 2872](../../apps/control/app.c#L2872) | `C_BACK` | `DU_BUTTON` | `_("Control Panel")` |
| [line 2876](../../apps/control/app.c#L2876) | `C_CLOSE` | `DU_BUTTON` | `_("Close")` |
| [line 2877](../../apps/control/app.c#L2877) | `C_STATUS` | `DU_STATUS` | `a->status` |
| [line 2878](../../apps/control/app.c#L2878) | `C_STATUS` | `DU_LABEL` | `a->status` |
| [line 2891](../../apps/control/app.c#L2891) | `C_WALL_L` | `DU_LABEL` | `_("&Picture:")` |
| [line 2896](../../apps/control/app.c#L2896) | `C_WALL` | `DU_LISTVIEW` | `""` |
| [line 2898](../../apps/control/app.c#L2898) | `C_POS_L` | `DU_LABEL` | `_("Position:")` |
| [line 2900](../../apps/control/app.c#L2900) | `C_POS0+k` | `DU_BUTTON` | `pos[k]` |
| [line 2901](../../apps/control/app.c#L2901) | `C_COL_L` | `DU_LABEL` | `_("Desktop colour:")` |
| [line 2902](../../apps/control/app.c#L2902) | `C_COL0+k` | `DU_BUTTON` | `""` |
| [line 2903](../../apps/control/app.c#L2903) | `4130` | `DU_BUTTON` | `_("Browse...")` |
| [line 2904](../../apps/control/app.c#L2904) | `2002` | `DU_LABEL` | `_("Pattern:")` |
| [line 2906](../../apps/control/app.c#L2906) | `CP_WALL_PATTERN` | `DU_COMBO` | `""` |
| [line 2908](../../apps/control/app.c#L2908) | `C_ICONS` | `DU_CHECKBOX` | `_("Show &icons on the desktop")` |
| [line 2913](../../apps/control/app.c#L2913) | `4010+(int)k` | `DU_LABEL` | `rgb_names[k]` |
| [line 2929](../../apps/control/app.c#L2929) | `4187` | `DU_GROUP` | `_("Visual effects")` |
| [line 2931](../../apps/control/app.c#L2931) | `A_EFFECT0+i` | `DU_CHECKBOX` | `names[i]` |
| [line 2937](../../apps/control/app.c#L2937) | `4188` | `DU_GROUP` | `_("Desktop icons")` |
| [line 2938](../../apps/control/app.c#L2938) | `4185` | `DU_LABEL` | `_("&Documents icon:")` |
| [line 2939](../../apps/control/app.c#L2939) | `A_DOC_ICON` | `DU_COMBO` | `""` |
| [line 2940](../../apps/control/app.c#L2940) | `4186` | `DU_LABEL` | `_("&Recycle Bin icon:")` |
| [line 2941](../../apps/control/app.c#L2941) | `A_BIN_ICON` | `DU_COMBO` | `""` |
| [line 2942](../../apps/control/app.c#L2942) | `4189` | `DU_LABEL` | `_("Computer and About use the approved Ciuki portrait.")` |
| [line 2946](../../apps/control/app.c#L2946) | `1979` | `DU_GROUP` | `_("Screen saver")` |
| [line 2948](../../apps/control/app.c#L2948) | `CP_SAVER_KIND` | `DU_BUTTON` | `names[choice]` |
| [line 2949](../../apps/control/app.c#L2949) | `CP_SAVER_SETTINGS` | `DU_BUTTON` | `_("Settings...")` |
| [line 2950](../../apps/control/app.c#L2950) | `CP_SAVER_PREVIEW` | `DU_BUTTON` | `_("Preview")` |
| [line 2955](../../apps/control/app.c#L2955) | `CP_SAVER_PASSWORD` | `DU_CHECKBOX` | `_("On resume, password protect")` |
| [line 2957](../../apps/control/app.c#L2957) | `CP_SAVER_CHANGE` | `DU_BUTTON` | `_("Password...")` |
| [line 2959](../../apps/control/app.c#L2959) | `CP_SAVER_PASSWORD` | `DU_CHECKBOX` | `_("Password protected")` |
| [line 2961](../../apps/control/app.c#L2961) | `CP_SAVER_CHANGE` | `DU_BUTTON` | `_("Change...")` |
| [line 2964](../../apps/control/app.c#L2964) | `1977` | `DU_LABEL` | `_("&Wait:")` |
| [line 2966](../../apps/control/app.c#L2966) | `CP_SAVER_WAIT` | `DU_EDIT` | `wait` |
| [line 2967](../../apps/control/app.c#L2967) | `CP_SAVER_UP` | `DU_BUTTON` | `"+"` |
| [line 2968](../../apps/control/app.c#L2968) | `CP_SAVER_DOWN` | `DU_BUTTON` | `"-"` |
| [line 2969](../../apps/control/app.c#L2969) | `1978` | `DU_LABEL` | `_("minutes")` |
| [line 2970](../../apps/control/app.c#L2970) | `1976` | `DU_LABEL` | `accounts_mode(a) ? _("Uses your account password; without one the saver only hides the screen.") : _("Uses the named profile password; change it in Passwords.")` |
| [line 2972](../../apps/control/app.c#L2972) | `1975` | `DU_GROUP` | `_("Energy saving features of monitor")` |
| [line 2973](../../apps/control/app.c#L2973) | `1974` | `DU_LABEL` | `_("Configure monitor power saving.")` |
| [line 2974](../../apps/control/app.c#L2974) | `CP_SAVER_POWER` | `DU_BUTTON` | `_("Settings...")` |
| [line 2979](../../apps/control/app.c#L2979) | `972` | `DU_LABEL` | `a->adapter_lines[4]` |
| [line 2981](../../apps/control/app.c#L2981) | `CP_SETTINGS_DRIVER` | `DU_LABEL` | `driver` |
| [line 2982](../../apps/control/app.c#L2982) | `CP_SETTINGS_MONITOR` | `DU_LABEL` | `a->monitor_line` |
| [line 2983](../../apps/control/app.c#L2983) | `CP_SETTINGS_REFRESH` | `DU_LABEL` | `a->refresh_line` |
| [line 2984](../../apps/control/app.c#L2984) | `CP_SETTINGS_2D` | `DU_LABEL` | `a->engine_line` |
| [line 2985](../../apps/control/app.c#L2985) | `CP_SETTINGS_3D` | `DU_LABEL` | `a->render3d_line` |
| [line 2986](../../apps/control/app.c#L2986) | `CP_DEPTH_LABEL` | `DU_LABEL` | `_("Colors:")` |
| [line 2987](../../apps/control/app.c#L2987) | `CP_DEPTH` | `DU_COMBO` | `""` |
| [line 2989](../../apps/control/app.c#L2989) | `CP_AREA_LABEL` | `DU_LABEL` | `_("Screen area:")` |
| [line 2990](../../apps/control/app.c#L2990) | `CP_AREA` | `DU_TRACKBAR` | `""` |
| [line 2992](../../apps/control/app.c#L2992) | `973` | `DU_LABEL` | `""` |
| [line 2993](../../apps/control/app.c#L2993) | `CP_MODE_NOTE` | `DU_LABEL` | `""` |
| [line 2995](../../apps/control/app.c#L2995) | `4133` | `DU_BUTTON` | `_("Advanced...")` |
| [line 2997](../../apps/control/app.c#L2997) | `CP_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 3001](../../apps/control/app.c#L3001) | `CP_HOME_DESCRIPTION` | `DU_LABEL` | `_("Manage printers, print jobs and the default printer.")` |
| [line 3002](../../apps/control/app.c#L3002) | `CP_PRINTERS_OPEN` | `DU_BUTTON` | `_("Open Printers")` |
| [line 3006](../../apps/control/app.c#L3006) | `4199` | `DU_LABEL` | `_("Installed fonts and preview")` |
| [line 3019](../../apps/control/app.c#L3019) | `4390` | `DU_LABEL` | `_("Scheme:")` |
| [line 3020](../../apps/control/app.c#L3020) | `C_POINTER_SCHEMES` | `DU_LISTVIEW` | `""` |
| [line 3024](../../apps/control/app.c#L3024) | `C_POINTER_SAVE` | `DU_BUTTON` | `_("Save As...")` |
| [line 3025](../../apps/control/app.c#L3025) | `C_POINTER_DELETE` | `DU_BUTTON` | `_("Delete")` |
| [line 3027](../../apps/control/app.c#L3027) | `C_POINTER_ROLES` | `DU_LISTVIEW` | `""` |
| [line 3030](../../apps/control/app.c#L3030) | `C_POINTER_BROWSE` | `DU_BUTTON` | `_("Browse...")` |
| [line 3031](../../apps/control/app.c#L3031) | `C_POINTER_DEFAULT` | `DU_BUTTON` | `_("Use Default")` |
| [line 3032](../../apps/control/app.c#L3032) | `4391` | `DU_LABEL` | `a->cfg.pointer_file[a->pointer_role][0] ? a->cfg.pointer_file[a->pointer_role] : _("Default cursor from this scheme.")` |
| [line 3035](../../apps/control/app.c#L3035) | `C_SPEED_L` | `DU_LABEL` | `C_("dialog:control mouse", "Pointer &speed:")` |
| [line 3037](../../apps/control/app.c#L3037) | `C_SPEED_V` | `DU_LABEL` | `""` |
| [line 3038](../../apps/control/app.c#L3038) | `C_SLOW` | `DU_LABEL` | `_("Slow")` |
| [line 3039](../../apps/control/app.c#L3039) | `C_FAST` | `DU_LABEL` | `_("Fast")` |
| [line 3040](../../apps/control/app.c#L3040) | `C_DBL_L` | `DU_LABEL` | `C_("dialog:control mouse", "&Double-click speed:")` |
| [line 3042](../../apps/control/app.c#L3042) | `C_DBL_V` | `DU_LABEL` | `""` |
| [line 3043](../../apps/control/app.c#L3043) | `C_SWAP` | `DU_CHECKBOX` | `_("Swap left and right buttons")` |
| [line 3044](../../apps/control/app.c#L3044) | `C_DOUBLE_TEST` | `DU_BUTTON` | `_("Double click here to test")` |
| [line 3045](../../apps/control/app.c#L3045) | `1510` | `DU_LABEL` | `""` |
| [line 3047](../../apps/control/app.c#L3047) | `1511` | `DU_LABEL` | `""` |
| [line 3052](../../apps/control/app.c#L3052) | `C_POINTER` | `DU_BUTTON` | `_("&Pointers...")` |
| [line 3053](../../apps/control/app.c#L3053) | `C_POINTER_SCHEME_L` | `DU_LABEL` | `""` |
| [line 3055](../../apps/control/app.c#L3055) | `C_TOUCHPAD_TAP` | `DU_CHECKBOX` | `_("Touchpad tapping")` |
| [line 3056](../../apps/control/app.c#L3056) | `C_TOUCHPAD_SCROLL` | `DU_CHECKBOX` | `_("Touchpad scrolling")` |
| [line 3061](../../apps/control/app.c#L3061) | `C_KEY_L` | `DU_LABEL` | `C_("dialog:control keyboard", "&Language (installed layouts):")` |
| [line 3062](../../apps/control/app.c#L3062) | `C_KEY` | `DU_LISTVIEW` | `""` |
| [line 3063](../../apps/control/app.c#L3063) | `C_KEY_REMOVE` | `DU_BUTTON` | `C_("dialog:control keyboard", "&Remove")` |
| [line 3064](../../apps/control/app.c#L3064) | `C_KEY_DEFAULT` | `DU_BUTTON` | `C_("dialog:control keyboard", "Set as &Default")` |
| [line 3065](../../apps/control/app.c#L3065) | `C_KEY_NOTE1` | `DU_LABEL` | `_("Layout choice for Add or Properties:")` |
| [line 3067](../../apps/control/app.c#L3067) | `C_KEY_CHOICE` | `DU_COMBO` | `""` |
| [line 3068](../../apps/control/app.c#L3068) | `C_KEY_ADD` | `DU_BUTTON` | `C_("dialog:control keyboard", "&Add")` |
| [line 3069](../../apps/control/app.c#L3069) | `C_KEY_PROPERTIES` | `DU_BUTTON` | `C_("dialog:control keyboard", "&Properties")` |
| [line 3070](../../apps/control/app.c#L3070) | `C_KEY_NOTE2` | `DU_LABEL` | `_("Switch languages:")` |
| [line 3073](../../apps/control/app.c#L3073) | `C_LAYOUT_SWITCH` | `DU_COMBO` | `""` |
| [line 3074](../../apps/control/app.c#L3074) | `C_KEY_INDICATOR` | `DU_CHECKBOX` | `_("Show language indicator")` |
| [line 3075](../../apps/control/app.c#L3075) | `1512` | `DU_LABEL` | `_("Repeat delay:")` |
| [line 3076](../../apps/control/app.c#L3076) | `1513` | `DU_LABEL` | `_("Repeat rate:")` |
| [line 3077](../../apps/control/app.c#L3077) | `1514` | `DU_LABEL` | `_("Cursor blink:")` |
| [line 3078](../../apps/control/app.c#L3078) | `1515` | `DU_EDIT` | `_("Type here to test the layout")` |
| [line 3079](../../apps/control/app.c#L3079) | `C_KEY_HARDWARE` | `DU_BUTTON` | `_("Hardware...")` |
| [line 3100](../../apps/control/app.c#L3100) | `1801+role` | `DU_LABEL` | `labels[role]` |
| [line 3101](../../apps/control/app.c#L3101) | `ids[role]` | `DU_LABEL` | `_("No available device")` |
| [line 3103](../../apps/control/app.c#L3103) | `ids[role]` | `DU_COMBO` | `""` |
| [line 3108](../../apps/control/app.c#L3108) | `CP_MC_SHOW` | `DU_BUTTON` | `_("MIDI settings...")` |
| [line 3109](../../apps/control/app.c#L3109) | `1806` | `DU_LABEL` | `_("Recording level (software attenuation):")` |
| [line 3122](../../apps/control/app.c#L3122) | `1809` | `DU_LABEL` | `_("CD volume:")` |
| [line 3132](../../apps/control/app.c#L3132) | `launch_ids[i]` | `DU_BUTTON` | `launch_labels[i]` |
| [line 3134](../../apps/control/app.c#L3134) | `C_MM_HARDWARE` | `DU_BUTTON` | `_("Hardware...")` |
| [line 3135](../../apps/control/app.c#L3135) | `CP_MM_CONTROLLERS` | `DU_BUTTON` | `_("Controllers...")` |
| [line 3136](../../apps/control/app.c#L3136) | `CP_MM_OPEN` | `DU_BUTTON` | `_("Codecs...")` |
| [line 3143](../../apps/control/app.c#L3143) | `C_TASKBAR_TOP` | `DU_CHECKBOX` | `_("Always on top")` |
| [line 3144](../../apps/control/app.c#L3144) | `C_TASKBAR_AUTOHIDE` | `DU_CHECKBOX` | `_("Auto hide")` |
| [line 3145](../../apps/control/app.c#L3145) | `C_START_SMALL` | `DU_CHECKBOX` | `_("Show small icons in Start menu")` |
| [line 3146](../../apps/control/app.c#L3146) | `C_TASKBAR_CLOCK` | `DU_CHECKBOX` | `_("Show clock")` |
| [line 3147](../../apps/control/app.c#L3147) | `C_QUICK_LAUNCH` | `DU_CHECKBOX` | `_("Show Quick Launch")` |
| [line 3149](../../apps/control/app.c#L3149) | `1978` | `DU_LABEL` | `_("Customize the Programs menu:")` |
| [line 3150](../../apps/control/app.c#L3150) | `CP_START_ADD` | `DU_BUTTON` | `_("Add...")` |
| [line 3151](../../apps/control/app.c#L3151) | `CP_START_REMOVE` | `DU_BUTTON` | `_("Remove...")` |
| [line 3152](../../apps/control/app.c#L3152) | `CP_START_ADVANCED` | `DU_BUTTON` | `_("Advanced...")` |
| [line 3155](../../apps/control/app.c#L3155) | `CP_START_LIST` | `DU_LISTVIEW` | `""` |
| [line 3157](../../apps/control/app.c#L3157) | `1979` | `DU_LABEL` | `_("Documents menu - clear the list of recently opened documents:")` |
| [line 3158](../../apps/control/app.c#L3158) | `CP_START_CLEAR` | `DU_BUTTON` | `_("Clear")` |
| [line 3165](../../apps/control/app.c#L3165) | `C_VOL_L` | `DU_LABEL` | `_("Master &volume:")` |
| [line 3167](../../apps/control/app.c#L3167) | `C_VOL_V` | `DU_LABEL` | `""` |
| [line 3168](../../apps/control/app.c#L3168) | `898` | `DU_LABEL` | `_("UI sounds volume:")` |
| [line 3170](../../apps/control/app.c#L3170) | `C_UI_VOL_V` | `DU_LABEL` | `""` |
| [line 3171](../../apps/control/app.c#L3171) | `C_MUTE` | `DU_CHECKBOX` | `_("&Mute all")` |
| [line 3172](../../apps/control/app.c#L3172) | `C_SOUND_ENABLED` | `DU_CHECKBOX` | `_("Play system sounds")` |
| [line 3179](../../apps/control/app.c#L3179) | `C_SCHEME` | `DU_LISTVIEW` | `""` |
| [line 3181](../../apps/control/app.c#L3181) | `C_SCHEME_SAVE` | `DU_BUTTON` | `_("Save As...")` |
| [line 3182](../../apps/control/app.c#L3182) | `C_SCHEME_DELETE` | `DU_BUTTON` | `_("Delete")` |
| [line 3186](../../apps/control/app.c#L3186) | `C_SOUND_LIST` | `DU_LISTVIEW` | `""` |
| [line 3195](../../apps/control/app.c#L3195) | `C_SOUND_TEST` | `DU_BUTTON` | `_("Preview")` |
| [line 3196](../../apps/control/app.c#L3196) | `C_SOUND_BROWSE` | `DU_BUTTON` | `_("Browse...")` |
| [line 3197](../../apps/control/app.c#L3197) | `C_SOUND_NONE` | `DU_BUTTON` | `_("None")` |
| [line 3198](../../apps/control/app.c#L3198) | `C_HARDWARE` | `DU_BUTTON` | `_("Test audio hardware")` |
| [line 3199](../../apps/control/app.c#L3199) | `C_AUDIO` | `DU_LABEL` | `""` |
| [line 3237](../../apps/control/app.c#L3237) | `981` | `DU_LABEL` | `_("Install/Uninstall: select a program to remove.")` |
| [line 3238](../../apps/control/app.c#L3238) | `982` | `DU_LISTVIEW` | `""` |
| [line 3247](../../apps/control/app.c#L3247) | `983` | `DU_BUTTON` | `_("Remove")` |
| [line 3250](../../apps/control/app.c#L3250) | `984` | `DU_BUTTON` | `_("Refresh")` |
| [line 3251](../../apps/control/app.c#L3251) | `986` | `DU_BUTTON` | `_("Install")` |
| [line 3252](../../apps/control/app.c#L3252) | `989` | `DU_BUTTON` | `_("First")` |
| [line 3253](../../apps/control/app.c#L3253) | `990` | `DU_BUTTON` | `_("Next")` |
| [line 3255](../../apps/control/app.c#L3255) | `985` | `DU_LABEL` | `a->remove_busy ? _("A program is being removed. The list refreshes when it is done.") : a->uninstall_count && a->uninstall[0].inventory_more ? _("More programs exist. Select Next to continue.") : dos_busy ? _("Close every DOS window to list the programs installed in your DOS Box.") : a->uninstall_count && uninstall_locked(a,&a->uninstall[0]) ? _("You must be an administrator to change this setting.") : _("Protected components cannot be removed.")` |
| [line 3272](../../apps/control/app.c#L3272) | `949` | `DU_LABEL` | `a->devices_ok ? storage : _("Storage inventory unavailable. Remembered media choices:")` |
| [line 3279](../../apps/control/app.c#L3279) | `950` | `DU_LISTVIEW` | `""` |
| [line 3284](../../apps/control/app.c#L3284) | `951` | `DU_BUTTON` | `_("Ask every time")` |
| [line 3285](../../apps/control/app.c#L3285) | `952` | `DU_BUTTON` | `_("Refresh")` |
| [line 3286](../../apps/control/app.c#L3286) | `953` | `DU_LABEL` | `_("Select an action in AutoPlay to remember a new choice.")` |
| [line 3291](../../apps/control/app.c#L3291) | `CP_TAPI_TEXT` | `DU_LABEL` | `modems ? _("Modems Properties lists the modems set up on this computer.") : _("Dialing Properties sets how calls are dialed from each location:")` |
| [line 3293](../../apps/control/app.c#L3293) | `CP_TAPI_TEXT2` | `DU_LABEL` | `modems ? _("Add installs a modem; Properties and Diagnostics change and test it.") : _("area code, outside line, call waiting, tone or pulse, calling cards.")` |
| [line 3295](../../apps/control/app.c#L3295) | `CP_TAPI_OPEN` | `DU_BUTTON` | `modems ? _("Open Modems Properties") : _("Open Dialing Properties")` |
| [line 3296](../../apps/control/app.c#L3296) | `CP_TAPI_STATUS` | `DU_LABEL` | `a->host.open_telephony ? "" : _("Modems and dialing settings are not available in this session.")` |

### `access.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 88](../../apps/control/access.inc#L88) | `id` | `DU_CHECKBOX` | `label` |
| [line 95](../../apps/control/access.inc#L95) | `id` | `DU_TRACKBAR` | `""` |
| [line 185](../../apps/control/access.inc#L185) | `D_INFO` | `dialog` | `_("Accessibility Wizard")` |
| [line 190](../../apps/control/access.inc#L190) | `C_AC_ACW_CONFIRM` | `dialog` | `_("Accessibility Wizard")` |
| [line 224](../../apps/control/access.inc#L224) | `C_AC_ACW_SAVE_FILE` | `dialog` | `_("Save Accessibility Settings")` |
| [line 306](../../apps/control/access.inc#L306) | `first ? id : 2200 + (int)ac_line_count` | `DU_LABEL` | `ac_lines[ac_line_count]` |
| [line 316](../../apps/control/access.inc#L316) | `C_AC_OK` | `DU_BUTTON` | `"OK"` |
| [line 317](../../apps/control/access.inc#L317) | `C_AC_CANCEL` | `DU_BUTTON` | `_("Cancel")` |
| [line 331](../../apps/control/access.inc#L331) | `2100` | `DU_GROUP` | `_("StickyKeys")` |
| [line 334](../../apps/control/access.inc#L334) | `C_AC_STICKY_SET` | `DU_BUTTON` | `_("S&ettings...")` |
| [line 335](../../apps/control/access.inc#L335) | `2101` | `DU_GROUP` | `_("FilterKeys")` |
| [line 338](../../apps/control/access.inc#L338) | `C_AC_FILTER_SET` | `DU_BUTTON` | `_("Se&ttings...")` |
| [line 339](../../apps/control/access.inc#L339) | `2102` | `DU_GROUP` | `_("ToggleKeys")` |
| [line 342](../../apps/control/access.inc#L342) | `C_AC_TOGGLE_SET` | `DU_BUTTON` | `_("Set&tings...")` |
| [line 345](../../apps/control/access.inc#L345) | `2100` | `DU_GROUP` | `_("SoundSentry")` |
| [line 348](../../apps/control/access.inc#L348) | `C_AC_SENTRY_SET` | `DU_BUTTON` | `_("S&ettings...")` |
| [line 349](../../apps/control/access.inc#L349) | `2101` | `DU_GROUP` | `_("ShowSounds")` |
| [line 355](../../apps/control/access.inc#L355) | `2100` | `DU_GROUP` | `_("High Contrast")` |
| [line 358](../../apps/control/access.inc#L358) | `C_AC_HC_SET` | `DU_BUTTON` | `_("Se&ttings...")` |
| [line 359](../../apps/control/access.inc#L359) | `2101` | `DU_GROUP` | `_("Mouse pointer")` |
| [line 361](../../apps/control/access.inc#L361) | `C_AC_POINTERS` | `DU_LISTVIEW` | `""` |
| [line 364](../../apps/control/access.inc#L364) | `2102` | `DU_GROUP` | `_("Magnifier")` |
| [line 367](../../apps/control/access.inc#L367) | `C_AC_MAG_SET` | `DU_BUTTON` | `_("Set&tings...")` |
| [line 370](../../apps/control/access.inc#L370) | `2100` | `DU_GROUP` | `_("MouseKeys")` |
| [line 373](../../apps/control/access.inc#L373) | `C_AC_MOUSE_SET` | `DU_BUTTON` | `_("Se&ttings...")` |
| [line 378](../../apps/control/access.inc#L378) | `2100` | `DU_GROUP` | `_("Automatic reset")` |
| [line 381](../../apps/control/access.inc#L381) | `C_AC_TIMEOUT_V` | `DU_LABEL` | `""` |
| [line 382](../../apps/control/access.inc#L382) | `2101` | `DU_GROUP` | `_("Notification")` |
| [line 389](../../apps/control/access.inc#L389) | `C_AC_STATUS_SIZE` | `DU_COMBO` | `""` |
| [line 391](../../apps/control/access.inc#L391) | `2102` | `DU_GROUP` | `_("SerialKey devices")` |
| [line 394](../../apps/control/access.inc#L394) | `C_AC_SERIAL_SET` | `DU_BUTTON` | `_("Se&ttings...")` |
| [line 395](../../apps/control/access.inc#L395) | `C_AC_WIZ_START` | `DU_BUTTON` | `_("Accessibility &Wizard...")` |
| [line 400](../../apps/control/access.inc#L400) | `id` | `DU_RADIO` | `label` |
| [line 440](../../apps/control/access.inc#L440) | `C_AC_NOTE1` | `DU_LABEL` | `_("Choose a mouse pointer:")` |
| [line 464](../../apps/control/access.inc#L464) | `2150` | `DU_LABEL` | `_("Idle time:")` |
| [line 466](../../apps/control/access.inc#L466) | `C_AC_WZ_TIMEOUT_V` | `DU_LABEL` | `""` |
| [line 468](../../apps/control/access.inc#L468) | `C_AC_WZ_SAVE` | `DU_BUTTON` | `_("&Save Settings...")` |
| [line 478](../../apps/control/access.inc#L478) | `C_AC_WZ_BACK` | `DU_BUTTON` | `_("< &Back")` |
| [line 479](../../apps/control/access.inc#L479) | `C_AC_WZ_NEXT` | `DU_BUTTON` | `a->ac_wiz_page == WZ_FINISH ? _("Finish") : _("&Next >")` |
| [line 482](../../apps/control/access.inc#L482) | `C_AC_WZ_CANCEL` | `DU_BUTTON` | `_("Cancel")` |
| [line 500](../../apps/control/access.inc#L500) | `C_AC_F_MODE1` | `DU_RADIO` | `_("Ignore quick keystrokes and slow down the repeat rate (SlowKeys and RepeatKeys)")` |
| [line 502](../../apps/control/access.inc#L502) | `2110` | `DU_LABEL` | `_("Acceptance delay:")` |
| [line 504](../../apps/control/access.inc#L504) | `C_AC_F_WAIT_V` | `DU_LABEL` | `""` |
| [line 505](../../apps/control/access.inc#L505) | `2111` | `DU_LABEL` | `_("Repeat delay:")` |
| [line 507](../../apps/control/access.inc#L507) | `C_AC_F_DELAY_V` | `DU_LABEL` | `""` |
| [line 508](../../apps/control/access.inc#L508) | `2112` | `DU_LABEL` | `_("Repeat rate:")` |
| [line 510](../../apps/control/access.inc#L510) | `C_AC_F_REPEAT_V` | `DU_LABEL` | `""` |
| [line 512](../../apps/control/access.inc#L512) | `C_AC_F_MODE2` | `DU_RADIO` | `_("Ignore repeated keystrokes (BounceKeys)")` |
| [line 514](../../apps/control/access.inc#L514) | `2113` | `DU_LABEL` | `_("Wait before accepting:")` |
| [line 516](../../apps/control/access.inc#L516) | `C_AC_F_BOUNCE_V` | `DU_LABEL` | `""` |
| [line 527](../../apps/control/access.inc#L527) | `C_AC_NOTE0` | `DU_LABEL` | `_("Choose the warning for sounds from programs and windowed DOS programs:")` |
| [line 530](../../apps/control/access.inc#L530) | `C_AC_SS0 + (int)k` | `DU_RADIO` | `effects[k]` |
| [line 533](../../apps/control/access.inc#L533) | `C_AC_NOTE1` | `DU_LABEL` | `_("Full-screen DOS (graphics uses a display flash):")` |
| [line 537](../../apps/control/access.inc#L537) | `C_AC_DOS0+(int)k` | `DU_RADIO` | `dos_effects[k]` |
| [line 544](../../apps/control/access.inc#L544) | `C_AC_NOTE0` | `DU_LABEL` | `_("Choose a high contrast scheme:")` |
| [line 547](../../apps/control/access.inc#L547) | `C_AC_SCHEMES` | `DU_LISTVIEW` | `""` |
| [line 555](../../apps/control/access.inc#L555) | `2120` | `DU_LABEL` | `_("Use MouseKeys when Num Lock is:")` |
| [line 556](../../apps/control/access.inc#L556) | `C_AC_M_NUM0` | `DU_RADIO` | `_("O&n")` |
| [line 557](../../apps/control/access.inc#L557) | `C_AC_M_NUM1` | `DU_RADIO` | `_("O&ff")` |
| [line 558](../../apps/control/access.inc#L558) | `2121` | `DU_LABEL` | `_("Top speed:")` |
| [line 560](../../apps/control/access.inc#L560) | `C_AC_M_SPEED_V` | `DU_LABEL` | `""` |
| [line 561](../../apps/control/access.inc#L561) | `2122` | `DU_LABEL` | `_("Acceleration:")` |
| [line 563](../../apps/control/access.inc#L563) | `C_AC_M_TIME_V` | `DU_LABEL` | `""` |
| [line 565](../../apps/control/access.inc#L565) | `2123` | `DU_LABEL` | `_("Ctrl speed-up:")` |
| [line 567](../../apps/control/access.inc#L567) | `C_AC_M_CTRL_V` | `DU_LABEL` | `""` |
| [line 573](../../apps/control/access.inc#L573) | `2130` | `DU_LABEL` | `_("Magnification level:")` |
| [line 575](../../apps/control/access.inc#L575) | `C_AC_G_LEVEL_V` | `DU_LABEL` | `""` |
| [line 576](../../apps/control/access.inc#L576) | `2131` | `DU_LABEL` | `_("Panel height:")` |
| [line 578](../../apps/control/access.inc#L578) | `C_AC_G_SIZE_V` | `DU_LABEL` | `""` |
| [line 579](../../apps/control/access.inc#L579) | `2132` | `DU_LABEL` | `_("Tracking:")` |
| [line 586](../../apps/control/access.inc#L586) | `C_AC_G_TOP` | `DU_RADIO` | `_("Dock at the &top")` |
| [line 587](../../apps/control/access.inc#L587) | `C_AC_G_BOTTOM` | `DU_RADIO` | `_("Dock at the &bottom")` |
| [line 592](../../apps/control/access.inc#L592) | `C_AC_NOTE0` | `DU_LABEL` | `_("Choose the serial port and the baud rate of your SerialKey device:")` |
| [line 593](../../apps/control/access.inc#L593) | `2140` | `DU_LABEL` | `_("Serial &port:")` |
| [line 598](../../apps/control/access.inc#L598) | `C_AC_SK_PORT` | `DU_COMBO` | `""` |
| [line 599](../../apps/control/access.inc#L599) | `2141` | `DU_LABEL` | `_("&Baud rate:")` |
| [line 606](../../apps/control/access.inc#L606) | `C_AC_SK_BAUD` | `DU_COMBO` | `""` |

### `accounts.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 139](../../apps/control/accounts.inc#L139) | `UA_HEAD` | `DU_LABEL` | `v->self_admin ? _("Pick an account to change:") : _("Your account:")` |
| [line 141](../../apps/control/accounts.inc#L141) | `UA_LIST` | `DU_LISTVIEW` | `""` |
| [line 167](../../apps/control/accounts.inc#L167) | `ids[i]` | `DU_BUTTON` | `labels[i]` |
| [line 175](../../apps/control/accounts.inc#L175) | `UA_PASSWORD_GROUP` | `DU_GROUP` | `heading` |
| [line 177](../../apps/control/accounts.inc#L177) | `UA_PASSWORD_STATE` | `DU_LABEL` | `!t ? "" : (t->flags&CPA_BLANK) ? _("This account has no password: it logs on at this computer by pressing Enter, not over the network.") : _("Set or change the selected account's password.")` |
| [line 182](../../apps/control/accounts.inc#L182) | `UA_TASK0+2` | `DU_BUTTON` | `password_label` |
| [line 186](../../apps/control/accounts.inc#L186) | `UA_TASK0+UA_TASK_REMOVE` | `DU_BUTTON` | `remove_label` |
| [line 190](../../apps/control/accounts.inc#L190) | `CP_PROVIDER_OPEN` | `DU_BUTTON` | `_("Other Passwords...")` |
| [line 191](../../apps/control/accounts.inc#L191) | `CP_NP_PASSWORDS` | `DU_BUTTON` | `_("Network Password...")` |
| [line 200](../../apps/control/accounts.inc#L200) | `UA_NOTE` | `DU_LABEL` | `a->account_note` |
| [line 266](../../apps/control/accounts.inc#L266) | `UA_FORM_HEAD` | `dialog` | `title` |
| [line 269](../../apps/control/accounts.inc#L269) | `UA_FORM_HEAD` | `DU_LABEL` | `t ? t->name : ""` |
| [line 271](../../apps/control/accounts.inc#L271) | `UA_NAME_LABEL` | `DU_LABEL` | `action==CPA_CREATE ? _("Name (up to 20 characters):") : _("New name (up to 20 characters):")` |
| [line 272](../../apps/control/accounts.inc#L272) | `UA_NAME` | `DU_EDIT` | `action==CPA_RENAME && t ? t->name : ""` |
| [line 275](../../apps/control/accounts.inc#L275) | `UA_ADMIN` | `DU_CHECKBOX` | `_("Computer administrator")` |
| [line 278](../../apps/control/accounts.inc#L278) | `UA_OLD_LABEL` | `DU_LABEL` | `_("Current password (empty if you have none):")` |
| [line 279](../../apps/control/accounts.inc#L279) | `UA_OLD` | `DU_CANVAS` | `""` |
| [line 282](../../apps/control/accounts.inc#L282) | `UA_NEW_LABEL` | `DU_LABEL` | `_("New password (optional, up to 127 characters):")` |
| [line 283](../../apps/control/accounts.inc#L283) | `UA_NEW` | `DU_CANVAS` | `""` |
| [line 284](../../apps/control/accounts.inc#L284) | `UA_CONFIRM_LABEL` | `DU_LABEL` | `_("Type the password again to confirm:")` |
| [line 285](../../apps/control/accounts.inc#L285) | `UA_CONFIRM` | `DU_CANVAS` | `""` |
| [line 297](../../apps/control/accounts.inc#L297) | `UA_TEXT` | `DU_LABEL` | `help` |
| [line 320](../../apps/control/accounts.inc#L320) | `UA_PROPERTIES` | `dialog` | `_("Properties")` |
| [line 322](../../apps/control/accounts.inc#L322) | `UA_LINE0` | `DU_LABEL` | `t->name` |
| [line 323](../../apps/control/accounts.inc#L323) | `UA_LINE1` | `DU_LABEL` | `account_type(t)` |
| [line 324](../../apps/control/accounts.inc#L324) | `UA_LINE2` | `DU_LABEL` | `t->flags&CPA_ENABLED ? _("The account is on.") : _("The account is off.")` |
| [line 330](../../apps/control/accounts.inc#L330) | `UA_TASK0+(int)k` | `DU_BUTTON` | `labels[i]` |

### `certificates.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 40](../../apps/control/certificates.inc#L40) | `CP_CERT_CONFIRM` | `dialog` | `_("Import Certificate")` |
| [line 47](../../apps/control/certificates.inc#L47) | `CP_CERT_STORE` | `DU_COMBO` | `""` |
| [line 50](../../apps/control/certificates.inc#L50) | `CP_CERT_LIST` | `DU_LISTVIEW` | `""` |
| [line 53](../../apps/control/certificates.inc#L53) | `CP_CERT_BROWSE` | `DU_BUTTON` | `_("Import...")` |
| [line 54](../../apps/control/certificates.inc#L54) | `CP_CERT_DELETE` | `DU_BUTTON` | `_("Remove")` |
| [line 55](../../apps/control/certificates.inc#L55) | `CP_CERT_SAVE` | `DU_BUTTON` | `_("Export...")` |
| [line 56](../../apps/control/certificates.inc#L56) | `CP_CERT_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 58](../../apps/control/certificates.inc#L58) | `8891` | `DU_LABEL` | `_("Client site (lowercase DNS name):")` |
| [line 59](../../apps/control/certificates.inc#L59) | `CP_CERT_HOST` | `DU_EDIT` | `a->cert_request.host` |
| [line 60](../../apps/control/certificates.inc#L60) | `8892` | `DU_LABEL` | `_("Import password (PEM / PFX):")` |
| [line 62](../../apps/control/certificates.inc#L62) | `CP_CERT_PASSWORD` | `DU_CANVAS` | `mask` |
| [line 63](../../apps/control/certificates.inc#L63) | `8891` | `DU_LABEL` | `a->cert_request.store==CP_CERT_ROOTS ? _("The system root set remains available alongside your added roots.") : _("Certificates here do not grant website root trust.")` |
| [line 65](../../apps/control/certificates.inc#L65) | `CP_CERT_BACK` | `DU_BUTTON` | `_("Back")` |
| [line 115](../../apps/control/certificates.inc#L115) | `CP_CERT_FILE` | `dialog` | `a->cert_request.store==CP_CERT_PERSONAL ? _("Import client identity (PEM or PKCS#12 PFX)") : _("Import certificate (DER or PEM)")` |
| [line 121](../../apps/control/certificates.inc#L121) | `CP_CERT_EXPORT_FILE` | `dialog` | `_("Export certificate")` |

### `codecs_ui.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 56](../../apps/control/codecs_ui.inc#L56) | `D_CODEC_PROPERTIES` | `dialog` | `_("Multimedia Codecs")` |
| [line 64](../../apps/control/codecs_ui.inc#L64) | `1800` | `DU_LABEL` | `_("Installed multimedia codecs")` |
| [line 65](../../apps/control/codecs_ui.inc#L65) | `C_CODEC_LIST` | `DU_LISTVIEW` | `""` |
| [line 70](../../apps/control/codecs_ui.inc#L70) | `C_CODEC_PROPERTIES` | `DU_BUTTON` | `_("Properties")` |
| [line 71](../../apps/control/codecs_ui.inc#L71) | `C_CODEC_CONFIGURE` | `DU_BUTTON` | `_("Configure...")` |
| [line 72](../../apps/control/codecs_ui.inc#L72) | `C_CODEC_INSTALL` | `DU_BUTTON` | `_("Install...")` |
| [line 73](../../apps/control/codecs_ui.inc#L73) | `C_CODEC_REMOVE` | `DU_BUTTON` | `_("Remove...")` |
| [line 74](../../apps/control/codecs_ui.inc#L74) | `C_CODEC_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 75](../../apps/control/codecs_ui.inc#L75) | `1810` | `DU_LABEL` | `a->codec_note` |
| [line 76](../../apps/control/codecs_ui.inc#L76) | `C_CODEC_BACK` | `DU_BUTTON` | `_("Back")` |
| [line 82](../../apps/control/codecs_ui.inc#L82) | `D_CODEC_PROPERTIES` | `dialog` | `_("Codec properties")` |
| [line 96](../../apps/control/codecs_ui.inc#L96) | `D_CODEC_KIND` | `dialog` | `_("Install multimedia codec")` |
| [line 98](../../apps/control/codecs_ui.inc#L98) | `D_CODEC_HANDLER` | `dialog` | `_("Video codec handler")` |
| [line 98](../../apps/control/codecs_ui.inc#L98) | `D_CODEC_FILE` | `dialog` | `_("Choose an audio codec (.acm, .drv or .dll)")` |
| [line 103](../../apps/control/codecs_ui.inc#L103) | `D_CODEC_FILE` | `dialog` | `_("Choose a video codec (.dll or .drv)")` |
| [line 114](../../apps/control/codecs_ui.inc#L114) | `D_CODEC_REMOVE` | `dialog` | `_("Remove codec")` |

### `datetime.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 235](../../apps/control/datetime.inc#L235) | `C_DT_DATE_GROUP` | `DU_GROUP` | `_("Date")` |
| [line 236](../../apps/control/datetime.inc#L236) | `C_DT_PREV` | `DU_BUTTON` | `"<"` |
| [line 237](../../apps/control/datetime.inc#L237) | `C_DT_NEXT` | `DU_BUTTON` | `">"` |
| [line 239](../../apps/control/datetime.inc#L239) | `C_DT_GRID` | `DU_TOOLBUTTON` | `""` |
| [line 240](../../apps/control/datetime.inc#L240) | `C_DATE` | `DU_LABEL` | `a->date_line` |
| [line 241](../../apps/control/datetime.inc#L241) | `C_DT_TIME_GROUP` | `DU_GROUP` | `_("Time")` |
| [line 242](../../apps/control/datetime.inc#L242) | `C_DT_TIME_L` | `DU_LABEL` | `_("&Time:")` |
| [line 244](../../apps/control/datetime.inc#L244) | `C_DT_TIME` | `DU_EDIT` | `a->dt_time_text` |
| [line 245](../../apps/control/datetime.inc#L245) | `C_H24` | `DU_CHECKBOX` | `_("&24-hour clock")` |
| [line 246](../../apps/control/datetime.inc#L246) | `C_SECONDS` | `DU_CHECKBOX` | `_("Show &seconds")` |
| [line 247](../../apps/control/datetime.inc#L247) | `C_TIME_NOTE2` | `DU_LABEL` | `(a->time.flags & CIUKI_TIME_RTC_LOCAL) ? _("The battery clock keeps local time.") : _("The battery clock keeps UTC.")` |
| [line 251](../../apps/control/datetime.inc#L251) | `C_DT_MAP` | `DU_TOOLBUTTON` | `""` |
| [line 254](../../apps/control/datetime.inc#L254) | `1612` | `DU_LABEL` | `_("Time zone map")` |
| [line 255](../../apps/control/datetime.inc#L255) | `1613` | `DU_LABEL` | `_("Click a location or use the list below.")` |
| [line 256](../../apps/control/datetime.inc#L256) | `1614` | `DU_LABEL` | `a->dt_zone >= 0 ? cp_map_zones[a->dt_zone].id : ""` |
| [line 257](../../apps/control/datetime.inc#L257) | `1615` | `DU_LABEL` | `_("Locations, not time zone boundaries.")` |
| [line 258](../../apps/control/datetime.inc#L258) | `C_DT_ZONES` | `DU_LISTVIEW` | `""` |
| [line 263](../../apps/control/datetime.inc#L263) | `C_DT_AUTO` | `DU_CHECKBOX` | `_("&Automatically adjust clock for daylight saving changes")` |
| [line 265](../../apps/control/datetime.inc#L265) | `C_TIME_NOTE2` | `DU_LABEL` | `(a->time.flags & CIUKI_TIME_RTC_LOCAL) ? _("The battery clock keeps local time; CiukiOS moves it at each daylight saving change.") : _("The battery clock keeps UTC.")` |
| [line 271](../../apps/control/datetime.inc#L271) | `C_DT_SNTP_AUTO` | `DU_CHECKBOX` | `_("Automatically synchronize with an Internet time server")` |
| [line 274](../../apps/control/datetime.inc#L274) | `C_DT_SNTP_SERVERS` | `DU_LISTVIEW` | `""` |
| [line 277](../../apps/control/datetime.inc#L277) | `1625` | `DU_LABEL` | `_("Server:")` |
| [line 278](../../apps/control/datetime.inc#L278) | `C_DT_SNTP_SERVER` | `DU_EDIT` | `a->internet_server` |
| [line 279](../../apps/control/datetime.inc#L279) | `C_DT_SNTP_UPDATE` | `DU_BUTTON` | `_("Update Now")` |
| [line 280](../../apps/control/datetime.inc#L280) | `C_DT_SNTP_RESULT` | `DU_LABEL` | `a->internet_result` |
| [line 281](../../apps/control/datetime.inc#L281) | `1626` | `DU_LABEL` | `""` |
| [line 282](../../apps/control/datetime.inc#L282) | `1627` | `DU_LABEL` | `_("Automatic synchronization runs weekly when connected.")` |
| [line 286](../../apps/control/datetime.inc#L286) | `C_TIME_NOTE1` | `DU_LABEL` | `a->dt_tab == 2 ? "" : a->dt_tab ? a->dt_dst_line : a->dt_zone_line` |

### `dialup.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 59](../../apps/control/dialup.inc#L59) | `CP_DUN_BACK` | `DU_BUTTON` | `_("Connections")` |
| [line 60](../../apps/control/dialup.inc#L60) | `CP_DUN_REFRESH` | `DU_BUTTON` | `_("Refresh status")` |
| [line 62](../../apps/control/dialup.inc#L62) | `CP_DUN_LIST` | `DU_COMBO` | `""` |
| [line 70](../../apps/control/dialup.inc#L70) | `8950+(int)i` | `DU_LABEL` | `labels[i]` |
| [line 73](../../apps/control/dialup.inc#L73) | `CP_DUN_VPN` | `DU_COMBO` | `""` |
| [line 76](../../apps/control/dialup.inc#L76) | `8954` | `DU_LABEL` | `_("COM port Baud Idle timeout (seconds)")` |
| [line 77](../../apps/control/dialup.inc#L77) | `nums[i]` | `DU_EDIT` | `value` |
| [line 80](../../apps/control/dialup.inc#L80) | `bits[i]` | `DU_CHECKBOX` | `names[i]` |
| [line 87](../../apps/control/dialup.inc#L87) | `CP_DUN_STORE` | `DU_BUTTON` | `_("Save")` |
| [line 87](../../apps/control/dialup.inc#L87) | `CP_DUN_DELETE` | `DU_BUTTON` | `_("Remove")` |
| [line 88](../../apps/control/dialup.inc#L88) | `CP_DUN_DIAL` | `DU_BUTTON` | `_("Connect")` |
| [line 88](../../apps/control/dialup.inc#L88) | `CP_DUN_HANGUP` | `DU_BUTTON` | `_("Disconnect")` |

### `driver_pack_ui.c`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 28](../../apps/control/driver_pack_ui.c#L28) | `CP_PACK_PREVIEW` | `dialog` | `_("Install driver from pack")` |
| [line 42](../../apps/control/driver_pack_ui.c#L42) | `CP_PACK_FILES` | `dialog` | `_("Driver package files")` |
| [line 66](../../apps/control/driver_pack_ui.c#L66) | `CP_PACK_PREVIEW` | `dialog` | `_("Install driver from pack")` |
| [line 75](../../apps/control/driver_pack_ui.c#L75) | `CP_PACK_LOCATION` | `dialog` | `_("Install driver from pack")` |
| [line 78](../../apps/control/driver_pack_ui.c#L78) | `CP_PACK_CONFIRM_REMOVE` | `dialog` | `_("Remove driver package")` |

### `fonts.c`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 357](../../apps/control/fonts.c#L357) | `CP_FONT_CONFIRM` | `dialog` | `_("Delete Font")` |
| [line 361](../../apps/control/fonts.c#L361) | `CP_FONT_CONFIRM` | `dialog` | `_("Delete Font")` |

### `game_properties.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 238](../../apps/control/game_properties.inc#L238) | `2216` | `DU_LABEL` | `_("&Game:")` |
| [line 239](../../apps/control/game_properties.inc#L239) | `G_GAME` | `DU_COMBO` | `""` |
| [line 240](../../apps/control/game_properties.inc#L240) | `G_BACK` | `DU_BUTTON` | `_("Game controllers")` |
| [line 268](../../apps/control/game_properties.inc#L268) | `2218` | `DU_LABEL` | `_("&Joystick:")` |
| [line 269](../../apps/control/game_properties.inc#L269) | `G_JOY` | `DU_COMBO` | `""` |
| [line 270](../../apps/control/game_properties.inc#L270) | `G_DOS` | `DU_BUTTON` | `_("Use DOS selection")` |
| [line 271](../../apps/control/game_properties.inc#L271) | `G_JOY_NOTE` | `DU_LABEL` | `a->game_discovering ? _("Discovering connected controllers...") : a->game_discovery_error ? _("Controller discovery failed. Refresh to try again.") : j->attached==3 ? _("Saved controller missing; first available joystick (or none) at start.") : _("Choose the DOS default, no joystick, or a connected controller.")` |
| [line 277](../../apps/control/game_properties.inc#L277) | `2219+(int)i` | `DU_LABEL` | `label` |
| [line 279](../../apps/control/game_properties.inc#L279) | `G_COM1+(int)i` | `DU_COMBO` | `""` |
| [line 283](../../apps/control/game_properties.inc#L283) | `2217` | `DU_LABEL` | `_("&LPT1:")` |
| [line 284](../../apps/control/game_properties.inc#L284) | `G_LPT` | `DU_COMBO` | `""` |
| [line 287](../../apps/control/game_properties.inc#L287) | `2223` | `DU_LABEL` | `file ? _("&Output file:") : _("&Port:")` |
| [line 288](../../apps/control/game_properties.inc#L288) | `G_PORT` | `DU_COMBO` | `""` |
| [line 290](../../apps/control/game_properties.inc#L290) | `G_PATH` | `DU_EDIT` | `a->game_ports.path` |
| [line 291](../../apps/control/game_properties.inc#L291) | `G_NOTE` | `DU_LABEL` | `a->game_note` |
| [line 292](../../apps/control/game_properties.inc#L292) | `G_APPLY` | `DU_BUTTON` | `_("Apply")` |
| [line 293](../../apps/control/game_properties.inc#L293) | `G_REFRESH` | `DU_BUTTON` | `_("Refresh")` |

### `hardware.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 114](../../apps/control/hardware.inc#L114) | `H_DM_PRINT_SHEET` | `dialog` | `_("Print Device Manager report")` |
| [line 123](../../apps/control/hardware.inc#L123) | `H_DM_REPORT0 + i` | `DU_RADIO` | `labels[i]` |
| [line 180](../../apps/control/hardware.inc#L180) | `H_DM_RESULT` | `dialog` | `title` |
| [line 233](../../apps/control/hardware.inc#L233) | `H_LINE0 + (*slot)++` | `DU_LABEL` | `line` |
| [line 241](../../apps/control/hardware.inc#L241) | `H_LINE0 + (*slot)++` | `DU_LABEL` | `line` |
| [line 245](../../apps/control/hardware.inc#L245) | `H_LINE0 + (*slot)++` | `DU_LABEL` | `line` |
| [line 285](../../apps/control/hardware.inc#L285) | `H_DM_RESTART` | `dialog` | `_("Device Manager")` |
| [line 286](../../apps/control/hardware.inc#L286) | `H_DM_RESULT` | `dialog` | `_("Device Manager")` |
| [line 301](../../apps/control/hardware.inc#L301) | `H_DM_NAME` | `dialog` | `_("Update Driver")` |
| [line 311](../../apps/control/hardware.inc#L311) | `H_DM_CONFIRM` | `dialog` | `_("Confirm Device Disable")` |
| [line 313](../../apps/control/hardware.inc#L313) | `H_DM_CONFIRM` | `dialog` | `_("Confirm Device Removal")` |
| [line 320](../../apps/control/hardware.inc#L320) | `H_DM_TITLE` | `DU_LABEL` | `line` |
| [line 321](../../apps/control/hardware.inc#L321) | `H_DM_HELP` | `DU_LABEL` | `_("Select the driver to use for this device at the next start:")` |
| [line 329](../../apps/control/hardware.inc#L329) | `H_DM_LIST` | `DU_LISTVIEW` | `""` |
| [line 333](../../apps/control/hardware.inc#L333) | `H_DM_APPLY` | `DU_BUTTON` | `_("Update")` |
| [line 334](../../apps/control/hardware.inc#L334) | `H_DM_OTHER` | `DU_BUTTON` | `_("Other...")` |
| [line 335](../../apps/control/hardware.inc#L335) | `H_DM_CANCEL` | `DU_BUTTON` | `_("Cancel")` |
| [line 354](../../apps/control/hardware.inc#L354) | `H_AW_TITLE` | `DU_LABEL` | `aw_title(page)` |
| [line 366](../../apps/control/hardware.inc#L366) | `H_AW_YES` | `DU_RADIO` | `_("&Yes (Recommended)")` |
| [line 367](../../apps/control/hardware.inc#L367) | `H_AW_NO` | `DU_RADIO` | `_("&No, I want to select the hardware from a list")` |
| [line 371](../../apps/control/hardware.inc#L371) | `H_AW_PROGRESS` | `DU_PROGRESS` | `""` |
| [line 382](../../apps/control/hardware.inc#L382) | `H_AW_LIST` | `DU_LISTVIEW` | `""` |
| [line 399](../../apps/control/hardware.inc#L399) | `H_AW_LIST` | `DU_LISTVIEW` | `""` |
| [line 417](../../apps/control/hardware.inc#L417) | `H_AW_LIST` | `DU_LISTVIEW` | `""` |
| [line 442](../../apps/control/hardware.inc#L442) | `H_AW_SEP` | `DU_SEPARATOR` | `""` |
| [line 443](../../apps/control/hardware.inc#L443) | `H_AW_BACK` | `DU_BUTTON` | `_("< Back")` |
| [line 444](../../apps/control/hardware.inc#L444) | `H_AW_NEXT` | `DU_BUTTON` | `next_label` |
| [line 446](../../apps/control/hardware.inc#L446) | `H_AW_RESTART` | `DU_BUTTON` | `_("Restart...")` |
| [line 449](../../apps/control/hardware.inc#L449) | `H_AW_CANCEL` | `DU_BUTTON` | `_("Cancel")` |
| [line 574](../../apps/control/hardware.inc#L574) | `kind` | `dialog` | `title` |
| [line 582](../../apps/control/hardware.inc#L582) | `1780 + (int)i` | `DU_RADIO` | `names[i]` |
| [line 585](../../apps/control/hardware.inc#L585) | `1783` | `DU_TRACKBAR` | `_("Read-ahead")` |
| [line 589](../../apps/control/hardware.inc#L589) | `1784` | `DU_TRACKBAR` | `_("Hardware acceleration")` |
| [line 591](../../apps/control/hardware.inc#L591) | `1794` | `DU_LABEL` | `C_("acceleration","None")` |
| [line 592](../../apps/control/hardware.inc#L592) | `1795` | `DU_LABEL` | `C_("acceleration","Full")` |
| [line 597](../../apps/control/hardware.inc#L597) | `1785 + (int)i` | `DU_RADIO` | `names[i]` |
| [line 601](../../apps/control/hardware.inc#L601) | `1788` | `DU_EDIT` | `min` |
| [line 602](../../apps/control/hardware.inc#L602) | `1789` | `DU_EDIT` | `max` |
| [line 603](../../apps/control/hardware.inc#L603) | `1790` | `DU_LABEL` | `_("Minimum (KiB) Maximum (KiB)")` |
| [line 605](../../apps/control/hardware.inc#L605) | `1791` | `DU_LABEL` | `_("Hard disk (C..Z):")` |
| [line 606](../../apps/control/hardware.inc#L606) | `1792` | `DU_EDIT` | `drive` |
| [line 607](../../apps/control/hardware.inc#L607) | `1793` | `DU_LABEL` | `_("An unavailable drive leaves virtual memory disabled.")` |
| [line 614](../../apps/control/hardware.inc#L614) | `1796` | `DU_LABEL` | `help` |
| [line 659](../../apps/control/hardware.inc#L659) | `H_PF_FILE` | `DU_LABEL` | `_("Performance status")` |
| [line 661](../../apps/control/hardware.inc#L661) | `H_PF_BASE + k` | `DU_LABEL` | `names[k]` |
| [line 662](../../apps/control/hardware.inc#L662) | `H_PF_BASE + 10 + k` | `DU_LABEL` | `values[k]` |
| [line 664](../../apps/control/hardware.inc#L664) | `H_PF_VERDICT` | `DU_LABEL` | `a->perf.verdict` |
| [line 665](../../apps/control/hardware.inc#L665) | `H_PF_BTN_FILE` | `DU_BUTTON` | `_("File System...")` |
| [line 666](../../apps/control/hardware.inc#L666) | `H_PF_GFX` | `DU_BUTTON` | `_("Graphics...")` |
| [line 667](../../apps/control/hardware.inc#L667) | `H_PF_VM` | `DU_BUTTON` | `_("Virtual Memory...")` |
| [line 668](../../apps/control/hardware.inc#L668) | `H_PF_NOTE` | `DU_LABEL` | `_("Changes to these settings take effect after restarting the computer.")` |
| [line 708](../../apps/control/hardware.inc#L708) | `H_HP_LABEL` | `DU_LABEL` | `_("Available hardware profiles:")` |
| [line 710](../../apps/control/hardware.inc#L710) | `H_HP_LIST` | `DU_LISTVIEW` | `""` |
| [line 713](../../apps/control/hardware.inc#L713) | `H_HP_PROPS` | `DU_BUTTON` | `_("Properties...")` |
| [line 714](../../apps/control/hardware.inc#L714) | `H_HP_COPY` | `DU_BUTTON` | `_("Copy...")` |
| [line 715](../../apps/control/hardware.inc#L715) | `H_HP_RENAME` | `DU_BUTTON` | `_("Rename...")` |
| [line 716](../../apps/control/hardware.inc#L716) | `H_HP_DELETE` | `DU_BUTTON` | `_("Delete")` |
| [line 717](../../apps/control/hardware.inc#L717) | `H_HP_UP` | `DU_BUTTON` | `_("Move Up")` |
| [line 718](../../apps/control/hardware.inc#L718) | `H_HP_DOWN` | `DU_BUTTON` | `_("Move Down")` |
| [line 719](../../apps/control/hardware.inc#L719) | `H_HP_DEFAULT` | `DU_BUTTON` | `_("Set Default")` |
| [line 720](../../apps/control/hardware.inc#L720) | `H_HP_GROUP` | `DU_GROUP` | `_("When CiukiOS starts")` |
| [line 721](../../apps/control/hardware.inc#L721) | `H_HP_WAIT_USER` | `DU_RADIO` | `_("Wait until I select a hardware profile")` |
| [line 722](../../apps/control/hardware.inc#L722) | `H_HP_WAIT_TIME` | `DU_RADIO` | `_("Select the default profile if I do not choose in")` |
| [line 723](../../apps/control/hardware.inc#L723) | `H_HP_SECONDS` | `DU_EDIT` | `a->hp_wait_text` |
| [line 724](../../apps/control/hardware.inc#L724) | `H_HP_SECONDS_L` | `DU_LABEL` | `_("seconds")` |
| [line 725](../../apps/control/hardware.inc#L725) | `H_HP_APPLY` | `DU_BUTTON` | `_("Apply")` |
| [line 775](../../apps/control/hardware.inc#L775) | `H_HP_SHEET` | `dialog` | `_("Hardware Profile Properties")` |
| [line 779](../../apps/control/hardware.inc#L779) | `H_HP_SHEET_NAME` | `DU_EDIT` | `p->name` |
| [line 780](../../apps/control/hardware.inc#L780) | `H_HP_SHEET_PORTABLE` | `DU_CHECKBOX` | `_("This is a &portable computer")` |
| [line 798](../../apps/control/hardware.inc#L798) | `H_HP_COPY_DLG` | `dialog` | `_("Copy Profile")` |
| [line 802](../../apps/control/hardware.inc#L802) | `H_HP_RENAME_DLG` | `dialog` | `_("Rename Profile")` |
| [line 819](../../apps/control/hardware.inc#L819) | `H_HP_DELETE_DLG` | `dialog` | `_("Confirm Profile Delete")` |
| [line 905](../../apps/control/hardware.inc#L905) | `H_DM_NAME` | `dialog` | `_("Update Driver")` |

### `internet.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 24](../../apps/control/internet.inc#L24) | `b[i].id` | `DU_BUTTON` | `_(b[i].label)` |
| [line 110](../../apps/control/internet.inc#L110) | `I_D_COLORS` | `dialog` | `_("Colors")` |
| [line 113](../../apps/control/internet.inc#L113) | `1840` | `DU_CHECKBOX` | `_("Use &Windows colors")` |
| [line 114](../../apps/control/internet.inc#L114) | `1841` | `DU_CHECKBOX` | `_("Use &hover color")` |
| [line 120](../../apps/control/internet.inc#L120) | `1842+(int)i` | `DU_LABEL` | `labels[i]` |
| [line 121](../../apps/control/internet.inc#L121) | `1847+(int)i` | `DU_EDIT` | `hex` |
| [line 123](../../apps/control/internet.inc#L123) | `1852` | `DU_LABEL` | `""` |
| [line 140](../../apps/control/internet.inc#L140) | `I_D_FONTS` | `dialog` | `_("Fonts")` |
| [line 142](../../apps/control/internet.inc#L142) | `1853` | `DU_LABEL` | `_("&Web page font:")` |
| [line 143](../../apps/control/internet.inc#L143) | `1854` | `DU_COMBO` | `""` |
| [line 145](../../apps/control/internet.inc#L145) | `1855` | `DU_LABEL` | `_("Text &size:")` |
| [line 146](../../apps/control/internet.inc#L146) | `1856` | `DU_COMBO` | `""` |
| [line 164](../../apps/control/internet.inc#L164) | `I_D_LANGUAGES` | `dialog` | `_("Language Preference")` |
| [line 167](../../apps/control/internet.inc#L167) | `1857` | `DU_LABEL` | `_("&Languages (for example it-IT, en-US):")` |
| [line 168](../../apps/control/internet.inc#L168) | `1858` | `DU_EDIT` | `a->internet.languages` |
| [line 169](../../apps/control/internet.inc#L169) | `1859` | `DU_LABEL` | `""` |
| [line 189](../../apps/control/internet.inc#L189) | `I_D_ACCESSIBILITY` | `dialog` | `_("Accessibility")` |
| [line 192](../../apps/control/internet.inc#L192) | `1860` | `DU_CHECKBOX` | `_("Ignore &colors specified on Web pages")` |
| [line 193](../../apps/control/internet.inc#L193) | `1861` | `DU_CHECKBOX` | `_("Ignore &font styles specified on Web pages")` |
| [line 194](../../apps/control/internet.inc#L194) | `1862` | `DU_CHECKBOX` | `_("Ignore font si&zes specified on Web pages")` |
| [line 195](../../apps/control/internet.inc#L195) | `1863` | `DU_CHECKBOX` | `_("Format documents using my &style sheet")` |
| [line 196](../../apps/control/internet.inc#L196) | `1864` | `DU_EDIT` | `o->user_css` |
| [line 197](../../apps/control/internet.inc#L197) | `1865` | `DU_LABEL` | `""` |
| [line 217](../../apps/control/internet.inc#L217) | `I_D_LAN` | `dialog` | `_("Proxy Settings")` |
| [line 220](../../apps/control/internet.inc#L220) | `1866` | `DU_CHECKBOX` | `_("&Use the same proxy server for all protocols")` |
| [line 221](../../apps/control/internet.inc#L221) | `1867` | `DU_LABEL` | `_("&Secure:")` |
| [line 222](../../apps/control/internet.inc#L222) | `1868` | `DU_EDIT` | `o->secure_proxy` |
| [line 223](../../apps/control/internet.inc#L223) | `1869` | `DU_EDIT` | `port` |
| [line 224](../../apps/control/internet.inc#L224) | `1870` | `DU_LABEL` | `_("Do not use proxy server for addresses beginning with:")` |
| [line 225](../../apps/control/internet.inc#L225) | `1871` | `DU_EDIT` | `o->proxy_exceptions` |
| [line 226](../../apps/control/internet.inc#L226) | `1872` | `DU_LABEL` | `_("Use semicolons ( ; ) to separate entries; * matches any text.")` |
| [line 227](../../apps/control/internet.inc#L227) | `1874` | `DU_LABEL` | `_("<local> bypasses the proxy for names without a dot.")` |
| [line 228](../../apps/control/internet.inc#L228) | `1873` | `DU_LABEL` | `""` |
| [line 265](../../apps/control/internet.inc#L265) | `I_POLICY` | `dialog` | `_("Security Settings")` |
| [line 271](../../apps/control/internet.inc#L271) | `c?1764+(int)c:1760` | `DU_LABEL` | `_(columns[c])` |
| [line 273](../../apps/control/internet.inc#L273) | `1761+(int)zone` | `DU_LABEL` | `zones[zone]` |
| [line 275](../../apps/control/internet.inc#L275) | `1770+(int)zone*3+(int)action` | `DU_CHECKBOX` | `_("Allow")` |
| [line 280](../../apps/control/internet.inc#L280) | `1782+(int)zone` | `DU_CHECKBOX` | `_("Prompt")` |
| [line 284](../../apps/control/internet.inc#L284) | `1786` | `DU_LABEL` | `_("Reset zone:")` |
| [line 285](../../apps/control/internet.inc#L285) | `I_D_RESET_ZONE` | `DU_COMBO` | `""` |
| [line 287](../../apps/control/internet.inc#L287) | `I_D_RESET_LEVEL` | `DU_COMBO` | `""` |
| [line 289](../../apps/control/internet.inc#L289) | `I_D_RESET` | `DU_BUTTON` | `_("&Reset")` |
| [line 307](../../apps/control/internet.inc#L307) | `I_ADVISOR` | `dialog` | `_("Content Advisor")` |
| [line 309](../../apps/control/internet.inc#L309) | `1790` | `DU_CHECKBOX` | `_("Enable RSACi content ratings")` |
| [line 310](../../apps/control/internet.inc#L310) | `1791` | `DU_CHECKBOX` | `_("Users can see sites that have no rating")` |
| [line 312](../../apps/control/internet.inc#L312) | `1792+(int)i` | `DU_LABEL` | `labels[i]` |
| [line 313](../../apps/control/internet.inc#L313) | `1796+(int)i` | `DU_TRACKBAR` | `labels[i]` |
| [line 316](../../apps/control/internet.inc#L316) | `1800` | `DU_LABEL` | `_("Always allow these exact hosts (separate with ;):")` |
| [line 317](../../apps/control/internet.inc#L317) | `1801` | `DU_EDIT` | `a->internet.approved` |
| [line 318](../../apps/control/internet.inc#L318) | `1802` | `DU_LABEL` | `a->machine_locked ? _("Only administrators can change Content Advisor.") : _("Maximum level: 0 (none) to 4 (unrestricted).")` |
| [line 339](../../apps/control/internet.inc#L339) | `I_TAB0+(int)i` | `DU_BUTTON` | `pages[i]` |
| [line 344](../../apps/control/internet.inc#L344) | `1740` | `DU_LABEL` | `_("Home page (http, https, file or about)")` |
| [line 349](../../apps/control/internet.inc#L349) | `I_HOME` | `DU_EDIT` | `a->internet.home` |
| [line 352](../../apps/control/internet.inc#L352) | `1741` | `DU_LABEL` | `_("Proxy host (blank connects directly), port")` |
| [line 353](../../apps/control/internet.inc#L353) | `I_PROXY` | `DU_EDIT` | `a->internet.proxy` |
| [line 354](../../apps/control/internet.inc#L354) | `I_PORT` | `DU_EDIT` | `number` |
| [line 355](../../apps/control/internet.inc#L355) | `1742` | `DU_LABEL` | `_("Memory cache (0 to 16 MiB)")` |
| [line 361](../../apps/control/internet.inc#L361) | `I_CACHE` | `DU_EDIT` | `number` |
| [line 364](../../apps/control/internet.inc#L364) | `1743` | `DU_LABEL` | `_("Default search page (http or https)")` |
| [line 365](../../apps/control/internet.inc#L365) | `I_SEARCH` | `DU_EDIT` | `a->internet.search` |
| [line 366](../../apps/control/internet.inc#L366) | `CP_INTERNET_WEB` | `DU_BUTTON` | `_("Desktop Web...")` |
| [line 369](../../apps/control/internet.inc#L369) | `1740` | `DU_LABEL` | `_("Days to keep pages in history (0 to 999)")` |
| [line 370](../../apps/control/internet.inc#L370) | `I_DAYS` | `DU_EDIT` | `number` |
| [line 371](../../apps/control/internet.inc#L371) | `I_CLEAR` | `DU_BUTTON` | `_("Clear History")` |
| [line 372](../../apps/control/internet.inc#L372) | `1741` | `DU_LABEL` | `_("Clearing applies to every open browser window.")` |
| [line 375](../../apps/control/internet.inc#L375) | `1740` | `DU_LABEL` | `_("Trusted sites (exact host names, separated by ;)")` |
| [line 376](../../apps/control/internet.inc#L376) | `I_TRUSTED` | `DU_EDIT` | `a->internet.trusted` |
| [line 377](../../apps/control/internet.inc#L377) | `1741` | `DU_LABEL` | `_("Restricted sites (take precedence over trusted sites)")` |
| [line 378](../../apps/control/internet.inc#L378) | `I_RESTRICTED` | `DU_EDIT` | `a->internet.restricted` |
| [line 380](../../apps/control/internet.inc#L380) | `I_SCRIPT0+(int)i` | `DU_CHECKBOX` | `zones[i]` |
| [line 381](../../apps/control/internet.inc#L381) | `I_POLICY` | `DU_BUTTON` | `_("Custom Level...")` |
| [line 385](../../apps/control/internet.inc#L385) | `1740` | `DU_LABEL` | `_("LAN connection uses the proxy configured on General.")` |
| [line 386](../../apps/control/internet.inc#L386) | `1741` | `DU_LABEL` | `_("Proxy user name (Basic authentication)")` |
| [line 387](../../apps/control/internet.inc#L387) | `I_USER` | `DU_EDIT` | `a->internet.proxy_user` |
| [line 388](../../apps/control/internet.inc#L388) | `1742` | `DU_LABEL` | `_("Proxy password (leave unchanged to keep the saved password)")` |
| [line 389](../../apps/control/internet.inc#L389) | `I_PASSWORD` | `DU_EDIT` | `a->internet.proxy_password[0]?"********":""` |
| [line 390](../../apps/control/internet.inc#L390) | `I_BYPASS` | `DU_CHECKBOX` | `_("Bypass proxy for local intranet addresses")` |
| [line 391](../../apps/control/internet.inc#L391) | `CP_DUN_OPEN` | `DU_BUTTON` | `_("Dial-Up Networking...")` |
| [line 392](../../apps/control/internet.inc#L392) | `I_LAN` | `DU_BUTTON` | `_("LAN &Settings...")` |
| [line 395](../../apps/control/internet.inc#L395) | `1740` | `DU_LABEL` | `_("Web browser: NetSurf")` |
| [line 396](../../apps/control/internet.inc#L396) | `I_DEFAULT` | `DU_BUTTON` | `_("Make NetSurf the default")` |
| [line 397](../../apps/control/internet.inc#L397) | `1741` | `DU_LABEL` | `a->host.internet_default?_("Web and HTML file associations are shared with Files."):_("Default program settings are not available.")` |
| [line 398](../../apps/control/internet.inc#L398) | `I_PROGRAMS` | `DU_BUTTON` | `_("File Types / Open With...")` |
| [line 401](../../apps/control/internet.inc#L401) | `1740` | `DU_LABEL` | `_("Block these exact host names in every zone (separate with ;).")` |
| [line 402](../../apps/control/internet.inc#L402) | `I_BLOCKED` | `DU_EDIT` | `a->internet.blocked` |
| [line 403](../../apps/control/internet.inc#L403) | `1741` | `DU_LABEL` | `_("Blocked sites cannot load pages, images, scripts or downloads.")` |
| [line 404](../../apps/control/internet.inc#L404) | `1742` | `DU_LABEL` | `_("Forms are blocked too. Trusted sites do not override this list.")` |
| [line 405](../../apps/control/internet.inc#L405) | `CP_CERT_OPEN` | `DU_BUTTON` | `_("Certificates...")` |
| [line 406](../../apps/control/internet.inc#L406) | `I_ADVISOR` | `DU_BUTTON` | `_("Content Advisor...")` |
| [line 407](../../apps/control/internet.inc#L407) | `CP_RATING_OPEN` | `DU_BUTTON` | `_("Custom rating services (.rat)...")` |
| [line 414](../../apps/control/internet.inc#L414) | `1740` | `DU_LABEL` | `_("Multimedia")` |
| [line 415](../../apps/control/internet.inc#L415) | `I_PICTURES` | `DU_CHECKBOX` | `_("Show &pictures")` |
| [line 416](../../apps/control/internet.inc#L416) | `I_ANIMATIONS` | `DU_CHECKBOX` | `_("Play &animations")` |
| [line 417](../../apps/control/internet.inc#L417) | `1741` | `DU_LABEL` | `_("Browsing")` |
| [line 418](../../apps/control/internet.inc#L418) | `1742` | `DU_LABEL` | `_("&Underline links:")` |
| [line 421](../../apps/control/internet.inc#L421) | `I_UNDERLINE` | `DU_COMBO` | `""` |
| [line 422](../../apps/control/internet.inc#L422) | `I_ADDRESS_SEARCH` | `DU_CHECKBOX` | `_("Search from the Address &bar")` |
| [line 423](../../apps/control/internet.inc#L423) | `1743` | `DU_LABEL` | `_("Printing")` |
| [line 424](../../apps/control/internet.inc#L424) | `I_PRINT_BACK` | `DU_CHECKBOX` | `_("Print background colors and &images")` |
| [line 428](../../apps/control/internet.inc#L428) | `1749` | `DU_LABEL` | `_("Saved settings apply to new browser windows.")` |

### `joystick.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 142](../../apps/control/joystick.inc#L142) | `J_NAME` | `DU_LABEL` | `_("Select Next to discover a game controller.")` |
| [line 143](../../apps/control/joystick.inc#L143) | `J_POSITION` | `DU_LABEL` | `""` |
| [line 144](../../apps/control/joystick.inc#L144) | `J_NEXT` | `DU_BUTTON` | `_("Next")` |
| [line 145](../../apps/control/joystick.inc#L145) | `J_CALIBRATE` | `DU_BUTTON` | `_("Calibrate")` |
| [line 146](../../apps/control/joystick.inc#L146) | `J_CAPTURE` | `DU_BUTTON` | `_("Capture")` |
| [line 147](../../apps/control/joystick.inc#L147) | `J_MODE` | `DU_BUTTON` | `_("Analog wiring 1/2 sticks")` |
| [line 148](../../apps/control/joystick.inc#L148) | `J_INSTRUCTIONS` | `DU_LABEL` | `_("Three-point calibration applies to the selected USB or analog controller.")` |
| [line 149](../../apps/control/joystick.inc#L149) | `J_ROUTE` | `DU_BUTTON` | `_("Use as DOS stick A")` |
| [line 150](../../apps/control/joystick.inc#L150) | `J_SECOND` | `DU_BUTTON` | `_("Use as DOS stick B")` |
| [line 151](../../apps/control/joystick.inc#L151) | `J_OFF` | `DU_BUTTON` | `_("Disable DOS input")` |
| [line 152](../../apps/control/joystick.inc#L152) | `J_PROPERTIES` | `DU_BUTTON` | `_("Game properties...")` |
| [line 153](../../apps/control/joystick.inc#L153) | `J_GAME` | `DU_LABEL` | `_("Choose a joystick and COM/LPT bindings for each game.")` |

### `midicustom.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 55](../../apps/control/midicustom.inc#L55) | `CP_MC_SINGLE` | `DU_RADIO` | `_("Single instrument")` |
| [line 56](../../apps/control/midicustom.inc#L56) | `CP_MC_OUTPUT` | `DU_COMBO` | `""` |
| [line 57](../../apps/control/midicustom.inc#L57) | `CP_MC_CUSTOM` | `DU_RADIO` | `_("Custom configuration")` |
| [line 59](../../apps/control/midicustom.inc#L59) | `CP_MC_SCHEME` | `DU_COMBO` | `""` |
| [line 64](../../apps/control/midicustom.inc#L64) | `ids[i]` | `DU_BUTTON` | `labels[i]` |
| [line 67](../../apps/control/midicustom.inc#L67) | `CP_MC_ADD` | `DU_BUTTON` | `_("Add New Instrument...")` |
| [line 69](../../apps/control/midicustom.inc#L69) | `9518` | `DU_LABEL` | `_("External instruments (detected MIDI ports):")` |
| [line 71](../../apps/control/midicustom.inc#L71) | `CP_MC_LIST` | `DU_LISTVIEW` | `""` |
| [line 108](../../apps/control/midicustom.inc#L108) | `CP_MC_DIALOG` | `dialog` | `_("Configure MIDI scheme")` |
| [line 110](../../apps/control/midicustom.inc#L110) | `9519` | `DU_LABEL` | `_("Name:")` |
| [line 111](../../apps/control/midicustom.inc#L111) | `CP_MC_NAME` | `DU_EDIT` | `fresh ? "" : a->mc_edit.schemes[a->mc_edit.selected].name` |
| [line 117](../../apps/control/midicustom.inc#L117) | `CP_MC_CHANNEL` | `DU_LISTVIEW` | `""` |
| [line 120](../../apps/control/midicustom.inc#L120) | `9524` | `DU_LABEL` | `_("Instrument for the selected channel:")` |
| [line 121](../../apps/control/midicustom.inc#L121) | `CP_MC_OUTPUT` | `DU_COMBO` | `""` |
| [line 164](../../apps/control/midicustom.inc#L164) | `CP_MC_WIZARD` | `dialog` | `_("Add New Instrument")` |
| [line 168](../../apps/control/midicustom.inc#L168) | `9520` | `DU_LABEL` | `_("Instrument name:")` |
| [line 169](../../apps/control/midicustom.inc#L169) | `CP_MC_NAME` | `DU_EDIT` | `a->mc_wizard_name` |
| [line 170](../../apps/control/midicustom.inc#L170) | `9521` | `DU_LABEL` | `_("Connected to MIDI port:")` |
| [line 171](../../apps/control/midicustom.inc#L171) | `CP_MC_PORT` | `DU_COMBO` | `""` |
| [line 175](../../apps/control/midicustom.inc#L175) | `9522` | `DU_LABEL` | `_("Instrument definition file (optional):")` |
| [line 176](../../apps/control/midicustom.inc#L176) | `CP_MC_DEFINITION` | `DU_EDIT` | `a->mc_definition` |
| [line 177](../../apps/control/midicustom.inc#L177) | `CP_MC_BROWSE` | `DU_BUTTON` | `_("Browse...")` |
| [line 178](../../apps/control/midicustom.inc#L178) | `9523` | `DU_LABEL` | `_("Leave empty for a General MIDI instrument.")` |

### `midisf.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 77](../../apps/control/midisf.inc#L77) | `9461` | `DU_LABEL` | `_("SoundFonts for the CiukiOS Wavetable Synth:")` |
| [line 87](../../apps/control/midisf.inc#L87) | `CP_SF_LIST` | `DU_LISTVIEW` | `""` |
| [line 100](../../apps/control/midisf.inc#L100) | `ids[i]` | `DU_BUTTON` | `labels[i]` |
| [line 103](../../apps/control/midisf.inc#L103) | `CP_SF_SYSTEM` | `DU_CHECKBOX` | `_("Install for all users (administrators only)")` |
| [line 105](../../apps/control/midisf.inc#L105) | `CP_SF_REVERB` | `DU_CHECKBOX` | `_("Reverb")` |
| [line 106](../../apps/control/midisf.inc#L106) | `CP_SF_CHORUS` | `DU_CHECKBOX` | `_("Chorus")` |
| [line 107](../../apps/control/midisf.inc#L107) | `9462` | `DU_LABEL` | `_("Master gain:")` |
| [line 163](../../apps/control/midisf.inc#L163) | `CP_SF_CONFIRM` | `dialog` | `_("Install SoundFont")` |

### `multimedia.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 8](../../apps/control/multimedia.inc#L8) | `CP_MM_BACK` | `DU_BUTTON` | `_("Sounds and Audio Devices")` |
| [line 9](../../apps/control/multimedia.inc#L9) | `9380` | `DU_LABEL` | `_("Available multimedia controllers and devices")` |
| [line 19](../../apps/control/multimedia.inc#L19) | `CP_MM_LIST` | `DU_LISTVIEW` | `""` |
| [line 21](../../apps/control/multimedia.inc#L21) | `CP_MM_PROPERTIES` | `DU_BUTTON` | `_("Properties...")` |
| [line 22](../../apps/control/multimedia.inc#L22) | `C_MM_HARDWARE` | `DU_BUTTON` | `_("Device Manager...")` |
| [line 23](../../apps/control/multimedia.inc#L23) | `CP_MM_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 24](../../apps/control/multimedia.inc#L24) | `CP_MM_OPEN` | `DU_BUTTON` | `_("Audio / video codecs...")` |
| [line 42](../../apps/control/multimedia.inc#L42) | `CP_MM_BACK` | `DU_BUTTON` | `_("Sounds and Audio Devices")` |
| [line 43](../../apps/control/multimedia.inc#L43) | `9380` | `DU_LABEL` | `_("Installed multimedia codec and driver modules")` |
| [line 45](../../apps/control/multimedia.inc#L45) | `CP_MM_LIST` | `DU_LISTVIEW` | `""` |
| [line 47](../../apps/control/multimedia.inc#L47) | `CP_MM_PROPERTIES` | `DU_BUTTON` | `_("Properties...")` |
| [line 48](../../apps/control/multimedia.inc#L48) | `CP_MM_CONFIGURE` | `DU_BUTTON` | `_("Configure...")` |
| [line 49](../../apps/control/multimedia.inc#L49) | `CP_MM_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 50](../../apps/control/multimedia.inc#L50) | `CP_MM_INSTALL` | `DU_BUTTON` | `_("Install codec...")` |
| [line 51](../../apps/control/multimedia.inc#L51) | `CP_MM_CONTROLLERS` | `DU_BUTTON` | `_("Controllers...")` |
| [line 70](../../apps/control/multimedia.inc#L70) | `9382` | `dialog` | `_("Multimedia device properties")` |
| [line 72](../../apps/control/multimedia.inc#L72) | `CP_MM_INSTALL_PATH` | `dialog` | `_("Install multimedia driver")` |
| [line 77](../../apps/control/multimedia.inc#L77) | `9382` | `dialog` | `_("Multimedia driver properties")` |

### `network.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 113](../../apps/control/network.inc#L113) | `id+100` | `DU_LABEL` | `label` |
| [line 114](../../apps/control/network.inc#L114) | `id` | `DU_EDIT` | `s` |
| [line 127](../../apps/control/network.inc#L127) | `N_LIST` | `DU_LISTVIEW` | `""` |
| [line 135](../../apps/control/network.inc#L135) | `1510` | `DU_LABEL` | `_("No configurable network adapter is available.")` |
| [line 137](../../apps/control/network.inc#L137) | `N_TABS` | `DU_TABS` | `""` |
| [line 142](../../apps/control/network.inc#L142) | `1510` | `DU_LABEL` | `line` |
| [line 144](../../apps/control/network.inc#L144) | `1511` | `DU_LABEL` | `line` |
| [line 146](../../apps/control/network.inc#L146) | `1512` | `DU_LABEL` | `line` |
| [line 148](../../apps/control/network.inc#L148) | `1513` | `DU_LABEL` | `line` |
| [line 149](../../apps/control/network.inc#L149) | `N_ENABLED` | `DU_CHECKBOX` | `_("Enable this network interface")` |
| [line 159](../../apps/control/network.inc#L159) | `1519` | `DU_LABEL` | `_("&Media type:")` |
| [line 160](../../apps/control/network.inc#L160) | `N_MEDIA` | `DU_COMBO` | `""` |
| [line 162](../../apps/control/network.inc#L162) | `1514` | `DU_LABEL` | `_("Resource assignments are managed by the system.")` |
| [line 163](../../apps/control/network.inc#L163) | `N_SHARING` | `DU_BUTTON` | `_("File and Print Sharing...")` |
| [line 165](../../apps/control/network.inc#L165) | `N_AUTO` | `DU_RADIO` | `_("Obtain an IP address automatically")` |
| [line 166](../../apps/control/network.inc#L166) | `N_STATIC` | `DU_RADIO` | `_("Specify an IP address")` |
| [line 173](../../apps/control/network.inc#L173) | `1515` | `DU_LABEL` | `_("Host name:")` |
| [line 173](../../apps/control/network.inc#L173) | `N_HOST` | `DU_EDIT` | `a->network_edit.hostname` |
| [line 174](../../apps/control/network.inc#L174) | `1516` | `DU_LABEL` | `_("Domain:")` |
| [line 174](../../apps/control/network.inc#L174) | `N_DOMAIN` | `DU_EDIT` | `a->network_edit.domain` |
| [line 178](../../apps/control/network.inc#L178) | `1510` | `DU_LABEL` | `_("IPX/SPX-compatible Protocol - Advanced")` |
| [line 179](../../apps/control/network.inc#L179) | `1511` | `DU_LABEL` | `_("Frame type (machine setting):")` |
| [line 181](../../apps/control/network.inc#L181) | `N_FRAME` | `DU_COMBO` | `""` |
| [line 183](../../apps/control/network.inc#L183) | `1512` | `DU_LABEL` | `_("Auto detects routers; without routers it uses Ethernet 802.2.")` |
| [line 184](../../apps/control/network.inc#L184) | `1513` | `DU_LABEL` | `_("An administrator can save this setting for all adapters.")` |
| [line 187](../../apps/control/network.inc#L187) | `1510` | `DU_LABEL` | `line` |
| [line 188](../../apps/control/network.inc#L188) | `1511` | `DU_LABEL` | `line` |
| [line 189](../../apps/control/network.inc#L189) | `1512+(int)i` | `DU_LABEL` | `line` |
| [line 190](../../apps/control/network.inc#L190) | `1515` | `DU_LABEL` | `line` |
| [line 191](../../apps/control/network.inc#L191) | `1516` | `DU_LABEL` | `line` |
| [line 192](../../apps/control/network.inc#L192) | `1517` | `DU_LABEL` | `line` |
| [line 193](../../apps/control/network.inc#L193) | `1518` | `DU_LABEL` | `_("Name:")` |
| [line 193](../../apps/control/network.inc#L193) | `N_TEST_NAME` | `DU_EDIT` | `a->network_test_name[0] ? a->network_test_name : "example.com"` |
| [line 194](../../apps/control/network.inc#L194) | `N_TEST` | `DU_BUTTON` | `_("Test")` |
| [line 196](../../apps/control/network.inc#L196) | `N_RENEW` | `DU_BUTTON` | `_("Renew")` |
| [line 197](../../apps/control/network.inc#L197) | `N_RELEASE` | `DU_BUTTON` | `_("Release")` |
| [line 201](../../apps/control/network.inc#L201) | `N_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 202](../../apps/control/network.inc#L202) | `CP_NP_OPEN` | `DU_BUTTON` | `_("Clients and bindings...")` |
| [line 203](../../apps/control/network.inc#L203) | `CP_PROVIDER_OPEN` | `DU_BUTTON` | `_("Services...")` |

### `network_admin.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 26](../../apps/control/network_admin.inc#L26) | `9190` | `dialog` | `_("TCP/IP Properties")` |
| [line 28](../../apps/control/network_admin.inc#L28) | `9191+(int)i` | `DU_RADIO` | `choices[i]` |
| [line 30](../../apps/control/network_admin.inc#L30) | `9194` | `DU_LABEL` | `_("Primary WINS:")` |
| [line 30](../../apps/control/network_admin.inc#L30) | `9195` | `DU_EDIT` | `value` |
| [line 31](../../apps/control/network_admin.inc#L31) | `9196` | `DU_LABEL` | `_("Secondary WINS:")` |
| [line 31](../../apps/control/network_admin.inc#L31) | `9197` | `DU_EDIT` | `value` |
| [line 32](../../apps/control/network_admin.inc#L32) | `9198` | `DU_LABEL` | `_("NetBIOS scope:")` |
| [line 32](../../apps/control/network_admin.inc#L32) | `9199` | `DU_EDIT` | `a->np_record.head.scope` |
| [line 33](../../apps/control/network_admin.inc#L33) | `9200` | `DU_LABEL` | `_("Blank scope uses DHCP option 47. The node type orders the lookup.")` |
| [line 79](../../apps/control/network_admin.inc#L79) | `9180` | `DU_LABEL` | `_("The following network components are installed:")` |
| [line 80](../../apps/control/network_admin.inc#L80) | `CP_NP_LIST` | `DU_LISTVIEW` | `""` |
| [line 83](../../apps/control/network_admin.inc#L83) | `CP_NP_ADD` | `DU_BUTTON` | `_("Add...")` |
| [line 84](../../apps/control/network_admin.inc#L84) | `CP_NP_REMOVE` | `DU_BUTTON` | `_("Remove")` |
| [line 85](../../apps/control/network_admin.inc#L85) | `CP_NP_PROPERTIES` | `DU_BUTTON` | `_("Properties")` |
| [line 86](../../apps/control/network_admin.inc#L86) | `9181` | `DU_LABEL` | `_("Primary Network Logon:")` |
| [line 90](../../apps/control/network_admin.inc#L90) | `CP_NP_PRIMARY` | `DU_COMBO` | `""` |
| [line 92](../../apps/control/network_admin.inc#L92) | `CP_NP_SHARING` | `DU_BUTTON` | `_("File and Print Sharing...")` |
| [line 93](../../apps/control/network_admin.inc#L93) | `CP_NP_WINS` | `DU_BUTTON` | `_("WINS Configuration...")` |
| [line 94](../../apps/control/network_admin.inc#L94) | `CP_NP_DESCRIPTION` | `DU_CANVAS` | `""` |
| [line 97](../../apps/control/network_admin.inc#L97) | `9182` | `DU_LABEL` | `line` |
| [line 113](../../apps/control/network_admin.inc#L113) | `9201` | `dialog` | `_("Client for Microsoft Networks Properties")` |
| [line 114](../../apps/control/network_admin.inc#L114) | `9202` | `DU_LABEL` | `_("Logon validation")` |
| [line 115](../../apps/control/network_admin.inc#L115) | `9203` | `DU_CHECKBOX` | `_("Log on to Windows NT domain")` |
| [line 116](../../apps/control/network_admin.inc#L116) | `9204` | `DU_LABEL` | `_("Windows NT domain:")` |
| [line 117](../../apps/control/network_admin.inc#L117) | `9205` | `DU_EDIT` | `a->np_record.logon_domain` |
| [line 118](../../apps/control/network_admin.inc#L118) | `9206` | `DU_LABEL` | `_("Network logon options")` |
| [line 119](../../apps/control/network_admin.inc#L119) | `9207` | `DU_RADIO` | `_("Quick logon")` |
| [line 120](../../apps/control/network_admin.inc#L120) | `9208` | `DU_RADIO` | `_("Logon and restore network connections")` |
| [line 121](../../apps/control/network_admin.inc#L121) | `9209` | `DU_LABEL` | `_("Quick logon connects network drives when you first use them.")` |
| [line 136](../../apps/control/network_admin.inc#L136) | `9210` | `dialog` | `title` |
| [line 138](../../apps/control/network_admin.inc#L138) | `9211` | `DU_LABEL` | `_("Click the protocols that this adapter will use:")` |
| [line 139](../../apps/control/network_admin.inc#L139) | `9212` | `DU_CHECKBOX` | `_("TCP/IP")` |
| [line 140](../../apps/control/network_admin.inc#L140) | `9213` | `DU_CHECKBOX` | `_("IPX/SPX-compatible Protocol")` |
| [line 142](../../apps/control/network_admin.inc#L142) | `9214` | `DU_LABEL` | `_("Every adapter carries both protocols in CiukiOS.")` |
| [line 145](../../apps/control/network_admin.inc#L145) | `9211` | `DU_LABEL` | `_("Click the network components that will communicate using this protocol.")` |
| [line 146](../../apps/control/network_admin.inc#L146) | `9212` | `DU_CHECKBOX` | `_("Client for Microsoft Networks")` |
| [line 147](../../apps/control/network_admin.inc#L147) | `9213` | `DU_CHECKBOX` | `_("File and printer sharing for Microsoft Networks")` |
| [line 150](../../apps/control/network_admin.inc#L150) | `9214` | `DU_LABEL` | `_("NetBIOS over IPX is not available in CiukiOS.")` |
| [line 194](../../apps/control/network_admin.inc#L194) | `CP_NP_BACK` | `DU_BUTTON` | `_("Back")` |
| [line 194](../../apps/control/network_admin.inc#L194) | `CP_NP_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 196](../../apps/control/network_admin.inc#L196) | `9180` | `DU_LABEL` | `_("Microsoft Network password (remote account)")` |
| [line 197](../../apps/control/network_admin.inc#L197) | `9181` | `DU_LABEL` | `_("Server:")` |
| [line 197](../../apps/control/network_admin.inc#L197) | `CP_NP_SERVER` | `DU_EDIT` | `a->np_record.head.server` |
| [line 198](../../apps/control/network_admin.inc#L198) | `9182` | `DU_LABEL` | `_("User name:")` |
| [line 198](../../apps/control/network_admin.inc#L198) | `CP_NP_USER` | `DU_EDIT` | `a->np_record.head.user` |
| [line 200](../../apps/control/network_admin.inc#L200) | `9183+(int)i` | `DU_LABEL` | `names[i]` |
| [line 200](../../apps/control/network_admin.inc#L200) | `CP_NP_OLD+(int)i` | `DU_CANVAS` | `""` |
| [line 201](../../apps/control/network_admin.inc#L201) | `9186` | `DU_LABEL` | `_("Use 1 to 14 ASCII characters for this network password.")` |
| [line 203](../../apps/control/network_admin.inc#L203) | `CP_NP_APPLY` | `DU_BUTTON` | `a->np_password ? _("Change Password") : _("Apply")` |

### `notifications.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 50](../../apps/control/notifications.inc#L50) | `C_NF_LABEL` | `DU_LABEL` | `_("Notifications appear below the top bar and stay in the notification history.")` |
| [line 51](../../apps/control/notifications.inc#L51) | `C_NF_SHOW` | `DU_CHECKBOX` | `_("Show notifications")` |
| [line 52](../../apps/control/notifications.inc#L52) | `C_NF_SOUNDS` | `DU_CHECKBOX` | `_("Play a sound for warnings and errors")` |
| [line 53](../../apps/control/notifications.inc#L53) | `C_NF_DND` | `DU_CHECKBOX` | `_("Do not disturb while a program runs full screen")` |
| [line 54](../../apps/control/notifications.inc#L54) | `C_NF_LIST_LABEL` | `DU_LABEL` | `_("Applications whose notifications are not shown:")` |
| [line 55](../../apps/control/notifications.inc#L55) | `C_NF_LIST` | `DU_LISTVIEW` | `""` |
| [line 57](../../apps/control/notifications.inc#L57) | `C_NF_UNMUTE` | `DU_BUTTON` | `_("Show again")` |
| [line 58](../../apps/control/notifications.inc#L58) | `C_NF_HINT` | `DU_LABEL` | `_("Right-click a notification to hide those of its application.")` |

### `power.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 97](../../apps/control/power.inc#L97) | `base` | `DU_GROUP` | `title` |
| [line 98](../../apps/control/power.inc#L98) | `base + 1` | `DU_CHECKBOX` | `check` |
| [line 102](../../apps/control/power.inc#L102) | `base + 3` | `DU_LABEL` | `v` |
| [line 103](../../apps/control/power.inc#L103) | `base + 4` | `DU_CHECKBOX` | `_("&Sound alarm")` |
| [line 104](../../apps/control/power.inc#L104) | `base + 5` | `DU_CHECKBOX` | `_("&Display message")` |
| [line 105](../../apps/control/power.inc#L105) | `base + 6` | `DU_LABEL` | `_("When the alarm goes off, the computer will:")` |
| [line 106](../../apps/control/power.inc#L106) | `base + 7` | `DU_BUTTON` | `pw_action_name(pp_action_effective(m->action, pw_standby(a)))` |
| [line 108](../../apps/control/power.inc#L108) | `base + 8` | `DU_CHECKBOX` | `_("&Force stand by or shutdown even if a program stops responding")` |
| [line 129](../../apps/control/power.inc#L129) | `PW_HIBERNATE` | `DU_CHECKBOX` | `_("Enable hibernation")` |
| [line 130](../../apps/control/power.inc#L130) | `PW_NOTE` | `DU_LABEL` | `_("Firmware saves memory to disk and restores it on power-on.")` |
| [line 131](../../apps/control/power.inc#L131) | `PW_ADV_NOTE` | `DU_LABEL` | `_("Choose Hibernate in Shut Down or in the power button options.")` |
| [line 133](../../apps/control/power.inc#L133) | `PW_SCHEME_L` | `DU_LABEL` | `C_("dialog:power schemes", "Power &schemes:")` |
| [line 135](../../apps/control/power.inc#L135) | `PW_SCHEME` | `DU_COMBO` | `""` |
| [line 140](../../apps/control/power.inc#L140) | `PW_SAVE_AS` | `DU_BUTTON` | `C_("dialog:power schemes", "Sa&ve As...")` |
| [line 141](../../apps/control/power.inc#L141) | `PW_DELETE` | `DU_BUTTON` | `C_("dialog:power schemes", "&Delete")` |
| [line 143](../../apps/control/power.inc#L143) | `PW_GROUP` | `DU_GROUP` | `title` |
| [line 144](../../apps/control/power.inc#L144) | `PW_HEAD_AC` | `DU_LABEL` | `_("Plugged in")` |
| [line 145](../../apps/control/power.inc#L145) | `PW_HEAD_DC` | `DU_LABEL` | `_("Running on batteries")` |
| [line 148](../../apps/control/power.inc#L148) | `PW_ROW_L0 + t` | `DU_LABEL` | `rows[t]` |
| [line 152](../../apps/control/power.inc#L152) | `PW_CELL+src*PP_TIMERS+t` | `DU_COMBO` | `""` |
| [line 157](../../apps/control/power.inc#L157) | `PW_NOTE` | `DU_LABEL` | `standby ? "" : pw_standby_text(a)` |
| [line 158](../../apps/control/power.inc#L158) | `PW_SOURCE` | `DU_LABEL` | `a->pw_text[2]` |
| [line 163](../../apps/control/power.inc#L163) | `PW_METER_SOURCE` | `DU_LABEL` | `a->pw_text[0]` |
| [line 164](../../apps/control/power.inc#L164) | `PW_METER_TOTAL` | `DU_LABEL` | `a->pw_text[1]` |
| [line 165](../../apps/control/power.inc#L165) | `PW_DETAILS` | `DU_CHECKBOX` | `_("Show &details for each battery")` |
| [line 168](../../apps/control/power.inc#L168) | `1800 + (int)i` | `DU_LABEL` | `a->pw_details && i < lines ? a->power_lines[i] : ""` |
| [line 170](../../apps/control/power.inc#L170) | `PW_SHOW_METER` | `DU_CHECKBOX` | `_("Show &power meter on taskbar")` |
| [line 171](../../apps/control/power.inc#L171) | `PW_PASSWORD` | `DU_CHECKBOX` | `_("Prompt for pass&word when computer goes off stand by")` |
| [line 173](../../apps/control/power.inc#L173) | `PW_PASSWORD_NOTE` | `DU_LABEL` | `accounts_mode(a) ? _("Uses your account password; locked before the computer stands by.") : _("Uses the logged-on profile password. FAT files remain shared.")` |
| [line 175](../../apps/control/power.inc#L175) | `PW_BUTTONS_GROUP` | `DU_GROUP` | `_("Power buttons")` |
| [line 176](../../apps/control/power.inc#L176) | `PW_BUTTON_L` | `DU_LABEL` | `_("When I press the power &button on my computer:")` |
| [line 177](../../apps/control/power.inc#L177) | `PW_BUTTON` | `DU_BUTTON` | `c->power_button==PP_BUTTON_HIBERNATE && a->pw_hibernate && c->hibernate ? _("Hibernate") : c->power_button == PP_BUTTON_STANDBY && standby ? _("Stand by") : _("Shut down")` |
| [line 180](../../apps/control/power.inc#L180) | `PW_LID_L` | `DU_LABEL` | `_("When I close the &lid of my portable computer:")` |
| [line 182](../../apps/control/power.inc#L182) | `PW_LID` | `DU_BUTTON` | `lid==PP_LID_HIBERNATE && a->pw_hibernate && c->hibernate ? _("Hibernate") : lid == PP_LID_STANDBY ? _("Stand by") : lid == PP_LID_SHUTDOWN ? _("Shut down") : _("None")` |
| [line 184](../../apps/control/power.inc#L184) | `PW_ADV_NOTE` | `DU_LABEL` | `a->machine_locked ? _("You must be an administrator to change the power buttons.") : pw_standby_text(a)` |
| [line 186](../../apps/control/power.inc#L186) | `CP_POWER_ACTION` | `DU_BUTTON` | `_("Shut Down...")` |
| [line 279](../../apps/control/power.inc#L279) | `PW_SAVE_NAME` | `dialog` | `_("Save Scheme")` |
| [line 293](../../apps/control/power.inc#L293) | `PW_DELETE_CONFIRM` | `dialog` | `_("Confirm Scheme Removal")` |

### `provider.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 43](../../apps/control/provider.inc#L43) | `CP_PROVIDER_BACK` | `DU_BUTTON` | `_("Back")` |
| [line 44](../../apps/control/provider.inc#L44) | `CP_PROVIDER_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 46](../../apps/control/provider.inc#L46) | `8780` | `DU_LABEL` | `_("Change Other Passwords - File and Printer Sharing")` |
| [line 48](../../apps/control/provider.inc#L48) | `CP_PROVIDER_LIST` | `DU_LISTVIEW` | `""` |
| [line 54](../../apps/control/provider.inc#L54) | `8782+(int)i` | `DU_LABEL` | `labels[i]` |
| [line 55](../../apps/control/provider.inc#L55) | `CP_PROVIDER_OLD+(int)i` | `DU_CANVAS` | `""` |
| [line 57](../../apps/control/provider.inc#L57) | `8785` | `DU_LABEL` | `_("Use 1 to 14 characters. Network passwords ignore letter case.")` |
| [line 59](../../apps/control/provider.inc#L59) | `CP_PROVIDER_FILES` | `DU_CHECKBOX` | `_("File sharing over TCP/IP")` |
| [line 60](../../apps/control/provider.inc#L60) | `CP_PROVIDER_PRINTERS` | `DU_CHECKBOX` | `_("Printer sharing over TCP/IP")` |
| [line 61](../../apps/control/provider.inc#L61) | `CP_PROVIDER_BROWSE` | `DU_CHECKBOX` | `_("Network Neighborhood browser service")` |
| [line 62](../../apps/control/provider.inc#L62) | `8780` | `DU_LABEL` | `_("Computer name:")` |
| [line 62](../../apps/control/provider.inc#L62) | `CP_PROVIDER_COMPUTER` | `DU_EDIT` | `v->computer` |
| [line 63](../../apps/control/provider.inc#L63) | `8781` | `DU_LABEL` | `_("Workgroup:")` |
| [line 63](../../apps/control/provider.inc#L63) | `CP_PROVIDER_GROUP` | `DU_EDIT` | `v->workgroup` |
| [line 65](../../apps/control/provider.inc#L65) | `8782` | `DU_LABEL` | `_("Primary WINS:")` |
| [line 65](../../apps/control/provider.inc#L65) | `CP_PROVIDER_WINS1` | `DU_EDIT` | `ip` |
| [line 67](../../apps/control/provider.inc#L67) | `8783` | `DU_LABEL` | `_("Secondary WINS:")` |
| [line 67](../../apps/control/provider.inc#L67) | `CP_PROVIDER_WINS2` | `DU_EDIT` | `ip` |
| [line 68](../../apps/control/provider.inc#L68) | `8784` | `DU_LABEL` | `_("0.0.0.0 uses broadcast name lookup. Existing shares are kept.")` |
| [line 70](../../apps/control/provider.inc#L70) | `CP_PROVIDER_APPLY` | `DU_BUTTON` | `passwords ? _("Change Password") : _("Apply")` |

### `ratings_ui.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 37](../../apps/control/ratings_ui.inc#L37) | `8869` | `DU_LABEL` | `_("Content Advisor: custom PICS rating services")` |
| [line 38](../../apps/control/ratings_ui.inc#L38) | `CP_RATING_SLOT` | `DU_COMBO` | `""` |
| [line 39](../../apps/control/ratings_ui.inc#L39) | `CP_RATING_IMPORT` | `DU_BUTTON` | `_("Import .rat...")` |
| [line 40](../../apps/control/ratings_ui.inc#L40) | `CP_RATING_REMOVE` | `DU_BUTTON` | `_("Remove")` |
| [line 45](../../apps/control/ratings_ui.inc#L45) | `CP_RATING_CATEGORY` | `DU_LISTVIEW` | `""` |
| [line 46](../../apps/control/ratings_ui.inc#L46) | `8870` | `DU_LABEL` | `s->name[0]?s->name:s->service` |
| [line 47](../../apps/control/ratings_ui.inc#L47) | `8871` | `DU_LABEL` | `c->description[0]?c->description:c->transmit` |
| [line 50](../../apps/control/ratings_ui.inc#L50) | `CP_RATING_VALUE` | `DU_COMBO` | `""` |
| [line 51](../../apps/control/ratings_ui.inc#L51) | `CP_RATING_ALLOW` | `DU_CHECKBOX` | `_("Allow this value")` |
| [line 52](../../apps/control/ratings_ui.inc#L52) | `8872` | `DU_LABEL` | `c->values[a->rating_value].description` |
| [line 55](../../apps/control/ratings_ui.inc#L55) | `8872` | `DU_LABEL` | `_("Allowed minimum:")` |
| [line 55](../../apps/control/ratings_ui.inc#L55) | `CP_RATING_MIN` | `DU_EDIT` | `lo` |
| [line 56](../../apps/control/ratings_ui.inc#L56) | `8873` | `DU_LABEL` | `_("Maximum:")` |
| [line 56](../../apps/control/ratings_ui.inc#L56) | `CP_RATING_MAX` | `DU_EDIT` | `hi` |
| [line 59](../../apps/control/ratings_ui.inc#L59) | `CP_RATING_VALUE` | `DU_COMBO` | `""` |
| [line 60](../../apps/control/ratings_ui.inc#L60) | `8874` | `DU_LABEL` | `c->values[a->rating_value].description` |
| [line 61](../../apps/control/ratings_ui.inc#L61) | `8874` | `DU_LABEL` | `range` |
| [line 63](../../apps/control/ratings_ui.inc#L63) | `CP_RATING_STORE` | `DU_BUTTON` | `_("Keep category settings")` |
| [line 64](../../apps/control/ratings_ui.inc#L64) | `CP_RATING_DETAILS` | `DU_BUTTON` | `_("Service and category details...")` |
| [line 67](../../apps/control/ratings_ui.inc#L67) | `8870` | `DU_LABEL` | `_("Import a PICS 1.1 .rat description.")` |
| [line 68](../../apps/control/ratings_ui.inc#L68) | `8871` | `DU_LABEL` | `_("Choose the allowed categories and values.")` |
| [line 69](../../apps/control/ratings_ui.inc#L69) | `8872` | `DU_LABEL` | `_("New services require explicit category settings.")` |
| [line 71](../../apps/control/ratings_ui.inc#L71) | `CP_RATING_BACK` | `DU_BUTTON` | `_("Back")` |
| [line 72](../../apps/control/ratings_ui.inc#L72) | `8875` | `DU_LABEL` | `_("Choose Apply on Internet Properties to save.")` |
| [line 94](../../apps/control/ratings_ui.inc#L94) | `CP_RATING_DETAILS` | `dialog` | `_("Rating service and category")` |
| [line 97](../../apps/control/ratings_ui.inc#L97) | `CP_RATING_FILE` | `dialog` | `_("Import PICS rating service (.rat)")` |

### `regional.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 121](../../apps/control/regional.inc#L121) | `C_REG_FIELD+(int)field` | `DU_COMBO` | `""` |
| [line 133](../../apps/control/regional.inc#L133) | `C_REG_OK` | `DU_BUTTON` | `"OK"` |
| [line 134](../../apps/control/regional.inc#L134) | `C_REG_APPLY` | `DU_BUTTON` | `_("Apply")` |
| [line 136](../../apps/control/regional.inc#L136) | `C_REG_NOTE` | `DU_LABEL` | `_("Select a region to reset all formats to its defaults.")` |
| [line 139](../../apps/control/regional.inc#L139) | `C_REG_PRESET` | `DU_LISTVIEW` | `""` |
| [line 145](../../apps/control/regional.inc#L145) | `C_REG_NOTE+1` | `DU_LABEL` | `_("Display language:")` |
| [line 148](../../apps/control/regional.inc#L148) | `C_REG_LANGUAGE` | `DU_COMBO` | `""` |
| [line 150](../../apps/control/regional.inc#L150) | `C_REG_NOTE+2` | `DU_LABEL` | `_("Takes effect the next time you log on. Keyboard layout is set separately.")` |
| [line 151](../../apps/control/regional.inc#L151) | `C_REG_LABEL+REG_MEASURE` | `DU_LABEL` | `_(regional_labels[REG_MEASURE])` |
| [line 154](../../apps/control/regional.inc#L154) | `C_REG_FIELD+REG_MEASURE` | `DU_COMBO` | `""` |
| [line 161](../../apps/control/regional.inc#L161) | `C_REG_LABEL+(int)i` | `DU_LABEL` | `_(regional_labels[i])` |
| [line 170](../../apps/control/regional.inc#L170) | `C_REG_FIELD+(int)i` | `DU_COMBO` | `""` |
| [line 178](../../apps/control/regional.inc#L178) | `C_REG_FIELD+(int)i` | `DU_COMBO` | `""` |
| [line 179](../../apps/control/regional.inc#L179) | `C_REG_FIELD+(int)i` | `DU_EDIT` | `a->regional_edit.value[i]` |
| [line 181](../../apps/control/regional.inc#L181) | `C_REG_NOTE` | `DU_LABEL` | `_("Digit grouping uses the size selected on the Number tab.")` |
| [line 182](../../apps/control/regional.inc#L182) | `C_REG_NOTE` | `DU_LABEL` | `_("Choose how the example date or time should appear.")` |

### `setup_ui.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 58](../../apps/control/setup_ui.inc#L58) | `CP_SETUP_CREATE` | `dialog` | `_("Startup Disk")` |
| [line 70](../../apps/control/setup_ui.inc#L70) | `CP_SETUP_CD` | `dialog` | `_("CiukiOS Setup")` |
| [line 101](../../apps/control/setup_ui.inc#L101) | `CP_SETUP_CREATE` | `dialog` | `_("Startup Disk")` |
| [line 128](../../apps/control/setup_ui.inc#L128) | `CP_SETUP_CONFIRM` | `dialog` | `_("CiukiOS Setup")` |
| [line 140](../../apps/control/setup_ui.inc#L140) | `CP_SETUP_DETAILS` | `dialog` | `r->title` |
| [line 185](../../apps/control/setup_ui.inc#L185) | `8400` | `DU_LABEL` | `_("Create a rescue disk in drive A: to start the computer when")` |
| [line 186](../../apps/control/setup_ui.inc#L186) | `8403` | `DU_LABEL` | `_("the installed system cannot start.")` |
| [line 187](../../apps/control/setup_ui.inc#L187) | `CP_SETUP_CREATE` | `DU_BUTTON` | `_("Create Disk...")` |
| [line 188](../../apps/control/setup_ui.inc#L188) | `8401` | `DU_LABEL` | `admin ? _("CiukiDOS file and log recovery commands are included.") : _("Administrator rights are required to create a startup disk.")` |
| [line 191](../../apps/control/setup_ui.inc#L191) | `8404` | `DU_LABEL` | `_("Use Setup CD Rescue for account repair and hardware reports.")` |
| [line 192](../../apps/control/setup_ui.inc#L192) | `CP_SETUP_PROGRESS` | `DU_PROGRESS` | `""` |
| [line 196](../../apps/control/setup_ui.inc#L196) | `8402` | `DU_LABEL` | `_("Components (clear a check box to remove its installed files):")` |
| [line 199](../../apps/control/setup_ui.inc#L199) | `CP_SETUP_CHECK+(int)i` | `DU_CHECKBOX` | `r->title` |
| [line 202](../../apps/control/setup_ui.inc#L202) | `8450+(int)i` | `DU_LABEL` | `size` |
| [line 203](../../apps/control/setup_ui.inc#L203) | `CP_SETUP_DETAILS+(int)i` | `DU_BUTTON` | `_("Details...")` |
| [line 205](../../apps/control/setup_ui.inc#L205) | `CP_SETUP_APPLY` | `DU_BUTTON` | `_("Apply")` |
| [line 206](../../apps/control/setup_ui.inc#L206) | `CP_SETUP_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 208](../../apps/control/setup_ui.inc#L208) | `CP_SETUP_PREV` | `DU_BUTTON` | `_("Previous")` |
| [line 209](../../apps/control/setup_ui.inc#L209) | `CP_SETUP_NEXT` | `DU_BUTTON` | `_("Next")` |
| [line 211](../../apps/control/setup_ui.inc#L211) | `CP_SETUP_PROGRESS` | `DU_PROGRESS` | `""` |

### `users.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 78](../../apps/control/users.inc#L78) | `U_LIST` | `DU_LISTVIEW` | `""` |
| [line 80](../../apps/control/users.inc#L80) | `1615` | `DU_LABEL` | `_("User name (letters, digits, _ or -):")` |
| [line 81](../../apps/control/users.inc#L81) | `U_NAME` | `DU_EDIT` | `""` |
| [line 84](../../apps/control/users.inc#L84) | `1615` | `DU_LABEL` | `current && *current ? current : _("Default profile: log on to a named user to change its password.")` |
| [line 85](../../apps/control/users.inc#L85) | `U_NAME` | `DU_EDIT` | `current ? current : ""` |
| [line 88](../../apps/control/users.inc#L88) | `1616` | `DU_LABEL` | `_("Old password:")` |
| [line 88](../../apps/control/users.inc#L88) | `U_OLD` | `DU_CANVAS` | `""` |
| [line 89](../../apps/control/users.inc#L89) | `1617` | `DU_LABEL` | `_("New password:")` |
| [line 89](../../apps/control/users.inc#L89) | `U_NEW` | `DU_CANVAS` | `""` |
| [line 90](../../apps/control/users.inc#L90) | `1618` | `DU_LABEL` | `_("Confirm new password:")` |
| [line 90](../../apps/control/users.inc#L90) | `U_CONFIRM` | `DU_CANVAS` | `""` |
| [line 92](../../apps/control/users.inc#L92) | `U_CREATE` | `DU_BUTTON` | `_("New user")` |
| [line 93](../../apps/control/users.inc#L93) | `U_DELETE` | `DU_BUTTON` | `_("Delete user...")` |
| [line 94](../../apps/control/users.inc#L94) | `U_CHANGE` | `DU_BUTTON` | `_("Change Windows password")` |
| [line 95](../../apps/control/users.inc#L95) | `U_REFRESH` | `DU_BUTTON` | `_("Refresh")` |
| [line 96](../../apps/control/users.inc#L96) | `U_LOGON` | `DU_CHECKBOX` | `_("Show logon at startup")` |
| [line 97](../../apps/control/users.inc#L97) | `U_PROFILES` | `DU_CHECKBOX` | `_("Separate Desktop, Start Menu, Documents and settings")` |
| [line 98](../../apps/control/users.inc#L98) | `U_LOCK` | `DU_CHECKBOX` | `_("Password protection for screen saver / Lock")` |
| [line 99](../../apps/control/users.inc#L99) | `U_APPLY` | `DU_BUTTON` | `_("Apply options")` |
| [line 100](../../apps/control/users.inc#L100) | `1619` | `DU_LABEL` | `_("Remote administration: no provider installed.")` |
| [line 101](../../apps/control/users.inc#L101) | `U_NOTE` | `DU_LABEL` | `a->user_note` |
| [line 148](../../apps/control/users.inc#L148) | `U_DELETE_CONFIRM` | `dialog` | `_("Delete user")` |

### `taxonomy.inc`

| Source | Control ID / family | Kind | Caption / source expression |
| --- | --- | --- | --- |
| [line 116](../../apps/control/taxonomy.inc#L116) | `CP_CATEGORY` | `DU_TREE` | `""` |
| [line 122](../../apps/control/taxonomy.inc#L122) | `C_HOME_TITLE` | `DU_HEADER` | `a->search[0] ? _("Search results") : D_("desktop",cp_categories[a->category].label)` |
| [line 124](../../apps/control/taxonomy.inc#L124) | `CP_HOME_SEARCH_LABEL` | `DU_LABEL` | `_("&Search:")` |
| [line 126](../../apps/control/taxonomy.inc#L126) | `CP_HOME_SEARCH` | `DU_EDIT` | `a->search` |
| [line 129](../../apps/control/taxonomy.inc#L129) | `CP_HOME_TASK0+i` | `DU_BUTTON` | `_(cp_tasks[a->category][i].label)` |
| [line 132](../../apps/control/taxonomy.inc#L132) | `C_APPLETS` | `DU_LISTVIEW` | `""` |
| [line 148](../../apps/control/taxonomy.inc#L148) | `CP_BREADCRUMB` | `DU_LABEL` | `a->breadcrumb` |

Total: 951 construction sites. This is a source inventory, not a count
of simultaneously visible widgets or settings keys.
