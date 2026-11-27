# fx-modkeys: modifier state and text commands

## Sources and implementation decision

- Microsoft [GetKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeystate)
  describes input state maintained as the thread reads keyboard messages.
  [GetAsyncKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getasynckeystate)
  reports whether a key is currently down. Opening a dialog is not a key release.
- Microsoft [keyboard input](https://learn.microsoft.com/en-us/windows/win32/learnwin32/keyboard-input)
  distinguishes shortcuts from text: Ctrl+A translates to a control character;
  printable text handlers must not insert the chord's letter.
  [TranslateMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-translatemessage)
  posts characters for translated keys; an accelerator consumed as a command
  must not also be translated.
- Microsoft [edit control text operations](https://learn.microsoft.com/en-us/windows/win32/controls/edit-controls-text-operations)
  specifies selection, clipboard and undo operations for edit controls.
- Microsoft [STICKYKEYS](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-stickykeys)
  describes latched and locked modifiers. Focus inheritance must therefore
  include the accessibility engine's effective state when no physical key
  is down, including a handoff from the shell with no client focused.
- Windows 98 Resource Kit, Appendix G, `wrkappg_1.htm`, read from the owner's
  read-only extracted book: Ctrl+A/C/X/V/Z are Select All/Copy/Cut/Paste/Undo.

The toolkit currently calls its full input reset when opening both ordinary
and nested dialogs. Split pointer cancellation from keyboard reset: dialogs
and focus changes cancel pointer interaction, while RESYNC and explicit
release still reset the keyboard. Audit the desktop focus handoff, native
owned windows and tools, NetSurf chrome/content, and USER32 separately.
NetSurf content already maps Ctrl keys to editing commands, but its surface
also forwards the hardware's printable TEXT for those keys. Suppress this
duplicate text for Ctrl and left Alt, preserving AltGr and committed text
(source 2). Keep fx-dlcancel's character-owner check for unmodified commands;
remove only its modifier restoration once the toolkit retains state.

Verification and feeder-audit results are recorded in
`build/codex/modkeys-report.md`.

## Feeder audit

- `dialog.c` ordinary opening/rebuilding and nested `push` now cancel pointer
  capture, drag, repeats, menus and tips without clearing the key table.
  `du_window_focus` does the same. Explicit release and `CIUKI_INPUT_RESYNC`
  retain their full reset semantics.
- `libdeskui/client.c` main windows and owned tools use `du_window_focus`;
  owned dialogs cancel only pointer state on deactivation. Closed windows,
  tool destruction, process/session teardown and transport loss keep the
  full release. Stacked dialog input still enters the active view before
  dispatching the same keyboard events to the shared UI.
- Scheduled Tasks' wizard/property page rebuild also used an explicit full
  release; it now cancels pointer state. Control Panel's existing rebuild
  code explicitly saves and restores its held keys and remains correct.
- `desktop/input.c` still balances the old window's pressed keys. It copies
  held modifiers to the new input consumer as repeat edges before activation,
  so the next chord keeps its modifiers. This uses the existing input record,
  preserves side distinctions and does not arm a lone-Alt toolkit menu.
  Ctrl/Shift held on the shell are recovered from the accessibility engine's
  emitted state (latched/locked keys included), effective shell state and
  physical side tracking. Shell-held Alt remains under the shell's existing
  shortcut policy until it has been routed to a client.
- The PS/2, USB and firmware paths in `i8042.c` queue TEXT after a make even
  under Ctrl. `grants.c:desktop_input_event` retains sequence, source and
  generation. Source 2 also names firmware, so source alone cannot identify
  a numeric-Alt/Unicode commit. `ciuki_input_committed` requires the absence
  of hardware sequence and generation. Toolkit, desktop layout, NetSurf and
  USER32 now make the same distinction. Acceptance keyboard injection has
  source 0 and remains key-derived.
- NetSurf forwards modifier edges to the content surface even when chrome
  consumes them, so switching from address/dialog input to the page does not
  require another physical make. Pointer-capture cancellation no longer
  resets keyboard state. Chrome's explicit RESYNC still resets its keyboard.
  Its character-owner rule remains necessary for Space and unmodified access
  keys that open/close dialogs; only modifier restoration was redundant.
- USER32 already translates Ctrl keys to control characters, associates TEXT
  with its key, and distinguishes asynchronous state from retrieved queue
  state. Same-application deactivation previously called its full reset;
  it now cancels pointer interaction while retaining keyboard state. EDIT
  now handles Ctrl+A's SOH as Select All, alongside C/X/V/Z.

No ABI records, public SDK headers, kernel memory limits or panic paths change.

## Host evidence

The new toolkit, owned-window/StickyKeys, Scheduled Tasks, USER32 and real
NetSurf page/address regressions fail on their original paths and pass with
the fixes. The final NetSurf surface/amendment/download set passes all 16
tests. The toolkit suite passes 48/50; both failures reproduce on baseline.
The broader desktop suite remains red; selected pointer, replay, owned-dialog
and caption-close failures also reproduce on baseline. Exact commands,
results, limitations and required external LeakSanitizer/H1 reruns are in
`build/codex/modkeys-report.md`. No QEMU or canonical image build was run.
