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
   changes; the platform side is `sdk/mesa/compat-pe/threads/pthread.h` and `sdk/mesa/pe_runtime.c`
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
  points at the fast-call record of its context's slot, and the record points at the entry table of the
  context's module (one table per module slot, filled as entry points are first resolved;
  `mesa_extensions.c gl_fast_entries`, the cache `mesa_dispatch.inc` already kept in function statics).
- **An armed call** (`fast.h gl_fast_enter`/`gl_fast_leave`, generated into every thunk of `api.c`
  and `mesa_extensions.c`): publish `inside = 1` with a locked exchange, read the table, call Mesa's
  entry point with the caller's own arguments, store `inside = 0`. No lock, no thread id, no
  `cm_make_current`, no cost query, no argument array, no switch. In the PE image `glVertex3f` runs about
  twenty instructions around the indirect call.
- **Revocation** (`context.c gl_fast_revoke`, called by `gl_lock` once it holds the lock): any thread that
  takes the lock, for anything, first clears the armed record's table with a locked exchange and then
  waits until `inside` is 0 (a futex wait on that word; the leaving thread wakes it when it finds its
  table cleared). The thread's own TEB pointer is cleared too. So everything that runs under `GL_GUARD`
  (every WGL function, the software path, `wglShareLists`, context and drawable lifetime, presents,
  every call of a thread that is not armed) still excludes every other thread from Mesa, as before.
- **Why the armed thread's Mesa context is the right one.** Mesa's current context changes only inside
  bridge code under the lock, and since section 3 it is the thread's own. Arming happens at the end of
  an outermost locked call that made the thread's context current in Mesa (`gl_mesa_dispatch`, the
  extension thunks), and every later lock acquisition by any thread, including the armed thread
  itself, disarms it. Between arming and disarming nothing has touched the thread's current context.
- **Calls with bridge semantics are never armed calls**: glGetError (the bridge's own error word, the
  device's sticky error, the error record), glFlush and glFinish (the front-buffer present). Capability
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

The leaving thread stores `inside = 0` and then reads its table; a revoker that cleared the table
before that read is woken. On a multiprocessor a revoker could in principle sleep on a value the
leaver's store buffer has not yet committed while the leaver has already read a non-NULL table; the
futex compares the word in the kernel, long after such a store has drained, and waits permit spurious
wakes. This affects liveness only, never exclusion, and cannot occur on one CPU.

### Cases checked against the previous behaviour

| Case | Before | Now |
| --- | --- | --- |
| A Mesa callback enters the bridge's lock from inside a call | recursion (`depth++`) | the thread is inside its armed call: `gl_lock` counts a nested level in the thread's record and does not wait for the lock word, which a revoker waiting for this very thread may hold; `gl_unlock` undoes it. Nothing is armed or disarmed in that state |
| ExitProcess terminated a thread inside GL; the exit thread's DLL detach calls GL | lock takeover, abandonment recorded, census skipped (fx-exitq3b) | the dead thread's `inside` stays 1: the revoker's wait takes the same takeover and records the same abandonment; a dead lock holder is handled as before |
| The ExitProcess detach itself (`GlDllMain`, census of undeleted contexts) | skipped when the lock word is held or was abandoned | also skipped when the armed record is still `inside` (a terminated thread, or this very thread when Mesa called `exit()` from inside a call, where it used to hold the lock) |
| Thread exit | `CiukiGlThreadExit` unbinds under the lock | the same; taking the lock disarms the thread |
| A thread terminated between calls while armed | nothing held | nothing held: `inside` is 0, the next locker clears the record |
| `wglMakeCurrent`, `wglDeleteContext`, `wglShareLists` naming a context current on another thread | refused / under the lock | unchanged, and the other thread is revoked first |
| The fast-call record | - | bridge memory (one per context slot), never another thread's TEB: a terminated thread's TEB is not read |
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
| `sdk/mesa/pe_runtime.c` | the three TSD functions, and `x86_get_dispatch`: `glapi_x86.S` calls `_x86_get_dispatch` by its bare name (lines 70, 83) but defines it through `GLNAME` (134), one symbol on ELF only; on COFF the call resolves to this C function with upstream's body (`pthread_getspecific(_gl_DispatchTSD)`) |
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
