# fx-dlcancel: NetSurf download cancel during progress

Investigation and implementation 2026-11-26 and 2026-11-27 (workstation
`date` checked).
Directive: `docs/directives/fx-dlcancel.md`.

## The failure

`acc-t23` case `beta-download-cancel`, step `cancel-progress`: 15 s without
`[netsurf] download event=cancel phase=progress`. Evidence of run `c921e1f6`
(image `97a4e40b2c9a5805…`, build `785bdf3ce`): `result.json`, `serial.log`
and `screen-fail.ppm`.

What the evidence shows:

- `screen-fail.ppm`: the Library is open on its Downloads page, its Search
  field holds a `j`, the list is empty and reads `No download matches your
  search.` (`0 downloads`), while the status bar still says `Downloading...`.
- `serial.log` 793–805: Ctrl make (page), J make (`target=chrome
  widget=dialog`: the Library is open when the line is written), then a
  `type=2` (TEXT) event taken by the chrome's dialog, then the J and Ctrl
  breaks, Down and Delete, all taken by the dialog. Progress records go on to
  8 MB; no cancel record.

## Cause

1. The kernel queues a key's unshifted character as a TEXT event right after
   every make, a typematic repeat included and whatever modifier is down
   (`src/kernel/drivers/i8042.c` `key_emit`); the desktop routes both to the
   focused window (`apps/desktop/input.c`, `CIUKI_INPUT_TEXT`). The acceptance
   injector does the same (`apps/areatest/areatest_main.c` `send_chords`).
2. The toolkit takes its own text from KEY and ignores key-derived TEXT
   (`apps/libdeskui/widgets.c` `du_input`). The NetSurf chrome is the one
   consumer that types TEXT into its own text fields
   (`sdk/netsurf/port/chrome.c` `ciuki_chrome_input`), with the rule of
   2026-10-25 that a Ctrl or left-Alt chord's TEXT is a command, never text,
   decided from `ui.modifiers` when the TEXT arrives.
3. Ctrl+J runs `library_open` on the KEY. Opening a dialog calls `du_release`
   (`apps/libdeskui/dialog.c` `begin`, also `push` for a nested dialog), which
   clears the toolkit's key table and `ui.modifiers`. The `j` TEXT then
   arrives with no Ctrl recorded and the Search field focused, and is typed.
4. `du_edit_insert` raises no change event; the next live refresh
   (`downloads_changed`, four times a second while data arrives) reloads the
   rows through the search text. `beta-cancel.txt` does not contain `j`: the
   live row is gone, Down has no row to move to and Delete acts on nothing.

The host test of fx-accreg passed because its key helper sent KEY events
only; the real stream has the TEXT after each make.

The same order of events gives a class of defects, each confirmed on the host
before the change:

| Key | Before |
| --- | --- |
| Ctrl+J, Ctrl+B, Ctrl+H (Library) | the letter is typed into Search and filters the page |
| Ctrl+O (Open local page) | `o` is typed into the file name |
| a typematic repeat of the chord, a further Ctrl chord in the dialog | typed as text, Ctrl being forgotten |
| Alt+F in the Library (New folder), Alt+N (Rename) | the letter replaces the offered name |
| Space or an access key on a focused button that opens a dialog (no modifier) | the character replaces the offered name |
| Space on a dialog's Close button | the space is routed to the page (Space scrolls it) |
| a dialog that opens by itself between a key and its TEXT (Save download, proxy prompt) | the character is typed into the new dialog |

## Sources

- Microsoft, [TranslateMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-translatemessage):
  character messages are produced from the key message before it is
  dispatched and posted to the thread's queue; "an application should not
  call TranslateMessage if the TranslateAccelerator function returns a
  nonzero value". [TranslateAccelerator](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-translateacceleratora):
  the WM_KEYDOWN becomes a WM_COMMAND sent directly to the window procedure.
  A key that is a command has no character.
- Microsoft, [WM_CHAR](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-char):
  "posted to the window with the keyboard focus when a WM_KEYDOWN message is
  translated by the TranslateMessage function". The character's window is
  decided when the key is translated, before the key's own handler runs.
- Microsoft, [Keyboard Input](https://learn.microsoft.com/en-us/windows/win32/learnwin32/keyboard-input)
  and [Keyboard Input Overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input):
  a Ctrl combination is translated to a control character, not to its
  letter, and is filtered out of text input; shortcuts come from WM_KEYDOWN
  or an accelerator table. [GetKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeystate):
  the key status changes as the thread reads key messages from its queue;
  it is not a property of a window, and opening a dialog sends no key-up.
- Windows 98 Resource Kit, Appendix G "Shortcuts for Windows 98"
  (`build/rskt/wrkappg_1.htm`): in dialog boxes `ALT+underlined letter`
  "Click corresponding command", `SPACEBAR` "Select (same as 1 click of mouse
  button)", `CTRL+A` "Select All". These keys are commands.
- NetSurf 3.11, `frontends/gtk/download.c`
  `nsgtk_download_store_cancel_item` (pinned archive, lines 562–581; upstream
  <https://git.netsurf-browser.org/netsurf.git/tree/frontends/gtk/download.c?h=release/3.11>):
  Cancel is `download_context_abort(dl->ctx)` followed by `g_unlink` of the
  file and a status of Cancelled. The CiukiOS frontend's `download_cancel`
  does the same in that order (abort, record as Cancelled, discard the
  staging file, then the `cancel phase=progress` record) and is unchanged.
  [NetSurf user guide, Download window](https://www.netsurf-browser.org/documentation/guide.html#DownloadWindow).

## Decision

The correction is in the NetSurf chrome, the component that turns TEXT into
text-field input (`ciuki_chrome_input`, now a wrapper around the previous
body):

1. The keys that are down stay down when a dialog opens: the modifier keys
   an input event found down in the toolkit's table are down after it, unless
   the event is their own release or a RESYNC. Focus loss and RESYNC release
   them as before; the pointer state is released by the dialog as before.
2. A key-derived TEXT belongs to what had the keyboard at its key's make:
   the page, or one text field of one dialog (dialog serial and control). It
   is delivered only if that is still where the keyboard is; otherwise it was
   the character of a command and is consumed. The record is the make's and
   one character's: the TEXT is the event right after its make, so any other
   key event, a pointer press or a RESYNC ends it, and a TEXT that follows no
   make (a test or an injector that sends characters alone) is taken where
   the keyboard is, as before. TEXT with source 2 (committed text without a
   key: numeric Alt, an inserted character) is not key-derived and is
   unaffected; a firmware keyboard's events carry the same source value
   (`INPUT_FIRMWARE`), so rule 2 does not see them and rule 1 alone applies.

The acceptance case, its keys and its checks are unchanged.

Not changed, for the lead (see the report): `du_release` on dialog opening
still clears the key table for every other toolkit client, and the page side
(`sdk/netsurf/port/surface.c` `ciuki_browser_input`) still queues a Ctrl or
Alt chord's TEXT for the page.

## Host evidence

Commands, exit codes and the before/after runs are in
`build/codex/dlcancel-report.md`. The download harness
(`tests/host/netsurf/download_browser_test.c`) now sends the keyboard's
stream (each make followed by its TEXT, as `key_emit` queues it) and checks
every row of the table above; it fails on the unchanged chrome at the
acceptance symptom and passes with the change. With either rule disabled
alone it fails (rule 1: the dialog released Ctrl; rule 2: Space on New folder
replaced the offered name).

QEMU evidence is the lead's: `acc-t23` `beta-download-cancel`, and the other
NetSurf keyboard cases of the suite, on the next integrated image.
