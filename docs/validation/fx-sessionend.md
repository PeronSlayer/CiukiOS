# fx-sessionend: one full-screen session-end screen

Directive: `docs/directives/fx-sessionend.md` (in git history) (owner request 2026-11-18).
Design: fx-logonui (`docs/validation/fx-logonui.md`,
`docs/design/ciukios-design-language.md` section 15).

## What changed

Before: Log Off, Shut Down and Restart showed a desktop window first ("Shutting
down... Closing programs and virtual machines", the End Task dialog of the
session, "Some programs are still running" with Force), then LOGON_UI's
full-screen card ("Logging off...", "CiukiOS is shutting down...",
"CiukiOS is restarting...", "It is now safe to turn off your computer").

After: from the confirmation on, the desktop paints its phase with LOGON_UI's
own view (`apps/logon/ui.c`, `apps/logon/frame.c`) as its system scene. Same
top bar and clock, same centred card with the Ciuki medallion, same title,
same Mist palette; only the status line and the card's controls change.
LOGON_UI's screens then continue it.

| Desktop phase | Card | Controls |
| --- | --- | --- |
| G3 query: asking the programs in turn | "Closing programs: 2 of 4. Waiting for <program>." and a progress bar | none: keys still go to the program in turn, as before |
| The program in turn shows its own prompt ("save changes?") | the card steps aside: the prompt must be seen and answered on the desktop | the program's |
| The program in turn does not respond (HungAppTimeout) | "<program> is not responding" (Windows XP End Program text) | End Now, Cancel (default) |
| A running DOS program | Windows 98 "cannot shut down this program automatically" text | Yes, No (default) |
| A program vetoes without its own prompt | "Log off cancelled" and "<program> cancelled the log off. Your programs are still running." | OK |
| Power sequence: closing programs and virtual machines | "Closing programs and virtual machines: 2 of 5 closed. Waiting for <program>." and a progress bar | Cancel (while cancelable) |
| Saving settings and registry, call 73 | "Saving your settings and closing your programs." | Esc cancels while cancelable (no button: LOGON's screen follows) |
| Some programs are still running | the existing text | Force, Cancel (default) |
| Forcing | the existing text | none |
| Interim desktop (no LOGON) ended | "It is now safe to turn off your computer" | none |

Keyboard: Tab / Shift+Tab (and Left/Right) move the focus, Enter or Space
activate it, Esc is Cancel (No, OK), and the access keys of the old dialogs
work (E End Now, Y Yes, N No, F Force; the localized letters in Italian).
Pointer: click, hover highlight.

## Hand-over

Implementation: the desktop draws the same card and LOGON_UI takes over with
the same pixels (the first option of the directive). The second option
(drive the desktop phase through LOGON) was rejected: a program's own
"save changes?" prompt during the query must stay on the user's desktop,
and concealing the session for the whole phase would hide it.

- The desktop links `ui.c` and `frame.c` and drives the view with
  `lui_session_show`; the content comes from `desk_sescreen_compose`
  (`apps/desktop/session_compose.c`, pure) and the desktop state
  (`apps/desktop/session_screen.c`). LOGON_UI is unchanged except for the
  shared anchor below; the view never calls LOGON for the card (its host call
  answers ENOSYS). No authority moves into the desktop: it ends only its own
  programs, as before, and LOGON still collects the session.
- The medallion and the title of every session-end screen (the desktop's and
  LOGON's ending and power screens) are anchored where a screen with a
  one-line status is centred (`session_top` in `ui.c`); longer content grows
  downwards. The desktop's last state for Log Off says exactly LOGON's next
  sentence, so the host test finds the two frames byte-identical; for Shut
  Down and Restart only the status text's pixels differ ("Saving your
  settings and closing your programs." becomes "Please wait.").
- After Log Off hands the session to LOGON (`power_session_end`), the card
  is held: no desktop frame is composed between `desk_power_cancel` and
  LOGON's concealment. The hold ends when the interim desktop's own logon
  gate opens, a new phase starts, or after 15 s if LOGON never takes over.

Remaining black frame, not removable here: the kernel's concealment paints a
neutral black frame before any trusted pixel (`grants_console_neutral`,
`docs/design/user-security-kernel.md` "Concealing a visible session also
waits for a neutral kernel frame"; sec-k07). SESSION_END conceals the
session, so between the desktop's last card and LOGON_UI's first frame the
screen is black for the neutral frame plus LOGON_UI's first present (the
`[security] console concealed neutral_ms=.. trusted_ms=..` record measures
it). Removing it is a change to the user-security contract (for example: on
END_BEGIN, a trusted full-screen present may stand in for the neutral frame,
with PID 1 painting it only after a short deadline); it is left to the lead
and the owner.

## Fluidity

- A change of state repaints only the texts and controls that changed:
  `lui_session_show` lays the card out again and marks the old and new
  rectangles of each changed text or control (`invalidate`, at most four
  merged rectangles); `frame.c` repaints, compares and damages only those.
  Host figures (1024x768, `sessionend_screens`): progress step 15417 design
  px (EN) / 17445 (IT) of 307200; focus move 7344; button hover 3672; an
  unchanged state 0.
- The power steps no longer call `desk_theme_changed` (whole-desktop repaint
  and a contrast message to every client) while the card owns the screen
  (`power_changed` in `client.c`); entering and leaving the card are the only
  full repaints.
- No new wake-ups or polls: the card follows the state in
  `desk_scene_reconcile`, before every frame decision the desktop already
  makes; an unchanged state binds no frame (`sessionend_glue_test`: 50 turns,
  0 binds). Refused frames keep fx-lockspin's backoff.
- The pointer shape is the card's (`desk_sescreen_cursor` in
  `desk_cursor_update`), so the two never alternate.

## Unchanged semantics and records

Veto and query order, HungAppTimeout and WaitToKillAppTimeout, Force and the
forced power paths, the Win32 broker turn, DOS programs, Safe Restart and
the update "Restart now" (it sets `want_power=1`, the same path) are
untouched: only the windows that presented them are replaced. The records
the acceptance and security suites wait for are emitted unchanged:

- `[desktop] end-session begin action=%d programs=%u`,
  `[desktop] end-session veto pid=%u`, `[desktop] end-session cancelled action=%d`,
  `[desktop] end-session agreed action=%d` (client.c, untouched);
- `[desktop] end task dialog kind=dos|not-responding pid=%u session=%d`:
  the card path prints the same line (the window path is unchanged for a
  window close outside the session);
- every `[desktop] power ...` record, `[desktop] shutdown choice=`, and the
  kernel's `[power] ...` and `[storage] completion ...` records;
- LOGON's `[logon] session N ending|ended reason=`, `[logon] screen ...` and
  LOGON_UI's `[logon-ui] view|frame ...` records.

New records: `[desktop] session-end screen action=%d phase=%d` when the card
appears, `[desktop] session-end screen choice=%d` for a control.

Two keyboard details differ from the old window: in the short "saving
settings" step Enter no longer cancels (Esc still does), and in the End
Task question C no longer means Cancel (Esc and Enter do). With the
desktop's own windows gone, those keys have no visible control.

## Sources and decisions

| Topic | Source | Decision |
| --- | --- | --- |
| Query and end of session | Microsoft, WM_QUERYENDSESSION and WM_ENDSESSION (https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-queryendsession, https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession); existing G3 design (`docs/design/desktop-shell.md` "End of session") | Order, timeouts and outcomes unchanged; only presentation. |
| One screen with the blocking program, its reason, and Force / Cancel | Microsoft, "Application Shutdown Changes in Windows Vista" (https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ms700677(v=vs.85)) | The model of a single full-screen session-end UI that names the program the session waits for; CiukiOS keeps its Windows 98/XP behaviour (no automatic termination before the timeouts). A veto has no reason string in the CiukiOS protocol (ShutdownBlockReasonCreate does not exist), so the card names the program. |
| Not responding during log off / shut down | Windows XP "End Program" dialog: "This program is not responding. To return to Windows and check the status of the program, click Cancel. If you choose to end the program immediately, you will lose any unsaved data. To end the program now, click End Now." Italian XP: "Termina ora", "Annulla" (the dialog text as shipped in Windows XP; no Microsoft web page carries it, so it is quoted from the product, not from a link) | The card's text and End Now / Cancel, with CiukiOS for Windows; Cancel stays the default as in the old dialog. |
| DOS program | Windows 98 warning (existing text, `shell.c` `end_task_text`) | Same text and Yes / No. |
| Winlogon status screens | Microsoft, WlxDisplayStatusMessage (https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxdisplaystatusmessage) | LOGON's titles stay; the desktop supplies the status, as MSGINA shows Winlogon's status messages. |
| Trusted path | `docs/design/user-security-kernel.md` (SECURE_ENTER, END_BEGIN, neutral frame) | Untouched; see "Remaining black frame". |
| Italian | Microsoft Italian Style Guide and Windows 98/XP Italian terminology (`docs/design/localization.md`) | Titles "Disconnessione in corso...", "Arresto di CiukiOS in corso...", "Riavvio in corso..." (the restart title is shortened as the directive asks). |

## Tests

- `tests/host/security/sessionend_screens.c` (`test_logon_frames.py`
  `test_sessionend_screens`): twelve desktop states and LOGON's four
  session-end screens in English and Italian at 640x480, 800x600, 1024x768,
  1280x1024, 1366x768 and 1920x1080: layout (inside the card, no overlap,
  captions fit, no keyboard pill), mapping (every control reachable and
  showing its design pixel), hand-over (Log Off byte-identical, Shut Down
  and Restart differ only inside the status), medallion and title in
  LOGON's place, partial repaints equal to full ones, keyboard. Fails on the
  old code (no card).
- `tests/host/security/sessionend_glue_test.c` (`test_sessionend_glue`):
  the desktop glue with the production view and compositor and stubbed
  session/power state.
- Review frames: `build/codex/sessionend-frames/` (PNG per state, size and
  language, and four contact sheets), written with
  `CIUKI_SESSIONEND_FRAMES=<dir>`.
