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
- Floppy IRQ 6 stayed a pulse source in round 1; round 2 made it the 82077AA's level INT
  pin (see "Round 2" below).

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

## Round 2 (2026-11-29)

Lead decisions on round 1: guard cases and the slave withdrawal accepted; the SB16 default
IRQ question goes to the owner. Round 2: floppy IRQ 6 as the hardware, the stale
`tests/host/vm/run.sh` repaired and added to `scripts/test/host_kernel_tests.sh`, and an audit
of every remaining pulse source.

### Primary sources (round 2)

- Intel 82077AA CHMOS Single-Chip Floppy Disk Controller, order 290166-007, May 1994
  ([PDF](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/study/hardware/Floppy/82077AA_FloppyControllerDatasheet.pdf)):
  - p. 4, pin table: "INT ... INTERRUPT: Signals a data transfer in non-DMA mode and when
    status is valid."
  - p. 8, SRA: "The INT PENDING bit is used by software to monitor the state of the 82077AA
    INTERRUPT pin ... The INT PENDING, STEP, HDSEL, and DIR bits will be low after reset."
  - p. 9, DOR: "If DMAGATE is set low, the INT and DRQ outputs are tristated ... DMAGATE set
    high will enable INT, DRQ, TC, and DACK to the system" (PC-AT and Model 30 modes); p. 40,
    7.2.2: "If the DMAGATE bit is written to a '0' in the Digital Output Register (DOR), DRQ
    and INT will tristate."
  - p. 12, 2.2: "On entering the reset state, all operations are terminated and the 82077AA
    enters an idle state ... On exiting the reset state ... Drive polling will start unless
    disabled by a new CONFIGURE command"; p. 32, CONFIGURE POLL: "When enabled, a single
    interrupt is generated after a RESET."
  - p. 31, 5.2.4: INT is generated on entering the result phase of READ DATA, READ TRACK,
    READ ID, READ DELETED DATA, WRITE DATA, FORMAT TRACK, WRITE DELETED DATA, VERIFY; at the
    end of SEEK, RELATIVE SEEK and RECALIBRATE; and for non-DMA data transfers. "The SENSE
    INTERRUPT STATUS command resets the interrupt signal"; with no active condition ST0 is 80h.
  - p. 41, 8.2: after a reset with polling "the INT pin is only active until the first SENSE
    INTERRUPT STATUS command is executed"; p. 42, 8.3: after a seek "A SENSE INTERRUPT STATUS
    command should then be asserted to clear the interrupt".
