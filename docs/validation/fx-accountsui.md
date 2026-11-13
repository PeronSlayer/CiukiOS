# User Accounts layout and host layout gate

Research and implementation record for directive `fx-accountsui`.

Microsoft's Windows 98 Resource Kit, Chapter 7, “User Profiles”
(`build/rskt/wrkc07_3.htm`, `wrkc07_4.htm` in the lead checkout), describes
the Users Control Panel and Personalized Items Settings, separate from the
Passwords applet's User Profiles options. The Users / Change Settings model
separates selecting a user from editing settings. Windows 2000's Users and
Passwords model adds report columns, Add/Remove/Properties and a selected-user
password group. Microsoft KB Q234306 documents that panel's selected-user
Set Password action and its Windows-specific permission restrictions:
https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/234306
(archived Microsoft article, not a CiukiOS authorization specification).
Microsoft KB Q176059 corroborates the Windows 98 Users wizard and subsequent
user/password/profile management:
https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/176059 .
The Resource Kit delegates the detailed Users / Change Settings dialog
procedure to online Help (`wrkc07_2.htm`); it does not reproduce those dialogs.

Primary API references:

- https://learn.microsoft.com/en-us/windows/win32/Controls/list-view-window-styles
  (`LVS_REPORT`: columns and headers).
- https://learn.microsoft.com/windows/win32/dlgbox/about-dialog-boxes
  (modal owned dialogs disable their owner until closed).
- https://learn.microsoft.com/en-us/windows/win32/dlgbox/using-dialog-boxes
  (separate dialog template and procedure; owner is the calling window).
- https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-layout
  (size to localized content, consistent button sizes and clear control gaps).

Decision: retain the existing account service, role checks, request format and
secret storage. Use libdeskui report lists and owned modal forms for account
tasks. Derive widths from measured text and heights from font lines. The host
gate must inspect sibling geometry, client bounds, label lines and fixture
columns in both languages independently; an English defect is also a failure.
Screenshots are host rendering evidence only. The lead owns integration and
runtime validation.

The compact list uses Admin / Standard / Guest and Active / Inactive
(enabled/disabled accounts, not current logon sessions); Properties retains
the full role names. Its name column reserves the widest permitted character
31 times, and every fixture column is checked against the actual viewport.
Task Manager starts at 560 pixels so the translated idle-process name and all
process columns fit together; the previous 400-pixel window could not show
the existing columns after sizing them to their fixture values.

The layout hook is host-only (`CIUKI_TEXT_AUDIT`), shared by every instrumented
libdeskui main window and modal. Only complete containment by group/tab/toolbar
frames exempts an intersection. Empty static controls paint no pixels and have
no hit target. Checks include column content at the right viewport edge,
regardless of the column's nominal width. The sweep runs its lanes sequentially.
Control Panel coverage includes each page/tab, each enabled page button from a
fresh page, explicit network/Internet/hardware form constructors when the
page fixture lacks a live device, and every account task. Synthetic regressions
exercise overlap, containment, hidden controls, bounds, label lines and columns.
The expanded action sweep also exposes truncated Italian Performance dialog
instructions and a Multimedia message button: wrap the former within explicit
label boxes, move following controls below them, and size message windows to
their measured button row as well as their body text.
The Files Details fixture also truncates its Type and Modified columns in
both languages. Size default data columns from their fixture content and
give back unused Name-column space, retaining explicit user column widths.
This follows the variable-content sizing guidance in
https://learn.microsoft.com/th-th/windows/win32/uxguide/text-ui .

The common Color dialog must measure English channel captions too (Green:
exceeds the previous 34-pixel label). Its expanded window also grows with the
two measured caption/edit/stepper columns, so the last numeric spinner stays
inside the true client rectangle. This is covered by the absolute bounds gate.
