# fx-dosvm-beta1: DOS VM defects from the Beta calibration (343a6682)

Research and implementation: 2026-10-30/31, directive
`docs/directives/fx-dosvm-beta1.md` (in git history). Host evidence only; the lead reruns the
titles on QEMU. The implementation report with the exact commands is
`build/codex/fx-dosvm-beta1-report.md`. These are Windows 98 V86/DPMI
sources; nothing here is inferred from Windows NT NTVDM.

## 1. A slow DOS read never becomes INT 24h

Evidence: Shadow Warrior `f6cf25f5` (host loaded) and the quiet rerun
`71d79b43`: a 4-byte read deep into SW.GRP (26,056,769 bytes on the VM's
private C:, FAT16, 2 KiB clusters) walked 12,144 FAT links, was cut by the
2 s query budget (`DOS_FILE_BUDGET_US`, `dos_unified_ifs.c request()`) with
`-VFS_ETIMEOUT` (-205) and raised INT 24h "Read fault" (DOS error 30).

Sources:
- Windows 98 Resource Kit, local `build/rskt/wrkc10_7.htm` ("File System
  Management"): IFSMGR receives every INT 21h and the file system driver
  issues the low-level I/O through IOS. No elapsed-time limit belongs to
  that path; a slow disk delays the call (our reading, not a measured
  Windows 98 figure).
- Ralf Brown's Interrupt List, [INT 24h](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-4112.htm)
  and [HelpPC INT 24](https://people.cs.nycu.edu.tw/~lwhsu/course/os/helppc/int_24.html):
  DOS calls the critical error handler on serious, usually hardware, errors;
  its DI codes 00h-0Ch are device and media conditions. Elapsed time is not
  among them.
- CiukiOS native file calls run with deadline `UINT64_MAX` and cancellation
  only (`src/kernel/proc/syscalls_file.c`).

Decisions:
- Guest requests have no wall-clock budget; storage scopes under them
  inherit it. `-VFS_ETIMEOUT` from an internal bounded wait is replayed
  (as Retry), never INT 24h; a read never returns a short count for it.
  `docs/design/unified-dos-contract.md` records this amendment.
- The cost itself: the private C: is a logical provider with no block cache
  in front of FAT, so `fat.c` made one provider call per chain entry.
  The provider device now keeps its last two FAT sectors read
  (`struct blkdev_fat_window`, a seqlock per slot, invalidated by every write
  through the volume and by the provider's own raw writes). The host model
  of the 26 MB file at 2 KiB clusters, cold after a remount: 12,723 chain
  steps cost 12,723 FAT provider reads (2,099 model ms at 165 us each, the
  QEMU per-link figure) before, 50 reads (8 model ms) after.
- fx-fatwindow (2026-10-31): embedding the window in every `struct blkdev`
  (116 to 1,204 bytes on i686) grew the kernel BSS by 173 KiB and the image
  panicked in `vmm_init()` ("no page for kernel table"). The device now
  holds only a pointer and the write counter (124 bytes); the
  `dos_file_volume` that mounts the logical provider allocates the window,
  attaches it for the mount's lifetime and frees it when the mount ends.
  Other logical providers read FAT directly, as before.
- "Low disk space" in `f6cf25f5` was correct and concerns the desktop C:
  (the 511 MiB system volume), not the VM's C:. The image had 128.1 MiB free;
  the run staged SW's tree (about 28 MB) and the VM's C: journal grew to
  57.7 MB committed (59.4 MB file), leaving 23.9 MiB at the end. The notice
  fired when the journal reached about 32 MB, the point where free space
  crosses the KB Q191824 threshold for volumes up to 512 MiB (10%, 51.1 MiB;
  `docs/design/low-resource-warnings.md`).

## 2. IRQ 0 keeps its rate during software interrupts

Evidence: Keen 4 `b2c2b47c`/`cb99e57e`: `perf_cost cause=rm_int` about
30,500 exits (0.76 s) per 2 s window and about 80 IRQ 0 per second against
id's 560 Hz. fx-irq0poll counted trapped I/O time in the PIT timeline; the
monitor's time retiring INT n, IRET and PUSHF/POPF/CLI/STI was still
missing, so the PIT ran at the native fraction of real time.

Sources: the fx-irq0poll set (Intel 8254 order 231164-005: the counter
clock is independent of the CPU's instruction stream; Microsoft enhanced-mode
DDK `Get_VM_Exec_Time`: VM execution time includes the VMM's work for the
VM), `docs/validation/fx-irq0poll.md`.

Decision: a trap that retired a software interrupt or a flags instruction
(V86), or a protected-mode software interrupt, counts toward the PIT
timeline like trapped I/O (`perf.soft_valid`, task clock, parking and HLT
rules unchanged). The serial `[dosvm] perf_cost` row of each 2 s window now
also names the window's hottest software interrupt and the IRQ 0 deliveries
(`path= vector= ax= calls= vector_us= irq0=`); the disk record
`group=vm_perf_vector` gains `ax=`. A separate serial row per window would
exceed the f1-86 four-VM stalled-drain budget (`contention_budget_test.c`:
253 of 256 boot-log records before, 257 with one more row per VM), so the
fields ride on the existing row. Host model, INT 33h AX=0003h loop, 25 us per
trap, 12 us of native work: 77 IRQ 0 per modelled second before, 559 after,
in all six delivery routes; the row reads `cause=rm_int ... path=int
vector=33 ax=0003 calls=11366 ... irq0=559`.

## 3. Keyboard bytes reach the guest once, in order

Evidence: Raptor `a59b7246` and Terminal Velocity `1ffafeeb` (the run
directories were removed before this work; only the directive's excerpts
remain).

Sources:
- [DOSBox Staging intel8042.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/input/intel8042.cpp):
  a read of port 60h with no new byte returns the previous byte; the next
  keyboard byte is transferred only after `PortDelayMs` (0.3 ms, "20-30 kHz
  serial clock and 11 bits/byte") and then raises IRQ 1.

Defects found in the model and fixed:
- A handler that read port 60h twice (or chained to the ROM INT 9) took the
  next queued byte on its second read. The output buffer now keeps a byte
  read inside its IRQ 1 handler until the handler returns
  (`dosvm_kbd_settle` at the next delivery point); outside a handler the next
  byte loads at once, as before.
- The ROM INT 9 translates the byte in the data register once, also behind a
  game handler that already read it.
- A focus or full-screen change flushed bytes the guest had not read; they
  now stay queued ahead of the held keys' breaks. Only the guest's keyboard
  reset (F5h/FFh) empties the buffer.
- Keys typed during a full-screen display transaction (mode set, park,
  return to the window) were dropped; they are now queued for the VM.

Records: `[dosvm] kbd ... events queued in60 in64 repeats int9 irq1=raised/
delivered/done pending obf consumed wait_ms data handler irr isr imr vif pm
drops flushed`, at most one per 2 s window, when keys move or a byte waits
unread for 500 ms. The Terminal Velocity "never reads 60h" case is not
reproduced here; the record names the blocker (masked, in service, IF clear
or no handler) on the next run.

## 4. Duke Nukem 3D: IRQ 7 left in service

Evidence: `7821e95f` and the earlier `009bb1cf` (`build/codex/evidence` of
fx-dpmiconf): `[dpmi] fail fn=000b bx=0` and `fn=0001 bx=024f cx=8`, then
`irq_wait irq=7 ... depth=2 pc=f000:0102 ax=0e3a isr=0080`.

Findings (static reading of the bound DOS/4GW in DUKE3D.EXE, read-only):
- The 0001h call with CX=8 is DOS/4GW's selector sweep (file offset 93A4h):
  for every LDT selector absent from its bitmap snapshot it calls 0001h and
  ignores CF, eight per bitmap byte. A 0100h DOS-memory selector (audiolib's
  interrupt stack) is refused there, as the DPMI 0.9 specification requires
  ("descriptors not allocated by function 0000h should never be freed by
  this function"; 0100h: "never modify or deallocate").
- The 000Bh on selector 0 is its register dump reading a null FS/GS; 0.9
  says 000Bh "will fail if the selector specified in BX is invalid or
  unallocated".
- `AX=0E3Ah` is ':' from DOS/4GW's "exception %02Xh (%s) at %X:%08lX".
  Together: an exception inside the game's IRQ 7 path, before its EOI;
  DOS/4GW reported it and the client ended inside the handler. No EOI is
  invented (a VM's unacknowledged virtual IRQ stays in service under VPICD).

Records added: `[dpmi] exception ... n error cs eip ss esp depth irq isr
handler default code=` (first 8, then 1/s), `[dpmi] exit_in_irq`, and refused
descriptor services name the selector's kind (`check=selector:null`,
`selector:dos`, `selector:alias`, `selector:free`, ...). The faulting
instruction itself needs the next run.

## 5. Jazz Jackrabbit: #GP at F000:104Ch

Reproduced on the host (`trace_jazz.py` replay of fx-dpmi16 with the guest
CPU now raising #NP/#SS, not #GP, for a not-present segment as the CPU
does): `stopped=1 reason=2 vector=13 eip=000f104c`, identical to `739f5e99`.

Sources: [DPMI 0.9](https://www.phatcode.net/res/262/files/dpmi09.html)
(0305h: the real-mode save/restore routine is called with a far call;
"some implementations of DPMI will not require the state to be saved");
[Microsoft MS-DOS API Extensions for DPMI Hosts 0.04](https://docs.pcjs.org/specs/dpmi/1991_03_11-MSDOS_DPMI_EXTENSIONS.pdf),
section 8.2.2: INT 21h/31h from protected mode keeps "all protected mode
memory allocated through Int 31h or protected mode calls to DOS function
48h"; section 6: a host with the extensions translates protected-mode
INT 21h pointers through real-mode buffers.

Chain: RTM.000 handles its first #NP (a not-present virtual segment) as
designed, goes resident with INT 21h/31h from protected mode, and JAZZ.EXE's
loader then calls F000:104Ch (save) and F000:1048h (raw switch). The host
destroyed the client on 31h and refused both stubs, stopping the VM.

Fixed: the real-mode save/restore routine is a stateless far return
(0305h reports size 0); INT 21h/31h keeps the current client resident
(memory, descriptors, callbacks, vectors), unwinding only its call stack,
with a `[dpmi] resident` record. The replay then keeps running: RTM
re-enters its resident client through the raw switch. Host test
`test_dpmi_resident` (`tests/host/dosvm_dpmi_test.inc`): 31h keeps memory,
selector and vector, the save routine far-returns (also after an ordinary
4Ch with no client left) and the raw switch re-enters the client; it fails
with either change reverted.

Not fixed (a lead decision): the next stop is RTM's `mov byte es:[bx],1`
(#GP) on the InDOS pointer from INT 21h/34h. fx-dpmi16 advertises the
"MS-DOS" extensions (168Ah), but the host has no protected-mode INT 21h
translation: 34h/5D06h return real-mode segments, 50h/51h/62h exchange PSP
segments for selectors, and 09h prints from DS=0. Borland RTM needs that
translation (section 6 and 8 of the extension document).

## 6. Terminal Velocity: 0500h above what 0501h can allocate

Reproduced on the host (DOS/4GW GAME.EXE replay on the production DPMI host;
the guest CPU stops at its first x87 instruction): after its last 0500h
(`0176B000h`) DOS/4GW allocates seven blocks (1370h, 250h, 43560h, 4B000h,
500h, B8000h, then one more page before the heap) and asks for the reported
size minus their byte total rounded up to one page: 330 pages. The pool
spends whole pages per block, 332, so the request (`01621000h`) missed by
8 KiB, exactly the Beta figure (`0161F000h` free).

Sources: DPMI 0.9, 0500h: the information is advisory and may change in a
multitasking environment; Windows grows its swap file under that figure.

Decision: 0500h keeps `DPMI_QUERY_RESERVE` (16 pages, 64 KiB) back from a
pool larger than twice that (largest and free totals alike). The reported
block itself always allocates, and 0501h may still use the whole pool.
