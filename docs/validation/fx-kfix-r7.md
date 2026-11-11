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
