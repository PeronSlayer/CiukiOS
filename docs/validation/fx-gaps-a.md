# Keyboard, text and accessibility gap closure

Scope: [fx-gaps-a](../directives/fx-gaps-a.md), using the row identities in
[the basic behaviour audit](../design/basics-gap-audit.md).

Primary references inspected before implementation:

- Microsoft [Windows Interface Guidelines, February 1995 preliminary edition](https://www.ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf),
  chapters 4–5 and 8: numeric Alt entry, word navigation and related secondary
  window activation. This is the preliminary edition, not the final book.
- The owner's Windows 98 Resource Kit extraction, Appendix G
  `wrkappg_1.htm:170–180`: Alt double-click Properties and Shift double-click
  Explore, falling back to the default action for objects without Explore.
- Resource Kit Appendix H `wrkapph_5.htm:49–59`: movable, size-selectable
  accessibility status and latched/locked modifier and mouse-button feedback.
- Resource Kit chapter 6 `wrkc06_2.htm:286–288`: object descriptions, including
  supplied Office Author and Subject metadata.
- Microsoft [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa):
  accessibility records describe shared system state, with optional profile
  persistence and notification. A process-local successful setter is insufficient.
- Microsoft [SetWinEventHook](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook):
  external event filtering and ordered, asynchronous out-of-context delivery
  on the registering thread's message loop.
- Microsoft [UnhookWinEvent](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-unhookwinevent):
  only the registering thread may explicitly unhook; thread exit removes the
  hook automatically. USER teardown removes hooks and their queued deliveries
  before publishing destruction events, without calling terminated-thread code.
  Recursion state belongs to each USER thread and is reclaimed with that thread.

Implementation decisions: retain the established desktop input/settings broker;
reuse native edit selection, clipboard, Undo and UTF-8 boundaries; keep modal
blocking when cycling related windows; route Win32 application menus through
USER so modified system menus remain authoritative. Numeric Alt consumes keypad
digits only, distinguishes a leading zero (ANSI) from OEM, and cancels on a cut
input stream or an interrupted chord. Existing DOS guest input stays separate.

Host evidence and remaining qualification are recorded in
`build/codex/fx-gaps-a-report.md`. No guest or hardware result is implied here.

Object descriptions use resident type/size/time first. Office 97 documents are
read by the existing Files/Desktop worker, on hover, with identity checked
before and after the read. The metadata reader's 16 MiB budget falls back to
generic descriptions; it changes no kernel memory reservation or limit.
Its format references are Microsoft's
[MS-CFB header](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/05060311-bfce-4b12-874d-71fd4ce63aea),
[mini FAT](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/c5d235f7-b73c-4ec5-bf8d-5c08306cd023),
and [MS-OLEPS SummaryInformation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-oleps/f7933d28-2cc4-4b36-bc23-8861cbcd37c4).

Numeric Alt uses the existing platform NLS contract (`GetACP() == 1252`,
`GetOEMCP() == 437`, `sdk/win32/kernel32/text.c`). Keyboard layout changes do
not change these code pages. Microsoft [code-page identifiers](https://learn.microsoft.com/en-us/windows/win32/intl/code-page-identifiers)
and [keyboard character entry](https://support.microsoft.com/en-us/windows/hardware/input-devices/windows-keyboard-tips-and-tricks)
corroborate conversion and keypad-only entry; the period WIG establishes the
reserved Alt+number interaction. New accessibility snapshots use explicit
`DESK_INPUT_ACCESS` negotiation; existing v2/v3 clients retain 21-value snapshots.
The extended 34-value snapshot, including its appearance part, is exactly 256 bytes.
