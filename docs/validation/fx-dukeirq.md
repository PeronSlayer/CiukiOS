# fx-dukeirq: device request lifetime on the virtual 8259A (Duke Nukem 3D Setup, DOS/4GW error 2002)

## Report and evidence

Trial machine, update upd12w, boot 90 (owner report 2026-11-28 20:25): Duke Nukem 3D 1.3D
SETUP.EXE -> SETMAIN.EXE, Sound Setup, "Test Digital Sound Device", Sound Blaster. DOS/4GW
stops with `DOS/4GW Professional error (2002): transfer stack overflow on interrupt 0Fh at
87:000074C8`; the register dump shows `SS 1FA7`, `CS 87 USE16`, `ID 0F`. The serial log ends
with `[dpmi] exit_in_irq vm=1 client=1 irq=7 depth=0/23 isr=0080`.

The VM records of the same session (`gen=373942`) show two sound tests:

1. `play_dma=1 hz=11000 units=512` and `lifecycle=first-irq ... causes=1`, then
   `irq_wait ... n=4 ms=1865 irq=7 cause=1 ... irr=0080 isr=0000 imr=ffd8`: IRQ 5 unmasked
   (`imr` bit 5 clear), IRQ 7 masked; the card's IRQ 7 request waited in IRR for 1.9 s and
   `cadence blocks=84 merged=83` counted the auto-init blocks that completed meanwhile. This
   is the attempt with `BlasterInterrupt` 5 in the CFG.
2. From then on every keyboard record still shows `irr=80` with `imr=f8` (IRQ 7 masked), for
   the rest of the session, although the DSP had been reset and mixer 82h reported no cause.
   The second test (IRQ 7) unmasked IRQ 7 and the stale request was delivered at once.

## Root cause

The emulated SB16 raised IRQ 7 as a pulse that the virtual PIC kept latched until INTA,
whatever the card did afterwards. On the 8259A the request follows the device line: the DSP
reset in `BLASTER_Shutdown` drops the SB16's interrupt line and IRR7 clears with it. In
CiukiDOS the IRR bit survived, so when the IRQ 7 test unmasked IRQ 7:

1. the virtual IRQ 7 was delivered to Apogee's `BLASTER_ServiceInterrupt` (installed with
   `_dos_setvect`, so under DOS/4GW in both modes) with no cause bit set in mixer 82h (bits 0-2 clear; the model reads 20h);
2. Apogee chains when neither DMA cause is set (`_chain_intr( BLASTER_OldInt )`), as
   Creative's guide prescribes for a shared SB16 line;
3. the last protected-mode hook reflects the interrupt to real mode (DPMI 0.9 §2.4.1);
4. INT 0Fh lies in DOS/4GW's auto-passup range (08h–2Eh), so the real-mode vector is
   DOS/4GW code that resignals it in protected mode, to the same Apogee handler;
5. mixer 82h still has no cause bit: back to step 2. Each turn costs a reflection, a real-mode
   callback and one DOS/4GW transfer stack frame until error 2002.

It was one PIC delivery (ISR7 set once, `isr=0080`) followed by eleven passdown/passup turns:
`depth=0/23` = 1 hardware-interrupt record + 11 x (reflection + callback). The host replay
(`dukeirq_report_replay`, below) reproduces the owner's state on the pre-fix code exactly:
`dpmi_depth=23 hwint=1 top_kind=5(callback) rm_stack_selector=1fa7`, the `SS 1FA7` of the
owner's dump. The directive's hypothesis ("IRQ 7 delivered again while in service") is not
what happened: the in-service gating was already correct (see the audit), and the defect
was a request that should no longer exist.

## Primary sources

