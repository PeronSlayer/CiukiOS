# fx-areafix2: visual and behaviour defects of the upd12j self-test (2026-11-20)

Directive: [docs/directives/fx-areafix2.md](../directives/fx-areafix2.md). Evidence: the trial
machine's area self-test run cdc5a040 on build 1dd6a41d74fe (identity dc333585), its 115
screenshots, `AREAREPORT.TXT`, `AREATEST.LOG` and boot netlog 40 (private material under
`legacy/local/`, read in place). Each item is a class; the table gives the cause found, the fix
and the host evidence. Design records updated: [area-selftest.md](../design/area-selftest.md)
(overlap check, shot withdrawal), [notifications.md](../design/notifications.md) (timeouts).

## Sources

- Microsoft, *Window Features*, Z-Order
  (<https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features>): "A topmost window
  overlaps all other non-topmost windows, regardless of whether it is the active or foreground
  window"; "When an application creates a window, the system puts it at the top of the z-order for
  windows of the same type"; "The system positions the active window at the top of the z-order for
  windows of the same type."
- Microsoft, `SetForegroundWindow`
  (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow>):
  the calling process may set the foreground when it "is the foreground process", "was started by
  the foreground process" or "received the last input event"; otherwise "Windows flashes the taskbar
  button of the window to notify the user."
- Microsoft, `NOTIFYICONDATA` `uTimeout`
  (<https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-notifyicondataa>):
  "The system minimum and maximum timeout values are currently set at 10 seconds and 30 seconds";
  too large values are set to the maximum, too small to the minimum; "If the user does not appear
  to be using the computer, the system does not count this time toward the timeout." Wine
  `programs/explorer/systray.c` (`BALLOON_SHOW_MIN_TIMEOUT`/`MAX`) as already cited by
  notifications.md.
