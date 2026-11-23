# Keyboard, language and mouse preferences (G12)

The Windows 98 reference is the owner's Resource Kit, chapter 23,
`wrkc23_2.htm` (Keyboard and Mouse), appendix A `wrkappa_3.htm`
(alternate keyboards), and appendix H `wrkapph_3.htm` (pointer size, colour,
speed, trails and schemes). The extracted book is read-only and is not copied.

Primary online references consulted before implementation:

- [Microsoft SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa):
  repeat delay 0..3 means approximately 250..1000 ms; speed 0..31 means
  approximately 2.5..30 Hz. Button swap changes logical button meaning;
  wheel lines may be zero or WHEEL_PAGESCROLL. SPIF_UPDATEINIFILE requests
  persistence; SPIF_SENDCHANGE requests WM_SETTINGCHANGE.
- [Microsoft keyboard input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input):
  a dead character waits for the following character, combines when possible,
  otherwise emits both; space emits the spacing accent. State belongs to the
  input context and is discarded on focus/layout reset.
- [Microsoft cursors](https://learn.microsoft.com/en-us/windows/win32/menurc/about-cursors):
  schemes replace system cursors; application custom cursors remain theirs.
- [IBM PS/2 controller reference](https://www.ardent-tool.com/docs/pdf/ibm_hitrc07.pdf)
  and [Linux atkbd](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/keyboard/atkbd.c):
  device commands use the existing serialized ACK/RESEND transaction, outside
  IRQ exclusion. Typematic is F3 followed by delay/rate, LEDs ED followed by
  Scroll/Num/Caps bits. Never interpret command replies as keystrokes.

Repository comparison: desktop.cfg currently has layout, speed and double
click time only; USB repeats use constants; PS/2 has a bounded command engine
but no preference commands. USER keeps SPI settings in each process.

Implementation contract: extend the existing desktop preferences, retaining
unknown keys and existing defaults. Apply the same PS/2 rate quantization to
USB repeats. SPI speed is linear in frequency between approximately 2.5 and
30 Hz; enumerate the PS/2 periods and select the closest period (400 ms at
speed 0, 33 ms at speed 31). Simply reversing the F3 code would be markedly
nonlinear at intermediate settings. A runtime input devctl is confined to the input-grant owner.
LED state is shared between PS/2 and USB lock transitions. Missing hardware
does not prevent saving preferences; errors are returned without a panic.
Left Alt+Shift switches US/Italian once per chord and updates the tray;
right Alt continues to mean AltGr. Pointer variants are deterministic
transformations of the existing fx-13 rasters, never new artwork. Trail
footprints must be restored by normal scene damage, including scheme changes.

The Italian composition extension uses Shift+the circumflex key as a dead
circumflex; existing accented vowels and AltGr remain available. This is an
explicit G12 extension, rather than a claim that every Italian Windows layout
has an identical dead-key table. Animated cursor import and additional
language layouts are inventory gaps outside the enumerated G12 deliverables.

## Implementation and verification boundary

Desktop protocol operations 83/84 carry a setting request and a bounded
snapshot for both native v2 and Win32 v3 clients. Only the input-grant owner
programs hardware through devctl 0x4905. No syscall number is added. The
desktop owns the current session values, while a separate saved-value mask
keeps SPIF_UPDATEINIFILE=0 changes out of unrelated file saves. Requested
profile writes use the existing durable desktop.cfg writer; its asynchronous
completion is not a synchronous durability acknowledgement to the SPI caller.

G12 bridges keyboard speed/delay, mouse swap/trails/wheel/speed/double-click
time and caret blink. Other SPI groups retain their existing implementations
and belong to their respective feature directives. WM_SETTINGCHANGE is
forwarded on requested changes, and layout snapshots issue
WM_INPUTLANGCHANGE to running Win32 top-level windows.

The existing hardware defaults remain untouched by an ordinary input read;
an explicit policy request initializes F3/ED. Lock transitions schedule LED
programming in the consuming thread, allowing the IRQ worker to deliver ACKs.
A failed device transaction uses the existing quarantine path, since a failed
parameter ACK leaves the keyboard's command state uncertain. USB policy still
accepts the requested values. No reset, panic or unbounded retry is added.

Window-model rows 28 and 29 cover pointer mode changes, trail insertion and
expiry, language switching, global v3 settings, volatile/durable snapshots,
native UTF-8 composition, widget/Run/rename caret blink and wheel lines/page scrolling. The
PS/2 tests check every speed against the documented tolerance, exact F3/ED
bytes, lock repeats, malformed records and a bounded failed transaction.
The USB controller model checks configurable timing on UHCI/OHCI, root/hub.
Control Panel tests cover save/merge/apply and the double-click test. USER
tests cover the input SPI protocol and ToAsciiEx dead-key results.

These are host results. Physical PS/2/USB devices and real desktop operation
remain unqualified; the lead owns that evidence. Leak detection stays enabled
in scripts that enable it: their assertion-complete runs cannot exit cleanly
in the current ptrace-restricted sandbox because LeakSanitizer requires ptrace.

## fx-layouts extension

The append-only catalog now contains 19 layouts (the original US/Italian and
17 additional European/American layouts, including US-International). The
source table snapshot records all Shift/Caps/AltGr states and the explicit
composition pairs from Microsoft's published diagrams. See
[fx-layouts evidence](../validation/fx-layouts.md) for source links and the
outstanding Windows 98 historical qualification.

The Keyboard page has an installed-language list. Add installs the chosen
layout; Properties replaces the selected entry with the layout choice; Remove
keeps at least one entry; Set as Default also activates that entry. Selection
of a list row alone does not change the active layout. The saved default is
used at session startup and user switches. Older files with only `keyboard=`
use that layout as their default.

`keyboard_mask` identifies installed catalog entries, `keyboard_default` is
the default index, `layout_switch` is 0=None, 1=Left Alt+Shift, 2=Ctrl+Shift,
and `language_indicator` independently controls the tray icon. All use the
existing per-user profile settings file and durable writer. A hotkey cycles
installed entries once per chord, in either modifier order; AltGr does not
trigger switching. The tray is hidden for a single installed entry.

The existing input snapshot now carries 14 values: the original 11 followed
by installed mask, default index and indicator flag. Native and Win32 clients
receive the active index through that session snapshot. USER reports distinct
opaque HKLs, separately retains the Microsoft KLID (including `00020409`),
and emits WM_INPUTLANGCHANGE for activation/snapshot changes. ToUnicode and
ToUnicodeEx share composition state with ToAscii/ToAsciiEx. Focus/layout reset
clears a pending accent. The established Italian circumflex extension remains.

These desktop layouts do not install a DOS KEYB table. DOS VMs retain their
scan-code/BIOS/DOS behavior; a DOS program does not inherit the desktop's
AltGr/dead-key translator.

## Layout chords during mouse drags (integ12-glue1)

[Microsoft IDropTarget::DragEnter](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nf-oleidl-idroptarget-dragenter)
specifies Ctrl+Shift as the link effect and Ctrl as copy, using the current
modifier state. The owner's Windows 98 Resource Kit, Appendix A,
`wrkappa_4.htm`, “Using Alternate Keyboards”, makes the language-switch
chord a user choice. Microsoft's Windows 98
[Intl.txt / KB189136](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/189/136.HTM)
documents Left Alt+Shift for switching keyboards (the link is an archive of
Microsoft's original text).

Repository comparison: first-parent merge bisection identifies `bda306f4a`
(fx-dnd2) as the first G19 failure after passing merge `b285c1ab2`.
Its `dnd_keys()` clears every right-drag modifier, preventing Link feedback.
Independently, the layout handler runs before shell drag-effect updates and
can activate the selected chord while a mouse button is held.
Decision: retain Left Alt+Shift as the default and Ctrl+Shift as an explicit
choice. During a mouse gesture or an active shell drag (including its drop
menu), track and latch the chord without changing layout. Continue routing
modifier events to the shell so drop feedback sees every change. Releasing
a suppressed chord must not defer a language switch until after the drag.
This priority is the directive's compatibility policy; the cited API defines
the drop modifiers, rather than documenting shell hotkey arbitration itself.
Both drag buttons therefore forward their current modifiers. On right-button
release, shell-owned destinations still select their unmodified menu default;
Files retains its target-negotiated effect and allowed choices, without a
desktop-volume guess. The earlier host expectation that a right drag sends
zero modifiers to Files is superseded by the current modifier contract.

## fx-bksp: control characters (2026-11-23)

Windows makes the character of a key in TranslateMessage from the virtual
key and the modifier state; Backspace, Tab, Enter and Esc have characters
in every layout (the CONTROL column of the layout's virtual-key table).
USER32 now types the characters of the keys no CiukiOS layout table holds
(Backspace 08 / Ctrl 7F, Tab 09 / Ctrl none, Enter and keypad Enter 0D /
Ctrl 0A, Esc 1B, Ctrl+Break 03, the keypad digits and operators) when the
key goes down, for TranslateMessage of that WM_KEYDOWN, and ignores the TEXT
the transport sends for that key. A Ctrl chord without Alt types, at its key
down, the character of its virtual key (in the active layout) in the US
table, as Wine's kbd_tables_vkey_to_wchar does: Ctrl+A..Z 01..1A with or
without Shift; Ctrl (modification 2) VK_OEM_4/6/5/102 1B/1D/1C/1C, Backspace
7F, Enter 0A, Space 20, Esc 1B, Ctrl+Break 03; Shift+Ctrl (modification 3)
only '2' 00, '6' 1E and VK_OEM_MINUS 1F. So the Italian ù key gives 1C and
the Italian \ key nothing. AltGr keeps the layout's character. A keypad
character meets a pending dead key like any character. ToUnicode/ToAscii
give the same results. TranslateMessage pairs characters with their key down
by a sequence number (round 2): a filtered retrieval or two identical key
downs of one millisecond never take another key's character. The desktop's layout pass keeps the
kernel's control character for these keys instead of replacing it with 0.
Source links, the cause and the tests are in
[fx-bksp evidence](../validation/fx-bksp.md).
