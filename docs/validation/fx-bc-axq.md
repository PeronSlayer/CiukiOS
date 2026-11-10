# fx-bc-unsandboxed lane `axq`: AX, DOS-9 and CP-8 checks on the host

- **Directive:** `docs/directives/fx-bc-unsandboxed.md`, lane `axq` (rows AX-2, AX-3,
  AX-6, AX-8, AX-9, AX-12, AX-14, AX-17, DOS-9, CP-8).
- **Date:** 2026-11-11, worktree `wt/fx-bc-axq`, base `663a9a415`.
- **Earlier evidence:** `fx-bc-ax.md`, `fx-bc-dos.md`, `fx-bc-cp.md`. Those rounds ran in the
  Codex sandbox: LeakSanitizer could not inspect threads under ptrace, Wine was denied its
  server socket, and the 32-bit Watcom `wmake` died with SIGSYS.
- **Host:** Linux with `kernel.yama.ptrace_scope=1` (LeakSanitizer works), Wine 11.20 in WoW64
  mode, the pinned Open Watcom 1.9 under `build/tools/openwatcom-1.9`, libx86emu headers.
  Every suite ran with `nice -n 19`. No QEMU, no image build.

## 1. Checks that were blocked, now run

| Blocked check | Row(s) | Result on the host |
| --- | --- | --- |
| `test_paint_rgb.py` (leak-enabled) | AX-3 | exit 0; allocation ledger empty, LeakSanitizer clean |
| `test_g27b.py G27BTests.test_transfer` | AX-8 | exit 0; X/Y/ZMODEM/Kermit protocol fixture, LSan clean |
| `test_briefcase.py` | AX-12 | exit 0 (1 test, frame pins), LSan clean |
| `test_system_clipboard.py ClipboardTests.test_viewer` | AX-10 (shared) | exit 0 |
| `test_native_metafile.py` | AX-10 (shared) | exit 0, 3 tests |
| `test_terminal.py` | AX-17 | exit 0, 4 tests |
| `scripts/test/host_kernel_tests.sh --abi` | AX-17 | exit 0; **4061** target/native contract checks; the i386 runtime probe runs (`native -m32 available`); 107 devctl commands distinct |
| WSH real engine on a reference host (`test_wsh.py`) | AX-14 | was a skip; now **ran and failed** (section 2), fixed, exit 0 with 11 tests |
| `scripts/unified_fork.py --build` | DOS-9 | exit 0; `wmake` builds; KERNEL.SYS 71 812 bytes, SHA-256 `0958d6fc…bd9f`; CIUKIDF.SYS 2 446 bytes, `36f5288d…d884` |
| `tests/host/dos/run_unified_binding.sh` (end-to-end `unified_binding.py`) | DOS-9 | exit 0; two fork builds plus the pristine patch-0001 build, 24 libx86emu CPU boots, FCB/NLS probes, f3-48 battery identical on pristine and fork (26/27 PASS on both; D48020 fails on both in this BIOS-only harness, unchanged) |
| `tests/host/dos/run_unified_file.sh` | DOS-9 | `GROUP PASS unified-file`; writes `fork-qualified.json` (`cpu_boot` and `ifs` PASS); fork-a, fork-b and the standalone build have the same kernel hash, which is also the hash in the integration tree's qualification record |
| `tests/host/dos/run_file_api.sh` | DOS-8/DOS-9 | 8/8 groups green (previously 5/7 with two LSan groups red) |
| `test_certificates.py` | CP-8 | exit 0, 9 tests including EC and RSA mutual TLS against OpenSSL |
| `test_content_advisor.py` | CP-8 | exit 0, 6 tests |
| `test_control_extensions.py` | CP-8 | exit 0, 3 tests |
| `tests/host/lwip/dialup_run.py` | CP-8 | exit 0; real lwIP PPP over the COM fixture (LCP/PAP/CHAP-MD5/MS-CHAPv2/CCP-MPPE/IPCP/DNS), nm check |
| `test_control_completion.py` | CP (Internet page frames) | exit 0 |
| NetSurf `test_surface` (v3, registered, chrome cursor) | CP-8 browser surfaces | exit 0, 3 tests with the forced LSan teardowns; the recipe rebuilt the stale host prefix from this source state first |

## 2. Defects found by the real WSH engine run

