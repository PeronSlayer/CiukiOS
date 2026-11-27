# Accessibility (G25)

Directive `docs/directives/g17-g32-os-gaps-batches-4-5.md`, item G25; inventory rows AC-1 to AC-8,
KB-17, WM-21, CP-1 of `docs/design/os-feature-inventory.md`. Written 2026-10-24, before the code.

## Reference behaviour

Primary sources (read for this item):

- *Microsoft Windows 98 Resource Kit*, appendix H, "Configuring Accessibility Features Using Control
  Panel" (`wrkapph_3.htm`), "Configuring … with the Accessibility Wizard" (`wrkapph_4.htm`), "Using the
  Accessibility Features" (`wrkapph_5.htm`: hot keys, status indicator, time-out, Magnifier); appendix G,
  "Accessibility Shortcuts" (`wrkappg_3.htm`). Extracted at `build/rskt/`, never redistributed.
- Microsoft Learn, structures that Windows itself uses for these features, with the flag values and ranges:
  [STICKYKEYS](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-stickykeys),
  [FILTERKEYS](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-filterkeys),
  [TOGGLEKEYS](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-togglekeys),
  [MOUSEKEYS](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mousekeys),
  [SOUNDSENTRY](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-soundsentrya),
  [HIGHCONTRAST](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-highcontrasta),
  [ACCESSTIMEOUT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-accesstimeout),
  [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa).

What Windows 98 does, as the sources state it:

| Feature | Behaviour |
| --- | --- |
| StickyKeys | One tap latches a modifier (Shift, Ctrl, Alt) until the next non-modifier key or mouse click; two taps lock it until a third tap. Two keys pressed together switch it off (option). Tones: low-high beep for a latch, one high beep for a lock. Hot key: Shift five times. |
| FilterKeys | SlowKeys (a key must be held for an acceptance delay), RepeatKeys (delay and rate of repetition, or no repetition), BounceKeys (a repeated press of the same key within a time is ignored). "Beep when a key is pressed or accepted". Hot key: right Shift held eight seconds; three warning beeps at four seconds, a siren at eight; at twelve seconds the first emergency setting (no repeat, no acceptance delay, repeated keystrokes ignored), at sixteen the second (no repeat, two-second acceptance delay). |
| ToggleKeys | High tone when Caps, Num or Scroll Lock turns on, low tone when it turns off. Hot key: Num Lock held (the Resource Kit table says five seconds, its procedure text and Microsoft Learn say eight). |
| MouseKeys | The numeric keypad moves the pointer: 8 keys around 5; 5 clicks, + double-clicks, Ins starts a drag, Del releases; / - * select the left, right or both buttons (both = middle button); Ctrl jumps, Shift moves one pixel; Num Lock toggles the keypad back. SlowKeys applies to these keys. Hot key: left Alt + left Shift + Num Lock. |
| SoundSentry, ShowSounds | A visual cue (title bar, window or display flash) whenever the computer makes a sound; ShowSounds is a global flag asking programs for captions. |
| High Contrast | A global flag plus a colour scheme; 12 selections in the Resource Kit. Hot key: left Alt + left Shift + Print Screen. |
| Hot keys | Each plays a rising siren for on and a falling one for off, and shows a confirmation dialog that the user can cancel. |
| Status indicator | An icon in the taskbar (or free-floating) showing which features are on, the latched Shift/Ctrl/Alt rectangles, the mouse buttons (shaded selected, filled held) and a stopwatch for FilterKeys. |
| Time-out | After the idle time (5 to 30 minutes) the features are switched off (FilterKeys, MouseKeys, ToggleKeys, StickyKeys and high contrast), optionally with a falling siren. |
| Magnifier | Up to nine times; follows the mouse, the keyboard focus and the text-editing focus; invert colours; High Contrast; the magnified area is a display only; keys: Windows+Up/Down level, Windows+Page Up invert, Windows+Page Down mouse tracking. |
| Mouse pointers | Schemes with large and inverted pointers (Mouse > Pointers). |

## CiukiOS design

### fx-shell-gaps5 A: program sound notifications (2026-10-29)