- NEC uPD765 data sheet, December 1978
  ([PDF](https://bitsavers.mirrorservice.org/components/nec/_dataSheets/uPD765_Data_Sheet_Dec78.pdf)),
  PDF p. 11: "After the Execution Phase has been completed (Terminal Count has occurred) then
  an Interrupt will occur (INT = 1). This signifies the beginning of the Result Phase. When the
  first byte of data is read during the Result Phase, the Interrupt is automatically reset
  (INT = 0)"; PDF p. 16: Sense Interrupt Status "when issued resets the interrupt signal", and
  "A Sense Interrupt Status Command must be sent after a Seek or Recalibrate Interrupt,
  otherwise the FDC will consider the next command to be an Invalid Command."
- Intel 82C54 CHMOS Programmable Interval Timer, order 231244
  ([PDF](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/82C54.pdf)): Mode 0 (PDF
  p. 9): "After the Control Word is written, OUT is initially low, and will remain low until
  the Counter reaches zero. OUT then goes high and remains high until a new count or a new
  Mode 0 Control Word is written into the Counter"; writing the first byte of a two-byte count
  "OUT is set low immediately". Mode 2 (p. 11): "OUT will initially be high. When the initial
  count has decremented to 1, OUT goes low for one CLK pulse. OUT then goes high again".
  Mode 3 (p. 12): high for (N+1)/2 counts, low for (N-1)/2. Programming (p. 14): "When a
  Control Word is written to a Counter, all Control Logic is immediately reset and OUT goes to
  a known initial state".
- Motorola MC146818A RTC data sheet
  ([PDF](https://www.scs.stanford.edu/22wi-cs212/pintos/specs/mc146818a.pdf)), PDF p. 10:
  "The IRQ output remains low as long as the status bit causing the interrupt is present and
  the corresponding interrupt-enable bit is set. To clear the IRQ pin, the processor program
  normally reads Register C"; p. 15: "Any time the IRQF bit is a '1', the IRQ pin is driven
  low. All flag bits are cleared after Register C is read". A level source.
- AT Attachment-3 (ATA-3), X3T13/2008D revision 7b
  ([PDF](https://www.scs.stanford.edu/22wi-cs212/pintos/specs/ata-3-std.pdf)), 4.2.10, pp.
  10-11: INTRQ "is asserted only when the device has a pending interrupt, the device is
  selected, and the host has cleared the nIEN bit"; the pending interrupt is cleared by
  RESET-, SRST, "the host writing the Command register; or the host reading the Status
  register". A level source.
- Intel 82091AA Advanced Integrated Peripheral, order 290486-003
  ([PDF](https://mirror.csclub.uwaterloo.ca/NetBSD/arch/bebox/doc/29048603.pdf)), p. 89: "If
  interrupts are enabled, a low-to-high transition on ACK# when the signal is negated
  generates an interrupt"; p. 87, ECR SERVICEINTR: when an enabled service condition occurs
  "the 82091AA sets SERVICEINTR to a 1 and generates an interrupt", which masks further
  service interrupts until software writes it to 0. ECP cnfgA bit 7 reports the interrupt
  type, 0 = "Interrupts are edge triggered (Pulses)" (Microsoft ECP ISA interface standard
  1.14, as summarized in C. Peacock, *Interfacing the Extended Capabilities Port*,
  [PDF](https://kldp.org/files/ecp.pdf), p. 9).
- 8042 auxiliary interrupt: command-byte bit 1 "Send interrupt request IRQ12 when the mouse
  output buffer is full" (A. Brouwer, *Keyboard scancodes*, section 11,
  [HTML](https://aeb.win.tue.nl/linux/kbd/scancodes-11.html)); IBM's PS/2 controller added a
  dedicated output for it ([OS/2 Museum, PS/2 Model 50 keyboard controller](https://www.os2museum.com/wp/?p=1403)).
  The same output-buffer-full level as IRQ 1. Secondary sources; the auxiliary port is not
  emulated (below).
- Cross-check, not the model:
  [Bochs floppy.cc](https://github.com/bochs-emu/Bochs/blob/master/bochs/iodev/floppy.cc)
  keeps IRQ 6 raised (`pending_irq`) until `lower_interrupt()`, which `enter_result_phase()`
  calls for Sense Interrupt Status and the 3F5h read handler calls for each result byte;
  `reset()` lowers it. Bochs does not tristate INT with DOR DMAGATE (its DOR write only logs
  the change), a point where it simplifies the data sheet.

### Floppy IRQ 6 (changed)

`floppy_model.c` now keeps the 82077AA's interrupt condition (`vfdc.interrupt`, the SRA
INT PENDING state) and drives IRQ 6 as a level: pin = condition AND DOR DMAGATE. The pin's
edges go through `dosvm_irq_line(v, 6, DOSVM_IRQ_FDC, high)`, the wired-OR level path of
round 1. The condition rises at the same points as before (result phase of a read, write,
format or READ ID; end of SEEK/RECALIBRATE; once on leaving reset). It falls when SENSE
INTERRUPT STATUS executes (whatever senses remain queued), when the first result byte of a
result phase that raised it is read, and on entering reset. DMAGATE low tristates the pin, so a
request not yet taken is withdrawn, and setting DMAGATE again with the condition still pending
is a new rising edge. Before, IRQ 6 was a pulse kept in IRR until INTA, and DMAGATE was
sampled only at the moment of the event. `dosvm_floppy_close` drops the line.

Not modelled, unchanged: non-DMA execution-phase interrupts (the virtual FDC has no non-DMA
mode) and the "invalid command" that follows a seek without SENSE INTERRUPT STATUS (the
virtual FDC executes it). A seek followed by a READ without SENSE leaves INT high, so the
READ's result phase adds no new edge: on the 82077AA the READ would be refused as invalid,
so no title can rely on that interrupt. INT 13h floppy services are served by the VMM
provider without the virtual FDC and never raise IRQ 6.

### Pulse-source audit (round 2, item 3)

| Source | Hardware | CiukiDOS model | Change |
| --- | --- | --- | --- |
| PIT IRQ 0, modes 2/3 (the BIOS and every game timer) | OUT0 periodic; rising edge each period, high almost the whole period in mode 2, half of it in mode 3 (82C54 pp. 11-12) | pulse latched until INTA; edges arriving while IRQ 0 is pending or held are coalesced in `pit.owed` (at most four) | none. The mode-3 low half would withdraw a request not acknowledged within half a period on an 8259A; the VM delivers in virtual time with host scheduling latency, and the owed queue keeps the guest's tick count, the Windows 95/98 VTD's role for a DOS VM. Recorded as a deliberate difference, not a defect. |
| PIT IRQ 0, mode 0 | OUT0 high from terminal count until a new count or mode 0 control word; a control word sets OUT to its initial state (pp. 9, 14) | was a pulse latched until INTA even after a reprogramming dropped OUT0 | `pit_out0_fell`: a mode 0 control word, or a new count in mode 0 (the first byte of a two-byte count, or the single byte), withdraws IRR0 and drops `pit.owed`. A mode 2/3/4/5 control word leaves OUT high and the request stands. |
| PIT IRQ 0, modes 1/4/5 | mode 1 needs a GATE trigger (GATE0 is tied high on the PC); modes 4/5 strobe low for one CLK, then a rising edge | pulse | none |
| Floppy IRQ 6 | level INT (above) | level line | changed (above) |
| LPT1/LPT2 IRQ 7/5, ACK# | rising edge of ACK# when interrupts are enabled (82091AA p. 89): an event pulse | pulse latched until INTA (`dosvm_lpt.c`, `dosvm_print.c`) | none |
| LPT ECP service interrupt | one interrupt per enabled service condition, masked by SERVICEINTR until software clears it (82091AA p. 87); the virtual cnfgA reports 10h, bit 7 = 0, "edge triggered (Pulses)" | pulse, SERVICEINTR set when raised | none |
| RTC IRQ 8 | level, held until Register C is read (MC146818A pp. 10, 15) | not emulated: only the clock registers 00h-09h, 0Ah-0Dh and 32h are readable; Register B reads 02h ("no interrupts"), writes are ignored; nothing raises IRQ 8 | none. A future periodic/alarm/update interrupt must be a `dosvm_irq_line` level source withdrawn by the Register C read. |
| PS/2 mouse IRQ 12 | 8042 auxiliary output-buffer-full level | not emulated: the 8042 ignores A7h/A8h and refuses D4h; the mouse is the INT 33h driver with event callbacks | none; an AUX port would follow the IRQ 1 level model. |
| IDE IRQ 14/15 | ATA INTRQ level, cleared by the Status read, a Command write, SRST or RESET- (ATA-3 4.2.10) | not emulated: ATA ports read FFh; disks and CD-ROM are served by INT 13h and MSCDEX in the VMM | none |
| CD audio (MSCDEX) | no interrupt (INT 2Fh device driver requests) | none | none |
| MPU-401 | shares the SB16 line through mixer 82h bit 2 | no virtual MPU input, never raised (round 1) | none |
| SB16, 16550, NE2000, 8042 IRQ 1 | levels | level lines since round 1 | none |
| Probes (`f3_probes_*`) | test-only | pulse | none |

### Host tests (round 2)

Two new cases in `tests/host/dosvm_dukeirq_test.inc`, six delivery paths each (V86, native
PM16/32, PM16/32 reflected to V86, DPMI-active V86):

| Case | Covers | On the round 1 code |
| --- | --- | --- |
| floppy | reset polling interrupt withdrawn by the first SENSE; RECALIBRATE end withdrawn by DMAGATE = 0 and re-requested by DMAGATE = 1; withdrawn by a DOR reset and re-raised on leaving it; READ ID result phase withdrawn by the first result byte; nothing delivered after STI; a SEEK end delivered once, the next RECALIBRATE end in service waits for EOI and IRET and is then delivered once | fails (`IRR6 survives SENSE INTERRUPT STATUS`) |
| pit0 | guard: a mode 2 control word keeps a pending IRQ 0; a mode 0 control word withdraws it; a new mode 0 count withdraws a terminal-count request; the next terminal count is delivered once at STI, and the one-shot raises nothing more | fails (`IRR0 survives a mode 0 control word`) |

### `tests/host/vm/run.sh`

Stale on the staging base since fx-bootmap (NIC records allocated per device:
`devices[]` became `struct netif *`; `vfs_table_open` publishes a page-allocated table through
a pointer), fx-folderids (NETID paths derived from `FOLDER_ID_SYSTEM`), fx-kfix-r7
(`dosvm_user_buffer` seam) and the IPX ROM entry moving to `DOSVM_IPX_ENTRY`. Repairs, test
code only: `tap_test.c`, `port_test.c`, `network_test.c`, `primary_test.c` use the fixture's
`reset_netifs()` and pointer access; `primary_test.c` checks the table pointer
`vfs_table_open` published; `identity_test.c` derives the two names with the adapter's own
`identity_files()`; `network_test.c` stubs `dosvm_user_buffer` (unarmed VM: every buffer is an
application buffer) and checks the ROM stub at `DOSVM_IPX_ENTRY & 4095`. The whole script
passes and now runs from `scripts/test/host_kernel_tests.sh` after `tests/host/net/run.sh`.
