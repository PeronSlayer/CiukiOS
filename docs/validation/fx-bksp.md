# fx-bksp: Backspace in Win16 and Win32 installers

Date: 2026-11-23. Directive: `docs/directives/fx-bksp.md`. This record has host evidence only. QEMU and the trial
machine are the lead's.

## Symptom

On the trial machine (upd12o), Backspace erased nothing in the text fields of Win16 and Win32 installers.
The owner's example is the StarCraft "codice CD" dialog (install.exe, pid 53, boot 000063). In it, the
`#32770` modal dialog `hwnd 7c33` has a name edit and three CD-key edits, and is run by DialogBox. Letters
typed normally.

## Cause

`apps/desktop/input.c`, `CIUKI_INPUT_TEXT`, since fx-layouts (commit b46f72818, 2026-10-29):

- The kernel sends `KEY 0x0E`, `TEXT '\b'`, `KEY up`. Its keyboard path (`src/kernel/drivers/i8042.c`
  `key_emit`/`input_unshifted`) is the same for PS/2 and USB HID.
- The desktop's layout pass then replaced the kernel's character with the layout table's. No table holds a
  character for Backspace, Tab or Enter, so a Win32/Win16 window (a v3 peer) received `TEXT 0`. Any other
  client received nothing.
- USER32 (`sdk/win32/user32/input.c`) took the 0 from a non-printable scan code. Its composition step
  returned no character, and it posted `WM_DEADCHAR 0` instead of `WM_CHAR 8`. The edit control
  (`controls.c`, `WM_CHAR` `VK_BACK`) never saw a Backspace.

Win16 programs are affected the same way. Their TranslateMessage/IsDialogMessage go to USER32's
(`sdk/win16/ui/special.c` 113, `compat31.c` 90), and the MSG conversion keeps hwnd, lParam and time.

Defects of the same class found in the audit:

1. **Esc and the keypad never had a TEXT**, because the kernel table has no entry for them. Win32 programs
   got no `WM_CHAR 0x1B` for Esc. They also got no characters for the keypad digits and operators with
   NumLock on, so a CD key typed on the keypad stayed empty.
2. **Ctrl chords typed the letter.** The desktop and USER32 both computed the layout character without
   Ctrl. So Ctrl+C in a Win32 edit inserted "c" instead of copying, and Ctrl+A..Z never gave 0x01..0x1A.
   ToUnicode already applied the Ctrl rule, so the two paths disagreed.
3. **Pending text was never released.** A key down that is not translated still kept its text in the
   thread's 64-entry buffer forever. Examples are IsDialogMessage taking Tab, Enter and Esc, or a game that
   never calls TranslateMessage. After 64 such keys every later character failed (error 1816), so typing
   stopped for the rest of the thread's life.
4. **TranslateMessage matched on hwnd and time only.** Two keys of one millisecond could swap characters.

## Windows behaviour (sources)

- Microsoft Learn, [Using Keyboard Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/using-keyboard-input),
  "Processing Character Messages": TranslateMessage generates WM_CHAR for character keys, BACKSPACE, ENTER,
  ESC, SHIFT+ENTER (linefeed) and TAB. The sample handles 0x08, 0x09, 0x0A, 0x0D and 0x1B.
- Microsoft Learn, [About Keyboard Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input):
  "The TranslateMessage function generates a WM_CHAR or WM_DEADCHAR message when it processes a WM_KEYDOWN
  message", and WM_SYSCHAR for WM_SYSKEYDOWN.