Research: the owner's Windows 98 Resource Kit, appendix H, `wrkapph_3.htm`,
"Features for Replacing Sounds with Visual Cues" (lines 414–454 of the local
extraction), distinguishes SoundSentry's undifferentiated visual cue from
ShowSounds' request for application captions. Microsoft's
[SOUNDSENTRY record](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-soundsentrya)
documents title/window/display effects, full-screen text border/display effects,
and display-only graphics effects. It explicitly limits Windows 95/98's automatic
trigger to the internal speaker and describes the windowed target as the active
window. The directive explicitly chooses the source window instead. Covering
native PCM, PlaySound, MessageBeep,
DirectSound starts and waveOut opens is the directive's deliberate extension.
[Supporting ShowSounds](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/dnacc/supporting-showsounds-in-your-applications)
requires application-specific captions: the shell can identify a sound source,
but cannot transcribe arbitrary audio. The existing process-local SPI flag is
preserved; global SPI persistence remains a separate gap.

The successful transitions are checked against Microsoft's
[PlaySound](https://learn.microsoft.com/en-us/previous-versions/dd743680(v=vs.85)),
[waveOutOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutopen),
[IDirectSoundBuffer::Play](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mt708933(v=vs.85))
and [MessageBeep](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebeep)
contracts: format queries, stops, and failed calls do not announce a new sound;
MessageBeep remains asynchronous. A successful waveOut open is an explicit
directive trigger even before data is written.

Implementation decision: a 16-record mixer notification queue, with process/window
identity, a 32-entry recent-source coalescing cache and a 250 ms interval. Matching
pending records merge kind bits and saturating counts; overflow replaces the
oldest queued source. Draining the queue does not reset the coalescing interval. Native
PCM is observed at the mixer; WinMM/DirectSound also report their successful
API transitions. The kernel supplies the process identity. The desktop alone
may relay an authenticated MessageBeep window and consume the queue. Unknown
or closed windows never cause a different application's caption to flash.
The shell paints the source title/window or display and offers an honest
generic ShowSounds indication. Native streams without an explicit window hint
resolve a window only within the writer PID; Win32 APIs capture the calling
thread's active HWND (DirectSound retains its cooperative-level HWND). USER
lookup happens before the audio lock, avoiding the reverse of USER-to-audio
focus calls. Desktop-owned sounds keep their named captions.

Full-screen DOS is handled by the physical VGA owner, never by the audio
worker touching registers. A separate persisted None/Border/Display setting
selects the effect; graphics uses Display for a requested border, since
overscan is not generally visible there. Register operations preserve indexes,
restore before capture/mode change/return, and do not modify guest video RAM.
The [IBM VGA/XGA Technical Reference, VGA Function](https://bitsavers.org/pdf/ibm/pc/cards/IBM_VGA_XGA_Technical_Reference_Manual_May92.pdf)
defines sequencer clocking-mode bit 5 (screen off, sync maintained) and
attribute overscan register 0x11. The existing VGA transport uses the same
sequencer blanking mechanism. Visibility of overscan and panel/VBE blanking
still requires lead-owned hardware validation.

### fx-hicontrast research and implementation boundary

The Windows 98 Resource Kit, appendix H (`wrkapph_3.htm`, “Features Available
Through Control Panel” and “High-Contrast Mode”), specifies 27 custom schemes
and 12 high-contrast selections, but supplies neither their RGB tables nor a
complete catalogue of names. The extracted book and the Resource Kit media
were checked; they are not evidence for inventing historical RGB values.
Round 2 replaces the four Windows 10-derived palettes with the published
ReactOS classic tables and all twelve normal/large/extra large selections.
The 33-entry Appearance catalogue, retained source records/licences, WinPaletter
font/metric records and precise historical qualification limits are documented
in [Classic Appearance scheme data](classic-appearance-schemes.md). The two
CiukiOS desktop skins and approved portrait are unchanged.

Microsoft's [HIGHCONTRASTA contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-highcontrasta)
defines the on flag, default scheme name and left Alt+left Shift+Print Screen
shortcut. [High contrast parameter](https://learn.microsoft.com/en-us/windows/win32/winauto/high-contrast-parameter)
requires programs to requery the flag and use GetSysColor when colours change.
[WM_SYSCOLORCHANGE](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-syscolorchange)
is delivered to top-level windows, which forward it to their controls.
[WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange)
identifies the SPI action in wParam; the palette query uses the
[GetSysColor indices and COLORREF result](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsyscolor).
These API contracts supplement the historical Resource Kit; they do not
establish Windows 98 palette values.

The implementation shares the native palette data with USER, gives High
Contrast precedence over a saved Appearance colour record, and sends an
unsolicited desktop snapshot on theme changes. That snapshot wakes idle
programs and carries the flags and scheme directly, including changes made
by the hotkey before the settings file is saved. USER posts WM_SYSCOLORCHANGE
and WM_SETTINGCHANGE (SPI_SETHIGHCONTRAST) to its top-level windows after
updating the effective colours. The existing settings-file read supplies the
initial state. No kernel or public SDK ABI extension is required.

### Where it lives

- **`apps/desktop/access.c`, `access.h`** — the engine: pure, integer, no I/O. One raw input event or one clock tick in;
  events to deliver, tones, state changes to persist, a confirmation to ask and the indicator state out.
  Tested alone (`tests/host/desktop/access_test.c`, 15 groups).
- **`apps/desktop/access_desktop.c`** — the desktop glue: `desk_input` hands every event to the filters first
  (`desk_access_filter`, weak: programs that link `input.c` without it see the raw stream); the filter delivers what
  remains through `desk_input_unfiltered`. It owns the tray indicator, the confirmation window, SoundSentry/ShowSounds,
  high contrast re-theming, the pointer scheme reload and the Magnifier state.
- **`desktop.c`** calls `desk_access_tick` every service turn and adds `desk_access_wake` to the loop's deadlines
  (pause reason `access`), so SlowKeys, the hot-key holds, MouseKeys and the time-out wake the loop exactly when due.
- **`settings.c`** stores everything as `access_*` lines of `desktop.cfg`; `access.h` keeps the record and the
  parser inputs header-only so Setup, which links `settings.c`, needs no engine.
- **`apps/control/access.inc`** — the Accessibility Options applet (Control Panel, Input category).
- **`sdk/win32/user32/system.c`** — the SPI records and `SM_SHOWSOUNDS`.
- **`theme.c`, `high_contrast.h`** — twelve classic High Contrast selections. They are also Appearance schemes, while the two base skins remain separate.
- **`compositor.c`**, **`assets/cursors`** — pointer schemes, overlay boxes and the Magnifier panel.

The records are the Win32 structures' flag words (`SKF_*`, `FKF_*`, `TKF_*`, `MKF_*`, `SSF_*`, `HCF_*`, `ATF_*`), so
`SystemParametersInfo` is a field copy and the Control Panel, the desktop and the Win32 layer agree on meaning.

### Event path

```
kernel input -> desk_drain_input -> desk_input
   -> desk_access_filter: hot keys -> FilterKeys -> MouseKeys -> ToggleKeys -> StickyKeys
        -> desk_input_unfiltered (shell shortcuts, focus routing)
```

Hot keys see the raw stream first so they work with FilterKeys on; MouseKeys keys go through FilterKeys (the
Resource Kit says SlowKeys applies to them); StickyKeys sees only what survived, so a latched modifier reaches
the program as a real Shift/Ctrl/Alt down, and text derives from it as it does from a real key
(`apps/libdeskui/widgets.c`: "text derives from KEY events plus Shift/Caps"). MouseKeys emits motion and button events
with source `DESK_ACCESS_SOURCE`, which skips the Control Panel pointer-speed scaling (a step is an exact pixel).

### Exact behaviour implemented

StickyKeys (Shift, Ctrl and Alt as in the Resource Kit; the Windows keys pass through so the Start menu still opens on their release): a latch emits the modifier's key-down once; the physical release is swallowed; the next non-modifier
key-down passes and then the latched modifiers are released; a mouse-button release also releases them. A second tap locks
(when "press twice to lock" is on), a third unlocks. A combination ends with a modifier release; if
`SKF_TWOKEYSOFF` the feature switches off then and every held modifier is released. Five Shift presses (either Shift,
consecutive: any other key press resets the count) switch it; the fifth press is consumed. Tones only with
`SKF_AUDIBLEFEEDBACK`.

FilterKeys: with a non-zero bounce time, BounceKeys alone (a press within the time after that key's release is ignored,
with its repeats and release); otherwise SlowKeys when the acceptance delay is non-zero (the press is held back and
delivered by the tick when the key has been down long enough; a shorter press never happened), and RepeatKeys on the
hardware repeat events (value 2): dropped until the repeat delay, then at most one per repeat rate; `FKF_NOREPEAT`
(a CiukiOS flag, `0x1000`, not a Win32 bit) drops them all. Hardware typematic cannot be made faster than the
keyboard produces it; the filter only slows it. The emergency levels set bounce 500 ms plus `NOREPEAT`, then
acceptance 2 s plus `NOREPEAT`, as the Resource Kit describes, and are saved.

ToggleKeys: the desktop counts Caps, Num and Scroll Lock presses from "off" (there is no LED query; PS/2 LED
control is G12), so the tones follow the desktop's count.

MouseKeys: active when the feature is on and Num Lock matches `MKF_REPLACENUMBERS` (default: keypad moves the pointer
when Num Lock is off, the Microsoft Learn default). The Num Lock press of the hot key is consumed, so the lock state
is not disturbed. A direction key moves one pixel at once, nothing for 250 ms, then accelerates from max/10 (at least
8 px/s) to `iMaxSpeed` pixels per second over `iTimeToMaxSpeed`; diagonals are scaled by 181/256; with
`MKF_MODIFIERS` Ctrl multiplies by `iCtrlSpeed` and Shift gives 6 px/s (single pixels with a pause). The speed unit is
ours: Windows 98 documents "maximum speed" without a unit; pixels per second with a default of 80 gives a slow, precise
pointer, 360 crosses a 1024-pixel screen in three seconds, Ctrl x8 jumps.

High contrast: the flag and the scheme name are part of `desktop.cfg` (`access_contrast=<flags>,<scheme>`, written
right after `theme=`); the theme in force is `cfg_effective_theme()`: the scheme while on, otherwise `theme`. The
desktop, the Control Panel and every libdeskui program follow the file's first 4 KiB (`desk_settings_theme`), so all
re-theme within two seconds. Black (white on black, purple selection), White (black on white, black
selection), #1 (yellow on black, green selection), and #2 (green on black, blue selection) each have
normal, large and extra large selections. Source fonts and per-item dimensions use G23 at the saved
DPI; choosing a scheme retains global DPI and Effects. Disabling the flag restores saved Appearance.
The main text, menu, caption, selection, button and tooltip pairs exceed 4.5:1. The source White
palette's disabled green text on white is 1.372:1; purple links on black are 2.230:1. These historical
values are retained, not silently recoloured. All 29 colours and source metrics/fonts are checked by
`test_classic_schemes.py`; the native settings/Control Panel, Win32 query and notification paths have
separate host coverage.

Time-out: idle time is the last input of any kind (key, button, motion, wheel); at the deadline the five
features switch off, with a falling siren if `ATF_ONOFFFEEDBACK`. The changes are persisted (the features stay off).

Confirmation: a hot key that switches a feature **on** and has `*_CONFIRM` opens the message window "Do you want to use X?";
Yes keeps it, No, Esc or closing it switches it off again. (Windows 98's OK/Cancel/Settings becomes Yes/No plus a
sentence pointing at Control Panel; the shell's one question window already exists.)

Tones: synthesised (`access_tone_render`, sine with 2 ms fades; sirens 600 to 1800 Hz) by the sound worker through the
same mixer as the system sounds; they play whatever the sound scheme says (they are accessibility cues) but never over a
mute or a running DOS VM (`permitted()`).

SoundSentry and ShowSounds: the desktop's alert sounds (error, information, question, End Task, device
connect/disconnect, AutoPlay, Recycle Bin emptied, start-up, shut-down, ready) trigger a 250 ms inverted flash of the
active title bar, the active window or the whole screen (a shell overlay painted last, cut from screen copies like the
other overlays) and, with ShowSounds, a caption in the notification area. Window and menu feedback sounds are interface
clicks, not alerts, and do not flash. Program sounds now use the mixer notification path described above. Full-screen DOS
sounds use the VGA-owner effect; filtering its input remains a separate gap.

Status indicator: tray slot after the power icon, shown while StickyKeys, FilterKeys or MouseKeys is on (and
"Show status indicator on screen"): three key rectangles (filled latched, solid locked), a mouse with the selected
button shaded and the held one filled, a stopwatch. A click opens the applet; the right button the tray settings menu.

Pointer schemes (`access_general=...,<pointer>`): Ciuki Standard, Large, Inverted, Large Inverted. Large is the same
SVG drawings rasterised at the pre-fx-13 scale (1.0 instead of 0.7 around the hotspot, outline 0.8 of its drawn width; the arrow
grows from 13x19 to 18x26 opaque pixels), generated by `scripts/cursors/build_ciuki.py` into `cursors.h`
(`--check` reproduces it). Every presenter and the hardware pointer are limited to a 32x32 raster, so the scheme stops at
that size. Inverted swaps black and white inside the mask at run time. The set is the owner's Ciuki cursor set; no
other artwork is involved.

Magnifier (`access_magnifier=<on>,<level>,<tracking>,<invert>,<dock>,<percent>`): a panel across the full width at the top
(below the top bar) or bottom (above the taskbar), 10 to 50 % of the screen high, showing 1/level of the screen
around the tracked point at an integer level 1 to 9, nearest neighbour, optionally inverted, with the pointer
magnified too. It is not an active area. Tracking independently follows the pointer, the focused window (centre),
or the active text caret, choosing the most recently changed enabled source. Native edit/text-area controls, WordPad's document canvas and
Win32 USER carets publish bounded backing-surface rectangles through the authenticated desktop transport.
WordPad clips to its document viewport; USER clips to all ancestor clients and the root surface.
Focus loss clears the caret; hidden, minimized, closing, dead and unfocused clients cannot supply a target.
Blink and temporary paint suppression do not hide the logical text target. See `text-access.md`. The panel never covers the
pointer or its own source: it jumps to the other edge when the pointer (or the source) comes near it. It is a shell
overlay in `scene()`'s sense: the compositor paints it as the last pass after the software pointer
(`magnifier_compose`), and `desk_scene_reconcile` damages it when the source moves, when damage falls in the source or the
panel, or when the pointer shape changes. Screen copies and client fast paths never cross it
(`desk_access_overlay`). Windows+Up/Down change the level, Windows+Page Up inverts, Windows+Page Down toggles mouse
tracking (only while the Magnifier is on); Start > Programs > Accessories > Magnifier and the applet turn it on and off.

### Settings and the Control Panel

`access_sticky=<hex>`, `access_filter=<hex>,<wait>,<delay>,<repeat>,<bounce>`, `access_toggle=<hex>`,
`access_mouse=<hex>,<max>,<time>,<ctrl>`, `access_sentry=<hex>,<effect>`, `access_contrast=<hex>,<scheme>`,
`access_sentry_dos=<0|2|3>` (None/Border/Display), `access_timeout=<hex>,<seconds>`, `access_general=<showsounds>,<status>,<pointer>`, `access_magnifier=...`.
Invalid values are rejected line by line (counted by `cfg_parse`, the default stays), including the Win32 ranges
(MouseKeys 10..360 and 1000..5000 ms, filter times <= 20 s, time-out 1 to 60 minutes).

Defaults are the Windows defaults with the hot keys enabled: StickyKeys 0x1fe (510), FilterKeys 0x7e (126,
1000/1000/500/0), ToggleKeys 0x3e (62), MouseKeys 0x7e (126; modifiers on), high contrast 0x7e, 5-minute time-out
(off), status indicator on.

The applet has the Windows 98 tabs (Keyboard, Sound, Display, Mouse, General) and a Settings page with OK and Cancel for each
feature, built from the same toolkit controls. It saves on every change (live feedback, as Mouse and Sounds do),
Cancel restores what the page was opened with, and only the fields it changed are written (`ac_merge`), so a hot key
used meanwhile is not undone; it re-reads the file once a second and shows the desktop's state.

### Win32

`SystemParametersInfo` gets and sets STICKYKEYS, FILTERKEYS, TOGGLEKEYS, MOUSEKEYS, SOUNDSENTRY, HIGHCONTRAST and
ACCESSTIMEOUT with the Microsoft validation (cbSize and uiParam, the BounceKeys exclusion, 20 s, MouseKeys ranges, no
custom SoundSentry effect, reserved fields), and `GetSystemMetrics(SM_SHOWSOUNDS)` follows `SPI_SETSHOWSOUNDS`.
SHOWSOUNDS, SOUNDSENTRY and SERIALKEYS are system-wide (fx-bc-acc1, below).
fx-gaps-a also brokers STICKYKEYS, FILTERKEYS, TOGGLEKEYS, MOUSEKEYS and
ACCESSTIMEOUT as complete atomic records. Setters validate before publishing;
GETs read the shared desktop snapshot, and the input engine follows that policy.
SPIF_UPDATEINIFILE controls persistence; transient values do not overwrite the
saved preference. SPIF_SENDCHANGE publishes the matching SPI action to clients.
Extended values 22–34 require DESK_INPUT_ACCESS opt-in, preserving old snapshots.
For HIGHCONTRAST:
fx-hicontrast supplies the desktop flag/name and colours, with colour/setting
notifications through the desktop channel. ANSI and Unicode GET return a
system-owned scheme-name pointer, as the structure has no buffer-length field.
The legacy HIGHCONTRAST SET is still process-local; the next desktop snapshot
supersedes it.

### fx-bc-acc1: system-wide ShowSounds, SoundSentry and SerialKeys (AC-3, AC-6)

Windows 98 keeps one value of each SystemParametersInfo setting for every program; `SPIF_UPDATEINIFILE` also
stores it. CiukiOS carries these three records as desktop input keys 15..21 (`DESK_INPUT_SHOW_SOUNDS`,
`DESK_INPUT_SENTRY`, `DESK_INPUT_SENTRY_EFFECT`, `DESK_INPUT_SENTRY_DOS`, `DESK_INPUT_SERIAL`, `DESK_INPUT_SERIAL_PORT`,
`DESK_INPUT_SERIAL_BAUD`; `DESK_INPUT_VALUES` is 21). A SET reaches the desktop through `DESK_INPUT_SETTINGS`, which
updates `desktop.cfg` when flag 1 (`SPIF_UPDATEINIFILE`) is given and otherwise keeps it volatile; every Win32
process receives the snapshot, so `GetSystemMetrics(SM_SHOWSOUNDS)` and the GETs agree across programs and with the
Accessibility Options applet. SOUNDSENTRY maps `iWindowsEffect` to the window effect, `iFSTextEffect` (None, Border,
Display; `SSTF_CHARS` is refused) and `iFSGrafEffect` (Display) to the full-screen DOS effect; Microsoft documents
`lpszWindowsEffectDLL` and `iWindowsEffectOrdinal` as reserved, so a custom effect (`SSWF_CUSTOM`) is refused with
`ERROR_INVALID_PARAMETER`: Windows 98 offers no custom effect either. SERIALKEYS returns a system-owned
`lpszActivePort` ("COMn" while on), `lpszPort` NULL (reserved), the rate, and `iPortState` 2; SET accepts
`COM1`..`COM4`, the GIDEI rates, and refuses a non-NULL `lpszPort`. SERIALKEYSW converts the port name.

ShowSounds remains a request to programs (Microsoft, "Supporting ShowSounds"): a program captions its own sounds.
The desktop captions its alerts and identifies the source of program sounds; it cannot transcribe arbitrary audio.

### fx-bc-acc1: SerialKeys (AC-6)

Resource Kit appendix H ("Replacing the Mouse or Keyboard with Other Devices"): a communications aid sends coded
command strings through a serial port; they are treated as normal keyboard and mouse input. The protocol is Trace
R&D Center's GIDEI Draft 2.0 (1994, https://park.org/Guests/Trace/pavilion/gideido1.htm) as Microsoft KB 260739
("SerialKeys Advanced Usage and Troubleshooting") describes it for Windows 95/98.

- `apps/desktop/serialkeys.c` is the pure receiver: character mode types the key of each printable byte on the
  101-key US keyboard SerialKeys emulates (Shift added for shifted characters; CR LF is one Enter); `<esc>name.` is an
  implied press; the command form `<esc>,cmd,arg,...` (lower-cased, spaces ignored) has `combine` (up to five keys,
  released in reverse), `hold` (until the next key), `lock` and `rel`, the mouse commands `click`, `dblclick`
  (`but1`..`but5`, `left`, `right`), `moulock`, `mourel`, `move` (relative pixels), `goto` (absolute or an anchor),
  `anchor`/`mouanchor` (named a..z, or KB 260739's toggle), `mougo` (eight directions, speed 1..10 = 20 px/s per step,
  a CiukiOS unit) and `moustop`, `moureset`, and `baudrate` (300..19200). A new `<esc>` restarts a sequence; an unknown
  name or command beeps (KB: short beep) and the interface returns to character mode. A NUL is a status check
  answered with XON; three NULs reset to 300 baud and release everything.
- `serialkeys_desktop.c` owns `/dev/comN` (DTR, RTS and RTS/CTS handshaking, 8N1) while "Support SerialKey devices"
  is on; its descriptor is in the desktop poll set. Keys go through the whole input path (the other filters apply),
  pointer events are exact pixels (`DESK_ACCESS_SOURCE`). Like Windows NT, the port is busy for other programs.
- Settings: `access_serial=<flags>,<port 1..4>,<baud>` (default available, off, COM1, 300 baud). The General tab
  has the check box and "Settings for SerialKeys" (port and baud rate).

### fx-bc-acc1: the Accessibility Wizard and the Magnifier's High Contrast switch (AC-7)

The Resource Kit presents the Wizard as one place that shows the features with examples and adjusts them for vision,
hearing and mobility needs. The applet hosts it (General tab, "Accessibility Wizard...", and Start > Programs >
Accessories > Accessibility Wizard, `control --panel=accwiz`). Pages: Text Size (96, 120, 144 dpi), Display Settings
(change the font size to that DPI, the G23 Appearance DPI; Magnifier), Set Wizard Options (vision, hearing,
mobility, administrative), then only the chosen groups: Display Color Settings (default or a High Contrast scheme at
the chosen size, pointer scheme), SoundSentry/ShowSounds, Keyboard (StickyKeys, BounceKeys, ToggleKeys), Mouse
(MouseKeys, right/left-handed buttons), Automatic Time-out, and Finished. Each choice applies at once; Cancel restores
the accessibility record, the DPI and the mouse buttons the wizard found. Saving the settings to a `.acw` file for
another computer is not provided (the format is undocumented).

The Magnifier settings page has Windows 98's "Use High Contrast scheme" (Colors) switching the global flag.

### Screen-changing events (fx-15 window model)

Rows 31 to 34 of `docs/design/desktop-rendering-architecture.md`; every one is the test row `accessibility`
(`window_model_test.c` `row_access`, five presenters).

## Decisions for the lead

1. **Hot keys are on by default**, as in Windows. Five Shift presses (or Alt+Shift+Print Screen) in a windowed DOS
   program will open a dialog. Change `access_defaults` to switch them off.
2. **ToggleKeys hold time**: five seconds (the Resource Kit hot-key table and the inventory), not eight (Microsoft
   Learn and the Resource Kit's own procedure).
3. **MouseKeys speed unit** is pixels per second (above); Windows 98 does not define it.
4. **Historical qualification**: all 33 classic Appearance choices (including twelve High Contrast
   selections) have published tables and metric records. ReactOS/WinPaletter data is not an original
   Windows 98 registry export; exact edition-specific fidelity and the Resource Kit's unenumerated
   27 custom accessibility records remain unqualified. See `classic-appearance-schemes.md`.
5. **Pointer schemes** are offered in Accessibility Options > Display; the Mouse page (G12) should list the same four
   (`access_general` pointer index) when it lands.
6. **Hot-key confirmation** is Yes/No, not Windows 98's OK/Cancel/Settings.

## fx-gaps-a status and event clients

Accessibility Options > General selects an optional movable status window and
Small/Medium/Large sizes, persisted as `access_indicator=<floating>,<size>`.
The window paints the same live modifier/button state as the tray, creates without
taking keyboard focus, and follows size changes. Closing it returns to tray feedback.
`access_timeout_ms` preserves exact SPI timeout values alongside the older seconds key.
The legacy seconds line stays within its parser's range so its enable/feedback
flags also survive durations below one minute or above one hour. The following
millisecond line restores the exact DWORD value in both desktop.cfg and .acw.

USER WinEvents publish through authenticated desktop connections. Out-of-context
callbacks remain in their registering process and run from that thread's message
retrieval, in publication order. Process/thread filters, skip-own options and
unhook cancellation apply before callbacks. Local in-context callbacks remain
synchronous; cross-process DLL injection is outside this change. See
[fx-gaps-a validation](../validation/fx-gaps-a.md) for primary sources and host evidence.

The integrated review fixes use kernel-authenticated message sender_tid (offset
28, previously reserved) as well as sender_pid; publication payload TIDs must
match. Application callbacks suspend and restore all recursive USER lock levels.
IsWinEventHookInstalled conservatively returns true because other processes may
have listeners; Microsoft's contract permits false positives and forbids false
negatives. Floating status creation preserves activation notifications, held
input, menus and display/pointer leases, with no transient activation/restore.
See [fx-rfix-gaps validation](../validation/fx-rfix-gaps.md).

### fx-t23logs X1: WinEvents only while somebody listens (2026-11-22, lead decision)

Windows calls WinEvent hooks only when one is installed. Microsoft Learn,
NotifyWinEvent: "Microsoft Active Accessibility checks to see if any client
applications have set hook procedures for the event"; "If no hook procedures
are registered for the event, the performance penalty for calling this
function is minor." Wine 10.0 `dlls/win32u/hook.c` `NtUserNotifyWinEvent`
returns before its `start_hook_chain` server request when
`is_hooked(WH_WINEVENT)` is false; `is_hooked` reads the hook count the server
keeps in each queue's shared memory (`server/queue.c` `add_queue_hook_count`,
updated by `server/hook.c` `add_hook` before the hooking call returns) and
answers TRUE while that count cannot be read. Before, CiukiOS USER sent every
event to the desktop: on the trial machine (upd12n, boot 58) nobody had
subscribed and Half-Life's launcher still sent 83 `DESK_ACCESS_PUBLISH`
every 2 s while it created its Configure page.

- The desktop tells every minor-1 v3 connection whether any connection
  subscribes: `DESK_ACCESS_LISTENERS` (130, server to client, connection
  scope, `listening` 0/1; `apps/desktop/protocol.h`). The state follows HELLO
  and every change; a change made by `DESK_ACCESS_SUBSCRIBE` is queued to every
  connection before that request's RESULT, so `SetWinEventHook` and
  `UnhookWinEvent` return after it and it precedes any input or activation the
  desktop sends later. A subscriber's connection that ends (exit, crash, End
  Task) is a change too. A connection whose transport is full of control
  messages owes the state (`access_owed`) and receives the current one once
  it drains. Transitions are recorded once:
  `[desktop] access listeners=<0|1> pid=<subscriber> connections=<n>`.
- USER publishes nothing while the last state it heard is 0; this process's
  in-context hooks still run. A new or reconnected connection publishes until
  the desktop has told it (as Wine's `is_hooked` when the count is unknown).
- `IsWinEventHookInstalled` returns FALSE only when the desktop said 0 and
  this process has no hook: exactly when `NotifyWinEvent` reaches no hook
  ("guaranteed to never return a false negative", Microsoft Learn). As in
  Wine, the event number is not filtered (hooks are counted, not ranges).
- The state reaches another process at its next message retrieval or
  desktop request; an event that process raises before it has read the
  notice is the only one that can be skipped (Windows and Wine 10.0 read a
  shared count and have no such window; a shared page from the desktop would
  close it and is not part of this change). Minor-0 connections never
  receive the state and publish as before.

Host evidence: `tests/host/desktop/v3_test.c` (`t23logs_access_listeners`) and
`tests/host/win32/user32/user32_test.c` (`test_t23logs_listeners`); see
[fx-t23logs validation](../validation/fx-t23logs.md).

## Remaining qualification

Extra-large/animated pointer variants and filtering of full-screen DOS sessions
retain their existing qualification boundary. The original G25 report did not run
QEMU/T23 evidence; this change also runs host tests only. Its ABI, G18 and layout
functional assertions pass, but LeakSanitizer completion requires the lead's
unsandboxed test environment. The existing HIGHCONTRAST SET limitation described
above is unchanged. Wizard/settings-file and per-user capabilities have their
separate evidence in the current basics audit; the old G25 absence list is superseded.
