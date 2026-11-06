# Win16 USER/GDI bridge evidence

## Round 3 research and decisions — 2026-11-06

Host `date -Is` checked before writing. Read the complete fx-bc-big directive,
the lead's `build/lead-scratch/launch-codex.sh`, and the frozen sibling runtime
headers. The read-only Resource Kit `wrkc28_4.htm` confirms cooperative Win16
scheduling; callback delivery must return to an owning task under P2's token.

Primary API/layout sources checked before the changes:
[Wine 10 KERNEL ordinals](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/krnl386.exe16/krnl386.exe16.spec),
[GDI ordinals](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/gdi.exe16/gdi.exe16.spec),
[VER](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ver.dll16/version.c),
[COMMDLG records](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/commdlg.dll16/cdlg16.h),
[MMSYSTEM ordinals](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/mmsystem.dll16/mmsystem.dll16.spec),
Microsoft [FINDREPLACE](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-findreplacea),
[WAVEHDR](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/ns-mmeapi-wavehdr),
and [waveOutPrepareHeader](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutprepareheader).
Pinned upstream sources were also read from the lead's Wine 10.0 checkout.
Use API and layout facts only; no Wine implementation is copied.

Decisions: route heap/selector/local-atom operations to the real runtime;
keep caller-owned far pointers and exact return widths; preserve asynchronous
buffers until completion/unprepare/drain; never pass transient scope buffers
to retained native APIs. Version install/find services share version.dll and
its committed file policy. A missing native or runtime service remains a named
failure. Host evidence cannot replace the original installer execution gates.

