# Control Panel follow-up: behaviour and validation

Directive: `docs/directives/fx-cpfunc2.md`. Host evidence only.

## Research and implementation decisions

- The binding [CiukiOS design language](../design/ciukios-design-language.md)
  requires lists for a single choice. Power scheme/timeouts and discovered
  game controller/COM/LPT choices use libdeskui combos, with values separated
  from labels. Discovery remains asynchronous; opening a list never performs
  device I/O. Missing saved identities remain visible until explicitly changed.
- Microsoft's [PSN_APPLY](https://learn.microsoft.com/en-us/windows/win32/controls/psn-apply)
  and [PSN_RESET](https://learn.microsoft.com/en-us/windows/win32/controls/psn-reset)
  describe commit on Apply/OK and discard on Cancel. Preserve the existing
  durable-save transaction model for property sheets; confirmed tasks such as
  font installation, printer operations and account management remain explicit
  operations, with cancellation before submission.
- [WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange)
  asks receivers to reload the settings they use. The desktop already sends
  `DESK_INPUT_STATE` with change flags after `desk_shell_apply`; libdeskui
  currently consumes it. Forward it to the applet callback and refresh clean
  sheets. Defer a refresh across edits, dialogs, captures and pending writes so
  another window cannot destroy a draft or invalidate a dialog's data.
- [LOCALE_IDIGITS](https://learn.microsoft.com/en-us/windows/win32/intl/locale-idigits),
  [LOCALE_SGROUPING](https://learn.microsoft.com/en-us/windows/win32/intl/locale-sgrouping)
  and [LOCALE_SSHORTDATE](https://learn.microsoft.com/en-us/windows/win32/intl/locale-sshortdate)
  distinguish stored formatting values from examples. Retain this repository's
  existing single grouping-size model (0..9); expose named choices and date/time
  examples, preserving a saved custom picture as an additional choice.
- The owner's read-only Windows 98 Resource Kit, Appendix A,
  `wrkappa_3.htm` (Changing Regional Settings) and `wrkappa_4.htm` (Using Windows
  98 Support for Local Conventions), confirms per-property tabs, custom locale
  conventions and application formatting. Chapter 11, `wrkc11_3.htm`, Installing
  Fonts, confirms the Fonts folder's preview, similarity and install/remove
  operations. These local primary texts were read without copying private media.
- The archived Microsoft layout link named by the design language
  (`https://learn.microsoft.com/en-us/previous-versions/ms997619(v=msdn.10)`)
  was unavailable through the web tool. The repository's binding metrics remain
  the layout authority; no newer Windows visual style is substituted.

The worktree report records exact verification commands, reviewed frames,
the control audit, and any remaining integration evidence.

## Control-by-control audit

The following are explicit tasks. Their confirmation/Finish/OK commits the
operation; closing their parent window cannot undo a completed installation,
uninstallation, queue command or account change. Property-sheet settings retain
Apply/Cancel semantics. Both languages and both schemes are covered by the
Control Panel frame audit; functional assertions use production UI handlers.

| Surface | Controls walked | Result / correction |
| --- | --- | --- |
| Fonts | File menu; Install New Font; source picker; Copy fonts checkbox; picker Cancel | Install/copy and reference-only registration persist through the real secured registry fixture. Cancel submits nothing. |
| Fonts | View; Hide Variations; similarity mode; reference list; font list and preview | Selection and reference identities survive worker adoption. These are folder presentation choices for the open application, not installed-font settings. |
| Fonts | Delete button/menu/Delete key; confirmation; protected system face; empty/busy/error states | Confirmed removal persists; Cancel keeps the file; protected faces explain refusal. Fixed empty Delete enablement and recovery of commands/repaint after allocation/thread-start failure. |
| Printers | printer/job lists; selection; Refresh; Add Printer; attachment, name, port, driver, password, DOS capture, Finish, Cancel | Attachment and driver are now lists. Wizard Cancel wipes its password and performs no write. Finish remains a worker operation with persisted spool configuration. |
| Printers | Default; Pause/Resume Printer; Offline/Online; Purge; Shortcut; Connect and Capture Printer Port | Existing persistent operations retained. Commands now reflect missing printer/selection and busy states; controls recover after delegated printing completes. |
| Printers | Pause/Resume/Restart/Cancel document; Properties via button, menu and Alt+Enter; General, Details, Paper, Graphics; OK/Cancel | Job commands require a selected document. Properties validate before OK and Cancel preserves configuration. The existing print queue fixture checks durable settings and the nested Print/Properties return path. |
| Add/Remove Programs | installed-program list; Remove/confirmation; Refresh; Install/picker; paging | Existing fixture covers cancellation, protected system components, own-profile vs all-users authorization, asynchronous completion and reopen persistence. No new defect found in these handlers. |
| Add/Remove Programs | Windows components; dependency checkboxes; Details; Apply; Refresh; Previous/Next; Startup Disk confirmation | Existing production-handler fixture covers dependencies, refused/cancelled operations, missing/wrong media and retry. Startup Disk is checked with host fakes only; no floppy profile is built or run. |
| Device Manager | class/device tree; Refresh; Properties/status/driver/resources; Disable/Enable/Remove confirmations; restart notice; Update Driver list, Other, Apply and Cancel | Existing system-tools suite passes cancellation, persisted disable/remove/update, protected devices, failed writes and reopen. No new defect found. |
| Device Manager | Print; report scope radio buttons; Print/Cancel | Existing report and print-dialog fixtures cover selected class/device eligibility, scopes and cancellation. Physical printing is not host evidence. |
| User Accounts | account list; Properties; Create, Rename, Change/Remove Password, Picture, Type, Enable/Disable, Delete | Reviewed task validation, service authorization, cancellation, secret wiping and completion/reload handlers. Existing account fixtures exercise administrator/Standard/Guest, last administrator, current password and duplicate/reserved names. |
| User Accounts | task confirmation/Cancel; own-password shortcut; legacy user options Apply/Refresh | Task Cancel wipes secrets without submission; committed account changes are explicit service operations. Legacy options remain staged until Apply. No new handler defect found. |

The Windows 98 Resource Kit chapter 11, `wrkc11_1.htm` (Printing Architecture),
was also checked: printer-specific properties and worker-backed spooling remain
separate from global desktop preferences. No private media is redistributed.

## Refresh contract

`DESK_INPUT_STATE` with SENDCHANGE reaches the Control Panel callback after
libdeskui updates its own input settings. Clean sheets reread their stores and
keep their current tab; a pending edit, modal dialog, open combo/menu, capture,
preview or operation defers adoption. Internet and Network Apply, and successful
Sounds transactions, also request the existing desktop reload broadcast.
Explicit task pages retain typed task inputs rather than reconstructing their
forms. Regional Apply merges changed fields into the latest settings; the
successful durable completion adopts that merged snapshot as its new baseline.

Public kernel/SDK ABI and protocol encodings are unchanged. No code is vendored,
no panic path is added, and the polish lane's command ordering and Sounds list
geometry are untouched. Exact test results and remaining external validation
are in `build/codex/fx-cpfunc2-report.md`.

The game discovery worker initializes the exact version and extent required by
`sdk/sysroot-overlay/include/ciuki/devices.h` before call 76; the host adapter
asserts that input contract as well as the copied result. `CIUKI_JOY_NEXT`
uses a strictly advancing cursor, a zero input generation and the existing
bounded device-ID range. An error or a non-advancing reply ends discovery
without changing the saved binding or starting an unbounded retry loop.

Visual review caught a fixed-choice clipping case that the generic model audit
did not report: Italian's direct-LPT mode and the missing-port description
needed wider lists. The mode now occupies the full first row; the physical
port or output file occupies a labeled second row. The game-properties frame
fixture asserts the selected joystick/COM/LPT text width in both languages
and schemes, in addition to the existing bounds/overlap audit.

## Host evidence

The final plain `test_control_ui.py` comparison passes: 1928 English/Italian,
Ciuki Blue/Windows Standard frames, zero model findings and matching pins.
The four desktop Control Panel tests and all six localization-lane tests pass.
Fonts install/remove, printer operations, Device Manager/system tools,
incremental rendering and settings-save suites pass as recorded in the report.

Preferences, game properties, jobs, Date/Time/printing completion and the full
User Accounts harness reach their application PASS markers, but their scripts
exit unsuccessfully because LeakSanitizer cannot perform its ptrace operation
in this sandbox. Leak detection is retained. Those suites require a rerun with
working LSan before the lead can call the whole host gate green.
