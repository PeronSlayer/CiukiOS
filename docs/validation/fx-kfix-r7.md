# fx-kfix-r7: fixes for the round-7 kernel cross-review

Input: the lead's cross-review of the round-7 kernel changes (3 P1, 6 P2;
the P0, the NetBIOS post trampoline operand, was fixed in `0dd74b88f`).
Base: the integration branch at `0dd74b88f`. All DOS behaviour here is the
Windows 98 behaviour of DOS sessions (V86 virtual machines under the VMM),
not Windows NT NTVDM. Every finding was confirmed in the code first, fixed
at its root, given a host regression that fails on the old code, and its
defect class was audited nearby.

## Sources

- IBM NetBIOS 3.0 command set (LAN Technical Reference, NetBIOS chapter) as
  `src/kernel/net/netbios.h` lists it; Microsoft `nb30.h` (NCBENUM 37h,
  NRC_ILLCMD 03h for an undefined command). The private 7Dh/7Eh codes are
  CiukiOS's own (`CIUKI_NETBIOS_PRELOAD`, `CIUKI_NETBIOS_RESOLVE`, fx-bc-net7,
  fx-bc-nw6).
- Wine `server/named_pipe.c` (master, read 2026-11-12 through the GitHub
  mirror `github.com/wine-mirror/wine`): `FSCTL_PIPE_DISCONNECT` calls
  `pipe_end_disconnect(..., STATUS_PIPE_DISCONNECTED)`, which completes the
  pending reads (`async_wake_up(&pipe_end->read_q, status)`) and terminates
  the pending writes (`async_terminate(async, status)`); `pipe_server_destroy`
  does `if (!--pipe->instances) unlink_named_object(&pipe->obj)`: a pipe name
  leaves the namespace with its last instance, whatever waiters hold.
- Intel SDM Vol. 3B 18.2.4 (DR7 L0-L3, R/W=00 instruction execution, LEN=00)
  and 18.3.1.1 (an instruction breakpoint is a fault taken before the
  instruction executes; RF suppresses it on the restart). In V86 mode the
  compared linear address is CS*16+IP before paging.
