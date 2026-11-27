# fx-irqstack: the client's ESP after an IRET to a 16-bit stack

Research and host verification for directive `fx-irqstack` (2026-10-31).
The images and QEMU runs are the lead's. Nothing here is QEMU or hardware
evidence for the fix.

## Evidence

All three runs used Beta image `f3fbac42` on QEMU `qemu-t23`, under
`CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`.

| Run | Title | `[dpmi] exception` | Later 0001h refusal |
| --- | --- | --- | --- |
| `d2fd39d3` | Duke Nukem 3D | `n=0e error=00000006 cs=01f7 eip=0027aee8 ss=024f esp=f0200760 depth=2 irq=7 isr=0080 handler=0117:00000454 code=8955f48955ec` | `fn=0001 bx=0000024f ... check=selector:dos` |
| `a0cd4f68` | Shadow Warrior | `n=0e error=00000006 cs=01ef eip=002ec89d ss=0247 esp=f0200760 depth=1 irq=7 isr=0080 handler=00ff:00000454 code=8955f48955ec` | `fn=0001 bx=00000247 ... check=selector:dos` |
| `347f1900` | ROTT install (SNDSETUP) | `n=0e error=00000006 cs=01ef eip=0025e2d3 ss=0247 esp=f0200768 depth=1 irq=7 isr=0080 handler=00ff:00000454 code=8955f08955f4` | `fn=0001 bx=00000247 ... check=selector:dos` |

All three runs then record `exit_in_irq ... irq=7`. IRQ 7 stays in
service afterwards.

## Cause

**The fault.** The faulting SS is not the DPMI host's stack. The host's
stack selector is `1FF7h`. All three runs later refuse an 0001h free of
the faulting SS with `check=selector:dos`, so SS is a DOS-memory
selector from INT 31h/0100h.

The Apogee Sound System library behaves the same way in all three titles:
- It allocates a private ISR stack from DOS memory.
- Its ISR saves SS:ESP and switches to that stack with `MOV SS,AX` and
  `MOV ESP,EDX`. The binaries contain this sequence; see Sources.
- The low word of the faulting ESP places the stack top at `7FCh`.

The host creates 0100h descriptors as 16-bit data segments (B=0) with
limit `7FFh` (`dos_desc` in `dpmi.c`). That is unchanged and correct.

**The high word.** An IRET to an outer privilege level whose new SS is a
16-bit segment loads only SP. ESP[31:16] keeps the high word of the ESP
that the IRET executed with. Intel lists this as a specification
clarification, "Use of ESP in 16-bit code with 32-bit interrupt
handlers". QEMU emulates it: `helper_ret_protected` uses `SET_ESP` with
mask `0xffff`. DOSBox-X does the same: `CPU_IRET` executes
`reg_sp=n_esp & 0xffff`.

`trap_return` (`isr.asm`) executes that IRET on the DOS VM worker's kernel
stack. Kernel stacks are slots at `F0000000h + n * 9000h` (`vmm.c`), and
the worker's slot lies at `F020xxxxh`.

**The fault sequence.** Each IRQ 7 runs as follows:
1. The ISR loads SS and ESP itself (high word 0).
2. It reads a DSP port (an exit to the monitor).
3. The IRET back loads only SP, so ESP becomes `F020_07xxh`.
4. Push, pop and call use SP and still work.
5. The first function that addresses its frame through EBP after
   `MOV EBP,ESP` writes to `SS:F02007xxh`. In the evidence these are the
   VOC-block functions of the mixer, at the `mov [ebp-0Ch],edx;
   mov [ebp-14h],edx` prologue.

**`esp=f0200760` decoded:**
- `F020` is the kernel stack's high word.
- `0760` is SP: `7FCh - 9Ch`, the call depth in the library. Duke Nukem
  3D and Shadow Warrior have the same depth. SNDSETUP's `0768` is one
  frame shallower.

**#PF, not #SS.** QEMU TCG does not check data-segment limits, so the
write reached linear `base + F02007xxh`. That address is outside the VM,
not present at user level, so the result was #PF error 6. A CPU that
checks the `7FFh` limit raises #SS(0) instead. The result is the same:
the client's handler exits inside the IRQ, and IRQ 7 is never EOIed.

**Why some IRQs survive.** Earlier IRQ 7s complete because no code on
the 16-bit stack uses ESP or EBP as a 32-bit address after an exit. A new
VOC sound starts that path. Duke Nukem 3D logs `GOGGLE12.VOC` just before
the fault.

**The directive's host-stack suspicion.** The locked stack itself is
correct for a 32-bit client:
- It is pool memory, pinned at entry (`activate` in `dpmi.c`).
- Its descriptor has base `hstack.base`, limit `DPMI_HSTACK_BYTES-1`
  (16 KiB) and B equal to the client's bitness.
- ESP stays below 16 KiB.

