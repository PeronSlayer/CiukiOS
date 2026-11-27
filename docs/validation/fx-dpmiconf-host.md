# fx-dpmiconf: DPMI and default hardware interrupt conformance

## Sources and implementation decisions

The [DPMI Committee's 0.9 specification](https://www.phatcode.net/res/262/files/dpmi09.html),
sections 14–14.2, requires counted, page-granular locks, transactional failure,
and an error for unlocking a region that was not previously locked.
[CWSDPMI r7 `lock_memory`](https://github.com/jayschwa/cwsdpmi/blob/ed2b39b48f12de16fc01aa2415a6b3c5b9531abc/src/paging.c)
instead enables swapping without checking for a prior lock. Adopt that tolerant
unlock for valid pages, retaining counted nesting and transactional validation.
Its unsigned `size += vaddr` followed by alignment and a forward loop also
accepts Descent's 0021169Ch/FFFFFFFCh as one page. Use that bounded forward
interval for 0600h/0601h: a wrapped end behind the first page is an empty
interval, never a scan across 4 GiB. Apply modulo end arithmetic to 0602h/0603h
too, retaining their whole-page and below-1-MiB restrictions. Discard/advice
services keep strict non-wrapping ranges. Windows' exact wrap/unmatched-unlock
behavior remains unmeasured; title success alone does not prove its algorithm.
Section 8 requires
000Bh to read an allocated LDT descriptor; selector zero is not such a selector.
0001h must free descriptors allocated by 0000h for the current client, including
allocations an extender makes on its behalf. An extender is the DPMI client;
there is no separate game/extender ownership distinction in this host.

The [DOS/4GW manual](https://open-watcom.github.io/open-watcom-v2-wikidocs/fpguide.html),
“Int31H Function Calls”, likewise documents failure of 000Bh for an invalid or
unallocated selector. An isolated failure record does not prove either a bad
host or a causal connection with a later sound wait. The original
[Apogee DPMI wrappers](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/DPMI.C)
pass linear addresses and unsigned sizes directly to 0600h/0601h.
[IRQ.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/IRQ.C)
saves both vectors, allocates a callback, installs a six-byte CALL FAR/IRET
trampoline and a PM vector, then restores both before freeing the callback.
[BLASTER.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/BLASTER.C)
acknowledges the DSP and sends EOI after its sample callback. None of those
files explicitly issues 000Bh/0001h: attribution to DOS/4GW/runtime cleanup is
an inference, not a source-confirmed call site.

[SeaBIOS's default hardware handlers](https://raw.githubusercontent.com/coreboot/seabios/master/src/hw/pic.c)
acknowledge otherwise unused master/slave interrupts. Before fx-dpmiconf,
Ciuki's synthetic BIOS acknowledged only IRQ0/IRQ1; IRQ7 instead reached the
unsupported service fallback and returned without EOI. Fix the default BIOS handler itself.
Do not invent EOI on ordinary client IRET, timeout, API failure or vector
restoration. Specific EOIs must preserve unrelated service bits. The
[Intel 8259A datasheet](https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8259A.pdf)
distinguishes spurious IRQ7 (no master ISR7) and IRQ15 (no slave ISR7, but a
master cascade acknowledgement is needed).
In special fully nested mode, retain the cascade until the slave ISR is empty
(8259A, page 18).

The host already constructs a protected-mode IRQ frame before acknowledging
the PIC. Validate known DPMI real-mode callback targets before INTA too: a freed
callback or one whose protected descriptor/buffer is stale must leave the
request pending, with no new ISR bit, continuation or delivery count. Check
direct callback entries and the documented six-byte Apogee trampoline.

Logical DPMI lock nesting need not match the pool pin counter width: one
nonzero logical count holds one pool pin. Widen logical counts and their
relocation temporary to 32 bits, retaining transactional saturation refusal.

[Microsoft KB Q121962](https://helparchive.huntertur.net/document/106868)
explicitly includes Windows 98 and documents DPMI 0.9 plus coprocessor 1.0
services, not page attributes 0506h/0507h. Keep those unsupported. No vendor
API is advertised; 0A00h stays unsupported too. Return AX=8001h for unsupported
functions, as documented by the
[DPMI error table](https://www.delorie.com/djgpp/doc/dpmi/api/errors.html).
The Resource Kit's `wrkc26_9.htm` explains locked/non-cache memory accounting
but provides no INT31h return or overflow semantics; it cannot resolve them.

## Qualification

Host commands, regression controls, primary-source research status and lead
decisions are recorded in `build/codex/fx-dpmiconf-report.md`. No QEMU, hardware
or game-executable result is established by the independent host probes.
