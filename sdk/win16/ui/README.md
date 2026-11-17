# Win16 UI adapters

This is the USER/GDI bridge library for the Win16 host. It uses the existing
ANSI USER32/GDI32 services. It does not execute NE code on its own.

`exports.json` is the reviewed-input format for ordinal, stack-width and
marshaling annotations. Run `python3 scripts/win16/ui.py` after changing
it, or `--check` to verify the four generated includes. Missing exports
fail import resolution; missing runtime/service hooks fail by name.
There are no success-returning placeholders for unsupported APIs.

`records.h` contains byte-packed guest records, independently checked in
`tests/host/abi_layout_test.c`. `internal.h` is a private host integration
interface with native pointers, not an SDK application or kernel ABI.

The runtime supplies selector-checked `read`/`write`, allocation, callback
creation/revocation, temporary guest selectors, and owning-worker entry.
Its `identity16`/`identity32` hooks translate actual module/instance and task
selectors; these identities are never allocated as synthetic UI handles.
All temporary selectors remain valid until callback return or escape;
`free_temporary` must also work during forced group termination. Task state,
the group token and the task's native queue are runtime-owned. The optional
queue-size/yield/resource hooks bind P2/P9 to the runtime's task and NE
resource managers. Call `w16ui_bind_controls` after USER32 initialization.

`runtime_adapter.c` consumes the frozen `sdk/win16/rt/abi16.h`. Its include
path also needs the runtime's `ciuki/w32_win16.h`. It publishes builtin
exports with the common `w16ui_runtime_invoke` signature and builds the P4
Pascal callback frame. Pass a far pointer to the arguments AFTER the FAR
return address. The RUN dispatcher owns IP/CS, RETF, stack cleanup, AX/DX
and Catch/Throw escapes. It must not treat an adapter return as an implicit
task yield. The syscall and selector validators remain authoritative.

Each host group owns one context, under the runtime's group token. Handle
slots are typed and are not reused after deletion within that host. HWND
and GDI identity are never inferred by truncating native handles. A dying
host revokes callback entry first; runtime teardown then cancels waits,
destroys windows, releases native resources and finally frees selectors.
The bridge never calls guest termination procedures on forced teardown.

`w16ui_begin`/`finish` own a synchronous message's buffers. Always call
`cancel` if the backend fails or escapes instead of returning. `w16ui_call16`
does the reverse conversion using temporary guest memory; the runtime must
propagate nonlocal exits through its callback levels. Pointer messages
cannot be posted. Unknown or explicitly unsupported messages fail by name.

Named NE dialogs, menus, accelerators and string tables use the runtime's
resource callback. Templates are bounded and copied; CP1252 template text
becomes UTF-16. Named and indirect templates have scoped resource leases;
control creation data is copied into temporary guest selectors during
WM_CREATE/WM_NCCREATE. NE icon/cursor group selection and bitmap resources
use the native USER/GDI factories. Open/Save, Color and Font common dialogs
convert their structures and keep the guest structure identity in hooks.
Their template handles are converted to native global memory and released
after the modal call unwinds, including failed calls. Embedded dialog
menu/icon references still need additional integration.

`runtime_binding.c`, `procedures.c` and `toolhelp.c` compile against w16rt's real `rt16.h`.
Initialize `w16ui_binding`, including its actual page-permission `probe`,
before `w16ui_runtime_bind`. All host hooks receive this binding as their
opaque value; initialize resolver/thunk/token hooks accordingly. The binding
provides checked ordinary and huge copies, metadata allocation, temporary
selectors, module/task identities, NE resources, queue capacity, retained
edit handles and group-local TOOLHELP enumeration. `invoke` must enter the
owning worker through P4/P9 and propagate nonlocal escapes. The binding does
not supply the executable RUN loop. `procedures.c` provides i686 stdcall
callbacks for window/dialog/timer/word-break procedures and reverse INT F0
stubs over the runtime's actual stub table. Window, dialog and timer return
conventions are distinct; timer milliseconds are never interpreted as a
procedure pointer. Native code remains allocated after revocation so late
entries see the revoked ledger. Call `w16ui_runtime_dispose_callbacks` only
after native windows/timers/IPC are removed and callback workers drain.
Preserve the runtime's token/wait hooks around native waits.

GDI adapters convert fonts, metrics, pens, brushes and bitmap records;
bounded copies cover bitmap bits, DIB scans, RLE input and huge buffers.
VER reads ANSI NE resource trees with byte lengths and returns guest far
pointers into the caller's original version block. File resource snapshots
come from the runtime's immutable-image loader service.

Round 3 has 390 adapters across the eight module families. `runtime_kernel.c`
binds heaps/selectors/local atoms/module/resource lookup to the real runtime.
Startup, module execution, task scheduling, DOS/file routing and nonlocal flow
still require the runtime's absent wave-2 executable host.

