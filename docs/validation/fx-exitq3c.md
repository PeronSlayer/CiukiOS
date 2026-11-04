# fx-exitq3c: abandoned GL state and bounded peer signalling

Follow-up to `fx-exitq3b.md` and its two review findings. The original root
cause and DLL audit remain recorded in `fx-exitq3.md` and `fx-exitq3b.md`.

## Research and implementation decision

- [Microsoft DllMain](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain)
  says that termination can leave process resources inconsistent. A released
  lock does not establish that a terminated owner's update completed.
  Preserve an abandonment generation across GL lock takeover and release;
  suppress the optional exit census once any takeover has occurred.
- [Microsoft ExitProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess)
  orders peer termination and signalling before process detach. Keep that
  ordering, including abandoned mutexes and cancellation of timer callbacks.
- [Microsoft DLL best practices](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices)
  advises minimal termination detach and avoiding synchronization with peers.
- [Wine 10.0 GL entry point](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/opengl32/wgl.c#L1792)
  skips process-termination cleanup. Its
  [loader](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/loader.c#L3520)
  terminates peers before shutdown notifications. The
  [ReactOS loader](https://github.com/reactos/reactos/blob/master/dll/ntdll/ldr/ldrinit.c#L887)
  delivers process detach and TLS notifications with the termination marker.
  [ReactOS ExitProcess](https://github.com/reactos/reactos/blob/master/dll/win32/kernel32/client/proc.c#L1284)
  terminates the peers before calling that loader shutdown.
  These are Win32 references; they imply no DOS VM architecture change.
- Local policy [R1](../design/win98-class-resource-management.md#r1-bounded-kernel-work-and-interrupts-r01r02m06)
  requires bounded work between scheduler safe points. Slice logical peer
  termination's object traversal, retaining its cursor across dispatch.
  Make object unlink constant-time so dropping a mutex's final reference
  cannot introduce a second whole-list walk inside a slice. Count surviving
  thread slots after all slices, since a peer's call can finish and be reaped
  at any safe point.

## Implementation and work bound

GL increments a persistent abandonment generation on exit-thread takeover.
Unlock does not clear it. Process detach checks it before and after acquiring
the GL lock; an untouched, unlocked context can still emit its census. A
currently held lock still suppresses the census before any takeover occurs.
FreeLibrary cleanup keeps its previous behavior.

Logical thread termination traverses only a new mutex/timer lifecycle list.
The global object list and this list both have constant-time unlinking.
Restricting the retained cursor to these types is essential: retaining a file
would defer final close and its error reporting, while other object types
can have unrelated destructors. A retained lifecycle cursor survives dispatch;
its successor is read again after dispatch, so removing that successor is safe.
Only the numeric TID survives dispatch, never a pointer to the draining peer.
Real thread death still repeats abandonment, preserving the previous handling
of objects acquired by a kernel call after logical termination.

The public per-process thread limit is 16. The regression additionally fills
all 256 global thread slots (255 synthetic draining peers plus the caller),
exceeding the review's 128-peer case without changing any public limit. It
fills the global object budget of 8192. The accepted approach is bounded slices
per peer; total work remains proportional to peers times lifecycle objects.

- Before each walk, every 32 visits, and after a final partial slice, call
  `kpreempt_point` with interrupts enabled. No new IRQ-disabled scan is added.
- Conservative model per visit, including a final owned mutex retirement:
  64 cold 32-byte cache lines at 150 ns = 9.6 us, plus 2048 CPU cycles at
  233 MHz = 8.8 us; round up to **20 us**. This includes reading a maximum
  260-word name and freeing both its name and object through the O(1) slab
  freelist. Unlink no longer searches the global list.
- **32 visits × 20 us = 640 us per slice**, below R1's 1 ms target. The
  initial safe point separates slot admission work from object work. The
  final safe point also separates the final wake and subsequent peer scan.
  Even with 8192 eligible objects, a peer has at most 256 full slices; the
  bound does not multiply by the number of peers between safe points.
- Added kernel metadata is three 32-bit links per object, at most 96 KiB
  at the 8192-object quota. No ABI record or public SDK header changes.

This is a host cost model, not measured hardware latency. It supersedes the
per-peer object-work claim in section B of `fx-exitq3b.md`. Existing real-death
cleanup retains its interrupt-context behavior; the new safe points apply to
logical termination in the process-exit syscall, where interrupts are enabled.
Hardware timing and the acceptance rerun remain the lead's qualification.

## Regressions

- `GLTests.test_census_exit_after_abandoned_lock_release`: uses the real
  `wglDeleteContext` and census deallocator, protects the census mapping with
  `PROT_NONE` at the free-before-pointer-clear boundary, and terminates the
  modeled worker there. The exit thread calls `wglGetCurrentContext` to take
  over and release the lock, then calls process detach. It checks the healthy
  census path first, the abandoned path's lack of diagnostics, and ordinary
  cleanup with allocation balance after repairing only the host fixture.
- `test_exit_threads_population`: fills 8192 objects and 255 draining peers,
  checks the number of safe points for every peer (including walks changing
  no object), observes at most 32 timer-state changes between safe points,
  applies the CPU-cost assertion, and verifies every exit code.
- `test_exit_threads_dispatch`: dispatch closes the retained cursor and its
  successor and reaps the peer. It exercises 130 owner-only mutexes with
  maximum-length names, confirms no stale thread access or cursor access,
  and confirms a file object's final close is not deferred by the walk.

Exact commands, results, negative controls and environment limits are in
`build/codex/fx-exitq3c-report.md` in the implementation worktree.

## Host results

The final kernel-core module passed all six tests. The full-population case
recorded **255 peers, 8192 objects, 63495 safe points, maximum 32 visits and
modeled 640 us per slice**; the peer-reaping/cursor/file-retirement case passed.
Both negative controls reproduced the review findings with the committed
pre-fix production units: GL faults in `gl_census_exit` at `census.c:353`, and
the old kernel fails the population safe-point/progress assertion.

The fixed GL regression reaches PASS and balances its tracked allocations,
but its sanitizer process then fails because ptrace is unavailable to
LeakSanitizer in this sandbox. The five requested Win32 suites all ran with
their existing sanitizer policies; environment failures prevent a full green
result. The kernel runner stops at the same restriction in COM tests. H57's
normal fork build fails before guest groups; its documented cached-artifact
fallback rejects the lead's artifacts as inconsistent with current source
pins. These checks require a qualified rerun; neither leak checking nor
artifact pin validation was relaxed. No QEMU or image qualification was run.
