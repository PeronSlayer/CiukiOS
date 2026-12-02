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
already splits the child command line and converts drive-qualified file
arguments to native paths. The launchers therefore replace the image token
and preserve the remaining command line, using explicit CreateProcessA of
the corresponding `/Programs` executable. No kernel or public ABI change
is needed. No shell is interposed. Native programs receive their existing
argument grammar: this does not add unsupported Windows switches.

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
probe through the i386 adapter. H1 uses native-child stand-ins; the kernel
host test separately checks the actual native argv path conversion.
Exact commands and
results, plus sandbox-excluded i386 H1 and LeakSanitizer reruns, are recorded
in `build/codex/stockapps-report.md` by the implementer. Runtime installation
and hardware evidence remain the lead's integration responsibility.
