# fx-tapi: TAPI 2.1, Unimodem modems, Dialing Properties and Phone Dialer

Lane ax remainder for the 1.0 beta (owner decision 2026-11-05: every partial
accessories/accessibility row is completed in the beta). Implemented by
Claude while Codex is out of credit; branch `wt/fx-tapi` from `wt/beta-img28`.

## Sources

- Windows 98 Resource Kit (owner's media, extracted read-only to
  `build/rskt`): ch. 21 "Modems and Communications Tools"
  (`wrkc21_1.htm` overview and TAPI/Unimodem summary, `wrkc21_2.htm` modem
  installation, Table 21.1–21.3 modem properties, Phone Dialer, Telephony
  dialing properties, locations, calling cards, area code rules,
  `wrkc21_3.htm` TAPI notes, `wrkc21_4.htm` Diagnostics/More Info and the
  modem log `<modem name>.txt`), ch. 19 `wrkc19_5.htm` (dialing locations
  used by Dial-Up Networking), ch. 23 `wrkc23_2.htm` (Telephony applet),
  ch. 29 `wrkc29_8.htm` (communications architecture: Win32 comm API and
  TAPI, Unimodem as VCOMM driver and TSP, port drivers).
- Microsoft KB 231302 (Windows 98 telephony settings are in the registry:
  `Cards` and `Locations` under `HKCU\...\Telephony`, `Locations` under
  `HKLM\...\Telephony`): <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/231/302.HTM>.
- Microsoft KB 216565 (closed numbering plans of Spain and Italy; country
  dialing rules are built into TAPI, not user data).
