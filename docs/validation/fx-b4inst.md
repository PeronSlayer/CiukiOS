# fx-b4inst: the five acceptance failures left on B4

Directive: `docs/directives/fx-b4inst.md`. Research and implementation record,
2026-11-27. Host evidence only: no QEMU run, image or hardware result is
claimed here. The failing runs are the lead's `acc-installers` and `acc-t23`
runs on image `f0ef0899…` (commit `649229d24`, B4), profile `qemu-t23`;
their serial logs, results and screens are in `build/codex/evidence/<case>/`.
Passing runs of the same cases on `97a4e40b…` (`785bdf3ce`) and `fa01b1c5…`
(`a83ff0a58`) were read for comparison. The cases to run again are at the end.

## Sources

- [Microsoft Learn, CreateFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea),
  `dwShareMode`: "If this parameter is zero and CreateFile succeeds, the file
  or device cannot be shared and cannot be opened again until the handle to
  the file or device is closed"; value 0 "Prevents other processes from
  opening a file or device if they request delete, read, or write access";
  a conflicting open: "CreateFile would fail and the GetLastError function
  would return ERROR_SHARING_VIOLATION".
- Windows 98 Resource Kit, `wrkc26_4.htm` ("Optimizing File System
  Performance") and `wrkc10_9.htm`: "Disable synchronous buffer commits"
  concerns the file commit API ("written to the disk before returning from a
  call made to the file commit API"). It says nothing about CloseHandle; no
  claim about the duration of a close on Windows 98 is made here.
- [Microsoft Learn, GetUserDefaultLCID](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-getuserdefaultlcid):
  "Returns the locale identifier for the user default locale."
  [Wine 10.0 `dlls/kernelbase/locale.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/locale.c):
  `static LCID user_lcid;`, and the user's registry overrides are read once
  and kept (`struct registry_entry { ...; enum { NOT_CACHED, CACHED, MISSING }
  status; WCHAR data[80]; }`, `locale_return_reg_string`; `set_registry_entry`
  updates the kept value).
- [Microsoft Learn, WM_SETTINGCHANGE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange):
  "When the system sends this message as a result of a change in locale
  settings, this parameter points to the string "intl"."
- [Microsoft Learn, ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow):
  "Sets the specified window's show state"; `nCmdShow` "is ignored the first
  time an application calls ShowWindow, if the program that launched the
  application provides a STARTUPINFO structure."
- [Microsoft Learn, WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand),
  SC_SCREENSAVE: "Executes the screen saver application specified in the
  [boot] section of the System.ini file."
  [PostMessageA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-postmessagea):
  "Places (posts) a message in the message queue associated with the thread
  that created the specified window and returns without waiting for the
  thread to process the message."
- The Diablo shareware `AUTORUN.EXE` and `SETUP.EXE` of the local medium
  (`build/downloads/win32/diablo-shareware/extracted`, never tracked), read
  with objdump: import table, WinMain, window procedure.

## acc-installer-shellexec-dir (run 7c9dd39a)

Evidence. `[win32] start pid=13 exe=D:\COMPAT\SUB\SETUP.EXE` (ShellExecute
found the relative file in lpDirectory) and `[win32] exit pid=13
code=00000000` (the child verified its module name and directory). Between
them: `[win32] file-fail pid=12 ... api=CreateFile ... error=32
path="C:\WINDOWS\TEMP\CC-four.TXT"` and `api=DeleteFile ... error=32`.
COMPAT.LOG is 69 bytes: `FAIL shellexec-dir exit=0 file=absent`, `OK
winexec-gui-child`, `DONE 1`. fx-instmore's change (an empty lpDirectory)
is not on this path: the directory given is not empty.

Cause. The fixture polls GetFileAttributes every 100 ms and reads the file
as soon as its name exists. The child creates it with dwShareMode 0, so
until its CloseHandle every other open is ERROR_SHARING_VIOLATION, on
Windows as here. The child (9 bytes to write) was ready at tick 51884 and
ended after 52345: its create, write and close waited behind the storage
barriers of the desktop's first-logon Start menu seed, still running in this
run (`[storage] barrier task=desktop#50` to 51794; no `start-scan gen=0`
record before the fixture ended). In both passing runs the seed had finished
(`start-scan gen=0 ms=20058` and `ms=15932`) about 5 s before the fixture started
and the child lasted under 35 ms.

Decision. The system's answers are Windows' answers. The fixture waits for
the writer: `read_file` asks the open again while it is refused for sharing,
for 60 s like its other waits; the verdict on the bytes is unchanged and a
writer that never closes is `file=locked`, a failure. The duration of the
first-logon seed (16 to more than 23 s of synchronous barriers after the
first logon of a new image) is recorded as an observation, not changed.

## acc-installer-ghost-studio (run 447c5901)

Evidence. No `client_drop` or `desktop-connection-lost` (fx-instmore's
one-way notifications took effect). The wizard's log has Enter, Enter, Enter,
Tab, Space, Enter on `window=7` (STDUIMainWindow, the backdrop, owner 0),
then Enter only on windows 8 to 11; the run ends on DLG_LICENSE with its
check box unticked (`screen-fail.png`). Window 7 took the focus at about
guest second 134; DLG_LANGUAGE (window 8, owner 7) was shown at about 146. In that
interval and for 70 s before it the process used 66 % of the processor:
`[win32] file-fail ... CreateFile ... error=2
path="C:\CiukiOS\Users\CiukiUser\Settings\desktop.cfg" ... repeated=336`
every 2 s, `file-cost-window-ops ... open=1349 read=1570` per 4 s.

Cause. `k32_regional` (kernel32 `regional_io.h`) opened and read the machine
`desktop.cfg` and asked for the profile's at every call; GetUserDefaultLCID,
GetThreadLocale and every API that resolves LOCALE_USER_DEFAULT call it. The
installer (Delphi) asks for its thread's locale in each string comparison:
about 170 queries a second. The language page therefore appeared 12 s after
the backdrop, and the runner's positional answers (`idle` 4 s) were spent on
the backdrop, which has the pages' title.

Decision. (1) kernel32 keeps what the two files said for 250 ms
(`K32_REGIONAL_FRESH_MS`); the SetLocaleInfo overlay and the sanity checks
apply to each answer as before; SetLocaleInfo drops the snapshot. Windows
answers these queries from memory (sources above). A change made in the
Control Panel reaches a running program at its first query after the
interval. (2) The runner's wizard gets `owned`: with `programs`, keys go
only to a focused window that has an owner in the desktop's window record.
The generated Ghost case sets it; no other case changed.

## acc-installer-blizzard-diablo (run a8bf328f)

Evidence. `SETUP.EXE` now starts `D:\autorun.exe` and exits 0 (fx-instmore's
empty-directory change took effect). autorun creates DIABLO_SETUP hidden
(`[desktop] window pid=13 window=4 ... state=hidden`), then `[win32] window
pid=13 hwnd=00000001 event=show`; no `[desktop] window ... state=shown`
follows and the window is not on the screen. The hung-task dump has its main
thread in one wait without deadline for 115 s. Disassembly: the window is
WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, its procedure answers
WM_GETMINMAXINFO with one fixed size (ptMaxSize, ptMinTrackSize,
ptMaxTrackSize), WinMain calls ShowWindow(hwnd, nCmdShow) and UpdateWindow
right after CreateWindowEx and then loops PeekMessage / WaitMessage.

Cause. The desktop answers DESK_CREATE_WINDOW with a DESK_CONFIGURE (state
hidden) before the RESULT. USER holds events of a window being created and
takes them at its next pump. For a window with its own track sizes the first
placement sends DESK_V3_LIMITS and waits for the answer, pumping, after
ShowWindow has set WS_VISIBLE and before DESK_V3_PLACE is built: the held
CONFIGURE made the window hidden again and the placement said "hidden".
Windows without own track sizes send no LIMITS, build the placement first,
and were not affected.

Decision. While a placement is being prepared and has not left
(`place_unsent`), a DESK_CONFIGURE leaves only its serial: the state and
rectangle sent are the ones the program set, as ShowWindow and SetWindowPos
do on Windows. The desktop's answer to the placement follows it and is
adopted as before.

## acc-installer-dos-pipe (run c9bd0070)

Evidence. `[win32] dos agent pid=13 kind=1`, `[console] desktop: dos run
pid=13 flags=1 result=0` (line 930), `[console] dosbox: pipe ended status=5`,
`[win32] exit pid=13 code=00000005`, `[win32] exit pid=12 code=00000000`:
fx-instexit's work took effect and the fixture passed in the guest.

Cause. The step's expression for the desktop's record took `[user N] ` or no
tag; the record is the desktop's stderr line and carries the kernel's
`[console] ` tag. On B and B2 the agent failed before the record existed, so
the expression had never met it.

Decision. The expression takes `[console] ` as well; everything else it
requires is unchanged (`scripts/test/installer_cases.py dos_run_step`).

## acc-accounts and su-09-lock (run a8bbc68e)

Evidence. Line 1495 `[user 91] [desktop] saver start kind=1 source=command`,
line 1496 `[console] sectest saver result=0`. The passing runs have the two
lines in the other order.

Cause. `sectest saver` posts SC_SCREENSAVE through the kernel's screen
command (`CIUKI_DISPLAY_SCREEN`, action 0xF140) and prints its result; the
desktop starts the saver when it reads the command. Two processes; the
request is posted, as PostMessage of WM_SYSCOMMAND is. The step's ordered
`wait` required sectest's line first.

Decision. Both records stay required. `saver-command` waits for sectest's
line; `saver-start` waits for the desktop's record with `since:
"saver-command"`, so it is found before or after it and never from before
the request. The same change in `tests/suites/sec-users.json` (su-09-lock).

## Class audit of the two suite defects

All `tests/suites/*.json` were scanned. No other expression matches a bare
`desktop: ` line without the `[console] ` alternative. Eight other ordered
waits mix a program's `[console]` line with desktop or logon records; in
each the later record is caused by the earlier one (the desktop's `launch`
record before the program's own output; the desktop's `end-session agreed`
line before the logoff it then requests; the desktop's two restart records
in its own order), and a console line is queued to the serial log inside the
writer's own call (`src/kernel/proc/devnodes.c device_write`), so their order
is the order of the calls. Only the two saver steps ordered the lines of two
independent processes.

## Host verification

`tests/host/test_b4inst.py` (18 tests): the captured records replayed
through the runner's step machine for dos-pipe, the saver steps and the Ghost
wizard; the fixture's own source over a model of the sharing interval
(`tests/host/win32/installers/compat_share_test.c`); the production regional
reader over modeled files (`tests/host/win32/regional_cache_test.c`).
`tests/host/win32/user32/b4inst_test.inc`, in the USER harness: the Diablo
create-then-show sequence with the desktop's answers. Each fails on the
sources before this lane (commands and outputs in
`build/codex/b4inst-report.md`).

## QEMU cases to run again (lead)

`acc-installers`: `acc-installer-shellexec-dir`, `acc-installer-ghost-studio`,
`acc-installer-blizzard-diablo`, `acc-installer-dos-pipe`. `acc-t23`:
`acc-accounts`. `sec-users`: `su-09-lock` (same step change).
