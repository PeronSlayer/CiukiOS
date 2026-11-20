# fx-idlework2: the idle session is event-driven (2026-11-20)

Directive `docs/directives/fx-idlework2.md`, completing fx-idlework
(`docs/validation/fx-idlework.md`). No QEMU, image build or hardware run was
made for this item; the evidence below is host replays of production code.

## Sources

| Topic | Windows 98 behaviour (primary source) | CiukiOS before | CiukiOS after |
| --- | --- | --- | --- |
| Power status | VPOWERD/OnNow broadcasts `WM_POWERBROADCAST` `PBT_APMPOWERSTATUSCHANGE` "when ... a switch from battery power to A/C ... when remaining battery power slips below the threshold ... or if the battery power changes by a specified percentage" ([PBT_APMPOWERSTATUSCHANGE](https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmpowerstatuschange)); the power meter and alarms are the taskbar's (Resource Kit `wrkc30_4.htm`, "a new battery meter, low battery alarms") | the desktop read call-73 STATUS, EVENTS and QUERY once a second | `/dev/session` power serial; it moves only for the facts the desktop acts on (AC, lid, ownership/provider/error, shutdown requests, stop latch, per battery presence/unit/state/percent and the 5-minute threshold, EVENTS counters); the APM worker's unchanged polls no longer reach the desktop |
| Screen saver | USER's own idle timer starts it with `WM_SYSCOMMAND` `SC_SCREENSAVE` ("Executes the screen saver application", [WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand)); programs change the policy with SPI calls | the desktop queried the kernel screen policy once a second | the policy query runs when the `/dev/session` screen serial moves (a program's SPI/SC_* request, an external saver, the end of a full-screen owner); the wait carries the saver's and the monitor's idle deadlines |
| Panel brightness keys (T23) | the ThinkPad firmware changes the level; Linux `thinkpad_acpi` watches the NVRAM byte and reports a hot-key event ([thinkpad-acpi](https://www.kernel.org/doc/html/latest/admin-guide/laptops/thinkpad-acpi.html), "hotkey ... NVRAM polling") | the kernel watched NVRAM every 100 ms (fx-26) and the desktop read the record every 200 ms | the desktop waits on the `/dev/session` backlight serial; the kernel's NVRAM watch is unchanged (it is the event source) |
| Network tray | NDIS miniports indicate link changes ("indicates that the status of a device's network connection has changed from disconnected to connected", [NDIS_STATUS_MEDIA_CONNECT](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/ndis-status-media-connect)); RNA reports connection events | the tray read `/dev/net` every 2 s of loop turns (`/dev/net` answered POLLNVAL) | `/dev/net` is readable after an adapter or address change; the desktop reads it then |
| Shortcut folders | the shell watches its folders ("A wait on a notification handle succeeds when a change matching the filter conditions occurs in the specified directory or subtree", [FindFirstChangeNotification](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa); FindNextChangeNotification continues), and programs report their changes with [SHChangeNotify](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shchangenotify) | a full rescan on the first loop turn after 60 s | a native `CIUKI_DIR_WATCH` on every root the scan walks (the existing VFS watch registry of fx-gap61 w32r3/w32r4); a change is re-armed at once and scanned after 1 s; the 60 s rescan remains only while a root has no watch |

## ABI (new numbers, all next free in their families on this base)

- Fixed device node `/dev/session`, `st_rdev` 7 (fixed nodes were 1..6), kind
  `PX_SESSION` appended to `enum px_kind`.
- devctl `SESSION_GET_EVENTS` = 0x5301 (family 0x53xx unused before),
  record `struct ciuki_session_events` (32 bytes), `CIUKI_SESSION_VERSION` 1.
- devctl `CIUKI_DIR_WATCH` = 0x4601 (family 0x46xx unused before), record
  `struct ciuki_dir_watch` (24 bytes), `CIUKI_DIR_WATCH_VERSION` 1,
  `CIUKI_DIR_NOTIFY_*` = the VFS (FILE_NOTIFY_CHANGE_*) classes,
  `CIUKI_DIR_WATCH_WIDE` 1.
- `/dev/net` poll readiness (was POLLNVAL); no new record.
- No new system call and no new desktop message.

Contract text: `docs/design/execution-abi.md`, "fx-idlework2 amendment".

## Host evidence

| Replay | Before (fallback path, still used without the device) | After |
| --- | --- | --- |
| `tests/host/desktop/idle_minute_test.c` session scene, T23 model (saver on, APM record, ThinkPad backlight), 600 x 100 ms turns | 299 status wakes, 60 policy queries, 60 power reads, 300 backlight reads a minute | 0 status wakes, 0 queries, <= 1 power and <= 1 backlight read (the 60 s revalidation riding on the clock turn) |
| same, installer screen (Welcome, AutoPlay, message box) and Run caret | not measured before (screen control absent in that scene) | 0 status wakes, 0 queries; the clock's frame and the caret only |
| program's SPI_SETSCREENSAVETIMEOUT (screen serial) | read within 1 s by the poll | exactly 1 query on the next turn |
| AC unplugged / Fn brightness key (power / backlight serial) | read within 1 s / 200 ms | 1 read each on the turn the event ended |
| saver timeout 20 s, no input | 200 wakes on the way | the deadline is the one wake (turn 200) |
| `tests/host/session_power_test.c`, production `power_source.c` | 720 sequence moves an idle hour of 5 s APM polls | 0 serial moves for unchanged polls; one per AC change, percent step, 5-minute crossing, critical flag, event counter, lid change, stop latch; none for thermal/rate/voltage/time drift |
| `tests/host/backlight_test.c` | sequence moves on each report | serial moves only for a changed record (key, SET, answer, method) |
| `tests/host/proc/files_test.c` | — | `/dev/session` namespace/devctl/readiness; `/dev/net` readiness; native directory watch: subtree/non-subtree, pending until re-armed, create/rename/delete/mkdir, last-close removal, validation |

## Records for the T23 (next image)

1. Once per session: `[desktop] session events=active screen=<n> power=<n> backlight=<n>`
   and `[desktop] network events=active`; `...=unavailable fallback=polled`
   means the kernel refused and the former cadence runs.
2. Once per session (and after a profile change): `[desktop] links watch
   roots=<n> watched=<n> unwatched=0 wide=<n> ancestors=<n>`. `unwatched>0`
   keeps the 60 s rescan for that session; `wide>0` names a subtree too large
   to follow exactly (any change of its volume rescans).
3. Idle desktop: no `[desktop] loop` record (fx-idlework); `[desktop] accel`
   once a minute with frames about 1 (clock) plus the caret.
4. Fn brightness keys still show the OSD at once (the kernel NVRAM watch
   `[ec] thinkpad keys ...` records are unchanged).
5. Unplugging AC shows the tray change and `[desktop] power ...` records as
   before, without the 1 s reads.
