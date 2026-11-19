# cpaudit: Control Panel and Start > Settings applet audit

Trigger: on the trial build a92b2aa0 (integration ca6d8ef06, administrator
account, Italian UI) Add/Remove Programs never showed its list and had to be
killed, and Default Programs showed no icon of its own and did not offer what
its name says. The audit covers the whole class: every Control Panel applet of
the shared catalogue (`apps/desktop/settings_catalog.h`, which also feeds
Start > Settings and the Files Control Panel folder) on the production panel
code (`apps/control/app.c` and its pages). Host evidence only; the QEMU and
hardware checks the lead runs are listed in `build/codex/cpaudit-report.md`.

## Sources

- Microsoft Windows 98 Resource Kit, chapter 25 "Application Support"
  (`build/rskt/wrkc25_2.htm`) and chapter 31 "Troubleshooting the Registry"
  (`wrkc31_10.htm`): the Install/Uninstall list is the set of keys under
  `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall`
  (already recorded in `fx-accuninst.md`).
- Microsoft Learn, "Uninstall Registry Key"
  (https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key):
  the values a list row reads (DisplayName, DisplayVersion, Publisher,
  InstallLocation, DisplayIcon, EstimatedSize, NoRemove, NoModify,
  SystemComponent, UninstallString).
- R. Chen, "How does Add/Remove Programs get the size and other information?",
  The Old New Thing, 2004-07-09 (already the source of `program_icon`): the
  list is built from the Uninstall keys and the expensive size/icon guesses
  are computed once and cached, not per listing.
