# fx-gap61 G3 round 3: AX-2, AX-3, AX-8 and CD-3 (lead decisions on round 2)

Checked on 2026-11-19 against `docs/directives/fx-gap61.md` (in git history) and `docs/validation/fx-gap61-axr2.md`. Host evidence only; no guest, QEMU or image
result is claimed. Report: `build/codex/g61axr3-report.md`. No `abi.h`, SDK header, kernel file, syscall or message number changed.

## Per-row table (before / after)

| Row | Before | After | What changed |
| --- | --- | --- | --- |
| AX-2 WordPad | done (host); Send only to CiukiOS Mail; Paste Special always enabled, no Paste Link | done (host) | File > Send honours the default mail client; Paste Special is dimmed without a pasteable Clipboard; Paste / Paste Link radios, Paste Link dimmed without a Link Source. |
| AX-3 Paint | done (host); Send only to CiukiOS Mail | done (host) | File > Send honours the default mail client. |
| AX-8 HyperTerminal | partial | partial | `.ht`: the format cannot be established from public sources (below); a `.ht` is refused with a reason. |
| CD-3 Print and Page Setup | partial | partial | Unchanged; sidecar `printers.ext` accepted; the Wine `printdlg` gate still needs the lead's integrated tree. |

## Decisions of the lead, as implemented

