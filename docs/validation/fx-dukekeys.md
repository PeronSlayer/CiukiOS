# fx-dukekeys: physical keyboard stream and prompt releases

## Sources and implementation decision

Research before implementation:

- [IBM PS/2 Hardware Interface Technical Reference, Keyboard and Auxiliary
  Device Controller](https://www.ardent-tool.com/docs/pdf/ibm_hitrc07.pdf),
  status register and input/output buffers (printed pages 4–5): port 60h
  consumes the output byte and clears OBF; loading a new byte requests an
  interrupt. A read with OBF clear is not another incoming scan code.
- [QEMU v9.2.0 i8042 implementation](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/input/pckbd.c),
  `kbd_read_data`, `kbd_safe_update_irq`: the data register retains the last
  byte after a read, and the next keyboard byte is loaded separately.
- Microsoft's Windows 98 Resource Kit, local read-only `build/rskt/` in the
  lead checkout: chapter 28 `wrkc28_3.htm`, the HID keyboard example, and
  chapter 30 `wrkc30_3.htm`, HID components. Kbdhid.vxd converts HID input to
  the legacy PS/2 scan-code format consumed by Vkd.vxd. This is the Windows
  9x VxD input architecture, not Windows NT NTVDM.
- [Microsoft DDK Virtual Device Adaptation Guide, chapter 36](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
  `VKD_Force_Keys`, `VKD_Get_Kbd_Owner`, `VKD_Define_Paste_Mode`: scan codes
  belong to the focus VM; INT 9 hooks and BIOS INT 16 consumers are distinct.
  This available DDK text is version 3.0, not a verified Windows 98 VKD
  implementation. The Resource Kit establishes the continuing VKD role;
  no claim about undocumented Windows 98 timing is inferred from it.
- [Windows 95 DDK VPICD_IRQ_Descriptor](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34DA.HTM)
  separates EOI and IRET callbacks and gives an interrupt-return timeout.
  The existing CiukiOS 50 ms recovery is not a physical keyboard byte or
  proof that an unfinished handler returned. The IRQ1 exception below is
  this directive's non-reentrancy requirement, not a claim that Windows 98
  has no VKD watchdog.
- [Microsoft SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa)
  defines speed 31 as the maximum setting (approximately 30 Hz), not 31 Hz.
  Existing delay index 1 (500 ms) and speed index 31 remain unchanged.

Repository comparison found a deliberate 200 ms minimum key-down policy in
`dosvm_kbd.c` (`kbd_pace`, `DOSVM_KBD_HOLD_US`). It delays a queued break,
including its E0 prefix and all following keys, if the make was read before
proven foreground execution. This can prolong Ctrl in a game's key-state
table without delivering another make. It contradicts this directive's
requirement to preserve the physical stream and deliver breaks promptly.

Remove that policy for every key. Keep exposure diagnostics observational,
with a zero hold, and keep the existing 8042 latch/IRQ completion boundary:
double reads and BIOS chaining see one byte, then the next byte can request
IRQ1 after the handler completes. Forward device repeat events unchanged;
do not add a VM repeat timer or reconstruct makes on focus changes.

The shared IRQ completion guard also expired after 50 ms, even for an
unfinished IRQ1 handler. Keep IRQ1 guarded until its tracked real return;
the generic timeout remains an accounting boundary, and other devices keep
their recovery policy. A handler delayed by scheduling still owns its data
byte after an early EOI/STI. Mark each output byte when it requests IRQ1 so
queue appends and controller re-enables cannot request that byte again.
The existing VME frame observer also retires a real-mode frame unwound by
manual pops/RETF, and DPMI exact-context resynchronization retires a native
return. A malformed handler that never returns can keep its own VM's
keyboard blocked; elapsed time no longer fabricates IRQ1 completion.

The full-screen hook forwards modifier edges to the desktop to balance
shortcut state. The focused DOS Box forwards these events to the VM again:
the existing held bitmap suppresses duplicate transitions, but explicit
repeat events are intentionally not suppressed. Consume modifier repeats
after direct delivery, keeping their edges visible to the desktop. This
prevents one device repeat becoming two guest makes during a full-screen
lease, including a pending mode switch or return.

An undrained make/repeat or command-reply flood could also consume the
entire scan-code FIFO, after which the physical release was refused and
left its key held. Reserve 383 bytes against makes/repeats/replies: 127
ordinary releases, 127 two-byte E0 releases, plus Print Screen's two extra
bytes. Breaks use that space. This bounds backpressure without dropping an
accepted key's release, flushing unread input or splitting an E0 sequence.
The FIFO allocation is unchanged; overload refuses earlier makes/repeats
or commands and counts their dropped bytes.

The physical IRQ raw FIFO's overflow and a keyboard parity/timeout error
previously set only a diagnostic `state_lost` flag. A lost release could
therefore leave both the desktop and the full-screen VM held indefinitely.
Use the existing input RESYNC protocol for these cuts. On raw overflow,
discard the uncertain queued bytes and reset decoder prefixes before
publishing RESYNC, so stale makes cannot replay after its releases. Count
all discarded bytes. On a keyboard error, reset the prefix and publish the
same RESYNC; mouse-only packet errors retain their existing recovery.

## Audit and evidence

Host replay coverage and the full path audit are recorded in
`build/codex/fx-dukekeys-report.md`. Host models exercise production port I/O,
PIC arbitration, V86 and DPMI reflection, BIOS translation, focus and input
events. They do not qualify Duke 3D gameplay on physical hardware. In
particular, a slow game that samples only its current key table can miss a
tap that arrived entirely while it was off CPU; fabricating a longer hold
is no longer an accepted workaround.

The focused keyboard harness completes 8,489,351 assertions, including 288
left/right Ctrl duration and handler replays across six IRQ routes, 756
exposure/scheduling cases, 1440 return cases, full-screen modifier relays,
and FIFO overload releases. The broader DOS harness completes 184,260,629
checks. Native i8042 tests, including parity/timeout and raw FIFO loss with
a consumer key-table model, complete 1,385,592 checks with zero failures;
the PS/2 resume assertions also complete. Canonical i686 syntax/type checks
pass for all changed C units.

The sanitizer-enabled processes cannot exit cleanly here because
LeakSanitizer needs ptrace permissions unavailable in the sandbox. The
broader runner reports 13 passing groups and 11 sanitizer shutdown failures;
these are not green host suites. Leak detection was not disabled beyond
the repository script's own existing per-command settings. The lead must
rerun for clean sanitizer exits and perform the canonical build and physical
gameplay validation.