Additional primary sources: Microsoft
[RegSetValue](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetvaluea)
for Windows 3.1 registration-string behavior; Microsoft Press
[NE format Appendix K](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/appendix-k/)
for bounded resource/header-relative offsets; Intel
[SDM volume 3A, §§3.4.5–3.4.5.1](https://cdrdv2-public.intel.com/874249/253668-090-sdm-vol-3a.pdf)
for D/B code operand/address size and stack ESP/SP semantics; Microsoft
[KB Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM)
for paired binary flat-thunk modules/scripts. The internal typed UI bridge
does not implement those binary connectors. The DPMI 0.9 download was not
readable during this research; no new DPMI conformance claim is made.

### Round 3 implementation and final verification

390 typed entries: KERNEL 73, USER 134, GDI 85, SHELL 10, COMMDLG 9,
MMSYSTEM 52, VER 8 and TOOLHELP 19. Thirty-three packed guest records have
literal size/alignment/field-offset checks. Twenty library units plus five
runtime-binding units compile for both ELF i686 and PE32. The actual frozen
runtime heaps/selectors/loaders are compiled into host binding tests; no
replacement runtime model supplies those services.

Added real heap/selector/atom/module/resource KERNEL bindings; GDI font/object
enumeration, abort callbacks, palettes, point arrays and core bitmap headers;
Print global-output staging/rollback; retained Find/Replace owner notifications;
wave input/output and MIDI output retained headers/data with deferred callbacks;
PE-to-ANSI version trees, named/numeric NE file resources, shared registration
and real local-heap TOOLHELP enumeration. Native callbacks cannot enter Win16
directly: the runtime must wake the owning task and poll under its token.
Header snapshots/submission use the native audio guard. The new nonblocking
WinMM drain service tracks queued and fetched callbacks, and prevents callback
cookie/header release or reuse until native and bridge notification queues drain.

The multimedia test has 100 normal/revoked bridge contexts and 100 repeated
open/prepare/write/complete/unprepare/close cycles within one context. These
use fake audio endpoints over production marshaling, not guest/kernel group
execution. A separate production WinMM test checks the actual drain service
while queued, inside a fetched callback, after return and for another instance.
Callback revocation uses immutable trampoline slot identities; re-registering
the same far procedure cannot revive revoked native bytes. The read-only
cross-review found the audio race/lifetime and print rollback defects; the
fixes pass the final suite and the follow-up review found no further critical
defect in the drain/header changes.

| Exact command | Final result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 CIUKI_WIN16_RUNTIME_CHECKOUT=/home/peronslayer/Desktop/CiukiOS-wt-fx-bc-w16rt nice -n 19 python3 -B -m unittest discover -s tests/host/win16 -t . -v > build/codex/w16ui-round3-suite.log 2>&1` | Exit 0; 31 tests pass, including both target formats, production USER/GDI, real frozen-runtime bindings and ASan/UBSan tests. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.win32.user32.test_user32 -v > build/codex/w16ui-round3-user32.log 2>&1` | Exit 0; 5 tests pass, including actual queues, controls, clipboard and PROGMAN regressions. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.win32.audio.test_audio.Audio.test_runtime_wave_and_timers -v > build/codex/w16ui-round3-audio.log 2>&1` | Exit 0; ASan/UBSan and optimized production runtime tests pass, including the callback drain barrier and 272 output-clock cases. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.win32.audio.test_audio.Audio.test_pe_exports_imports_and_i686 -v > build/codex/w16ui-round3-audio-pe.log 2>&1` | Exit 0; builtins PE host build, WinMM drain export, import closure and i686 checks pass. No OS image is built. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash scripts/test/host_kernel_tests.sh --abi > build/codex/w16ui-round3-abi.log 2>&1` | Exit 0; 3,676 target/native contract checks plus packed-record assertions. Native m32 execution is unavailable (probe status -31); target compilation and fixed-width native fallback pass. |
| `nice -n 19 python3 scripts/gen_api_reference.py > build/codex/w16ui-round3-api-reference.log 2>&1` | Exit 0. |
| `nice -n 19 python3 scripts/gen_api_reference.py --check >> build/codex/w16ui-round3-api-reference.log 2>&1` | Exit 0. |
| `nice -n 19 python3 scripts/win16/ui.py --check > build/codex/w16ui-round3-generated.log 2>&1` | Exit 0. |

Tests ran sequentially at nice 19. The owner's explicit invocation-level
`ASAN_OPTIONS=detect_leaks=0` is accepted; repository sanitizer policies were
not edited. No code was vendored, no new `.c` inclusion was introduced, no
new panic path was added and no public SDK/kernel ABI record was changed.
No QEMU, systemd scope, image build, diary edit or Git mutation was performed.

### Exact external blockers and remaining work

W32-7 and f5-19c–e remain incomplete. There is no pending scope decision.

1. **w16rt wave 2 / executable host:** no `/System/Win16/win16host.exe`,
   RUN/stub dispatcher, task/token/continuation executor or callback wake
   loop is supplied. In the sibling kernel, `personality.c:100–106` attempts
   the host image and emits `win16-host-missing`, error 193. UI `invoke`,
   `wake16` and authoritative queue-count services cannot be implemented by
   guessing a parallel task scheduler. Runtime KERNEL startup, launch,
   DOS/file/nonlocal flow and actual queue/broadcast integration remain open.
2. **f5-19e frozen runtime/kernel ABI:** sibling `ne/ne.c:88` rejects
   `NE_SEG_FLAG_32BIT`; `rt/desc16.h:83`, `:104` and `:112` reject D/B=1;
   `abi16.h:66` has a 16-bit IP. The matching parser, selector, RUN register/
   stack validators and mixed-width continuation/connector interfaces must
   change together. Win386/WINMEM32/Universal/flat thunks are unimplemented.
3. **f5-19d kernel integration:** the sibling `win16.c:316–377` already
   creates groups, inherits membership and terminates attached children on
   abnormal host death. This work does not replace that enforcement.
   `diagnostics.c:193` still emits the ordinary Win32 crash record rather
   than the frozen Win16 fault record. The absent host blocks real fault,
   hang, End Task, attached/detached PE and 100 whole-group cycle evidence.
4. **Acceptance inputs/census:** contract §6.1 still lacks a pinned lawful
   true-Win16 IS3 engine and full static/dynamic census of original extracted
   installer/helper/uninstaller chains. No original engine was run here.
   Missing exact imports cannot be reported as an empty or closed census.
5. **Unclosed adapter behavior:** DDE/clipboard/drop ownership and ACK/free
   conversion, remaining multimedia timer/MMIO/MCI schemas, embedded dialog
   resource integration and census-specific exports/callbacks remain work.
   These are visible missing implementations, not newly accepted departures.

The round-2 and round-1 records below are historical; the round-3 evidence
above supersedes their adapter counts and sanitizer outcomes, not their
unclosed execution requirements.

Research date: 2026-11-05 (host `date` checked before writing).
Directive: [fx-bc-big](../directives/fx-bc-big.md), lane w16ui.

## Sources and implementation decisions

- Microsoft Windows 98 Resource Kit, chapter 28, “Process Scheduler”,
  `build/rskt/wrkc28_4.htm` in the lead checkout: Win16 tasks cooperate;
  native and Win32 execution remains preemptive. Follow contract P2's
  thread-per-task/token interface. A window procedure is not a yield point.
- Microsoft [PostMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-postmessagea):
  asynchronous messages cannot carry pointers to transient storage.
  Implement P5's explicit Win16 departure, error 1159 for synchronous-only
  messages, before entering USER32.
- Microsoft [KB Q32685](https://jeffpar.github.io/kbarchive/kb/032/Q32685/):
  WM_CTLCOLOR carries the DC and child window with a control type; translate
  its packing rather than forwarding its number to Win32.
- Wine 10.0 [message.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/user.exe16/message.c),
  [USER exports](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/user.exe16/user.exe16.spec),
  [GDI bridge](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/gdi.exe16/gdi.c),
  [GDI exports](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/gdi.exe16/gdi.exe16.spec):
  upstream behavioral cross-checks for ordinal signatures, procedure-based
  control renumbering and packed structures. No Wine implementation is copied.
- Microsoft [KB Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM):
  binary flat thunks need paired modules and a direction-aware script.
  Our typed system bridge does not qualify third-party binary thunk formats.
- Intel [SDM volume 3A](https://cdrdv2-public.intel.com/874249/253668-090-sdm-vol-3a.pdf),
  segment descriptors; Open Watcom [exeos2.h](https://raw.githubusercontent.com/open-watcom/open-watcom-v2/master/bld/watcom/h/exeos2.h):
  USE32 execution changes code and stack descriptor semantics. The UI lane
  must not remove the NE parser refusal without the runtime's matching
  selector/frame validator and execution support.

## Integration boundary

At lane start `sdk/win16/rt/abi16.h` is absent in both this worktree and
the runtime worktree. The bridge uses private memory/callback adapters;
the runtime must bind these to its P9 selector manager, task token and
callback levels. USER32 and GDI32 remain the sole window/drawing backend.
No new kernel ABI or independent renderer is introduced.

Verification and unresolved gates are recorded below after host tests.

## Delivery and observed results — 2026-11-06

The directive was read again after implementation; it still has 18 lines
and no appended amendment. The USER/GDI bridge is a partial f5-19c delivery,
not completion of f5-19c–e or original-installer compatibility.

The manifest has 204 entries: USER 124, GDI 59, KERNEL 10, MMSYSTEM 4,
SHELL 3, COMMDLG 2, VER 1 and TOOLHELP 1. Fourteen packed guest records
have literal size/alignment/field-offset oracle assertions. The message
matrix classifies 280 numbers against 271 independently extracted numeric
SDK header facts (aliases share numbers). Classification includes named
refusals and is not an implementation percentage.

The real USER replay checks native/Win16 child coexistence, Pascal export
calls, edit selection/text/RECT, saved procedure dispatch, superclass
initialization, pointer posting refusal, GDI DC/brush/select/draw/delete
and teardown. The old shared control procedure failed the edit selection
replay. The corrected seven family procedures pass the complete existing
USER fixture too. Guest record and callback tests include independently
written byte layouts, nested pointer lifetimes, forced revocation, stale
and mistyped handles, signed scrollbar packing, 16,000 message mutations
and 4,000 resource-template mutations.

The frozen runtime header appeared during implementation. Its actual
`abi16.h` and `ciuki/w32_win16.h` were consumed read-only from the w16rt
checkout for the integration check. `runtime_adapter.c` compiles against
them for i686 and its Pascal frame/ordinal oracle passes on the host.
Executable runtime integration remains pending; no runtime header was
copied or changed here.

Additional resource-format sources:
Microsoft [DLGTEMPLATE](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-dlgtemplate),
[DLGITEMTEMPLATE](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-dlgitemtemplate),
and Wine 10.0 [Win16 dialog reader](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/user.exe16/dialog.c).
The converter emits aligned UTF-16 Win32 templates from bounded ANSI NE
resources. Nonzero control creation data is explicitly refused pending its
resource lease. No Wine implementation or `.c` inclusion was vendored.

| Exact command | Result |
| --- | --- |
| `CIUKI_WIN16_RUNTIME_CHECKOUT=/home/peronslayer/Desktop/CiukiOS-wt-fx-bc-w16rt nice -n 19 python3 -B -m unittest discover -s tests/host/win16 -t . -v > build/codex/w16ui-suite.log 2>&1` | Exit 1: 27 tests, 26 pass. The new standalone ASan/UBSan test completes its assertions and prints PASS, then LeakSanitizer fails because this sandbox prohibits ptrace. This is an incomplete sanitizer gate. All parser/census/relocation, i686, frozen-runtime, UBSan and production USER/GDI tests pass. |
| `nice -n 19 bash scripts/test/host_kernel_tests.sh --abi > build/codex/w16ui-abi.log 2>&1` | Exit 1: m32 oracle compilation succeeds; its execution probe is unavailable (status -31). Fallback prints PASS for 3,676 target/native checks, then the same LSan restriction prevents a clean exit. The script was not modified. |
| `nice -n 19 clang --target=i686-pc-windows-msvc -march=pentiumpro -O2 -mno-sse -mno-sse2 -mno-mmx -mno-80387 -ffreestanding -fno-builtin -fno-stack-protector -fno-vectorize -fno-slp-vectorize -Wall -Wextra -Werror -I sdk/win32/include -I src/kernel/include -c sdk/win32/user32/controls.c -o build/host/win16/ui/user32-controls-i686.obj` | Exit 0. |
| `nice -n 19 python3 scripts/gen_api_reference.py` | Exit 0. |
| `nice -n 19 python3 scripts/gen_api_reference.py --check` | Exit 0. |
| `nice -n 19 python3 scripts/win16/ui.py --check` | Exit 0. |
| `git diff --check` | Exit 0. |

Tests ran sequentially at nice 19. The standalone sanitizer test and ABI
script retain leak detection. The existing production USER fixture keeps
its repository-provided ASan settings; no new suppression was added.
There were no image builds, QEMU, systemd scopes, diary edits or Git writes.

## Remaining implementation and qualification

1. Bind the runtime's selector/page checks, actual instance/task identities,
   group token and wait hooks, callback thunks/entry, nonlocal escapes,
   queue capacity and NE resource manager. Add the UI objects and the P9
   adapter to the executable host's build/launch path. The bridge is not
   currently wired into a runnable NE host in this worktree.
2. Close common-dialog structures/hooks, GDI font/bitmap/DIB/large-buffer
   conversions, multimedia buffer/callback structures, VER traversal,
   TOOLHELP enumeration, retained local edit handles, reverse control-buffer
   messages, popup menu positions, DDE/clipboard/drop ownership, indirect
   templates and resource creation-data/menu/icon lifetimes. Missing calls
   fail resolution or a named adapter boundary; they do not succeed as stubs.
3. f5-19d: original IS3 and Worms/IS5 engine import and dynamic census,
   full install/cancel/uninstall/restart, group fault/hang containment and
   measured lifetime/memory ledgers remain unqualified. Bridge cleanup tests
   do not establish kernel group enforcement or 100-cycle guest baselines.
4. f5-19e: the frozen runtime/kernel validator still explicitly rejects
   USE32. The lead must freeze and cross-review the extended code/stack
   frame and third-party connector interfaces before their coordinated
   implementation. Win386, WINMEM32, Universal Thunks and binary flat thunks
   have not been implemented in this UI delivery.
5. Rerun the full leak-enabled UI and ABI commands on a host where LSan
   can inspect threads. The two nonzero sanitizer exits block a green gate.

The lead's later guest evidence must cover normal-CRT NE EXE/DLL startup;
16→32→16 callbacks; every standard control, owner draw, subclass and
superclass; two task/modal/inter-task-send ordering; PROGMAN DDE;
faults, End Task, attached/detached PE helpers and 100 normal/forced cycles;
original installer chains; and the eventual USE32/Win386/thunk fixtures.
Tie all guest and hardware observations to the canonical image hash.

## Round 2 decisions — 2026-11-06

Host `date -Is` was run before this entry. The Windows 98 Resource Kit
`wrkc28_4.htm`, Process Scheduler, was read directly in the lead's read-only
checkout. The group-local scheduling departure in P2 remains binding.

Additional primary reference: the pinned Wine 10.0 source already present
at `build/external/wine-10.0` in the lead checkout, specifically
[`wingdi16.h`](https://github.com/wine-mirror/wine/blob/wine-10.0/include/wine/wingdi16.h),
[`cdlg16.h`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/commdlg.dll16/cdlg16.h),
the GDI, COMMDLG, VER and TOOLHELP module `.spec` files and
[`message.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user.exe16/message.c).
These supply API/layout facts, not copied implementation.
Microsoft's [OPENFILENAME reference](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea)
confirms filter double termination, bounded output capacities and the
distinction between a template module and template memory.

