# Full-screen renderer error recovery

Research and implementation record, 2026-12-02. Host evidence only; the lead
owns image and trial qualification.

The upstream Quake III [GLimp_Shutdown](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c#L1389)
unbinds/deletes the context, releases its DC, hides/destroys its window, then
calls ChangeDisplaySettings(NULL, 0). It returns early if qwglMakeCurrent is
absent. [Com_Error](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/common.c#L218)
calls CL_Shutdown on its fatal path before Sys_Error.
[Sys_Error](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c#L106)
sets the console error text, shows the console and stays in GetMessage until
Quit. [Sys_SetErrorText / Sys_ShowConsole](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_syscon.c)
create the error static, destroy the input Edit and show the existing console.
An error console therefore does not imply process exit.

Microsoft documents [ChangeDisplaySettingsA(NULL, 0)](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
as restoring the default display mode. DirectDraw
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
restores the original primary hardware mode;
[SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
defines NORMAL as ordinary windowed operation and NOWINDOWCHANGES as prohibiting
DirectDraw's automatic minimisation/restoration. These references document API
semantics; current Microsoft pages are not independent Windows 98 SE execution
evidence. The locally read Windows 98 Resource Kit, chapter 12 `wrkc12_1.htm`
(DirectX), describes DirectDraw's access to display memory; chapter 25
`wrkc25_5.htm` (Win32-based Applications) describes private address spaces,
separate message queues and automatic cleanup. It does not specify CDS helper
windows or an activation rule for an unowned same-thread error console.

## Repository comparison and decision

USER's CDS mode is held by an off-screen STATIC helper. A real GL drawable can
borrow its tuple, but a failed initialisation can destroy the drawable before
the borrow. Previously only an explicit CDS reset or a borrower release retired
the helper's lease; destruction without a borrow did neither. Borrower
destruction released the tuple but retained the process mode record and helper.
The requested last-full-screen-window rule applies to both paths: destroying
the last unowned popup at the mode's origin and size, or the last drawable
which borrowed its helper, resets the process mode and helper as well as the
lease. A borrower still counts after moving/resizing. Child/helper/dialog
destruction must not reset it; another live drawable preserves the mode and
shared tuple. Explicit release and reset remain idempotent. Private helper
teardown uses USER's internal cleanup, including across GUI threads, and
rechecks its handle after the release wait. No public ABI change is needed.

The trial evidence supplied with the directive shows the console shown again
while the game drawable and CDS helper remain live, without a CDS restore or
game-window destruction in that interval. Desktop composition remains suspended
by the live lease. This is distinct from the teardown paths above. Existing
`alttab_minimises_full_screen` tests explicitly require same-thread console
activation to keep/regrant the mode; Half-Life uses the same policy for its
launcher/dialogs. Automatically yielding on an error-looking title, a quiet GL
thread or every same-process activation would change that policy without an
API signal. No application-name or error-text heuristic is introduced. Lead
review must resolve this discrepancy before declaring the reported trial fixed.

## Trial check

`glerror-q3-console-recovery`: on the canonical trial image, reproduce the
owner's Quake III startup failure using the local trial installation. Check
that the desktop mode/image returns, Quake 3 Console displays the error and
Quit accepts mouse and keyboard input without reboot. Record whether CDS
restore and drawable destruction actually occur. Repeat with an authored
full-screen fixture that restores then destroys, destroys without restore,
uses DirectDraw RestoreDisplayMode / DDSCL_NORMAL, and faults while exclusive;
the system crash dialog must be visible and operable. Do not copy private game
data into tracked fixtures. The report lists host evidence and remaining trial
and outside-sandbox checks.
