# fx-gap61 G3 round 2: AX-2, AX-3, AX-8 and CD-3 (accessories and Print dialogs)

Checked on 2026-11-19 against `docs/directives/fx-gap61.md` (in git history) (group G3) and `docs/directives/fx-areas.md`. Host evidence only; no guest, QEMU
or image result is claimed. Report: `build/codex/g61axr2-report.md`; the lane reports `build/codex/g61axr2-serial.md` (AX-8) and
`build/codex/g61axr2-print.md` (CD-3) hold their command lists. No kernel file, `abi.h` or SDK header changed: no new syscall or message number.

## Per-row table (before / after)

| Row | Before | After | What changed |
| --- | --- | --- | --- |
| AX-2 WordPad | done (host), three Windows 98 items missing | done (host) | File > Send; Edit > Paste Special; Edit > Object Properties (Alt+Enter); Edit Object and Update Link enabled only on an object; the Print dialog's Selection prints only the selected part. |
| AX-3 Paint | done (host), five Windows 98 items missing | done (host) | File > Print Preview, File > Send, the recent file list, View > Custom Zoom, Show Thumbnail, View Bitmap. |
| AX-8 HyperTerminal | partial | partial | Page Setup and Print of the session, Capture to Printer, ZMODEM Crash Recovery, Help Topics. Open: `.ht` interchange (no public format). |
| CD-3 Print and Page Setup | partial | partial | The native dialogs reach the Windows 98 PRINTDLG/PAGESETUPDLG field set (Status/Type/Where/Comment, Selection, Collate, paper source, sample page, Printer button). Open: the Wine `printdlg` gate re-run (not possible in this tree), runtime print. |

The inventory had a stale duplicate row for AX-2, AX-3 and AX-8 (a merge of two lines); each is now one row.

## Implementation notes and decisions

- **File > Send** (Paint, WordPad). Windows 98 Paint and WordPad call `MAPISendDocuments` ([Microsoft Learn](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisenddocuments)):
  a new message with the document attached. CiukiOS's MAPI client is Mail, so `acc_send_mail` (`apps/accessories/send.c`) asks the desktop for
  `mail --attach=<absolute path>`; Mail opens a Compose window with the file attached and its name as the subject (`mail_compose_attach`).
  The desktop admits this launch only from the `paint` and `wordpad` clients, only for this argument form (absolute path, at most 150 bytes, no control
  characters, quotes, empty, `.` or `..` components): `desk_mail_attach_argument` in `apps/desktop/client.c`, test `test_mail_send`. A saved unchanged
  document goes as the file itself; otherwise a copy is written in the per-user `CiukiOS/Outgoing` folder (Paint: the current format; WordPad: Rich Text
  Format, or text for a text document), the document, its name and state untouched; copies older than a week are pruned (`acc_send_prune`).
  **Decision for the lead:** a third-party default mail client of `Software\Clients\Mail` (the Files Send To route) is not used by these two programs.
- **Edit > Paste Special** ([OleUIPasteSpecial](https://learn.microsoft.com/en-us/windows/win32/api/oledlg/nf-oledlg-oleuipastespeciala),
  MFC [COlePasteSpecialDialog](https://learn.microsoft.com/en-us/cpp/mfc/reference/colepastespecialdialog-class)): the list "As" shows the forms the
  Clipboard holds now (Embedded Object, Rich Text Format, Unformatted Text, Picture (Metafile), Device Independent Bitmap) with the Result line.
  Paste Link and Display As Icon are not shown: the CiukiOS Clipboard carries no link source format. The item is always enabled; an empty Clipboard
  says so (MFC disables it from the Clipboard state; the Edit menu has no per-open hook here).
- **Edit > Object Properties** (MFC [COlePropertiesDialog](https://learn.microsoft.com/en-us/cpp/mfc/reference/colepropertiesdialog-class)): General
  (Type, Size, Location), View (scale width and height in percent 1..1000, Reset, original size), Link (source, Automatic or Manual, Update Now) for a
  link. "Display as icon" is not offered (the document model has no icon aspect). The change is one undoable edit (`pic_clone` + `link_replace`).
- **Paint**: Print Preview draws the page exactly as `cp_submit_image` lays it out (picture fitted to the printable area, aspect kept, from the top left
  margin); the page is the Page Setup of the session or the default printer's. Recent files follow MFC's `CRecentFileList` (four, newest first, a file
  that cannot be opened is removed), stored in `<settings file>.recent` because the settings record is a fixed binary layout. Show Thumbnail is an overlay
  of the picture area (Windows 98 uses a small window); View Bitmap uses the client area below the menu bar (the toolkit's menu bar cannot be hidden).
- **Print Selection in WordPad**: `cp_ui_doc_ex` with `wp_print_prepare2` swaps in the selected slice for the layout; the document is untouched.
- **AX-8, CD-3**: see the lane reports. Sidecar `printers.ext` for the printer Comment and default tray instead of a record bump (the kernel DOS capture
  and the gdi32 bridge read the shared records). `.ht`: unchanged decision of fx-bc-net7 (no public description).

## Frames looked at

Paint (`build/f2-40`, pinned in `paint-goldens.json`): `paint-file-menu`, `paint-view-menu`, `paint-custom-zoom`, `paint-thumbnail`, `paint-view-bitmap`,
`paint-print-preview` (portrait, landscape), `paint-send-failed`; WordPad (`APP_SCREENS`): `wp-paste-special`, `wp-object-properties`, `wp-object-view`,
`wp-object-link`, `wp-send-failed`; Mail: `mail-compose-send`. The Paint and WordPad menus, Custom Zoom, Print Preview, Paste Special and Object
Properties were also rendered with `LC_ALL=it_IT.UTF-8` and the compiled catalogs (scratch harness, not committed): no clipping or overlap. Two defects
found from frames and fixed: the Paste Special result line overlapped the buttons (layout), and two Italian strings were too long for their labels.

## Verification

See the table in `build/codex/g61axr2-report.md`. Pre-existing failures seen at HEAD (not touched here): `test_wordpad.test_registration` and
`test_terminal.test_registration` assert stale strings of `build_desktop.py`, `catalog.h` and `shell.c`.

## Not done (remaining)

- AX-8: `.ht` interchange; ZCRESUM against a real peer; a real printer.
- CD-3: Wine comdlg32 `printdlg` re-run on the integrated tree; runtime print; Selection for Notepad (Windows 98 Notepad has none).
- AX-2, AX-3: guest qualification; original OLE servers.