- Microsoft Windows-driver-samples
  [`input/layout/kbdus/kbdus.c`](https://github.com/microsoft/Windows-driver-samples/blob/main/input/layout/kbdus/kbdus.c).
  Modification numbers are 0 = none, 1 = Shift, 2 = Control, 3 = Shift+Control. The rows are:
  - `VK_BACK {'\b','\b',0x7f}`
  - `VK_ESCAPE {0x1b,0x1b,0x1b}`
  - `VK_RETURN {'\r','\r','\n'}`
  - `VK_CANCEL {0x03,0x03,0x03}`
  - `VK_SPACE {' ',' ',' '}`
  - `VK_OEM_4 {'[','{',0x1b}`, `VK_OEM_5 {'\\','|',0x1c}`, `VK_OEM_6 {']','}',0x1d}`
  - `'2' {…,WCH_NONE,0x00}`, `'6' {…,WCH_NONE,0x1e}`, `VK_OEM_MINUS {…,WCH_NONE,0x1f}`

  The following rows have no Control column: `VK_TAB {'\t','\t'}`, the letters, `VK_DECIMAL`/`VK_ADD`/
  `VK_SUBTRACT`/`VK_MULTIPLY`/`VK_DIVIDE {c,c}` and `VK_NUMPAD0..9 {digit}`.
- Wine 10.0 [`dlls/win32u/input.c`](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/input.c)
  `kbd_tables_vkey_to_wchar`:
  - Ctrl+Alt without `KLLF_ALTGR` gives `WCH_NONE`.
  - `!ctrl && vkey == VK_ESCAPE` gives `VK_ESCAPE`.
  - Ctrl (no Alt) + 'A'..'Z' gives `vkey - 'A' + 1`.
  - The keypad uses the kbdus rows.
- Windows 98 Resource Kit (`build/rskt/wrkappg_1.htm`, the keyboard shortcuts appendix) lists BACKSPACE as an
  editing and navigation key in dialog boxes and folder views. It does not change the character rules.

## Decision and fix

USER32 makes these characters itself, as Windows does, and no longer depends on the transport's TEXT for them.

- `apps/desktop/input_text.h`:
  - `ciuki_input_control_key(code, ctrl)` gives the characters of Backspace, Tab, Enter, keypad Enter, Esc
    and Ctrl+Break. It returns -1 for a chord that makes none and -2 for any other key.
  - `ciuki_input_ctrl_char(ch)` gives the Ctrl chord of a character key ('@'..'_' & 31, space a space,
    otherwise none).
- `sdk/win32/user32/input.c`:
  - `key_character` types the control and keypad characters at key down. The character is stored for
    TranslateMessage of that WM_KEYDOWN/WM_SYSKEYDOWN, and Alt makes it WM_SYSCHAR.
  - The TEXT that follows such a key is ignored (`key_typed`).
  - A paired printable key with Ctrl and without AltGr types the Ctrl character, or nothing.
  - A TEXT of code 0 posts nothing; it never posts WM_DEADCHAR 0.
  - A key with monotonic time 0 gets the tick time for both the WM_KEYDOWN and its characters.
  - `text_push` drops the oldest pending entry when the buffer is full.
  - A TEXT pairs with its key only between the press and the release. The kernel queues KEY, TEXT, KEY up. A
    character after the release is a character alone and is posted at once. Before, it waited for a
    TranslateMessage that had already run, so a Win16 operator script lost the text typed after a Tab or
    Backspace.
- `sdk/win32/user32/messages.c` TranslateMessage:
  - It matches hwnd, time and the scan code with the extended bit (lParam bits 16-24).
  - It moves only the adjacent characters of its own key.
  - It drops the stale entries recorded before them.
- `sdk/win32/user32/layout.c` ToUnicode/ToAscii use the same helpers: Ctrl+Backspace 0x7F, Ctrl+Enter
  '\n', Ctrl+Tab and Ctrl+keypad none, Ctrl+Space ' ', and Ctrl+Break 0x03.
- `apps/desktop/input.c` keeps the kernel's control character for Backspace, Tab and Enter instead of 0. All
  native consumers already take text >= 32 only: libdeskui ignores non-source-2 TEXT, and NetSurf, the
  DOS-box property fields and the demo filter the codes.

Unchanged:

- The DOS window: `dosvm.c` ignores TEXT, and its BIOS translation (`dosvm_kbd.c`) already returns 0E08,
  0F09, 1C0D, 011B, 0E7F, 1C0A and Ctrl+letter.
- The desktop's Win32 console (`win32_console_impl.h`), which already sets uChar 08, 09, 0D and 1B and
  Ctrl+letter.
- libdeskui, which edits from KEY events.

## Tests (host)

| Test | Covers |
|---|---|
| `tests/host/win32/user32/bksp_test.inc` (in `test_production_user32`) | The real USER32 over the fixture kernel queues, in three transport shapes per key: kernel TEXT, TEXT 0 and no TEXT. Covered: a plain edit (Backspace, a selection, autorepeat); a subclassed edit (exactly one WM_CHAR 8 and no WM_DEADCHAR); Tab, Shift+Tab, Ctrl+Tab, Enter, keypad Enter, Ctrl+Enter, Esc, Shift+Esc, Ctrl+Backspace and Ctrl+Break; Ctrl+A..Z, Ctrl+[, Ctrl+1, Ctrl+Space, Ctrl+Shift+6/- (US); Ctrl+A, Ctrl+è and AltGr+è (Italian); Ctrl+C copies; Alt+Backspace WM_SYSCHAR 8; the keypad with NumLock on and off, and Ctrl+keypad; typing after 80 untranslated keys; the StarCraft-shaped CD-key DialogBox (name, two ES_NUMBER subclassed key edits, Tab, Backspace on an empty field, Enter = OK) through IsDialogMessage; RichEdit 2.0. |
| `tests/host/desktop/v3_test.c` `bksp_text_routing` | The production desktop input path for a Win32 window with the Italian layout: Backspace, Tab and Enter reach it as 8, 9 and 13, and letters get the layout's character. |
| `tests/host/desktop/deskui_test.c` | The native toolkit edit erases one character per Backspace with the kernel's control TEXT forwarded again, and ignores TEXT 9 and 7F. |
| `tests/host/win16/test_apps.py` `test_backspace_in_edit` (`apps/bksp16.c`) | A Win16 program's EDIT under IsDialogMessage/TranslateMessage on the production Win16 host and USER: "abxy", Backspace in the three shapes, "c", Enter gives "ac". |
| `tests/host/dosvm_video_test.inc` | DOS window BIOS keys: Ctrl+Backspace 0E7F, Ctrl+[ 1A1B, Ctrl+\ 2B1C, Ctrl+] 1B1D, Ctrl+- 0C1F, added to the existing 0E08/1C0D/011B/1C0A checks. |

These tests fail on the previous source, which confirms the cause. The USER32 fixture with the HEAD USER32
reports `fx-bksp TEXT 0: "abc", expected "ac"`. The desktop test with the HEAD `input.c` reports
`TEXT 0 = 0, expected 8`.

## Remaining

- Type-ahead focus: USER32 addresses a key to the focus when the event is pumped. Windows uses the focus when
  the message is retrieved. Keys typed faster than a program handles a Tab still go to the old field; the
  dialog test paces its input on HCBT_SETFOCUS for that reason. Changing this touches the queue model and is
  left to the lead.
- VK_DECIMAL types '.' in every layout. The CiukiOS layout tables carry no keypad data. Windows layouts such
  as German give ','.
