# Keyboard layout implementation evidence

Research completed before implementation:

- The owner's Windows 98 Resource Kit, Appendix A, `wrkappa_4.htm`,
  “Using Alternate Keyboards”, describes the Language list, Add, Set as
  Default, the selectable switching chord and taskbar selection. The book
  also distinguishes Windows NLS layouts from the MS-DOS keyboard setting
  (`wrkappa_3.htm`). The private extracted book is not redistributed.
- [Microsoft keyboard layout catalog](https://learn.microsoft.com/en-us/globalization/windows-keyboard-layouts)
  identifies the requested layouts, KLIDs and KBD*.DLL names.
- Each additional table is transcribed as numeric character facts from its
  Microsoft published keyboard diagram; individual source URLs are retained
  in `tests/host/desktop/layout_sources.json`. All eight Shift/Caps/AltGr
  combinations and the listed dead-key outputs are retained.
- [Microsoft keyboard input overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input)
  defines layout activation, language notifications and dead-character messages.
- [ToUnicodeEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-tounicodeex)
  defines negative dead-key returns, spacing accents, UTF-16 output and state.
- [ActivateKeyboardLayout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-activatekeyboardlayout)
  defines previous-layout return, next/previous selection and zero-extended
  language identifiers.
- [GetKeyboardLayout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeyboardlayout)
  makes the thread identifier meaningful. USER keeps an optional layout
  override per thread; KLF_SETFORPROCESS updates the process default and clears
  overrides. A desktop layout change clears overrides and composition state.
  Physical TEXT events are translated using the receiving thread's layout;
  explicitly injected Unicode text retains its supplied value.
- [Wine X11 keyboard driver](https://github.com/wine-mirror/wine/blob/master/dlls/winex11.drv/keyboard.c),
  `main_key_vkey_azerty` (LGPL-2.1-or-later), documents the AZERTY
  scan/VK assignment, including M and the displaced punctuation keys.
  USER uses that assignment for French/Belgian input so scan-to-VK and
  reverse lookup do not alias M with the comma key. Character/dead-key
  data still come exclusively from the Microsoft diagrams.

Repository comparison: the shared desktop/native translator has two layouts
and circumflex-only composition; shell switching and USER HKLs assume a
two-layout toggle. Settings have no installed list or separate default.

Implementation decision: use the documented Microsoft character facts directly,
without importing executable code, XKB dependencies or proprietary DLLs. Keep
the existing US/Italian tables and the documented Italian circumflex extension.
Append layout IDs so persisted settings retain their meaning. Store installed
layouts, default, switch choice and indicator in the existing per-user settings.
Extend the existing desktop input snapshot for live client updates.

Historical qualification is outstanding: Microsoft's catalog explicitly says
its diagrams were generated with current Windows. These data establish a
documented source table, but do not establish byte-for-byte Windows 98 parity.
In particular newer symbols (for example capital sharp S) require comparison
with an authorized Windows 98 reference before IN-3 can be called fully done.
Do not silently label current Windows data as Windows 98 data.

DOS VMs continue receiving their original scan-code input. Desktop character
translation is not a KEYB implementation, and selecting a desktop layout does
not install a DOS KEYB table. A DOS program sees the VM's existing BIOS/DOS
keyboard behavior; it does not inherit these desktop dead keys or AltGr tables.
