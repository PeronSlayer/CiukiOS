# fx-cxstackrec: shared wait-record lifetime audit

## Research and implementation decision

Rounds 1-2 (Codex) implemented the heap/TID records below; round 3 (Claude,
2026-11-25) reviewed every change, kept them, and closed three gaps the
review found (marked "Round 3" in the source list and tables below). Round 2 reviews the uncommitted Round 1 implementation against the complete
`docs/directives/fx-cxstackrec.md`, including its Round 2 lead notes, and the
referenced `bdf86a23f` round-5 change. The directive names no external
specification by title; its explicit implementation reference is that change.
The two USER records it fixes remain untouched here and still require the
lead's integration of that commit.

Primary sources consulted before implementation:

- [Microsoft TerminateThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread):
  the victim runs no further user code and receives no DLL detach notification.
  CiukiOS must use its existing explicit post-termination callouts, without
  accessing the victim stack or TEB. This source is a lifetime reference, not
  evidence that the NT implementation describes Windows 98 internals.
- [Microsoft SleepConditionVariableCS](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepconditionvariablecs):
  enqueue and critical-section release must be atomic with respect to wake;
  return reacquires the critical section. This is an existing Vista API
  compatibility dependency, not a Windows 98 public API.
- [Microsoft MCI wait flag](https://learn.microsoft.com/en-us/windows/win32/multimedia/the-wait-flag):
  yielding/breaking the wait does not stop playback. Removing a dead waiter
  must therefore leave the device operation intact.
- [Microsoft ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile):
  asynchronous application buffers remain valid until completion. Internal
  synchronous bookkeeping must not depend on a terminated caller's stack.
- [Wine 10.0 ntdll/thread.c, RtlExitUserThread](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/thread.c#L224):
  normal exit calls loader shutdown before native termination. This supports
  distinguishing cooperative exit from forced termination; it does not supply
  CiukiOS's explicit stopped-thread cleanup or establish Windows 98 internals.
- [Microsoft WM_NCPAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-ncpaint):
  the supplied update region limits default frame painting. Inspection found
  `classic.c:u32_paint_frame_region` publishing a stack region into the shared
  window while `u32_band_release` can flush and `display.c:gdi_submit` releases
  USER to wait for presentation. Preserve clipping with a heap/TID scope;
  stopped-thread cleanup removes it before any window destruction or drawing.

- [Microsoft TerminateThread, Remarks](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread):
  "If the target thread owns a critical section, the critical section will
  not be released." and
  [EnterCriticalSection, Remarks](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-entercriticalsection):
  "If a thread terminates while it has ownership of a critical section, the
  state of the critical section is undefined." CiukiOS admits a victim at its
  next user return (`src/kernel/proc/win32/system.c:29`), which includes a
  return from a timer preemption, so a victim can stop inside a short
  user-mode lock. The cleanup added here runs inside TerminateThread on the
  terminating thread; it must not wait for ever on a lock its victim held.
  Round 3 therefore tags the private spin locks with their owner's TID and
  releases a victim-held one in the cleanup, as USER already does for its own
  lock (`user32/runtime.c` `w32_user_thread_cleanup`), and makes the MCI
  cleanup return when its victim owns the MCI guard critical section.

Comparison with this tree found stack-published clipboard, condition-variable,
MCI, synchronous COM and frame-clip records. Use heap records tagged with the thread ID,
reclaim them through the existing kernel32 termination boundary, and preserve
normal timeout/completion behavior. For condition variables, use the caller's
address only as an opaque queue key: cleanup never dereferences it.

## Changed sites and host regression coverage

| Site | Ownership and cleanup | Regression |
| --- | --- | --- |
| `sdk/win32/user32/system_clipboard.c:5`, `:26`, `:37`, `:175` (`pending`, `clip_rpc`, reply dispatch) | Heap record with TID; USER serializes insertion, reply dispatch and removal. The record owns the send surface and received data until transfer to a live caller. `runtime.c:863` removes victim/all-thread records without reading caller outputs or stack. Normal completion/error/timeout frees it too. | `user32/clip_wait_test.inc:test_clip_wait_terminated`: stop in RPC wait, revoke stack, clean twice, deliver late reply, issue new query; repeat with TID reuse. Runs in `User32Tests.test_production_user32` and the other full USER fixtures. |
| `sdk/win32/user32/classic.c:1087`, `:1105`, `:1120` (`frame_clip_scope`) | Heap/TID paint scopes replace the published stack region. USER guards the list. Window lookup selects the newest remaining scope after normal completion or victim cleanup, so overlapping paint scopes never restore a freed previous pointer. TID zero reclaims all scopes at process detach. No extra region storage is added to every window slot. Round 3: when the scope cannot be allocated the frame is painted whole and unclipped (the region-1 case) instead of not at all; nothing is published. | `user32/frame_wait_test.inc:test_frame_wait_terminated`: suspend USER at a band release (the presentation ownership boundary), park on an independent stack, exercise a newer unclipped scope and restore the older scope, revoke stack, cleanup twice, repaint the surviving window. `User32Tests.test_production_user32`. |
| `sdk/win32/kernel32/condition.c:12`, `:24`, `:42`, `:87` (`cv_waiter`, queue lock) | Heap record with TID and closeable event. Round 3: the queue spin lock stores its owner's TID; the cleanup of a foreign victim releases it if the victim held it (it can stop there: `SetEvent`/`CloseHandle` run under it), so neither TerminateThread nor the woken waiters spin for ever. Each section leaves the list linked after every single store. Global FIFO compares CV addresses as opaque keys, so a stack-local CV is never dereferenced by cleanup. Wake marks the record; ownership persists until caller return or cleanup, including death after wake. Queue lock protects event signaling/removal/close. Enqueue precedes atomic critical-section release; normal return reacquires the CS. | `d3d/condition.c:test_terminated_wait`: stopped pthread, PROT_NONE stack, both shared/local CVs, before/after wake, repeated cleanup, no records/events remaining; round 3: a waker stopped inside `wake()` holding the queue lock, cleanup on another thread, the woken waiter returns (without the release: SIGALRM, exit 142); existing wake-one/all, timeout races, invalid arguments and OOM tests. `Kernel32Files.test_d3d_condition_variables`. |
| `sdk/win32/kernel32/comm.c:551`, `:683`, `:885`, `:1004` (`comm_busy`, `comm_slots[].ops`, `comm_op`) | Read/write now allocate heap records and tag TID before publication; synchronous WaitCommEvent already allocated a record and now shares cleanup. Cleanup removes the stopped thread's synchronous records under the operation-table lock and does not read buffers, OVERLAPPED or result pointers. Round 3: (a) an overlapped record still being issued (`queued == 0`, not yet handed to a worker by `comm_queue`) also belongs to its issuer; it is removed with its ReadFileEx/WriteFileEx routine record (unless `comm_finish` already marked it finished and handed that on), otherwise the direction's worker would wait for ever for the issue to end and CloseHandle would wait its full bound; (b) `comm_busy` stores its owner's TID and the cleanup releases a victim-held lock. Queued async operations remain worker-owned and keep the documented application-buffer lifetime. | `kernel32_comm_io_test.c:terminated_sync_io`: stop read, write and event wait, revoke stack, clean twice, allocation balance, purge and close; round 3: ReadFileEx stopped at its issue (record + routine record + duplicated thread handle reclaimed, no worker started) and a cleaner stopped inside `k32_comm_thread_cleanup` holding the table lock, then cleanup from another thread (without (a): leftover record, abort 134; without (b): SIGALRM, exit 142). Existing async completion/cancel/error tests remain active. `Kernel32CommIoTests.test_overlapped_comm_io`. |
| `sdk/win32/audio/mci.c:42`, `:82`, `:684` (`waiters`, `wait_result`) | Heap record tagged with TID, removed under MCI guard. Cleanup touches only result bookkeeping; playback continues. Normal completion, break and device-generation reuse retain existing behavior. Round 3: when the victim owns the MCI guard (abandoned critical section, Microsoft remarks above) the cleanup returns instead of blocking the terminating thread; nothing can take the guard to traverse the list again. | `media/mci_test.c:terminated_wait`: park real MCI_WAIT on a separate stack, revoke it, cleanup twice, complete playback and issue another wait, allocation balance; round 3 `abandoned_guard`: victim stopped inside `EnterCriticalSection`, cleanup from a separate pthread returns (without the check: SIGALRM, exit 142). The host model now records `OwningThread`. `Media.test_mci_waveaudio_sequencer_traces`; pinned MCI trace unchanged. |
| `sdk/win32/kernel32/core.c:623`, `:633`, `:712` (cleanup dispatch) | Normal ExitThread and authorized self termination clean before native teardown; foreign cleanup runs only after successful native termination. Calls internal condition/COM routines and already-loaded WinMM export; does not load a library or notify DLL_THREAD_DETACH for a victim. | `kernel32_thread_exit_test.c`: normal/foreign/self exit, duplicated self handle, failed/unauthorized termination, callouts outside loader lock. `Kernel32Files.test_fx_cdclose_thread_exit_outside_loader_lock` and process-exit regression. `Media.test_pe_store_exports_imports_coverage_and_i686` checks the WinMM cleanup export exists in the actual PE. |

Round 3 also moves the USER clipboard/frame-clip cleanup calls after the
WinEvent cleanup they had been inserted above (its comment applies to it),
still before any window is destroyed.

Round 2 also makes the Python test oracles require the new C regression markers
and the actual WinMM PE cleanup export, corrects the Round 1 cleanup-test counters (four normal exits, not five),
and removes a redundant COM TID lookup.
No public SDK header or kernel ABI changed; ABI oracle/reference generation is
therefore not triggered. No code was vendored and no new panic path was added.

## Sites shown not to need this change

This inventory concerns shared internal wait-record lifetime, not general
recovery from terminating a thread while it owns a lock or arbitrary
application-buffer lifetime. A dead owner of a shared lock remains subject to
the documented TerminateThread limitation. Stack arguments copied across a
system-call/channel boundary are not published as user-mode list nodes.

| Site | Code proof / disposition | Coverage |
| --- | --- | --- |
| USER desktop `request` (`desktop.c:u32_wire_token`) and `input.c:1495` `window_at_wait` | Known defects assigned to `bdf86a23f`. Its heap/TID cleanup was inspected; these two files were deliberately left unchanged. This worktree still has the earlier stack forms. | Lead must integrate round 5 and its `wormsmouse_foreign_test.inc` regressions; current USER suite is not evidence for that absent change. |
| `user32/messages.c:332` `u32_send_frame`, `runtime.c:887` | Already USER heap-owned; victim cleanup walks/frees heap frames, including payload. | Existing `test_victim_send_frame` in the USER fixture revokes the stopped thread's stack. |
| `user32/hooks.c:169` `hook_frame` | Stack frame is linked only to current thread's USER slot. `CallNextHookEx` reads only its own slot. `u32_hooks_cleanup` scans static hook registrations; `cleanup_thread` clears the dead slot without following `hook_frame`. No foreign reader of the dead frame. | Existing USER hook/nested-hook and victim-thread cleanup scenarios. Static lifetime inspection supplies the ownership proof. |
| `user32/childframe.c:412`, `:431`, `:483` `u32_child_outline` | The move/size stack scope is selected exclusively through `u32_existing_thread(u32_tid())`. Suspend/resume operate only on the current caller's scope. Victim cleanup never follows this pointer and clears the dead thread slot; another thread cannot discover the dead outline through these functions. | Existing USER move/size, nested procedure/outline and victim cleanup cases; static reader/cleanup inspection. |
| `user32/winevent.c:28`, `:98`, `runtime.c:882` | Queued callback/event records are heap nodes, cleaned by owner TID; copied protocol packets and owned FDs, no victim-stack link. | Existing USER WinEvent, queued-event and terminated-thread cleanup cases. |
| `user32/dde.c:24`, `:46`, `:317`, `:466`, `foreign.c:220` | DDE instance/conversation tables are static; data handles own copied heap bytes. Wire calls copy packet bodies; `raw_search`/enumeration contexts are same-thread synchronous callbacks, not shared wait nodes. Foreign window requests go through copied native-message records. | Existing USER DDE/raw DDE/cross-thread send and foreign-window cases. |
| `kernel32/core.c:302` wait arguments; `apc.c:35`, `:52`, `:63` | Wait/APC records passed to the kernel are call records, not user-list nodes. Completion payload is heap storage; caller OVERLAPPED/buffers are application-owned under the API lifetime contract. | Existing kernel32 wait/APC tests; current focused thread-exit suite checks dispatch, not arbitrary application buffer invalidation. |
| `kernel32/npipe.c:304` `np_job` | Async worker receives heap storage and duplicated FD, never `&local`; synchronous path keeps arguments on the invoking thread only. | Existing named-pipe tests; COM suite also links the production npipe path. Static ownership inspection; no new pipe behavior claimed. |
| `kernel32/console.c:12`, `:36`, `:58` `console_reader` | Registration copies event/TID values into a static array; the stack temporary is not linked. Existing stopped-thread callout closes/removes the array entry. | Existing console/thread-exit coverage, static copy/cleanup inspection. |
| `offline/wsock.c:102`, `:106`; `offline/wssync.inc:4`, `:101` | Resolver state is heap-owned per TID; descriptor leases are static values. Cleanup uses saved IDs, cancels resolver token and frees the heap record without reading victim TEB. | `Kernel32Files.test_offline_facade` (production Winsock facade), plus `WinsockBuild.test_dlls` for both DLLs and cleanup exports. |
| `offline/wsasync.inc:26`, `wsoverlapped.inc:2` | Async lookup slots are static; vector operations allocate heap jobs and copy vector descriptors/send data. Receive buffers/OVERLAPPED are application-owned until completion; no stack-local internal node is handed to worker. | Existing Winsock notification/vector-operation tests in the facade suite; static storage/ownership inspection. |
| `ddraw/objects.c:36`, `native.c:356`, `surface.c:466`; `input/directinput.c:34`, `:65`, `:88` | Waits count static/object fields; pacing worker has a process lifetime and no local request argument. DirectInput devices are heap objects protected by USER; callbacks use device identity, no per-wait stack publication. | USER fixture links production DirectDraw; existing graphics/input cases. Static ownership inspection is the termination proof, not a new hardware test. |
| `audio/dsound.c:335`, `:1064`; `mci.c:53`; `mciwave.c:71`; `mciavi.c:115`; `mcicd.c:24` | Sound devices/buffers and MCI driver state are heap objects. Deferred cleanup links an embedded member of heap driver state, not a stack cleanup record; CD worker is passed retained device state. Wave/MIDI headers and notification targets are API-owned until unprepare/close. | Media suite playback, close/reopen, callback and pinned-trace tests; static allocation/embedding proof. |
| `ntdll/server.c:42`, `:70`, `:87`; `ntdll/registry_broker.h:87` | Ordered-channel pending transaction copies input/output into heap storage. `active` is an identity comparison, not a TEB dereference. Registry broker sends/receives copied message bodies synchronously; no shared list holds the request's stack. A stranded lock is a separate termination limitation. | Existing ntdll registry tests; static heap/copy proof, not a new broker termination test. |
| `gdi32/objects.c:133`, `metafile.c:1483`, `:1509`, `:1568` | GDI wait bookkeeping is a scalar counter. Metafile enumeration nodes and their handle tables are heap allocations; global lookup accesses those objects, not the enumerator stack. Application callbacks execute synchronously. | USER's production GDI/metafile/clipboard scenarios; static allocation proof. |
| OLE32/SHELL32 routing: `scripts/win32/wine_upper.py:31`, `:288`; authored `shell/progress.c:19`, `shell/execute.c:362`, `ole_object.c:117` | OLE32/COMBASE and main SHELL32 are upstream Wine modules, not authored SDK wait queues. Authored shell progress state is heap-owned; launch requests use copied wire records. The OLE object tool's stack site belongs to its synchronous client thread, not an SDK-wide wait list. No upstream COM forced-termination guarantee is inferred. | Static build-route/storage inspection; existing upstream qualification is unchanged. H1 execution is deferred to the lead, not claimed here. |
| `sdk/libpthread/pthread.c:11`, `:127`; `sdk/libciuki/locks.c:5`; `sdk/libreg/transport.c:28`, `:51` | Mutex/condition waits use scalar words/counters, no linked waiter. `pthread_once` frame is thread-private and accessed only by its live owner; joiners wait on the control word. Newlib locks are heap mutexes. Registry channel calls copy local message bodies and publish no user-stack pointer. | Static ownership proof; these native libraries were not modified or newly qualified by this focused task. |
| `sdk/libgl/software/renderer.c:1`; `sdk/mesa/device.c:86`, `compositor.c:56`; `opengl32/context.c:469` | Renderer operations use retained object/context state and synchronous exchange records; thread exit owns context cleanup. No new internal stack waiter is added to a global list. | USER GL fixture and existing GL thread-exit dispatch tests; static ownership inspection. |

## Verification boundary

Exact commands and exit codes are recorded in
`build/codex/cxstackrec-report.md` (copy: `build/codex/fx-cxstackrec-report.md`).
Round 3 ran every named suite on the host with LeakSanitizer on (the COM,
media and Winsock suites enable it themselves; the USER fixture and the
kernel32 `_host` programs, whose runners set `detect_leaks=0`, were rerun
directly with `detect_leaks=1`), plus the full `test_kernel32` (32 tests),
`test_user32` (6) and `test_media` (22) files, and compiled every touched SDK
file with `ciuki-cc -O2 -Wall -Wextra -Werror`. The round-2 "conflicting
types" failure came from Codex's session-only x86-64 COM adapter, which
force-included `w32/kernel32.h` into `comm_io_unused.c`; the repository's
i386 build of that suite was never broken. No public SDK header or ABI
changed. No QEMU, systemd scope, image build, diary edit or Git mutation.