- Windows 98 Resource Kit (read-only extraction `build/rskt`): `wrkc21_2.htm` (Control Panel >
  Modems starts the Install New Modem Wizard when no modem is installed), `wrkc12_2.htm` (Volume
  Control changes take effect at once), `wrkc06_3.htm` (Web tab: "click the Web tab, and then
  click New"; select an Active Desktop item, then Properties), `wrkc05_7.htm`/`wrkc05_8.htm`
  (Install/Uninstall lists removable items, Add/Remove under the list), `wrkc07_3.htm` (the Start
  menu is the contents of the Start Menu folder).
- Raymond Chen, *The Old New Thing*, 2003-10-06
  (<https://devblogs.microsoft.com/oldnewthing/20031006-00/?p=42283>): Windows 95 System
  Properties rounds the memory Windows manages up to a multiple of 4 MB. Microsoft KB Q239514
  (archive <https://jeffpar.github.io/kbarchive/kb/239/Q239514>).
- PCI/USB naming: pci.ids (<https://pci-ids.ucw.cz>), pciutils `lib/names.c`
  (<https://github.com/pciutils/pciutils/blob/master/lib/names.c>: a subsystem line names a device
  only when subvendor and subdevice both match), Microsoft *Identifiers for PCI Devices*
  (<https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices>)
  and *Standard USB Identifiers*
  (<https://learn.microsoft.com/en-us/windows-hardware/drivers/install/standard-usb-identifiers>):
  a `SUBSYS_`/`REV_`/`CC_`/`MI_`-qualified ID matches only that hardware.
- Shortcut icons: `IShellLink::GetIconLocation`
  (<https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-geticonlocation>),
  `ExtractIcon`
  (<https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-extracticona>),
  Wine `dlls/shell32/shelllink.c`.
- Win32 records: `GetTimeZoneInformation`, `SetTimeZoneInformation`
  (<https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/>),
  `FindFirstChangeNotificationA`
  (<https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa>),
  `GetSystemPowerStatus`
  (<https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getsystempowerstatus>).

The Microsoft pages of items 1 and 2 were read on 2026-11-20; the other web links were cited by
the implementers from their knowledge and not fetched in this session.

## Items

| # | Trial symptom | Cause | Decision and fix | Host evidence |
| --- | --- | --- | --- | --- |
| 1 | The AutoPlay prompt (Worms CD in D:) covered almost every window opened after it (calc, mixer, Desktop Web...) with an inactive caption over an active window | `desk_v3_restack` (`apps/desktop/client.c` `stack_band`) put every built-in shell window in a band above every other window, topmost ones included, as soon as any Win32 window existed. The prompt came up correctly below the foreground (foreground lock, fx-lowdisk), but each time a checked window closed the focus fell to it (netlog: `focus pid=0 window=1 internal=6 app=AutoPlay` after every close); activation cleared its notice state and moved it into that band, where no later program window could rise above it. Native, Win32 and DOS windows were all activated at creation (`desk_focus`); the band, not activation, kept them under the prompt | Windows 9x bands only `WS_EX_TOPMOST` windows; activation and creation put a window at the top of its band. The shell's windows (AutoPlay, Run, About, Programs, message boxes, transfer progress) are ordinary overlapped windows for every window type; only the system dialogs (Close Program/End Task, Shut Down, the shutdown progress: the `DESK_SLOT_SYSTEM` kinds) stay above every band. The occlusion test that pinned the old band ("browser starts, internal restacked") now asserts the native window stays above Run. New area self-test check: at the screenshot, `DESK_AT_WINDOW` reports the unrelated windows (another process, not in the owner chain) shown above the checked window that overlap it; the check fails `overlapped` with `overlapped=<n> over_window=<id> over_pid=<pid>` | `v3_test.c shell_window_band` (fails with the HEAD `client.c` at the new program's window, passes now); `occlusion_test.c internal_scenario`; `areatest_shots_test.h` (unrelated above → counted; same process, owned dialog, below or elsewhere → not); `test_area_selftest` driver wiring |
| 2 | ScanDisk's "finished checking drive C:" toast stayed top-right for minutes | `desk_shell_notify_system` posted every ScanDisk card of a drive, the result included, with `timeout_ms=0` (never) and transient (not in the history); the service also let critical and 0 never expire and allowed 1-600 s | Every notification follows the balloon rule: -1 is 10 s, any time clamped to 10-30 s, "never" (0) and critical get 30 s; time does not run while hovered or while the user is idle (30 s without input). The ScanDisk progress card stays quiet and transient (30 s since its last update); the result replaces it with the default timeout and is kept in the history (a transient card replaced by a kept one enters the history). A replaced or coalesced card's timeout restarts at the replace, not at the previous tick. This supersedes the N1 values (8 s, critical and 0 never; owner-approved design 2026-11-09): see Decisions | `notify_center_test.c` (clamp, 30 s for critical/0, history, progress→result), `notify_shell_test.c` (ScanDisk result expires after 10 s and stays in the history; critical 30 s) |
| 3 | Add/Remove Programs "drawn broken" (`cp.programs-control.png`) | Two defects. (a) The picture is not the applet's paint: the report says `shot=none shot_ms=3608` and the netlog writes `areatest shot cp.programs-control.bmp` after `areatest begin cp.joystick`, so the waiter photographed a request the driver had abandoned (whole-second freshness, 4 s, against a 3 s wait) and filed the screen between Add/Remove's close and Game Controllers' open under the old name. (b) A real layout defect of the same class: controls below a list or tree that grows with the window were not anchored to the bottom edge (Add/Remove's Remove, Refresh, Install, First, Next and note; Device Manager's Print...), so a grown window's list covered them | (a) The driver removes `shot.req` when it stops waiting; the waiter keeps the BMP and acknowledges only when `shot.req` still holds the request it served after the capture (`at_shot_request_current`: serial, run, name), else deletes the picture. (b) Those controls are bottom-anchored; a new audit grows every Control Panel page and fails when any control is covered | `shots_test.c test_current`; `control_system_tools_test.c anchor_audit` (fails with the old anchors on exactly those 7 widgets) |
| 4 | Desktop Web listed four "(empty desktop item)" rows | `web_build` listed all four `CFG_WEB_ITEMS` slots and labelled empty ones | The Web tab lists only configured items (row→slot map); New... (`CP_WEB_NEW` 6209) adds one in a free slot and is disabled when all four are used; Remove item needs a selection; typing an address in an empty tab still adds the first item | `control_system_tools_test.c web_properties`; `g30-display-web` golden re-pinned after review |
| 5 | Modems: `process_lingers exit_ms=11090` | `tapi_modems_dialog` (`sdk/win32/tapi32/ui.c`) opened Modems Properties even after the automatic Install New Modem Wizard was cancelled: the sheet appeared after the self-test had closed what was the program's last window, so the process stayed | A cancelled wizard with no modem ends the applet (Resource Kit ch. 21: the wizard starts automatically when no modem is installed); the sheet opens only once a modem exists. Class audit: no other check of the run lingers (all other exits ≤ 1.1 s, Find 2.9 s); no other applet opens its main window after a cancelled first-run wizard | `tapi32_test.c test_modems_applet` (fails on HEAD `ui.c`) |
| 6 | Start menu `icons_not_distinct` (CiukiGram/telegram, quake3.exe, Remove Quake 3 Arena Demo...) | The icon resolver was right; the duplicates were menu identity. (a) `SH_LINK_MENU_BASE` was 128 while Start Menu folder menus run 100..131 (`SH_FOLDERS` 32): folders 28-31 (Quake 3 Arena Demo\Extras\Help on the trial machine) were built as installed-shortcut menus and reused other rows' pictures; code treating every menu number ≥ 100 as a folder could read past `folders[]`. (b) The first-logon seed added `Developer\<binary>.lnk` for a program the catalogue does not know even when an installed shortcut already starts it (CiukiGram Messaging → telegram), and the built-in Developer menu listed it again | Shortcut-group menus start after the last folder menu (`SH_MENU_FOLDER_BASE+SH_FOLDERS`, static assert); `sh_menu_folder()` bounds every folder lookup; a program with its own installed shortcut (no arguments) gets no seeded or built-in Developer entry, and a once-per-profile migration (`.fx-areafix2-owned`) removes the seeded duplicate. Shortcut icons keep coming from IconLocation, else the target's own EXE/ICO icon (uninstallers have their own) | `iconaudit_menu_test.c deep_folders`, `owned_shortcuts` (each fails with its fix undone) |
| 7 | Volume Control "Applied, not saved (error -95)" | Inside a user session the kernel applies the master for the session only and reports `UNSAVED`/`-EOPNOTSUPP` (sec-k04, `src/kernel/audio/audio_dev.c`); the desktop saves the levels in the user's profile (`Desktop\Audio\Master`, `master_storage.c`) and restores them at logon. Volume Control showed the session-only marker as a failed save | The session state reads "Saved in your user profile"; a real profile-save failure of this window's change stays "Applied, not saved (error N)" while the levels are unchanged; a machine-default save failure (`-EROFS`...) is still an error. Help text no longer says the level is saved in `C:\SYSTEM\AUDIO.CFG` | `mixer_test.c` session-scope case (fails on HEAD) |
| 8 | About: "iSeries 2892 10/100 Ethernet Port" for Intel 8086:1031 | `scripts/build_hwids.py` keyed every INF model row by vendor:device, dropping the `SUBSYS_` qualifier, and the shortest description won: IBM's `DEV_1031&SUBSYS_022D1014` row named every 8086:1031 | Only unqualified IDs name a vendor:device pair. A plain `SUBSYS_` row names only that subsystem: the table gains `"vvvv:dddd:ssss:SSSS"` keys (retro-scope pairs whose subsystem name differs from the device name), and every lookup tries the exact four-part key with the device record's `sub_vendor`/`sub_device` first, then the device key, as Windows names a device by its most specific matching hardware ID and pciutils applies a subsystem line only when subvendor and subdevice both match. `REV_`/`CC_`/`MI_` rows name nothing. A pair named only by qualified rows takes the pci.ids/usb.ids device line; without one, only retro-scope pairs fall back to their shortest qualified label. Keys are matched with their closing quote, so a device key never matches inside a four-part key. Tables regenerated from the same pinned inputs (the old generator reproduces the committed tables byte for byte); `pci-ids.json` 66,743 → 213,327 bytes (2,258 subsystem keys), `usb-ids.json` 12,562 → 8,170. 8086:1031 with the trial's subsystem is "Intel(R) PRO/100 VE Network Connection" (IBM's 1014:022d still "iSeries 2892 10/100 Ethernet Port"); the T23's 5333:8c2e with 1014:01fc keeps "S3 Graphics SuperSavage/IXC 1014". Audit: About (`about_hwid_name_subsys`, display adapter through the inventory's PCI display record), Control Panel (`cp_pci_name`, Device Manager and Display), hwreport (`device_name` with the subsystem) and `desktop.c about_hwids` all read this one table; kernel records carry class names only; `driver_pack.c id_rank` already ranks SUBSYS, REV, bare | `test_hwids` (new tests fail on the old script); `about_facts_test.c` (exact subsystem, other subsystem, swapped words, trial NIC, T23 display); `device_manager_test.c` four-part lookup |
| 9 | RAM 510 MB (System Properties) vs 511 MB (About) | Both read call 70 `usable_pages`×4 KB (130815 pages, 510.99 MB); System Properties floored, About rounded | One rule, `desk_ram_figure_kb()` (`apps/desktop/memory_figure.h`): the system-managed memory rounded up to a multiple of 4 MB, as Windows 95/98 System Properties shows it (the trial machine reads 512 MB); used by About, About's copied report, System Properties General and Device Manager's report. Free/available are live counts rounded to the nearest MB. Task Manager's KB counters and System Information's E820 total are different figures and unchanged | `about_facts_test.c` "PASS RAM figure" |
| 10 | `w32.core reason=log_expect_missing` | The probe exited `code=00000408` (bits 3 `w32.timezone_set` and 10 `w32.change_notify`): the kernel's copied-record validator (`src/kernel/proc/win32/records.c w32_record_validate`) refused `W32_F_WATCH`/`W32_F_WATCH_NEXT` (its bound stopped at `W32_F_COMM`) and `W32_S_TIME_ZONE`/`W32_S_POWER` (bound `W32_S_WRITE_MEMORY`, `low` required 0). Every Win32 program therefore also read UTC without daylight time and `GetSystemPowerStatus` always failed | The expectation (`[win32] exit pid=%PID% code=00000000 reason=normal`) is correct and unchanged. The validator covers every action of both enums, with exact shapes for the time-zone record (`low` set, `extra == sizeof(struct ciuki_time_zone)`) and the power query (no inputs); the host test derives the last action of each enum from `w32_core.h`, so a future action without a rule fails | `kernel_core_test.c test_records` (fails on HEAD `records.c`); `kernel32_files.c probe_change_notification` |

## Decisions needed

1. **Notification timeouts (item 2) supersede the owner-approved N1 values.** The directive asks for
   the balloon rule on all notifications; N1 (2026-11-09) kept critical and timeout-0
   notifications until dismissed (freedesktop "Critical notifications should not automatically
   expire"). Implemented: critical and 0 stay 30 s, then remain in the history with their shell
   actions. Confirm with the owner, or keep critical persistent.
2. **Item 8 table side effects.** The strict rule drops 73 Novatel USB modem names that existed
   only as `MI_` interface rows (usb.ids has no line for them), and two PCI pairs lose a name
   (10de:036f, 115d:0102); 318 PCI names change (mostly public-label tidying). The subsystem keys
   triple `pci-ids.json` (66.7 KB → 213.3 KB, under the readers' 400 KiB limit); emitting them for
   every named pair (not only retro-scope pairs) would exceed that limit. Third-party INFs'
   unqualified rows still win over the chip vendor's name (8086:2415 now reads "Vinyl AC97 Codec
   Combo Driver (WDM)"): that is the f2-123 "INF wins" precedence, a separate decision.
3. **Item 9.** The 4 MB rounding is documented for Windows 95 (Chen); no Windows 98-specific
   statement was found, and Windows 98 is assumed to keep it.
4. **Item 5.** "Cancel ends the Modems applet" is inferred from the Resource Kit's "starts
   automatically" wording; the Resource Kit does not describe the cancel path.

## Open

- Item 10's fix makes `w32.timezone_set` rewrite `clock.cfg` and the CMOS clock on every run
  through the SNTP adjustment path; an older trial boot (`boot-000004`) logged `result=io error=-5`
  there. Win32 local time and power status were never verified on hardware before; the next image
  shows them.
- `tests/host/test_devices.py::test_applets_and_renders` does not compile on HEAD (`page_files`
  has 30 entries for `CP_PAGES` 33); unrelated to this directive.