Implementation decisions: preserve the frozen runtime records and add UI
binding code against the actual selector, heap and resource interfaces;
revalidate each guest access rather than retain native guest-memory pointers.
Use packed, field-converted Win16 GDI records and checked huge-buffer walks;
use NE ANSI version-resource traversal for VER instead of handing NE bytes
to the PE Unicode version parser. Native callback and task execution must
continue through P4/P9, never a raw far transfer to a native address.
No scope decision is pending: fx-bc-big explicitly includes f5-19c–e.

## Round 2 implementation and final row state

The round-1 work is preserved. The manifest now contains 252 adapters:
USER 134, GDI 76, KERNEL 10, MMSYSTEM 4, SHELL 3, COMMDLG 6, VER 3,
TOOLHELP 16. These counts do not establish application import closure.
Twenty-six packed records have literal size/alignment/field-offset checks
in the ABI oracle; no kernel ABI or public Win32 SDK header was changed.

`runtime_binding.c` binds actual w16rt selector/global/local/resource/task
objects. Reads and writes validate descriptor bounds, type, rights, the
whole huge-selector run where applicable, and actual page permissions.
Zero-byte copies do not dereference a pointer. Queue capacity defaults to
8 and accepts 1–120; `w16ui_runtime_post_allowed` exposes the admission
check, but the executable task/queue dispatcher still must call it.
Edit handles use the actual local heap and snapshot the native edit text.
Replacement text is copied before a native call; later local-block writes
do not update the edit, as P5 explicitly requires. The real USER/local-heap
replay verifies snapshot, resize, replacement, post refusal and teardown.

