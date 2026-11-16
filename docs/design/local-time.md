# Local time, time zone and daylight saving (G1)

Status: implemented in branch `wt/g1` (directive G1, 2026-10-23), host tests
only; not yet qualified on QEMU or the T23. Inventory rows TM-1, TM-2, TM-3,
TB-6, AX-15, FM-2 (dates), CP-4.

## Reference behaviour (Windows 98)

| Topic | Windows behaviour | Source |
| --- | --- | --- |
| Date/Time applet | Control Panel "Date/Time: change date, time, and time zone settings"; two tabs, Date & Time (month calendar, clock, time edit, current zone name) and Time Zone (zone list, "Automatically adjust clock for daylight saving changes") | Windows 98 Resource Kit, ch. 23, Table 23.1 (`build/rskt/wrkc23_2.htm`) |
| System time | The system keeps UTC; SetLocalTime converts with the current zone and daylight-saving setting and needs SE_SYSTEMTIME_NAME | [SetLocalTime](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-setlocaltime) |
| Zone information | GetTimeZoneInformation: Bias, StandardName/Date/Bias, DaylightName/Date/Bias; dates in the "day-in-month" form (wDay 1–5, 5 = last); return UNKNOWN/STANDARD/DAYLIGHT | [GetTimeZoneInformation](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-gettimezoneinformation), [TIME_ZONE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/ns-timezoneapi-time_zone_information) |
| FAT time stamps | FAT records LOCAL time; FindFirstFile/GetFileTime convert with the CURRENT zone and daylight-saving settings; FileTimeToLocalFileTime uses the current bias | [File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times) |
| RTC | PCs set up for Windows keep local time in the battery clock (Windows reads it as local unless `RealTimeIsUniversal`); a daylight-saving change moves the clock | owner's T23 (fx-11 open item, `docs/directives/t23-423b803a-trial-fixes.md`); [Arch wiki, System time](https://wiki.archlinux.org/title/System_time) |
| Auto adjust off | The "Automatically adjust" check box sets `DisableAutoDaylightTimeSet`; the zone then stays in standard time | [BCL team, Exploring Windows time zones](https://learn.microsoft.com/en-us/archive/blogs/bclteam/exploring-windows-time-zones-with-system-timezoneinfo-josh-free) |

POSIX rules: POSIX.1-2024 XBD 8.3 (`TZ`: `std offset dst [offset],start[/time],end[/time]`,
`Mm.w.d`, `Jn`, `n`, default 02:00) and RFC 9636 §3.3.1 (rule hours −167..167).
The bundled zones (`src/kernel/include/ciuki/tzdata.h`, 60 entries) carry the
POSIX footer line of the IANA tz database, release 2026e
(<https://www.iana.org/time-zones>), read from the compiled TZif files.

## CiukiOS model

* **One evaluator.** `src/kernel/lib/tzrule.c` (MIT, no library calls) parses
  rules, gives the offset at a UTC instant, converts wall time to UTC (a
  repeated hour resolves to its first, daylight, occurrence; a skipped hour is
  read in standard time, so 02:30 on the spring day is 03:30 daylight) and
  encodes `system/settings/clock.cfg`. The kernel, libciuki (`tz.c`,
  `tzrule.c`), kernel32 (`time.c`), Setup, libsetup and the tests use it.
* **Kernel time is UTC.** `proc/timezone.c` holds the zone. clock.cfg version
  2: `rtc_local`, `offset_minutes` (standard), `zone`, `tz`, `auto_dst`,
  `rtc_bias_minutes` — the offset of the local time the RTC holds now.
  Version 1 files (f9-04b) are read as a fixed offset. Boot reads RTC − bias,
  so a change that happened while the machine was off is read correctly.
* **The RTC follows local time.** Every change of zone, clock or daylight
  period rewrites the RTC (local time when `rtc_local`) and the bias; the
  configuration is written first and restored if the RTC write fails. The
  daylight-saving check runs on every `GET` (the desktop asks once a second);
  a move sets `ADJUSTED` and the desktop shows "CiukiOS has adjusted your
  clock for daylight saving changes." once, then acknowledges.
* **Authority.** Setting the clock or the zone needs `time_capability`
  (desktop and Control Panel, the SE_SYSTEMTIME_NAME equivalent). Win32
  SetLocalTime/SetSystemTime without it fail with ERROR_PRIVILEGE_NOT_HELD.
* **Native programs.** libciuki `localtime`, `mktime`, `tzset`, `ctime` and
  `strftime %z/%Z` follow `TZ`; when `TZ` is unset they follow the live system
  zone. The supervisor and the desktop's launchers pass `TZ=<system rule>`
  (the standard part when automatic adjustment is off); the desktop updates
  its own `TZ` when the zone generation changes. Win32 programs get no `TZ`
  so that their C runtime reads GetTimeZoneInformation, as on Windows.
* **FAT.** New stamps are the local time of the running clock (not a CMOS
  read); `stat` converts a stamp to UTC with the rule of its own instant, so
  libc shows the stored wall time in every season. kernel32 converts FAT
  stamps with the current bias, exactly as Microsoft documents for
  FindFirstFile/GetFileTime, so FileTimeToLocalFileTime returns the stored
  stamp. The DOS file API sees the stored stamp unchanged.
* **DOS VMs.** INT 1Ah AH=02h/04h and the CMOS clock registers (ports 70h/71h,
  read-only: 00h–09h, 0Ah–0Dh, 32h) give the system local time; the BIOS tick
  count starts at the local time of day. CiukiDOS's CLOCK$ reads them, so
  INT 21h 2Ah/2Ch agree. INT 1Ah AH=03h/05h (DOS TIME/DATE) move that VM's
  clock only (`time_offset`): a DOS program cannot change the system clock.
* **Win32.** GetLocalTime evaluates the rule at the instant; GetTimeZoneInformation
  returns the Windows key names of the bundled zone ("W. Europe Standard
  Time"), Bias/DaylightBias and the day-in-month dates (a change after 24:00,
  Egypt's `/24`, is reported as 23:59:59.999); UNKNOWN (0) with zero dates
  when the zone has no daylight time or automatic adjustment is off.
* **Date/Time Properties** (`apps/control/datetime.inc`): opened from Control
  Panel, the tray clock's right-click menu and a double-click on the tray
  clock. Apply sets the zone first, then the local date and time.
* **Setup.** The zone list is the bundled list; an Italian keyboard selects
  Europe/Rome until the user picks a zone. SETUP.INF `TimeZone=` accepts a
  bundled IANA id or the old fixed `+hh:mm`. Setup writes clock.cfg version 2
  and the registry values `System\TimeZone` `OffsetMinutes`, `RTCLocal`,
  `Zone`, `TZ`, `AutoDST`.

## Known gaps

* No `SetTimeZoneInformation`, no WM_TIMECHANGE broadcast to Win32 windows
  after a change, and Win32 programs read the record on each call (no cached
  zone).
* A DOS VM that is running across a daylight-saving change keeps its old
  wall time until it is restarted (its tick count is virtual); the Windows 98
  VM model is the same for DOS sessions that do not reread the RTC.
* No network time synchronisation (TM-3).
* Running native programs keep the `TZ` they were started with; programs
  that leave `TZ` unset follow the system zone at once.
* The bundled list is the IANA rule in force today: historical rule changes
  (before 1996 in the EU) are not represented.

## fx-timezone: locale default and boot migration

The trial evidence is consistent with a missing clock.cfg or an anonymous
zero-offset record; the disk record itself was not supplied. The kernel's
previous fallback treated the local RTC as UTC. Setup also selected its initial
zone from Keyboard alone, ignoring Language=it in an answer file, and switching
keyboards could undo the Italian language default.

Reference checks and implementation decisions:

* Windows 98 Resource Kit ch. 2, `wrkc02_5.htm`, Step Five, includes the time-zone
  step; ch. 3, `wrkc03_2.htm`, puts zone, keyboard and regional settings on the
  Batch 98 Regional Settings page. Appendix D, `wrkappd_1.htm`, Time Zone,
  specifies that an omitted unattended TimeZone preserves the current zone.
  These local primary sources do **not** establish a fresh-install default for
  every Windows 98 language. Microsoft's [current regional default table](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/default-time-zones)
  maps Italy to W. Europe Standard Time; it is corroboration of that mapping,
  not evidence of Windows 98's implementation. CiukiOS uses Rome for Italian
  settings and retains UTC as the geographically neutral English/fallback
  default. Explicit Setup TimeZone answers and user selections take precedence.
  Setup also reads the source system's local calendar through the existing time
  service: with a local RTC, choosing the initial zone reinterprets that same
  wall time. The resulting UTC correction is included in the confirmed install
  transaction even when the user leaves the displayed time untouched. Selecting
  the UTC-RTC checkbox retains the UTC interpretation.
* [TIME_ZONE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/ns-timezoneapi-time_zone_information)
  defines UTC = local + Bias, including StandardBias/DaylightBias. CiukiOS's
  stored offsets have the opposite sign: Rome is +60/+120 minutes, its Windows
  Bias is -60 and DaylightBias is -60. The existing EU rule remains unchanged.
* [SetLocalTime](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-setlocaltime)
  documents UTC internally. [Microsoft's VHD preparation guide](https://learn.microsoft.com/en-us/azure/virtual-machines/windows/prepare-for-upload-vhd-image)
  sets RealTimeIsUniversal=1 for UTC hardware clocks. This is a modern NT
  setting, not a claimed Windows 98 feature. CiukiOS rtc_local=0 is the
  equivalent convention; rtc_local=1 is the Windows local-RTC default.
* Before seeding realtime, load the machine desktop.cfg (regional_locale,
  otherwise ui_language, otherwise keyboard). For a missing clock.cfg or an
  anonymous local-RTC zero-offset record, select the default, derive its bias
  from the RTC wall calendar, persist it, then subtract that bias from realtime.
  Do not write the RTC during migration. Preserve valid named zones, nonzero
  fixed offsets, disabled automatic DST and explicit UTC-RTC conventions.
  Anonymous local +00:00 legacy records cannot distinguish an intentional fixed
  zero offset from an unset default; select Etc/UTC explicitly to retain UTC
  with an Italian locale. A failed configuration write leaves the old
  convention active and is logged; boot retries on the next restart.
* No SNTP service is added in this repair. Windows 98's existing NET TIME
  model is already implemented above. Microsoft's [Windows Time overview](https://learn.microsoft.com/en-us/troubleshoot/windows-server/networking/service-overview-and-network-port-requirements#windows-time)
  describes the later Windows XP service (UDP 123). A new server policy,
  boot-network lifecycle and reply-validation path need separate work; optional
  Internet Time is a follow-up.

## fx-bc Control Panel geographic selector

The Time Zone tab now has a 240 by 120 equirectangular map generated from
Natural Earth 5.1.2 land data and IANA tzdb 2026e representative coordinates
(sources, notices and deterministic generator in `assets/maps/`). Selecting a
location chooses the nearest representative point, with longitude wrapping
at the date line. The exact zone remains selectable from the keyboard-driven
list; its marker and selection stay synchronized. Fixed-offset zones use
their standard meridians. This is a geographic selector rather than a map
of legal zone boundaries. Selection remains a pending edit until Apply;
the existing authority, UTC/local conversion and DST rules are preserved.
Host regression and frame evidence: `docs/validation/fx-bc-cp.md`.

## fx-bc-acc1: NET TIME (TM-3)

Windows 98 synchronises clocks with `NET TIME \\computer [/SET] [/YES]`; the Resource Kit's NETTIME tool
(`third_party/mswin98rskt/NETADMIN/NETTIME.EXE`, "a time-zone independent command-line tool for synchronizing the
time across servers") runs `net time ... /set /y` and then corrects the zone. The CiukiOS Terminal's `NET TIME`
reads the server clock from its SMB negotiate response, as Samba's `net time` does (`source3/utils/net_time.c`,
`cli_servertime`): [MS-CIFS] 2.2.4.52.2 gives SystemTime as a UTC FILETIME, so no zone correction is needed and the
result is independent of both machines' zones (`apps/terminal/nettime.c`, TCP 445 direct hosting, [MS-SMB] 2.1).
`/SET /YES` sets the UTC clock with `CIUKI_TIME_SET_UTC` (administrators); the RTC keeps local time as above. The
terminal has no confirmation prompt, so `/SET` without `/YES` asks the user to repeat the command with `/YES`.
CiukiOS's own SMB server does not yet answer the RAP `NetRemoteTOD` call Windows 98 clients send.

## fx-sntp: Internet Time

The separate [Internet Time service](internet-time.md) now supplies optional
SNTP synchronization, with UTC slew/step, the existing local-RTC transaction,
and an administrator-controlled Internet Time tab. NET TIME remains available.

## fx-clocktz: fresh images and network time

The bare image previously supplied neither desktop.cfg nor clock.cfg. Its
boot migration consequently chose Etc/UTC, even on the Italian trial machine.
SNTP starts enabled when sntp.cfg is absent. Thus the first UTC network sample
replaced a local-RTC calendar interpreted as UTC: 12:45 CET became 11:45 on
the taskbar. This path explains the reported offset; the trial's disk settings
and synchronization log were not supplied, so it is not a measured attribution
for either reported image. The RTC decoder itself makes no zone adjustment.

Research checked for this repair:

* The local Windows 98 Resource Kit, chapter 3 `wrkc03_2.htm`, Regional
  Settings, groups region, keyboard and time-zone selection; appendix D
  `wrkappd_1.htm`, Time Zone, preserves the current zone when an unattended
  answer omits it. Chapter 23 `wrkc23_2.htm`, Table 23.1, identifies Date/Time
  as the tool for changing the zone. These establish user configuration,
  not automatic location inference from an English display language.
* Microsoft's [regional default table](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/default-time-zones)
  maps Italy to W. Europe Standard Time (Rome). This modern table corroborates
  the geographic mapping; it is not a Windows 98 implementation reference.
* [SetLocalTime](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-setlocaltime)
  specifies UTC inside the system, and [TIME_ZONE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/ns-timezoneapi-time_zone_information)
  defines the standard/daylight biases. Retain the existing UTC kernel and
  local-RTC model and Rome's +60/+120 minute rule.
* [RFC 4330, sections 3–5](https://www.rfc-editor.org/rfc/rfc4330)
  defines UTC network timestamps. Do not add a regional correction to the
  SNTP packet; apply the configured zone only when displaying time or writing
  a local RTC. Explicit UTC RTC mode must continue to write UTC.
* Linux's [MC146818 register definitions](https://raw.githubusercontent.com/torvalds/linux/v6.12/include/linux/mc146818rtc.h)
  and [RTC implementation](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/rtc/rtc-mc146818-lib.c)
  confirm BCD/binary and 12/24-hour decoding; neither supplies a geographic
  zone. The existing `fs_rtc_decode` follows those field conventions.

Fresh canonical images now seed desktop.cfg with the Italian region and
English UI, independently of the keyboard. Boot's existing migration resolves
Europe/Rome from that region, persists its seasonal bias and leaves the RTC
untouched. Setup and explicit clock.cfg settings still override this seed.
The mutable settings file is excluded from both SFC and system update payloads,
so updating an installed machine does not replace its regional choices.
No clock.cfg is baked into the image: its RTC bias must come from the calendar
on the target machine, not the build date. Locale fallback for old images
without a region remains neutral UTC; their location cannot be inferred from
the RTC. The fresh-image regional choice is explicit in
`config/desktop-defaults.cfg` and can be changed during provisioning.

When migration cannot persist its RTC convention, or clock.cfg is unreadable
or invalid, network discipline returns EAGAIN before changing either clock or
RTC. This avoids applying a UTC sample to an unresolved local clock. A later
boot retries migration. Manual zone
selection continues through the existing checked persistence/RTC transaction.
Provisioning can independently select language and region with
`scripts/ciuki_language_setup.py --stage <stage> --language en --region it_IT`;
`--region keep` retains the staged region when changing only the language.

Netlog formats the kernel UTC epoch with `Z`; SSH logs use `gmtime` and `Z`.
Their UTC hours intentionally differ from the local taskbar in CET/CEST.
Neither logging path writes the RTC or changes the clock.