- FreeDOS kernel 2043 (`third_party/freedos/kernel-master/kernel`):
  `entry.asm` `reloc_call_low_int25_handler`/`int26` end with `retf`
  ("Bug-compatibility with MS-DOS ... leave the original flag image on the
  stack"); `int2f.asm` ends AH=11h with `retf 2`; `entry.asm`
  `reloc_call_cpm_entry` (CALL 5) rebuilds an INT 21h frame and returns
  through the INT 21h handler's `iret`, so CALL 5 is not a RETF return (the
  review's example was checked against the source); `procsupt.asm` reaches
  an application's INT 23h handler through a RETF into an `INT 23h`
  instruction it builds on the stack, which traps.
- Ralf Brown's Interrupt List, INT 25h/26h: "the original flags are left on
  the stack".
- `docs/validation/fx-bc-dos2.md` and `fx-bc-dos3.md` (Protected: the
  Windows 98 Resource Kit ch. 25 system-area protection and the Windows 95
  parameter validation of the calls the system serves).
- CiukiOS `src/kernel/proc/uaddr.c` `ua_pin`: `wait_metadata` sleeps while
  another task's protection transaction covers the range, `resolve_page`
  can page in, and the pin loop calls `kpreempt_point` every 16 pages.

## Findings, fixes and decisions

### P1-1 NetBIOS INT 5Ch accepted the private engine commands

Confirmed: `dosvm_netbios_call` passed any command byte to `nb_submit`; an
NCB 7Dh with length 0 reached `do_preload`, which cleared the machine-wide
name cache including the #PRE entries; 7Eh reached the resolver.

Fix, in two layers:
- The engine requires `nb_request.privileged` for NB_RESOLVE and NB_PRELOAD,
  else NB_ILLCMD. Only `netbios_user` (the /dev/net path, after its
  administrator check for NB_PRELOAD) sets it.
- The DOS bridge accepts only the IBM NetBIOS 3.0 / VNETBIOS command set
  (`dos_command`) and answers anything else NB_ILLCMD in AL and the NCB,
  before opening an environment or submitting.
- Class: Win32 `Netbios()` (netapi32) also passed 7Dh/7Eh through to the
  kernel; it now refuses them at once with NRC_ILLCMD (for ASYNCH too), as
  for any undefined nb30.h command. libciuki and wsock reach the services
  directly through `NET_NETBIOS` and are unaffected.

### P1-2 Named-pipe read/write checked the ring before a blocking pin

Confirmed: `npipe_read` computed `n` from the ring, then `ua_pin` (which can
sleep), then copied `n` bytes and did `bytes -= n`; `npipe_write` checked
the free space, then pinned, then copied.

Fix: the read pins its whole window (at most one ring, 64 KiB) before the
readiness loop, as `channel_pipe_rw` does, so every check and the copy run
with no yield between them. The write keeps the next chunk's source pinned
across the checks; whenever it has to pin a new chunk it goes back to the
top of the loop and checks everything again.

### P1-3 Peek used a borrowed pipe across a blocking pin

Confirmed in `npipe_peek` and `npipe_peek_anonymous`: the description came
from `desktop_fd` without a reference, the pin could sleep, a CloseHandle of
the last handles freed the pipe, and the copy read freed memory.

Fix: both peeks take the operation reference (`npipe_begin`, which also
gives the thread's cleanup the pin), pin, and only then look at the pipe.
Class audit: `channel_recv` had the same order (pin, then retain); it now
retains first and re-checks the endpoint after the pin. `channel_pipe_rw`,
`channel_send`, the Win32 file paths and `WriteProcessMemory` already pin
or retain first.

### P2-1 Protected pages stayed open after a far-RET return

Confirmed: the pages close when a return to application code traps (the
kernel's IRET with VME off). K2043's INT 25h/26h end with RETF and INT 2Fh
AH=11h with RETF 2, which do not trap. Under VME, INT 25h/26h were not even
intercepted, so the pages were opened by a fault and the entry was unseen.

Fix (dosvm_protect.inc):
- At every DOS entry from application code the caller's return CS:IP (the
  frame the INT pushed) is recorded in a small list (8, oldest dropped).
- While the pages are open, the newest return point is an instruction
  breakpoint in a debug-register slot no DPMI watchpoint or return
  checkpoint uses (`dpmi_reload_debug`, kept out of `d->dpmi.dr7` so the
  DPMI fast paths and the client's DR6 view do not change). The worker
  switch loads it for a VM without a DPMI client too.
- The #DB (V86, before the application's first instruction) closes the
  pages and completes that call; a trapped return (IRET) completes the
  newest matching call and any newer one (a termination or abort that
  never returned). Closing always disarms the breakpoint.
- While Protected is armed, the DOS vectors 20h-2Fh trap under VME too, so
  every DOS entry from application code is seen.
- Not covered, recorded: a kernel entry that is not an INT (a far call into
  kernel code; in K2043 CALL 5 returns through IRET and the NLS upcase
  routine writes nothing) has no known return point; such a call opened by
  a fault still closes at the next trap. When all four debug slots belong
  to the client, the return is not armed (`return_unarmed` in the stats).

### P2-2 The Protected INT 21h buffer check missed the A20 wrap

Confirmed: `dos_unified_user_write` compared the raw `seg*16+off`, so
FFFF:0DA0 (100D90h) passed although with A20 off it is D90h, kernel data.

Fix: `struct dos_unified` keeps `a20_off` (set by `dosvm_set_a20` and at
creation); the check also tests the part of the range inside
100000h-10FFFFh as the low range it reaches; 64-bit ends avoid overflow
for protected-mode linear addresses. This covers the INT 21h provenance
check, the DFV2 IFS output buffers (`ugwr`) and the fast 3Fh path.

### P2-3 Protected missed VMM-served writes (DPMI reads, NCBs and more)

Confirmed: a DPMI client's 3Fh buffer was written by the translation (TLB
copy-back, the fast read, or a direct low buffer reached through a selector
over kernel data) without a refusal; the comment in `dos_file_vm.c` said
otherwise. NCB and buffer writes of INT 5Ch had the same gap.

Fix: `dosvm_user_buffer(v, linear, bytes)` (dosvm_protect.inc): with
Protected armed, a buffer a VMM service writes for its caller may not reach
the DOS system ranges (directly or through the A20 alias) when the caller
is application code. Provenance is the service's frame: the code at CS:IP,
or for an F000h stub the return address its INT or far CALL left at SS:SP;
code on the kernel's stack runs for DOS; a DPMI client is always an
application. `dosvm_client_buffer` applies the range check to structures a
DPMI client owns whoever is running (0300h-0302h and real-mode callback
register structures). Sites:
- DPMI INT 21h translation: every output buffer (`xl_range` with XB_OUT),
  so 3Fh and all other outputs are refused with AX=5 before DOS runs;
- DPMI 0300h-0302h and callback register structures;
- NetBIOS NCB and data buffers (NB_BADDR), IPX ECB/fragment pins;
- every output structure through `vm_buffer` (VBE info, E820, EMS
  structures), EMS 5700h/5701h and XMS 0Bh moves (`dosvm_copy_region`, the
  destination and, exchanging, the source);
- INT 13h hard-disk and floppy read buffers, the 48h parameter table and
  the DAP update, floppy controller DMA into memory;
- INT 33h 16h (save state), INT 2Fh 1705h (clipboard data), INT 10h output
  buffers (1009h, 1017h).
The VMM's own stores (interrupt frames on the interrupted stack, the SDA,
SFTs, the NetBIOS post frame) never ask. Refusals are counted
(`protected_pages_stats ... refused=`) and the first eight logged as
`[dosvm] protected_refused vm=... source=service|client linear=...`.

### P2-4 A wait-mode NCB busy-looped

Confirmed: the poll stub (STI / INT FEh / JNZ) trapped continuously and only
yielded with `kpreempt_point`.

Fix: the bridge's completion calls a new `ops.wake`; the glue wakes the VM
(`dosvm_idle_wake`). The poll handler samples the idle event count before
testing the NCB and, when it is still running, blocks like HLT
(`dosvm_idle_block`: until an event after the sample, a virtual IRQ or the
PIT deadline); outside an interruptible point it only yields as before.
Posted (no-wait) completions also wake an idle VM, so a post routine runs
at once.

### P2-5 A writer from an earlier connection streamed into the next one

Confirmed: a server write blocked across DisconnectNamedPipe, a new listen
and a new client saw CONNECTED again and streamed the rest of its message
into the new connection's ring (`msg_open` underflowed); `npipe_wait.generation`
was never set.

Fix: every operation records the connection generation at its start
(`npipe_begin`); the wait condition, the read and write loops end it when
the generation changes (the write returns what it moved, a read
ENOTCONN), as Wine completes pending I/O with STATUS_PIPE_DISCONNECTED; the
streaming cleanup touches the ring only for its own connection.

### P2-6 A name kept only by WaitNamedPipe waiters reused stale settings

Confirmed: `npipe_name_put` kept a name with no instances while waiters
held it, so a new CreateNamedPipe inherited its mode, maximum, quotas,
timeout and failed FILE_FLAG_FIRST_PIPE_INSTANCE.

Fix: as Wine's `unlink_named_object` at an instance count of 0, the name
leaves the namespace at once; the waiters keep the detached record and free
it; their wait ends with ENOENT (existing CiukiOS behaviour; Wine leaves
such a waiter to its timeout). A new CreateNamedPipe starts a fresh name.

## Regressions (each fails on the old code)

- `tests/host/net/dosvm_netbios_test.c`: DOS NCB 7Dh/7Eh (wait and no-wait)
  answer 03h and never reach the engine; an unprivileged engine request
  refused; the #PRE name still resolves; the completion wakes the waiting
  VM. `tests/host/net/netbios_test.c`: unprivileged NB_PRELOAD/NB_RESOLVE
  refused. `tests/host/net/netapi32_test.c`: Netbios 7Dh and 7Eh|ASYNCH
  give NRC_ILLCMD without a kernel call.
- `tests/host/proc/npipe_test.c` `npipe_races`: a blocking pin is modelled
  with another task's mutation pin over the buffer (uaddr.c
  `wait_metadata`); the hook runs a second thread while the call waits.
  Seven sections each fail on the old `channel_npipe.inc` (read vs
  disconnect, read vs a second reader, write vs a second writer, peek and
  anonymous peek vs close: heap-use-after-free, the reconnect during a
  streamed write, the recreate of a waiter-held name) and one on the old
  `channel.c` (receive vs close: heap-use-after-free).