The new test asserts all of this at handler entry. For a 16-bit client,
however, the host stack is itself 16-bit, so the same leak hit every
return to it. The 16-bit cases of the test show `ss=1ff7 esp=f0203fe0`.

## Sources

- [DPMI 0.9 specification](https://www.phatcode.net/res/262/files/dpmi09.html)
  says hardware interrupt handlers always run on a locked stack:
  - §2.4.1: one 4 KiB locked stack.
  - §3.1.2: there is no switch for nested interrupts.
  - The specification says nothing about ESP[31:16] across interrupts.
- [Raymond Chen, "Getting MS-DOS games to run on Windows 95: Working around the iretd problem"](https://devblogs.microsoft.com/oldnewthing/20160404-00/?p=93261)
  documents the Windows 95 fix:
  - The VMM detects an IRETD to a 32-bit application running on a 16-bit
    stack.
  - It switches to a temporary stack selector whose base holds the kernel
    ESP's high word.
  - The application then resumes with HIWORD(ESP)=0.
  - The client-side code at fault was a DOS-extender library.
- Linux espfix32 shows the same workaround:
  - [entry_32.S](https://stuff.mit.edu/afs/sipb/contrib/linux/arch/x86/entry/entry_32.S):
    "The CPU will not restore the high word of ESP for us on executing
    iret... an 'official' bug of all the x86-compatible CPUs". The
    ESPFIX GDT segment's base and the high word of ESP change together.
  - [2005 patch](https://lkml.iu.edu/hypermail/linux/kernel/0503.1/1794.html)
    and [2009 rewrite](https://lkml.iu.edu/hypermail/linux/kernel/0906.2/01244.html).
    The 2009 rewrite also unwinds a fault taken on the ESPFIX stack.
  - Linux preserves the user's high word. Windows 95 zeroes it.
- HDPMI:
  - [HX source](https://github.com/Baron-von-Riedesel/HX), file
    `Src/HDPMI/HDPMI.INC`, options `?HSINEXTMEM`, `?MAPDOSHIGH` and
    `?CHECKSSIS32`. Its comment reads: a host stack in extended memory
    "will cause HIWORD(esp) <> 0, which may be a problem if 16-bit stacks
    are used, due to a cpu design bug". The default build maps the host
    so that its ring-0 ESP has a zero high word.
  - Japheth's [2024 post](https://bttr-software.de/forum/forum_entry.php?id=21439)
    says: "Win9x has problems with hiword(esp) of 16-bit stacks trashed
    in ring0".
- Windows 98: the Windows 98 Resource Kit text does not describe this
  path, and no Windows 98 run was measured. The Windows 95 VMM behaviour
  above is the documented reference for the 9x line.
- The games' own code, from scratch copies of the calibration's installed
  `DUKE3D.EXE` and `SW.EXE`. These copies were read and then deleted, and
  no bytes entered the tree.
  - Each binary contains the stack switch three times. Each copy has the
    save `mov [edi],esp; mov ax,ss; mov [esi],ax` and the load
    `mov edx,[StackPointer]; mov ax,[StackSelector]; mov ss,ax; mov esp,edx`
    (`8ED089D4`). These are one set per sound or timer ISR, and some are
    followed by a DSP port read (`in al,dx`).
  - The faulting bytes `8955F48955EC` occur exactly once in each binary.
  - SNDSETUP.EXE's code is not readable in its stored form.

## Decision and fix

`trap_return` now returns through an ESPFIX segment. This applies to every
ring-3 return whose SS is not the flat user selector:
1. `arch_espfix_prepare` (`desc.c`) runs LAR on SS.
2. `arch_espfix` (`arch.h`) selects frames that need the fix: ring 3, not
   V86, and B=0.
3. For those frames it rewrites GDT index 11 (selector `58h`). This is a
   ring-0, 4 GiB, 32-bit data segment based at `frame - esp`, where `esp`
   is `1000h` plus the IRET frame's page offset.
4. It stores that SS:ESP in the frame's vector and error slots.
5. After POPA, `LSS ESP,[ESP]` switches to the ESPFIX segment, and IRET
   pops the same bytes.

The results:
- ESP[31:16] is 0 at the IRET and after its five pops, so the client
  resumes with HIWORD(ESP)=0. This follows Windows 95 and 98 and HDPMI.
- 32-bit stacks (flat DOS/4GW), V86 and native tasks keep the ordinary
  IRET.

If the ESPFIX IRET itself faults, or takes an NMI, #MC or #DB, entry
arrives on the ESPFIX segment. `isr_common` then rebases onto the flat
kernel stack (`arch_espfix_base`) before any C code runs. Kernel faults
at that IRET remain a panic, as before.

The GDT now has 12 entries. The F0 protection probe expects that limit;
see the amendment in `execution-abi.md`.

## Host tests

**Harness gap.** Before this change the CPU-backed DPMI tests and the
full guest runner passed the frame's ESP to the guest whole. No host test
could see the leak. `iret_user_esp` (`dosvm_dpmi_test.inc`) and
`dosvm_guest.c`'s `to_state` now model the IRET:
- With a 16-bit SS, only SP comes from the frame.
- The high word comes from the IRET's ESP, which is the production
  `arch_espfix` result, or the kernel frame `F0200FECh` under
  `-DFX_IRQSTACK_BASELINE`, the trap_return of HEAD.

**`test_irqstack` (`tests/host/dosvm_irqstack_test.inc`).** libx86emu runs
the client and the production monitor handles every exit. Each case
covers architectural limits and the TCG model:
1. 32-bit and 16-bit clients, IRQ 7 handler on the host's locked stack.
2. The same clients, handler on its own 0100h stack, following the
   library's protocol: `MOV SS`/`MOV ESP=7FCh`, DSP port read, call to a
   C-frame function (`push ebp; mov ebp,esp; sub esp,14h;
   mov [ebp-0Ch],edx; mov [ebp-14h],edx`), restore, EOI, IRET. 16-bit
   code uses 32-bit registers and addressing.
3. Duke Nukem 3D's depth 2: an IRQ 0 handler on its own 0100h stack sends
   EOI and STI. IRQ 7 nests on that 16-bit stack at SS:7F0h, switches to
   a second 0100h stack and returns. The IRQ 0 handler then builds its own
   C frame.
4. An `arch_espfix` sweep over all 1,360 kernel stack slots and frame
   depths. Ring-0, V86 and 32-bit SS frames are refused.

**Results.**
- Baseline (`-DFX_IRQSTACK_BASELINE`, the trap_return of HEAD): 8 of 10
  cases fault. Only the 32-bit client on the host's 32-bit stack
  survives, under both models. The production record reproduces the
  evidence, for example `[dpmi] exception vm=1 client=1 n=0e
  error=00000006 cs=0087 eip=00000736 ss=00b7 esp=f02007e0 depth=2 irq=7
  isr=0080 ... code=8955f48955ec`.
- libx86emu reports #PF in both models. Its SS accesses in these forms
  are not limit-checked.
- With the fix all 10 cases pass:
  - The stores land at `7E8h` and `7E0h` of the chosen stack.
  - Each handler returns to the interrupted SS:ESP.
  - IRQ 7 is EOIed and no exception is recorded.
  - In the nested case IRQ 7 is entered on the IRQ 0 stack at `7F0h`.

## Class audit

Every return to a ring-3 protected-mode client goes through `trap_return`,
including `v86_enter` (which copies the frame and jumps there) and
`dosvm_trap_fast`. `isr.asm` contains the only ring-3 IRET. The ESPFIX
therefore covers every reflection path whose SS is 16-bit:

| Path | Stack the client resumes on | Before | After |
| --- | --- | --- | --- |
| IRQ 0, IRQ 1, SB IRQ (5/7) to a PM handler, depth 1 | host stack (`handler_frame`); 16-bit for 16-bit clients | 16-bit clients: high word leaked | HIWORD 0 |
| Nested IRQ at depth 2 and above | the current client stack (f3-23 rule); the frame uses SP on a 16-bit stack | leaked | HIWORD 0 (test case 3) |
| Any exit while a handler runs on its own 0100h stack | client 16-bit SS | leaked | HIWORD 0 (test case 2) |
| Exceptions delivered to client handlers (`dpmi_exception`) | host stack or nested client stack | 16-bit SS: leaked | HIWORD 0 |
| Real-mode callbacks (0303h, `dpmi_callback_enter`) | host stack | 16-bit clients: leaked | HIWORD 0 |
| Raw switches (0306h) and other client-chosen SS | client SS | 16-bit: leaked | HIWORD 0 |
| V86 return (`.v86`) | V86 IRET loads all of ESP | unaffected | unchanged |
| Native, Win32 and NDIS user tasks | flat `23h` | unaffected | unchanged (skipped before the call) |

Host code that reads a client stack uses SP when SS is 16-bit (`ss.big`
or `bits32` for the host stack): `handler_frame`, `exception_unframe`,
`dpmi_push`/`dpmi_pop`, `dpmi_lock_below`, the decode and stack proofs,
and `stack_prefault`. Three places compare whole ESP values between two
exits: `if_target_sp`, the ISR-return evidence and `dpmi_lean_quiet`.
Before the fix these could differ only in the leaked high word on a
16-bit stack. Now the high word after every return is 0.

The future Win16 subsystem (16-bit SS at ring 3) gets the same ESPFIX
without further work.

## Remaining evidence (lead)

The QEMU calibration needs to be run again on an image with this fix:
- Duke Nukem 3D `d2fd39d3` gameplay with SB sound.
- Shadow Warrior `a0cd4f68`.
- The ROTT install `347f1900`.

Then the T23 must be checked, where the same fault would have been #SS(0).
