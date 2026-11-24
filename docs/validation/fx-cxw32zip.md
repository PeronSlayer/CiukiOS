# fx-cxw32zip — W32 samples and ZIP stage/run

Implementation date: 2026-11-24. This is host evidence and a guest recipe,
not a runtime promotion of any inventory row. The manifest now has 247 checks,
351 declared rows and 291 rows with a check. A check's PASS proves its named
sample; it does not qualify every application or export in that row.

## Sources and decisions

The owner's read-only Windows 98 Resource Kit was consulted at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc28_4.htm` describes the
Win16 segmented subsystem separately from Win32's linear model, and
`wrkc27_2.htm` describes Details in an application-fault message. The Win16
witness therefore runs an existing normal-CRT NE program through win16host,
not an NT NTVDM model; the crash witness requires a real unhandled user fault,
the desktop's Details state, a matching crash file and process retirement.
`wrkc02_1.htm` describes CAB-backed Windows Setup; this ZIP witness does not
claim Windows Setup/CAB or original installer compatibility.

| Primary source | Repository comparison and decision |
| --- | --- |
| [Microsoft PE/COFF](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format) | Reuse the RTFM PE builder and real KERNEL32 imports. The loader sample additionally resolves and calls an export, refuses an absent export and releases its module. Parsing a PE alone is not runtime evidence. |
| [ReadConsole](https://learn.microsoft.com/en-us/windows/console/readconsole) | A CUI PE uses real console handles, output, and line input (`ok` plus CR/LF). The Terminal owns the window; predicates retain the launched PE's PID rather than using the Terminal PID. |
| [Rich Edit versions](https://learn.microsoft.com/en-us/windows/win32/controls/about-rich-edit-controls), [PathCombineA](https://learn.microsoft.com/en-us/windows/win32/api/shlwapi/nf-shlwapi-pathcombinea) | Load RICHED20 before creating RichEdit20A; set/read exact text. Independently create a list view and check its count, and combine bounded authored paths with SHLWAPI. These supplement the existing dialog/control fixture. |
| [CoInitialize](https://learn.microsoft.com/en-us/windows/win32/api/objbase/nf-objbase-coinitialize), [IShellLinkA](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nn-shobjidl_core-ishelllinka), [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links), [GetPath](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-getpath) | Create ShellLink through OLE, set Target/arguments/working directory/hotkey/show/icon, save through IPersistFile, load a fresh object and read every value back (`SLGP_RAWPATH` for the authored, nonexistent target). Release both interfaces and balance successful COM initialization. The scratch shortcut is removed even on failure. No global registration is changed. |
| [Taskbar](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar), [WM_DROPFILES](https://learn.microsoft.com/en-us/windows/win32/shell/wm-dropfiles) | Reuse native/Win32 clipboard interchange and the tray fixture; add actual Alt+Tab and task-button minimize/restore observations to the Win32 fixture. File-drop receiver and shell-folder qualification remain explicit limitations, not evidence inferred from tray activation. |
| [MS02-054](https://learn.microsoft.com/en-us/security-updates/securitybulletins/2002/ms02-054), [Microsoft extraction interaction](https://support.microsoft.com/en-us/windows/experience/storage-filemanagement/zip-and-unzip-files) | Preserve fx-xf6's Plus! 98/ME/XP compressed-folder product choice. Stock Windows 98 did not ship compressed folders. Open remains read-only; Extract All and the native command share the existing extractor and require a fresh destination. |
| [PKWARE APPNOTE 6.3.10](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT), zlib 1.3.1 [unzip.c](https://raw.githubusercontent.com/madler/zlib/v1.3.1/contrib/minizip/unzip.c), [ioapi.h](https://raw.githubusercontent.com/madler/zlib/v1.3.1/contrib/minizip/ioapi.h), [inflate.c](https://raw.githubusercontent.com/madler/zlib/v1.3.1/inflate.c) | Reuse the existing minizip/zlib consumer and its rejection/rollback corpus. Add a deterministic deflated archive containing an authored PE and README; compare extracted bytes through the production reader. No decompressor, format limit, vendored library or public ABI changes. |
| [Info-ZIP UnZip](https://infozip.sourceforge.net/UnZip.html) | The independent utility distinguishes listing, testing and extraction. The witness additionally launches the extracted authored PE; it does not expand the existing consumer's supported methods. |

## Row → check → record

All new successful Win32 samples also require a zero normal exit and reject a
crash, except the NE fixture (its pinned result is 7) and the deliberate crash.
`%PID%` is substituted by the driver; only records inside that check's current
run slice count. The stage executable is launched after Files, so ZIP checks
use the stage record and `ran.txt`, rather than binding its exit to Files' PID.

| Row | Checks | Required observation and remaining scope |
| --- | --- | --- |
| W32-1 | `cx4.loader` | `[rtfm] loader import=1`, `missing=1`, `release=1`; static PE imports are also checked on the host. Not an ordinal/TLS/relocation/DllMain corpus or an original-title result. |
| W32-3 | Existing `w32.dialogs`, `cd.filedlg`; new `cx4.upper`, `cx4.links` | Dialog/control and file-dialog fixtures must exit zero. New records require listview, richedit and path results separately, plus COM creation, setters, save, load and exact field roundtrip. This is a collection of concrete samples, not whole OLE, COMCTL, COMDLG, RICHED20 or SHLWAPI conformance. Current-image Wine gates and application cases remain. |
| W32-6 | `cx4.console` | `handles=1`, `output=1`, `input=1`, exact PE exit; real typed input and console window lifetime. Does not cover every console control/event/character-cell operation. |
| W32-7 | `cx4.win16` | Existing Open Watcom `hello16.c`, shipped as `area-hello16.exe`, must exit 7 normally. It proves a normal NE/CRT launch and GetVersion, not Win16 UI, printing, thunking or installer completion; retain `acc-win16-install`. |
| W32-8 | `cx4.fault` | `armed=1`, matching PID and `c000001d` crash, actual desktop `fault=1`/`details=1`, scratch crash text, successful writer completion and crash exit. The underlying window must retire after Close. Ordinary/unclaimed faults keep their original owner-log routing. |
| W32-9 | Existing `cxcb.interchange`, `cx2.tray_fixture`, `cx2.clipboard_formats` | Exact native/Win32 text and multi-format transfer, delayed rendering, taskbar minimize/restore, Alt+Tab focus, flash, tooltip and left/right tray callbacks. WM_DROPFILES/native receiver coverage is still the separate DD-5 gap; no shell-folder matrix is inferred. |
| W32-10 | `cx4.links` | Target, arguments, Start in, shortcut key, Run and icon path/index survive IPersistFile save/load. Properties UI, Change Icon picker, Find Target and moved-target search still need their existing integration/manual qualification. |
| XF-6 | `cx4.zip_command`, `cx4.zip_folder` | README and PE exist only after extraction; `ran.txt=Stage42` and `[rtfm] stage ran=1` appear after launching the extracted PE. Command re-extraction must return `-EEXIST` (`-17`) without changing existing outputs. Folder recipe first observes the read-only prompt, then uses Extract All and runs the ordinary extracted file. |

## Isolation and cleanup

`fixture:zip` exclusively copies the shipped `area-stage.zip` into the usual
area scratch transaction. It refuses a missing, empty, oversized or nonregular
source and an existing destination. The copy handles short/interrupted I/O,
sync/close errors and removes its own failed output. Both ZIP recipes remove
their archive, extracted PE, README and execution marker at transaction cleanup.
The non-GUI extraction launch keeps the command's exact argv: the driver's
private Files Undo option applies only to GUI sessions. Its argument selection
has regression cases for the extraction token and a lookalike option.
Fixtures use fresh temporary directories and remove files on their normal exit;
the staging marker belongs to the area transaction.

The deliberate crash skips RTFM's normal temporary-directory creation. Its
window must be claimed by a live self-test scope and its executable must be
`rtfm-fault.exe` before the desktop captures scratch routing. The worker writes
the real fault through the existing crash formatter/rotation writer into
`AT_SCRATCH_DIR/Fault/WCRASH0.TXT`, without rotating the user's crash history.
A pending-writer counter is published by the private observer. The driver
waits for it before removing or reusing scratch, including cancellation;
a writer that does not drain fails cleanup and stops the run. Ordinary crashes
and a stale/foreign scope retain the existing routing. No public record or
opcode was added, and there is no new panic path.

Host tests run the actual new fixture bodies with independent API doubles,
fail each successful-path operation, verify module/COM/window/handle release,
feed actual record spellings through the C model with omitted, rejected,
wrong-PID and wrong-run cases, test exclusive scratch copying and crash-scope
authority, and use the production ZIP extractor on the exact shipped corpus.
The existing desktop observer replay checks true and unrelated fault PIDs.
The fault PE is disassembled to verify `ud2`; no host result is described as
a guest unhandled-exception result.

The target compile uses this worktree's SDK overlay before its kernel headers,
then the installed SDK's standard headers. This preserves SDK function
declarations while checking current ABI definitions without rebuilding or
writing the shared SDK. The ZIP copy buffer is 2 KiB to stay within the target
compiler's existing 4 KiB stack-frame limit.

## Guest handoff

After the lead builds one canonical integrated image, run the new samples and
their reused checks through the normal area request mechanism, in manageable
selections (the `only=` argument is bounded):

```text
ciuki-areatest run only=cx4.loader,cx4.console,cx4.upper,cx4.links
ciuki-areatest run only=w32.dialogs,cd.filedlg,cx4.win16,cx4.fault
ciuki-areatest run only=cxcb.interchange,cx2.tray_fixture,cx2.clipboard_formats
ciuki-areatest run only=cx4.zip_command,cx4.zip_folder
```

Fetch each completed report and BOOT.LOG before starting the next selection.
Judge it with `scripts/test/area_selftest.py summary`; retain the image hash,
complete log slices, figures and report. Run ZIP UI cases in both EN and IT.
Verify the owner's pre-existing crash reports are unchanged and no scratch
objects or fixture processes remain. Current-image application/Wine gates,
Win16 install/app, shortcut UI and real installer/DOS-VM migration remain
separate guest acceptance. No guest, image or hardware evidence was produced
in this lane. Exact host results and sandbox reruns are in
`build/codex/cxw32zip-report.md`.