- `tests/host/dosvm_protect_test.inc`: INT 25h ending with RETF on the CPU
  model (the return breakpoint closes the pages, the later store stops the
  VM); DOS vectors intercepted under VME once armed; provenance, A20 alias,
  EMS/XMS moves and `vm_buffer`; a DPMI client's 3Fh into kernel data
  refused with AX=5 before DOS runs. Mutation-checked: removing the return
  record, the VME intercept, the `xl_range` check or the copy-region check
  each fails the fixture.
- `tests/host/dos/unified_binding_test.c`: FFFF:1330 refused with A20 off,
  accepted with A20 on; a range crossing 1 MiB checked on both sides; the
  INT 21h provenance check refuses the wrapped buffer.

## Hardware and QEMU evidence still needed

On an image with Protected enabled for a program (PIF Memory, Protected):
- INT 25h/26h (for example `CHKDSK` or a disk utility reading sectors) must
  not stop the VM; `[dosvm] protected_pages_stats` must show
  `return_hits` > 0, `violations=0`, `return_unarmed=0`;
- a DPMI game's file reads (DOOM under DOS/4GW) must run with `refused=0`
  and no `protected_refused` record;
- NetBIOS: a DOS NetBIOS program waiting on a RECV must leave the CPU
  (`vm_perf` idle blocks rising, no 100 % worker during the wait); a DOS
  NCB 7Dh must answer 03h and `NBTSTAT -c` must still list the #PRE names.