`procedures.c` emits i686 stdcall entries and binds reverse procedures to
the actual runtime INT F0 stub table. It distinguishes window, dialog,
timer and word-break signatures. Revocation marks the ledger; code remains
alive until native callback producers have been removed and workers drain.
`w16ui_runtime_dispose_callbacks` performs the later release. The 32 KiB
code arena has 512 immutable 64-byte entries, within the existing P9 thunk
count; no quota is raised. Host checks inspect literal instruction bytes,
Pascal reverse-stub frames, revocation and heap/selector ledgers. They do
not execute those i686 callback bytes on the Linux host.

Additional primary checks:
Microsoft [TIMERPROC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nc-winuser-timerproc)
defines its last argument as milliseconds, not a procedure pointer;
[EDITWORDBREAKPROC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nc-winuser-editwordbreakproca)
defines the text/count/index/action callback;
[CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta)
defines its font record, hook and template flags.
Intel [SDM 3A](https://cdrdv2-public.intel.com/874249/253668-090-sdm-vol-3a.pdf),
the self-modifying-code discussion on PDF pages 312–313, supplies the
serialization rule used before publishing a new callback entry.
Pinned Wine `user.exe16/dialog.c` confirms that Win16 control creation data
starts after its byte count; the bridge translates the native size-word
pointer into a scoped guest copy of that payload.

Open/Save, Color and Font dialogs convert their packed records and scoped
buffers. Hooks see the original guest structure pointer and copy changes
back before native execution continues. Named/global NE templates become
leased native global templates; their guest flag representation is retained.
Template handles unlock/free when the native operation unwinds. Bounded
indirect dialogs/menus, control creation data, icon/cursor group selection
and bitmap resources now have adapters. Embedded menu/icon references in
dialog templates still need further integration.

Font, metric, pen, brush, bitmap and DIB adapters perform field conversion;
bitmap bits and DIB pixels use bounded ordinary/huge copies. RLE inputs use
their declared image size. VER has bounded ANSI NE tree traversal and
returns a far pointer into the original caller block. TOOLHELP enumerates
the actual group's NE modules, tasks and heap blocks and bounds memory
reads/writes to that group's selectors. These are group-local views, not
Windows 98's system-global Win16 heap view, consistent with containment.

| Lane requirement | Final state | Remaining implementation or evidence |
| --- | --- | --- |
| Inventory W32-7 | **partial** | No runnable NE application/installer closure is established by this worktree. |
| f5-19c KERNEL | partial, 10 UI-adjacent adapters plus real runtime bindings | Complete runtime export installation, file/module/launch routing and original-import census; the runtime owns selector/heaps/startup exports. |
| f5-19c USER | partial, 134 adapters | RUN/token/wait/queue integration, cross-task/native-callback execution evidence, ownership messages and remaining class/resource lifetime cases. |
| f5-19c GDI | partial, 76 adapters | Enumeration/abort callbacks, remaining palette/metafile/core-header variants and full original-import closure. |
| f5-19c COMMDLG | partial, 6 adapters | Print/Find/Replace, retained modeless structures/notifications, remaining hook-message schemas and embedded template resources. |
| f5-19c SHELL | partial, 3 adapters | Original NE/PE launch and instance identity routing, DDE/registry/drop ownership and import closure. |
| f5-19c MMSYSTEM | partial, 4 clock/timer-period adapters | Wave/MIDI/timer asynchronous buffer and callback APIs, ownership/drain rules and remaining multimedia imports. |
| f5-19c VER | partial, 3 adapters | PE version-block conversion and remaining VER file/install/language exports. |
| f5-19c TOOLHELP | partial, 16 adapters | Local/stack/notification/interrupt enumeration APIs required by census; integrated fault and task evidence. |
| f5-19d containment | partial host evidence | Original IS3/Worms install/cancel/uninstall/restart, attached/detached PE children, group fault/hang/End Task enforcement and whole-group 100-cycle resource evidence. The temporary-buffer test is not a substitute. |
| f5-19e 32-bit segments | **not implemented** | USE32 descriptor/frame execution, Win386, WINMEM32, Universal Thunks and binary flat-thunk connectors. Frozen w16rt still rejects D/B=1; this lane does not relax that validator. |

No scope decision or permission is requested. These are implementation and
qualification gaps inside the approved beta scope. The directive's complete
delivery requirement is **not fulfilled** by this round.

Frozen dependency SHA-256 values read from the runtime worktree:

- `abi16.h`: `0c2f694c0e7d6d17eb0b737f51e203a6b44a43da141b54c807dad91bbd6c39e9`
- `rt16.h`: `5cde66176e6dbc05d7b6232c887ed832f1b8e3e9b5f308ef39c0bae541b3e7f1`
- `ciuki/w32_win16.h`: `757b6cfb05bdcd4c90c9863c39e4499ef4f1c2bdef4220db7095c35a2da3449d`

Final verification commands/results are also copied to
`build/codex/fx-bc-w16ui-report.md`. The final Win16 run passes 29 tests;
the ABI section passes 3,676 target/native checks plus the packed-record
compile assertions. The sandbox cannot execute its m32 probe (status -31),
so the script uses its native fixed-width fallback after m32 compilation.
The owner explicitly requested `ASAN_OPTIONS=detect_leaks=0` for these
sanitizer invocations because LSan cannot inspect threads under ptrace in
this sandbox. No test/ABI script's leak-detection policy was disabled.


| Exact command | Result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=0 CIUKI_WIN16_RUNTIME_CHECKOUT=/home/peronslayer/Desktop/CiukiOS-wt-fx-bc-w16rt nice -n 19 python3 -B -m unittest discover -s tests/host/win16 -t . -v > build/codex/w16ui-round2-suite.log 2>&1` | Exit 0: **29 tests pass**, including real USER/GDI/local-heap replay, creation-data/template lifecycle oracles, frozen-runtime bindings and sanitizer mutations. |
| `ASAN_OPTIONS=detect_leaks=0 CIUKI_WIN16_RUNTIME_CHECKOUT=/home/peronslayer/Desktop/CiukiOS-wt-fx-bc-w16rt nice -n 19 python3 -B -m unittest tests.host.win16.test_ui.UiTests.test_i686_all_bridge_objects tests.host.win16.test_ui.UiTests.test_runtime_binding tests.host.win16.test_ui.UiTests.test_frozen_runtime_adapter -v > build/codex/w16ui-round2-targets.log 2>&1` | Exit 0: **3 tests pass** after extending compilation checks to PE32 and ELF i686. All **18 bridge/binding units** compile for both targets. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.win32.user32.test_user32 -v > build/codex/w16ui-round2-user32.log 2>&1` | Exit 0: **5 tests pass**, including production USER, GL lease failure and icon parser checks. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash scripts/test/host_kernel_tests.sh --abi > build/codex/w16ui-round2-abi.log 2>&1` | Exit 0: m32 oracle compilation, native fallback **PASS 3,676 target/native checks** plus packed-record assertions. The m32 execution probe is unavailable (status -31). |
| `nice -n 19 clang --target=i686-pc-windows-msvc -march=pentiumpro -O2 -mno-sse -mno-sse2 -mno-mmx -mno-80387 -ffreestanding -fno-builtin -fno-stack-protector -fno-vectorize -fno-slp-vectorize -Wall -Wextra -Werror -I sdk/win32/include -I src/kernel/include -c sdk/win32/user32/controls.c -o build/host/win16/ui/user32-controls-i686.obj` | Exit 0. |
| `nice -n 19 python3 scripts/gen_api_reference.py` | Exit 0. |
| `nice -n 19 python3 scripts/gen_api_reference.py --check` | Exit 0. |
| `nice -n 19 python3 scripts/win16/ui.py --check` | Exit 0. |
| `git diff --check` | Exit 0. |

Tests ran sequentially at nice 19. No QEMU, systemd scope, image build,
Git add/commit/merge/push or diary edit was performed. No implementation was
vendored and no new code includes a `.c` file; the conditional vendored
symbol-duplication check therefore does not apply.

Final source audit corrections: TOOLHELP module/task enumeration returns
canonical TRUE/FALSE and publishes actual next module/task handles, rather
than host table indices. Invalid live DGROUP data fails its bounds check.
The runtime has no embedded Windows TDB/PSP layout yet; TASKENTRY's PSP
in-TDB offset remains zero and that compatibility requirement stays open.
The original PE GetFileVersionInfoSizeA path is preserved as the fallback
when the NE resource service has no result; full PE version-block conversion
remains open. The host API oracle verifies this fallback.

## Next round: executable host and mixed-width integration

Research checked before implementation (2026-11-06; host date checked):

- Microsoft Windows 98 Resource Kit, read-only `build/rskt/wrkc28_4.htm`,
  Process Scheduler: Win16 execution cooperates at Windows yield points.
  The accepted P2 group token and one native worker per task remain binding.
- [Intel SDM volume 3A, segment descriptors](https://cdrdv2-public.intel.com/874249/253668-090-sdm-vol-3a.pdf),
  section 3.4.5: CS.D selects default operand/address size; SS.B selects
  ESP versus SP. Descriptor rights, bounds and mapped-page checks still apply.
- [Open Watcom NE definitions](https://github.com/open-watcom/open-watcom-v2/blob/master/bld/watcom/h/exeos2.h):
  SEG_32_BIT is 2000h. Parse it as metadata, retain the default named policy
  refusal, and admit it only through the f5-19e USE32 loader policy.
- [Microsoft NE Appendix K](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/appendix-k/):
  segment-relative entry/relocation references and immutable resource bounds.
- [Microsoft Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM):
  binary flat thunks have paired modules and compiler-generated connectors.
  Fixture execution of a typed bridge cannot establish original connector
  compatibility; original-media qualification stays separately identified.

Implementation decision: bring the sibling w16rt dependency snapshot into
this worktree, without writing the sibling or overwriting earlier w16ui
changes. Preserve the frozen abi16.h field layouts. Use the kernel's existing
full-width RUN record and a separate runtime execution sidecar for USE32;
never truncate EIP/ESP to the legacy w16_regs view. No new memory quota.


## NEXT ROUND: executable host, shared DOS and USE32 — 2026-11-06

Host `date -Iseconds` checked before writing. Read AGENTS.md and the entire
18-line fx-bc-big directive, plus f5-19b/P and the lead dispositions. The
sibling snapshot was read-only; its frozen `abi16.h` remains byte-identical
(SHA-256 `0c2f694c0e7d6d17eb0b737f51e203a6b44a43da141b54c807dad91bbd6c39e9`).
All previous rounds and report text are preserved.

### Sources and resulting implementation decisions

- Windows 98 Resource Kit, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm`: Win16 runs
  cooperatively. The host owns a recursive group token, releases/reacquires
  it around native USER waits, and enters callbacks on their task worker.
  This models Windows 95/98 Win16 sessions, not NT NTVDM.
- Intel [SDM volume 3A, §§3.4.5–3.4.5.1](https://cdrdv2-public.intel.com/874249/253668-090-sdm-vol-3a.pdf):
  code default size and stack address size are independent. Preserve the
  frozen ABI, carry full EIP/ESP in RUN, and use a private 16:32 target
  sidecar. SET/RUN checks still enforce owned mappings and privilege rules.
  Host fixtures exercise CS.D=1 above 64 KiB with both SS.B values.
- Microsoft Press [NE Appendix K](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/appendix-k/)
  and Open Watcom [exeos2.h](https://github.com/open-watcom/open-watcom-v2/blob/master/bld/watcom/h/exeos2.h):
  decode tables/fixups explicitly; SEG_32_BIT is 2000h. Metadata parsing and
  execution admission are separate. USE32 remains an explicit host load
  policy; the plain census preserves a named refusal.
- Microsoft SDK [Programmer's Reference vol. 2, Appendix E](https://www.pcjs.org/documents/books/mspl13/win/w3sdkr2/):
  implement all eight WINMEM32 memory operations, including stable maximum
  reservations, current commitment, USE32 code aliases, bounded USE16
  pointer aliases and transactional alias changes on resize. The SDK gives
  names/signatures/error values, not verified binary ordinals. Publish the
  names and refuse unknown ordinals; no guessed ordinal is accepted.
- Open Watcom [Programmer's Guide, Win386](https://open-watcom.github.io/open-watcom-1.9/pguide.html)
  documents a bound supervisor and `.rex` application. Microsoft
  [Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM)
  documents paired binary thunk modules. USE32 memory/call machinery alone
  does not establish either binary connector. They remain implementation
  work, rather than a claimed compatibility verdict.
- [DPMI specification index](https://www.pcjs.org/documents/specs/dpmi/) and
  the [0300h](https://www.delorie.com/djgpp/doc/dpmi/api/310300.html)/
  [0301h](https://www.delorie.com/djgpp/doc/dpmi/api/310301.html) specification
  transcriptions distinguish selector pointers from real paragraphs and
  16-bit DI from 32-bit EDI. No companion VM is introduced. Implemented
  selector/arena/vector/memory/IF rows do not claim the unimplemented
  translated real-mode rows. The P3 matrix is still a required gate.
- Pinned Wine 10.0 source files `krnl386.exe16.spec`, `thunk.c`,
  `toolhelp.h`, `mmsystem16.h` and `mmsystem.dll16.spec` supply ABI facts;
  no implementation is copied. Catch's nine words and Throw(0) preserve
  Windows behavior, and native C frames unwind normally.
- Microsoft [midiStreamOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midistreamopen),
  [midiStreamProperty](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midistreamproperty),
  [midiStreamPosition](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midistreamposition),
  [clipboard operations](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-operations)
  and [DDE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/about-dynamic-data-exchange)
  were researched for the remaining adapter audit. Research is not delivery:
  MIDI stream, DDE/clipboard/drop ownership remain explicitly unclosed.

### Delivered code and evidence boundary

The PE host has native memory/thread/wait/loader services and a real LDT/RUN
gate. Its portable core implements task creation/token ownership, startup,
stub dispatch, callbacks, DLL entry/WEP flow, Catch/Throw, NE/PE routing,
synthetic read-only BIOS equates and the implemented DPMI rows. Builtin
LoadLibrary/GetModuleHandle/GetProcAddress use actual export tables, including
name-only WINMEM32 entries. Native diagnostics capture lookup demands through
the existing bounded demand log. The host's native full-width TID sidecar
avoids truncating the frozen task record. USER/GDI handles share group
identity; callback execution remains task-owned.

`W32_WIN16_DOS` (111h) opens/selects/closes PSPs over `vm/dos_file.c` and a
subject-bound VFS view. Protected selector snapshots and page pins protect
each transaction. Direct INT 21h, DOS3Call and `_lclose/_lread/_lcreat/
_llseek/_lopen/_lwrite/SetHandleCount` use that one backend. INT 21h Windows
EXEC has separate LOADPARMS handling and preserves the command tail. The
protected-selector create/write/seek/read fixture exercises the real DOS/VFS/
FAT implementation and rejects write/read-only and segment-limit violations.
The kernel frontend itself is i686-compiled; exhaustive syscall/VFS frontend
race/protocol qualification is still required.

`W32_REPORT_WIN16_FAULT` transports NE selectors/module/thunk data plus a
full-width context, and the kernel supplies authoritative group/generation.
The sibling kernel containment/ledger code is retained. Host teardown revokes
entry, stops producers, waits for native audio drain, and retains cookies and
code if drain fails until process termination. The 100 normal/100 forced
portable-host cycles measure mock commitment/metadata and selector ownership;
they are not the kernel's whole-group/hardware G08 evidence.

The UI table has 421 entries: KERNEL 73, USER 134, GDI 85, COMMDLG 9,
SHELL 10, MMSYSTEM 83, VER 8, TOOLHELP 19. The executable host adds runtime
KERNEL/USER and eight named WINMEM32 entries. Multimedia additions cover
timers, named NE WAVE playback, MIDI input marshaling, MMIO buffer views
and common MCI string/structured commands. Native callbacks queue immutable
notifications; only the owning worker polls them under the token. Native
USER waits receive private nudges, which are consumed before guest delivery.
The MMIO test checks exact far-pointer offsets, stable views, copied reads
and cleanup; MCI checks the actual packed open/status ABI. A separate MIDI
input seam fills a native retained buffer, queues completion, verifies guest
copy/recorded flags, busy unprepare and drain before release. Existing native
MIDI input correctly reports no device; that does not imply physical input
support.

The authored four-role installer-chain fixture models NE imports, image
hashes, role/provenance and dynamic demands. `closure.py` checks real export
metadata and refuses absent or cross-image traces; authored fixtures cannot
be relabelled original. The EXE/DLL fixture executes DLL LibEntry/LocalInit/import/WEP and preserves
the EXE heap. No original engine has run. The original §6.1 gate
requires exact lawful archive/member hashes, extraction records and selected
engine architecture, then install/cancel/restart/uninstall execution by the
lead. Missing external media does not prevent the delivered fixture work.

### Still unclosed

These are implementation gaps, not external blockers: full self-loader and
x87 first-execution integration; exhaustive P3 INT 21h/refusal and translated
INT 31h rows; complete multi-task/modal/send and nested escape qualification;
DDE/clipboard/drop ownership and ACK/free; GDI metafiles; remaining embedded
COMMDLG/hook schemas; MIDI stream; custom MMIO I/O procedures and native
MMIO writes/chunk creation; device-specific MCI structures; TOOLHELP stack/
notification/interrupt services; LZEXPAND/DDEML/CTL3D demands; Win386 bound
applications, Universal and binary flat thunks. No scope waiver is requested.
The only external acceptance blocker is the absent pinned original engine/
installer chain; native CPU/image and real Win98/Samba peer checks belong to
the lead. None of these absent checks is recorded as passed.

Final exact commands and results are in
`build/codex/fx-bc-w16ui-report.md`; previous round tables remain historical.
The owner-authorized invocation uses `ASAN_OPTIONS=detect_leaks=0` for the
ptrace/LeakSanitizer restriction; repository scripts retain their own
sanitation settings. i386 SIGSYS is a sandbox execution limitation. No QEMU,
systemd scope, image build, Git mutation or dev_diary edit is performed.


Final interrupt audit: Microsoft [Q75338](https://jeffpar.github.io/kbarchive/kb/075/Q75338/)
confirms AX=0/CX=3 for enhanced-mode 160Ah. Pinned Wine 10.0
[`int2f.c`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/krnl386.exe16/int2f.c)
confirms that BX has the opposite byte order from the 1600h AX result.
The host now returns 040Ah in BX for 160Ah and keeps 0A04h in AX for 1600h;
a literal event fixture checks the exact words and preserved high halves.
Fault exit preserves the exception status already reported to the kernel.
The native public diagnostics header mirror is synchronized and covered by
the existing shim/header regression.


Final host verification (sequential, nice 19): 52 Win16 tests pass in
72.718 s; the narrow final execution/interrupt audit passes five tests in
17.096 s; 22 production Win16-kernel/dialog tests pass in 71.596 s; the
corrected fault transport test passes in 5.876 s. ABI checks pass (3,676
target/native checks plus the literal additions); API reference generation
and check, generated adapter check and `git diff --check` pass. The final
PE32 host links and its 32 imports resolve against the actual core DLLs.
Its SHA-256 is
`35e8dd2a7607fc53c334c5d1d6a09b32d37c323dc5fbef72c1038ebf43a9a5b1`.

The complete Win32 invocation ran 469 tests in 1,851.118 s and exited 1
(18 failures, four errors, 90 skips). Four fixture-link errors and the public
header mirror mismatch are fixed. The focused 32-test correction run has
30 passes, one cached-upper skip and one fault-fixture ordering failure; the
latter passes after reserving the DOS arena before creating host threads.
Sixteen full-suite failures are explicit repository LeakSanitizer settings
that hit ptrace restrictions; one is i386 SIGSYS (-31). Those settings were
not edited or bypassed, and these results are not converted into passes.
Exact commands/logs, remaining module-search/task/DOS state gaps and every
unclosed adapter are in the report. No original-media or CPU acceptance
verdict follows from these host checks.


## Fix/completion round — 2026-11-06

The sibling review `fx-bc-w16rt-w16ui-review.md` was read completely. Its two
P0, five P1 and seven P2 findings are covered by implementation changes and
regressions. The new report at `build/codex/fx-bc-w16ui-report.md` supersedes
older ABI-v1 and missing-LZEXPAND claims above; earlier round evidence remains
historical.

Primary research and resulting decisions:

- Microsoft [NE Appendix K](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/appendix-k/)
  assigns F000h to discard priority. Compared with upstream Watcom
  [exeos2.h](https://raw.githubusercontent.com/open-watcom/open-watcom-v2/master/bld/watcom/h/exeos2.h)
  and P7: retain the named 2000h refusal unless the launch explicitly opts in.
- Intel [SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
  volume 3A segment descriptors: declare the changed D/B semantics as ABI v2;
  preserve independent CS.D and SS.B and all existing wire-record offsets.
- Upstream Watcom [cstrtw16.asm](https://raw.githubusercontent.com/open-watcom/open-watcom-v2/master/bld/clib/startup/a/cstrtw16.asm),
  startup/command-tail loop, and local Wine 10.0 `task.c`: InitTask must publish
  a NUL-terminated command string, not the DOS CR suffix. The compiler fixtures
  caught this independently with `/p` and the installer source directory.
- Wine 10.0 local `krnl386.exe16/{fpu.c,thunk.c}` and
  [fpu.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/krnl386.exe16/fpu.c):
  implement P4 Catch/Throw escape boundaries and D-F9's exact first-execution
  patches, preserving Throw(0). Upstream sources were read locally; the web
  fetch of this pinned GitHub URL was unavailable. No implementation copied.
- Microsoft [OpenFile](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-openfile),
  [LZInit](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzinit)
  and [LZCopy](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-lzcopy),
  local Wine `lzexpand.dll16` export specification and existing libmspack
  `szdd.h/lzssd.c`: preserve the ten Win16 ordinals, negative errors, raw/LZ
  handle distinction, 16 compressed-handle limit and input ownership. The
  authored SZDD decoder and all guest file calls use the shared DOS service.
  Microsoft [GetExpandedName](https://learn.microsoft.com/en-us/windows/win32/api/lzexpand/nf-lzexpand-getexpandednamea)
  also fixes its failure to BADVALUE; suffix restoration requires the complete
  SZDD header, rather than accepting any file beginning with `SZ`.
  Microsoft [VerInstallFile](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-verinstallfilea)
  requires decompression during installation and reports disk/memory errors.
  The native version provider uses the production LZ32 decoder, preserves
  write errors across cleanup and rejects a failed output close; independent
  full-disk/close-failure rows assert that partial destinations are removed.
- Microsoft [TextOut](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-textouta)
  and [DefWindowProc](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-defwindowproca):
  copy exactly the requested text count and marshal default messages through
  the same USER bridge. BeginPaint's PAINTSTRUCT is output, not valid input.
- Microsoft [WM_DDE_EXECUTE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-execute)
  and [WM_DDE_ACK](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-ack):
  retain a native copy through ACK, bind it to both endpoints, translate the
  returned guest handle, and release packed parameters/native memory. ACK
  atom references transfer to the receiver; the native PROGMAN proxy must not
  delete them again after the receiver does so.
- The read-only Windows 98 Resource Kit `wrkc28_4.htm`, Process Scheduler,
  was read: retain cooperative Win16 execution through the group token.
- The DPMI 0.9 [0204h vector rule](https://www.delorie.com/djgpp/doc/dpmi/api/310204.html)
  requires callable protected selectors for all 256 vectors; the default
  stubs satisfy this without returning a real-mode segment or null pointer.
  [000Ch descriptor rules](https://www.delorie.com/djgpp/doc/dpmi/api/31000c.html)
  allow errors for invalid selectors, attributes and ranges. Compare P3's
  ownership contract: retain its restriction on global-owned selectors and
  their aliases so descriptor changes cannot invalidate heap accounting.
  These corrected mirror URLs were read successfully; earlier fetches used
  unavailable URLs. This is evidence for the implemented rows, not general
  DPMI conformance.

The production client surfaces were reviewed before pinning: Notepad's menu,
`woof` and `Saved 4 bytes`; Write's blue text, scaled bitmap, hatch rectangle
and lines; Setup's `Done`. An earlier black-surface transport attempt was
rejected and is not a rendering gate. The host loader's GDI provider had to
be enabled before creating the application windows. The setup medium uses
an authored literal SZDD stream containing an NE DLL with version 1.2; its
installed bytes are compared with the independent uncompressed image.

| Fixture | Exit | Trace FNV-1a | GDI FNV-1a | Client CRC32 |
| --- | --- | --- | --- | --- |
| hello16 | 7 | 69b82d71 | 811c9dc5 | 00000000 (no window) |
| notepad16 | 0 | 0ed6022c | cbaaac65 | 5f58309e |
| write16 | 0 | dd0019fe | 2a8de92b | 225c6df9 |
| install16 | 0 | d5224df0 | 43fd7b60 | d3864c0f |

Open Watcom's 32-bit Linux driver receives SIGSYS in this sandbox. The
runner can use `CIUKI_APP16_PREBUILT` with the sibling's existing executables;
checked-in source and NE SHA-256 pins are checked before copying. This is
fixture reuse, not evidence that Watcom was executed here. Native callbacks
are test C entries; actual emitted i686 glue remains a lead CPU/image gate.
The font renderer uses the host FreeType library with pinned repository
Liberation assets; these CRCs qualify this host transport, not a different
FreeType build or a physical screen.

Final verification: 55 Win16 tests pass (130.683 s), including four compiled
negative controls that restore the reviewed defects and abort at independent
behavioral assertions. After the final native version error-path change,
all four applications pass again with the same pins. The updated native
kernel and mock-LDT tests pass (311 and 108,884 checks respectively). The
installer suite passes seven tests, with two explicit LSan-unavailable skips;
its link now includes the production LZ32 provider. PE32 host linking,
duplicate-external scanning and all 32 actual import lookups pass; API and UI
generated checks pass. The unchanged ABI script cannot finish green: its
native fallback prints 3,676 checks passed, then LSan cannot inspect the
sandbox; i386 execution receives SIGSYS. The broad Win32 run is not green
(509 tests; 79 failures, 23 errors, 99 skips); the harness link regression is
fixed and parser/printing/kernel focused checks pass. Exact commands and
failure classification are in the report.

Remaining scope: original-media installer/cancel/restart/uninstall and complete
containment/resource acceptance; non-EXECUTE DDE/clipboard/drop ownership,
metafiles and remaining API schemas; self-loader/P3 completion; Win386 bound
programs and Universal/flat binary thunk formats. No new scope decision is
requested. Integration must review the ABI-v2 contract and rerun the native
CPU/image gates under the lead's authority.

## Lead review 14:36: lifecycle and stack-boundary corrections

Date checked with `date -Iseconds`: 2026-11-06T15:05:22+01:00.
The review is `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/fx-bc-w16ui-review-1436.md`.
All previous uncommitted work is preserved. The four new regression cases
were first executed against the reviewed implementation and each failed at
a behavioral assertion; compiler errors in the native test harness were
resolved before recording its behavioral failure.

Research and implementation decisions:

- Wine 10.0's original [NE loader and lifecycle source](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/krnl386.exe16/ne_module.c),
  `NE_LoadExeHeader`, `NE_FreeModule` and `FreeLibrary16`: resolve the actual
  DLL filename; a final release invokes WEP and recursively releases strong
  dependencies. The code is reference behavior and was not copied.
- Microsoft [LoadLibrary](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibrarya)
  and [DLL search order](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order)
  document extension and pathname semantics. The latter describes modern
  Windows and does not establish Windows 98's ordering. Keep this repository's
  existing Windows 98 SearchPath order: application, current, system,
  Windows, PATH. Derive the application directory from the NE loading record
  or owning task, since the flat loader's main image is win16host.exe.
- Wine 10.0 [task.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/krnl386.exe16/task.c),
  `TASK_DeleteTask`, was read from the pinned local source after a failed
  network fetch: invalidate the task, release its module, PSP, environment,
  thunks and task-owned memory. The Resource Kit `wrkc28_4.htm`, Process
  Scheduling, was reread: cleanup remains within cooperative token ownership.
- Intel's [SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
  volume 1 stack-address-size rules and volume 3 descriptor D/B rules:
  SS.B selects SP or full ESP independently of CS.D. An argument window must
  cover the complete argument block, including cdecl variadic words. Keep
  the existing Win16 far-return convention and validate the actual selector
  limit before creating the bounded alias.

The new native-opener regression links the production SearchPath code with
filesystem/transport seams. The lifecycle regression runs the production
host, loader, heaps, selector manager and instruction/event dispatcher.
The complete commands/results and wider audit are in
`build/codex/fx-bc-w16ui-report.md`; host evidence does not close native CPU,
original-media, image or hardware acceptance.

The class audit also covers shared strong references, stale DLL local-heap
metadata, failed LibEntry rollback, task-owned explicit LoadLibrary uses,
callback revocation before selector reuse, DOS CLOSE ordering, scheduler
lock/directed-yield state, joining old workers before overwriting task slots,
snapshot-cache capacity and cdecl variadic tails. Regressions run 24 shared
dependency unload/reload cycles and 32 child exits under a live parent, with
per-cycle memory/selector/module-use ledgers. A timer-retirement test discards
queued events without accessing revoked guest memory and waits for a fetched
native callback to drain; MMIO retirement closes only the owning task's lease.
The runtime's existing cyclic-import tests keep weak edges distinct from
strong references. Complete USER/GDI/DDE ownership acceptance and the
original-media/containment gates listed above remain unqualified.

The archived Microsoft [MSDN LoadLibrary reference](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/dll_1o8p.htm)
explicitly identifies the Windows 95/98 system-directory branch and confirms
the chosen application/current/system/Windows/PATH ordering and DLL suffix.
Digital Mars' original [Win16 DLL compiler guide](https://digitalmars.com/ctg/win16-dll-programming.html)
also confirms LibMain failure unload, WEP cleanup on termination, shared
library use counts and a DLL's use of its caller's stack. These are original
vendor documentation, read as a cross-check, with no implementation copied.
