# Windows stock-program launchers

## Sources and implementation decision

The owner's Windows 98 SE `copy1.inf` and `copy2.inf` place the stock
executables in Windows (dirid 25/10), MSCONFIG in System (11), and WordPad
and Paint in Program Files/Accessories (28710). `applets.inf:424` and
`wordpad.inf:238` register their executable names under machine App Paths.
These files were read in place in the main checkout; no media is vendored.

Windows 98 Resource Kit `wrkc31_5.htm`, “Class Definition Keys”, describes
the Notepad open command and the need to quote document names containing
spaces. Its `wrkappf_2.htm` and `wrkc20_4.htm` describe Notepad as a text
editor and WordPad as a text processor. The local text was consulted
read-only at `/home/peronslayer/Desktop/CiukiOS/build/rskt`.

Primary online references:

- [Microsoft: Application Registration](https://learn.microsoft.com/en-us/windows/win32/shell/app-registration)
  describes the machine App Paths default value as the executable's full
  path. A Path value is optional. Only machine registration is used here,
  matching the Windows 98 installation files, rather than modern per-user
  application registration.
- [Microsoft: CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
  defines explicit application names, writable command lines, inheritance
  of environment/current directory and closure of child process handles.
- [Microsoft: Parsing C command-line arguments](https://learn.microsoft.com/en-us/cpp/c-language/parsing-c-command-line-arguments)
  distinguishes the image token from the remaining quoted arguments.
- [Wine 10.0 WRITE launcher](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/programs/write/write.c)
  demonstrates the compatibility launcher: create WordPad, close both
  handles, exit. Its source was also read in the main checkout's pinned
  `build/external/wine-10.0/programs/write/write.c`. No code is copied.

Repository comparison: `src/kernel/proc/win32/process.c:native_arguments`
splits the child command line and converts drive-qualified file arguments
to native paths. Document launchers replace the image token and preserve
the tail, using explicit CreateProcessA of the corresponding `/Programs`
executable. The integrated review below adds the missing authenticated
desktop connection and translates application-specific argument grammars.
No shell is interposed. The second-review identity query below adds a bounded
record and service action without changing the existing ACCEPT layout.

`config/stockapps.json` records every supported Windows path, native target,
existing system icon and optional native tool selector. Dr. Watson is omitted:
hardware reports and log viewers are not an application fault debugger.
Defrag opens the existing Files disk-tool entry point. The existing CDPLAYER,
DIALER, HH and WINHLP32 payloads are kept.

The generated App Paths component uses the registry broker's versioned,
additive installation mechanism, including on persisted hives. It preserves
installer/user registrations and does not recreate deliberately removed
values after installation. Both image SFC and update allowlists enumerate
the launcher paths, including the two files in Program Files/Accessories.
The CD licence and optional Windows-component inventories include these
same paths, so the existing component classifier can account for the new
payloads without claiming arbitrary files in Program Files.

## Verification

`tests.host.win32.test_stockapps` covers the launcher entry points with
production Win32 declarations and captured CreateProcess calls, actual PE
builds, icon resources, CIUKLNK3 Read Me target/arguments, the menu census
rule, registry installation, ShellExecute App Paths and WordPad's real RTF
open routine. `StockAppsH1Tests` is opt-in with `CIUKI_STOCKAPPS_H1=1` for
the lead outside the sandbox: it runs every PE and the authored ShellExecute
probe through the i386 adapter. H1 uses native-child stand-ins. The integrated
host regression additionally connects the real native CreateProcess child
to production kernel channels and the production desktop's
HELLO/CREATE_WINDOW/CONFIGURE handling; the existing WordPad regression
opens the authored Worms-style RTF through WordPad's real open routine.
Exact commands and
results, plus sandbox-excluded i386 H1 and LeakSanitizer reruns, are recorded
in `build/codex/stockapps-report.md` by the implementer. Runtime installation
and hardware evidence remain the lead's integration responsibility.

## Integrated review corrections (fx-u13stockapps)

Research before implementation: Microsoft [MFC registration](https://learn.microsoft.com/en-us/cpp/mfc/registration?view=msvc-170)
explicitly specifies `RegEdit /S appname.reg` for installer registration. The
Windows alias must therefore address the personality's actual hives through
the authenticated REGISTRY broker, not libreg's native interchange namespace.
The native editor remains available separately. Wine's pinned
[10.0 control launcher](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/programs/control/control.c)
dispatches applet operands (including DESKTOP and desk.cpl). Translate only
applets with an existing native panel, and reject unsupported selectors.
The owner's read-only Resource Kit `wrkc10_6.htm:570-605,1102-1141` specifies
Defrag drive operands and ScanDisk `/P`/`/Preview` as non-persistent operation
without disk writes. Translate supported drive operands explicitly; refuse
unsupported unattended/all-drive/algorithm modes before starting a tool.
Explorer's existing native `--explore` and `--select=` parsers are the targets
of its compatibility grammar. Native GUI children use the existing
session-authenticated desktop service ledger; descriptor 3 and ACCEPT must
refer to the same retained channel. Native service delegation is preserved.


Implementation details and regression coverage:

- Native CreateProcess calls the existing native service delegation and then
  connects the child's session desktop through the retained service ledger.
  The child endpoint is descriptor 3. ACCEPT ignores preparing children;
  publication wakes the desktop listener again. Discard/exit releases the link.
  Console-only boots without a desktop can still run native CLI tools.
- REGEDIT.EXE selects `/Programs/regedit --windows`. Its command-line imports,
  exports, key/value deletions and Windows-hive browsing use
  `reg_remote_win32`, not native `System\HKEY_*` interchange. The existing
  REGEDIT4/5 parser and emitter are reused privately; string bytes are
  converted between UTF-8 interchange and the broker's UTF-16LE wire format.
  Authentication and HKCU mapping remain in REGISTRY. `/Programs/regedit`
  without the mode flag retains the native editor. The regression links the
  production broker and ADVAPI32, checks HKLM visibility, independent HKCU
  hives, permissions, string/DWORD/binary values, recursive export/deletion
  and reimport.
- CONTROL supports the existing native panels named by its compatibility
  table (including desk.cpl -> display); unimplemented CPLs/tab selectors fail
  with error 87 before CreateProcess. EXPLORER translates `/e`, `/n` and
  `/select,` for absolute drive paths to Files' presentation and selection
  arguments, with CRT-safe quoting. The parser regression invokes real
  `cp_page_index`, `files_parse`, `files_presentation_argument` and
  `fm_disk_tool_parse`, rather than treating a captured command as proof.
- SCANDSKW supports one C:–Z: operand and `/P` or `/Preview`; DEFRAG supports
  one C:–Z: operand and its chooser when omitted. Unsupported modes and
  unsupported floppy operands are rejected before launch. The native
  ScanDisk parser receives the root and a per-process `--preview`; Preview
  appears in the caption, disables autofix and forces scan-only flags even
  if checkbox state is changed programmatically. Preview also skips the
  persistent scan log. The worker regression
  asserts that FIX/FREE_LOST/NO_COPY never reach the scan in preview mode.
- Extended by fx-win16beta round 3 (2026-12-20,
  [fx-win16beta](fx-win16beta.md)): SCANDSKW now takes the Resource Kit's
  whole syntax `scandskw [drive:] [/A] [/N] [/P]` (several drives including
  A:/B:, `/A`/`/All` for the fixed disks, `/N`/`/NonInteractive`, and
  Windows 98 SE SCANDSKW's `/SILENT`), waits for ScanDisk and exits with its
  Table 10.7 code; invalid switches exit FFh and a launch failure FAh/FBh/FFh
  instead of a Win32 error.

The Explorer interpretation was also checked against
[Wine 10.0 explorer](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/programs/explorer/explorer.c).
[Microsoft predefined keys](https://learn.microsoft.com/en-us/windows/win32/sysinfo/predefined-keys)
confirms HKCU's mapping to the user's HKU branch;
[RegQueryValueExA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regqueryvalueexa)
is the cross-client visibility oracle. No upstream code or new public ABI
records were vendored. Exact host results and excluded lead reruns are in
`build/codex/u13stockapps-report.md`.


Final host evidence for this correction: the stock-app suite passed 12 host
checks with its two H1 cases skipped; the integrated `--stfiles` tier passed
81 tests with one blocked i386 execution skipped; all five deskprops
integration tests passed. The final rerun passed all 12 kernel tests plus
launcher arguments, the real native-channel/window exchange, native argument
parsers and the Registry Editor (16 tests total). The five affected native
units compiled for i686 with the installed SDK flags, `-Werror` and the 4 KiB
frame limit. The ABI section passed 5,238 layout checks using its target-JSON
fallback when the sandbox refused the native -m32 probe. API-reference
generation succeeded without changes.

The unchanged mandatory LeakSanitizer ScanDisk run reached both functional
PASS markers and then failed because LeakSanitizer cannot use ptrace in the
sandbox. Its leak-enabled runner was preserved; exact outside-sandbox leak
and H1 commands are in the report. No guest or hardware acceptance is claimed.


## Second-review corrections

Primary-source research: [Wine regedit, prepare_hex_string_data and export_hex_data](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/regedit/regproc.c)
uses counted ANSI/Unicode conversion for expandable and multi-string hex data;
embedded NULs are part of the value. Preserve version-5 UTF-16 wire bytes and
convert REGEDIT4 bytes at the Windows editor boundary, including export.
[Wine 10.0 CONTROL](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/programs/control/control.c)
compares DATE/TIME as a whole alias before CPL dispatch. Match all aliases
before basename extraction. Explorer conversion must follow the existing
`du_native_path` drive-root normalization, implemented without CRT imports in
the PE launcher, before Files sees the mount prefix.
[Microsoft CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
places the child in its caller's security context; a display title does not
identify the executable. CiukiOS binds native desktop permissions from the
kernel's resolved executable path on an authenticated accepted session link,
using the same catalog binding as desktop launches. An additive identity
query leaves the existing ACCEPT wire layout intact and fails closed for
unidentified clients. The kernel captures the path before publication.


The second-review identity record is `ciuki_w32_native_identity` (268 bytes:
PID, accepted server endpoint, 260-byte executable path). Service action 12,
`W32_SVC_NATIVE_IDENTITY`, is restricted to the owning session desktop and a
live accepted link; it does not change ACCEPT's 40-byte record. Literal
size/offset and constant assertions are in the ABI oracle. Path capture does
not allocate Win32 state for unrelated native launches. Both desktop launches
and accepted catalog clients share `desk_bind_application`; self-test claims
remain on the desktop's own launch path.

The handshake regression queries the kernel's identity for WordPad, Control,
Files, Tasks, Mixer and System Monitor. It runs production display, mixer,
window-list, shell-open and Folder Options handlers over the real channels.
It checks cross-application refusals, rejects unaccepted/foreign/ended peer
queries, and denies catalog permissions to `/tmp/control` despite a
misleading title. Presentation remains a host stub and is not Savage or
hardware evidence.

The REGEDIT regression now independently authors REGEDIT4 and UTF-16LE BOM
version-5 type 2/7 records, queries their type, bytes and lengths through
production A and W APIs, and checks exported REGEDIT4 hex bytes against
independent literals, including a non-ASCII multi-string and embedded NULs.
All CONTROL table aliases run through native panel lookup in both letter
cases. Explorer's dot, parent, repeated-separator and selection cases run
through conversion, `files_parse` and `fm_canonical`, with D: rooted at
`/mnt/d` throughout. Exact final host results and outside-sandbox commands
are in `build/codex/u13stockapps-report.md`.


Second-review final host evidence: stockapps 14 tests (12 passed, 2 H1 skips);
ABI 5,243 layout checks plus 128 devctl commands and 131 opcodes; all 12
kernel-core/service tests; Files 81 tests (1 i386 skip); all 11 animation
checks; all 5 compositor/window-open/startup checks; and all four changed
native units compiled as i686 objects with the installed SDK flags and
`-Werror`. API reference generation and freshness checks passed. Files still
emits nonfatal timing GAP markers for My Computer and 4,000-row cases.
The affected UI batch passes 10 tests but its native desktop model fails an
AutoPlay selection assertion at `tests/host/desktop/desktop_test.c:1020`.
Substituting HEAD's `client.c` reproduces the same assertion; AutoPlay code
and tests were not changed by this correction. This separate integration
failure remains with the lead. The unchanged ScanDisk-worker and RPC
transport harnesses reach functional PASS markers, then their explicitly
enabled LeakSanitizer fails under sandbox ptrace/seccomp restrictions.
Leak-enabled, H1/i386, canonical-image and runtime checks remain lead work;
no full-green UI, leak or hardware result is claimed here.