## fx-kfix2: the review P2 residuals (2026-11-12)

Input: the lead's cross-review of this directive (P2-1 fixed by the lead in
`42e34e54b`, DPMI reset/activate reload the debug registers). Protected off
(the default) changes nothing: every new path starts with `wp.armed`, and
the #DB change only adds the client's watchpoint delivery to the branch
that exists while Protected's return breakpoint is armed.

Sources:
- Intel SDM Vol. 3B 18.2.3 (DR6: B0-B3 can be set together for the
  breakpoints that matched at one instruction; BS is an independent cause)
  and 18.3.1.1 (instruction breakpoint faults, RF).
- FreeDOS kernel 2043 `kernel/entry.asm` `reloc_call_low_int25_handler`:
  switches to the DGROUP `disk_api_tos` stack before its first store and
  ends with `retf` (the original flag image stays on the stack); a TSR that
  hooks the vector reaches it with PUSHF / CALL FAR, which does not trap.
- Wine `dlls/kernelbase/sync.c` `PeekNamedPipe` (master, read 2026-11-12):
  FSCTL_PIPE_PEEK into a heap `FILE_PIPE_PEEK_BUFFER` of the declared size,
  then `memcpy( out_buffer, buffer->Data, count )` with `count` the bytes
  the peek returned. The caller's buffer is written only for those bytes.

### P2-2 A client watchpoint in the same #DB as the return breakpoint