1. **Send and the default mail client** (Windows: Paint and WordPad call `MAPISendDocuments`,
   [Microsoft Learn](https://learn.microsoft.com/en-us/windows/win32/api/mapi/nc-mapi-mapisenddocuments), which goes to the default MAPI client).
   Paint and WordPad still send `mail --attach=<absolute file>` to the desktop (one validated form, only these two programs). The desktop now
   decides (`mail_send_path`, `d->mail_send`, `apps/desktop/desktop.c`): its links worker (never the event loop) calls `fm_mail_send`
   (`apps/files/sendto.inc`), the same route as Files' Send To (`fm_mail_client`): the client named by `Software\Clients\Mail`, HKCU before HKLM,
   gets an unsent RFC 2045/2046 `.eml` draft with the file as a base64 attachment (`fm_mail_draft`, in the per-user `CiukiOS/Outgoing` folder,
   pruned after a week with the copies) through its `shell\compose\command` or `open` command, or, for a Simple MAPI client (`DLLPath`), the
   selection manifest read by `sendmail.exe`; the command record is started by `ciuki_win32_shell_launch_origin`. With no registered client (or no
   Windows personality: `-ENOENT`, `-ENOSYS`, `-EPIPE`) CiukiOS Mail starts as before with `--attach=`. A registered client that cannot be used
   (`-ENOTSUP`) or a failing draft gives a notice (Italian included), not a silent fall back. The client's registration is re-read after the draft is
   written (as Files does) and the draft is removed on any failure. The apps never see a command line from the registry.
2. **`.ht`** — see the section below.
3. **`printers.ext`**: accepted, nothing to change.
4. **Paste Special** ([OleUIPasteSpecial](https://learn.microsoft.com/en-us/windows/win32/api/oledlg/nf-oledlg-oleuipastespeciala), MFC
   [COleClientItem::CanPaste / CanPasteLink](https://learn.microsoft.com/en-us/cpp/mfc/reference/coleclientitem-class)): Edit > Paste Special is
   dimmed when the Clipboard has none of Embedded Object, Rich Text Format, text, metafile, bitmap or a Link Source; the state follows the system
   Clipboard (`wp_clip_poll` in the idle loop: the Clipboard watch is cached by sequence number, the Link Source is only checked for presence).
   The dialog has the Paste and Paste Link radios of OleUIPasteSpecial; Paste Link is dimmed unless the Clipboard holds a registered `Link Source`
   format WordPad can follow. Edit > Paste itself stays enabled as before (a shortcut must never meet a stale state).
   **Link Source**: the format is `OleSaveToStream` of the source moniker (its CLSID, then `IPersistStream::Save`), then the source CLSID. `apps/wordpad/linksrc.c`
   reads a File moniker, or a Composite moniker whose first member is one, per [MS-OSHARED 2.3.7.8
   FileMoniker](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-oshared/c28c62d7-adc5-4055-85db-d957069965ac)
   (cAnti, ansiLength, ansiPath, endServer, versionNumber 0xDEAD, reserved, cbUnicodePathSize, the optional Unicode path which wins); only a
   drive-absolute path without "." / ".." or empty components is accepted, mapped to the native tree as the COM bridge does (`C:` is the root,
   other drives `/mnt/<letter>`). Paste Link creates the linked object exactly as Insert Object > Create from File with Link does
   (`WP_OBJECT_LINK` through the COM bridge). The CLSID values (`{00000303-0000-0000-C000-000000000046}` File, `...0309...` Composite) are the
   standard OLE class ids; the MS-OSHARED page does not state them, and the stream's outer layout (CLSID then moniker data) is the documented behaviour
   of `OleSaveToStream`. Nothing on this CiukiOS tree publishes a Link Source yet; the Win32 personality's OLE servers would.
5. **Stale tests**: `test_wordpad.test_registration` asserted exact tuples that later rows extended (`for name in (...)` of the shared printing
   sources now also lists `sysinfo` and `serial`; the `-lfont` list also `telnet`; the catalog and Start menu entries moved to the Tango icon names and a
   sixth Start menu field; `program:wordpad` maps to `tango-wordpad`). It now checks what it is for (the program is built, installed in /Programs,
   in the launcher and the Accessories menu, associated with rtf/doc/wri, with printing, fonts and help) with patterns that tolerate list growth.
   `test_terminal.test_registration` failed on the same sixth field of the shell entry; it checks the first five fields. Both pass.
   `desktop.c` included `areatest_desk.h` only under `__i386__` although it uses the weak `desk_areatest_*` unconditionally (client.c includes it
   always, "host builds see NULL"): the include is now unconditional, which makes the host build of the desktop (`shell_launch_test.c`) compile again.

## HyperTerminal `.ht` (AX-8): what was searched and what is missing

Wanted: the byte layout of a HyperTerminal connection file, to read and write it. Searched on 2026-11-19: Microsoft KB
[Q131227](https://jeffpar.github.io/kbarchive/kb/131/Q131227) (".HT files store settings for individual HyperTerminal connections" and the backscroll
buffer; no layout), the Windows 98 Resource Kit text in `build/rskt` (no `.ht` description), Hilgraeve (no public developer document found), the file-extension
sites (fileinfo, filext, file-extension.info: "binary format", header text "HyperTerminal 1.0 -- HyperTerminal data file / Please do not attempt to modify
this file directly" quoted second hand), forum threads (LinuxQuestions: "run strings on it"; the area code "mixed in with the binary data"), and GitHub
for a parser (none). The only link to a real sample (a qsl.net `DR135TP.ht`) is a dead page: it serves an HTML 404, so no real `.ht` file could be
obtained and no layout can be checked against bytes.
Missing, exactly: (a) a specification, or (b) at least several real `.ht` files saved from known settings (port, baud, data/stop bits, parity, flow
control, emulation, phone number, backscroll size, capture/transfer options) to derive and test a field map. Without either, a reader would guess
offsets and a writer would produce files HyperTerminal might misread; neither is implemented. If the owner can supply real `.ht` files, the reader is a
small bounded job in `serial_profile.c`. Meanwhile `serial_profile_load` refuses a path ending in `.ht` with the status line "A HyperTerminal .ht session
cannot be read: its format is not public." (Italian included) and changes nothing; CiukiOS keeps `.cserial`.

## Frames looked at

`wp-paste-special` (re-pinned: Paste and Paste Link radios, Paste Link dimmed, 294 px dialog) and the new `wp-paste-link` (Paste dimmed, Paste Link
selected, "Linked File" row), both rendered as PNG with `CIUKI_FONT_REVIEW` and looked at: no clipping or overlap; the first draft's result line was clipped
and was shortened. The Italian rendering of the new strings was not rendered as a frame (the strings are short: the longest Italian result line is 58 characters
against 380 px; the catalog check, lint and `test_apps` pass).

## Not done (remaining)

- AX-8: `.ht` (above); ZCRESUM against a real peer; a real printer.
- CD-3: the Wine comdlg32 `printdlg` unit needs the core and upstream test PEs (`build/win32/upper` holds only JSON here and in the main tree).
- AX-2, AX-3: guest qualification of Send with a real third-party mail client; nothing publishes a Link Source yet.
- Pre-existing and not touched: `test_desktop.test_shell_launcher` now compiles, runs `--mail-send` and passes up to `test_cd_player_menu`, which
  fails on a stale icon name (`media-optical`, a later icon audit); not part of this group.
