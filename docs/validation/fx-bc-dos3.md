# fx-bc round 7, lane dos3: Protected pages in the V86 monitor

Directive: `docs/directives/fx-bc-round7.md`, lane `dos3`. Inventory row
DOS-3. Base: `wt/fx-bc-dos2` at `5c8eff953`
([fx-bc-dos2](fx-bc-dos2.md): the setting, the system ranges at the DFV2
final bind, INT 21h output refusal and the structural re-checks).

All behaviour here is the Windows 98 behaviour of DOS sessions (V86 virtual
machines under the VMM), not Windows NT NTVDM.

## Sources

- Microsoft Windows 98 Resource Kit (owner's media, `build/rskt`, read only):
  `wrkc25_1.htm` "Improved memory protection": a global memory-protection
  attribute in the properties of an executable "allows the MS-DOS system area
  to be protected from errant MS-DOS-based applications"; `wrkc25_5.htm`: a
  VM's errant access makes "the system notify the user and end the
  MS-DOS-based application".
- Microsoft, Windows 95 Resource Kit / TechNet
  [Application Support: The Basics](https://learn.microsoft.com/en-us/previous-versions/cc751101(v=technet.10)):
  the same global memory-protection attribute; Apps.inf `gmp` = "Global
  memory protection"; "If an MS-DOS-based application attempts to access
  memory outside its address space, the system notifies the user and ends the
  MS-DOS-based application."
- Microsoft, Windows 95 Reviewer's Guide, chapter 5
  ([tech-insider copy](https://www.tech-insider.org/windows/research/acrobat/950331/CHAP05.pdf),
  quoted through the search index; the PDF did not download): Windows 95
  "provides a higher level of memory protection by preventing applications
  from overwriting the MS-DOS system area"; the general protection mode is not
  on by default "because of the overhead required to validate memory access
  requests". This is the reason the setting is a page-level check of the VM's
  writes with a cost, not only an INT 21h check.
- Intel SDM Vol. 3A 4.6 (access rights: a CPL-3 write to a page whose R/W bit
  is 0 is a #PF with error code P|W|U and CR2 the linear address; ring-0 stores
  are not checked while CR0.WP is clear, and the monitor never stores through
  guest linear mappings: `dosvm.c` `transfer` copies through the frames) and
  Vol. 3B 20.3 (V86 code runs at CPL 3; the page-level checks apply to it and
  to the DPMI client's ring-3 code alike).
- FreeDOS kernel 2043 (`third_party/freedos/unified/kernel-2043-sources.zip`,
  the K2043 fork's base): `kernel/segs.inc` (PGROUP, LGROUP `_IRQTEXT
  _LOWTEXT _IO_TEXT _IO_FIXED_DATA _TEXT`, DGROUP, TGROUP `HMA_TEXT`, INIT);
  `kernel/main.c` (INT 20h-2Fh vectors in the low text, `int29_handler` and
  `got_cbreak` in LOWTEXT 0070h); `kernel/config.c` (`base_seg =
  first_mcb` after `DynLast()`; `KernelAllocPara` turns the first block of the
  low and the UMB arena into an owner-0008h "SD" block with 'D' sub-blocks for
  DEVICE=/DEVICEHIGH drivers, 'F' FILES, 'B' BUFFERS, 'S' STACKS, 'L' CDS);
  `kernel/irqstack.asm` (the STACKS= IRQ variables live in `_IRQTEXT`);
  `kernel/intr.asm` (the self-patching INT is only in INIT_TEXT); `hdr/lol.h`
  (`first_mcb` at LoL-2, `uppermem_link` +63h, `uppermem_root` +66h).
- The fork's bind record (`third_party/freedos/unified/ciuki/fork/kernel/ciukinit.c`):
  data range = `FP_SEG(LoL)`:0 to `DynLast()`, text range =
  `CurrentKernelSegment`:0 to `_HMATextEnd`, both validated low by the final
  bind ([f3-56](f3-56-unified-binding.md)); the guest CONFIG
  (`scripts/unified_dos.py`): `DOS=UMB,LOW`, `DEVICE=C:\CIUKIDF.SYS` low,
  `DEVICEHIGH` CIUKIEMM.SYS, FreeDOS default STACKS.

## Decisions

1. **Which pages.** The pages wholly inside the three dos2 system ranges
   (kernel data, resident kernel text, CIUKIDF), conventional memory only,
   never page 0. A page shared with arena or program bytes stays writable:
   only pages that hold nothing but DOS system structures are protected, as
   the directive asks. LGROUP (device headers, `_IRQTEXT` STACKS variables,
   the low INT stubs) is outside the dos2 ranges and stays writable.
2. **Who may write.** Provenance is the faulting instruction: system code is
   the kernel image from 0060:0000 (FreeDOS LOADSEG) to the first MCB, every
   owner-0008h "SD" arena block (low and UMB chains) and every conventional
   owner-0008h "SC" block, walked once by `dos_unified_system_spans` (adjacent
   spans merge, at most 8; the three bound ranges must lie inside them or
   nothing is armed). The "SC" rule is the DOS=LOW layout measured on the
   real K2043 boot in the host runner: `configDone` (config.c) moves the
   resident text into an `allocmem` block named "SC" with owner 0008h above
   the first MCB (first MCB 02A3h, DGROUP 00D9h-02A1h, CIUKIDF 02B2h, text
   05EBh-104Fh); the 9FFFh UMB link block, also "SC", is above A0000h and
   left out. That covers CIUKIDF.SYS and CIUKIEMM.SYS and any CONFIG.SYS driver: the
   kernel calls their strategy/interrupt routines, which store request
   status into kernel data. Firmware and VMM stubs (F0000h-FFFFFh, the video
   ROM and XMS entry pages C0000h-C8FFFh, below 0600h) are neutral: the
   kernel calls them with its own buffers, so returns there keep the state.
   Code running on the kernel's own stack (SS:SP inside DGROUP, where K2043
   switches for every INT 21h) is system too: it runs on the kernel's
   behalf and its pushes land in DGROUP. Measured on the host runner with
   the real kernel: SHARE (loaded high) called through INT 2Fh at C977:02F0
   and Wolfenstein 3-D's IRQ handler that interrupted DOS at 2C7D:02C7, both
   with SS=00D9h, were stopped as violations before this rule.
   Everything else, and any protected-mode client code, is application.
3. **When the pages are writable (bounded cost).** CLOSED while application
   code runs. At a return to V86 into system code that is a DOS vector's IVT
   target (INT 20h-2Fh: an application INT 21h, a PM reflection, DPMI
   0300h/0302h) or that resumes on the kernel's own stack (a DOS call in
   progress, for example after an IRQ the DPMI host ran in the client's PM
   handler), the data pages open (DATA) at that exit, which the monitor takes
   anyway, so the kernel's own writes on the DOS call path (InDOS, its
   internal stacks, the SDA, SFTs, CIUKIDF's call record) never fault. The
   last rule was measured: DOOM under DOS/4GW took three kernel-stack faults
   in 12 s without it and none with it. Arming from the DFV2 gate (system
   code) starts open, so CIUKIDF's next store does not fault either. Kernel text opens only on a write fault from system code (ALL); the
   resident K2043 text has no variables (decision 1 sources), so that is not
   a normal path. Any other kernel entry the monitor does not see (a TSR's
   INT 21h hook chaining with a far jump, an IRQ handler in kernel code)
   costs at most one #PF exit when the kernel first writes.
4. **Closing exactly at the return.** Every return to the guest passes
   `vme_return` (fast, lean, ordinary tail, worker); the boundary there
   closes the pages when the resume point is application code. While the
   pages are open the VM runs without VME, so the kernel's IRET back to the
   application traps and closes them at that instruction (INT 21h frames are
   observed, VME off, already: no added exit there). A V86 #PF with no other
   meaning was already fatal (`dosvm_trap`), so the new path only adds the
   protected case before the DPMI and V86 fault routes.
5. **Violation.** A write from application code to a protected page (V86
   or a DPMI client) stops the VM (`DOSVM_FAULT`) with dos2's record, now
   with `source=page linear=... pm=... cs=... eip=...`, before any byte
   lands; the structure is the range the page belongs to. Windows ends the
   application with a notice; CiukiOS ends the VM, as dos2 does for damaged
   structures (the private C: changes are discarded).
6. **The VMM is not an application.** `dosvm_range` accepts the monitor's
   own stores into protected pages (the INT emulation's frame pushes on a
   kernel stack, the DFV2 IFS writing SFT/SDA, DMA). Application-selected
   INT 21h buffers are dos2's refusal, unchanged.
7. **A20.** With A20 off, 100000h-10FFEFh wraps to the first 64 KiB
   (`dosvm_set_a20` maps those frames). The alias of a protected page follows
   its state; with A20 on the HMA frames are untouched.
8. **Arming.** Once per VM, at the first DFV2 gate call after DOS ready
   (`dos_file_vm.c` `unified_protect_pages`). Not at the bind itself: the
   bind runs inside the kernel's INIT code, which FreeDOS relocates to the
   top of free memory and which goes on filling DGROUP until it EXECs the
   shell (measured: the first boot armed at the bind stopped on a store from
   8F48:12E2 to DGROUP). Every program the DOS Box starts runs after DOS
   ready, and its EXEC passes the gate before the child runs: `[dosvm] protected_pages vm=...
   pages=... data=... spans=... kernel=...`, or `protected_pages refused`
   (dos2's checks remain). At stop, `[dosvm] protected_pages_stats ...
   opens=... closes=... system_faults=... violations=...`.

## What is not claimed

- A kernel return to the application that is not an IRET (a far RET or
  JMP, as the CP/M CALL 5 entry may use) is not trapped while VME is off;
  the pages close at the next exit, so a store in that window is not seen.
  Superseded by [fx-kfix-r7](fx-kfix-r7.md) (P2-1): the return point of
  every DOS entry is an instruction breakpoint while the pages are open.
- Code the system spans and the kernel-stack rule do not cover (a driver
  loaded later by a program, a TSR hook that writes kernel data from its
  own stack) is application code: with Protected on, such a store stops the
  VM, as Windows' protection ends programs that need the system area.
- Programs that poke DOS internals stop with Protected on. Measured on the
  host runner: Wolfenstein 3-D 1.4 shareware, at startup, executes
  `xor [bx+5],al` with DS=0000h, BX=1588h (2F07:213C), a store to
  0000:158D inside K2043's DGROUP, and stops with
  `protected_violation ... structure=kernel data ... linear=0158d`; with
  Protected off it runs on (and that store changes a DGROUP byte). The
  setting stays off by default and Apps.inf never sets it for a program.
- Writes the VMM makes on an application's behalf outside INT 21h (INT 13h
  read buffers into kernel memory) are not refused (dos2 covers INT 21h).
- Host evidence is the libx86emu runner on the production monitor and the
  real K2043 kernel; it is not QEMU or hardware evidence.

## Host evidence

- `tests/host/dosvm_protect_test.inc` (`--dosvm`, and
  `CIUKI_VM_PROTECT=1 build/host/dosvm_test` alone): the CPU-model fixture
  and the path cases. Built with `-DDOS3_BASELINE` (the map never armed, as
  before this lane) it fails: the application's store lands in kernel data
  (`DOS3_BASELINE: state=2 byte[2004h]=5a violations=0`) and the VM runs on.
- `tests/host/dos/unified_binding_test.c` `system_spans` (native DFV2 matrix).
- Real-kernel replays with `GUEST_PROTECT=1` (`tests/host/dos/dos_extenders.py`
  cases, the same runner without the flag as the reference):

| Case | Protected: system faults / violations | Same instructions and traps as without |
| --- | --- | --- |
| DOS extender proof batch (GWPROOF, PMWPROOF), DPMI4GW, DOSMOUSE | 0 / 0 | all PASS |
| DOOM 1.9 shareware, 12 s play under DOS/4GW | 0 / 0 | yes: 45744016 instructions, 132613 traps |
| Duke Nukem 3D 1.3d, extender start to the x87 frontier | 0 / 0 | yes: 13388306 instructions, 74128 traps |
| Warcraft II demo, 10 s (logo, intro, SB audio) | 1 / 0 | yes: 37856024 instructions, 777117 against 777116 traps |
| Wolfenstein 3-D 1.4 shareware | 0 / 1 (the store above) | no: stopped at startup |

The report `build/codex/fx-bc-dos3.md` lists the commands and the QEMU and
hardware checks.
