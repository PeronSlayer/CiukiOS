# fx-glfast: a GL call on the thread's current Mesa context goes straight into Mesa

Directive: `docs/directives/fx-glfast.md` (2026-12-06). Base: `wt/beta-img53L` 370c20f90 (package upd13l).
Evidence: trial machine, upd13l, boot 133, hl.exe = pid 26. The netlog is private (`legacy/local/`); only
numbers of CiukiOS's own records are given here. Nothing in this lane ran on the trial machine or in QEMU.

## 1. Sources

| Source | Read for |
| --- | --- |
| Mesa 7.11.2, `MesaLib-7.11.2.tar.bz2` (https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2, SHA-256 in `third_party/mesa-7.11.2/UPSTREAM.json`), vendored in `third_party/mesa-7.11.2/` | `src/mapi/glapi/glapi_x86.S` 58-103 (the four `GL_STUB` variants: TLS, PTHREADS, THREADS, non-threaded) and 116-142 (`_x86_get_dispatch`); `src/mapi/glapi/glapi_dispatch.c`, `glapi_entrypoint.c`; `src/mapi/glapi/glapi.c` 50-66 (`_glapi_check_multithread`, `_glapi_set_context`, `_glapi_set_dispatch`), `glapi.h` 92-111 (`GET_DISPATCH`, `GET_CURRENT_CONTEXT`); `src/mapi/mapi/u_current.c` 95-290 (`u_current_table`, `ThreadSafe`, `u_current_init`), `u_thread.h` 46-196 (PTHREADS, WIN32, no threads); `src/mesa/main/context.c` 1406-1450 (`_mesa_make_current`); `src/mesa/vbo/vbo_exec_api.c` 391-430 (`ATTR`, the immediate-mode path); `src/mesa/drivers/dri/savage/savageioctl.c` 482-606 (the fatal ioctl errors), `savage_xmesa.c` (`savageGetLock`) |
| Wine 10.0 (https://dl.winehq.org/wine/source/10.0/wine-10.0.tar.xz), `build/external/wine-10.0/` | `include/winternl.h` 544-551 (TEB `glDispatchTable` 0x7c4, `glTable` 0xbe8, `glCurrentRC` 0xbec, `glContext` 0xbf0); `dlls/opengl32/thunks.c` 2632-2638 and `unix_thunks.c` 2623-2629 (every entry point reads `teb->glTable` and calls through it); `unix_wgl.c` 690-704 and 853-867 (`wglMakeCurrent` installs the context's table in the TEB); `wgl.c` (`DllMain`, `if (reserved) break;`) |
| ReactOS `dll/opengl/opengl32/glapi_x86.s` (https://github.com/reactos/reactos/blob/master/dll/opengl/opengl32/glapi_x86.s), a reimplementation of the Windows opengl32/ICD interface | `USE_GL_FUNC`: `mov eax, fs:[TEB_SELF]`, `mov eax, [eax + TEB_GL_TABLE]`, `jmp dword ptr [eax+4*offset]`: "fast forward to the current thread's dispatch table"; the table is the one the ICD returns from `DrvSetContext` |
| Microsoft, "Multithread OpenGL Drawing Strategies" (https://learn.microsoft.com/en-us/windows/win32/opengl/multithread-opengl-drawing-strategies) | "A thread can have only one current, active rendering context. When you use multiple threads and multiple rendering contexts, you must be careful to synchronize their use." |
| U. Drepper, "Futexes Are Tricky" (2011), already the source of `gl_lock` (fx-q3mesa); E. W. Dijkstra, "Cooperating sequential processes" (EWD 123, Dekker's algorithm) | the lock word; the store-then-load handshake of section 4 |
| Wine 10.0, `dlls/wined3d/wined3d_gl.h` 399-411 (`checkGLcall`), `dlls/wined3d/context_gl.c` 1831-1848 (`wined3d_check_gl_call`), `include/wine/debug.h` 55-82 and 503-509 (channel flags, `__WINE_IS_DEBUG_ON`); this repository's `sdk/win32/ntdll/wine_debug.c` and `third_party/wine/patches/` | round 2, section 8.6: whether WineD3D asks glGetError after its GL calls in this build |
| Intel 64 and IA-32 Architectures SDM vol. 3A 8.1.2 (bus locking: `XCHG` with a memory operand asserts LOCK), 8.2.2 (memory ordering: loads may be reordered with older stores to different locations; locked instructions have a total order) | why both sides of the handshake use a locked exchange |
| This repository | `sdk/win32/opengl32/` (the bridge), `sdk/mesa/build.py` 278-284 (PE flags: `-U_WIN32`, PTHREADS only for the native build), `sdk/mesa/compat-pe/pe_config.h` ("Ciuki's WGL front end serializes the static core"), `sdk/mesa/dri_platform.c` (`drmGetLock`/`drmUnlock`), `sdk/mesa/drivers/savage/savage.c` (`slots`, `savage_command`, `cost`), `sdk/mesa/device.c` (`cm_device_staging`: "Controls of one device are serialized by its caller"), `sdk/win32/include/w32/ntdll.h` (`struct w32_teb`), `sdk/win32/services/ciuki.c` (`tid`), `src/kernel/core/entropy.c` 15 ("One CPU on the current kernel") |

Windows 95/98 V86 DOS sessions and NT NTVDM are not involved: this is the Win32 OpenGL client library.

## 2. What the bridge did on every call

`sdk/win32/opengl32/api.c` (generated) turned each exported GL function into
`w32_gl_dispatch(id, args)`. For a Mesa context, every call then did, in order:

1. zero-filled a 96-byte argument array and copied the arguments into it (the thunk);
2. `gl_lock`: two calls into ntdll for the thread id (`w32_get_services`, `thread_id`), a locked
   compare-exchange, the owner and depth words (`context.c`);
3. `gl_current`: the thread id again and a walk over the 16 context slots;
4. `gl_mesa_dispatch` (`mesa.c`): the capability filter, `gl_module_use_board`, `cm_make_current` through
   four nested calls down to `savage_loader_make_current`, the 336-case switch, the Mesa entry point;
5. `cm_get_cost` through three nested calls, which copies the family's 56-byte cost record twice
   (`savage.c cost`), to raise `GL_INVALID_OPERATION` after a failed submission;
6. `gl_unlock`: a locked exchange.

Procedures returned by `wglGetProcAddress` outside the exports (`mesa_extensions.c`, 991 generated
thunks: `glActiveTexture`, the GL 1.2-2.1 and extension entry points WineD3D uses) took the lock, the
thread id twice, `cm_make_current`, and resolved their Mesa entry point by name
(`_glapi_get_proc_address`, a string lookup) on every call.

### Attribution of the boot 133 samples

37816 samples over 46 seconds of play; 15659 (41 %) in opengl32.dll. The `prof64` records list only
the twelve hottest 64-byte buckets of each second, so their sum is a lower bound: 4078 opengl32 samples
appear there. Resolved with the build's `opengl32.map`:

| Symbol (bucket) | Samples | What it is |
| --- | --- | --- |
| `cost` | 1068 | step 5, the family's cost copy |
| `gl_lock`, `gl_unlock` | 675 + 625 | steps 2 and 6 |
| `w32_glTexCoord2dv` bucket (the neighbouring `w32_glTexCoord2f`), `w32_glVertex3f`, two more thunks | 718 | step 1 |
| `w32_gl_dispatch`, `gl_execute_list` bucket, `gl_current` | 502 | steps 2-3 |
| `gl_mesa_dispatch`, `gl_mesa_share` bucket, `gl_module_*` buckets, `cm_get_proc` bucket (`cm_get_cost`, `cm_make_current`), `make_current` | 433 | steps 4-5 |
| Mesa itself (`vbo_TexCoord2f`, `_mesa_unpack_color_span_chan`, `_mglapi_get_context`, ...) | 57 | the work |

About 4000 of the 4078 listed samples (98 %) are bridge code: at least 10.6 % of all samples of the
game were spent in steps 1-6, and no Mesa function is hot enough to enter the lists. Mesa's own work is
spread below the cut-off.

### Host measurement before and after

`tests/host/glfast_bench.py` (new; i686 code generation as the PE build, no sanitizer, the mock kernel
excluded, the thread-id service answered from a cached value as the PE runtime answers it from the TEB):
Half-Life's immediate mode (glBegin, five glTexCoord2f + glVertex3f, glEnd; 12000 calls a frame) through
the bridge and straight into Mesa's entry points, and Quake III's glDrawElements path
(`mesa_q3perf.inc q3_bench`, 2000 draws a frame against 125).

| | Before (370c20f90) | After |
| --- | --- | --- |
| one immediate-mode call through the bridge | 37.0-37.7 ns | 11.2-12.7 ns |
| the same call straight into Mesa | 8.3 ns | 8.2-10.5 ns |
| bridge overhead per call | 28.8-29.4 ns | 2.1-3.7 ns |
| Quake III, per draw (several GL calls each) | 345-349 ns | 249-270 ns |
| Quake III, per triangle | 70.5-72.7 ns | 69.8-81.1 ns |

Three runs each (`glfast_bench.py --before <an extracted tree of the base commit's sdk/>`). Host
nanoseconds describe this workstation, not the trial machine. Before the change the bridge was 78 % of
an immediate-mode call's cost.

## 3. What Mesa's own thread support gives, and what it does not

The directive prefers Mesa's upstream thread support in the PE build (glapi TSD and glthread on the
CiukiOS Win32 TLS), with the global lock kept only around shared bridge state, and asks to check that
the DRM side tolerates two threads.

**The DRM side does not tolerate two threads inside it:**

- **The DRM hardware lock is not an exclusion in this port.** `sdk/mesa/dri_platform.c drmGetLock` stores
  `DRM_LOCK_HELD|context` into the lock word and returns; `drmUnlock` stores 0. On Linux the lock ioctl
  blocks until the holder releases it. Every classic driver takes that lock around its command stream,
  its texture heap (the LRU lives in the shared SAREA) and its vertex buffers.
- **The family glue writes the lock word itself.** `savage.c savage_command` zeroes the lock word and
  `ctxOwner` after every ioctl so that Mesa re-emits its state (fx-q3mesa2); the r128, mach64 and
  unichrome glue do the same. With two threads this would release a lock the other thread holds.
- **The glue's own tables assume one caller**: `savage.c slots` ("WGL serializes entry"), `dri_platform.c
  devices`, `device.c` staging ("Controls of one device are serialized by its caller (WGL lock / native
  GL ownership)"), the module slot of `module.c` (`board_active`).
- **Not every module is Mesa 7.11.2.** The historical modules (Riva 128, ViRGE) are built on the Mesa 3.2
  core, which has no thread support at all; the Gallium modules are separate DLLs with their own glue.

So the bridge must go on admitting one thread at a time into Mesa and the glue. Removing that would
need a real DRM lock in the glue of every family and module kind (proposal in the report), and it is
not what costs the CPU: the cost is the bridge's per-call work (section 2), Mesa's own non-threaded
stub is two instructions (`glapi_x86.S` 96-102), and Half-Life and Quake III issue GL from one thread.

**But a non-threaded Mesa is wrong for two threads however they are serialized.** With one process-wide
current context the bridge switched Mesa's current context at every call of a thread whose context was
not the last one used (`cm_make_current` in `gl_mesa_dispatch`). `_mesa_make_current` flushes the
context it leaves (`main/context.c` 1432-1436; `context.h` 241, 255), so a thread interrupted between
glBegin and glEnd by another thread's GL call had its context flushed inside the primitive: Mesa
raises `GL_INVALID_OPERATION` ("Inside glBegin/glEnd"). Reproduced on the host with the two-thread case
of section 6 against a Mesa built without PTHREADS, as the PE build was, both on this lane's bridge and
on the base commit's bridge (370c20f90: three runs of three end with that error in the second thread's
first frame). The host suites never saw it because the host Mesa is built with PTHREADS.

**Decision:**

1. The PE build enables Mesa's own thread support (`-DPTHREADS`, `sdk/mesa/build.py`): each thread keeps
   its own current context and dispatch table once a second thread makes a context current
   (`u_current.c`), exactly the configuration every host suite already runs. No upstream source file
   changes; the platform side is `sdk/mesa/compat-pe/threads/pthread.h` and `sdk/mesa/pe_threads.c`
   (section 5).
2. The bridge keeps "one thread at a time inside Mesa and the glue" exactly as today, and stops paying
   for it on every call (section 4).

## 4. The fix

The model is Mesa's own (`u_current.c`): a lock-free single-thread fast path (`_glapi_Dispatch`) that
gives way to the safe path when another thread appears (`_glapi_check_multithread`); and Windows'
(`TEB.glTable`): the calling thread's table pointer lives in the TEB and each entry point calls through
it.

- **The armed thread.** After a locked call on its current Mesa context completes, the calling thread is
  *armed* (`context.c gl_fast_arm`; the declarations are in the new `fast.h`, included by the bridge's
  own units only: `internal.h`, shared with the native library, is unchanged, and so are that library's
  objects): its TEB field `glTable` (0xbe8; a thread-local in the host model)
  names the thread's own fast-call record (since round 2 a token checked against the record's owner
  word, section 8.3; in round 1 a pointer to the record of its context's slot), and the record points at the entry table of the
  context's module (one table per module slot, filled as entry points are first resolved;
  `mesa_extensions.c gl_fast_entries`, the cache `mesa_dispatch.inc` already kept in function statics).
- **An armed call** (`fast.h gl_fast_enter`/`gl_fast_leave`, generated into every thunk of `api.c`
  and `mesa_extensions.c`): publish `inside = 1` with a locked exchange, read the table, call Mesa's
  entry point with the caller's own arguments, clear `inside` (since round 2 with a locked exchange, section 8.5). No lock, no thread id, no
  `cm_make_current`, no cost query, no argument array, no switch. In the PE image `glVertex3f` runs about
  twenty instructions around the indirect call.
- **Revocation** (`context.c gl_fast_revoke`, called by `gl_lock` once it holds the lock): any thread that
  takes the lock, for anything, first clears the armed record's table with a locked exchange and then
  waits until `inside` is 0 (a futex wait on that word; the leaving thread wakes it when it finds its
  table cleared). So everything that runs under `GL_GUARD`
  (every WGL function, the software path, `wglShareLists`, context and drawable lifetime, presents,
  every call of a thread that is not armed) still excludes every other thread from Mesa, as before.
- **Why the armed thread's Mesa context is the right one.** Mesa's current context changes only inside
  bridge code under the lock, and since section 3 it is the thread's own. Arming happens at the end of
  an outermost locked call that made the thread's context current in Mesa (`gl_mesa_dispatch`, the
  extension thunks), and every later lock acquisition by any thread, including the armed thread
  itself, disarms it. Between arming and disarming nothing has touched the thread's current context.
- **Calls with bridge semantics are never armed calls**: glGetError (the bridge's own error word, the
  device's sticky error, the error record), glFlush and glFinish (the front-buffer present). Since
  round 2 glGetError leaves the thread armed for the calls that follow it (section 8.6). Capability
  contexts (WineD3D's probes, whose drawing calls the bridge refuses) are never armed.
- **The device's error** (`cm_cost.error`, sticky until the device is rebound) is read at glGetError
  (before and after Mesa's own answer), glFlush and glFinish, and by the swap (`gl_mesa_present`, as
  before); `wglMakeCurrent` and context deletion flush through the family's `finish`, which returns it.
  A program still gets `GL_INVALID_OPERATION` from the glGetError that follows a failed device request.
- **Readers of the binding** (`wglGetCurrentContext`, `wglGetCurrentDC`; WineD3D asks at every context
  acquisition) take the lock but keep the caller armed (`GL_GUARD_KEEP`): they touch neither Mesa nor
  the mapping.
- **The thread id** comes from `TEB.ClientId.UniqueThread` (`fs:0x24`), the value the service returns.
- **The locked path is cheaper too**: no cost query per call.

### The handshake

Caller: `xchg(record->inside, 1)`; `table = record->table`; no table: `inside = 0`, take the lock.
Revoker (holding the lock): `xchg(record->table, NULL)`; `while (record->inside) wait`.

Both exchanges are locked instructions and so totally ordered (SDM 8.2.2). If the caller's exchange
comes first, the revoker's later read of `inside` sees 1 (or 0 only after the call has ended) and
waits. If the revoker's comes first, the caller's later read of `table` sees NULL and it takes the
lock, where it blocks until the revoker releases it. In neither order are both inside. The kernel runs
one CPU today; the handshake does not depend on that.

The leaving thread clears `inside` and then reads its table; a revoker that cleared the table before
that read is woken. Round 1 cleared `inside` with a plain store and judged the remaining window (the
store still in the leaver's store buffer while the revoker's wait compares the word) too short to
matter. That was wrong on a multiprocessor: section 8.5. Since round 2 the leaving side is the same
locked-exchange handshake as the entering side, so liveness no longer depends on timing either.

### Cases checked against the previous behaviour

| Case | Before | Now |
| --- | --- | --- |
| A Mesa callback enters the bridge's lock from inside a call | recursion (`depth++`) | the thread is inside its armed call: `gl_lock` counts a nested level in the thread's record and does not wait for the lock word, which a revoker waiting for this very thread may hold; `gl_unlock` undoes it. Nothing is armed or disarmed in that state |
| ExitProcess terminated a thread inside GL; the exit thread's DLL detach calls GL | lock takeover, abandonment recorded, census skipped (fx-exitq3b) | the dead thread's `inside` stays 1: the revoker's wait takes the same takeover and records the same abandonment; a dead lock holder is handled as before |
| The ExitProcess detach itself (`GlDllMain`, census of undeleted contexts) | skipped when the lock word is held or was abandoned | also skipped when the armed record is still `inside` (a terminated thread, or this very thread when Mesa called `exit()` from inside a call, where it used to hold the lock) |
| Thread exit | `CiukiGlThreadExit` unbinds under the lock | the same; taking the lock disarms the thread |
| A thread terminated between calls while armed | nothing held | nothing held: `inside` is 0, the next locker clears the record |
| `wglMakeCurrent`, `wglDeleteContext`, `wglShareLists` naming a context current on another thread | refused / under the lock | unchanged, and the other thread is revoked first |
| The fast-call record | - | bridge memory (round 2: one per thread, held until `CiukiGlThreadExit`; round 1: one per context slot), never another thread's TEB: a terminated thread's TEB is not read |
| The 3D add-in board's module, a Gallium or historical module | per-slot entry cache, `gl_module_use_board` at each call | per-slot entry table; an armed call does not cross the module boundary functions; the board's DLL stays loaded once a context exists (`module.c gl_module_voodoo_created`) |
| Two threads rendering at once | every call under the lock, and Mesa's one current context switched (and flushed) at each change of thread | each thread's call revokes the other and runs under the lock or, in bursts, armed; each thread keeps its own Mesa context current (section 3) |

### Thread safety with two threads and two current contexts

No call of either thread runs inside Mesa, the DRM glue or the bridge's shared state while the other
is there: a thread is inside either under the lock or as the armed thread, and the lock holder has
revoked the armed thread before it proceeds. The DRM side therefore sees exactly what it saw before:
one caller at a time (section 3 lists why it needs that). What is new is that each thread's Mesa
context stays current for that thread, so a thread is never flushed inside its primitive by another.

`tests/host/test_glfast.py` runs two rendering threads with two current contexts on one device,
sharing textures, plus a third thread that reads its binding, under ThreadSanitizer: any access to the
DRM glue, the family adapter, the bridge or the mock kernel that is not ordered by the lock or the
handshake is a reported data race. Each context must keep its own state (current colour and modelview
matrix written and read back by armed calls around each frame) and receive exactly its own vertices
(`cm_cost.vertex_bytes` of the two contexts in the ratio of their polygon counts). With the revoker's
wait removed (a deliberate mutation, not committed) the same run reports data races in `u_current_set`
and `gl_fast_arm`.

## 5. Mesa's thread support in the PE build

No upstream source file changed. What changed is the configuration and the platform glue, listed in
`docs/validation/fx-mesasavage.md` ("Build configuration: Mesa's thread support in the PE profile"):

| Item | What |
| --- | --- |
| `sdk/mesa/build.py` PE flags | `-DPTHREADS` and `-I compat-pe/threads` (the native and host profiles always had PTHREADS). Selects `u_thread.h` PTHREADS, `u_current.c`'s TSD path with its single-thread fast path, `glapi_x86.S`'s PTHREADS stubs (`_glapi_Dispatch` when non-NULL, else `_x86_get_dispatch`), `DISPATCH_FUNCTION_SIZE` 32 |
| `sdk/mesa/compat-pe/threads/pthread.h` (new) | `pthread_self`: `TEB.ClientId.UniqueThread`. `pthread_key_create`/`getspecific`/`setspecific`: slots in the TEB's OpenGL client fields `glReserved1[29]` (0xb68, Wine 10.0 `winternl.h`; zero in a new thread: the kernel maps each TEB as fresh committed pages, `src/kernel/proc/win32/personality.c`). No kernel32 TLS index: in per-thread mode a GL call reads its table with one `fs:` load. `pthread_mutex_t`: a 4-byte counter, as `unsigned` was without THREADS, so no Mesa structure changes layout; the bridge's admission is the exclusion, and a mutex abandoned by a thread ExitProcess terminated inside Mesa must not block the exit thread. `pthread_once`: a flag, under the same admission |
| `sdk/mesa/pe_threads.c` (new; a unit of the classic PE recipe only, because `sdk/mesa-historical/target.py` compiles `pe_runtime.c` for the Mesa 6.5.3 modules, which have no thread support) | the three TSD functions, and `x86_get_dispatch`: `glapi_x86.S` calls `_x86_get_dispatch` by its bare name (lines 70, 83) but defines it through `GLNAME` (134), one symbol on ELF only; on COFF the call resolves to this C function with upstream's body (`pthread_getspecific(_gl_DispatchTSD)`) |
| `tests/host/test_mesa_x86asm.py` | the COFF objects are compared with the ELF objects of the same PTHREADS configuration (before: both without); that one call target is checked by name |

Consequences:

- A program whose GL calls all come from the thread that made the first context current stays on
  Mesa's single-thread path: the stub is `mov _glapi_Dispatch,%eax; test; je; jmp *off(%eax)`, one
  test and branch more than before.
- Once a second thread makes a context current, Mesa switches the process to per-thread lookups for
  good (`ThreadSafe`, upstream never switches back): each GL entry point then calls
  `x86_get_dispatch` (five instructions here) and each Mesa function fetches its context through
  `_glapi_get_context`. WineD3D programs are in this mode when the application thread created a GL
  context before the command-stream thread did. That costs a few tens of cycles a call, against the
  several hundred the bridge no longer spends.
- The i915 recipe's own `<pthread.h>` shim (libdrm_intel's mutex) is found after `compat-pe/threads/` in
  the PE profile; both define the mutex the same way. The other PE profiles that share `compat-pe/`
  (Gallium, the historical cores) do not have that directory on their path.

## 6. Tests

See `build/codex/glfast-report.md` for the commands and numbers.

- `tests/host/test_glfast.py` (new): ThreadSanitizer tier and AddressSanitizer/UBSan tier of
  `mesa_glfast.inc` on the real Mesa savage -> DRI -> WGL fixture:
  - the armed thread: 12000 immediate-mode calls make no thread-id service call (the lock makes two a
    call: this case fails on the bridge before the change); binding reads keep it armed; glFinish,
    glGetError and the swap take the lock and the next call arms again; `wglGetProcAddress` procedures;
  - two threads, two current contexts, a third reader thread; locked calls nested inside armed calls;
  - a device error raised inside an armed call is `GL_INVALID_OPERATION` at the next glGetError;
  - ExitProcess with a thread that never returns from its armed call: the exit thread's GL calls and
    the ExitProcess DLL detach return.
- `tests/host/test_mesa_wgl.py` runs the first two cases in its ordinary flow as well.
- `tests/host/test_mesa_x86asm.py`: the PE (COFF) assembly equals the upstream ELF assembly of the
  PTHREADS configuration, and the i686 replay runs through those stubs.
- `scripts/win32/opengl32.py`: the PE image builds and links with the threaded stubs and its ISA audit
  passes (`xchg` and the `fs:` loads are i386 instructions).

Round 2 added the cases `revoked`, `module`, `unwind` and `stale` and the static check of the TEB
fields (section 8.7).

Not testable on the host: the PE image's own TEB accesses (`fs:0x24`, `fs:0xb68..`, `fs:0xbe8`) run
only under CiukiOS or the lead's i386 Win32 gates.

## 7. What only the trial machine can show

Records to read after the next package (the same scenes as boot 133):

- `[3d] prof-regions pid=<hl>`: the `710`-`714` (opengl32) share of the samples, 41 % in boot 133.
- `[3d] prof64 pid=<hl>`: `gl_lock`, `gl_unlock`, `cost`, `w32_gl_dispatch`, `gl_mesa_dispatch` and
  `gl_current` (resolve with the new `opengl32.map`) must be gone from the top lists; the thunks
  (`w32_glVertex3f`, `w32_glTexCoord2f`) remain with a small count.
- `[gl] second` and `[3d] second` for Half-Life (28 fps median, p10 23 in boot 133) and Quake III.
- `rejected=0 control_errors=0`, no `[gl] mesa error=` record, exit code 0, as in boot 133.
- A Direct3D title (WineD3D: two threads make GL contexts current, so Mesa runs in per-thread mode):
  frames presented, no `[gl] mesa error=` record.

## 8. Round 2 (2026-12-06): the independent review's findings

Review: SHIP WITH FIXES on commit 0a6caafed (`docs/directives/fx-glfast.md`, "Round 2"). Each fix has
a host case that fails on the round 1 bridge (`tests/host/test_glfast.py --bridge <extracted sdk of
0a6caafed>`) or, for F1, on the round 1 tree.

### 8.1 F1: the historical PE modules compile again

`sdk/mesa/pe_runtime.c` is also compiled by `sdk/mesa-historical/target.py` (lines 176 and 250) for the
Mesa 6.5.3 ViRGE and Trident modules, which are built without thread support: no `<pthread.h>` on their
path and no `src/mapi`. Round 1 had put the PTHREADS platform side into that file. It is now a unit of
its own, `sdk/mesa/pe_threads.c`, which only `sdk/mesa/build.py _build` adds for the classic PE profile;
`pe_runtime.c` is byte-identical to the base commit again. A separate unit rather than `#ifdef
PTHREADS`: a historical core that later enables its own thread support would still have no
`mapi/u_current.h`.

### 8.2 F2: the module of a `wglGetProcAddress` procedure

The review's scenario does not occur. In `mesa_extensions.c` the name `cm_get_proc` is
`gl_mesa_current_proc` (`mesa.h` 55-59: only `mesa.c` defines `GL_MESA_IMPLEMENTATION`), which selects
the module of the calling thread's current context before it resolves (`mesa.c
gl_mesa_current_proc`: `use(gl_current())`), so the `cm_make_current` that follows and the entry point
both belong to the context's module. The case `module` shows it end to end with a second module
loaded and the boundary left on it: the procedure's first call on a primary-adapter context reaches
Mesa (the blend colour reads back) and the other module is never asked. It passes on the round 1
bridge as well.

The directive's alternative is implemented as a guard all the same: `gl_fast_arm` takes its table from
`gl_mesa_fast_entries(c)` (`mesa.c`), which is NULL unless the module boundary is on the context's
module, so an entry point resolved on another module can be neither kept nor armed whatever a later
change does to the thunks. The second half of the case `module` fails on the round 1 bridge ("an entry
point of another module was kept in the context's table").

### 8.3 F3: nothing in a thread's TEB can make another thread's record its own

Round 1 kept one record per context slot and a pointer to it in `TEB.glTable`, which only the thread
itself can clear. After FreeLibrary's detach deleted a context current on another thread
(`GlDllMain`), the slot's next context could be armed by a different thread while the first still
pointed at the record: both would take the other's `inside` for their own.

Comparing an owner id, as the review proposes, is necessary but not sufficient with per-slot records:
a stale thread that passed the comparison just before the slot changed hands would still write
`inside` into a record that is by then another thread's, and that thread would take the mark for a
call of its own. So the ownership itself changed:

- **A record belongs to a thread, not to a context slot** (`context.c fast_hold`): a thread takes a
  free record the first time it is armed and gives it back in `CiukiGlThreadExit`, under the lock.
  Revocation clears the table only. A held record is never given to another thread, so there is no
  moment at which a thread's token names a record that became someone else's.
- **`TEB.glTable` holds a token, the record's index plus one, never an address** (`fast.h`): a value
  left there by an earlier load of the DLL (FreeLibrary, then LoadLibrary, possibly at another base)
  is not dereferenced as a pointer into an image that is gone.
- **The token is the thread's record only while the record's owner word is the thread's id**
  (`fast.h gl_fast_mine`: `fs:0xbe8`, mask, one load, compare with `fs:0x24`), checked in
  `gl_fast_enter`, in the lock's nested test, in `gl_unlock` and in the revocation. A new image's
  records start without owners, so a token from the previous load names nobody's record; the next lock
  drops it.
- Sixteen records. A thread that ends without `CiukiGlThreadExit` (TerminateThread) keeps its record
  taken; a later thread with the same id finds it again. With all sixteen taken a new thread stays on
  the locked path: slower, never wrong.

The case `stale` runs the review's scenario (a thread armed on a context, FreeLibrary's detach from
another thread, the freed slot's next context armed by that other thread) and the forged token: the
stale thread must not be armed, must leave no mark, and its lock must wait for the thread that is
inside a fast call. On the round 1 bridge it fails ("a thread whose context was deleted is armed on
another thread's record").

### 8.4 F4: a fault unwound out of a fast call

A fault inside Mesa that the program's own exception handler unwinds leaves `inside` set. In round 1
the thread then ran every later call as a call "from inside" its fast call, never armed again, and
every other thread waited for good, with no record. (On the base commit the same fault left the lock
held: the faulting thread went on at full speed because the lock recurses, and every other thread
waited for good.)

- Each fast call records the frame address of its entry point (`fast.h gl_fast_enter`, one store).
- A later entry by the same thread that finds `inside` set compares frames. A call made from inside
  the fast call (a Mesa callback) runs on the same stack below that frame: it nests, as before. A call
  at or above that frame proves the fast call is no longer on the stack: the thread takes its mark
  back (`context.c gl_fast_unwound`), wakes a waiting revoker, takes the lock and arms again like any
  other thread. The comparison is made at the GL entry points (`gl_fast_enter`) and in the lock
  (`lock`, for the WGL functions).
- The next lock holder counts the lost call as an abandonment, as a dead lock owner's (no census at
  exit), and writes `[gl] fast-call unwound count=<n>` at the 1st, 2nd, 4th, 8th... occurrence: at
  most 32 lines a process. `apps/hwreport/log_schema.inc` is regenerated for the new text.

Limits, by design:

- A call made from a frame below the lost call's cannot be told from a call made inside it, so it
  runs as one (correct, on the locked path without the lock word, while other threads wait). The mark
  is taken back at the first call at or above the lost frame; a program that repeats its frame reaches
  that at the latest when it issues the same call from the same place.
- The test is sound in one direction only, the safe one: a call from inside a live fast call is never
  taken for an unwound one, because the stack grows downwards and the bridge is never entered on
  another stack while a fast call is on this one.
- A fault unwound out of a locked call (not a fast one) behaves as on the base commit.

The case `unwind` fails on the round 1 bridge ("the thread is still marked inside the call it was
unwound from").

### 8.5 F5, and the lost wake it uncovered

F5: `gl_fast_enter` reads the table before it publishes `inside`. A thread revoked between two calls
finds no table, has changed nothing, and takes the lock with no exchange to undo and no wake system
call. The handshake's read (after the exchange) is unchanged. The case `revoked` fails on the round 1
bridge ("1 wake system calls by a thread revoked between calls").

With that wake gone, the two-thread case hung on the host in four of about 150 runs (at runs 1, 7, 8
and 13 of five series; AddressSanitizer tier; thread stacks and record state captured under gdb: the revoker asleep in
`gl_fast_revoke` on a record whose `inside` was 0, nobody armed). The cause is the liveness window
section 4 described and round 1 dismissed: the leaving thread cleared `inside` with a plain store and
then read its table. On a multiprocessor the store can still be in that CPU's store buffer when the
revoker, having cleared the table after the leaver read it, reads `inside`, sees 1 and its wait
compares the word (SDM vol. 3A 8.2.2: a load may be reordered with an older store to a different
location). The revoker then sleeps on a flag that is cleared with no wake to follow. Round 1 survived
it only because the revoked thread's next call made the "futile" wake of F5.

Fix: `gl_fast_leave` clears `inside` with a locked exchange and then reads the table, the mirror of the
entering side. Either the leaver sees the revocation and wakes, or the revoker's exchange came later
and it reads `inside` clear. After the fix: 3000 runs of the two-thread case under AddressSanitizer
and 300 under ThreadSanitizer without a hang. Cost on the host: bridge overhead per immediate-mode
call 2.9-3.0 ns against 2.4-3.3 ns for the round 1 bridge in the same session (three runs each), with
the owner comparison and the frame store included.

On CiukiOS today (one CPU) the plain store could not lose a wake; the locked exchange is kept because
the handshake must not depend on that.

### 8.6 F6: WineD3D's `checkGLcall` is active in this build

- `checkGLcall(A)` is compiled in unless `WINE_NO_DEBUG_MSGS` is defined (`wined3d_gl.h` 401-411). No
  build script or patch of this repository defines it (`scripts/win32/wine_upper.py`,
  `scripts/win32/wine_d3d.py`, `third_party/wine/patches/`).
- Its condition in Wine 10.0 is `ERR_ON(d3d) && !gl_info->supported[ARB_DEBUG_OUTPUT]`. (The
  multithreaded command stream is not part of it in 10.0.)
- `ERR_ON(d3d)` is true: every channel starts with flags 0xff and CiukiOS's
  `__wine_dbg_get_channel_flags` (`sdk/win32/ntdll/wine_debug.c`) answers `flags & 7`, that is FIXME,
  ERR and WARN on, TRACE off. The text is discarded (`__wine_dbg_output`), the classes are not off.
- Mesa 7.11.2 has no `GL_ARB_debug_output` (not in `src/mesa/main/extensions.c`).

So `wined3d_check_gl_call` calls glGetError at each of its sites (77 in `context_gl.c`, 83 in
`ffp_gl.c`, 65 in `glsl_shader.c`, 42 in `texture.c`...), usually after every GL call or small group.

**What that cost, measured.** `glfast_bench.py` now also times one state call followed by glGetError
(`host_ns_per_checked_call`; host nanoseconds, i686 code, as section 2):

| Bridge | checked call (glColor4f + glGetError) | the same call unchecked |
| --- | --- | --- |
| base 370c20f90 | 59.4-61.7 ns | 31.5-31.9 ns |
| round 1 (0a6caafed) | 71.3 ns | 5.4 ns |
| round 2 before the change below | 76.1-78.1 ns | 6.1-6.2 ns |
| round 2 | 52.9 ns | 6.1 ns |

The review took the checked pattern for "not a regression against the base". On the host it was one:
glGetError takes the lock, taking the lock disarmed the caller, so the call after each check was a
locked call as well, and the pair cost about a quarter more than before fx-glfast. A Direct3D title
would have run slower in the bridge than on the base.

**Change (the bridge only; nothing in WineD3D):** glGetError is still always a locked call, but it now
leaves the thread armed like any other call on its current context (`mesa.c gl_mesa_dispatch`, one
line at the end). The argument is the one of section 4: the call ran under the outermost lock on the
thread's current context, current in Mesa, and nothing after it changes Mesa's current context or the
module boundary. glFlush and glFinish may present and still do not arm. The armed-thread case checks
it (the ten polygons after a glGetError make no thread-id service call) and fails without the line.
A checked call is now about 12 % cheaper than on the base instead of 27 % dearer; the locked
glGetError itself (about 47 ns: the lock, the context lookup, the device's error read before and
after Mesa's answer) is what remains.

Also seen, not changed: with FIXME, ERR and WARN on, every `WARN`/`FIXME`/`ERR` statement that WineD3D
reaches formats its text before `__wine_dbg_output` discards it.

### 8.7 F7 and the tests

`struct w32_teb` (`sdk/win32/include/w32/ntdll.h`) names `glReserved1[29]`, `glReserved2`,
`glSectionInfo`, `glSection` and `glTable`, with offset asserts for 0xb68 and 0xbe8 beside the
existing ones; `context.c` asserts `fast.h`'s two literal offsets against the structure in the PE
build, and `test_glfast.py` checks the literals of `pe_threads.c`, `compat-pe/threads/pthread.h` and
`fast.h` against it (the Mesa units cannot include the Win32 runtime's header).

`tests/host/test_glfast.py`, both sanitizer tiers, now runs: `threads` x5, `error`, `exit` x3,
`revoked` (F5), `module` (F2), `unwind` (F4), `stale` x3 (F3), and the static TEB check (F7). Each
case's output goes to a file capped at 8 MiB and each run is limited to 300 s. `--bridge PATH` runs the
same cases against another revision's bridge.

