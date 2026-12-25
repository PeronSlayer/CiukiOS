# fx-logonui: CiukiOS session screens

Directive: `docs/directives/fx-logonui.md` (in git history) (owner request 2026-11-17). Design
rules: `docs/design/ciukios-design-language.md` section 15.

## Scope and what changed

Presentation only. LOGON_UI (`apps/logon/ui.c`, `frame.c`, `ui_main.c`) draws
every screen it owns (Welcome with tiles, password and typed name, locked
screen, administrator log-off, Ctrl+Alt+Del menu, log-off and Set Password
confirmations, Turn off computer, the waiting screens, "It is now safe to turn
off your computer", "Shutdown could not complete", Logon is not available,
the account conversion forms) as one card under a shared top bar.

Unchanged, by construction and by the existing suites:

- requests and their bodies (BEGIN_AUTH, SUBMIT_AUTH, UI_STATE commands,
  POWER_EVENT, LOCK_EVENT, ENROLL_*), secret handling (masked painting, wipe on
  every path), the trusted path and the readiness gate;
- per view: the items, their order, count and actions. The runner suites
  drive the screens by position (Up twice from the first tile reaches "Type a
  user name"; Down in Turn off computer is Restart; the menu has 5 items), and
  the serial view record format is the same;
- keyboard: Tab/Shift+Tab, Up/Down, Enter, Space, Esc. There are no access
  keys in LOGON_UI before or after.

Added presentation: the top bar clock (local time: UTC plus the system zone's
offset from call 97, the desktop tray's rule), the keyboard layout indicator,
and the Restart and Shut Down icons. The icons only open the existing Turn off
computer confirmation, and only where a power choice already exists; the
Restart icon preselects Restart there. They are pointer targets and not in the
Tab order, so keyboard behaviour and the item counts stay the same. On Welcome
the Shut Down icon is the existing Turn Off Computer control itself (still the
last item).

Not changed: the desktop's own power dialog text in `apps/desktop/client.c`
and `apps/setup/app.c`. With LOGON installed, as on every current image, a
session ends through LOGON and the "safe to turn off" screen is LOGON_UI's
(`LGN_MODE_POWER` with `LGN_STATE_POWER_STOPPED`), redesigned here. The desktop
path is reached only by the interim desktop without an account service, and
Setup has its own screen. Restyling those belongs to the desktop shell and
Setup and is left to a separate directive.

## Sources and decisions

| Topic | Source | Decision |
| --- | --- | --- |
| Behaviour of Welcome, Unlock and Windows Security | Windows XP MSGINA behaviour (already the reference of sec-user-03, `apps/logon/ui.c` header) | Unchanged behaviour; only the look changes. |
| Layout discipline, spacing | Microsoft, *Windows Interface Guidelines for Software Design*, chapter 14 (https://learn.microsoft.com/en-us/previous-versions/ms997619(v=msdn.10)) | 4 px grid, standard control heights, captions above fields, command buttons bottom right. |
| Text contrast | WCAG 2.1 success criterion 1.4.3 and relative luminance (https://www.w3.org/TR/WCAG21/#contrast-minimum, https://www.w3.org/TR/WCAG21/#dfn-relative-luminance) | Every text role at least 4.5:1 in every palette; checked by the host test. |
| Power symbol | IEC 60417-5009 standby symbol (https://en.wikipedia.org/wiki/Power_symbol summarises IEC 60417 and IEEE 1621) | The Shut Down icon is the standby symbol drawn from its geometry; Restart is a clockwise circular arrow. No artwork copied. |
| Calendar arithmetic of the clock | H. Hinnant, *chrono-Compatible Low-Level Date Algorithms*, `civil_from_days` (http://howardhinnant.github.io/date_algorithms.html) | Same algorithm as the desktop tray (`apps/desktop/shell.c`). |
| Italian dates | Microsoft Italian Style Guide (https://learn.microsoft.com/en-us/globalization/reference/microsoft-style-guides): days and months lower case | "martedì 17 novembre". Weekday/month names translated in the logon catalog. |
| Identity | `AGENTS.md`: approved portrait `assets/brand/ciuki-logo.png`, deterministic size conversion only | The 256x256 conversion LOGON_UI already loads is box-filtered to 18 and 70 px (mean of covered source pixels) and shown in a disc of the converter's flattening colour; nothing redrawn. |
| Owner reference | `build/codex/owner-reference-greeter.png` | Adopted the structure (top bar, centred card, labelled fields, right-aligned action, avatar); not the colours. |

Palette decision: Mist is the default (owner decision 2026-11-18, after the
first comparison sheet): light blue-tinted greys with a soft vertical
background gradient, a Ciuki Blue top bar (gradient), deep Ciuki Blue titles,
Ciuki Blue primary buttons, focus and selection. Graphite and Slate (dark)
remain only on the comparison sheet
`build/codex/logonui-frames/palette-comparison.png`; switching is
`lui_palette_use(index)`. The background gradient runs over the design rows
between the bands; above and below the centred design the screen repeats its
first and last row, so the gradient stays continuous at every screen size and
the screen is still a pure function of the design canvas (repaint and diff
rules unchanged). Each background row is one colour, so the compositor still
fills or copies whole rows.

## Fluidity: how and the numbers

Before: every hover, focus or keystroke repainted the whole 640x480 design
canvas (static layer copy plus every control) and compared all of it to find
the damage. The caret blink alone was clipped.

After: an event records the rectangles of the controls it changes (at most
four, merged when they overlap); `frame.c` repaints and compares only those;
the static layer (background, bar, card, shadow, medallion, tagline) is
rendered once per mode and copied per rectangle. The clock repaints its own
rectangle once a minute. Motion that changes no hover state does nothing. The
layout is cached between full repaints, so motion does no text measuring.

Measured by `tests/host/security/logon_repaint_test.c` at 1024x768x32 on the
production view, frame mapping and compositor (16 repetitions per event,
host -O2 without sanitizers; "before" is the same harness built with
`-DLOGONUI_BENCH_ONLY` against the sources of `wt/beta-img53L`):

| Event | Design px repainted before | after | Physical px damaged before | after | Host µs before | after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Keystroke in a field | 307200 | 14040 | 110 | 110 | 60 | 11 |
| Caret blink | 16 | 154 | 16 | 16 | 30 | 5 |
| Tab (focus moves) | 307200 | 15423 | 2580 | 12493 | 66 | 23 |
| Hover on/off an account tile | 307200 | 19500 | 11096 | 16896 | 68 | 24 |
| Hover on/off a link | 307200 | 4176 | 1326 | 1326 | 61 | 9 |
| Hover on/off a button | 0 (no hover look) | 3672 | 0 | 2880 | 4 | 9 |
| Hover on/off a top bar icon | 0 (no icon) | 1024 | 0 | 676 | 4 | 21 |
| Pointer motion, no hover change | 0 | 0 | 0 | 0 | 0 | 0 |
| Clock minute | (no clock) | 10494 | (no clock) | 969 | - | 10 |
| View change (full repaint) | 307200 | 307200 | 45935 | 74740 | 100 | 166 |

The physical damage of a focus or tile hover grew because the new focus ring
and hover fill change more pixels of the control; the work per event fell
4-7 times because nothing outside the control is repainted or compared. No
event damages the full screen. The T23 cost model of
`logon_latency_test.c` now counts the repainted area: a keystroke models at
0.5 ms (was 10.2 ms with the whole-canvas copy and compare); the first full
frame at 1024x768 stays at 41.1 ms.

## Account pictures (lead request 2026-11-18)

Checked what CiukiOS stores; no picture feature was added:

- The account record has a `picture` field (96 bytes, a relative path below
  `/System/Security/Pictures`, `apps/accounts/kernel_adapter.c`
  `picture_valid`, syntax `acct_picture_syntax`), and AUTH LIST already
  carries it (record bytes 48-143, `acct_public_encode`). LOGON_UI reads only
  uid, flags and name from the record today.
- No picture set exists: `/System/Security/Pictures` is empty on images
  (`docs/validation/sec-user04.md`, "Limits kept"), the Control Panel's
  Change Picture task only sets the empty default (`apps/control/accounts.inc`:
  "No account pictures are installed yet. The account shows the approved Ciuki
  portrait."), and no picture file format or decoder is defined. Every account
  therefore has no picture, and the screens show the coloured letter (as the
  old screens did).
- Prepared for the account picture lane (fx-acctpics, lead 2026-11-18): every
  place that shows an account (Welcome tiles, password header, locked screen,
  security menu) is painted by one function, `account_disc` in `ui.c`, which
  crops a picture to a circle with a thin ring and falls back to the letter.
  Its source is `account_picture(u, uid, &side)` (returns a square XRGB bitmap
  or NULL; today always NULL): binding it to the lane's API is a one-line
  change. Avatars carry the account uid (`struct lui_text.uid`; the owner's
  uid on the locked screen and the security menu).
- Inconsistency for the lead to decide: the Control Panel describes the
  default picture as the approved Ciuki portrait, while Welcome, the password
  header, the locked screen and the security menu show the letter disc. Making
  the default the Ciuki medallion in those four places is a one-line change in
  `avatar()`/the tile painter; showing real pictures needs a picture set, a
  format, LOGON_UI read access to `/System/Security/Pictures` and the owner's
  picture in UI_STATE (it carries only owner uid and name).

## Tests

- `tests/host/security/logon_repaint_test.c` (new, in `test_logon_frames.py`
  `test_repaint_areas`): repaint rectangles per event within the control or
  the clock, no full damage, design byte-identical to a full repaint, scanout
  equal to a full composition. Fails on the old sources (whole-canvas
  repaints, no clock).
- `tests/host/security/logon_screens.c` (new, `test_screens_layout`): 31
  screens including worst cases (six accounts with long names, a 20-character
  owner name, sixteen imported accounts, long status messages) in English and
  Italian, palettes 0-2, themes Ciuki Blue and Platinum, at 640x480, 800x600,
  1024x768, 1280x1024, 1366x768, 1920x1080: every text and control inside its
  region, no overlap, captions inside controls, the widest date inside the
  clock, every control reachable and showing its design pixel, the clock
  centred, palette contrast at least 4.5:1. It also renders the review frames
  (`CIUKI_LOGONUI_FRAMES=<dir>`).
- Existing, updated: `logon_latency_test.c` (a button now lightens under the
  pointer: one partial repaint of that button, then nothing; the T23 model
  counts the repainted area), `logon-ui-goldens.json` (re-recorded: new look).
