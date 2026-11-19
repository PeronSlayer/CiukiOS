# fx-gap61 G1 (w32core): Win32 personality rows W32-2, W32-3, W32-4, MM-10, CD-3, CD-8, CD-9

- **Written:** 2026-11-19 13:56 CET (date checked before writing), worktree `wt/g61w32core` on `efe73e7d0`.
- **Directives:** `docs/directives/fx-gap61.md` (group G1), method `docs/directives/fx-areas.md`.
- **Scope of this pass:** host implementation and host evidence only. No QEMU, image build or hardware run;
  no inventory row is promoted to done (runtime). The runtime check for the self-test is delivered as a
  program (section 5) for `fx-area-selftest` to ship and run.

## 1. Method and how the work was chosen

Each row was read with its validation records (`fx-bc-w32a`, `fx-bc-w32q`, `fx-w32gate8`, `fx-bc-mm`,
`fx-w32exports`, `fx-bc-d3d`, `fx-hlfix` round 3). The substantive gaps that remain in code, as opposed to
runtime qualification, are:

1. **KERNEL32 (W32-2).** `fx-w32exports` made every Windows 98 SE KERNEL32 export loadable, but a large
   class of them are W21 stubs (`ERROR_CALL_NOT_IMPLEMENTED`) although Windows 98 implements them: the
   console screen-buffer API, the NLS enumerations and calendar queries, and the communications
   configuration API. A Windows 98 program that calls them fails on CiukiOS and works on Windows 98.
   `ReadConsoleOutputCharacterA` is in the program census (`docs/design/research/win32-layer-2026-10-14.md`).
   This pass implements these three groups completely (section 2).
2. **Direct3D (MM-10, W32-4).** The rows still said "wined3d/Direct3D still needs integration"; that is
   stale: fx-d3dinteg (`docs/validation/fx-hlfix.md`, round 3, 2026-11-18) stages Wine 9 `wined3d.dll`,
   `d3d8.dll`, `d3d9.dll` and Wine's DirectDraw as `wineddraw.dll` in the image. The real remaining gap is
   that the default (authored) DirectDraw has no Direct3D 1-7 interfaces: such titles reach Direct3D only
   with a `ddraw-wined3d` shim entry. That needs a lead decision (section 6).
3. **Common controls and dialogs (W32-3, CD-3, CD-8, CD-9).** The strict 31-unit Wine UI gate passed with
   only recorded excuses on 2026-11-12 (`fx-w32gate8`). The open items are finding 20 of `fx-userr7`
   (`GetWindowDC` on a top-level window needs the desktop-owned frame: a lead design decision recorded in
   `fx-bc-w32q`) and re-measurement on the integrated tree. No code changed for these rows in this pass;
   none of the functions changed here is called by the Wine shell/control/dialog DLLs (checked with a
   search of `build/external/wine-10.0/dlls/{comctl32,comdlg32,shell32,ole32,oleaut32,riched20,shlwapi,...}`:
   only two FIXME comments in `oleaut32/vartype.c` mention `GetCalendarInfo`).

## 2. Implemented (W32-2)

### 2.1 Console output readers, scrolling and screen buffers