- Intel 8259A data sheet, order 231468
  ([PDF](https://pdos.csail.mit.edu/6.828/2010/readings/hardware/8259A.pdf)):
  - p. 15, Fully Nested Mode: the IS bit "remains set until the microprocessor issues an End
    of Interrupt (EOI) command ... or if AEOI ... until the trailing edge of the last INTA.
    While the IS bit is set, all further interrupts of the same or lower priority are
    inhibited, while higher levels will generate an interrupt". AEOI performs a non-specific
    EOI at the end of the INTA sequence.
  - p. 16, Special Mask Mode: "when a mask bit is set in OCW1, it inhibits further interrupts
    at that level and enables interrupts from all other levels (lower as well as higher)
    that are not masked."
  - p. 17, Edge and Level Triggered Modes: with LTIM = 0 a request is recognized by a low to
    high transition; "The IR input can remain high without generating another interrupt."
  - p. 18: "the request latch is a transparent D type latch. In both the edge and level
    triggered modes the IR inputs must remain high until after the falling edge of the first
    INTA. If the IR input goes low before this time a DEFAULT IR7 will occur when the CPU
    acknowledges the interrupt." A default IR7 sets no ISR bit; a normal IR7 does.
  - p. 9, initialization (ICW1): "The edge sense circuit is reset, which means that following
    initialization, an interrupt request (IR) input must make a low-to-high transition to
    generate an interrupt."
- Creative Labs, Sound Blaster Series Hardware Programming Guide
  ([PDF](https://www.phatcode.net/res/243/files/sbhwpg.pdf)):
  - p. 2-5/2-6, Handling Interrupts from DSP and Sharing of Interrupts: on DSP 4.xx the 8-bit
    DMA, 16-bit DMA, SB-MIDI and MPU-401 interrupts share one IRQ line; register 82h tells
    the ISR "whether the interrupt is meant for it or for some other ISR, in which case it
    should chain to the previous routine"; the acknowledge is a read of 2xEh (8-bit DMA,
    SB-MIDI), 2xFh (16-bit DMA) or 3x0h (MPU-401). The sample 16-bit ISR jumps to
    `ChainPreviousISR` when bit 1 of 82h is clear.
  - p. 2-6/2-7: mixer 80h selects IRQ 2/5/7/10 (one bit at a time); applications should not
    change 80h/81h, only system software such as SBCONFIG.
  - p. 2-2: the DSP reset "returns it to its default state".
  - p. 5-6: SB16 MPU-401 "Possible IRQ lines are at 2, 5, 7 and 10, with a factory default
    of 5" (the SB16's single shared line). Appendix A: base 220h is the factory default.
- Tenberry DOS/4GW, as documented in the Open Watcom C/C++ Programmer's Guide
  ([v2 PDF](https://open-watcom.github.io/open-watcom-v2-wikidocs/cpguide.pdf),
  [1.9 HTML](https://open-watcom.github.io/open-watcom-1.9/pguide.html)):
  - 10.1, Functions 25H and 35H: interrupts are passed down by default; a handler installed
    with INT 21h/25h in the auto-passup range 08h–2Eh (except 21h) also receives real-mode
    interrupts, because "the real-mode vector will be modified ... to point to code in the
    DOS/4GW kernel. This code switches the processor to protected mode and resignals the
    interrupt". DOS/4GW calls handlers on its own 16-bit stack.
  - 14.3 (4e) and 14.7 (8d): error 2002 "means DOS/4GW detected an overflow on its interrupt
    handling stack. It usually indicates either a recursive fault, or a hardware interrupt
    handler that can't keep up"; the annotated dump shows the same interrupt at the same
    address on every transfer stack frame for "a recursive interrupt situation". Handlers
    that STI should CLI before IRET; reentrancy checks are the program's duty.
- DPMI 0.9 specification ([HTML](https://www.phatcode.net/res/262/files/dpmi09.html)),
  §2.4 and §2.4.1 (pp. 8–9): hardware interrupts are "always be reflected to the protected
  mode interrupt handler first. If the protected mode handler jumps to or calls the previous
  interrupt handler then the interrupt will be reflected to real mode"; "Protected mode
  hardware interrupt handlers will always be called even for interrupts that occur in real
  mode. The last hook on the protected mode interrupt chain will reflect the interrupt to
  real mode."
- Windows 95 DDK, VPICD (the Windows 98 DOS VM model, not NTVDM):
  - [VPICD_Set_Int_Request](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34C8.HTM): the
    simulation is deferred while the VM has interrupts disabled, has masked the IRQ, or "A
    higher priority virtual IRQ is in service"; "a call to the VPICD_Clear_Int_Request
    service made before the virtual interrupt is simulated prevents the interrupt
    simulation".
  - [VPICD_Clear_Int_Request](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34B8.HTM): on
    a shared IRQ "the request is reset only after the other device calls
    VPICD_Clear_Int_Request".
  - [VID_Virt_Int_Proc](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34D6.HTM): once the
    simulated interrupt is underway it "can no longer be canceled".
  - [VID_EOI_Proc](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34D2.HTM) typically clears
    the virtual request and calls
    [VPICD_Phys_EOI](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34C4.HTM);
    [VID_IRET_Proc](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34D4.HTM) lets a device
    (VCD) wait for the VM's IRET before presenting more data. CiukiDOS already models this IRET
    wait (`docs/validation/fx-dospic.md`).
- Apogee Sound System 1.x source as released with Rise of the Triad (GPL-2.0-or-later;
  Duke Nukem 3D uses the same library, its own release omits it):
  [BLASTER.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/BLASTER.C)
  `BLASTER_ServiceInterrupt` (82h check, 2xFh/2xEh ack, `_chain_intr` when no cause,
  non-specific EOI 20h), `BLASTER_Init` (`_dos_setvect` for IRQ < 8),
  `BLASTER_EnableInterrupt` (unmasks only the configured IRQ), `BLASTER_Shutdown` (stop,
  reset DSP, restore the vector);
  [MULTIVOC.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/MULTIVOC.C)
  `MV_TestPlayback`.

Cross-check, not the model:
[DOSBox Staging pic.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/pic.cpp)
`lower_irq` clears the IRR bit; its
[soundblaster.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/audio/soundblaster.cpp)
calls `PIC_DeActivateIRQ` on the 2xEh acknowledge and in `dsp_reset`, and raises an 8-bit or
16-bit request only when that cause is not already pending.
[Bochs pic.cc](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/pic.cc)
`lower_irq` keeps one bit per source in `IRQ_in` and clears IRR when the last source drops,
the wired-OR model adopted here.
[QEMU i8259.c](https://github.com/qemu/qemu/blob/master/hw/intc/i8259.c) keeps an edge-mode
IRR bit after the line falls (it only clears `last_irr`); it is the one emulator that
differs from the data sheet's transparent latch on this point.

## Audit of the class

Paths: virtual PIC (`dosvm_pic.c`), V86 delivery (`v86.c`), the VPICD-style hold
(`dosvm_irq.inc`: `dosvm_irq_held`, `irq.owed`, `dosvm_irq_release`), DPMI reflection of
hardware interrupts and the protected-mode held-IRQ path (DPMI_RF_HWINT records), SB16 DSP
(`dosvm_sb16.c`), 8042 (`dosvm_kbd.c`), 16550 (`dosvm_uart.c`), NE2000 (`dosvm_network.c`),
PIT (`dosvm_pit.c`), MPU-401, floppy and LPT.

Item 1, in-service gating, was already correct and is now pinned by tests: `pic_eligible`
inhibits the in-service level and every lower one; specific and non-specific EOI clear one IS
bit; AEOI sets none; special mask mode removes a masked level's IS bit from priority
resolution; `dosvm_pic_ack` with no eligible request returns the default vector `base+7`
without setting ISR7, and the synthetic BIOS INT 0Fh handler sends EOI only when ISR7 is set.
On top of the PIC, the existing hold keeps a same-IRQ request until the handler's IRET (or the
50 ms `DPMI_ISR_WAIT_MS` record timeout; IRQ 1 has none), which is stricter than "until EOI"
and follows VPICD's IRET wait. These behaviours apply identically to real-mode delivery,
native protected-mode handlers, PM handlers reflected to V86, and V86 delivery under an active
DPMI client.

Item 2 was the defect. Changes:

- `v86_irq_request` / `v86_irq_withdraw` (`v86.c`): the rising edge of a level line sets
  IRR; its fall before INTA clears IRR (8259A p. 18; VPICD_Clear_Int_Request). INT and INTA
  are one transaction in the VM, so a withdrawn request has no vector and no ISR bit. A slave
  whose last request falls drops the master IR2 input with it.
- `v86_pic.pulse`: IR inputs latched by a pulse source (`v86_irq_raise`, i.e.
  `dosvm_irq_raise`: PIT, LPT ACK, floppy, probes) stay latched until INTA; a level
  withdrawal on the same IR never cancels them. `dosvm_pic_accept` clears the bit at INTA;
  ICW1 clears it with the rest of the PIC state.
- `dosvm_irq_line(v, irq, source, high)` (`dosvm.c`): one wired-OR line per IRQ with one bit
  per level source (`DOSVM_IRQ_SB`, `_UART`, `_NE2000`, `_KBD`). Only the line's own edges
  reach the PIC: a second source on a high line adds no edge, and the request is withdrawn
  only when every source has dropped (Bochs `IRQ_in`; VPICD shared-IRQ rule). While the
  IRQ's handler is held, the rising edge is deferred in `irq.owed` as before; a fall
  withdraws the deferred request too, unless a pulse source deferred one (`irq.owed_pulse`).
- SB16: the line rises with the first 82h cause (8-bit or 16-bit) and falls when the last
  cause is acknowledged (2xEh/2xFh), on a DSP reset, and on `dosvm_audio_reset`; a mixer 80h
  write with the line high moves the request to the new IRQ. Auto-init blocks that complete
  while a cause is pending set no new edge: one pending request, counted in `irq_merged`, no
  queue of deliveries.

Item 3:

- 8042: IRQ 1 is OBF gated by the command byte's INT bit. The port 60h read that clears OBF,
  a flush, and a command byte with INT = 0 withdraw a request not yet delivered (before, the
  60h read and the flush cleared IRR directly; INT = 0 left the request pending).
- 16550: INTR through OUT2 is a level line. A polled IIR/LSR/RBR/MSR read or an IER/OUT2
  change that clears the last cause before INTA withdraws the request (before, the request
  stayed latched and the ISR found IIR = 01h).
- NE2000: the DP8390 INT output (ISR & IMR) is a level line; clearing ISR or the reset port
  withdraws the request.
- PIT IRQ 0: unchanged; edges coalesce under the existing four-edge owed queue, delivered one
  at a time after IRET.
- MPU-401: the virtual MPU has no MIDI input path, so it never raises a request and 82h
  bit 2 stays clear. CD audio (MSCDEX/INT 2Fh) has no virtual IRQ.
- Floppy IRQ 6 stays a pulse source: the FDC's INT is a level output cleared by Sense
  Interrupt Status, but the virtual FDC completes each command in one step and the BIOS-style
  handlers only record completion; withdrawing it is not needed by any known title.

`pic_eligible`'s special-mask reading was rechecked against the data sheet and QEMU and kept.

## Host tests

`tests/host/dosvm_dukeirq_test.inc`, run with `CIUKI_VM_DUKEIRQ=all` (or a case name) and in
the default `dosvm_test` run. Independently written protocol models, no game or extender
bytes; DSP/DMA, mixer, PIC, DPMI reflection, real-mode callbacks and BIOS are production code.

| Case | Covers | Pre-fix result |
| --- | --- | --- |
| replay | the report: CFG-5 attempt with IRQ 7 masked, Apogee shutdown, CFG-7 attempt with a DOS/4GW-style `_dos_setvect` handler and real-mode passup (callback), then 8 SB auto-init blocks at 11000 Hz serviced by a PM handler that does STI before its EOI with 0–140 ms of work; 16- and 32-bit clients; depth must stay 1 | fails: stale IRQ 7 entered with no 82h cause bit (82h = 20h), 11 passup turns, depth 23, `rm_stack_selector=1fa7` |
| ack | 2xEh/2xFh read before INTA withdraws the request; next block gives exactly one IRQ 7; six delivery paths x 8/16-bit | fails |
| reset | DSP reset with a masked pending request; unmasking later delivers nothing | fails |
| select | mixer 80h with the line high moves the request from IRQ 7 to IRQ 5 | fails |
| shared | a pulse source on IR7 survives the DSP line's fall | guard (passes before) |
| service | item 1: specific EOI, non-specific EOI and AEOI with blocks completing inside an STI handler; higher level in service; special mask mode with and without the level masked | guard (passes before) |
| spurious | default IR7: vector 0Fh, no ISR7, no invented EOI | guard (passes before) |
| keyboard | INT = 0 and a polled 60h read withdraw IRQ 1; keys during the handler wait for IRET | fails |
| uart | a polled IIR read withdraws IRQ 4; a cause during the handler waits for EOI and IRET | fails |
| timer | eight PIT periods in service coalesce into one request after EOI and IRET | guard (passes before) |
| mpu | no virtual MPU-401 interrupt source | guard (passes before) |

The guards cover behaviour that was already correct; they cannot fail before the change.
`tests/host/dosvm_audio_test.inc` `test_audio_dma8_single` asserted the old behaviour (IRR7
kept after the 2xFh acknowledge of a forced F3h interrupt); it now asserts the withdrawal and
a default IR7 without ISR7. `tests/host/vm/network_test.c` stubs `dosvm_irq_line`.

## Answers for the owner (no change made)

Apogee with `BlasterInterrupt` 5 and the card on IRQ 7: `BLASTER_Init` hooks vector 0Dh and
`BLASTER_EnableInterrupt` unmasks only IRQ 5. The card signals IRQ 7, which stays masked, so
the handler never runs. `MV_TestPlayback` waits two seconds with interrupts enabled for
`MV_MixPage` to move; the DMA position has advanced (auto-init DMA keeps running), so it
reports `MV_IrqFailure`, "Playback failed, possibly due to an invalid or conflicting IRQ."
SETMAIN's wording ("Sound FX card has no IRQ available") is its own presentation; its source
is not released. A real SB16 at IRQ 7 gives the same answer, and CiukiDOS gave it too (the
`irq_wait ... ms=1865` record). The difference was what remained afterwards: on the SB16 the
DSP reset in `BLASTER_Shutdown` drops the line and IRR7 clears; in CiukiDOS it stayed set
and crashed the next test. With this change CiukiDOS matches the card in both respects.

Factory defaults: Creative's guide gives IRQ 5 as the SB16 factory default (p. 5-6) and 220h
as the base. Windows' own SB16 entry (`*PNPB003`, "Sound Blaster 16 compatible", in the
Microsoft-provider `wave.inf` of the Windows 95 family, as redistributed in a vendor package:
[copy](https://files.mpoli.fi/pub/unpacked/hardware/sound/aztech/nxp16_95.zip/wave.inf)) has
a factory-default configuration `IRQConfig=5`, `DMAConfig=1`, `DMAConfig=5`, I/O 220h/330h/388h,
and alternatives IRQ 5, 7, 9, 10. The Windows 98 copy of that INF was not available here;
the Windows 98 Resource Kit text does not state the SB16 resources. CiukiDOS exports
`BLASTER=A220 I7 D1 H5 T6`, so both Creative's and Windows' factory setting (IRQ 5) differ
from CiukiDOS's I7. A saved game configuration or a title default of IRQ 5 (as in the
owner's original CFG) therefore has to be changed to 7 by the user.

## QEMU acceptance case for the lead

Duke Nukem 3D 1.3D `SETUP.EXE` -> Sound Setup -> Sound Blaster with IRQ 5 -> "Test Digital
Sound Device" (expect the IRQ failure message), then the same test with IRQ 7 in the same VM
session (expect the test sample to play and Setup to stay up; no DOS/4GW 2002; `[dpmi]
exit_in_irq` absent; `[vm-audio] irq_delivery entries` > 0). Then the same title in game with
digital sound for 60 s, which exercises Apogee's PM handler (STI before EOI) at
11–22 kHz auto-init.

## Limits

Host evidence only; no QEMU or hardware run. The replay models DOS/4GW's passup as the
documented six-byte CALL FAR callback/IRET and the old vector as the host default PM handler;
the real DOS/4GW code path under a DPMI host was not traced instruction by instruction.
