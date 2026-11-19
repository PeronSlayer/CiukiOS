# fx-gap61 g61w32r3 kmisc: SetLocaleInfo, computer name, Toolhelp heaps, COM event character

Written 2026-11-19 (lane g61w32r3, implementer kmisc), host evidence only: no QEMU, image build or
hardware run. Rows: W32-2 (KERNEL32 personality). The decisions 8.5.1 and 8.5.2 of
`docs/validation/fx-gap61-w32core.md` were decided by the lead as proposed there.

## 1. Sources

- Microsoft Learn: [SetLocaleInfo](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-setlocaleinfoa),
  [SetComputerName](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setcomputernamea)
  ("The name is established at system startup, when the system reads it from the registry"),
  [Heap32ListFirst](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-heap32listfirst),
  [Heap32ListNext](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-heap32listnext),
  [Heap32First](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-heap32first),
  [Heap32Next](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-heap32next),
  [HEAPLIST32](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-heaplist32),
  [HEAPENTRY32](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-heapentry32)
  (LF32_FIXED 1, LF32_FREE 2, LF32_MOVEABLE 4; HF32_DEFAULT 1),
  [CreateToolhelp32Snapshot](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-createtoolhelp32snapshot),
  [GetProcessHeaps](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-getprocessheaps),
  [DCB](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-dcb) (XonChar, XoffChar, EvtChar),
  [WaitCommEvent](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-waitcommevent)
  ("If hFile was not opened with FILE_FLAG_OVERLAPPED, lpOverlapped is ignored" and the call blocks),
  [Synchronous and asynchronous I/O](https://learn.microsoft.com/en-us/windows/win32/fileio/synchronous-and-asynchronous-i-o).
- Platform SDK, January 1999 (MSDN mirror):
  [SetLocaleInfo](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/nls_7w1b.htm), "Windows: Requires
  Windows 95 or later", thirty settable LCTYPEs.
- Windows 98 Resource Kit (`build/rskt`): `wrkc31_3.htm` and `wrkc31_5.htm` (HKLM\System\CurrentControlSet\Control\
  ComputerName, "The computer name, which should be set using the Network option in Control Panel"),
  `wrkc02_5.htm` and `wrkc14_3.htm` ("up to 15 characters long, with no blank spaces"; alphanumerics and
  `! @ # $ % ^ & ( ) - _ ' { } . ~`).
- Wine 10.0 (`config/wine-pin.json`): `dlls/kernelbase/locale.c` (`SetLocaleInfoW`, `find_format`,
  `locale_replace_separator`, `set_registry_entry`), `dlls/kernelbase/registry.c` (`GetComputerNameExW`,
  `SetComputerNameExW`, `DnsHostnameToComputerNameExW`), `dlls/kernel32/computername.c` (`GetComputerNameA/W`),
  `dlls/kernel32/toolhelp.c` (the heap-list snapshot is a FIXME and `Heap32ListFirst` a stub returning FALSE;
  `Heap32ListNext`, `Heap32First`, `Heap32Next` do not exist in Wine 10.0, so the heap walk is CiukiOS code over
  the ntdll heap), `dlls/ntdll/unix/serial.c` (`check_events`), Microsoft serial.sys IOCTL_SERIAL_SET_CHARS.

## 2. SetLocaleInfoA/W

Windows 98 settable LCTYPEs (thirty): ICALENDARTYPE, ICURRDIGITS, ICURRENCY, IDIGITS, IFIRSTDAYOFWEEK,
IFIRSTWEEKOFYEAR, ILZERO, IMEASURE, INEGCURR, INEGNUMBER, IPAPERSIZE, ITIME, S1159, S2359, SCURRENCY, SDATE,
SDECIMAL, SGROUPING, SLIST, SLONGDATE, SMONDECIMALSEP, SMONGROUPING, SMONTHOUSANDSEP, SNEGATIVESIGN,
SPOSITIVESIGN, SSHORTDATE, STHOUSAND, STIME, STIMEFORMAT, SYEARMONTH. Wine's additional types (SINTLSYMBOL,
SNATIVEDIGITS, SSHORTTIME, IDIGITSUBSTITUTION) are Vista-era and fail with ERROR_INVALID_FLAGS (1004).

Rules ported from Wine `SetLocaleInfoW`: a NULL string is ERROR_INVALID_PARAMETER (87); the low word of the LCTYPE
selects the value (flag bits ignored); SDATE and STIME replace the separators of the short-date and time-format
pictures (`find_format`, `locale_replace_separator`); ITIME changes the hour field of the time-format picture
between `h` and `H`. Where Wine writes any string, the value is checked against the regional model the Control
Panel edits (`reg_valid`, `reg_consistent`): ERROR_INVALID_PARAMETER for a value the model cannot hold (non-ASCII
text, a thousands separator other than `. , blank`, a grouping other than one size, equal decimal and thousands
symbols, an empty list separator). LCID: the user's regional locale or a default selector; another locale or the
invariant locale is 87. The model holds printable ASCII only.