- Microsoft TAPI 2.x reference: lineTranslateAddress
  <https://learn.microsoft.com/en-us/windows/win32/api/tapi/nf-tapi-linetranslateaddress>,
  lineGetID ("comm/datamodem" handle plus device name)
  <https://learn.microsoft.com/en-us/windows/win32/api/tapi/nf-tapi-linegetid>,
  lineInitializeEx <https://learn.microsoft.com/en-us/windows/win32/api/tapi/nf-tapi-lineinitializeexa>,
  lineSetCurrentLocation <https://learn.microsoft.com/en-us/windows/win32/api/tapi/nf-tapi-linesetcurrentlocation>,
  MODEMSETTINGS <https://learn.microsoft.com/en-us/windows/win32/api/mcx/ns-mcx-modemsettings>
  (member order); the MDMVOL_/MDMSPKR_ values are those of the mcx.h
  headers (0–2, 0–3; ReactOS <https://doxygen.reactos.org/d8/d33/mcx_8h_source.html>),
  not the MDMSPKRFLAG_ bit values the web page shows.
- ITU-T V.250 (command/online states, `;` returns to command state after
  dialing, any character aborts a dial, result codes) <https://www.itu.int/rec/T-REC-V.250>;
  ITU-T E.164 "Dialling procedures" (national/international prefixes)
  <https://www.itu.int/pub/T-SP-E.164C-2011>.
- Wine 10.0 `include/tapi.h` (structure layouts and constants, adapted into
  `sdk/win32/include/w32/tapi.h`, notice in `sdk/win32/NOTICE.md`),
  `dlls/tapi32/line.c` (registry value names `Name`, `AreaCode`, `Country`,
  `OutsideAccess`, `LongDistanceAccess`, `DisableCallWaiting`, `Flags`,
  `CurrentID`, `NextID`, `LocalRule`, `LDRule`, `InternationalRule`) and the
  pinned `tests/host/win32/wine_specs/dlls/tapi32/tapi32.spec` (export set).
  Wine's tapi32 itself is a stub (lineMakeCall refuses), so no Wine code is
  used.
- Unimodem modem INF format, read from the supplied driver pack
  (`third_party/Ultimate Windows Driver Pack .../UIU/mdmchipv.inf`, not
  copied): `HKR,Init,n`, `HKR,Settings,<name>`, `HKR,Responses,"text",1,<MSS>`,
  `HKR,,Properties` (MODEMDEVCAPS subset), `HKR,,Default` (REGDEVSETTINGS),
  `Hangup`, `Answer`, `Monitor`, `Reset`. The authored test INF follows the
  same syntax with invented model names.

## What was built

- `sdk/win32/tapi32/core_*.c`: freestanding telephony core shared by the DLL,
  Phone Dialer and the host tests. Country rule table (52 countries, TAPI
  E/F/G rules, closed plans), per-user locations and calling cards, the
  canonical-address parser and translation (local / long distance /
  international, toll prefix list, Area Code Rules, calling-card rules with
  the card number masked in the displayable string, tone/pulse, call
  waiting, outside-line access codes, FORCELOCAL/FORCELD/CARDOVERRIDE,
  result flags), Unimodem class keys, Standard Modem Types, "Have Disk"
  INF installation, the AT command builder (Init strings, one Settings
  command from the user's preferences, Extra settings, 40-digit dial parts)
  and the V.250 conversation (dial, partial dial, voice dial with `;`,
  answer, monitor, hang-up with DTR drop and `+++` fallback, identify).
  The dial-string filter never forwards modem command characters.
- `sdk/win32/tapi32/*.c`: tapi32.dll. All 183 entries of the pinned
  tapi32.spec plus `internalConfig` are exported. Line devices are the
  installed modems; one worker thread per modem owns the COM conversation;
  calls report LINE_REPLY, LINE_CALLSTATE (DIALTONE, DIALING, PROCEEDING,
  CONNECTED, DISCONNECTED with BUSY/NOANSWER/NODIALTONE/..., IDLE),
  LINE_CALLINFO, LINE_LINEDEVSTATE (RINGING, TRANSLATECHANGE,
  CONFIGCHANGE), LINE_APPNEWCALL and LINE_REQUEST through the hidden-window
  callback or lineGetMessage events. lineGetID returns a duplicated COM
  handle followed by the modem name ("comm/datamodem"), the port name and
  the line ID; lineGet/SetDevConfig and lineConfigDialogEdit use the Unimodem
  DEVCFG blob; inbound data calls are offered to the owner line (monitoring
  with S0=0) and answered by lineAnswer; the modem log is written per call.
  Unicode (W) entry points return STRINGFORMAT_UNICODE strings.
- Dialogs inside tapi32: Dialing Properties (My Locations, and Telephony
  Drivers from Control Panel), Area Code Rules, Calling Card, modem
  Properties (General, Connection, Advanced Connection Settings, View Log),
  Modems Properties (General with Add/Remove/Properties/Dialing Properties,
  Diagnostics with More Info and Driver), Install New Modem wizard
  (detection on COM1–COM4, Standard Modem Types, Have Disk, port choice,
  first-modem Location Information).
- Assisted Telephony: tapiRequestMakeCall queues per-user requests and
  starts the HandoffPriorities `RequestMakeCall` program (Phone Dialer) when
  no recipient runs; lineRegisterRequestRecipient/lineGetRequest deliver
  them; lineGet/SetAppPriority edit the priority lists; tapiGetLocationInfo.
- Phone Dialer (`apps/accessories/dialer.c`, `dialer_model.c`):
  `C:\WINDOWS\DIALER.EXE`, Start > Programs > Accessories > Communications.
  Number box with the 20 last dialed numbers, keypad, eight speed-dial
  buttons (Program Speed Dial, Edit > Speed Dial), Tools > Connect Using
  (line choice, Line Properties, "Use Phone Dialer to handle voice call
  requests from other programs"), Dialing Properties, Show Log (call log of
  100 entries, dial again, clear), the Dialing status window with Talk and
  Hang Up, and the request recipient for other programs. Settings and log
  are per user under `HKCU\...\Applets\Dialer`.
- Control Panel: Modems and Telephony applets in Connections. Opening one
  starts `/System/Win32/telephon.exe` (`modems`/`telephony`), which shows
  tapi32's sheet, as modem.cpl/telephon.cpl do; `control --panel=modems`
  (Start > Settings) opens only the sheet. Serial Terminal moved into
  Accessories > Communications next to Phone Dialer, as HyperTerminal is in
  Windows 98.
- `scripts/win32/tapi32.py` builds the DLL and the three programs;
  `builtins.py` registers tapi32.dll (no census placeholder) and the
  programs as fixtures; the image builder stages DIALER.EXE and
  telephon.exe.

## Decisions

- Storage: locations and calling cards are per user (HKCU, KB 231302); the
  HKLM Locations key only seeds a user without locations, and the regional
  settings' country seeds a new user with neither. Saving rewrites entries in
  place and removes deleted ones afterwards, so an interrupted save keeps
  the kept entries. Calling-card numbers are kept in the user's own hive,
  never returned by lineGetTranslateCaps (only their digit count) and never
  shown in displayable strings.
- Modems are machine-wide (HKLM class keys, as Unimodem). Installing,
  removing or changing a modem therefore needs an administrator under the
  CiukiOS user security model; the dialogs say so on failure. This is the one
  intended difference from Windows 98, which had no such restriction.
- No predefined carrier calling cards: the 1998 carrier access numbers and
  rules are obsolete and could not be verified; users add their cards with
  their own rules (the dialog documents the E/F/G/H letters).
- CiukiOS has no TAPISRV process: TAPI state is per process. COM port
  ownership is arbitrated by the kernel COM lease (a busy port gives
  LINEERR_RESOURCEUNAVAIL in the LINE_REPLY of lineMakeCall), the request queue is per user in the
  registry (named mutex and event), and lineHandoff reports
  LINEERR_TARGETNOTFOUND because no other process can receive the call.
- Unimodem behaviour is kept where Windows 98 refuses: PBX features return
  LINEERR_OPERATIONUNAVAIL, phone devices are absent (no voice modem with a
  handset), LINEINITIALIZEEXOPTION_USECOMPLETIONPORT fails as Windows 98 has
  no completion ports, lineAddProvider/lineRemoveProvider cannot change the
  single Unimodem provider.
- Dial-Up Networking and Serial Terminal keep their native modem paths; they
  are not rewritten onto tapi32 in this lane (their dialing still uses the
  native Hayes conversation; Dialing Properties are not yet applied to their
  numbers).

## Tests

- `tests/host/win32/tapi/test_tapi.py` (5 tests, ASan/UBSan/LSan):
  core against the V.250 modem fixture; production tapi32 sources over the
  host Win32 model with the authored TAPI client fixture
  (`src/probes/win32_tapi/client.c`, also built as TAPICLIENT.EXE);
  Phone Dialer model; PE exports cover the Wine spec and the programs bind
  existing tapi32 exports; shipping/Control Panel wiring.
- `tests/host/win32/test_kernel_loader.py` import closure now requires
  DIALER.EXE, telephon.exe, TAPICLIENT.EXE and tapi32.dll exports.
- Desktop: `test_icons.py`, `test_devices.py`, `device_manager_test.c`,
  `native_update_model_test.c` updated for the two applets and the program;
  `control-goldens.json` re-recorded for exactly three frames
  (`control-category-4` with Modems and Telephony, new `control-modems` and
  `control-telephony`); `assets/icons/inventory.json` regenerated.

## Review fixes (second commit)

The lead's review of the first commit found eight defects; all are fixed:

1. `/WINDOWS/DIALER.EXE` belongs to the "windows" licence and Setup
   components in `config/cd-components.json` (the CD builder refuses a
   payload without a component), and removing that component also removes
   Phone Dialer's Start menu shortcuts (`apps/control/setup_io.inc`).
2. The modem log never contains a calling-card number: a dial command of a
   call that dials a card is logged as `ATD<number withheld: calling card>`
   (also its echo and every 40-digit part), and any card number elsewhere
   is starred out.
3. The Calling Card dialog's number field is a password edit.
4. lineInitialize reserves its application slot before releasing the lock.
5. The W functions report the UTF-16 upper bound as dwNeededSize also when
   the ANSI result did not fit (lineGetTranslateCapsW, lineGetCountryW,
   lineGetProviderListW); lineGetIDW returns the port name in UTF-16.
6. Caller structures are checked without 32-bit wrap (`size > total ||
   offset > total - size`); LINECALLPARAMS must cover every field read;
   DEVCFG provider offsets cannot wrap.
7. The device worker is the only opener and closer of the COM port and
   publishes the handle under the lock; lineMakeCall therefore reports a
   leased port asynchronously (LINE_REPLY LINEERR_RESOURCEUNAVAIL, as
   TSPI_lineMakeCall completes). Each command runs on a configuration
   snapshot taken under the lock. When tapi_device_stop times out the
   device stays "stopping" (lineOpen gets LINEERR_RESOURCEUNAVAIL, never a
   second worker) and the worker releases it when it ends.
8. INF continuation lines are joined iteratively.

tapi32.dll is now appended last to the builtin store: every other builtin,
including the opengl32/glu32 hashes pinned in `config/wine-upper.json`, is
byte-identical to the parent commit's build.

## Qualification left to the lead

QEMU: start TAPICLIENT.EXE with a modem on a QEMU serial port (or a
socket-backed AT responder) and look for `PASS tapi client` on its console;
open Control Panel > Modems (Install New Modem, More Info) and Telephony,
and Accessories > Communications > Phone Dialer. Hardware: a real external
or internal Hayes modem on a COM port of real hardware.
