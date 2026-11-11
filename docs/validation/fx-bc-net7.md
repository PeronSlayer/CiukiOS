# fx-bc net7: mail and news, address book, Telnet, VT100 and LMHOSTS

Lane `net7` of `docs/directives/fx-bc-round7.md` (rows NW-9, NW-10, NW-6, AX-8,
AX-14). Implemented on 2026-11-11 (time read with `date -Is` before writing)
in `../CiukiOS-wt-fx-bc-net7`. Host evidence only; guest checks are listed at
the end and belong to the lead.

## Sources consulted

Windows 98 behaviour:

- Windows 98 Resource Kit (owner's media, read-only at `build/rskt`):
  `wrkc22_3.htm` (LDAP support, Find People through the Address Book and
  directory services), `wrkc22_4.htm` (using the Address Book),
  `wrkc20_4.htm` (Telnet and the TCP/IP utilities), appendix F
  `wrkappf.htm` (LMHOSTS keywords `#PRE`, `#DOM`, `#INCLUDE`,
  `#BEGIN_ALTERNATE`/`#END_ALTERNATE`, `\0xnn`).
- Microsoft Telnet help (TELNET.HLP of the Windows 95/98-era client, as
  indexed at discmaster.textfiles.com, e.g.
  <https://discmaster.textfiles.com/file/23927/PC%20Gamer%20IT%20CD%2039%201-2.iso/ELINK/CONFIG/ELN98.CAB/TELNET.HLP/TELNET.pdf>):
  Terminal Preferences (Local Echo, Blinking Cursor, Block Cursor, VT100
  Arrows, Buffer Size 25-399, Emulation VT-52 or VT-100/ANSI, Fonts,
  Background Color), per-user settings; "VT100 Arrows" selected uses cursor
  key mode, cleared uses application mode.
- Microsoft, Windows Address Book reference (structures and property tags):
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/wab/-wab-structures>,
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/wab/-wab-multiprofiles>
  (the .wab format of WAB5 equals the IE 4.0x one).
- MS-OXPROPS for the MAPI property IDs (PR_DISPLAY_NAME 0x3001,
  PR_EMAIL_ADDRESS 0x3003, PR_GIVEN_NAME 0x3A06, PR_SURNAME 0x3A11,
  telephone, address and home-page IDs, PR_COMMENT 0x3004, PR_OBJECT_TYPE
  0x0FFE) and PR_CONTACT_EMAIL_ADDRESSES 0x3A56 of `wabtags.h`.
- The .wab layout (16-byte signature, six table descriptors, index table
  type 4000 with record id/offset pairs, the 32-byte record header with the
  live flag and 0x20 marker, the tag list and the per-record property heap,
  multi-valued properties as count/length/elements) from libwab
  (<https://github.com/pboettch/libwab>, `libwab.h`, `libwab.c`, LGPL),
  used as a format description only: no code was copied. Signature
  confirmed by PRONOM fmt/1255
  (<https://www.nationalarchives.gov.uk/PRONOM/fmt/1255>).

Protocols and formats: RFC 5322 (message format, folding, date), RFC 2045,
2046, 2047, 2183, 2231 (MIME, multipart, encoded words, disposition,
parameter values), RFC 1939 and RFC 2449 (POP3, UIDL), RFC 5321, RFC 4954,
RFC 4616 (SMTP, AUTH, PLAIN; LOGIN as deployed), RFC 3977, RFC 2980, RFC 4643
(NNTP, XOVER, AUTHINFO), RFC 4511, RFC 4515, X.690 (LDAPv3, filters, BER),
RFC 2425/2426 and the versit vCard 2.1 specification, RFC 2849 (LDIF),
RFC 4519 (attribute names), RFC 4180 (CSV), RFC 854, 855, 857, 858, 1073,
1091, 1143 (Telnet, options, Q method), the DEC VT100 User Guide
EK-VT100-UG-003 chapter 3 (<https://vt100.net/docs/vt100-ug/chapter3.html>),
ECMA-48, and the DEC parser state diagram
(<https://vt100.net/emu/dec_ansi_parser>).

## Repository state before the lane

- NW-9: Terminal had POP3/SMTP/NEWS command clients; Find People kept a
  three-field `contacts.tsv` (128 contacts). No graphical client, no WAB
  format, no LDAP.
- NW-10: Terminal's TELNET was an NVT line client advertising DUMB; the
  Serial Terminal screen supported a small ANSI subset (no scrolling
  regions, insert/delete, tabs stops, character sets, reports, VT52).
- NW-6: one LMHOSTS line parser; `#INCLUDE` and alternate blocks were
  ignored as comments, `#PRE` and `#DOM` had no effect.

## Decisions and implementation

### NW-9 Mail and News (`apps/mail`, `/Programs/mail`)

- One program in the Outlook Express 5 layout: folder tree (Local Folders
  with Inbox, Outbox, Sent Items, Deleted Items, Drafts and user folders;
  each news account with its subscribed groups), message list with unread
  and attachment icons, preview with From/To/Subject/attachments, and a
  compose view (To, Cc, Bcc or Newsgroups, Subject, attachments, body,
  Send, Save Draft, Attach, Check Names). The New Message window is the
  compose view of the same window (the toolkit has one main window per
  process); this is the only layout difference recorded.
- Store: `<Application Data>/CiukiOS/Mail`, one RFC 5322 file per message,
  atomic writes, per-folder flags, accounts in `accounts.cfg`, POP3 UIDLs
  per account, news group lists, subscriptions and article caches.
  Passwords are never written: they are asked once per session (same
  policy as nw1's network drives).
- Network work runs on a worker thread with deadlines and Stop. POP3
  downloads unseen UIDLs, stores each before `DELE`, and deletes only when
  "Leave a copy on server" is off (deletion takes effect at QUIT). SMTP
  sends the Outbox with EHLO/HELO, AUTH PLAIN or LOGIN when the account
  requires it, removes Bcc from the transmitted copy, dot-stuffs, moves sent
  mail to Sent Items, and never resends a message whose final reply was
  lost (flagged uncertain, the user decides). NNTP lists groups, downloads
  XOVER/OVER headers of the newest 300 articles, fetches bodies on demand,
  authenticates on 480 and posts; a lost post reply is reported as possibly
  posted.
- MIME: multipart/alternative and mixed, nested, base64/quoted-printable,
  ISO-8859-1/15, windows-1252 and UTF-8 to UTF-8, encoded words, RFC 2231
  file names; composition in UTF-8 quoted-printable with base64 attachments
  and encoded-word headers. Reply, Reply All (this account removed), Reply
  Group, Forward with the "Original Message" quote, Add Sender to Address
  Book, Save Attachments (never overwrites).
- Windows Address Book: Find People's `contacts.tsv` becomes version 2
  (version 1 still loads): the WAB fields (names, nickname, company, title,
  department, extra e-mail addresses, five telephones, home and business
  addresses, web pages, notes) travel as key=value pairs, preserved when
  Find People edits a contact; capacity 1024. Import reads the binary .wab
  file (live contacts only; deleted records and distribution lists are
  skipped and counted), vCard 2.1/3.0, LDIF and the Address Book CSV;
  export writes CSV, vCard 2.1 and LDIF. Duplicates (same name and e-mail)
  are skipped. The Address Book panel offers New Contact, Properties,
  Delete, Find People, Import, Export and Send Mail; Check Names and Send
  resolve names and nicknames to addresses.
- LDAP: directory services (Tools > Add Directory Service) are kept in
  `directories.cfg`; Find People searches the Address Book or a directory
  with an LDAPv3 simple bind and a whole-subtree substring search on cn, sn,
  givenName and mail; results can be added to the Address Book. No public
  1998 directory is preconfigured (they no longer exist).

### NW-10 Telnet (`apps/serial/telnet_*`, `/Programs/telnet`)

- The Windows 98 menus: Connect (Remote System, Disconnect, Exit, the four
  most recent hosts), Edit (Copy, Paste), Terminal (Start/Stop Logging,
  Preferences), Help. Connect dialog with Host Name, Port (telnet, daytime,
  echo, qotd, chargen or a number) and TermType (vt100, ansi, vt52).
  Preferences as TELNET.HLP lists them, saved per user; the buffer size
  bounds the scroll-back (PgUp/PgDn, wheel). Logging writes the session
  text without escape sequences.
- Session: RFC 1143 negotiation (no loops); on port 23 the client offers
  DO SGA, WILL TERMINAL-TYPE and WILL NAWS, answers TTYPE SEND with the
  selected type, accepts ECHO and SGA and refuses other options; IAC data
  escaping both ways, CR NUL; local echo only while the host does not echo.
- Fonts and Background Color are not offered: the window uses the system
  monospace face on Telnet's white background. Edit > Copy copies the
  visible screen (there is no mouse selection yet).

### VT100/ANSI/VT52 screen (shared by Telnet and the Serial Terminal, AX-8)

- `apps/serial/screen.c` now implements the VT100 control functions listed
  in its header (scrolling regions, IND/RI/NEL, IL/DL/ICH/DCH/ECH, CHA/VPA,
  tab stops, DECSC/DECRC with attributes and character sets, origin,
  auto-wrap, insert and new-line modes, DECCKM/DECKPAM, G0/G1 with DEC
  special graphics, DECALN, RIS, DA/DECID and DSR/CPR replies), SGR colours
  and underline/blink, and VT52 mode (entered with DECANM reset, ESC Y
  addressing, identify, ESC < back to ANSI). A C0 control inside a sequence
  is executed and the sequence continues (the previous code dropped it).
- Defect class fixed in both programs: arrow keys ignored the emulation and
  the host's cursor-key mode; F1-F4 sent nothing. Both now use
  `screen_key` (ESC [ / ESC O / VT52 forms, PF1-PF4). The Serial Terminal
  sends the terminal's replies (DA, DSR) to the host.
- Form feed: VT100 treats FF as LF (Telnet); the Serial Terminal's ANSI
  mode keeps clearing the screen on FF, as ANSI-BBS hosts expect.

### NW-6 LMHOSTS keywords (`sdk/libciuki/name_wire.h`, `names.c`)

- One scanner used by the SDK resolver and (through `cu_lmhosts_lookup`)
  by the kernel SMB provider: `#INCLUDE` (UNC `\\server\share\file` opened
  as `//server/share/file`, `C:\path` as `/path`, other drives under
  `/mnt/<letter>`; nested at most four deep), `#BEGIN_ALTERNATE` /
  `#END_ALTERNATE` (only the first readable include is used), `#DOM:name`
  (answers `name<1C>`), keywords case-insensitive.
- `#PRE` entries answer before the kernel engine's WINS/broadcast pass in
  every process that resolves through the SDK. A kernel-side preload of the
  shared name cache (as NBTSTAT -R shows on Windows) would need a new
  NetBIOS control and ABI record; it was not added in this lane.

## Host evidence (2026-11-11)

| Check | Result |
| --- | --- |
| `tests/host/desktop/test_mail.py` (model: MIME, store, POP3, SMTP, NNTP, WAB, LDAP; window) | 2 tests OK, ASan/UBSan with `detect_leaks=1`; 9 reviewed frames pinned |
| `tests/host/desktop/test_telnet.py` (session, keys, logging, preferences, worker connect, window) | OK, leak detection on; 4 reviewed frames pinned |
| `tests/host/desktop/test_games.py` serial (existing suite plus VT100/VT52 regressions) | OK; the two pinned modem frames unchanged |
| `tests/host/desktop/test_findnet.py` (version 2 store, batch import) | OK, leak detection on |
| `tests/host/net/test_user_tools.py` name wire (LMHOSTS keywords) | OK |
| `tests/host/desktop/test_icons.py` | OK after `system_icons.py --prepare` |
| `tests/host/desktop/test_desktop.py`, `test_g18_shell.py` | 39 tests OK, 3 skipped (need the canonical build output) |
| `tests/host/l10n/test_l10n.py`, `test_apps.AppsMarking`, `scripts/l10n.py check` | OK; catalogs complete (8163 strings) |
| i686 `ciuki-cc -Wframe-larger-than=4096 -Werror` | 15 units compile (mail 7, people, telnet 3, screen, serial model/view, names) |

All new tests fail on the starting code (the modules, functions and
records they use do not exist there); the changed serial expectations
(F1 as PF1, a C0 control inside a sequence) document VT100 behaviour.
No kernel ABI record was added or changed, so no ABI oracle row is needed.

## Remaining work (not claimed)

- NW-9: SSL/TLS for POP3/SMTP/NNTP, IMAP and HTTP mail, HTML composition,
  the wab32.dll COM API for Win32 programs, Address Book groups
  (distribution lists are skipped on import), Help topics for Mail and News.
- NW-10: Telnet Fonts and Background Color, mouse selection for Copy, a
  Help topic; independent peer qualification.
- NW-6: kernel preload of `#PRE` entries into the shared cache; `#DOM`
  Browser/Logon service.
- AX-8: dialing through tapi32 (the Serial Terminal still uses its Hayes
  path) and `.ht` session interchange: see the handover in the report.
- AX-14: URL shortcuts, the no-script Settings UI, the remaining host
  options and the WshNetwork print/MPR completion: not started (handover).
