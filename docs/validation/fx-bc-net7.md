# fx-bc net7: mail and news, address book, Telnet, VT100 and LMHOSTS

Lane `net7` of `docs/directives/fx-bc-round7.md` (rows NW-9, NW-10, NW-6, AX-8,
AX-14). Implemented on 2026-11-11 (time read with `date -Is` before writing)
in `../CiukiOS-wt-fx-bc-net7`. Host evidence only; guest checks are listed at
the end and belong to the lead.

## Round 4 (2026-11-11, NW-9 wab32.dll and IMAP folders, AX-14 .wsf and network printing, Help)

Round 4 continued from HEAD `e69f62ca4`. Host evidence only; the guest
checks are listed in `build/codex/fx-bc-net7.md`.

### Sources (round 4)

- WAB COM API: mingw-w64 `wabapi.h` (IWABObject order, `WAB_PARAM`,
  `WABOpen`/`WABOpenEx`, `WAB_DLL_PATH_KEY`), `wabiab.h` (IAddrBook order,
  WAB_RESOLVE_* flags), `wabdefs.h` (IMAPIProp, IMAPIContainer,
  IABContainer, IDistList, IMAPITable orders; SPropValue, SRow, ADRLIST,
  SRestriction layouts; PT_*, MAPI_*, AB_*, CREATE_*, TBL_*, RES_*,
  FL_* constants), `wabcode.h`, `wabtags.h` (PR_DEF_CREATE_*,
  PR_CONTACT_*), `wabutil.h` (IPropData, IPROP_*), all placed in the
  Public Domain (<https://github.com/mingw-w64/mingw-w64/tree/master/mingw-w64-headers/include>);
  mingw-w64 `wab32.def` for the export set (WABOpen, WABCreateIProp,
  WABOpenEx, DllRegisterServer, DllUnregisterServer); Wine 10.0
  `include/mapidefs.h`, `mapitags.h`, `mapicode.h`, `mapiguid.h`
  (IID values, cross-check of every constant). Wine has no wab32.
- MAPI behaviour: Microsoft Learn MAPI reference (IABContainer::CreateEntry:
  duplicate checks happen at SaveChanges, which returns MAPI_E_COLLISION;
  AB_MODIFIABLE; IMAPIProp::GetProps/SetProps; IMAPITable methods;
  MAPIAllocateBuffer/AllocateMore/FreeBuffer).
- One-off entry identifiers: [MS-OXCDATA] 2.2.5.1
  (<https://learn.microsoft.com/en-us/openspecs/exchange_server_protocols/ms-oxcdata/b32d23af-85f6-4e92-8387-53a1950ae7ba>).
- `HKLM\Software\Microsoft\WAB\DLLPath` default
  `%CommonProgramFiles%\System\wab32.dll` (Mozilla bug 464704,
  <https://bugzilla.mozilla.org/show_bug.cgi?id=464704>).
- Windows Script Files: Windows Script Host 5.6 documentation ("Using
  Windows Script Files (.wsf)", the `<package>`, `<job>`, `<script>`,
  `<object>`, `<reference>`, `<resource>` elements, getResource, "Running
  Your Scripts" for `//Job:xxxx` and cscript `//U`); Wine 10.0
  `programs/wscript/main.c` and `host.c` (the pinned host), `dlls/jscript`
  and `dlls/vbscript` (AddTypeLib returns E_NOTIMPL, so `<reference>`
  constants are declared by the host).
- Network printing: Microsoft Learn AddPrinter (level 2, required fields,
  ERROR_PRINTER_ALREADY_EXISTS 1802, ERROR_UNKNOWN_PRINTER_DRIVER 1797,
  ERROR_UNKNOWN_PRINTPROCESSOR 1798), EnumPrinterDrivers, WNetAddConnection2
  (lpLocalName redirects a local device such as LPT1),
  WshNetwork.AddWindowsPrinterConnection (Windows 9x form with the
  optional port, KB 297454).
- IMAP: RFC 3501 6.3.3 CREATE, 6.3.4 DELETE (INBOX cannot be deleted),
  6.3.5 RENAME, 6.3.11 APPEND with a synchronizing literal, 5.1.3 modified
  UTF-7; RFC 6154 `\Sent`; Outlook Express keeps "Sent Items" on the server.

### Decisions and implementation (round 4)

- **wab32.dll** (`sdk/win32/wab32/`, `sdk/win32/include/w32/wab.h`,
  `scripts/win32/wab32.py`): a freestanding PE built like tapi32 and
  appended last in `scripts/win32/builtins.py` (no earlier base moves);
  imports only kernel32 and advapi32. The store is the user's Address
  Book (`<AppData>\CiukiOS\Address Book`, AppData resolved as
  `shell/folders.c` does): `contacts.tsv` version 2 and `groups.tsv`,
  parsed and written with the native rules (field keys, `\n`/`\\` escapes,
  1 KB of details, 1024 contacts, 64 groups of 64 members). Writers take
  the native `.profile-lock` directory (a private directory with
  `owner-<pid>-...` renamed into place; a dead owner's lock is reclaimed);
  files are replaced through `-w32.tmp`/`-w32.bak` because Windows 98
  MoveFileEx cannot replace.
- Entry identifiers: a 36-byte CiukiOS entry id (provider UID
  `CiukiOSWAB-EID01`, kind, FNV-1a of name and address, ordinal among
  equal keys), so an id follows its contact while the name and address
  stay; one-offs use the [MS-OXCDATA] format (ANSI or Unicode).
- Objects: IWABObject (GetLastError, the three buffer methods; Backup,
  Import, Find, VCardDisplay, LDAPUrl, VCardCreate/Retrieve, GetMe/SetMe
  return MAPI_E_NO_SUPPORT), IAddrBook, the single Address Book container
  (also the root, `OpenEntry(0, NULL)`), IMailUser, IDistList and IPropData
  share one property bag (strings kept in UTF-16, returned as PT_STRING8
  or, with MAPI_UNICODE or PT_UNICODE tags, as PT_UNICODE); computed
  properties (entry id, record key, object/display type, search key) are
  refused with MAPI_E_COMPUTED in the problem array. The dialogs (Address,
  Details, NewEntry, RecipOptions) are not provided.
- `WAB_PARAM.szFileName` opens a separate store `<file>.ciukiwab` beside
  the named file, so a program's private book never writes into the
  user's; reading an existing binary `.wab` that way is a remaining item.
- Registry: `HKLM\Software\Microsoft\WAB\DLLPath` =
  `C:\Program Files\Common Files\System\wab32.dll` (component "WAB"
  version 1); the loader binds the builtin by base name.
- **.wsf** (`sdk/win32/wsh_wsf.inc`, adapters in `scripts/win32/wsh.py`):
  a tolerant XML reader (comments, processing instructions, CDATA, raw
  bodies up to the closing tag); one engine per language, started before
  its first block so blocks run in document order; every engine sees the
  other engines' globals (named items with SCRIPTITEM_GLOBALMEMBERS),
  the `<object>` ids, and `getResource`; `<reference>` constants are
  declared in each engine from the type library (`var`/`Const`) because
  Wine's engines return E_NOTIMPL from AddTypeLib. `//Job:id` selects the
  job (case-insensitive), unknown jobs are reported. `.wsf` is registered as
  WSFFile (WSH table version 3 reaches older hives once), and `//H`
  rewrites its Open verb too.
- **//U** (cscript only): redirected Echo output is written as UTF-16LE;
  the console path is unchanged.
- **Spooler** (`sdk/win32/gdi32/printing.c`, forwarded by winspool):
  EnumPrinterDriversA/W list the one installed driver, "CiukiOS native"
  (what GetPrinterDriver and PRINTER_INFO_2 report); AddPrinterA/W add a
  native-spooler printer (text driver, default page or the DEVMODE's)
  under the configuration lock and return a printer handle.
  CiukiCapturePrinterPortA/CiukiPrinterPortCaptureA (gdi32) write and read
  the Capture Printer Port record of the caller's queue (`struct
  cp_capture`, the same record as the Printers folder and the DOS VM print
  capture); a network path without a printer gets one named after the
  path.
- **MPR** (`sdk/win32/mpr/router.c`): WNetAddConnection2 of a print
  resource with LPT1-LPT3 connects to the share and captures the port;
  WNetCancelConnection2("LPT1"), WNetGetConnection("LPT1") and the
  connected/remembered enumerations see the capture. WshNetwork
  AddPrinterConnection and AddWindowsPrinterConnection's optional port use
  it.
- **IMAP** (`apps/mail/imap.c`, `session.c`, `mail_view.c`): a message
  sent by an IMAP account is flagged MAIL_FLAG_UPLOAD in Sent Items and
  appended `(\Seen)` at the next synchronization (oldest first; the flag
  is cleared only after the server's OK, so a failure retries); the Sent
  mailbox is the `\Sent` one, else "Sent Items", "Sent", "Sent Messages"
  or "Sent Mail", else "Sent Items" is created. File > New Folder, Rename
  Folder and Delete Folder act on the server for IMAP nodes (INBOX
  excluded), with names in modified UTF-7; a rename moves the local cache
  folder and a delete removes it, then Send/Receive refreshes the tree.
- **Help**: the "Mail and News" topic describes Secure connection (SSL),
  IMAP accounts and server folders, Rich Text (HTML), groups and wab32.dll,
  in English and Italian, using the Italian UI labels.

- **Builtin store layout**: the offline `wsock32.dll` outgrew its 64 KiB
  census slot (SizeOfImage 0x11000 after this lane's LMHOSTS/NetBIOS work in
  rounds 1-2) and overlapped kernel32, so `scripts/win32/builtins.py`
  refused the store. An authored image that overlaps another builtin after
  its in-place build is now rebuilt after every other builtin; images that
  fit keep their bases (no earlier base moves).

- **Test limits that followed the new rows**: the kernel-loader store test
  pins 56 builtins (wab32 added); the registry's sampled torn-write case
  reloads a hive that every seeded component lengthens and measured 175-234 s
  under ASan here, so its timeout is 600 s (the exhaustive mode keeps 3600 s).

### Host evidence (round 4)

See `build/codex/fx-bc-net7.md` (round 4). Every new check fails on the
starting code: `wab32.dll`, `w32/wab.h`, `wsh_wsf.inc`, `ciuki_job`,
`ciuki_unicode_output`, `AddPrinterA/W`, `EnumPrinterDriversA/W`,
`CiukiCapturePrinterPortA`, `imap_folder`, `imap_encode_name`,
`MAIL_FLAG_UPLOAD`, `MC_RENAME_FOLDER` do not exist there; the old MPR
returned 1200 for LPT1, the old `ciuki_option` refused `//Job:x`, and the
old registry had no `.wsf` or WAB rows.

## Round 3 (2026-11-11, NW-9 TLS/IMAP/groups/HTML, NW-6 boot preload, TAPI test)

Round 3 continued from HEAD `abb609de3`. Host evidence only; the guest
checks are listed in `build/codex/fx-bc-net7.md`.

### Sources (round 3)

- Implicit TLS and STARTTLS: RFC 8314 (ports 993, 995, 465 and the
  preference for implicit TLS), RFC 2595 (POP3 `STLS`, IMAP `STARTTLS`;
  section 3.1: "the client MUST discard cached information about the
  capabilities"), RFC 3207 (SMTP `STARTTLS` advertised in the EHLO reply,
  `220`, EHLO again after the handshake), RFC 4642 (NNTP `STARTTLS`, `382`,
  NNTPS 563), the command-injection class of CVE-2011-0411 (plaintext
  pipelined after the STARTTLS reply).
- Outlook Express behaviour: per-server "This server requires a secure
  connection (SSL)" boxes on the Advanced tab, with the ports set to 995 /
  465 / 993 when they are ticked
  (<https://support.tigertech.net/outlook-express-ssl>,
  <https://www.ibm.com/docs/SSL3L9/user/t_configuring_IMAP_POP_for_Outlook_Express.html>).
- IMAP4rev1: RFC 3501 (2.3.1.1 UIDVALIDITY, 5.1 INBOX, 5.1.3 modified
  UTF-7 mailbox names, 6.2.1 STARTTLS, 6.2.3 LOGIN and LOGINDISABLED,
  6.3.1 SELECT, 6.4.3 EXPUNGE, 6.4.6 STORE `.SILENT`, 6.4.8 UID and the
  `n:*` range that always includes the highest UID, 7.4.2 FETCH items,
  4.3 literals), RFC 4616 (SASL PLAIN for AUTHENTICATE).
- MIME alternatives: RFC 2046 section 5.1.4 (multipart/alternative, plainest
  part first); Outlook Express 5 composes HTML as one `<DIV>` per line.
- Address Book groups: Windows 98 Resource Kit `wrkc22_4.htm` (using the
  Address Book) and the WAB distribution list (`MAPI_DISTLIST`) already read
  by round 1.
- WAB COM API (not implemented, see the handover): mingw-w64
  `wabapi.h` (public domain) gives the IWABObject vtable order (IUnknown,
  GetLastError, AllocateBuffer, AllocateMore, FreeBuffer, Backup, Import,
  Find, VCardDisplay, LDAPUrl, VCardCreate, VCardRetrieve, GetMe, SetMe), the
  `WAB_PARAM` layout and the `WABOpen`/`WABOpenEx` prototypes
  (<https://github.com/mingw-w64/mingw-w64/blob/master/mingw-w64-headers/include/wabapi.h>);
  Wine 10.0 has no wab32 and no WAB headers.
- NetBIOS: Windows 98 Resource Kit appendix F (`#PRE` entries are loaded at
  startup and by `NBTSTAT -R`).

### Decisions and implementation (round 3)

- **One TLS engine and one trust store.** Mail and News links the browser's
  port `sdk/netsurf/port/tls.c` unchanged; the certificate store is the one
  the browser uses (pinned CA anchors generated from
  `third_party/cacert/CACERT.PEM` by the browser build's own `anchors()`,
  the personal Trusted Roots and intermediates of Internet Properties, the
  per-host client certificates). The desktop build compiles the pinned
  BearSSL and the anchors header through `sdk/netsurf/build.py`'s
  `bearssl()` and `anchors()` (`apps/desktop/build_desktop.py mail_tls()`);
  the host tests do the same in `build/host/mail-tls/<hash>`. TLS 1.2 with
  the port's ECDHE suites; the port's rules stay (qualified RTC date, kernel
  entropy, no numeric hosts).
- **Transport seam** (`apps/mail/conn.{c,h}`, `secure.{c,h}`): the line
  transport moved out of `session.c`; a connection is plain or TLS; the
  waits keep the per-reply deadline and the cancel flag. Mail and News
  messages for each TLS verdict (not the browser's HTTPS texts).
- **Security setting per server** (`accounts.cfg` version 2: incoming
  security, outgoing security, IMAP flag; version 1 files load as plain
  POP3): the dialog has Outlook Express's box per server ("Secure connection
  (SSL)"). On the protocol's usual plain port (110, 143, 25, 587, 119) the
  box means STARTTLS, on any other port TLS from the first byte; a server
  that does not accept the upgrade is never used in clear (`-EOPNOTSUPP`).
  Plaintext the server sends after its upgrade reply is refused before any
  credential (`-EPROTO`).
- **IMAP4rev1** (`apps/mail/imap.c`): account type POP3/IMAP in the dialog;
  mailboxes from `LIST "" "*"` (`\Noselect` skipped, INBOX always) are
  cached as `IMAP/<account>/<mailbox>` (`%XX` escapes for `/`, `\`, `%`,
  controls and a leading dot) with `imap.state` (UIDVALIDITY, last UID, UID
  to file and server flags). A synchronization sends local changes first
  (read/replied as `\Seen`/`\Answered` with `STORE .SILENT`, deleted or
  moved-away messages as `\Deleted` then `EXPUNGE`, as Outlook Express with
  "purge deleted messages" on), then applies the server's flags and
  expunges, then `UID FETCH last+1:* (UID FLAGS BODY.PEEK[])`. A new
  UIDVALIDITY discards the cache. LOGIN with quoted strings, AUTHENTICATE
  PLAIN when the server has LOGINDISABLED or the credentials are not
  quotable. Mailbox names are shown decoded from modified UTF-7. Not done:
  APPEND of sent items, creating/renaming server folders.
- **HTML composition**: Message > Rich Text (HTML) / Plain Text (radio
  items); HTML mail is multipart/alternative (plain first, then an HTML
  copy with escaped text, one `<DIV>` per line, `&nbsp;` for runs of
  spaces), inside multipart/mixed when there are attachments. News articles
  stay plain text.
- **Address Book groups** (`apps/mail/groups.c`, `<book>/groups.tsv`):
  New Group on the Address Book panel, groups listed after the contacts
  ("Group, N members"); members typed as names or addresses are resolved
  against the book when saved (an unknown name is refused and named);
  Properties, Delete and Send Mail work on a group; the composer replaces a
  group name in To/Cc/Bcc by its members before resolving.
- **NW-6 boot preload (lead decision, recorded)**: the boot-time `#PRE`
  preload is wired into the SYSTEM logon service, running as SYSTEM, the
  administrator/SYSTEM-only model of Windows 98's `NBTSTAT -R`. It runs
  once per start of the service, retried every 5 s while the network is
  down (at most 12 attempts), and logs `[logon] LMHOSTS #PRE preload: N
  names`. It reads LMHOSTS from the protected system location only:
  `ciuki_netbios_preload_protected()` follows an `#INCLUDE` only when it
  names a file inside `C:\SYSTEM\SETTINGS` (no other drive, no UNC path, no
  `..`). `NBTSTAT -R` run by an administrator keeps following every
  `#INCLUDE` as Windows 98 does.
- **test_tapi**: the dialer row expectation now matches the localized
  launcher row `{"dialer", N_("Phone Dialer"), ...}` (fx-l10n `6eae8dff6`
  is right: Start menu labels are translated) and checks the Italian entry.

## Round 2 (2026-11-11, AX-14, AX-8, NW-6, Help topics)

Round 2 continued the lane after round 1 was committed (HEAD `b6a472f15`).
Host evidence only; guest checks are listed in the report.

### Sources (round 2)

- WSH: Microsoft `CreateShortcut` ("returns either a WshShortcut object or a
  WshURLShortcut object ... stored in memory until you save it to disk with
  the Save method",
  <https://learn.microsoft.com/en-us/previous-versions/xsy6k3ys(v=vs.80)>),
  WshUrlShortcut (<https://learn.microsoft.com/en-us/previous-versions/265a4017(v=vs.80)>),
  the wscript command reference (parameters, and "If you don't specify a
  script or any script arguments, wscript.exe displays the Windows Script
  Host Settings dialog box",
  <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/wscript>),
  the 1998 IIS 4.0 WSH reference and overview (cscript options of WSH 1.0,
  "Running cscript with no parameters" shows the usage, the .wsh file is
  "created in the same directory as the original script" when the Script tab
  of the script's Properties changes, `[ScriptFile] Path=`, `[Options]
  Timeout= DisplayLogo= BatchMode=`;
  <https://discmaster.textfiles.com/file/23478/CHIP_2_98.iso/software/pelne/optionp/iis4_06.cab/iiwshrnc.htm>,
  <https://discmaster.textfiles.com/file/23478/CHIP_2_98.iso/software/pelne/optionp/iis4_06.cab/iiwshovr.htm>),
  "Setting and Customizing Script Properties (.wsh)"
  (<https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/windows-scripting/h8fe3wt9(v=vs.84)>),
  AddWindowsPrinterConnection (Windows 9x/Me form with the driver name,
  <https://learn.microsoft.com/en-us/previous-versions/zsdh7hkb(v=vs.85)>)
  and KB 297454 (the printer is named after the driver; errors 0x80070705 and
  0x8007070A, <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/297/454.HTM>).
  Pinned Wine 10.0 `dlls/wshom.ocx/{shell.c,network.c,wshom.idl}` and
  `programs/wscript/main.c` (read from `build/downloads/wine-10.0.tar.xz`):
  Wine has no IWshURLShortcut and ignores `//nologo`, `//H`, `//S`, `//T`.
- TAPI/HyperTerminal: the TAPI 2.1 call sequence already implemented by
  `sdk/win32/tapi32` (fx-tapi, `docs/validation/fx-tapi.md`): lineInitializeEx,
  lineOpen, lineTranslateAddress, lineMakeCall/lineAnswer, LINE_CALLSTATE,
  lineGetID("comm/datamodem"), lineDrop. HyperTerminal `.ht`: only file
  databases (<https://fileinfo.com/extension/ht>,
  <https://filext.com/file-extension/HT>), a forum note that the format must
  be reverse-engineered, and KB Q131227 (connectoid sizes,
  <https://techshelps.github.io/MSDN/KB/Source/win95x/q131227.htm>); no
  published layout.
- NetBIOS: Windows 98 Resource Kit appendix F (`wrkappf.htm`, LMHOSTS `#PRE`
  entries are loaded into the name cache at start and with `NBTSTAT -R`),
  RFC 1001/1002, the kernel engine `src/kernel/net/netbios.c` (fx-bc-nw3).

### Decisions and implementation (round 2)

- **WshUrlShortcut** (`sdk/win32/wsh_url.inc`, patched into `shell.c` by
  `scripts/win32/wsh.py`): a path ending in `.url` (any case) gives an object
  with FullName (read-only), TargetPath, Load and Save; an existing file is
  loaded, as for `.lnk`. Save writes `[InternetShortcut] URL=` with the
  WritePrivateProfileString placement and keeps every other line
  (`sdk/win32/wsh_ini.h`). No IID for IWshURLShortcut could be verified, so
  none is invented: the object is a late-bound IDispatch without type
  information (what VBScript and JScript use). The URL never becomes a
  ShellLink target.
- **Host options** (`sdk/win32/wsh_options.inc`, `wsh_settings.inc`):
  `//H:CScript|WScript` writes the Open command of VBSFile, JSFile and
  WSHFile (the same strings the WSH component registers) and prints "The
  default script host is now set to ..."; `//?` prints the usage (only the
  switches the host implements, English and Italian); `//D` and `//X` are
  accepted and have no effect because no script debugger is registered;
  `//Job` and `//U` stay unsupported (no .wsf host). Switches given on the
  command line win over a `.wsh` file.
- **Settings without a script**: wscript.exe shows the Windows Script Host
  Settings dialog (an in-memory DLGTEMPLATE: "Stop script after specified
  number of seconds", Seconds 1..32767, "Display logo when script executed in
  command console", OK/Cancel) and stores Timeout and DisplayLogo per user as
  //S does; cscript.exe without parameters shows the usage. The text says
  "command console", never "MS-DOS".
- **.wsh files**: `wscript file.wsh` and `cscript file.wsh` run the script of
  `[ScriptFile] Path=` (relative to the .wsh) with Timeout, DisplayLogo and
  BatchMode; a .wsh naming a .wsh, no Path or a missing script are refused
  with a message. `.wsh` is registered as WSHFile (Open WScript, Open2
  CScript, Edit CiukNote); the WSH component table becomes version 2 so an
  existing hive gains the rows once (`apps/w32srv/defaults.c`).
- **Script page** (`apps/files/script_page.inc`): Files > Properties of a
  `.vbs` or `.js` file has General and Script; OK/Apply writes `script.wsh`
  beside it atomically (temporary file, sync, rename) only when a value
  changed, keeps foreign lines and the file's BatchMode, refuses seconds
  outside 1..32767; Reset to Default restores no limit and the logo. Path is
  the script's Windows spelling (`C:\...`, `X:\...` for `/mnt/x`).
- **WshNetwork printers**: AddWindowsPrinterConnection takes the Windows
  9x/Me form: the driver must be installed (else 0x80070705), the printer is
  added with the driver name as its name and the network path as its port
  (AddPrinterW level 2). CiukiOS's winspool has neither AddPrinterW nor
  EnumPrinterDriversW and MPR refuses an LPT capture (1200), so these calls
  return their provider errors; adding them belongs to the spooler/MPR lanes.
- **AX-8 TAPI calls** (`apps/serial/serial_tapi.{c,h}`,
  `serial_registry.{c,h}`): the Serial Terminal enumerates the Unimodem
  modems as line devices, translates the number with the user's Dialing
  Properties, and a worker thread runs the modem's INF conversation
  (`tc_modem_dial`, or `tc_modem_monitor` then `tc_modem_answer` after RING)
  on the port; on CONNECTED the port is handed to the terminal (lineGetID
  comm/datamodem), on failure the reason is shown (busy, no dial tone, no
  answer, no carrier, error, timeout). Disconnect cancels a call being set
  up (lineDrop). A native program cannot load tapi32.dll, so the same
  freestanding core is linked; its registry callbacks use the w32srv RPC
  (`apps/files/registry_transport.c`), REG_SZ converted between UTF-16LE and
  UTF-8. The previous native Hayes strings (`ATQ0V1E0&D2&C1S0=0`, `ATDT`) are
  removed. Without a modem, Dial says to add one in Control Panel > Modems.
  The phone field accepts canonical numbers (spaces, parentheses, dashes).
  `core_store.c` no longer puts a second `struct tc_modem` on the stack (the
  native build's 4 KiB frame limit).
- **.ht decision**: no verifiable public description of the HyperTerminal
  session format exists, so `.ht` files are neither read nor written; the
  CiukiOS session files remain `.cserial` (versioned text), and Help says so.
- **NW-6 #PRE preload** (`CIUKI_NETBIOS_PRELOAD`, `struct
  ciuki_netbios_preload`, ABI rows in `tests/host/abi_layout_test.c`): the
  engine purges its remote cache and the previous preload, then stores each
  record as a permanent entry (never expires, never evicted, never replaced
  by a network answer); a repeated name keeps its first line. A #PRE line
  without a 16th character gives `<00>` and `<20>`, a quoted 16-character
  name one record, `#DOM:<domain>` the group `<domain><1C>`. The cache grows
  to 64 entries for 32 preloaded records. Only administrators and SYSTEM may
  preload (the cache is machine state). `ciuki_netbios_preload()` (SDK) reads
  LMHOSTS with its `#INCLUDE`/alternate blocks and Terminal `NBTSTAT -R`
  prints "Successful purge and preload of the NBT Remote Cache Name Table.".
  The boot-time call is left to the SYSTEM logon service (security review).
- **Round-1 fix**: `name_wire.h` now calls the LMHOSTS include callbacks as
  `(io->open)(...)`/`(io->close)(...)`; hosts that define `open`/`close` as
  function-like macros (the desktop replay harness) no longer rewrite them.
- **Help**: new topics "Mail and News" (`mail`) and "Telnet" (`telnet`), the
  Serial Terminal topic describes TAPI dialling; English and Italian.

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
