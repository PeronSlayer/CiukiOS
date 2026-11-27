# CiukiGram on real data: pictures, chat rows, scroll bars, themed surfaces (fx-tgreal)

Private client: its sources, fixtures, frames, findings lists and detailed notes stay in the ignored
tree (`legacy/local/telegram/client`, notes in `docs/fx-tgreal-research.md` there) and in the ignored
`build/codex/fx-tgreal-report.md`. This record lists the public sources, the causes and the decisions.
Clock checked: 2026-11-17 20:35 CET.

## What the trial screen showed

After the fx-tgux and fx-tgpixel update the owner's trial screen (1024x768, an 800x590 window, a real
account) showed coloured letter discs in every chat row and in the chat header instead of the profile
pictures, crowded chat rows, Windows 98 scroll bars with arrows inside the themed client, a white
pinned-message bar under a header painted in the toolkit's face colour, and bevelled composer controls.
The client log had `tg: media avatar error=DECODE_FAILED` for every chat. The host layout checker had
reported no finding: its fixtures were simple and its pictures were decoded synchronously.

## Causes

1. **Profile pictures (regression).** The client had two tables of decode sizes. On CiukiOS a job
   worker decodes each download and files the bitmap in the picture cache under its path and size;
   the UI's result handler then looks the bitmap up by the same key (in the program the lookup never
   decodes). The worker still decoded chat pictures at 32 px while the UI, since fx-tgpixel, looked
   them up at 40 px: every lookup missed. The host suite runs without the worker, so it decoded at
   the right size and passed. A second defect of the same class: a picture already at the avatar size
   was cut round in place in the shared cache, so each reload darkened its edge again.
2. **Rows.** The mute icon was right-aligned against the time instead of following the name, group
   and channel rows had no chat-type icon, any date older than today took the long `dd/mm/yy` form,
   a long sender in the preview lost its ": ", and the classic scroll bar, the list frame and its
   insets took about 40 px from the 280 px column.
3. **Scroll bars.** The list and the history used the toolkit's scroll bar controls; the composer used
   the toolkit editor, which always draws a sunken well and a classic bar.
4. **Surfaces.** Only the list, the bubbles and the pinned bar used the client's palette.

## Decisions

- One decode-size table serves the worker and every result handler, so a later size change cannot
  split them again; avatars are always private copies before they are cut round; failures are logged
  with a reason (`FETCH_FAILED`, `NOT_DECODED`, `DECODE_FAILED`, `NO_MEMORY`) and the size only.
- Group senders' pictures are fetched like chat pictures (two at a time, for the senders on screen)
  and shown beside the last incoming bubble of a run, as Telegram Desktop does.
- The chat-list row follows Telegram Desktop's `PaintRow`: chat-type icon before the name, the name
  elided in what is left, the mute icon right after the drawn name, the send state and the date
  right-aligned; unread, mention and pinned marks on the second line. Dates follow
  `FormatDialogsDate`: the time for today and within 20 hours, the short weekday within 7 days, the
  short date otherwise (weekday names in English and Italian).
- Scroll bars follow lib_ui's overlay `ScrollArea`: a 10 px strip over the content edge, a 4 px rounded
  bar shown while the area scrolls or the pointer moves over it and hidden a second later, wider and
  darker under the pointer; a press on the track jumps, a drag follows. Night uses the same alphas over
  white. The composer's bar shows whenever a draft is longer than the field.
- The whole main window is painted from the palette: columns edge to edge with one 1 px line between
  them, header, pinned bar and compose area on the panel colour with 1 px separators, flat icon
  buttons with a rounded hover and a visible keyboard-focus ring, a flat tab strip with an accent
  underline, a rounded search field, a flat status bar, themed emoji and mention pop-ups. The toolkit
  controls stay underneath for input, keyboard focus, mnemonics and tooltips.
- Not changed here: the login pages, the toolkit's dialogs and menus. Right-to-left titles render as
  `?`: the CiukiOS UI fonts carry no Hebrew or Arabic glyphs and the toolkit has no bidirectional
  layout (an operating-system item, not a client one).

## Tests

The client's bilingual window suite gained a real-data scenario (long titles with emoji, skin tones
and ZWJ sequences, every row icon at once, 999+ badges, long senders and previews, right-to-left text,
missing and slow pictures, a big group, a pinned link, a long history) whose pictures go through the
production worker, and two layout-checker rules: ROW (Telegram Desktop's name line and preview
separator) and THEME (no classic scroll bar control; every chrome pixel that is not drawn content has
a palette colour). Run on the code before this change, the new tests found 0 of 12 pictures shown,
no chat-type icon, no weekday date and 1416 layout findings per language (644 ROW, 772 THEME). After
the change: 12 of 12 pictures, 0 findings in 439 frames per language, sanitizer and plain builds.

## Sources

- Telegram Desktop `dev` at 9918118a04f4:
  [dialogs_layout.cpp](https://github.com/telegramdesktop/tdesktop/blob/9918118a04f4e7f26649516980f789e89161179d/Telegram/SourceFiles/dialogs/ui/dialogs_layout.cpp),
  [dialogs.style](https://github.com/telegramdesktop/tdesktop/blob/9918118a04f4e7f26649516980f789e89161179d/Telegram/SourceFiles/dialogs/dialogs.style),
  [dialogs_entry.cpp](https://github.com/telegramdesktop/tdesktop/blob/9918118a04f4e7f26649516980f789e89161179d/Telegram/SourceFiles/dialogs/dialogs_entry.cpp),
  [format_values.cpp](https://github.com/telegramdesktop/tdesktop/blob/9918118a04f4e7f26649516980f789e89161179d/Telegram/SourceFiles/ui/text/format_values.cpp)
  (FormatDialogsDate).
- lib_ui `master` at 076f74b8e2ba:
  [widgets.style](https://github.com/desktop-app/lib_ui/blob/076f74b8e2baa83d3fdddd79da98cfb97a190ea8/ui/widgets/widgets.style)
  (defaultScrollArea),
  [colors.palette](https://github.com/desktop-app/lib_ui/blob/076f74b8e2baa83d3fdddd79da98cfb97a190ea8/ui/colors.palette)
  (scroll bar, pinned bar, compose area and chat-list icon colours).