- Microsoft Learn, "Registering Programs with Client Types"
  (https://learn.microsoft.com/en-us/windows/win32/shell/reg-middleware-apps),
  "How to Register an Internet Browser or Email Client With the Windows Start
  Menu" (https://learn.microsoft.com/en-us/windows/win32/shell/start-menu-reg)
  and "Registering an Application to a URI Scheme"
  (https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/platform-apis/aa767914(v=vs.85)):
  `Software\Clients\<type>\<client>` (default value = display name,
  `shell\open\command`), the chosen client is the default value of
  `Software\Clients\<type>`, HKCU before HKLM; a URL protocol is
  `HKCR\<scheme>` with `URL Protocol` and `shell\open\command`.
- Windows XP SP1 "Set Program Access and Defaults" (Add or Remove Programs):
  one choice per activity (Web browser, e-mail, media player, instant
  messaging, Java VM), stored with the client registrations above. Its
  "Custom" configuration is the model of the page.
- Design: `docs/design/control-panel-taxonomy.md` (Programs > Default
  Programs: "Default browser and file associations/Open With"),
  `docs/design/os-feature-inventory.md` FM-25 (File Types) and FM-26 (Open With).

## Add/Remove Programs: root cause

Session log of the trial (private, read in place): the panel (pid 26,
task control#100) opened Add/Remove at 279 s, its window was closed at 300 s,
and the process was still running afterwards (`stretch_max task=control#100`
after the close; the next scheduler window reports
`inherit from=control#100 to=registry#38 count=3491` and
`registry#38 -> accounts#37 count=2080`). Every logged registry request was
`op=16` (RB_WIN32, the Win32 registry RPC) costing 280–525 ms, of which
260–510 ms in four ACCOUNTS round trips (`account_calls=4`). Two later panels
started while the first was still scanning; the third took 6.9 s to its first
frame (`window_ms=6883`).

Code (ca6d8ef06):

1. `apps/control/programs.c` `user_program()` calls `registry_contains()` for
   every `/Games` and `/Programs` entry (about 60 on the image, in-box
   programs included). Unless the entry's folder is the install location of a
   registry entry on the current page, `registry_contains()` paged through
   the **whole** Uninstall registry again (32 keys per page, each page a full
   enumeration by `apps/desktop/win32_registry.c`: ENUM_KEY, OPEN, six
   string and four DWORD queries, CLOSE = 13 RPCs per key). One listing was
   O(folders × keys × 13) RPCs. The host fixture (48 keys, 116 entries)
   measures 115 enumerations and 71 760 simulated RPCs for one listing; at
   the 6 ms typical / 300–500 ms worst cost of the log this is minutes.
2. The same pattern for files: `launch_record()` walked its folder, `/Games`,
   `/Programs` and every shortcut folder (up to 16 384 entries each) again
   for every listed program, and `program_icon()` read the Start menu again
   for every Win32 entry.
3. The scan ran on a worker, but closing the panel joined it
   (`control_destroy` → `cp_job_finish(&m->program_scan)`): the closed panel
   stayed alive, still loading the registry and ACCOUNTS services for every
   later panel. "Must be killed" is this lingering process.
4. While the first scan ran the page said "No programs are registered."
   (the host returned 0), with Remove and Refresh enabled; every rebuild of the
   page queued another scan.

Not changed (outside the panel, reported to the lead): each Win32 registry
RPC of a non-SYSTEM process re-reads the caller's account (two ACCOUNTS RPCs
per lookup, `apps/registry/accounts.c`, a deliberate fx-q3ping decision).
That per-call cost is what made the quadratic walk take minutes; after this
fix a listing pays it once per key (13 RPCs per key), as Windows' own
RegQueryValueEx calls do.

## Add/Remove Programs: fix

- `programs.c`: one listing reads the registry once. A complete registry
  answer (the listing's own, or one paged pass on a later page) is kept as
  the set of claimed install directories (`registry_known`);
  `registry_contains()` never enumerates again. The launch records of every
  root and the Start menu shortcuts are read once per listing
  (`cp_program_shortcut_index`, the same `records()`/`icon_folder()`
  traversal, order and bounds) and every entry is matched against them.
- `cp_program_inventory_load()`: the scan reads the complete inventory once
  (up to 512 entries; larger inventories keep the bounded paged path) and
  every page, Next and the focus search are slices of it.
- Cancellation: the store's `cancel` flag is polled between entries and by
  the registry enumeration between keys
  (`ciuki_win32_uninstall_list_cancel`, ERROR_OPERATION_ABORTED →
  -ECANCELED); `control_destroy` sets it first, so a closed panel exits
  within one registry round trip.
- UI: until the first inventory arrives the list says "Please wait while the
  list is being created..." with Remove/Refresh/First/Next disabled and the
  hint "Reading the installed programs..."; Refresh asks the worker for a new
  inventory and keeps the shown list; ordinary rebuilds no longer start
  scans. One `[control] programs scan ms=... registry_reads=... count=...`
  record per adopted scan.
- Equivalence: the host test runs the previous engine (git ca6d8ef06) and the
  new one on the same populated tree; both list the same 116 entries with the
  same names, keys, locations, kinds, protection, sizes and icons.

## Default Programs: root cause and fix

ca6d8ef06: `cp_open(CP_DEFAULT_PROGRAMS)` mapped the applet to Internet
Options tab 4 (`app.c`, "appended navigation routes to existing pages"): the
same Internet Options window with one "Make NetSurf the default" button, a
File Types link and nothing for e-mail or music; the button wrote about
twenty registry values synchronously on the UI thread
(`fm_browser_default`). Its catalogue icon was `application-x-executable`,
the generic program icon every unknown executable wears.

Decision: Default Programs is its own applet modelled on Windows XP SP1's Set
Program Access and Defaults (Custom), restricted to the activities CiukiOS
has programs for, with Windows 98's File Types (Folder Options) one click
away:

| Activity | Built-in | Registered clients | Applying a choice writes |
| --- | --- | --- | --- |
| Web browser | NetSurf (`/Programs/netsurf`) | `Software\Clients\StartMenuInternet\*` (HKLM, HKCU) | HKCR `.htm`, `.html` (G8 `fm_associate`), `http`/`https` `shell\open\command`, `URL Protocol`; HKCU `Software\Clients\StartMenuInternet` |
| E-mail program | — (Mail and News takes no message argument) | `Software\Clients\Mail\*` | HKCU `Software\Clients\Mail` (read first by Send To > Mail Recipient, `fm_mail_client`) |
| Music player | Music Player (`/Programs/music`) | `Software\Clients\Media\*` | HKCR `.wav`, `.mp3`, `.ogg`; HKCU `Software\Clients\Media` |

- `apps/control/default_programs.c` (model, host-testable through an ops
  table bound to the G8 registry service in `main.c`), `default_programs.inc`
  (page), worker `defaults_begin/defaults_poll` in `main.c`: reading and
  applying never run on the UI thread; the page says "Reading the current
  default programs..." / "Saving your choices...".
- The current default is read back from the associations (no `http` command
  means NetSurf, op_url_association's fallback; no `.mp3` association means
  Music Player, the catalogue's handler); a present association naming no
  listed program is kept as "<program> (current)"; an unset mail client is
  "(None)" ("(Nessuno)"); no registered mail client shows "(No e-mail program
  is registered)" ("(Nessun programma di posta registrato)").
- A refused shared write (standard user, HKCR) keeps the per-user client and
  says "Only an administrator can change which program opens these files and
  links."
- Icon: Tango `applications-other` (categories), distinct from every other
  applet (checked by pixels).
- Internet Options > Programs keeps File Types / Open With and opens Default
  Programs instead of writing the associations on the UI thread.

## Applet inventory (before / after)

Automated by `tests/host/desktop/cpaudit_test.c` (production `app.c`):
`--panel=<name>` route, home tile route, window title, own page, visible
widgets, distinct 16/32 px Tango icon (not the generic executable), close;
one review frame per applet. "Data" names how the page gets its data on the
production host (`apps/control/main.c`).

| Applet | --panel | Icon (Tango) | Before | After | Data on open |
| --- | --- | --- | --- | --- | --- |
| Display | display | preferences-desktop-wallpaper | OK | OK | display query (kernel); previews on a worker |
| Taskbar & Start Menu | taskbar | preferences-system-windows | OK | OK | settings file; Start menu edits on a worker |
| Desktop Themes | themes | preferences-desktop-theme | OK | OK | settings file |
| Visual Effects | effects | applications-graphics | OK | OK | settings file |
| Fonts | fonts | preferences-desktop-font | OK | OK | font catalogue on a worker (fonts_async) |
| Printers | printers | printer | OK | OK | opens the Printers window |
| System Sounds | sounds | audio-card | OK | OK | scheme files (local) |
| Sounds and Audio Devices | multimedia | preferences-desktop-multimedia | OK | OK | endpoints (kernel); codec catalogue on a worker |
| Keyboard | keyboard | preferences-desktop-keyboard-shortcuts | OK | OK | settings file |
| Mouse | mouse | input-mouse | OK | OK | settings file; pointer browse on a worker |
| Game controllers | joystick | input-gaming | OK | OK | joystick devctl; game ports on a worker |
| Accessibility Options | access | preferences-desktop-accessibility | OK | OK | settings file |
| Accessibility Wizard | accwiz | preferences-desktop | OK | OK | settings file |
| Date and Time | datetime | office-calendar | OK | OK | time-zone syscall |
| Regional Settings | regional | preferences-desktop-locale | OK | OK | settings file |
| Internet Options | internet | internet-web-browser | default-browser button wrote ~20 registry values on the UI thread | button opens Default Programs (worker) | options file |
| Desktop Web | desktop-web | user-desktop | OK | OK | settings file |
| Network | network | network-wired | OK | OK | net devctl; changes on a worker |
| Modems | modems | network-transmit-receive | OK (own sheet, telephon.exe) | OK | tapi32 sheet process |
| Telephony | telephony | x-office-address-book | OK (own sheet) | OK | tapi32 sheet process |
| Power Management | power | system-shutdown | OK | OK | cached power status |
| Storage and removable devices | storage | drive-removable-media | OK | OK (note 1) | AutoPlay preferences: one native registry snapshot read in the page build |
| Add New Hardware | addhw | preferences-desktop-peripherals | OK | OK | device snapshot (kernel) |
| Add/Remove Programs | programs | system-installer | **list never loaded; panel lingered after close** | inventory once per scan, loading state, cancel on close, Refresh | scan worker |
| Default Programs | default-programs | was application-x-executable, now applications-other | **alias of Internet Options tab, generic icon, NetSurf only** | own page: browser, e-mail, music; worker | defaults worker |
| User Accounts | users | system-users | OK | OK | ACCOUNTS service on a worker |
| Notifications | notifications | dialog-information | OK | OK | settings file |
| System | system | ciuki | OK | OK (note 1) | kernel queries; Startup tab reads the Run keys in the build |
| Device Manager | devices | applications-system | OK | OK | device snapshot; PCI/USB names on a worker |
| Drivers | drivers | package-x-generic | OK | OK | driver snapshot |
| Performance | performance | utilities-system-monitor | OK | OK | kernel settings |

Start > Settings: Control Panel, Printers, the eight category submenus (the
rows above, `launch_named(control, --panel=<name>)`), Taskbar & Start Menu
(`--panel=taskbar`), Folder Options (Files action), CiukiOS Update and Task
Manager (their programs). The category rows are the audited routes; the
others start their own programs and are disabled when the program is absent
(`program_index`), unchanged.

Note 1 (not changed, low risk): Storage reads the AutoPlay preferences and
System > Startup the Run keys synchronously when the page is built: one native
registry snapshot each (`libreg`), not a per-entry walk. On the trial
machine's registry service that is one ACCOUNTS-checked request (6 ms
typical); recorded for the lead in case the T23 shows a stall there.

## Tests

- `tests/host/desktop/test_cpaudit.py` (`nice -n 19`):
  - `ProgramsInventoryTests`: `cpaudit_programs_test.c` against the previous
    `programs.c` fails CPAUDIT-1 (115 enumerations, 71 760 simulated RPCs,
    3.0 s) and against the new one passes: 1 enumeration, under 1 s, pages
    equal to the paged path, cancellation, and the same 116 entries as the
    previous engine.
  - `ControlAuditTests`: `cpaudit_test.c` on the production `app.c`; against
    ca6d8ef06 (`--baseline`) it fails CPAUDIT-AR (loading text, enabled
    buttons), CPAUDIT-DP (Internet Options tab 4), CPAUDIT-ICON (generic
    icon), CPAUDIT-PAGE; pinned frames in `cpaudit-goldens.json`.
- Updated: `control_taxonomy_test.c` (Default Programs is its own page; the
  bilingual index finds "Lettore musicale:" there), `control_test.c` (Internet
  Options > Programs opens Default Programs).
- Suites run for this change and their results: `build/codex/cpaudit-report.md`.