### Persistence (decision 8.5.1)

- The profile's `Settings\desktop.cfg` belongs to the desktop, which rewrites it whole from memory. New desktop
  protocol request `DESK_REGIONAL` = 122 (v3, no window; `apps/desktop/protocol.h`): field index and a 48-byte
  value. `regional_setting` (apps/desktop/client.c) checks it with `reg_valid`/`reg_consistent`, applies it to
  `d->sh.cfg.regional`, sets `want_save` (the desktop's normal settings save, so its next save keeps the value),
  answers `DESK_V3_RESULT` (0, -EINVAL, -EPERM) and sends `DESK_REGIONAL_CHANGED` = 123 to every v3 connection.
- USER32 owns the desktop connection: private export `CiukiRegionalSet(field, value)` (`sdk/win32/user32/system.c`,
  exported automatically as every stdcall symbol of the DLL) sends the request; `u32_regional_changed` turns 123
  into WM_SETTINGCHANGE (WM_WININICHANGE) with lParam `"intl"` for the process's top-level windows, as Windows does.
- KERNEL32 finds `CiukiRegionalSet` through `GetModuleHandleA("user32.dll")` (it loads USER32 for a console program
  that has not) in `k32_regional_store` (`sdk/win32/kernel32/regional_io.h`). The desktop saves a moment later, so
  `k32_regional` overlays the values just stored (8 slots, dropped when the file shows them or after 5 s): a
  GetLocaleInfo right after SetLocaleInfo sees the new value. No desktop connection: ERROR_SERVICE_NOT_ACTIVE.
- Regional model (`sdk/libciuki/regional_model.h`): nine fields appended after `REG_MEASURE` (so the Control Panel
  tabs keep their ranges): `list`, `lzero`, `negsign`, `mon_grouping`, `possign`, `firstday`, `firstweek`, `paper`,
  `yearmonth` (`REG_FIELDS` 26, `desktop.cfg` keys `regional_<name>`). A file without `regional_mon_grouping`
  keeps the previous behaviour (currency grouping follows the digit grouping). ICALENDARTYPE accepts only 1
  (Gregorian, the only calendar the model has); there is no field for it.
- Control Panel, Regional Settings: Number tab gains Negative sign symbol, Display leading zeroes (`.7`/`0.7`) and
  List separator (Windows 98 Number page); Currency tab gains the digit grouping drop-down. Positive sign, first
  day/week, paper size and year-month have no Windows 98 page; they round-trip untouched. Widget ids moved to 1820 /
  1850 / 1880 blocks (30 fields each).
- GetLocaleInfo reads the new fields (types 0x0c, 0x12, 0x18 own grouping, 0x50, 0x51, 0x1006, 0x100a, 0x100c,
  0x100d); GetNumberFormat and GetCurrencyFormat use the leading-zero and currency-grouping values.

Not done: GetNumberFormat/GetCurrencyFormat do not substitute the negative-sign symbol into their negative forms
(they print `-`); the NT grouping list `3;2;0` cannot be stored (one group size); non-ASCII values.

## 3. GetComputerName and SetComputerName (decision 8.5.2)

- Windows 98 (Resource Kit chapter 31): one name, HKLM\System\CurrentControlSet\Control\ComputerName; SetComputerName
  stores a new name that applies at the next start. `sdk/win32/kernel32/computername.c` (new; Wine kernelbase
  `GetComputerNameExW`/`SetComputerNameExW` structure): `GetComputerNameA/W` read
  `...\ComputerName\ActiveComputerName\ComputerName`, else `...\ComputerName\ComputerName`, from the Win32
  registry service (the w32srv request wire ADVAPI32 uses); the image default `CIUKIOS` when the service cannot
  answer or the value is damaged. Buffer rules from Wine `dlls/kernel32/computername.c` (ERROR_BUFFER_OVERFLOW 111,
  size needed including the NUL). `SetComputerNameA/W` write only `...\ComputerName\ComputerName`; the name is 1 to
  15 characters of the Windows 98 set (alphanumerics and `! @ # $ % ^ & ( ) - _ ' { } . ~`, no blanks), stored upper
  case; anything else is ERROR_INVALID_PARAMETER (Wine would rewrite it; Windows 98 refuses it). A registry refusal
  (access denied for a standard user) and an absent service (1062) reach the caller.
- Single source: the native registry value `System\Identity\ComputerName` (Setup writes it,
  `apps/control/configuration.c`). `apps/w32srv/identity.c` (guest build) runs at each w32srv start
  (`wr_identity_sync`, after the defaults): a stored name that differs from the active one (SetComputerName ran) is
  adopted by `System\Identity\ComputerName`; then ActiveComputerName and ComputerName are both set to the native
  name. A native root that refuses the write keeps its own name (the name is never split).
- The other two copies, recorded precisely (not derived from the identity at boot, and not changed here):
  1. NETWORK.INI `hostname` (kernel network configuration, `src/kernel/net/config.c`, read at boot by the lwIP
     stack): Setup writes it from the same answer once (`apps/control/configuration.c` `network()`); afterwards the
     Control Panel Network page edits it (`apps/control/network.inc`) independently.
  2. The peer server's `ns_config.computer` (`apps/netshare/config.c`): default `CIUKIOS` whatever Setup chose
     (Setup never writes it); the Control Panel provider page edits it (`apps/control/provider.c`) independently.
  Unifying them crosses Control Panel pages, the netshare daemon and the kernel network configuration: the
  network lane's item. Suggested: netshare and the kernel read the active name at start (as w32srv now does) and
  the Network Identification pages write `System\Identity\ComputerName`.
- Programs that read the `COMPUTERNAME` environment variable (`apps/libprint`, NetSurf port, `terminal net use`)
  find it unset in the image (nothing sets it); not changed.

## 4. Toolhelp heap walk (Heap32ListFirst/Next, Heap32First/Next)

- `sdk/win32/kernel32/heaplist.c` (new): the heaps of the process as NT keeps them in PEB.ProcessHeaps: the default
  heap, then every heap `HeapCreate` made and `HeapDestroy` did not destroy (table of 255). `GetProcessHeaps` now
  returns that count and fills up to `count` handles (it returned 1 and the default heap only).
- `CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST, pid)`: the heap list is captured at snapshot time and kept beside
  the kernel snapshot handle (16 snapshots, freed by CloseHandle); bit 1 is not passed to the kernel. HEAPLIST32:
  size 16, `th32HeapID` the heap address, `dwFlags` HF32_DEFAULT for the default heap. `Heap32First`/`Heap32Next`
  walk a heap with the ntdll heap's own `RtlWalkHeap` (segment records skipped): HEAPENTRY32 size 36, `dwAddress` and
  `hHandle` the block data address, `dwBlockSize` its size, LF32_FIXED (busy) or LF32_FREE; a heap id that is not a
  heap of the process is 87, exhaustion 18. LF32_MOVEABLE is never reported (GlobalAlloc moveable blocks are not
  distinguished at heap level).
- Another process's heaps: refused with ERROR_ACCESS_DENIED before any kernel call (as its modules are). Decision
  needed, not invented: `ReadProcessMemory` exists (`W32_S_READ_MEMORY`), but nothing tells a reader where the target
  keeps its heap table. Proposal: the PEB page has room at the NT offsets (`NumberOfHeaps` 0x88, `MaximumNumberOfHeaps`
  0x8c, `ProcessHeaps` 0x90); `heaplist.c` would publish its table there and `CreateToolhelp32Snapshot` for another
  pid would read it (and bounded block headers) with ReadProcessMemory at snapshot time under the caller's
  PROCESS_VM_READ right. That is a layout decision of the kernel-created PEB, left to the lead.

## 5. COM event character and overlapped COM handles

- UART ABI: `COM_SET_CHARS` 0x434f010c and `COM_GET_CHARS` 0x434f010d, record `ciuki_com_chars` (24 bytes:
  `event_char`, `xon_char`, `xoff_char`, `reserved`), a versioned extension beside the 40-byte line record (the ABI
  v1 line record is not changed). Defaults of a lease: event 0, XON 0x11, XOFF 0x13 (serial.sys). The driver raises
  EV_RXFLAG when a received byte equals the event character (also when the input queue is full), only if the mask
  has it (serial.sys). XON/XOFF are stored and returned; the driver has no software flow control, so they only
  round-trip. `SetCommState` sends DCB.EvtChar/XonChar/XoffChar, `GetCommState` returns them (ErrorChar and EofChar 0).
  `COM_SET_CHARS` needs write access. Classified in `tests/host/security/policy_census.py`.
- The kernel refused FILE_FLAG_OVERLAPPED on a COM port (ERROR_NOT_SUPPORTED), so no overlapped COM handle could
  exist and the round-2 overlapped WaitCommEvent ran on handles Windows would block on. The refusal is lifted
  (`src/kernel/proc/win32/files.c`): ReadFile/WriteFile with an OVERLAPPED keep the synchronous file-service
  contract; KERNEL32 (`comm.c`, hooks in `CreateFileA` and `CloseHandle`) remembers the COM handles opened with the
  flag (64 slots, found by name `COMn`/`\\.\COMn` and confirmed by the kernel) and runs WaitCommEvent
  asynchronously only on those; on any other handle the OVERLAPPED is ignored and the call blocks (Microsoft Learn).
  A handle duplicated or inherited is not tracked and waits synchronously.

## 6. Deviations and remaining

See the lane report `build/codex/g61w32r3-kmisc.md` (decisions, QEMU/hardware records to look for).
