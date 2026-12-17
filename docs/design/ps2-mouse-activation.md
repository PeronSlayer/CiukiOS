# PS/2 mouse activation and keyboard isolation

Research checked 2026-12-17 for [fx-vmps2](../directives/fx-vmps2.md).

The recorded failure is `EB` (Read Data), not `FF` (Reset). The existing
`reset_aux` stage name covers configuration too. Its missing three-byte
reply must not be described as missing BAT. The transport currently shares
one 200 ms ACK/data deadline and a 500 ms controller/device setup deadline;
any AUX failure quarantines the keyboard along with the mouse.

Primary sources, pinned to Linux v6.12:

- [libps2.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/serio/libps2.c),
  `ps2_do_sendbyte`, `__ps2_command`, `ps2_adjust_timeout`: ordinary ACK
  200 ms, reset ACK 1000 ms, ordinary response 500 ms, reset response
  4000 ms; after the first BAT byte, limit the remaining ID wait to 100 ms.
  Two send attempts total, with the second only after RESEND. Timeout is
  not a request for indefinite retransmission. An omitted reset ID is tolerated.
- [psmouse-base.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/mouse/psmouse-base.c),
  `psmouse_reset`, `psmouse_probe`, `psmouse_extensions`: reset/BAT is an
  actual FF command; discovery checks ID and resets defaults. Protocol
  probing can reset before trying relative protocols. A reset is not a
  four-second sleep: reception completes it immediately.
- [i8042.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/serio/i8042.c),
  `i8042_probe`, `i8042_setup_aux`, `i8042_setup_kbd`: separate AUX and
  keyboard ports; an absent AUX device does not prevent keyboard setup.
- [serio.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/input/serio/serio.c),
  `serio_bind_driver`, reconnect/rescan processing: failed device binding is
  separate from controller ownership. This driver does not implement Linux's
  general serio subsystem or promise PS/2 hotplug.

The locally readable Windows 98 Resource Kit, `wrkapph_3.htm`, section
“MouseKeys for Keyboard-only Input”, explicitly supports operation without
a mouse. It supplies no PS/2 ACK/BAT timings; those come from Linux above.
No private Resource Kit material is copied into the tree.

Implementation decision: preserve successful existing discovery, use Linux
AUX transaction deadlines and RESEND count, and qualify an acknowledged but
incomplete protocol exchange with one FF/BAT recovery followed by fresh
relative-ID negotiation. Never reset a missing mouse merely to spend a BAT
deadline. Failed mouse qualification disables AUX only (clock inhibited,
IRQ12 masked, bytes discarded), while completing keyboard configuration and
IRQ1 activation. Controller register access/configuration errors and keyboard
errors retain their existing quarantine/handback rules. Give mouse probing
its own budget, then a fresh bounded controller/keyboard completion budget;
neither successful devices nor absent mice unconditionally wait four seconds.
Keep the original failed-stage evidence and record recovery independently.