Running the candidate engines needed two harness corrections before any script ran.

1. **The reference test could never load a candidate.** winebuild stamps every Wine module
   with `Wine builtin DLL` at DOS-header offset 0x40. Wine's loader
   (`dlls/ntdll/unix/loader.c`, `load_builtin`) returns `STATUS_DLL_NOT_FOUND` for such an
   image under a native-only load order (`jscript=n`), and with a builtin order it loads
   Wine's own module instead, so the old test could only fail or test Wine itself.
   `wine regsvr32` then reported `Failed to load DLL`. The test now copies each candidate
   with only those 32 DOS-stub bytes cleared (a separate test proves every other byte is
   identical and that `e_lfanew` lies beyond the marker), installs the copies in the
   prefix's 32-bit system directory as Windows 98 WSH setup installs them in
   `C:\WINDOWS\SYSTEM`, registers them there and runs `cscript.exe` from there, so the
   imports between candidates (`wshom.ocx` → `scrrun.dll`) resolve to candidates.
2. **The self-authored JScript fixtures used `Count` as a property.** In the pinned IDL
   (`dlls/wshom.ocx/wshom.idl`, `programs/wscript/ihost.idl`) `Count` is a method
   (`[id(1)]`) and `length` the property; `ITypeInfo::Invoke` matches
   `invkind & wFlags`, so a JScript property get returns `DISP_E_MEMBERNOTFOUND`.
   Microsoft documents `Count` as the VBScript method and `length` as the JScript property
   ([Count Method](https://learn.microsoft.com/en-us/previous-versions/6x47fysb(v=vs.85)),
   [length Property](https://learn.microsoft.com/en-us/previous-versions/6kz722cz(v=vs.85))).
   The JScript fixtures now use `length` and `Count()`; the VBScript fixtures keep `Count`.

Then the engines ran and exposed three product defects in the shipped WSH candidates
(`scripts/win32/wsh.py` builds and stages them into the image):

| Defect | Source | Fix |
| --- | --- | --- |
| **JScript assignment to a call result fails.** Microsoft's own WshEnvironment sample is `WshEnv("TestVar") = "Windows Script Host";` ([Remove Method](https://learn.microsoft.com/en-us/previous-versions/218yba97(v=vs.85))). With a global variable the candidate threw `E_FAIL` (the `disp_call(propput) on builtin object` FIXME); with a function-local variable it **aborted** on the assertion in `disp_call_value` (`flags` admits only METHOD/CONSTRUCT). Wine 11.20's own jscript has the same defect (E_FAIL and assertion reproduced). | pinned Wine 10.0 `dlls/jscript/engine.c` `exprval_call`, `dispex.c` `disp_call`/`disp_call_value` | `adapt_jscript`: for `DISPATCH_PROPERTYPUT`, the value held by the reference (stack slot, scope or JScript-object member, or plain value) is the callee; an external IDispatch receives PROPERTYPUT on `DISPID_VALUE` with the `DISPID_PROPERTYPUT` named argument through `disp_call`, the same path as `env.Item(name) = value`; a member of an external object keeps the member put; a JScript function or a primitive raises `JS_E_ILLEGAL_ASSIGN`. Compound assignment (`+=`) follows. |
| **`WshShell.ExpandEnvironmentStrings` returns one character too many.** `ExpandEnvironmentStringsW` counts the terminator and the BSTR was allocated with that count: `"%X%"` gave `"woof\0"` (length 5), so JScript comparisons failed. VBScript string comparison hid it. Upstream master still has it. | `dlls/wshom.ocx/shell.c` | BSTR length excludes the terminator; if the environment grows between the size query and the expansion, the call retries; a shrink is trimmed to the exact length. |
| **Script errors had no location.** The host printed only the description, or `Script error` when the engine supplies none (E_FAIL, `DISP_E_*`). Windows Script Host reports script, line, character, error text and code; cscript prints `file(line, char) source: description`. | CiukiOS `OnScriptError` adapter in `wsh.py` (`programs/wscript/main.c`) | The report now has `script(line, char) source: description (0xHRESULT)`, with `FormatMessage` text or `Error` when no description exists, in both the console and the interactive message box. `run_script` parses with `ulStartingLineNumber` 1, so engine lines are already 1-based; characters are zero-based. |

Class audit (BSTRs sized from a Win32 count that includes the terminator) across the pinned
`wshom.ocx`, `scrrun` and `wscript` sources: `GetEnvironmentVariableW`, `GetUserNameW`,
`GetComputerNameW` and `GetCurrentDirectoryW` callers already subtract one; `wscript`'s
`MultiByteToWideChar` count has no terminator. `scrrun` `create_folder` allocated the
`GetFullPathNameW` size, so `build_path` saw the terminator as the last path character
(a root folder's `CreateTextFile` produced a doubled separator and an overlong BSTR); it is
fixed the same way (`adapt_scrrun`). No script-visible symptom of that instance was found:
`Folder.Path` copies with `SysAllocString`, and `CreateFileW` accepts the doubled separator,
so it has no runtime regression of its own.

Regression evidence: with the new test, the candidate built from the old recipe
(`build/codex/fx-bc-axq-wsh`) fails at the JScript fixture (`Script error` at
`env("CIUKI_WSH_FIXTURE") = "woof"`); the fixed candidate passes both fixtures, all four
timeout runs (`//T:0` with the script property and `//T:1` from the command line, JScript and
VBScript, each ending with exit 1 and `script execution time exceeded`) and the two
error-report fixtures (`wsh_error.js(3, 1) … (0x80020003)`, `wsh_error.vbs(2, 1) Ciuki WSH
fixture: woof failure (0x800A0203)`). All ten candidates still have zero unresolved imports
against the integration tree's core and upper PEs, and the registry defaults still match
`apps/w32srv/wsh_defaults.inc`.

## 3. Leak gates no longer disabled

The directive does not accept `detect_leaks=0` where LeakSanitizer can run. These harnesses
of the lane's rows disabled it; they now run with leak detection and pass:

| Harness | Row | Result |
| --- | --- | --- |
| `tests/host/win32/test_wsh.py` (6 subprocesses) | AX-14, AX-6, AX-12 | 11 tests OK |
| `tests/host/proc/test_pipe.py` | AX-17 | OK |
| `tests/host/desktop/test_terminal.py` (`terminal_test`) | AX-17 | 4 tests OK |
| `tests/host/desktop/test_com_bridge.py` | AX-17 | OK |
| `tests/host/desktop/test_paint.py` | AX-3 | 2 tests OK |
| `tests/host/desktop/test_games.py` (serial) | AX-8 | OK |
| `tests/host/desktop/test_wordpad.py` | AX-2 | 10 tests OK |
| `tests/host/desktop/test_accessories.py` (Viewer/TWAIN, Recorder, mixer, MCI, CD) | AX-6, AX-9 | 18 OK, 1 skip (image inventory needs a desktop build) |
| `tests/host/dos/run_file_api.sh` (6 groups) | DOS-8/DOS-9 | 8/8 groups |

`test_accessories.py` run as a script failed in `test_recorder` with
`ModuleNotFoundError: No module named 'tests'`: `recorder_fixtures.py` imported the ADPCM
oracle as `tests.host.win32.codecs`, which resolves only when the repository root happens to
be on `sys.path` (`python3 -m unittest` from the root). The module now puts the root on
`sys.path` itself; the Recorder test passes with leak detection.

## 4. What remains, and why

- **AX-14:** the engines, Automation providers and watchdog now run on a Wine reference host;
  execution inside CiukiOS (its own kernel32/ole32/oleaut32 under the PE loader) is a guest
  check for the lead (section "lead checks" of the report). URL shortcuts, the no-script
  Settings UI, remaining host switches and MPR/print services stay as listed in the row.
- **AX-2, AX-3, AX-6, AX-8, AX-9, AX-12, AX-17:** every host gate is green with
  LeakSanitizer. The remaining items in those rows are implementation or interoperability
  work (floating mini-frames, out-of-process OLE, proprietary TWAIN drivers, `.ht`
  interchange, docking events, DOS/Win32 standard-handle bridges, hardware capture/codecs),
  or guest/hardware qualification; none is a sandbox limit.
- **DOS-9:** the current-source kernel builds and boots in libx86emu; physical-FAT boot
  through the loader, Restart in CiukiDOS mode and real drivers/programs need the canonical
  image on QEMU and hardware.
- **CP-8:** all the row's host gates are green; original sites and serial peers remain lead
  checks.