GDI adds font/object enumeration, two-argument abort procedures, palettes,
point arrays and BITMAPCOREHEADER conversion. Print dialogs stage guest-global
outputs until successful publication and roll back failed copies. Find/Replace
records and buffers stay live across API return; owner notifications retain
the original guest structure identity. `w16ui_modeless_collect` releases them
after window destruction and callback unwinding. Call `w16ui_modeless_stop`
on the owning workers during teardown before disposing callback code.

WinMM wave output/input and MIDI output adapters retain native headers/data,
translate capabilities/time/WORD handles, and defer guest callbacks. Set
`ops.wake16` to a thread-safe owning-worker wake; that worker must call
`w16ui_multimedia_poll` under the group token, including while GetMessage is
waiting. Native callbacks only enqueue. `CiukiAudioCallbackDrained`, added to
the existing WinMM runtime, checks queued and fetched callbacks under the audio
guard. Retired buffers and closed/failed/query-open slots are recycled only
after both native drain and bridge notification consumption. Shutdown revokes
entry, calls `w16ui_multimedia_stop`, then retries release as callbacks drain;
close success alone never permits freeing callback cookies. The copying ledger
has a 4 MiB ceiling. Missing wake/drain services fail by name.

VER supports ANSI NE trees, PE-to-ANSI conversion, numeric/named NE file
resources and shared native version find/install/language services. SHELL's
registration adapters use the same native registry and map the Win3.1 root
value 1 to HKEY_CLASSES_ROOT. TOOLHELP enumerates actual local heap blocks.
Supply `binding.queue_count` for authoritative unicast PostMessage admission;
broadcast admission and runtime-wide queue integration remain open.

This is not original-installer API closure. DDE/clipboard/drop ownership,
remaining multimedia timer/MMIO/MCI schemas and census-specific callbacks,
exports and additional modules still need integration and fixtures. The
missing executable RUN/token/wake/launch services block guest qualification;
the frozen NE parser and descriptor/frame validators still refuse USE32.
`f5-19d` and `f5-19e` are not complete.

Run `nice -n 19 python3 -B -m unittest discover -s tests/host/win16 -t . -v`.
Before the runtime lane is merged, its header handoff can be checked with
`CIUKI_WIN16_RUNTIME_CHECKOUT=/path/to/runtime/worktree` in the environment.
The tests inherit sanitizer settings. In the ptrace-restricted sandbox, the
owner requested `ASAN_OPTIONS=detect_leaks=0` at command invocation; the test
and ABI scripts themselves keep their leak-detection policy unchanged.


NEXT ROUND integration (2026-11-06): the local tree now supplies the executable
host in `../host` and imports the sibling runtime snapshot, preserving
`abi16.h` exactly. Earlier absence/rejection statements above are historical.
The host builds with `nice -n 19 python3 -B scripts/win16/host.py`; this is a
PE32 host build, not an OS image build. Timer/MIDI-input, named WAVE, MMIO
buffer-view and common structured MCI conversions are present. Host callbacks
are queued, nudged through native USER waits, and polled under the task token.
W32-7 remains partial: see `docs/validation/fx-bc-w16ui.md` for the unclosed
adapters, binary connectors and original-media/CPU checks.

Fix/completion round: ABI v2 explicitly declares the D/B semantics; normal
NE launches still refuse ambiguous USE32 segments unless launch policy opts
in. The 434 UI adapters now include cdecl wsprintf, TextOut, DefWindowProc
and document/page calls. The host supplies all ten LZEXPAND exports and the
shared-DOS file APIs. The four authored compiler fixtures execute through
the production host with reviewed, pinned client surfaces. DDE EXECUTE/ACK
ownership is covered; broader DDE and original-media acceptance remain open.

fx-bc-w16c round 4: `dde.c` keeps one transfer ledger for DDE ADVISE, DATA,
POKE, EXECUTE and WM_DROPFILES blocks (original and copy, identity both
ways; the bridge frees the block the DDE rules give to nobody, see the file
header and the contract's round 4 amendment). `transfer.c` holds the 16-bit
clipboard (USER.137-149, 193, 248, 402), SHELL drag-drop (11-13) and GDI
metafile adapters (123-127, 151, 159, 160, 175, 176, 196, 410). `version.c`
answers VER queries for the builtin system modules with the Windows 98 SE
version while SYSTEM has no file of that name; `kernel.c` adds
GetTempDrive/GetTempFileName.

fx-is5win16: `compat31.c` holds the USER/GDI exports of Windows 3.1 setup
stubs (DrawText, IsDialogMessage, ExtTextOut, palettes, window placement,
RECT16 and ANSI helpers). Window arguments of USER calls use
`w16ui_window32` (a handle naming no live window fails in USER32, as Wine's
WIN_Handle32); missing NE resources return 0 from the Load*/Dialog calls.
