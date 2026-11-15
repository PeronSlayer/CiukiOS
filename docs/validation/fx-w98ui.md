# fx-w98ui: UI review against the CiukiOS design language

Directive: `docs/directives/fx-w98ui.md` (owner request 2026-11-15 14:56 and
binding correction 15:00). Host renders are review evidence only; the lead
owns image, QEMU and hardware validation. Lane split (lead, 2026-11-15): Control
Panel behaviour and wording (labels, `apps/control/po/it.po`, apply/cancel,
dead controls) belong to fx-cpfunc; this lane changes layout, geometry, visual
tokens and the shared libdeskui code only.

## Sources

- Microsoft, *Windows Interface Guidelines for Software Design*, chapter 14
  "Visual Design", section Layout (size of common controls, spacing between
  interface items, grouping, alignment, button placement):
  <https://learn.microsoft.com/en-us/previous-versions/ms997619(v=msdn.10)>.
  Figures used: dialog margins 7 DLU, label to control 3 DLU, related controls
  4 DLU, unrelated 7 DLU, first control in a group box 11 DLU below its top,
  command buttons 50 x 14 DLU, single-line controls 14 DLU, OK and Cancel
  adjacent, command buttons right-aligned at the bottom.
- Microsoft, `MapDialogRect` (DLU to pixel conversion):
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-mapdialogrect>.
- Windows 98 Resource Kit (owner's media, `build/rskt`, read-only, nothing
  copied), chapter 24 "Configuring the Display": Display Properties groups
  background, appearance, effects and settings; Effects holds visual-effect
  check boxes and the desktop-icon pictures.
- Owner correction 2026-11-15 15:00: Windows 98 is the reference for
  behaviour, usability and layout discipline, not the visual template; the
  identity is Ciuki Blue, the Ciuki portrait and Tango icons.

The resulting rules are `docs/design/ciukios-design-language.md`.

## Decisions implemented

1. **Lists (shared, libdeskui).** A list-view row reserved the 16 px icon slot
   even when no item has an icon, so every plain-text list (sound schemes,
   regions, keyboard layouts, Font dialog lists, Find Computer, Dial-Up
   Networking, Certificates, Briefcase...) started 20 px right of its column
   caption. The slot is kept only when an item has a small icon
   (`apps/libdeskui/list.c`, `list_gutter`).
2. **Page panel (shared, libdeskui + Control Panel).** `flatten_page` hid the
   tab control of a single-page applet, so Keyboard, Sounds, User Accounts,
   Network, Internet, Game Controllers and AutoPlay had loose controls on the
   window face while every other applet had a framed page. A tab control with
   zero tabs now draws the bare page panel (`draw_tabs`) and is not a tab stop
   (`du_focusable`); flattened pages keep it. Content whose top lies on the
   page moves with the body even when it reached below the old geometry or is
   bottom-anchored (the Keyboard test field and the AutoPlay note crossed the
   panel edge), and only a control that filled the page to its bottom takes
   the freed height (AutoPlay's list no longer grows over its buttons).
3. **Command row order.** OK, Cancel, Apply in Regional Settings (it had OK,
   Apply, Cancel; Display already followed the guideline).
4. **Alignment.** Appearance colour rows share one label and one field column,
   clear of the scheme list that widens for Italian names.
5. **Clipping.** Appearance Bold/Italic buttons widened (86 and 72 px) so the
   Italian "Grassetto: si" fits; the point-size slider gives up the space.
6. **Whole rows.** The Sounds scheme and event lists are sized to whole rows.
7. **Network.** The adapter tabs (a 28 px strip with the settings drawn under
   it) enclose the adapter settings and are not shown when there is no adapter;
   "Clients and bindings..." and "Services..." stand beside the adapter list
   (on the bottom row they were drawn over Renew and Release whenever an
   adapter existed).
8. **User Accounts.** The status note sits inside the panel.
9. **Control Panel home.** A header band with the selected category's name
   opens the right pane above the applet icons.

## Handed to fx-cpfunc (wording and controls)

The `control:state-button` audit (`tests/host/l10n/cpui_review.h`) lists the
push buttons whose caption carries a state: Display Background "Desktop icons:
On", Display Effects "[X] Animate menus" and three more, the Documents and
Recycle Bin icon buttons, Date/Time "24-hour clock: On" and "Show seconds:
Off", Sounds "Mute: Off", Appearance "Bold: On"/"Italic: On". The design rule
is check boxes and drop-down lists. Other label changes proposed for clarity:
Mouse "Pointer trails (0/1 = off)" and "Wheel lines (101 = page)" (a value
label in words), Regional "Measurement (0=metric, 1=US)" (a Metric/U.S.
drop-down), Mouse "Pointers: <scheme>" (an action button plus a scheme label),
and a one-line category description under the home header. A complete
implementation of these, with Italian strings, was written and then withdrawn
from this branch to respect the lane split; it is kept as a patch for the lead
(see the report).

## Host evidence

Commands, results and before/after image paths are in
`build/codex/fx-w98ui-report.md`. The Control Panel matrix
(`tests/host/desktop/test_control_ui.py`) renders 2,072 frames at 1024x768 in
Ciuki Blue and Windows Standard, English and Italian, with zero model
findings, and was re-recorded after review.
