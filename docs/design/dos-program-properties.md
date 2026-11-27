# DOS windows and per-program properties (G17)

Properties / Program also offers **Previous versions** beside **Update
CiukiDOS** (fx-dukerestore). The worker lists this user's archived title (or
desktop DOS Box) journals by date, base and size, with pagination. **Restore**
verifies the selected journal and base, keeps displaced active data as BAK,
and retains the explicit selection for subsequent launches. Close DOS windows
before restoring. English and Italian share the same controls and service.
See [recovery validation and evidence](../validation/fx-dukerestore.md).

**fx-dosrebase, owner decision 2026-11-15:** Properties / Program offers
**Update CiukiDOS**, a worker operation that migrates the owner's private C:
files and FAT metadata from a retained base to the current CiukiDOS base.
The old journal is preserved. The same [directive](../directives/fx-dosrebase.md)
supersedes the read-only host D:/E: policy below: user sessions receive native
user file permissions; internal VMs and read-only media remain read-only.
See [the security amendment](user-security-contract.md#84-native-libc-and-dos)
and [implementation record](../validation/fx-dosrebase.md).

The fx-bc round-5 [physical restart and placement contract](#physical-ciukidos-restart-and-outer-placement-fx-bc-round-5)
supersedes the older resident-VM DOS-mode descriptions below.

Researched on 2026-10-23 against the owner's Windows 98 Resource Kit,
chapter 25, `wrkc25_3.htm` (Changing PIF Files, Changing Memory Settings,
batch files and MS-DOS mode), and Microsoft's original Windows 95 Resource
Kit text, [Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM).
The latter is a mirror of Microsoft's text. Clipboard semantics follow
[Microsoft's clipboard documentation](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard)
and [standard formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats).
Wheel semantics follow the primary upstream [CuteMouse Wheel API 1.0](https://github.com/FDOS/mouse/blob/master/wheelapi.txt).

## Expected behaviour and implementation decision

Properties belong to the executable, including programs outside the game
catalogue. Program arguments do not create a different profile. Store a
versioned, bounded private profile in `/system/settings`, with the full
normalised executable key in the record; validate it before reading or
replacing a hash-named file. Save by atomic rename. Missing profiles use the
existing defaults; malformed profiles must never become guest commands.

Provide Program, Font, Memory, Screen and Misc pages with Apply, OK and
Cancel. Command line, working directory and startup batch run on the next
launch. Close on exit, background suspension, QuickEdit, fast pasting,
termination warning, font zoom and idle sensitivity are per-program choices.
Memory offers the existing paged/locked compatibility choice and the numeric
caps added by fx-pif below.
The existing VMM owns allocation, ROM emulation and protected memory.
Unsupported PIF controls remain documented gaps, rather than saved no-ops.

The DOS window owns a separate display surface. The kernel's 640×480 guest
surface stays intact; the client scales it into the area below the toolbar.
Toolbar actions are Mark, Copy, Paste, Full screen, Properties, Background
and font size. Mark/QuickEdit freezes guest execution at its existing safe
checkpoint, obtains visible text from the VGA model (not OCR), highlights a
rectangle, and copies trimmed rows separated by CR/LF. Toolbar graphics selection is
refused explicitly. Paste uses the toolkit clipboard provider and bounded
guest key events, preserves queue backpressure and releases held keys when
focus changes. Unsupported pasted characters are refused before any typing.

The CiukiOS MS-DOS-mode equivalent is the existing exclusive full-screen
display session under the VMM, started with that program's profile and batch
configuration. It does not unload the VMM or execute arbitrary CONFIG.SYS
drivers. Leaving with Alt+Enter restores the desktop; no real-mode takeover
is introduced. (fx-dosmode, below, adds the MS-DOS mode session proper:
Restart in MS-DOS mode and a program's own MS-DOS mode, where the desktop
first closes the user's programs and Alt+Enter does not leave the session.)

The existing BACKGROUND operation must also suspend windowed guests on
focus loss, wake on focus return and apply a changed policy immediately.
Idle sensitivity changes the existing empty INT 16h poll threshold, without
changing HLT/INT 28h/INT 2Fh waits or increasing any memory limit.

Wheel events reach INT 33h: 0011h advertises Wheel API, 0003h returns and
clears the signed counter in BH, 0005h/0006h accept BX=FFFFh, and callback
mask bit 7 delivers a separate counter in BH. Positive guest counts mean
downward movement; the desktop input convention is converted at the boundary.

## A program that ends in its first seconds (2026-10-24)

Windows 98 keeps a DOS window titled "Finished - <name>" with the program's
last screen when the program ends and "Close on exit" is off; a program
started from the Games menu that fails at once ("not enough memory", a
missing file) otherwise vanished before its window ever showed it, so the
user saw nothing. Decision: when a launched program returns to the prompt
before the window showed its first frame, or within its first 10 s
(`DOSBOX_EARLY_EXIT_MS`, `apps/dosbox/loading.h`), the DOS Box shows the
VM's text screen, titles the window "Finished - <name>" and keeps it open even
with "Close on exit" on, with the notice "The program has ended. Read its
messages, then close this window." A program that ran longer still closes
its window on return with "Close on exit". Host replay: DOS Box scenarios 23
and 24 (return 20 ms after the command, no frame), 31 (shown for 12 s, closes)
and 32 (shown at 0.5 s, returns at 2 s, keeps the window); the end-to-end
game launch "exit" mode quits after 11 s.

## A batch that waits for a key (2026-11-27)

"The program returns to the prompt" is the prompt the session shell
announces, not a key wait inside the launched command (fx-batchpause,
[execution-abi.md](execution-abi.md), record
[fx-batchpause.md](../validation/fx-batchpause.md)). Windows 98 closes the
window "after the batch file has finished" (Resource Kit chapter 25), so:

- PAUSE, a (Y/N) question of the shell, CHOICE and a program's own "press a
  key" keep a "Close on exit" window open; it closes (or becomes "Finished
  - <name>", by the rule above) when the batch has ended.
- A batch that asks for a key before its first program shows its screen at
  that wait instead of the loading panel, and is not "Program did not
  start".
- A batch that runs no program at all ends at the prompt like a program that
  returned (no exit code).

Host replay: `tests/host/dos/run_batchpause.sh`.

## Remaining PIF compatibility

Superseded by the fx-pif and fx-dosmode sections below: shortcut keys,
Run state, numeric memory caps, fonts, reserved keys, PIF import/export and
MS-DOS mode now share one Program sheet. Custom real-mode device drivers
remain unsupported and reported; protection, screen restore and fast
ROM/dynamic video policies are now exposed by DFP9 as documented below; Protected
remains an unimplemented guest/binding dependency. Host
tests establish source behaviour; the lead owns runtime qualification.

The fx-bc DOS lane adds an editable Program-page prevent-detection checkbox
(`hide_windows` in DFP6). DFP1 through DFP5 migrate with hiding enabled,
preserving their previous behavior; the checkbox, `.PIF` fWinLie flag and
owner-bound VM policy agree. When detection is enabled, INT 2Fh/1600h and
160Ah expose the 4.10 enhanced-mode compatibility version to V86 and both
DPMI client widths, including simulated real-mode interrupts. Hiding keeps
the input registers unchanged. This does not implement arbitrary VxD
services or a real-mode takeover. Research and limits:
[fx-bc-dos](../validation/fx-bc-dos.md).

## Integration with the G5 system clipboard

The merge rechecked [Microsoft Clipboard Operations](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-operations)
and [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats).
Both DOS interfaces use G5's desktop-owned store and its exclusive open/close
protocol; the toolbar's toolkit text provider is bound to that transport.
G17's toolbar keeps its rectangular text selection and UTF-8 conversion.
Toolbar and G5 menu Paste now call one guest-page-aware Unicode engine,
with the persisted fast-paste option, CP437/850 conversion, queue retry,
mark/focus suspension and cancellation cleanup. G5 retains graphics/DIB
selection. Text copy and WINOLDAP OEM transfers use the guest page metadata;
unsupported pages and conversion failures are explicit. The beta unified guest stays US CP437; the CP850 conversion engine is retained
and tested independently, without enabling CP850 in the guest.
The two marking modes cancel each other when changing interface, and paste
and autorun are serialized. Menu selection coordinates and pixels pass
through G17's guest viewport mapping, keeping the toolbar intact at every
zoom. Deferred desktop messages from clipboard RPC are drained before
reading the channel again.

Main's `CIUKI_DOSVM_TEXT=18` and `CIUKI_DOSVM_MARK=19` remain fixed.
G17's `CIUKI_DOSVM_TEXT_CHUNK=22` and `CIUKI_DOSVM_POLICY=23` follow main's clipboard commands 20 and 21;
all four commands retain their payloads in the unchanged 136-byte command.
The VM checkpoint waits while either marking policy holds the guest.
The fx-15 G4 rows remain 31–35 and G17 follows at 36–40; the executable
scenario `row_dos_controls` is `WM_ROW=29` (zero-based).

## Window chrome (visual audit 2026-10-24)

Reference: the Windows 98 MS-DOS Prompt toolbar (font size combo, then icon
buttons Mark, Copy, Paste, Full screen, Properties, Background, Font) and its
tabbed Properties sheet (Program, Font, Memory, Screen, Misc with OK, Cancel
and Apply), as described in the same Resource Kit chapter and the Windows 95
Resource Kit page cited above; no Microsoft artwork is used.
Decision: the 28-pixel toolbar keeps its size (the guest mapping depends on
it) and is drawn with libdeskui primitives and Tango icons (`edit-select-all`,
`edit-copy`, `edit-paste`, `view-fullscreen`, `document-properties`,
`preferences-desktop-wallpaper`, `preferences-desktop-font`), with hover,
pressed and toggled states (Mark active, Background on) and an immediate
tooltip. The font size is a combo (Fit, 100%, 125%: the real choices, not the
Windows font list) whose drop list uses the existing menu. The Properties
sheet uses the toolkit's tab, edit, combo, check box and slider looks; only
fields that exist in the stored profile are shown. The toolkit widget tree is
not linked into this client: it paints with the same primitives and shares one
geometry table between painting and hit-testing (`window.h`).

## Screen usage: games start full screen (fx-dosfull, 2026-10-27)

Owner decision 2026-10-27: every DOS game starts full screen by default;
Alt+Enter switches to a window; the choice is remembered per program.

Research. The owner's Windows 98 Resource Kit, chapter 25 (`wrkc25_3.htm`,
"Running Games"): "If you run a game that uses graphics modes, and Windows 98
fails to run it in a full screen, press ALT+ENTER. To run the game in a full
screen every time you start it, ... click the Screen tab, and then in the Usage
area, click Full-screen"; most popular games are listed in Apps.inf, whose
`[PIF95]` sections apply per-program settings without user configuration
(Table 25.2: `win` "Run in a window" disabled means full screen, `aen` the
ALT+ENTER key). Microsoft's Windows 95 Resource Kit text
([Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM))
describes the Screen tab's Usage: a window, "a full-screen window", or a
window sized by the graphics mode. The PIF "WINDOWS 386 3.0" record keeps
full screen as an option flag (`0008 full screen` in Wine's
[winevdm.c](https://goma.googlesource.com/wine/+/stable/programs/winevdm/winevdm.c)
`pif386rec_t`). Windows 95 and later remember the mode a DOS program was in
when it exited and reopen it in that mode (Indiana University Knowledge Base,
"In Windows, how do I switch the MS-DOS command prompt between windowed and
full-screen mode?", kb.iu.edu/d/ahgx, archived). The DOS prompt itself starts
in a window (Dosprmpt.pif), as the owner's decision keeps it.

Decision (`apps/dosbox/program.h`, `dosbox.c`, `window.h`):

* The profile's `screen` field is the Screen tab's Usage, now four values:
  Window (0), Full screen (1, the whole session before command launch),
  Exclusive full screen (2, also paused in the background, the G17 MS-DOS mode
  equivalent) and **Full screen for graphics** (3), the default of every
  program: its text screens stay in the window and its first graphics mode
  switches to full screen. The DOS prompt (`@PROMPT`) defaults to Window, and
  a text-only program never switches. Profiles move to `DFP2`; a `DFP1`
  record had no usage of its own (Window was the only default), so a
  program's Window becomes the new default on load; explicit 1 and 2 are kept.
* Graphics comes from the kernel: STATUS sets `CIUKI_DOSVM_GRAPHICS` (256) for
  an active VBE mode, a BIOS graphics mode in the BDA (0049h other than 0-3
  and 7), or a windowed VGA model programmed into a graphics layout without
  INT 10h. The DOS Box enters through the existing `CIUKI_DOSVM_FULLSCREEN`
  path (`dosvm_fullscreen.c`: VGA transport, BIOS VBE state on panels from
  fx-biosvm2, native SuperSavage where proven) once the launched program runs,
  the window has the focus and no Properties, Mark or paste is active.
* Alt+Enter stays a kernel input path. STATUS sets
  `CIUKI_DOSVM_FULLSCREEN_HOTKEY` (512) when the last full-screen entry or
  return was the user's Alt+Enter; the DOS Box then stores the usage the user
  chose (`dosbox_usage_after`: back to the window is Window; full screen from
  Window is graphics full screen in a graphics mode, else the whole session).
  The toolbar's Full screen and the window menu's are remembered the same way.
  Only the usage is stored (`dosbox_profile_usage_save`): a program without a
  stored profile gets an empty command line, which keeps the command its
  launcher types (Games entry arguments, shortcuts).
* A refusal (QEMU's standard VGA readback, f3-29; a quarantined BIOS video
  family) keeps the game in its window with no dialog and no notice, writes one
  `dosbox: fullscreen auto ... result=refused ... continuation=windowed`
  record beside the kernel's one `fullscreen_refused` record, is not retried
  in that session and changes no setting. A busy display or a focus race is
  retried after 1 s within a 3 s busy retry period. A guest video mode change
  keeps the existing lease and programs its mode in place (fx-dosfsmode).
  A return the user did not ask for (Alt+Tab, another window taking the focus) enters again when the window has
  the focus, 1 s after the return at the earliest (Alt+Tab's focus change
  reaches the desktop after the return) and at most 16 times per session.
  A safely restored watchdog return waits for the same VM's next mode set
  or video store before automatic entry can resume; display errors and a
  full game-data notice stop automatic entry. Window usage still wins over
  recovery evidence. See [fx-fsframe](../validation/fx-fsframe.md) for the
  progress watchdog, recovery policy and loader qualification limits.
  When the program ends and the window stays ("Finished - <name>"), the DOS
  Box leaves full screen so its last screen is readable.
* Explicit PIF Full-screen (or Exclusive) usage enters before typing the
  program command, without waiting for a graphics frame. The shipped Games
  catalogue sets Full-screen for its five DOS titles, including Warcraft II;
  Games edition shortcuts pass `--screen=full` as their default. A stored
  profile or adopted PIF takes precedence over a launcher default. Graphics-only
  usage returns to its window on a text mode; Full-screen usage retains text
  and graphics modes. See [fx-dosfsmode](../validation/fx-dosfsmode.md) for the
  primary sources and the retained-provider transition contract.
* Files' Properties for an MS-DOS program (MZ without a PE header, or a
  non-empty .COM/.BAT, as `desk_w32_identify` decides) has a Screen page with
  the Usage choices, stored in the same profile under the key of the command
  the desktop types for that path (`dosbox_native_key`, checked against
  `desk_w32_dos_command`). The DOS Box's own sheet names the field Usage.
* The DOS Box's stderr is line buffered (as the desktop's since fx-acc1), so
  each record is one `[console]` line.

Overlap with sec-k05/sec-user-05: the usage lives in the existing DOS Box
profile (`DOSBOX_SETTINGS_DIR`, `dos-program-<hash>.cfg`), so it moves into the
user profile with the other DOS settings; Files reaches it only through
`program.h`, so moving `DOSBOX_SETTINGS_DIR`/`dosbox_profile_path` moves both
consumers. The kernel change touches `dosvm_client.c` (STATUS flags) and
`struct dosvm` (`fullscreen_hotkey`), next to sec-k05's own edits there.

Evidence (host): kernel STATUS flags (`dosvm_fullscreen_test.inc`
`test_fullscreen_dosfull`); the production DOS Box over the production kernel
boundary (`tests/host/dos/game_launch_*.c`: `frame`/`exit` refuse full screen
once and continue in the window, `fullscreen` enters at mode 13h, the user's
Alt+Enter returns and is remembered as Window, frames reach the window, no
second entry); the DOS Box replay scenarios 33-37 (automatic entry, remembered
Alt+Enter, refusal, mode-change re-entry and watchdog stop, busy retry);
profile defaults, migration and the usage-only save
(`dosbox_properties_test.c`); the Files Screen page (`files_properties_test.c`,
frame `g6-dos-screen`); and the acceptance case `acc-dos-games`, whose steps
accept either outcome: full screen at the first graphics mode on a display
that accepts it, or the window after QEMU's refusal.

## MS-DOS mode: Restart in MS-DOS mode and per-program MS-DOS mode (fx-dosmode, 2026-10-29)

**Name in CiukiOS (owner decision 2026-10-29):** the feature is labelled
**CiukiDOS mode** everywhere in the user interface ("Restart in CiukiDOS mode",
mnemonic C; the Program > Advanced "CiukiDOS mode" choices, confirmations and
the session title), because CiukiOS runs CiukiDOS, not Microsoft's MS-DOS. The
Windows 98 name "MS-DOS mode" below refers only to the behaviour reproduced.
Program-type names ("MS-DOS Application", "MS-DOS Batch File") stay: they
describe software built for MS-DOS.

Inventory rows DOS-9 and SD-1. The G17 exclusive full-screen usage stays as it
was; this section adds the two Windows 98 entry points and the per-program
CONFIG.SYS/AUTOEXEC.BAT for MS-DOS mode.

### Research

Primary (Microsoft) sources:

* Windows 98 Resource Kit, ch. 25 "Configuring Applications"
  (`wrkc25_3.htm`, "Changing Memory Settings"): "When an MS-DOS-based
  application starts in MS-DOS mode, Windows 98 removes itself from memory
  (except for a small stub)"; "Before running an application in this mode,
  Windows 98 ends all running tasks, loads a real-mode copy of MS-DOS, and
  uses customized versions of Config.sys and Autoexec.bat"; "After you quit
  the MS-DOS-based application, Windows 98 restarts and returns to the
  Windows 98 user interface." The procedure is Properties > Program >
  Advanced > MS-DOS mode > "Specify a new MS-DOS configuration", with the
  "Config.sys for MS-DOS mode" and "Autoexec.bat for MS-DOS mode" boxes and a
  Configuration button (EMS, Direct Disk Access); the path of an MS-DOS-mode
  program is set in its Autoexec.bat box.
* Ch. 26 (`wrkc26_8.htm`, "MS-DOS Mode and Performance"): Windows 98 and its
  protected-mode drivers are unloaded, no VCACHE or 32-bit disk access;
  SMARTDRV belongs only in the configuration of an MS-DOS-mode program.
* Ch. 27 (`wrkc27_3.htm`): MS-DOS mode "forces Windows 98 to shut down and
  loads the program in an MS-DOS environment"; devices that need
  protected-mode drivers are not available.
* Ch. 28 (`wrkc28_4.htm`, "Support for MS-DOS Mode"): the VMM gives the
  program exclusive access; "no other applications or processes may compete
  for system resources".
* Ch. 31 (`wrkc31_3.htm`): Start > Shut Down > "Restart in MS-DOS mode"
  gives the MS-DOS command prompt (used for `scanreg /restore` and the
  real-mode Registry Editor).
* Ch. 8 (`wrkc08_7.htm`, table 8.8): the user policy "Disable single-mode
  MS-DOS applications" prevents users from running programs in MS-DOS mode;
  ch. 25 (`wrkc25_2.htm`) recommends restricting MS-DOS mode where shared
  resources must stay available. Windows 98 has no other restriction and no
  built-in Guest account.
* Ch. 10 (`wrkc10_7.htm`): MS-DOS mode uses only the real-mode FAT file
  system, so long file names are not visible there.
* Windows 95 Resource Kit, [Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM)
  (mirror of Microsoft's text): MS-DOS Mode ("No other processes are allowed
  to run simultaneously"), "Warn Before Entering MS-DOS Mode" (the warning
  before Windows "must shut down all other applications"), "Specify A New
  MS-DOS Configuration", the two files "used only for the MS-DOS Mode session
  in which this application runs".
* Windows 95 help topic [Advanced program properties sheet](https://discmaster.textfiles.com/file/31960/Extra%20Streangth%20Realhelp.iso/doc/win95/source/33bmw06i.htm?html=true)
  (mirror): "Use current MS-DOS configuration: Uses the existing
  AUTOEXEC.BAT and CONFIG.SYS files"; also "Prevent MS-DOS-based programs
  from detecting Windows" and "Suggest MS-DOS mode as necessary".
* Windows 95 help topic [Shut down and reboot to Windows](https://discmaster.textfiles.com/file/31960/Extra%20Streangth%20Realhelp.iso/doc/win95/source/33bi8pww.htm?html=true)
  (mirror): the Shut Down dialog's "Restart the computer in MS-DOS mode"
  radio button (Windows 98 shortens it to "Restart in MS-DOS mode").

Secondary sources, used only for the exit step and the policy value, which
Microsoft's text does not spell out: a [Dell community answer](https://www.dell.com/community/Desktops-General-Read-Only/MS-DOS-Mode/td-p/147269)
(after Restart in MS-DOS mode from the Shut Down dialog, EXIT restarts and
returns to Windows; from the boot menu it does not) and VOGONS forum reports
([viewtopic.php?p=1429907](https://www.vogons.org/viewtopic.php?p=1429907), not
fetchable here, quoted from search results): EXIT shows "Windows is now
restarting..."; the "Exit To Dos" PIF in the Windows folder, with "Use current
MS-DOS configuration", runs DOSSTART.BAT. Raymond Chen's [secret sauce of the
faster Windows 95 restart](https://devblogs.microsoft.com/oldnewthing/20260119-00/?p=111995)
describes the WIN.COM restart path ("Please wait while Windows restarts")
that such a return uses. A [Dell community answer](https://www.dell.com/community/Windows-General/Switch-to-DOS-mode/td-p/216515)
names the policy's registry value `NoRealMode` (HKCU ... Policies\WinOldApp),
which removes "Restart in MS-DOS mode" from the Shut Down dialog. The
Windows NT NTVDM was not consulted: it has no MS-DOS mode.

### Windows 98 step and the CiukiOS equivalent

| Windows 98 | CiukiOS |
| --- | --- |
| Shut Down > Restart in MS-DOS mode; or a program whose MS-DOS mode is set | The same two entry points (Shut Down radio "Restart in &MS-DOS mode", key M; a DOS program's Program > Advanced settings). |
| "Warn before entering MS-DOS mode": a warning, all other programs will close | The same Yes/No question; No starts nothing. |
| "Ends all running tasks" (WM_QUERYENDSESSION, a veto cancels) | G3: every program is asked as at Restart (lParam 0, Win32 broker `EWX_REBOOT`); a veto cancels; then the programs are closed as at Log Off (action `DESK_ACTION_DOSMODE`, Force/Cancel unchanged). |
| Windows and its protected-mode drivers unload; real-mode MS-DOS loads | The VMM stays resident (the CiukiOS architecture). The desktop stays resident but starts nothing: one `dosbox --dos-mode` runs a CiukiDOS VM in the exclusive full-screen usage (paused in the background). No real-mode takeover. |
| The program's own CONFIG.SYS and AUTOEXEC.BAT (temporary) | The unified session's fixed CONFIG.SYS stays; the program's lines are mapped (table below), the applied ones typed at the prompt before the program. |
| Exit To Dos PIF, current configuration: DOSSTART.BAT, then `C:\>` | Restart in MS-DOS mode types `IF EXIST C:\DOSSTART.BAT C:\DOSSTART.BAT` (the user's private C:), then the `C:\>` prompt. |
| EXIT (or the program's end) runs WIN.COM: "Windows is now restarting" | EXIT, the program's return or the VM's end closes the DOS Box; the desktop returns. |
| Windows restarts: its logon dialog, then the Startup programs | The session never ended, so its owner unlocks it: LOGON's SESSION_LOCK when the account has a password (a password-less owner returns at once, with no set-password guidance); the interim G32 desktop opens its lock gate when the owner chose locking. The Startup programs run again. |
| Policy "Disable single-mode MS-DOS applications" | Applied to Guest (below). |

### Decisions

* **The session stays.** "Ends the user's session" is the user's desktop
  session: its programs are asked and closed, as Windows ended all tasks.
  The kernel security session and its credential stay: LOGON's
  `SESSION_LAUNCH` is frozen to the sealed DESKTOP and W32SRV images
  (`user-security-kernel.md`, A1-2), so a LOGON-launched DOS session would need
  a new launch purpose, an ABI change this directive does not make. The
  MS-DOS mode DOS Box is an ordinary desktop launch of `/Programs/dosbox`: it
  and its VM inherit the logged-on user's immutable credential (per-user VM
  creation, C: private FAT16, D: read-only, E: removable as before). No
  LOGON, SYSTEM or administrator path is involved; nothing is escalated.
* **Desktop state** (`apps/desktop/client.c`, `struct desk_dosmode`): CONFIRM
  (the warning) > PENDING (G3 and closing) > ACTIVE (the DOS Box runs) >
  RETURNING. While ACTIVE every launch route (`desk_task_launch*`: Start
  menu, Run, shortcuts, AutoPlay, Task Scheduler, Startup) answers EBUSY. The
  session ends when its DOS Box's client slot closes (EXIT, return, crash; a
  DOS Box that never connected, or a spawn error, returns with "MS-DOS mode
  could not be started"). A veto, No, or Cancel in the closing dialog keeps
  the desktop as it was.
* **The session DOS Box** (`apps/dosbox/dosbox.c --dos-mode`): usage
  Exclusive full screen from the first frame, "Close on exit" on, no usage
  remembered; the user's Alt+Enter is not a window switch here (the DOS Box
  enters again after 1 s, the G17 automatic re-entry). The prompt session
  arms no program launch, so DOSSTART.BAT does not end it.
* **Per-program settings** (`apps/dosbox/dosmode.h`, now embedded in the
  atomic DFP4 program profile; earlier DFM1 `dos-mode-<hash>.cfg` companions
  migrate on load): MS-DOS mode, Warn before entering MS-DOS mode,
  Use current / Specify a new MS-DOS configuration, CONFIG.SYS (24 lines of
  up to 127 characters) and AUTOEXEC.BAT (24 lines of up to 96, the typed
  command limit), printable ASCII only. The Program page has Advanced... (in
  the Tab order); the dialog greys what Windows greys and stores with the
  sheet's OK/Apply. The DOS prompt itself has no MS-DOS mode (Restart in
  MS-DOS mode is it). A DOS Box started for such a program does not create a
  VM: it sends `DESK_DOS_MODE` (warn flag, command) and ends.
* **Configuration mapping.** The unified contract boots one guest kernel
  with one CONFIG.SYS (`scripts/unified_dos.py fork_config`), forbids extra
  memory managers and keeps the VMM the owner of XMS, EMS, UMBs, the mouse,
  the CD-ROM and the disk cache. A per-VM CONFIG.SYS would need a per-VM boot
  volume: a contract change, not made. So each line is classified, never
  silently dropped:

  | Line | Class | Effect |
  | --- | --- | --- |
  | `REM`, `;`, blank; AUTOEXEC `REM`, `::`, `ECHO ON/OFF` | ignored | Comments; batch echo state does not apply to typed lines. |
  | `DOS=` | provided | The session keeps `DOS=UMB,LOW`. |
  | `FILES=`/`FILESHIGH=` up to 40, `FCBS=` up to 16 | provided | The session's values (FreeDOS 2043 NFCBS 16). More: unsupported. |
  | `BUFFERS=`, `LASTDRIVE=`, `STACKS=` (and HIGH forms) | provided | CiukiOS caches the disks; Z: is the last drive; the VMM handles interrupts. |
  | `DEVICE=`/`DEVICEHIGH=` HIMEM/HIMEMX/XMGR, EMM386/JEMM/UMBPCI, mouse, ATAPI CD drivers, SMARTDRV, CIUKIDF/CIUKIEMM | provided | XMS/HMA, EMS/UMB, INT 33h with wheel, MSCDEX 2.23 and the cache come from the VMM; parameters such as NOEMS do not apply. |
  | other `DEVICE=` (sound card, ANSI.SYS, SETVER, DISPLAY/COUNTRY.SYS, DBLSPACE...) | unsupported | The session cannot load DOS device drivers. |
  | `SET`, `BREAK=` | applied | Typed as `SET ...`, `BREAK ON/OFF`. |
  | `INSTALL=`/`INSTALLHIGH=` | applied (provided for SHARE, MSCDEX, mouse, SMARTDRV, DOSKEY) | Typed (`LH` for HIGH) before the AUTOEXEC.BAT lines. |
  | `SHELL=`, `COUNTRY=`, `NUMLOCK=`, `SWITCHES=`, menu blocks, unknown commands | unsupported | Fixed by the session. |
  | AUTOEXEC `SET`, `PATH`, `PROMPT`, `LH`/`LOADHIGH`, `CD`, drive changes, `IF` without `GOTO`, programs | applied | Typed in order (leading `@` dropped). |
  | AUTOEXEC MSCDEX/SHSUCDX, MOUSE/CTMOUSE, SMARTDRV, DOSKEY, SHARE, HIMEM/EMM386 | provided | A second owner would compete with the VMM's. |
  | AUTOEXEC labels, `GOTO`, `SHIFT`, `%0`-`%9`, `IF ... GOTO`, `WIN`, `EXIT` | unsupported | Lines are typed at the prompt, not run as a batch; Windows is not started from MS-DOS mode; EXIT would end the session. |

  The Advanced dialog's OK names the unsupported lines ("Not supported in
  CiukiOS MS-DOS mode: CONFIG.SYS 5; AUTOEXEC.BAT 2."); the session logs
  their line numbers, never their text (private paths).
* **Security.** `DESK_DOS_MODE` is honoured only from a DOS Box this desktop
  launched (`c->dosbox`, the program identity, not a title): others get
  TASK_RESULT EPERM. The command obeys the DOS Box rules
  (`dosbox_command_lines`: no `;|<>&`, typable, at most 96 characters):
  EINVAL otherwise. The request only asks; the warning and G3 still run.
  **Guest is refused**: Windows 98 restricted MS-DOS mode only through the
  per-user policy above and had no Guest; CiukiOS has no System Policy
  Editor, so the policy is applied to the account type with restricted
  rights (`getgid()==CIUKI_GID_GUESTS`): no Shut Down choice, the Windows
  restriction message, EACCES to the DOS Box. Guest keeps every other DOS
  usage (window, full screen, exclusive) and local Shut Down/Restart
  (K-Q8). Administrators and standard users are unrestricted, as Windows
  98's default.
* **Protocol**: `DESK_DOS_MODE` = 100, version 2, client to desktop (serial,
  flags `DESK_DOS_MODE_WARN`, 1-96 command bytes); TASK_RESULT carries 0 or
  -errno. `protocol.h` changes the SDK copy (`sdk/build_sdk.py`) and
  `docs/developer-api.md` (regenerated).

### Evidence (host)

* `tests/host/desktop/dosbox_properties_test.c` (`test_dosbox_properties.py`):
  validation, persistence (defaults forgotten, atomic save, corrupt,
  truncated, oversized, collision), the mapping of every directive class,
  DOSSTART, the report and key bounds; the Advanced dialog (Tab, Enter,
  mouse, greyed choices, bounded typing, Esc/Cancel, OK with the unsupported
  lines, sheet OK stores, the prompt excluded). A second test checks the
  session constants against `scripts/unified_dos.py` and FreeDOS NFCBS.
* `tests/host/desktop/dosbox_loading_test.c` scenarios 42-44
  (`test_desktop.py test_dosbox_dos_mode`): the hand-over without a VM or
  window; the Restart session (DOSSTART typed, no launch armed, exclusive
  full screen at the prompt, Alt+Enter re-entered and not remembered, EXIT
  closes); a program's session (mapped lines typed first, exclusive, its
  return closes).
* `tests/host/desktop/dosmode_session_test.h` in the production desktop
  harness (`test_desktop.py test_shell_launcher`): Shut Down choice (arrows,
  M), veto, agreement with the Win32 broker's `EWX_REBOOT`, closing as Log
  Off, the session spawn arguments, launches refused, EXIT through the LOGON
  lock and Startup; the DOS Box request (EPERM, EINVAL, warning No/Yes);
  spawn failure and a DOS Box that never connected; Guest refusal, Cancel,
  the interim desktop's lock gate.
* `test_shutdown_dialog_layout_frame`: the new radio row (golden re-recorded;
  the four-row form with Stand by grows the dialog by one row).

### Remaining

Runtime evidence (QEMU or the T23) of the whole path; loading a program's own
real-mode device drivers; FILES above 40 and FCBS above 16; SHELL, COUNTRY,
startup menus; batch control flow in AUTOEXEC.BAT (lines are typed);
an editable "Prevent MS-DOS-based programs from detecting Windows" (the
Program page now shows the fixed behaviour), "Suggest MS-DOS mode as necessary"
and the Configuration... options; an editable machine-wide
"Exit To Dos" configuration (Restart in MS-DOS mode uses the current one and
C:\DOSSTART.BAT); a shortcut's `--network=ipx` does not reach the
MS-DOS mode session (the hand-over carries only the command).

## PIF settings (fx-pif, 2026-10-29)

Inventory row DOS-3: the program properties G17 left out. Sources:

* The owner's Windows 98 Resource Kit, ch. 25 (`wrkc25_3.htm`): Apps.inf
  `[PIF95]` and Table 25.2 (`ems`, `xml`, `eml`, `hma`, `aen`, `ata`, `aes`,
  `ces`, `psc`, `aps`, `asp`, `dos`...), "Changing PIF Files" (the PIF in the
  program's folder is searched first, then `\Windows\PIF`, the PATH, then
  Apps.inf), "Changing Memory Settings" (MS-DOS mode with its own
  Config.sys/Autoexec.bat; "Windows cannot provide this memory" with
  `EMM386 noems`).
* Microsoft's Windows 95 Resource Kit text, [Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM):
  Shortcut Key "for quickly switching to the application"; Run "normal-sized,
  maximized, or minimized"; Advanced: Prevent MS-DOS-based programs from
  detecting Windows, Suggest MS-DOS mode as necessary ("Windows 95 checks
  whether the program runs best in MS-DOS Mode. If so, a wizard sets up a
  custom command"), MS-DOS mode and its configuration; the Windows 95 help
  pages "Advanced program properties sheet" and "Program properties sheet:
  memory" (mirrored on discmaster.textfiles.com, Extra Strength Realhelp).
* Microsoft's [PROPPRG](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-propprg)
  (PIF manager properties: `PRGINIT_MINIMIZED`/`MAXIMIZED`, `wHotKey`,
  `RMOPT_*` for MS-DOS mode).
* Geoff Chappell, [Interrupt 2Fh Function 1600h](https://geoffchappell.com/notes/dos/interrupts/2Fh/16h/00h.htm):
  with `PRGINIT_WINLIE` (from `fWinLie`, 01000000h of `PfW386Flags`,
  "typically at offset 01C9h in the PIF") the Windows 95 VMM leaves 1600h's
  registers unchanged, so the program sees no Windows.
* The PIF layout: Wine `programs/winevdm/winevdm.c` (`pifhead_t`,
  `recordhead_t`, `pif386rec_t`; mirror github.com/wine-mirror/wine) and
  Sergey Merzlikin, "The PIF file format in various Windows versions"
  (smsoft.ru/en/pifdoc.htm, 2000; read from the Internet Archive), which
  measured every offset of the basic section, "WINDOWS 386 3.0" (68h bytes:
  conventional/EMS/XMS limits, option flags, hotkey scan code, modifiers,
  E0 flag) and "WINDOWS VMM 4.0" (1ACh: background/warning/screen-saver
  flags, idle priority, video, fast paste and shortcut-key bits, mouse,
  fonts, batch file, environment and DPMI KB).
* FreeDOS kernel `initoem.c` (`init_oem`: INT 12h is the top of the arena).

Decisions (`apps/dosbox/program.h` DFP4 (PIF fields introduced in DFP3), `pif.h`, `window.h`, `textfont.h`,
`dosbox.c`; `apps/desktop` DOS_POLICY; kernel CREATE limits and POLICY
`guest_keys`):

| Setting | Windows 98 | CiukiOS |
| --- | --- | --- |
| Shortcut key (Program) | A key pressed in the box, Ctrl+Alt added to a plain key; Esc, Enter, Tab, Print Screen and Backspace are not shortcut keys; Backspace clears. The key switches to the running program or starts it from its shortcut. | `hotkey` in HOTKEYF form (as `.lnk`: virtual key, Shift 1, Ctrl 2, Alt 4, E0 8). The running window states it in DOS_POLICY and the desktop switches to it (restoring a minimised one); the links worker scans the stored profiles (`dosbox_profile_hotkeys`) and the key starts the program (`dosbox --name=X <command>`); a running window wins, then `.lnk` shortcuts, then profiles. Ctrl+Alt+Del stays the system's. |
| Run (Program) | Normal, Minimised, Maximised. | `run`, applied at the next launch: DOS_POLICY before CREATE_WINDOW (a shortcut's own Run wins). Maximised: the fixed-size DOS window goes to the work area's top-left corner (a Windows 98 DOS window is already as large as its screen). Minimised: the VM accepts typed keys only from the focused window (`dosvm_client.c` INPUT), so the DOS Box types the program's command first and then states Minimised; the desktop minimises once. Without a command the window starts minimised. |
| Prevent MS-DOS-based programs from detecting Windows (Advanced) | Windows 95/98 report Windows through INT 2Fh 1600h unless this is set. | DFP6 and later expose an editable hide-Windows policy; V86/PM16/PM32 1600h/160Ah return the enhanced-mode 4.10 version when detection is enabled. Hiding preserves the original guest chain/ROM response. PIF fWinLie carries that setting. |
| Suggest MS-DOS mode as necessary (Advanced) | A wizard offers an MS-DOS mode shortcut for programs known (Apps.inf `dos`) to need it. | Not offered: there is no database or wizard for real-mode-only programs; Advanced offers the explicit MS-DOS mode session. Exported PIFs keep Windows' default (suggest). |
| MS-DOS mode, its CONFIG.SYS/AUTOEXEC.BAT | Windows unloads and reboots into the configuration. | Advanced offers the fx-dosmode session and mapped configuration described above. Binary "CONFIG  SYS 4.0"/"AUTOEXECBAT 4.0" PIF records remain outside the codec and are ignored on import. |
| Conventional memory Total (Memory) | Auto, 40...640 KB. | `conventional`: Auto (640) or 160...600 in 40 KB steps, the VM's INT 12h and 0040:0013 size (CREATE `limits.conventional_kb`), which the DOS kernel reads at boot (`init_oem`). The floor is CiukiDOS's own: DOSMEM (`tests/host/dos/dos_memory.py`) boots the unified guest at 160 KB with a 91 KiB block at the prompt (583 KiB at 640). |
| Expanded (EMS) and Extended (XMS) memory | Auto, None, 1024...16384 KB. | `ems`, `xms`: Auto (the shared 24 MiB pool), None, or 1024...16384 KB; CREATE limits cap EMS pages (42h/43h/51h; the VMM's 8 MiB EMS window still bounds 16384), XMS handles, resizes and both queries (08h/88h/09h/89h/0Fh/8Fh/0Ah). None leaves no memory; the EMMXXXX0 device of `CIUKIEMM.SYS` stays (hiding it would change the unified DOS configuration). Limits never raise anything. |
| MS-DOS protected-mode (DPMI) memory | Auto, 1024...16384 KB. | `dpmi`: Auto or 1024...16384 KB; 0500h reports the cap, 0501h/0503h keep to it, 0502h and client exit give it back. |
| Initial environment, Protected, Uses HMA | Memory page check boxes and sizes. | fx-bc DFP8 adds Initial environment (Auto=1024, 256/512/1024/2048/4096 bytes) and Uses HMA. CREATE's 8-byte `boot` record overlays its state/reason output words: environment bytes and NO_HMA. The command remains 136 bytes. CIUKISH queries C149h/BX=4853h/CX=1 before its first EXEC; AX=0/CX=bytes selects FreeCOM's `/E`, with a 1024-byte fallback on an old or invalid response. HMA unchecked reports no HMA through XMS 00h and rejects 01h with 90h. DFP1–7 migrate with Auto/HMA enabled. Binary PIF interchange uses `fNoHMA` (386 flags bit 13) and the VMM environment word at 1A6h. Protected remains unimplemented. |
| Font | Bitmap only / TrueType only / both, then a size. | `font`: the VGA raster (the program's own glyphs) or TrueType Liberation Mono (shipped, metric-compatible with Courier New). Text screens are redrawn from the VM's visible cells (CIUKI_DOSVM_TEXT) at the cell size the VM rasters; each cell's colours, the blinking state and the cursor come from the VM's raster; 40-column cells centre the face; graphics modes, marking and a missing face keep the raster. The size stays the window's Fit/100%/125%. |
| Allow screen saver (Misc) | No saver while the program is in the foreground when cleared. | `screen_saver`: DOS_POLICY; the desktop suppresses its saver while that window has the focus. |
| Mouse Exclusive mode (Misc) | The mouse belongs to the program; the Windows pointer is unavailable while the window is active. | `mouse_exclusive`, also the window menu's "Exclusive mode" (G5, now stored in the profile): the desktop captures, clips and hides the pointer while the window has the focus; Alt+Tab, Ctrl+Esc or a menu release it, a click in the window takes it again; QuickEdit is off. |
| Windows shortcut keys (Misc) | Alt+Tab, Ctrl+Esc, Alt+PrtSc, Alt+Space, Alt+Esc, PrtSc, Alt+Enter: a cleared key goes to the program. | `windows_keys` (the PIF option bits): the desktop routes a cleared Alt+Tab, Alt+Esc, Alt+Space, Ctrl+Esc, PrtSc or Alt+PrtSc to the window; the kernel (POLICY `guest_keys`) gives a cleared Alt+Enter to a windowed or full-screen program and a cleared Alt+Tab, PrtSc or Alt+PrtSc to a full-screen one. In full screen Ctrl+Esc, Alt+Esc and Alt+Space already reach the program (no Start menu there). |
| The PIF file | Properties are stored in the PIF. | The CiukiOS profile stays the storage. A program without a profile adopts `BASE.PIF` beside it (case-insensitive) at its first launch or when Files opens its sheet, and keeps it as its profile; "Write .PIF file" (Program page) writes the 995-byte Windows 95/98 layout (basic section, PIFEX, 286, 386, VMM 4.0) beside the program, atomically. A PIF's usage "Window" imports as the CiukiOS default (graphics full screen, owner decision 2026-10-27): it is also the Windows default every automatically created PIF carries, so it does not record a user's choice; "Full-screen" imports as full screen. |
| Files | Properties of an MS-DOS program shows every PIF page. | The Screen page has "Program, Memory and Misc settings...": Files closes its sheet and the desktop starts `dosbox --settings=<path>`, the DOS Box sheet alone (no VM). The desktop now passes the DOS Box its argument, so a DOS program opened from Files, Run or a shortcut types its own command and gets its profile. |

The PIF record chain is read with bounds on every offset and size, at most
16 records and 8 KiB; text fields must be NUL-terminated within their field;
any field the profile cannot hold keeps its default, and an invalid result is
refused as a whole. Evidence (host): `tests/host/desktop/test_dosbox_properties.py`
(profile, PIF codec and files, sheet, TrueType with a synthetic face, and
Liberation Mono through the production libfont and FreeType),
`tests/host/dosvm_pif_test.inc` in `dosvm_test` (CREATE bounds, INT 12h,
EMS/XMS/DPMI caps, guest keys in the kernel input path), the game launch
mode `pif` (`scripts/test/host_kernel_tests.sh`: a stored profile's limits in
CREATE before boot, POLICY keys, DOS_POLICY before CREATE_WINDOW and
Minimised after the typed command), `tests/host/desktop/dos_pif_desktop_test.h`
in the shell launcher test (DOS_POLICY, Run, exclusive mouse, keys, screen
saver, shortcut keys, the DOS Box argument, the Files launch), the Files
Screen page (`files_properties_test.c`, frame `g6-dos-screen`, reviewed),
DOSMEM at 160 KB, and the ABI oracle rows (`tests/host/abi_layout_test.c`).

## Integration of PIF settings and MS-DOS mode (fx-dosmode-merge)

The fx-bc round-2 DFP7 extension adds a Ports page for every DOS executable,
including programs outside the catalogue. Each COM1–COM4 route is Default,
Null, Disabled, one of the four standard ISA I/O bases, or a published
system COM1–COM8 (including PnP/PCI ports at other bases). The CREATE
`port_routes` word keeps four nibbles at offset 132 of the unchanged
136-byte command. The VMM resolves the persisted base against native COM
enumeration before guest boot, using the existing exclusive lease and UART
transport. An explicit absent/busy port fails creation and normal teardown
unwinds acquired leases. DFP1–DFP6 migrate with Default routes. These
settings override catalogue routes; they apply at the next launch.

PIF adoption also searches `C:\WINDOWS\PIF` and the DOS PATH after the
executable's folder, as specified by Resource Kit chapter 25. `DOSPATH`
supplies an explicit DOS search path; DOS-style entries in PATH are accepted
when it is absent. Native Unix PATH directories are skipped. Saving always
targets the executable's folder and does not replace a shared fallback.
Case-insensitive lookup accepts long folder/file components within the
profile's existing path bound. Apps.inf settings and extraction of PATH
from a private guest AUTOEXEC.BAT are still absent.

The merge rechecked Microsoft's [Program and Advanced property descriptions](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM),
[PROPPRG flags and hotkey](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-propprg),
the upstream [Wine PIF record layout](https://github.com/wine-mirror/wine/blob/master/programs/winevdm/winevdm.c),
and the owner's Windows 98 Resource Kit, `wrkc25_3.htm` (Changing PIF Files
and Changing Memory Settings). The Program page retains Shortcut key, Run,
Close on exit, Write .PIF file and Advanced; the Advanced dialog retains the
MS-DOS mode and configuration controls. CiukiOS keeps its existing VMM
session model; this merge does not introduce a real-mode takeover.

DFP4 stores the PIF settings and MS-DOS mode configuration in one atomic
program profile. DFP1 migrates its old Window default to graphics full
screen; DFP2 gains the PIF defaults; DFP3 keeps every PIF field. Each older
format also imports a valid DFM1 companion when present. A companion without
a program profile is imported with the program defaults. DFP4 is
authoritative thereafter, so an old companion cannot override new settings.
Advanced OK edits only the sheet draft; sheet Cancel discards it, and
sheet OK/Apply saves all settings together. The settings-only sheet opened
from Files uses the same profile and Advanced dialog.

An MS-DOS mode session sends the normal Run state to the desktop so a saved
Minimized choice cannot hide it after the command is typed. The stored Run
choice remains available for ordinary windowed launches.

Desktop opcodes are FOLDER_PATH 97, FOLDER_OPEN 98, DOS_POLICY 99 and
DOS_MODE 100; both DOS messages retain their version 2 payloads. Binary PIF
import/export retains fx-pif's existing supported fields; its separate
CONFIG.SYS/AUTOEXEC.BAT records remain outside the codec.

## Explicit launch precedence (fx-os-session lead follow-up)

A shortcut to a DOS program supplies its PIF launch settings. Explicit
executable, arguments and Start in override the saved profile command and
directory defaults for that launch. Batch, memory, screen, input and other
execution policy continue to apply, and saved defaults are not rewritten.
An MS-DOS-mode reboot profile still refuses an explicit desktop startup with
the existing windowed-mode message; its reboot handoff is unchanged. This
follows the lead's Windows 98 decision, checked against Resource Kit Chapter
25, Changing PIF Files and Setting Properties (`wrkc25_3.htm`).

## fx-bc profile and lookup completion

DFP9 retains DFP8 initial environment/Uses HMA and adds Display toolbar,
Restore settings on startup, Fast ROM emulation and Dynamic video memory allocation.
DFP8 adds the initial environment and Uses HMA controls described above;
DFP1–7 migrate atomically with Auto/HMA enabled. A private read-only shell
query chooses the environment before the first FreeCOM EXEC, rather than
changing environment variables after the shell has allocated its block.

After adjacent, Windows/PIF and the explicit DOS PATH, adoption reads
Windows/Inf/Apps.inf. It selects the first matching executable whose optional
companion exists, then applies its named section: working directory, Params,
LowMem/EMSMem/XMSMem/DPMIMem, Enable/Disable and shortcut-key codes. LowMem
is a minimum and rounds upward to a supported conventional total. Independent
EMS/XMS lock requests combine into the existing shared locked pool; disabling
one never cancels the other. Quoting and comments are bounded; malformed
selected settings and unsupported required options fail without changing the
profile. No matching database entry falls back to Windows/_default.pif.
The database and fallback are read only; explicit PIF saves stay adjacent.
The INF creation-inhibition field needs no automatic PIF writer here:
automatic adoption writes only the private profile, and PIF export is manual.

This is not a claim that the remaining PIF or real-mode requirements are
implemented. Protected, the real-mode configuration wizard and complete custom boot-file
interchange still require the guest/binding and boot/storage interfaces described
in the completion audit. DFP9 implements the window/video controls described below. A standalone settings sheet also cannot inspect a
previous private DOS session's modified AUTOEXEC PATH through the current
native API. See [the completion audit](../validation/fx-bc-dos.md).


## DFP9 window and video policy (fx-bc round 4)

Display toolbar changes both rendering and input geometry. With the toolbar
hidden, all 640 by 480 guest pixels occupy the client surface. The window menu
remains available for clipboard/properties/full screen. Scroll offsets clamp to
the actual viewport: at 125% the maximum vertical offset is 119 with the toolbar
and 96 without it; at 100% those limits are 28 and zero.

Restore settings on startup restores the previous viewport zoom, font, scroll
position and window/full-screen usage. Automatic view updates preserve the
configured Font/Screen defaults. Clearing Restore ignores the saved view on the
next launch and retains it for re-enabling; changing an explicit Font/Screen
choice replaces that saved view. Desktop v2.2 reports current and normal outer positions and minimized/maximized
state in CONFIGURE. DFPA restores them through CREATE on the next launch and
keeps them per original profile identity. The backing remains 640 by 480;
maximizing places that fixed DOS surface at the workspace origin.

Fast ROM emulation bypasses only the unchanged private F000:0100 video BIOS
stub. An INT 10h hook always receives the interrupt. Clearing the setting uses
the private ROM stub and its original interrupt/IRET frame. Both routes use the
same checked synthetic video BIOS, rather than borrowing physical firmware.
CREATE boot flag SLOW_VIDEO selects the compatibility route before boot.

Dynamic video allocation keeps the existing on-demand VBE backing. Clearing it
sets CREATE RETAIN_VIDEO, allocating/pinning the existing 1 MiB VBE buffer before
the guest starts, within the same admitted pool/quota, and retaining it until VM
teardown. Legacy VGA plane storage is fixed in both modes. The PIF codec carries
video flags in the 386/VMM video groups and window flags in the VMM window group.
Apps.inf emt selects the same fast-ROM policy; its obsolete rvm hint stays ignored,
as Microsoft Q130971 specifies. No new global memory limit is introduced.

The native command remains 136 bytes. DFP1 through DFP8 records migrate to DFP9
with the toolbar, restore and dynamic-video defaults enabled. SLOW_VIDEO and
RETAIN_VIDEO occupy bits 1 and 2 of the existing CREATE boot flags; zero preserves
the default fast-ROM and on-demand backing choices.


## Physical CiukiDOS restart and outer placement (fx-bc round 5)

Lead decisions, 2026-11-06: DOS mode is a reboot after complete orderly
shutdown, not a resident exclusive VM or a live transfer of disk ownership.
The loader reserves its E820-checked 40000h–61000h staging/stack window and
uses SS:SP=6000:1000 for K2043's pre-initialization BIOS calls. It consumes
`/System/DOSBOOT.CFG` before entering the same unified
kernel at 0060:0000 on physical FAT32 C:. It checks clean-shutdown/no-error
FAT bits after consuming the selection. Dirty C: returns through the GUI's
existing ScanDisk path. A failed consume cannot enter DOS; the next normal
boot is CiukiOS. Root CONFIG.SYS/AUTOEXEC.BAT stay untouched.

The native shutdown worker stages `/System/DOS/CONFIG.SYS` and AUTOEXEC.BAT,
commits both, then arms the fixed 512-byte one-shot. Typed SYSTEM settings
keys DOS_CONFIG (7), DOS_AUTOEXEC (8) and DOS_BOOT (9) retain the existing
administrator policy; direct mutation of the boot selector and DOS subtree
is sealed. No SYSTEM descriptor is handed to the client. The desktop closes
programs through G3, finishes auxiliary/session work, closes descriptors,
and requests the ordinary reboot path (through LOGON in a LOGON session).
That path flushes/unmounts storage and quiesces devices before reset.

The canonical image adapter exposes the exact qualified unified KERNEL.SYS
and COMMAND.COM bytes outside the private V86 image. A private CDOSREAL cookie plus BH=C7h selects the
physical CONFIG path in that same kernel; the cookie is consumed before CONFIG. Without CIUKIDF.SYS the existing
local FAT backend stays active. Custom CONFIG lines execute as real DOS
configuration, including external device drivers. The owned REALDOS.COM
primary wrapper runs nonpermanent FreeCOM; AUTOEXEC runs the custom commands,
working directory/batch and selected program, then WIN.COM. Current
configuration calls the Windows-folder DOSSTART.BAT, falling back to C:\DOSSTART.BAT.
EXIT, interpreter end, failed EXEC and WIN.COM flush DOS before a BIOS reset.
The DOS_MODE v2.2 tail carries the original profile key separately from the
executable's actual alias/command and can append an explicit physical working
directory (a length followed by bytes). Files retains physical short aliases
before mapping native C: to the V86 D: namespace. Those independent physical
aliases pass through DOS Box and the authorized desktop request into the
shutdown worker. Explicit Start in overrides the saved profile folder; absent
Start in retains the profile/executable-folder fallback. Staging switches the
DOS drive before CD and skips the program if CD fails. Older packet extents
stay valid; an older receiver refuses the longer record rather than discarding
its directory. The complete request must fit the existing 256-byte IPC payload;
oversize input is refused before shutdown without truncating any field.

Only native root has a known physical drive assignment (C:). Automatic
physical restart refuses a startup prepared for removable media or supplied
by an older launcher without the physical aliases; a V86 D:/E: alias or long
profile key is insufficient to infer a post-reboot drive. Ordinary V86 launch
keeps its existing drive mapping. Explicit typed physical-mode commands retain
their physical DOS meaning, including custom-driver drive assignments.

DFPA migrates DFP1–9 and stores outer position, normal position, minimized
and maximized bits. v2.2 extends v2.1 CONFIGURE to 40 bytes, appending the
20-byte `ciuki_desktop_placement`. CREATE optionally appends a version-1
placement after the existing resize policy. Old protocol extents remain
unchanged. Maximizing/minimizing retains the normal position, and desktop
clamping handles changed display/workspace geometry. A saved minimized
program uses the existing delayed-minimize policy: first submit its startup
command, then minimize without requiring the user to restore it to start.
Restore off ignores incoming placement and retains the saved position for
re-enabling. Open property drafts receive the latest accepted placement.

Host evidence and exact remaining requirements are in
[fx-bc-dos validation](../validation/fx-bc-dos.md). The pinned Watcom kernel
rebuild is blocked by this sandbox's 32-bit `wmake` SIGSYS. No current-source
DOS kernel binary, physical-driver or image qualification is claimed. The
lead must rebuild/qualify that fork before the canonical image. Programs for
physical mode must be present on physical C:; a private V86 C: journal is not
exported or handed to DOS by this restart. Protected, the configuration
wizard, complete foreign custom PIF records and private PATH discovery remain
explicit DOS-3 work.

## DOS-3 completion: Protected, Suggest/Configuration, PIF sections, private PATH (fx-bc round 7, dos2)

This section supersedes the earlier statements that Protected, the
Suggest/Configuration wizard, the binary CONFIG/AUTOEXEC PIF records and the
AUTOEXEC PATH lookup are absent. Sources and decisions:
[fx-bc-dos2](../validation/fx-bc-dos2.md).

- **DFPB profile.** Adds `protect` (Memory "Protected"), `suggest`
  (Advanced "Suggest CiukiDOS mode as necessary", default on) and `realmode`
  (the PIF95.H `RMOPT_*` options Apps.inf or the Configuration dialog named).
  DFPA records migrate with Protected off, Suggest on, no options.
- **Protected.** CREATE boot flag `CIUKI_DOSVM_BOOT_PROTECT`. The DFV2 final
  bind records the kernel text, kernel data and CIUKIDF extents as system
  ranges (`dos_unified.h` `struct dfv2_protect`). Application INT 21h output
  buffers (USER provenance) that overlap them are refused with CF=1/AX=5
  before the kernel runs; calls issued from kernel or driver code are SYSTEM.
  The structures the bind validated are re-checked at every process event; a
  damaged one stops the VM (`DOSVM_FAULT`, `[dosvm] protected_violation`).
  Page-granular write trapping: see the fx-bc-dos3 section below.
- **Suggest and Configuration.** A program Apps.inf marks `dos`, not already
  in CiukiDOS mode, gets the suggestion before its command is typed; Set up
  opens the Advanced settings prefilled for review. Configuration... offers
  EMS, mouse, CD-ROM, disk cache, DOSKEY and sound from this machine's own
  CONFIG.SYS/AUTOEXEC.BAT or installed driver files (`dosmode_wizard.h`,
  `dosbox_machine_scan`), adding and removing exactly their lines.
- **PIF sections.** Every section is parsed; the 4.0 flags and the CONFIG
  SYS/AUTOEXECBAT 4.0 records are read and written; Write .PIF file merges
  into the PIF it replaces and changes only the edited fields, keeping
  unknown bits and the NT 3.1/4.0, COMMENT or newer sections byte for byte.
- **Private PATH.** `CIUKI_DOSVM_PRIVATE_FILE` reads the private C: without
  a VM; `dospath.h` evaluates C:\FDAUTO.BAT (PATH, SET, %VAR%, CALL, GOTO,
  IF EXIST) and the PIF lookup follows that PATH (guest C: private, D: the
  native root) after the program folder and \Windows\PIF.

## DOS-3 Protected pages in the V86 monitor (fx-bc round 7, dos3)

Sources and decisions: [fx-bc-dos3](../validation/fx-bc-dos3.md). This
completes Protected; the dos2 INT 21h checks and structural re-checks stay.

- **Pages.** At the first DFV2 gate call after DOS ready (the kernel's
  relocated INIT code has finished) the DFV2 adapter arms
  `dosvm_protect_arm` (`src/kernel/vm/dosvm_protect.inc`): every 4 KiB page
  wholly inside the kernel data, resident kernel text or CIUKIDF range
  (conventional memory, never page 0) loses its R/W bit for ring-3 guest
  code; the A20-off alias at 100000h-10FFEFh follows its low page.
- **Writers.** System code may write them: the kernel image from 0060:0000 to
  the first MCB, the DOS-owned "SD" arena blocks (DEVICE=/DEVICEHIGH
  drivers) and the conventional DOS-owned "SC" block that holds the DOS=LOW
  resident text, read once from the arena (`dos_unified_system_spans`).
  Code running on the kernel's stack (SS:SP inside DGROUP: a TSR the kernel
  calls, an IRQ handler that interrupted DOS) is system as well. Firmware
  and VMM stubs (F0000h-FFFFFh, C0000h-C8FFFh, below 0600h) keep the current
  state. The VMM's own stores (`dosvm_write`, DMA, the DFV2 IFS) are never
  refused.
- **States.** CLOSED while application code runs; DATA (kernel data and
  CIUKIDF writable) when a V86 return lands in system code at a DOS vector's
  IVT target (INT 20h-2Fh) or on the kernel's stack (a DOS call resuming);
  ALL after a write fault from system code. Any return to application code
  (V86 outside the system spans, or protected mode) closes the pages; while
  they are open the VM runs without VME, so the kernel's IRET traps.
- **Violation.** A write fault on a protected page from application code
  (V86 or a DPMI client) stops the VM with `DOSVM_FAULT` and the dos2
  record `[dosvm] protected_violation ... structure=<kernel data|kernel
  text|CIUKIDF device> ... source=page linear=... pm=... cs=... eip=...`.
- **Records.** `[dosvm] protected_pages vm=... pages=... data=... spans=...
  kernel=...` at arming (or `protected_pages refused`), and
  `[dosvm] protected_pages_stats ... opens=... closes=... system_faults=...
  violations=...` before the VM's stop record.

## The CiukiDOS drive in CiukiDOS mode (fx-gap61 G4, DOS-9)

Windows 98 ends every task, loads real-mode MS-DOS with the program's
CONFIG.SYS/AUTOEXEC.BAT and runs the program on the same disks its MS-DOS
Prompts used (Resource Kit `wrkc25_3.htm`, "Changing Memory Settings").
Until this lane the physical session saw only this computer's C:, while a
CiukiOS DOS Box C: (the unified base plus the user's journal) lives only in
the VMM: a program kept in a DOS window, the bundled Games titles and the
Suggest proposal for them started nothing in CiukiDOS mode.

- Before the restart the desktop's staging asks the kernel for
  `CIUKI_DOSVM_DRIVE_EXPORT` of the namespace (0, the DOS Box drive; a
  Games title's own namespace for its command). The merged drive is written
  to `DOSM<n>.IMG` in the owner's DOS store (read-only, hidden, system),
  behind an 8-sector header that lists the file's whole-disk sector runs.
- The generated CONFIG.SYS loads `C:\SYSTEM\DOS\CIUKIDSK.SYS <lba> <nonce>`
  before every custom driver. The block driver finds the header by LBA and
  nonce on the BIOS fixed disks (EDD 41h/42h) and serves the drive's FAT16
  volume as a DOS block device (next letter after the computer's own disks).
- REALDOS.COM finds the driver in the device chain and passes its letter as
  AUTOEXEC.BAT's `%1` (`CIUKIDRV`). A DOS-window path maps C: to that drive
  and D: to this computer's C:; removable E: is refused before the restart.
  Restart in CiukiDOS mode opens its prompt on the drive with a two-line
  hint. C: stays the computer's disk, the one the machine's own drivers and
  DOSSTART.BAT name.
- On the way back the first reader of the namespace (DOS VM open, the
  PRIVATE_FILE/PRIVATE_ENTRY/TITLE/SAVE operations) runs `DRIVE_ABSORB`:
  every changed sector goes into the same journal as one commit, then the
  image is deleted. A journal changed since the export (a cancelled restart
  followed by a DOS window) keeps its data; the image stays as `DOSM<n>.OLD`.
  A cancelled or failed staging drops the image unread.

Differences from Windows 98, recorded: the drive letter in CiukiDOS mode is
not the window's C:, so a program that stores absolute `C:\` paths of its own
files on the CiukiDOS drive finds them only under the new letter; a custom
AUTOEXEC.BAT runs on this computer's C:. The export needs the drive's size
(128 MB for the Base image) free on C: and at most 326 file fragments.
Evidence and sources: [fx-gap61-dosmode](../validation/fx-gap61-dosmode.md).
