# CiukiOS design language

Status: binding for every native surface (desktop shell, libdeskui toolkit,
Control Panel, accessories, Setup and logon). Written 2026-11-15 for directive
fx-w98ui after the owner's correction of the same day: CiukiOS does not copy
the visual design of Windows 98; it has its own design language. Windows 98
remains the reference for behaviour, usability and layout discipline.

## 1. Principles

1. **Ciuki first.** The identity is the approved Ciuki portrait
   (`assets/brand/ciuki-logo.png`, never redrawn), the Tango icon family and
   the Ciuki Blue skin. Classic 98 ("Windows Standard" appearance scheme) is an
   optional compatibility scheme: it must render without clipping or overlap,
   but it never defines how a CiukiOS surface is designed.
2. **Windows 98 discipline, not Windows 98 pixels.** Labels name things
   plainly, related controls are grouped, spacing is regular, controls have
   standard sizes, every control has a keyboard mnemonic, nothing is clipped,
   crooked or overlapping. These rules come from Microsoft's *Windows
   Interface Guidelines for Software Design* (chapter 14, "Visual Design":
   [Layout](https://learn.microsoft.com/en-us/previous-versions/ms997619(v=msdn.10)))
   and are applied in pixels with the CiukiOS tokens below.
3. **One token, one meaning.** Colours, sizes and fonts come from
   `struct desk_theme` (`apps/desktop/theme.c`, `theme.h`) and the libdeskui
   macros (`apps/libdeskui/deskui.h`). A surface never hard-codes a colour that
   a role already names.
4. **A setting looks like what it is.** On/off is a check box, one-of-several
   is a radio group or a drop-down list, a number is a slider or spin field with
   its value shown in words, an action is a push button. A push button never
   carries a state in its caption ("[X] Animate menus", "Mute: Off").
5. **Both languages are first-class.** Every layout is measured in Italian,
   whose strings are on average 30-40 % longer than English (section 11).

## 2. Palette and roles (Ciuki Blue)

Values are the Ciuki Blue skin in `apps/desktop/theme.c`; the role names are
the `desk_theme` fields and their `DU_*` macros.

| Role | Field (macro) | Ciuki Blue | Use |
| --- | --- | --- | --- |
| Desktop | `desktop` | `#2b4a63` | Desktop background (deep slate blue). |
| Desktop label | `desktop_label` | `#f6dfb6` | Icon captions on the desktop (Ciuki tan). |
| Top bar | `topbar` / `topbar_text` | `#203a50` / `#f5f8fb` | Shell top bar with the Start tab and tray. |
| Top bar outline | `topbar_edge` | `#0f1e2a` | 1 px bottom row of the top bar, continued around the Start tab's curve (`desk_topbar_outline`). |
| Top bar accent | `topbar_accent` | `#f0c27a` | Ciuki tan: keyboard focus ring of the Start tab. |
| Start | `start` / `start_text` | `#3b6a9c` / `#ffffff` | Start tab face (gradient base) and caption. |
| Taskbar | `taskbar` / `taskbar_text` | `#b8c9d9` / `#101a24` | Task buttons strip. |
| Face | `face` (`DU_FACE`) | `#dce4ec` | Window, dialog and page surfaces. |
| Face gradient | `face_top` → `face_bottom` | `#f5f8fb` → `#cbd7e3` | Buttons, headers, tabs, bands (vertical gradient). |
| Light / hilite | `light`, `hilite` (`DU_LIGHT`, `DU_HILITE`) | `#edf2f7`, `#ffffff` | Upper-left bevel lines. |
| Shadow / dark | `shadow`, `dark` (`DU_SHADOW`, `DU_DARK`) | `#8193a5`, `#41566b` | Lower-right bevel lines, separators. |
| Outline | `outline` | `#2b3e50` | 1 px control outline (buttons, check boxes). |
| Content | `window` (`DU_WINDOW`) | `#ffffff` | Fields, lists, trees, documents. |
| Ink | `ink` (`DU_INK`) | `#101a24` | All text on face and content. |
| Secondary ink | `gray` (`DU_GRAY`) | `#526475` | Disabled text, empty-state messages. |
| Selection | `select` / `select_ink` | `#245780` / `#ffffff` | Selected list row, menu highlight; `select` also colours navigation links. |
| Accent | `accent` (`DU_ACCENT`) | `#a96f24` | Check marks, radio dots, selected-tab marker, sorted column. |
| Focus | `focus` | `#37658d` | Keyboard focus ring. |
| Hover | `hover` | `#e3eef8` | Hot item under the pointer. |
| Title (active) | `title[0]` → `title[1]`, `title_text` | `#1c3047` → `#19283f`, `#f5f8fb` | Night-blue caption, top to bottom (section 9); the bottom stays more than 8 units (and one RGB565 step) from the kernel console background `#10243c`, so the boot-screen check tells a caption from the console. |
| Title (inactive) | `title_inactive`, `title_text_inactive` | `#56677a` → `#4a5a6c`, `#e1e7ec` | Inactive windows (slate). |
| Frame | `frame`, `frame_inactive` | `#0a1520` | 1 px window outline and the line under the caption. |
| Arcade stripes | `arcade_stripe` (theme.c) | `#f6dfb6`, `#f0a83c`, `#e2654b`, `#3fb8a6` | Ciuki tan, amber, coral, teal: the caption's stripe block only. |
| Caption buttons | (theme.c `arcade_button`) | outline `#b8c9d9` (inactive `#8d9caa`); Close hot `#e2654b` with outline `#ffb19f` | Flat outlined squares on the caption. |
| Drop shadow | `drop_shadow` | `#050a10` at 55 % | Hard step shadow (section 6). |

Contrast (WCAG 2 formula): ink on face 13.7:1, secondary ink on face 4.8:1 and
on content 6.1:1, white on selection 7.6:1. Secondary ink is for disabled and
empty-state text, never for text the user must read to operate a page. A new
colour needs a role here first.

## 3. Typography

| Token | Face | Use |
| --- | --- | --- |
| `font_ui` | Inter 12 | Every label, control caption, list row, menu. |
| `font_bold` | Inter 12 SemiBold | Header bands, default emphasis, selected tab. |
| `font_title` | Inter 13 Bold | Window titles of the Appearance-page captions and Platinum; the arcade caption uses `font_bold` in capitals (section 9). |
| `font_large` | Inter 22 Bold | Product name in About and System, big clock. |
| `DESK_FONT_LABEL` | Inter 13 | Desktop icon captions. |
| `font_mono` | Inconsolata 12 | Terminal, code, hex values. |

Text is anti-aliased in Ciuki Blue (`text_aa`). Sentence case for labels
("Show icons on the desktop"), title case only for window titles and applet
names. A label that introduces a control ends with a colon. Only one font size
per role: pages do not invent sizes.

## 4. Spacing grid

The base unit is 4 px. Distances are multiples of it:

| Distance | Value |
| --- | --- |
| Window edge to page panel | 8 px |
| Page panel edge to content | 16 px (content starts at x = 24 in a Control Panel page) |
| Label to its control (same row) | label column, then the control; 4 px minimum gap |
| Label above its control | 2-4 px |
| Between related controls | 4-8 px (check boxes in a group: 26 px row pitch) |
| Between unrelated groups | 12 px |
| Group box: caption to first control | 20 px from the box top |
| Group box: content inset | 16 px from the box's left edge |
| Command row to panel | 10 px |

These are the pixel form, at the CiukiOS 12 px UI font, of the guidelines'
7 DLU margins, 4 DLU related spacing, 7 DLU unrelated spacing and 11 DLU first
control in a group box.

## 5. Control metrics

| Control | Size |
| --- | --- |
| Command button (dialog, libdeskui) | 75 x 23 px minimum; wider for its caption + 24 px |
| Command button (Control Panel page, legacy) | 80-88 x 24 px; new code uses the dialog size |
| Text field, drop-down list | 22-24 px high |
| Check box / radio | 13 px box (12 px radio), caption 6 px right, 22 px row |
| Slider | 28 px high with ticks, value label to its right |
| Tab strip | 20 px (`DU_TAB_H`); the selected tab is 2 px taller and joins its page |
| List and tree rows | 17 px (`DU_ROW`), Details header 18 px |
| Menu bar / item | 20 px / 19 px, separator 9 px |
| Scroll bar | 16 px |
| Toolbar | 22 px icons, buttons with optional caption |

### 5.1 Shell bars and the Start tab (fx-startbar, 2026-11-17)

| Element | Metric (96 dpi; scaled with the bar) |
| --- | --- |
| Top bar | 24 px (`DESK_TOPBAR`), face rows 0-22 with `desk_paint_bar`'s gradient, row 23 the `topbar_edge` outline |
| Bottom taskbar | 32 px minimum (`DESK_TASKBAR_H`), resizable as before |
| Start tab | 84 x 24 at (0, 0): flush with the screen corner, straight left part, semicircular right end of radius 12 |
| Start tab outline | 1 px, the bar's bottom outline turning up around the curve (tangent at both ends: one continuous line) |
| Start tab layers | soft shadow 3 px beyond the curve; gradient `start` + 52/255 white to `start` + 48/255 black; gloss fading over the upper half (30/255); 1 px light line inside the curve and along the top; dark line above the outline |
| Portrait medallion | radius 10 at (14, 12), 1 px ring, approved portrait 18 px |
| Caption | Inter 13 Bold (fixed face) at x 30, centred on the bar by its ink; "Start" / "Avvio" end before the curve (x < 72) |
| Hover | lighter gradient, an elliptical glow rising from the bottom centre and a light halo around the curve |
| Open (menu shown) | the tab takes the Start menu's surface, a pressed-in shadow along its top and no bottom outline; the menu hangs at (0, 24) and loses its top edge under the tab, so tab and menu read as one shape |
| Keyboard focus | 2 px ring in `topbar_accent` along the whole tab outline (Ctrl+Esc, Esc; or the menu opened by key); dotted in the classic and High Contrast schemes |
| Hit area | the whole 84 x 24 box, including the corner pixel (0, 0) and the corners beside the curve |
| Tooltip | "Click here to begin." under the tab, aligned with the caption |
| Tray | band at y 2, 20 px high: 16 px icons at y 4 (centred) |
| Clock capsule (round 2) | a pill at y 3, 18 px high (ends of radius 9), 1 px outline: a recessed well (dark bar: 70/255 black over `topbar`; light bar: 150/255 white; dark top edge, light bottom edge, inner shadow row), 8 px padding; the time right-aligned in its column (widest time of the format), 5 px, then the Regional Settings short date (its column is the shown date at its widest digits: it changes at most once a day); lighter under the pointer |
| Language chip (round 2) | a pill 24 x 18 on the clock's rows, the Start tab's gradient, gloss and outline, the bold two-letter code ("EN", "IT") centred in `start_text` with a 1 px shadow; lighter under the pointer; flat `start` (hover: `hover`) in classic and High Contrast |
| Classic and High Contrast | the same shape drawn flat: `start` (hover: `hover`) face, outline in `topbar_edge` or, where it does not stand out, `topbar_text` |

## 6. Shape, borders and depth

- Ciuki Blue uses the "platinum" control style (`DESK_CONTROLS_PLATINUM`):
  controls have a 1 px outline, a soft gradient face and a 1 px inner light
  line; fields and lists are a soft sunken well (`du_well`).
- Windows have a 2 px corner radius at the top (one pixel cut on the first
  row) and a hard step shadow: the window offset 4 px right and down at 55 %
  of `#050a10`, with no blur (`shadow_step`, theme.h `desk_shadow_step`);
  dialogs share it and menus cast the same shadow 3 px deep. Classic schemes
  chosen on the Appearance page keep this geometry with their own colours.
  (Before fx-arcade, 2026-12-01: 4 px radius and a 5 px soft shadow.)
- Group boxes are an etched frame with the caption inset 10 px into the top
  line (`draw_group`).
- A page panel is the raised body below a tab strip. A single-page sheet keeps
  the same panel without the strip (a tab control with zero tabs, section 9).
- Separators are a shadow line over a hilite line.

## 7. Focus and state

- Keyboard focus is a 2 px ring in `focus` (`du_focus_ring`) around the
  control; Classic 98 uses the dotted rectangle instead.
- The default button has the outline ring; the pointer-hot control lightens
  with `hover`.
- Disabled text is `gray` with an emboss in the classic style.
- Checked state is the accent tick; the accent marks the selected tab.

## 8. Icons

Tango 0.8.90 at 16 px (lists, menus, title bars), 22 px (toolbars), 32 px
(large icons, dialogs) and 48 px (desktop). Computer, About and System show
deterministic conversions of the approved Ciuki portrait. A list row reserves
the 16 px icon slot only when its items have icons; plain-text lists start
their text 4 px from the list edge, under the column caption (section 10).

## 9. Window and dialog templates

**Window chrome — "Strisce arcade"** (owner decision 2026-12-01, proposal E of
the theme mockups; owned by the compositor, one painter for every window:
theme.c `paint_arcade`; not changed by applications):

- A 24 px night-blue caption (vertical gradient `#1c3047` → `#19283f`) closed
  by a 1 px line in the frame colour; frame 1 px `#0a1520`, flat 3 px border
  in `face`, no bevels.
- The 16 px window icon at x + 6, then the title in capitals (ASCII and
  Latin-1 letters) in Inter 12 SemiBold (`font_bold`) with 1 px letter spacing, ellipsised
  before the stripe block. A title font changed on the Appearance page is used
  as chosen. The window's name comes before the decoration (upd13c, the trial
  machine's Minesweeper showed "MINESWEEP..."): a title that does not fit beside
  the stripes is set without the letter spacing; if it still does not fit, the
  stripe block is left out and the title takes its place; only a title longer
  than the whole caption is ellipsised.
- The stripe block: four diagonal stripes leaning right (the CSS gradient
  `linear-gradient(115deg, transparent 18%, tan 18-34%, amber 34-50%, coral
  50-66%, teal 66-82%, transparent)`), T × 8/3 wide (64 px at 24 px), 6 px
  before the first button; it is left out when less than 40 px would remain
  for the title. Inactive captions show it grey at 35 %.
- Minimize, maximize (restore when maximized) and close on the right, in the
  same 18 px hit boxes as every theme: flat squares with a 1 px light outline
  and 9 × 9 glyphs of two-pixel strokes; hot lightens the square by 14 %
  white, Close turns coral, pressed darkens by 35 % black.
- Changing the caption colours on the Appearance page draws the classic
  horizontal gradient caption with those colours (Windows 98 behaviour).

**One chrome for every theme** (owner decision 2026-12-01 23:00: "uniformity,
no odd sizes"). Platinum, every supplied Windows 98 scheme, every desktop
theme and High Contrast draw this same chrome with their own colours:

- Caption fill: the theme's two title colours top to bottom (Platinum, Ciuki
  Blue); a scheme's left to right; High Contrast one solid colour.
- Title ink, button outline (the title ink mixed 75 % into the caption, 55 %
  when inactive) and the stripes are derived from the caption, so a light
  caption (Platinum) gets dark outlines and a darker hover.
- High Contrast (a High Contrast skin, or a scheme whose 3D face is black or
  white, as every Windows High Contrast scheme): no stripes, square corners,
  no shadow; hot and pressed buttons invert (ink fill, caption-coloured glyph).
- Sizes: a supplied scheme brings its colours; its sizes and fonts are the
  skin's (24 px caption, 3 px border, 18 px buttons, the skin's title, menu
  and message fonts) at one of three tiers: normal, "(large)" x 3/2,
  "(extra large)" x 2 (settings.c `scheme_skin_metrics`). Before: each
  scheme's own Windows 98 metrics, captions from 18 to 23 px, 1 px borders and
  title fonts from 8 to 14 points. A size the user changes on the Appearance
  page is kept as chosen.

**Dialog template:** content 8-16 px from the edges, groups stacked with
12 px between them, command row at the bottom right (OK, Cancel, Apply from
left to right), Help last. A message box centres its buttons.

**Control Panel page template** (`apps/control/app.c`):

1. Page panel at (8, 8), full width, ending 10 px above the command row. A
   multi-page applet shows its tab strip on the panel; a single-page applet
   shows the same panel without a strip (`flatten_page`, tab count 0).
2. Content starts at x = 24, y = panel top + 16 (+ the strip when present).
3. The panel's content is grouped: related settings in a titled group box,
   lists with their buttons beside or below them.
4. A status line, when the page needs one, sits under the panel at x = 12.
5. The command row: "Control Panel" (back to the folder) at the left; OK,
   Cancel, Apply (or Close for pages that apply at once) at the right.

**Control Panel home:** a category tree on the left, measured from its longest
translated name; on the right a header band (`DU_HEADER`), Search field, two
category task links in a Tasks group and the applet list. Task links use
left-aligned text in the theme selection colour with a 16 px Tango arrow, hover
underlining and the scheme's keyboard focus ring or rectangle. Each 48 px tile
has a Tango 32 px icon, an applet name and one line of descriptive text. The list scrolls vertically;
it uses multiple columns when the longest translated captions fit, reserving
scrollbar space before choosing the column count. The tree leaves trailing
space beyond its longest caption, including its selection rectangle;
names and descriptions must fit at the minimum window size in both languages.
Search covers all categories and both languages. A breadcrumb above the
command row identifies the category and applet; Back restores the browser.
The taxonomy and source inventory are in `control-panel-taxonomy.md`.

## 10. Lists, trees and tables

- Rows are 17 px; Details columns have an 18 px header; text 4 px from the
  column edge (under the caption) when rows have no icons, after the 16 px
  icon slot otherwise.
- A short list (2-6 rows) is sized to a whole number of rows, or replaced by a
  drop-down list when it is a single choice.
- Empty lists show one centred sentence in secondary ink saying what is
  missing and, when possible, what to do ("No remembered choices. AutoPlay asks
  every time.").

## 11. Text, length and localisation

- Measure strings in both languages. Italian is about 30-40 % longer than
  English; captions are sized from `du_label_width()` of the translated text,
  never from the English text.
- A paragraph label wraps (`du_text_wrap`) inside a box at least two lines
  tall; anything that does not fit two lines needs a wider box, not an
  ellipsis.
- Labels say what the setting is, never how it is encoded ("Pointer trails:"
  with "Off"/"3 pointers" beside the slider, not "Pointer trails (0/1 = off)").
- Mnemonics: one per control, unique within the page, following the shown
  (translated) text.

## 12. Empty, busy and error states

- Empty: a sentence in secondary ink inside the empty control.
- Busy: the affected controls are disabled and the status line says "Working..."
  or the specific operation.
- Error: the status line or a message box states what failed and what the user
  can do; numeric error codes only in parentheses after the sentence.

## 13. Decisions where the code was inconsistent (fx-w98ui)

| Inconsistency found | Rule chosen |
| --- | --- |
| On/off settings drawn as push buttons with "[X]" or "Name: On/Off" captions (Display Effects and Background, Date/Time, Sounds, Appearance Bold/Italic) beside real check boxes elsewhere | Check boxes everywhere; icon picture choices are drop-down lists. Conversion handed to lane fx-cpfunc (controls and wording); the audit lists the remaining cases. |
| Single-page applets lost their page panel while multi-page applets kept it | Every applet page has the panel; single-page ones without a strip. |
| Plain-text lists indented by an empty 20 px icon slot | Icon slot only when items have icons. |
| Regional Settings command row OK, Apply, Cancel; Display OK, Cancel, Apply | OK, Cancel, Apply. |
| Labels describing encodings ("0=metric, 1=US", "101 = page") | Named choices or a value label in words (wording: fx-cpfunc). |
| Appearance colour rows starting at two different x positions | One label column, one field column. |
| Desktop Web's Left, Top, Width and Height captions as one label padded with spaces over four fields (misaligned since ae5c8d6c8, worse in Italian) | One caption per field, on the field's left edge and as wide, 4 px above it, ending in a colon with its own mnemonic (fx-schtasks). |
| Network adapter tabs drawn as a 28 px strip with the settings outside; Renew/Release over "Clients and bindings..." | The tabs enclose the adapter settings; machine-wide buttons stand beside the adapter list. |
| Control Panel home with no indication of what a category contains | Header band with the category name above the icons; description to follow. |
| Command buttons 23 px (dialogs) and 24 px (Control Panel) | 23 px for new code; Control Panel pages keep 24 px until migrated page by page. |

## 14. Enforcement

- `tests/host/desktop/test_control_ui.py` renders every Control Panel page and
  dialog in Ciuki Blue and Windows Standard, English and Italian, and fails on
  any model finding: bounds, overlap and text fit. It also lists every push
  button whose caption carries a state as a `STATE ... control:state-button`
  line in each fixture log (`cpui_review.h`); the line becomes a `MODEL`
  failure once the pages are converted.
- `tests/host/desktop/deskui_test.c` checks the list text gutter and the page
  panel (a tab control without tabs is not a tab stop).
- The l10n lanes (`tests/host/l10n`) render the shell, libdeskui dialogs, the
  logon screens and the accessories in both languages.
- `tests/host/desktop/test_start_orb.py` renders the Start tab in every state
  (idle, hover, tooltip, open, open by key, focus) in Ciuki Blue, Platinum and
  High Contrast Black, at 640x480 to 1280x1024, in English and Italian, and
  runs the layout check (`tab_layout`): the bar outline continuous under and
  around the tab, the curve continuous and symmetric, the caption before the
  curve, the medallion clear of the caption, the tray clear of the tab and
  inside the bar; no source file may use a shared bar height (`DESK_BAR`).

## 15. Session screens (logon, lock, security menu, waiting, power)

Added 2026-11-18 for directive fx-logonui (owner request 2026-11-17: session
screens unique to CiukiOS, neutral refined colours, a shared top bar, video and
cursor fluidity first). Implemented in `apps/logon/ui.c` with the palette and
primitives of `apps/logon/look.h`; validation in
`docs/validation/fx-logonui.md`.

**Structure.** Every screen LOGON_UI owns is one card centred on the screen
under a shared top bar, with a footer band:

- *Top bar* (32 px, hairline at the bottom): the Ciuki medallion (the approved
  portrait box-filtered to 18 px in a 22 px disc of the portrait's flattening
  colour) and "CiukiOS" at the left edge; the local date and time centred on
  the screen; at the right edge the keyboard indicator (the layout's Windows 98
  tray code, EN, IT...), Restart and Shut Down icon buttons. The icons appear
  only where a power choice exists today (Welcome, Logon unavailable, the
  account conversion, the Ctrl+Alt+Del menu) and open the existing Turn off
  computer confirmation (Restart preselected for the restart icon). They are
  mouse targets; on Welcome the Shut Down icon is the screen's existing Turn
  Off Computer control, last in the Tab order as before.
- *Card* (440 x 384 design px, 12 px radius, 1 px border, soft shadow):
  title in Inter 22 Bold (balanced over two lines when needed; a single word
  wider than the card falls back to Inter 13 Bold), explanation centred in the
  body ink, then the controls; links at the bottom left, the screen's main or
  closing button at the bottom right. Progress and terminal screens (Please
  wait, Logging on, Logging off, Shutting down, Restarting, It is now safe to
  turn off your computer, Shutdown could not complete) show the 88 px Ciuki
  medallion above the title, centred in the card.
- *Footer band* (24 px): the tagline centred; "Safe Mode" in both bottom
  corners in Safe Mode.

On larger screens the bands stay at the screen edges (left, centre and right
zones), the card stays centred, and the background continues plainly.

**Controls.** Text fields and buttons are 30 px high with 6 px radius;
command buttons are at least 96 px wide (caption + 32 px); the default
action is the accent (primary) button. Account tiles, the password header, the
locked screen and the security menu show the account's round picture (one
painter, `account_disc` in `ui.c`; the picture source is the account picture
lane's hook `account_picture`), and without a picture a Ciuki-tan disc with the
account's first character; names that do not fit one line use a
smaller face, then two lines. The Turn off computer choice shows Shut Down and
Restart as two large tiles with their symbols (IEC 60417-5009 standby, a
clockwise arrow). Keyboard focus is a 2 px ring in the focus role inside the
control; hover lightens the control (fields excepted).

**Palette roles** (`struct lui_palette`; the default is Mist, owner decision
2026-11-18: light, blue-tinted, with Ciuki Blue touches; Graphite and Slate
remain only on the comparison sheet):

| Role | Mist | Use |
| --- | --- | --- |
| `bg` → `bg_bottom` | `#e8edf3` → `#dae2eb` | Screen background, a vertical gradient (plain above and below the centred design) |
| `bar` → `bar_bottom`, `bar_line`, `bar_text` | `#1f3d57` → `#29506f`, `#142b40`, `#f5f8fb` | Ciuki Blue top bar (gradient), its hairline, its text and icons |
| `bar_hot` | `#34597a` | Hovered top bar icon, keyboard indicator |
| `card` / `card_line` | `#ffffff` / `#cfd8e2` | Card surface and border, avatar ring |
| `title` / `text` / `soft` / `label` | `#1a3550` / `#3a4652` / `#525d6a` / `#26313c` | Titles (deep Ciuki Blue), explanations, subtitles and tagline, field captions |
| `field` / `field_line` / `field_text` | `#f7f9fb` / `#aab6c3` / `#101a24` | Text fields |
| `accent` / `accent_hot` / `accent_text` | `#245780` / `#2d6594` / `#ffffff` | Primary button (Ciuki Blue selection colour) |
| `focus` | `#3b72a3` | Keyboard focus ring (the bar's icons are ringed in `bar_text`) |
| `button` / `button_hot` / `button_line` / `button_text` | `#eef2f6` / `#e1e8f0` / `#bcc7d2` / `#16202b` | Secondary buttons, choice tiles |
| `tile_hot` / `tile_sel` | `#eef3f8` / `#dde9f5` | Hovered and focused account tiles and rows |
| `link` / `link_hot` | `#245780` / `#173f70` | Links |
| `warn` | `#8a4d0a` | Status messages, Safe Mode |
| `avatar` / `avatar_text` | `#e5c189` / `#2a1a08` | Letter avatars (the Start button's Ciuki tan) |

Every text role keeps at least 4.5:1 on its surface (the gradient's ends
included) in every palette (WCAG 2
contrast; checked by `tests/host/security/logon_screens.c`).

**Fluidity rules** (hard requirement): the gradients, shadow, rounded card,
bar and medallion are rendered once per mode into the static layer; an event repaints
only the rectangles of the controls it changes (hover, focus, typing, caret)
or the clock's rectangle (a new minute); a pointer motion that changes no
hover state repaints nothing; the pointer itself belongs to the compositor.


## 16. Browser chrome (fx-browser2-ui)

Added 2026-11-18 for directive fx-browser2-ui. The NetSurf window's controls are
the toolkit's own (nothing is drawn by the browser); validation in
`docs/validation/fx-browser2-ui.md`.

- **Tab strip** (`DU_TABS` with `closable_tab_width` set, `DU_TAB_H`, 22 px with its page
  line): tabs of equal width, at most 200 px, that shrink to fit down to 56 px; the
  label is cut with an ellipsis (selected tab `font_bold`, the others `font_ui`),
  and a close box (14 px, a cross in `ink`, `gray` on unselected tabs, the `hover`
  role under the pointer) sits at the right of every tab. Pressing it emits
  `DU_EV_CANCEL`; a middle click on the tab does the same. Eight tabs at most.
- **Toolbar**: ten 28 px icon buttons (Tango, 22 px), the name as the tooltip:
  Back, Forward, Reload, Stop, Home, Bookmark, Library, New tab, New window,
  Wallpaper; then the address box (editable combo with suggestions).
- **Library** (Ctrl+B Bookmarks, Ctrl+H History, Ctrl+J Downloads; Ctrl+Shift+B
  and Ctrl+Shift+H keep the full profile pages): a 640 x 440 form dialog with
  one Close button. A tab control with the three pages holds, from the top, the
  "Search:" field (it has the focus on opening, so typing filters at once), the
  Details list (columns sized from the translated header and its widest
  sample, `inactive_selection` while the search field has the focus) and, to its
  right, 132 px command buttons stacked with 30 px pitch. Bookmarks: Open, Open
  in new tab, Add this page, New folder, Rename, Cut, Paste, Sort by name, Sort
  by address, Remove bookmark / Remove folder;
  the list is the tree, folders and pages with 16 px Tango icons, two spaces of
  indent per level. History: Open, Open in new tab, Forget page. Downloads:
  Open, Show in folder, Cancel download (a download in progress) or Remove from
  list, Delete file (a saved file: it goes to the Recycle Bin like Explorer's Delete, after the question the Recycle Bin policy asks; a delete for good asks, default Cancel),
  Clear list; downloads in progress come first with "Downloading n %",
  "Ready to save" or "Saving". A button that cannot act on the selected row is
  disabled, never hidden. A name to type (New folder, Rename) and the removal of
  a folder are dialogs stacked on the panel; the removal's default button is the
  safe one (Cancel). The count (one sentence, plural forms) sits under the list.
  An empty list shows one sentence in secondary ink inside it (section 12):
  what is missing and, for bookmarks, what to do. Enter opens the selected row,
  Delete removes it, F2 renames a bookmark, Down from the search field enters the
  list, Esc closes. A download that is still arriving has no dialog of its own:
  the status line says where its progress is and the panel shows it.
  Bookmarks move like files: Cut (Ctrl+X) then Paste (Ctrl+V), or drag a row;
  a folder or a page dropped (or pasted) onto a folder goes inside it, last;
  onto a page it goes just before that page; dropped on empty space, or pasted
  with nothing selected by the user, it goes to the top level, last. The row
  under the pointer while dragging uses the drop-target look of the toolkit
  (`drop_hot`, the selection colour). A folder never goes into itself. Sort
  by name and Sort by address (the column headers do the same) order the
  folder the user selected, or the one holding the selected page, or the top
  level when the user selected nothing: folders first, then pages,
  case-insensitive, and the same button again reverses the order. A new page or
  folder goes inside the folder the user selected, right after the page the
  user selected (in that page's folder, and the new row is selected), and to
  the top level when the user selected nothing: the panel selects its first
  row by itself, which is not a choice. Delete file sends the saved file to the
  Recycle Bin (Files' service: its policy, per-drive bins and INFO2 records) and
  records an Undo level in the shell's journal, so Edit > Undo in Files brings it
  back (a delete for good clears the journal, as in Files);
  Shift+Delete on the Downloads page deletes it for good, after asking with
  "Delete file permanently" (default Cancel), as does a file on a drive that
  keeps no bin, or with "Do not move files to the Recycle Bin" set. Without
  "Display delete confirmation dialog" a recycled file goes at once. A file
  too large for the bin stays, and the status line says to hold Shift.
- **Window requests**: a link to a new window (`target="_blank"`, or a name
  nothing has) and `window.open()` without features that ask for a pop-up open a
  new tab in the foreground, as Firefox does; the tab remembers the tab it came
  from and closing it returns there. `window.open()` with features that ask for a
  pop-up (HTML "check if a popup window is requested") keeps the window of its
  own. A request without a user action waits behind the "Allow pop-up" button.
- **Leaving and returning to a tab** keeps the focus (the address box, or the
  page and the caret of the field the page had) and the scroll position. A
  background tab over its memory budget, or the one shown longest ago when
  memory is short, is unloaded: it stays in the strip with its title and
  returns, loaded again and scrolled back, when shown. Its title is drawn
  dimmed in the strip (`gray`, the theme's disabled ink; the toolkit's `ghost`
  flag on the tab's item), and so is its page icon, until the page is loaded again.
- **Page icon**: a tab shows the page's icon (16x16, from the page's own icon link)
  before its title; the strip never shows the icon of the page before.
- **Smooth scrolling** moves the page by 3/8 of the distance left every 16 ms
  (a wheel detent ends in about 190 ms); steps add up and never overshoot.
## 17. About CiukiOS (fx-aboutui, 2026-11-18)

Owner request: a real, complete About that is nice to look at, with the internals trimmed. One window for
the whole system (`apps/desktop/about_ui.inc`); every About entry that names CiukiOS opens it (section
"About CiukiOS" of `docs/desktop.md`). It follows sections 4-9 and 11 (the 4 px grid, the 75 x 23 command
button, the tab strip with the joined page, the etched group, mnemonics unique per page).

| Element | Rule |
| --- | --- |
| Window | 540 px wide (scaled with the DPI setting); the height is the General page's need at the current font (393 px at 12 px Inter, which fits 640x480 unclamped), placed inside the work area; System Information, Copy and OK below the page |
| Pages | General, Credits, Licences (tab strip, 20 px; Riconoscimenti is the widest label) |
| Header band | 88 px (taller when a larger font needs it), the active title gradient across the page width, 16 px from the left edge to the approved portrait (72 px box filter of the 256 px asset, 1 px light ring), 16 px to the text column: `font_large` name, tagline, bold `Version 1.0.0 Beta 1 (build N)`, in `title_text`. A program's own About (ShellAbout) puts the program's icon (its 32 px window icon or its 48 px Tango icon, centred in the portrait box, no ring), its name in `font_large` and up to two lines of its text in the same column; CiukiOS's version line and the tagline move to the two lines under the band |
| Dedication | two lines under the band in ink, `font_ui`; 10 px below the band |
| Summary group | etched group "Your computer", 8 rows of `font_ui` + 3 px; labels in `dark`, values in ink, missing values in `gray` ("Not detected"); one label column measured from the translated labels; a value that does not fit ends in an ellipsis (the full name is in System Information) |
| Lists | a sunken well, a column caption strip (18 px gradient), rows of one line height, group names bold in the selection colour, a 14 px scroll bar with a raised thumb; columns measured from the widest component text |
| Buttons | System Information... and Copy at the left, OK at the right (75 px minimum, caption + 24 px); the focused button is the default button; the focus is a 2 px ring |
| Units | Windows units: KB below 1 MB, whole MB below 1 GB, GB with one decimal; Italian uses the decimal comma through the translated format |
| Copy | the support report is English whatever the UI language, one `Name: value` line each |

Contrast: the band text is `title_text` on the title gradient (white on `#173f70` to `#3f719d`, at least
5.2:1; Platinum uses its own title text); every other text is ink, `dark` or `gray` on the face or the well.

Sources (checked 2026-11-18): Microsoft, "Windows Interface Guidelines for Software Design" (property sheets
and tab controls, command buttons, default button, keyboard interface); Windows 98 Resource Kit, chapter 27
"Troubleshooting Tools", Table 27.1 (Microsoft System Information, MSInfo: "hardware resources, devices
installed, and the corresponding device drivers", reports for support: the detailed report is a surface of its
own, the About page keeps the short summary); Intel AP-485 (241618-031) and AMD publication 20734 rev 3.13 for the processor names (docs/validation/2026-11-19-aboutui-cpuid.md); Microsoft ShellAboutW for the program's own About.