`dosvm_protect_debug` now clears only its own B-bit in the caller's DR6
(before closing, since closing moves the slot) and the branch passes the
rest to the client path that the ordinary V86 #DB uses
(`v86_client_watch`: `dpmi_debug_status`, `dpmi_watch_hits`, RF for an
execute watchpoint), then handles BS as before. Regression:
`test_protect_paths` (dosvm_protect_test.inc), a client execute watchpoint
in slot 0 on the return point, one #DB with both bits: the pages close and
`watch[0].hit` is set (0B02h). The old branch left it clear.

### P2-3 A TSR that hooks INT 25h/26h (or any DOS vector)

The return point is noted at the trapped INT itself: `interrupt_service`
calls `dosvm_protect_int` for vectors 20h-2Fh when the INT's return CS:IP
is application code (the vectors trap while Protected is armed, also
under VME). The note (`wp.int_ret`) becomes a return record when the pages
next open for system code from closed: a DOS entry (when the entry did not
record the same point itself) or a system write fault (`wp_open`). So
PUSHF / CALL FAR from a TSR into DOS, DOS's RETF to the TSR and the TSR's
RETF to the application end at the return breakpoint, whatever handler the
IVT names. Records committed this way are marked (`ret_fault`); when the
pages close at application code that is not the newest return point (DOS
IRET back into a TSR that hooked INT 21h), the marked record goes back to
`int_ret` instead of piling up, so it is reused if the hook calls DOS
again and dropped when the application resumes at it. Regression:
`test_protect_cpu_tsr` on the CPU model: an application TSR hooks INT 21h
(chains, DOS IRETs into it) and INT 25h (chains, DOS and the TSR RETF);
nothing piles up after INT 21h, and after INT 25h the breakpoint closes the
pages at the application's first instruction, so its later store stops the
VM. The old code left the pages open and the store landed.

Not claimed (residual): an application handler that DOS calls in the
middle of a call (INT 24h) and that itself issues a DOS vector INT served
by a TSR without DOS leaves that INT's point noted; DOS's next store then
arms it instead of the outer call's. The outer call still closes at its
IRET; only an outer call that returns with RETF (INT 25h/26h, which do not
call INT 24h in K2043) would leave the pages open until the next trap.

### P2-4 PeekNamedPipe pinned its whole window

`npipe_peek` and `npipe_peek_anonymous` take the operation reference first
(as fx-kfix-r7), look at the pipe, and pin only the bytes they will copy;
an empty pipe pins nothing. The pin can block, so the checks run again
after it, and if more data arrived than the pin covers they pin again
(the count only grows, bounded by the window). `npipe_read` keeps its
full-window pin (NtReadFile's ProbeForWrite, `channel_pipe_rw`).
Regression: `npipe_peek_window` (tests/host/proc/npipe_test.c): a 4096-byte
declared buffer whose last 4 bytes end the mapping peeks an empty pipe and
4 bytes of data without a fault (old code: EFAULT), re-pins when data grows
while the pin waits, and the anonymous pipe behaves the same.

Mutation checks (each fails the fixture): the #DB branch without the
client delivery (P2-2); `interrupt_service` without `dosvm_protect_int`,
and `wp_open` without the commit (P2-3: the application's store lands);
the peek test against the old `channel_npipe.inc` (P2-4: EFAULT on the
empty pipe).

### P2-5 Not claimed: a stack-switching INT 13h hook (Protected on only)

A SMARTDRV-style TSR that hooks INT 13h and switches to its own stack hides
the DOS caller: `wp_caller_class` sees application code on an application
stack, so DOS's own sector read into its buffers through that TSR is
classified as an application request into the system area and refused
(INT 13h error 09h). This matches the design: such a TSR already writes
the system area from application code on its cache hits, which Protected
refuses anyway. Programs that need such a cache run without Protected.

### P2-6 Note only

`xl_range` (XB_OUT, `dpmi_dos.c`) checks the declared output window (64 or
128 bytes for 47h/60h), not the bytes DOS writes; only a client buffer that
ends right at a system range is refused early. Left unchanged: the written
length is known only after DOS runs, so a fix is not trivial.