Sources: Microsoft Learn
[ReadConsoleOutput](https://learn.microsoft.com/en-us/windows/console/readconsoleoutput),
[ReadConsoleOutputCharacter](https://learn.microsoft.com/en-us/windows/console/readconsoleoutputcharacter),
[ReadConsoleOutputAttribute](https://learn.microsoft.com/en-us/windows/console/readconsoleoutputattribute),
[ScrollConsoleScreenBuffer](https://learn.microsoft.com/en-us/windows/console/scrollconsolescreenbuffer),
[CreateConsoleScreenBuffer](https://learn.microsoft.com/en-us/windows/console/createconsolescreenbuffer),
[SetConsoleActiveScreenBuffer](https://learn.microsoft.com/en-us/windows/console/setconsoleactivescreenbuffer);
Wine 10.0 (pinned `build/external/wine-10.0`) `programs/conhost/conhost.c` (`read_output`,
`scroll_output`, `create_screen_buffer`, `screen_buffer_activate`, `destroy_screen_buffer`) and
`dlls/kernelbase/console.c` (the client functions).

- `apps/w32srv/console_protocol.h`: four new private console RPC actions after `W32C_LINEAR`
  (`W32C_READOUT`, `W32C_SCROLL`, `W32C_NEWBUFFER`, `W32C_ACTIVATE`; `W32C_LAST`), the read modes, the
  scroll record and the screen-buffer handle space (`W32C_BUFFER_HANDLE(1..15)`, values 3 modulo 4, so
  never a native standard handle, which is a multiple of 4, nor a kernel object handle). This header is
  private to the personality (no public SDK or `abi.h` change, no syscall or message number).
- `apps/w32srv/console_impl.h`:
  - `read_output` semantics: characters/attributes read linearly and clamped at the buffer end; a start
    outside the buffer reads nothing and succeeds; a cell rectangle is clipped to the buffer and its
    region returned.
  - `scroll_output` ported line for line: clip rectangle clamped to the buffer, invalid scroll/origin
    refused (87), overlap-safe moves, the fill only on uncovered source cells inside the clip.
  - Screen buffers: the active buffer's cells, information, cursor and output mode stay in the console
    record, so the desktop snapshot and every existing path see the active buffer unchanged. Inactive
    buffers are stored records; an output call on an inactive buffer exchanges it in for the call (the
    line editor's anchor stays with the active buffer, where input echoes). A new buffer copies the
    active buffer's size, attributes, window extent and maximum window, cursor 25 % visible at the
    origin, processed output with wrap (Wine `create_screen_buffer`). Closing an inactive buffer destroys
    it; closing the active one defers destruction to the next activation (the active buffer must exist
    for the console window). Fifteen extra buffers per console.
- `sdk/win32/kernel32/console.c`: `ReadConsoleOutputCharacterA/W`, `ReadConsoleOutputAttribute`,
  `ReadConsoleOutputA/W` (both read in chunks so a 160 x 2000 buffer is readable although one reply
  carries 64 KiB), `ScrollConsoleScreenBufferA/W`, `CreateConsoleScreenBuffer`
  (`CONSOLE_TEXTMODE_BUFFER` only, else 87), `SetConsoleActiveScreenBuffer`; `k32_console_handle` knows
  the buffer handles, so `WriteFile`, `GetFileType` and `CloseHandle` route them. ANSI conversions use
  code page 437, as the existing `WriteConsoleOutputA`, so a write/read round trip is exact.

### 2.2 NLS enumerations and calendar queries

Sources: Microsoft Learn
[EnumDateFormats](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-enumdateformatsa),
[EnumDateFormatsEx](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-enumdateformatsexa),
[EnumTimeFormats](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-enumtimeformatsa),
[EnumCalendarInfo](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-enumcalendarinfoa),
[GetCalendarInfo](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-getcalendarinfoa),
[EnumSystemCodePages](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-enumsystemcodepagesa),
[GetCPInfoEx](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-getcpinfoexa),
[CALTYPE](https://learn.microsoft.com/en-us/windows/win32/intl/calendar-type-information);
Wine 10.0 `dlls/kernelbase/locale.c` (`Internal_EnumDateFormats`, `Internal_EnumTimeFormats`,
`Internal_EnumCalendarInfo`, `get_calendar_info`, `Internal_EnumSystemCodePages`).

- `sdk/win32/kernel32/locale.c`, over the existing US English/Italian records and the user's Regional
  Settings overrides:
  - `EnumDateFormatsA/W/ExA/ExW` (short, long, year/month), `EnumTimeFormatsA/W` (0 and
    `TIME_NOSECONDS`): the user's current picture first ("first the user override data", Wine), then the
    locale default and the Regional Settings choices, each once; the callback can stop the enumeration;
    `DATE_USE_ALT_CALENDAR`/unknown date flags 87, unknown time flags 1004, unknown locale 87.
  - `GetCalendarInfoA/W`, `EnumCalendarInfoA/W/ExA/ExW`: Gregorian calendar (the only calendar of both
    locales: `LOCALE_ICALENDARTYPE` 1, `LOCALE_IOPTIONALCALENDAR` 0); day/month names, dates, year/month
    and era from the locale records with user overrides unless `CAL_NOUSEROVERRIDE`;
    `CAL_ITWODIGITYEARMAX` 2029 (the 1930-2029 window Windows 98 uses) for any calendar, as Wine;
    `CAL_RETURN_NUMBER` only for numeric types; the Wine parameter and flag errors.
  - `EnumSystemLocalesW` (same locales as the A form), `EnumSystemCodePagesA/W` (the code pages
    `IsValidCodePage` accepts: 437, 850, 1252, UTF-7, UTF-8), `GetCPInfoExA`.
- `sdk/libciuki/regional_model.h` `reg_pictures_table()`: the Regional Settings picture list now lives in
  the shared model, and `apps/control/regional.inc` uses it, so a program enumerates exactly the choices
  Control Panel offers (Windows fills that page from the same enumerations).

### 2.3 Communications configuration

Sources: Microsoft Learn
[BuildCommDCB](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-buildcommdcba),
[BuildCommDCBAndTimeouts](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-buildcommdcbandtimeoutsa),
[GetCommConfig](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getcommconfig),
[GetDefaultCommConfig](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getdefaultcommconfiga),
[CommConfigDialog](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-commconfigdialoga);
Wine 10.0 `dlls/kernel32/comm.c` (LGPL, ported) and `dlls/kernelbase/file.c` (`GetCommConfig`,
`SetCommConfig`).

- `sdk/win32/kernel32/comm.c`: the device-control-string parser ported from Wine (`COMx[:]` prefix, MODE
  form `96,n,8,1[,x|p]`, keyword form `baud= parity= data= stop= to= xon= odsr= octs= dtr= rts= idsr=`).
  Where Wine records that Windows 9x differs from NT, the Windows 9x behaviour is kept: any COM number
  above 0 is accepted, `DCBlength` is set, a MODE string leaves the flow-control members alone, `idsr=`
  sets `fOutxDsrFlow`. A malformed string changes nothing but `DCBlength` and fails with 87.
  `GetCommConfig`/`SetCommConfig` wrap the existing UART state (PST_RS232, 52-byte `COMMCONFIG`).
  `CommConfigDialogA/W` and `Get/SetDefaultCommConfigA/W` call the port's configuration provider
  `serialui.dll` (`drv*` entry points) as Wine does; without it they fail with 87 (section 7).

`scripts/win32/win98_exports.py`: the 36 names above moved from the stub conventions to `IMPL`, so a
KERNEL32 build that lacks one of them fails.

## 3. Per-row table

| Row | Before (inventory 2026-11-19) | After this pass (host) | Status |
| --- | --- | --- | --- |
| W32-2 kernel32, user32, gdi32, advapi32 | partial; 36 Windows 98 KERNEL32 APIs above were `ERROR_CALL_NOT_IMPLEMENTED` stubs | console readers/scroll/screen buffers, NLS enumerations/calendars/code pages, comm DCB strings/COMMCONFIG/SERIALUI entry points implemented, host-tested with ASan/UBSan/LSan | partial: remaining items in section 7 |
| W32-3 shell32, comctl32, comdlg32, ole32, riched20, shlwapi | partial; strict gate 31/31 with recorded excuses (2026-11-12) | no code change; changed KERNEL32 paths are not called by these DLLs | partial: rerun the strict gate on the integrated tree; finding 20 decision |
| W32-4 multimedia | partial; "Direct3D belongs to fx-bc-big d3d" | note corrected: Direct3D 8/9 and (by shim) 1-7 are integrated (fx-d3dinteg) | partial: section 6 decision, runtime |
| MM-10 DirectX for games | partial; "wined3d/Direct3D still needs integration" | note corrected as W32-4 | partial: section 6 decision, runtime |
| CD-3 Print/Page Setup | partial; printdlg 57 tests no failure (2026-11-12) | no code change | partial: gate rerun on the integrated tree, runtime print |
| CD-8 comdlg32 | partial; filedlg/finddlg/fontdlg/printdlg no failure (2026-11-12) | no code change | partial: gate rerun on the integrated tree |
| CD-9 controls | partial; 31/31 units, recorded excuses | no code change | partial: finding 20 (top-level `GetWindowDC` frame), gate rerun |

## 4. Host evidence (this tree, 2026-11-19)

| Check | Command | Result |
| --- | --- | --- |
| Console engine + client, ASan/UBSan and UBSan, PE CUI fixture | `nice -n 19 python3 -m unittest tests.host.win32.test_console` | 3 tests OK; new lines `PASS ReadConsoleOutput/Character/Attribute and ScrollConsoleScreenBuffer (Wine conhost semantics)`, `PASS CreateConsoleScreenBuffer/SetConsoleActiveScreenBuffer: inactive writes, snapshot, close rules` |
| NLS (production kernel32 harness, ASan/UBSan) | `nice -n 19 python3 -m unittest tests.host.win32.test_kernel32.Kernel32Files.test_f5_20a_kernel32_upper_entry_points` | OK; `PASS kernel32 upper fx-gap61 NLS enumerations dates times calendars locales code pages` |
| Comm (UBSan; ASan/UBSan/LSan) | `nice -n 19 python3 -m unittest tests.host.win32.test_hlutils` | 6 tests OK; `PASS BuildCommDCB/...`, `PASS GetCommConfig/SetCommConfig and the SERIALUI provider entry points` |
| Export obligations (builds the KERNEL32/ADVAPI32 store) | `nice -n 19 python3 -m unittest tests.host.win32.test_w32exports` | 10 tests OK, 1 skip (no canonical image for the closure) |
| Runtime-check program | `nice -n 19 python3 -m unittest tests.host.win32.test_gap61_w32core` | OK; `W32CORE.EXE`, 19 KERNEL32 imports bound to production exports with equal stack bytes |
| Whole kernel32 suite | `nice -n 19 python3 -m unittest tests.host.win32.test_kernel32` | 28 tests, 27 OK, 1 error pre-existing and unrelated: `ntdll-process-exit` link fails, `w32_delay_import` undefined from `sdk/win32/ntdll/ldr_exports.c` (no file of that test changed) |
| Desktop console window, settings | `nice -n 19 python3 -m unittest tests.host.desktop.test_win32_console tests.host.desktop.test_settings_save` | 7 tests OK |
| Desktop taskbar/interaction (include the console protocol) | `nice -n 19 python3 -m unittest tests.host.desktop.test_taskbar tests.host.desktop.test_interaction` | 2 tests OK |
| W32SRV broker/protocol/policy | `nice -n 19 python3 -m unittest tests.host.security.test_win32_broker tests.host.security.test_runtime_protocol tests.host.security.test_policy_coverage` | 18 tests OK |
| Localization (picture list moved) | `nice -n 19 python3 -m unittest tests.host.l10n.test_control_lane tests.host.l10n.test_l10n` | 31 tests OK |
| i386 PE compile, production flags | `clang --target=i686-pc-windows-msvc ... -Werror -c sdk/win32/kernel32/{console,locale,comm,text}.c` | exit 0; stack bytes of every new export equal the pinned Wine `kernel32.spec` |
| Native compile, `ciuki-cc -O2 -Wall -Wextra -Werror` (4 KiB frames) | `apps/control/app.c`, `apps/desktop/{shell,win32_native,settings,wallpaper}.c`, `apps/w32srv/{main,registry}.c`, `sdk/libciuki/locale.c` (with the newlib locale include) | exit 0 each |
| Native-layout classification | `python3 scripts/native_layout_inventory.py --check-classes` | the touched files are classified (fingerprints updated); the gate stays red with 394 unclassified and 46 stale hits in files this pass did not touch (pre-existing) |

## 5. Runtime check for the self-test (fx-area-selftest)

`tests/host/win32/fixtures/w32core_probe.c` builds `W32CORE.EXE` (console subsystem, no CRT, KERNEL32
only; host test `tests/host/win32/test_gap61_w32core.py`). On the trial machine it prints one line per
check and exits with the failure count:

```
W32CORE PASS w32.console_buffers   read back, rectangle read, scroll, second buffer shown 250 ms and hidden
W32CORE PASS w32.nls_enum          date/time format enumeration, two-digit-year window, code pages
W32CORE PASS w32.comm_dcb          MODE string accepted, invalid data bits refused
W32CORE SUMMARY pass=3 fail=0
```

A failing check prints `W32CORE FAIL <id> step=<n> error=<GetLastError>`. The `fx-area-selftest` lane
ships the program (for example `C:\SYSTEM\TESTS\W32CORE.EXE`) and maps the three ids to row W32-2.

## 6. Decision needed: Direct3D 1-7 by default

The authored DirectDraw (`sdk/win32/ddraw`) exposes no `IDirect3D`..`IDirect3D7`; Wine's DirectDraw with
Direct3D 1-7 over WineD3D is selected only by the `ddraw-wined3d` shim, today only for Half-Life's
`hw.dll` (`assets/win32/SHIMS.INI`). A DirectX 5-7 game that uses Direct3D immediate mode and has no shim
entry therefore gets no Direct3D. fx-hlfix round 3 records why Wine's DirectDraw is not the default (a
CPU-drawn flip chain at 640 x 480 exceeds the Savage texture limit). Options for the lead: (a) keep the
per-title shim policy; (b) route only `QueryInterface(IID_IDirect3D*)` of the authored DirectDraw to a
Wine DirectDraw object for the same surface set; (c) make Wine's DirectDraw the default once the flip
chain path presents through the 2D engine. Not changed in this pass.

## 7. Remaining gaps of these rows (not done here)

- KERNEL32 still stubbed although Windows 98 implements them: `FoldStringA/W` (needs the Unicode
  normalization tables: port Wine's NLS normalization data whole, not a subset),
  `FindFirst/Next/CloseChangeNotification` (kernel change notifications), mailslots, `PurgeComm`,
  `WaitCommEvent`, `TransmitCommChar` (kernel COM purge/wait operations), `Heap32ListFirst/Next`,
  `Heap32First/Next` (toolhelp heap snapshot), `SetLocaleInfoA/W` (user Regional Settings write path),
  `SetTimeZoneInformation`, `SetComputerNameA/W`.
- `GetComputerNameA` returns the constant `CIUKIOS` (`sdk/win32/kernel32/time.c`), not the name set in
  Setup/Network Identification (`System\Identity\ComputerName` of the native registry): cross-lane with
  G2 (network identification); not changed here to avoid a conflicting edit.
- CryptoAPI provider (Microsoft Base Cryptographic Provider): ADVAPI32 `Crypt*` still fail with 120;
  porting Wine's `rsaenh` and `advapi32/crypt.c` whole is the method.
- `serialui.dll` is not built or shipped (it is in `config/wine-audit.json`); `CommConfigDialog` and
  `Get/SetDefaultCommConfig` need it.
- USER32/GDI32/WINMM Windows 98 SE export tables (fx-w32exports decision 5).
- Finding 20 of fx-userr7 (top-level `GetWindowDC` and the desktop-owned frame).
- Re-measure the strict 31-unit Wine UI gate on the integrated tree (its PE units need
  `wine_upper.py conformance-build`, not built in this worktree).
- Runtime qualification of every row (self-test, T23).

## 8. Round 2 (lane g61w32r2)

- **Written:** 2026-11-19 18:34 CET (date checked before writing), worktree `wt/g61w32r2` on `f48c6057f`
  (round 1 merged). Host evidence only; no QEMU, image build or hardware run. No inventory row changes
  status: none of W32-2, W32-3, W32-4, CD-8, CD-9, MM-10 works as a whole yet (section 8.6).

### 8.1 Sources

- Windows 98 Resource Kit (`build/rskt`): `wrkc29_8.htm` ("VCOMM is a communications device driver that
  provides protected-mode services allowing Windows-based applications and drivers to use ports and
  modems"), `wrkc24_3.htm` (VCOMM manages all access to communications devices), `wrkc31_5.htm`
  (`TimeZoneInformation`: "Values for time zone settings, which should be set using the Date/Time option").
- Microsoft Learn: [PurgeComm](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-purgecomm),
  [TransmitCommChar](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-transmitcommchar),
  [WaitCommEvent](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-waitcommevent)
  ("If a process attempts to change the device handle's event mask by using the SetCommMask function
  while an overlapped WaitCommEvent operation is in progress, WaitCommEvent returns immediately. The
  variable pointed to by the lpEvtMask parameter is set to zero"),
  [SetCommMask](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setcommmask),
  [SetTimeZoneInformation](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-settimezoneinformation),
  [TIME_ZONE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/ns-timezoneapi-time_zone_information).
- Platform SDK, January 1999 (mirror of the MSDN WINBASE reference):
  [FoldString](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/strings_3rdz.htm) QuickInfo
  "Windows NT: Requires version 3.1 or later. Windows: Unsupported.";
  [SetLocaleInfo](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/nls_7w1b.htm) "Windows:
  Requires Windows 95 or later", the thirty settable LCTYPEs, "Implemented as Unicode and ANSI versions on
  Windows NT".
- Wine 10.0 (pinned `build/external/wine-10.0`): `dlls/kernelbase/file.c` (PurgeComm ->
  IOCTL_SERIAL_PURGE, TransmitCommChar -> IOCTL_SERIAL_IMMEDIATE_CHAR, WaitCommEvent ->
  IOCTL_SERIAL_WAIT_ON_MASK), `dlls/ntdll/unix/serial.c` (`check_events`: EV_BREAK, EV_CTS/DSR/RING/RLSD on
  modem-line changes, EV_ERR on frame/overrun/parity, EV_TXEMPTY when the transmitter empties),
  `dlls/kernelbase/locale.c` (`SetLocaleInfoW`, `locale_replace_separator`, `SetTimeZoneInformation` ->
  `RtlSetTimeZoneInformation`).

### 8.2 Implemented

1. **Communications events, purge and immediate character (W32-2).** Wine has no serial driver to port
   (its `serial.c` maps the IOCTLs to Unix termios); the CiukiOS UART driver is the VCOMM equivalent, so
   the serial.sys request set was added to it:
   - `src/kernel/include/ciuki/abi.h`: devctl commands `COM_PURGE` 0x434f0108, `COM_IMMEDIATE` 0x434f0109,
     `COM_SET_EVENTS` 0x434f010a, `COM_WAIT_EVENT` 0x434f010b (the next free numbers after `COM_CLEAR_ERRORS`
     0x434f0107 in the COM v1 range; no syscall or message number used), `CIUKI_COM_PURGE_*` (= Win32
     `PURGE_*`), `CIUKI_COM_EV_*` (= Win32 `EV_*`), `CIUKI_COM_WAIT_FOREVER`, records `ciuki_com_purge`,
     `ciuki_com_immediate` (16 bytes) and `ciuki_com_event` (24 bytes, field `epoch`), all in
     `tests/host/abi_layout_test.c`; `docs/developer-api.md` regenerated.
   - `src/kernel/drivers/com.c`: an event history per lease as serial.sys keeps it (only masked events are
     recorded; `COM_SET_EVENTS` sets the mask, clears the history and advances the mask epoch, which ends
     a pending wait with no events). Sources: EV_RXCHAR and EV_RX80FULL on reception, EV_ERR on LSR
     overrun/parity/framing and on a full input queue, EV_BREAK on LSR break, EV_CTS/DSR/RING/RLSD on MSR
     deltas, EV_TXEMPTY when the last queued byte leaves. `com_wait_event` polls (timeout 0), waits
     bounded or forever, is cancelled by close, thread termination or process stop. `COM_PURGE`: TXCLEAR
     and RXCLEAR empty the driver queue and reset the UART FIFO (FCR bits 2/1; an 8250/16450 drains RBR),
     TXABORT/RXABORT end pending writes/reads with `-EINTR` (ERROR_OPERATION_ABORTED, 995).
     `COM_IMMEDIATE` (writers only) sends one byte ahead of the queue, under the same CTS flow control; a
     second call while one is pending is refused (`-EBUSY`, ERROR_BUSY). A new lease starts with no mask,
     history or pending byte.
   - `src/kernel/drivers/com_native.c` (native devctl) and `src/kernel/proc/win32/files.c` (`W32_F_COMM`)
     accept the four commands; `COM_WAIT_EVENT` blocks outside `com_control` with no namespace or relay
     lock held, like a COM ReadFile; Win32 `SetCommMask` (file action 4) now also programs the driver mask.
     `tests/host/security/policy_census.py` classifies the four commands (own-session port owner;
     `COM_IMMEDIATE` needs write access).
   - `sdk/win32/kernel32/comm.c`: `PurgeComm` (flags above 15 -> 87), `TransmitCommChar`, `WaitCommEvent`.
     Without an OVERLAPPED the call returns when an event occurs. With one, a recorded event completes it
     at once; otherwise a worker thread waits and completes the OVERLAPPED (`ERROR_IO_PENDING`), as the
     overlapped named-pipe I/O does; `lpEvtMask` is written on completion. The wait is a sequence of
     one-second driver waits that carry the mask epoch, so a SetCommMask between them still ends the call
     with no events, and a CloseHandle during an overlapped wait ends it within a second with
     ERROR_OPERATION_ABORTED and releases the port lease.
   - `scripts/win32/win98_exports.py`: `PurgeComm`, `TransmitCommChar`, `WaitCommEvent` are `IMPL`
     obligations.
2. **SetTimeZoneInformation (W32-2)**, `sdk/win32/kernel32/time.c`: over the kernel time-zone service
   (`CIUKI_TIME_SET_ZONE`, the Date/Time applet's path; the kernel keeps UTC and local time follows, as on
   Windows). A record equal to a zone of the Date/Time list (standard name, bias, daylight bias and both
   transitions) selects that zone; the same zone without transitions selects it with automatic DST off
   (what the Windows 98 applet writes when the box is cleared); any other record becomes an unnamed POSIX
   rule with numeric abbreviations (`<+0545>-5:45`, `<+01>-1<+02>-2,M3.5.0/2,M10.5.0/3`); an absolute
   transition (wYear set) becomes the POSIX `Jn` day. Invalid dates or offsets: 87; without the time
   authority the kernel answers 1314 as for SetLocalTime. `IMPL` obligation.
3. **FoldStringA/W**: Windows 98 does not implement them (January 1999 Platform SDK: "Windows:
   Unsupported"); the existing ERROR_CALL_NOT_IMPLEMENTED export is the Windows 98 behaviour. Recorded in
   `scripts/win32/win98_exports.py`; round 1's "still stubbed" item is closed as conforming.
4. **Runtime check** (`tests/host/win32/fixtures/w32core_probe.c`, `W32CORE.EXE`): `w32.timezone_set`
   (sets the record in force and reads it back identical; non-destructive) and `w32.comm_events` (COM1:
   PurgeComm, SetCommMask, an overlapped WaitCommEvent ended by a mask change with no events; nothing is
   transmitted). A check whose prerequisite is absent prints `W32CORE SKIP <id> reason=no-COM1` or
   `reason=no-time-authority`.

### 8.3 Per-row table (round 2)

| Row | Before (round 1) | After round 2 (host) | Status |
| --- | --- | --- | --- |
| W32-2 | PurgeComm, WaitCommEvent, TransmitCommChar, SetTimeZoneInformation stubbed; FoldString listed as missing | the four APIs implemented end to end (driver, Win32 file service, KERNEL32), host-tested; FoldString confirmed Windows 98-conforming | partial: SetLocaleInfo (decision 8.5.1), computer name (8.5.2), change notifications, mailslots, toolhelp heap walk, CryptoAPI, serialui.dll, USER32/GDI32/WINMM export tables |
| W32-3 | strict gate 31/31 with excuses (2026-11-12) | no change | partial: strict gate rerun on the integrated tree; finding 20 |
| W32-4 | Direct3D 1-7 only by shim | no change | partial: decision 6 |
| CD-8 | no failure in the comdlg32 units (2026-11-12) | no change | partial: gate rerun |
| CD-9 | 31/31 units, recorded excuses | no change | partial: finding 20, gate rerun |
| MM-10 | as W32-4 | no change | partial: decision 6, runtime qualification |

### 8.4 Host evidence (this tree, 2026-11-19, all foreground, `nice -n 19`)

| Check | Command | Result |
| --- | --- | --- |
| UART driver model | `python3 -m unittest tests.host.test_com` | OK; new `PASS COM WaitCommEvent history/mask/cancel, PurgeComm clear+abort, TransmitCommChar ahead of the queue` (ASan/UBSan) |
| COM driver, other fixtures | `python3 -m unittest tests.host.test_serial` | 6 tests OK |
| KERNEL32 comm (UBSan; ASan/LSan) | `python3 -m unittest tests.host.win32.test_hlutils` | 6 tests OK; `PASS PurgeComm, TransmitCommChar and WaitCommEvent (synchronous, overlapped completion and failure)` |
| Win32 file service over a real VFS | `python3 -m unittest tests.host.win32.test_kernel32.Kernel32Files.test_drive_service_on_real_vfs` | OK (SetCommMask driver mask, PurgeComm, blocking WaitCommEvent record, polled wait, size check) |
| Time zones (UBSan; ASan/UBSan) | `python3 -m unittest tests.host.win32.test_kernel32.Kernel32Files.test_timezone_conversions ...test_timezone_i686_exports` | OK; `PASS SetTimeZoneInformation: 60 zones round trip, auto-DST off, unnamed rules, refusals (65 sets)`; 750,812 conversion checks |
| Whole kernel32 suite | `python3 -m unittest tests.host.win32.test_kernel32` | 28 tests, 1 error pre-existing (`ntdll-process-exit` link: `w32_delay_import` undefined, as in round 1) |
| Export obligations / KERNEL32 store | `python3 -m unittest tests.host.win32.test_w32exports` | 10 OK, 1 skip (no canonical image) |
| Runtime-check program | `python3 -m unittest tests.host.win32.test_gap61_w32core` | OK; 28 KERNEL32 imports bound with equal stack bytes |
| ABI oracle | `bash scripts/test/host_kernel_tests.sh --abi` | `abi layout: PASS (4594 target/native contract checks)`, devctl PASS |
| Policy census | `python3 -m unittest tests.host.security.test_policy_coverage` | OK (366 selectors) |
| Win32 file enforcement | `python3 -m unittest tests.host.security.test_file_enforcement` | 5 tests OK |
| Kernel compile, production flags | `clang` with `scripts/build_kernel.py` CFLAGS (`-Wframe-larger-than=4096`) on `drivers/com.c`, `drivers/com_native.c`, `proc/win32/files.c` | exit 0 each |
| i386 PE compile | `clang --target=i686-pc-windows-msvc ... -Werror -c sdk/win32/kernel32/{comm,time}.c` | exit 0; `_PurgeComm@8`, `_TransmitCommChar@8`, `_WaitCommEvent@12`, `_SetTimeZoneInformation@4` = Wine `kernel32.spec` |
| Native layout | `python3 scripts/native_layout_inventory.py --check-classes` | red as before (902 unclassified, 126 stale), no hit in a touched file |

### 8.5 Decisions needed

1. **SetLocaleInfoA/W.** Windows 98 implements it (thirty LCTYPEs, 8.1). The user's values live in the
   profile's `Settings\desktop.cfg`, which the desktop owns and rewrites whole from memory
   (`apps/desktop/desktop.c` `settings_save`), and nothing tells the desktop to reread it except Control
   Panel's `DESK_SETTINGS_RELOAD`. A KERNEL32 write would be reverted by the desktop's next save. Proposed:
   a desktop protocol request for Win32 clients (as SystemParametersInfo's `DESK_INPUT_SETTINGS`) that
   stores regional values through the desktop, plus the regional model fields Windows 98 lets programs set
   and the model lacks (list separator, negative/positive sign, leading zero, currency grouping, first day
   and week, paper size, year/month picture), and GetNumberFormat/GetCurrencyFormat reading them. Touches
   the desktop protocol and Control Panel: lead decision and owner lane.
2. **GetComputerName/SetComputerName** (round 1 decision 3, still open): the name is in three places
   (`System\Identity\ComputerName`, the peer server's `ns_config.computer`, NETWORK.INI `hostname`).
   Windows 98 keeps one (`ComputerName` of the control set; SetComputerName takes effect at restart).
3. Round 1 decisions 6 (Direct3D 1-7 by default) and finding 20 remain.

### 8.6 Remaining gaps after round 2

- KERNEL32: SetLocaleInfo (8.5.1); Get/SetComputerName (8.5.2); `FindFirst/Next/CloseChangeNotification`
  (needs a VFS change-notification service); mailslots (`CreateMailslot`, `Get/SetMailslotInfo`; Windows 98
  supports them; a kernel registry like call 102's); toolhelp `Heap32*` (needs a heap walk of another
  process); EV_RXFLAG (the UART ABI v1 line record stores no event character, as it stores no XON/XOFF).
- WaitCommEvent with an OVERLAPPED on a handle opened without FILE_FLAG_OVERLAPPED completes
  asynchronously (Windows would block); KERNEL32 does not track that flag for COM handles.
- ADVAPI32 CryptoAPI (port Wine `rsaenh` and `advapi32/crypt.c` whole); `serialui.dll` build and ship.
- USER32/GDI32/WINMM Windows 98 SE export tables; strict 31-unit Wine UI gate rerun (W32-3, CD-8, CD-9).
- Runtime: ship `W32CORE.EXE` in fx-area-selftest and map `w32.timezone_set`, `w32.comm_events` to W32-2.
