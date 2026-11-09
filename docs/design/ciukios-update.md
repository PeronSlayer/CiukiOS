# CiukiOS update, recovery and LAN debugging (fx-ota)

Directive: `docs/directives/fx-ota.md` (owner decision 2026-11-08 23:53).
Three lanes share this document and each owns its section: **netlog**
(live log streaming), **update** (signed update packages, rollback, loader
fallback) and **debug** (LAN debug service). Sections are kept separate so
the lanes merge without touching each other's text.

## netlog: live log streaming to the development PC

Implemented in `src/kernel/core/netlog.c` (queue, format, settings,
frames, panic path), `src/kernel/net/lwip/netlog_udp.c` (TCP/IP core
sender) and `scripts/netlog_recv.py` (collector). Validation record:
`docs/validation/fx-ota-netlog.md`. Operating note: `docs/build-and-run.md`,
"LAN log streaming (netlog)".

### Sources

- RFC 5424, The Syslog Protocol: message format (HEADER, STRUCTURED-DATA,
  MSG), PRI = facility × 8 + severity, NILVALUE, field lengths (HOSTNAME
  255, APP-NAME 48, PROCID 128, MSGID 32), PARAM-VALUE escaping, the `meta`
  SD-ID (`sequenceId` 1..2147483647 wrapping to 1, `sysUpTime` in
  hundredths of a second), section 6.2.3 (NILVALUE when no time is
  available). <https://www.rfc-editor.org/rfc/rfc5424>
- RFC 5426, Transmission of Syslog Messages over UDP: one message per
  datagram (3.1), receivers must take 480 octets and should take 2048,
  senders should stay below the path MTU (3.2), port 514 must be supported
  (3.3), UDP checksums must not be disabled (3.6), no loss detection or
  congestion control (4.1, 4.3: UDP only on managed networks).
  <https://www.rfc-editor.org/rfc/rfc5426>
- RFC 3339 (timestamp), RFC 768 (UDP), RFC 791 and RFC 1071 (IPv4 header
  and Internet checksum), RFC 2132 3.7 (DHCP option 7, Log Server).
- Linux netconsole: printk over UDP, "designed to be as instantaneous as
  possible", works from IRQ context without enabling interrupts, starts
  right after the TCP stack, extended format with a sequence number and
  fragmentation of long messages, `netconsole=` boot parameter.
  <https://docs.kernel.org/networking/netconsole.html>; its netpoll
  transmit path (driver transmit with interrupts off, poll routine to
  retire descriptors, a busy device lock means the message is not sent)
  is `net/core/netpoll.c` in the Linux tree.
- lwIP 2.2.1 multithreading rules: with `NO_SYS=0` and
  `LWIP_TCPIP_CORE_LOCKING=0` (our `lwipopts.h`) the raw API is used only
  on `tcpip_thread`; `ARP_QUEUEING` with `ARP_QUEUE_LEN 2` keeps at most two
  packets per unresolved address (`etharp_query`).
  <https://www.nongnu.org/lwip/2_1_x/multithreading.html>
- QEMU fw_cfg (selector 0x510, data 0x511, file directory 0x19):
  <https://www.qemu.org/docs/master/specs/fw_cfg.html>; QEMU user-mode
  networking, host reachable at 10.0.2.2 (not with `restrict=on`):
  <https://wiki.qemu.org/Documentation/Networking>.
- The CiukiOS code read before the design: `core/bootlog.c` (three-boot
  rotation, protected prefix, statistic budget of fx-t31-ui),
  `core/blackbox.c` (previous boot replay), `core/output.c` (klog, records,
  panic), `net/lwip/stack.c` (core-owned DHCP records, the 250 ms watch),
  `net/lwip_handoff.c` (16-frame hand-off queue), `drivers/net.c` (device
  mutex, worker), `net/settings.c` (the settings-file pattern),
  `fs/sysvc.c` (SYSTEM logs, XP Event Log model), `core/bootstat.c`
  (persistent boot counter).

Windows 98 has no network log stream (its local analog is the Logged boot
writing `BOOTLOG.TXT`, which CiukiOS already exceeds with `BOOT.LOG`);
netlog is a development and trial feature, off on release images.

### Decisions

**N1. Framing: RFC 5424 over UDP (RFC 5426).** Standard tools (rsyslog,
syslog-ng, Wireshark) read it, and the `meta` element carries netconsole's
sequence number and uptime in a standard place. One record is one
datagram. Field mapping:

| Field | Value |
| --- | --- |
| PRI | facility 0 (kernel) for kernel records, 3 (system daemons) for SYSTEM log lines, 5 (syslog) for the hello; severity 6, 7 for `klog_diag`, 5 for the hello and previous-boot lines, 0 for panic records |
| TIMESTAMP | UTC from the kernel clock (RFC 3339, milliseconds, `Z`) once the clock is valid; NILVALUE otherwise and for previous-boot lines |
| HOSTNAME | the interface host name (`NETWORK.INI`, default `ciukios`) |
| APP-NAME | `kernel`, `netlog`, or the SYSTEM log's name (`SCANDISK`) |
| PROCID | the boot id: 16 hex digits, random per boot (RFC 5424 6.2.6: a change marks a discontinuity) |
| MSGID | `klog`, `ring` (periodic), `diag` (verbose), `syslog`, `prevboot`, `panic`, `hello` |
| SD | `[meta sequenceId="N" sysUpTime="T"]` |
| MSG | the record text without its newline; control bytes become `?` |

A record carries at most 1024 octets of text; a longer line continues in
the next record (netconsole splits at 1000). The longest message stays
within 1472 octets, one Ethernet frame: RFC 5426 3.2 asks senders to stay
below the MTU, and our lwIP has `IP_FRAG 0`.

**N2. Port 5514 by default.** A receiver on the development PC needs no
root privileges. Port 514 (RFC 5426 3.3) is one setting away
(`port=514`, `netlog=<ip>:514`).

**N3. Local network only.** RFC 5426 4.3 allows the UDP transport only on
managed networks. A unicast collector must be a private (RFC 1918: 10/8,
172.16/12, 192.168/16) or link-local (RFC 3927: 169.254/16) address, as
for the SSH lane: the parsers, `netlog_configure()` and the sender each
refuse any other. It must also be on the interface's own subnet (an
off-link address is refused once with `[netlog] refused collector=...
reason=off_link`): the subnet test alone would trust a wide netmask or a
proxy-ARP router (review L4, 2026-11-09). Nothing is sent through the
default gateway and nothing listens (the source port is bound only so
that the panic path knows it; inbound datagrams to it are discarded by
lwIP). The limited broadcast is accepted only under QEMU (SMBIOS), never
on hardware (review M6: every LAN host would receive the stream; the
stream stays a unicast to a named PC). Netlog is off unless configured
(N7).

**N4. Producer queue (never blocks).** Every record that reaches the boot
log is offered to netlog first, in `bootlog.c`'s `capture()`, before that
sink's budget, disabled state or shutdown checks: a failed disk is when
the LAN copy matters, and a statistic suppressed by the boot log's window
budget is still streamed. Producers copy one record into a byte ring under
the IRQ lock (the same lock class as the boot log's RAM queue), never
allocate, wait or log; a full ring drops its oldest records and counts them
(`dropped`, `dropped_bytes`). Capture starts with the first kernel line in
a 32 KiB static ring (the T23 trials log about 12 KiB before `C:\SYSTEM` is
read). When netlog is enabled the queue moves into 256 KiB of NORMAL pages
(the trials log 40-55 KiB before the DHCP lease); off, the ring is emptied
and capture stops.

Size (review L6), measured from the i686 objects: `netlog.o` 15,535 bytes
of code and 39,312 of BSS, `netlog_udp.o` 4,894 and 4,736, the settings,
NIC, output, power and loader glue about 2 KiB: about 22 KiB of code and
45 KiB of BSS, some 17 pages. Two kernel limits apply. The kernel
builder's boot-map guard (16 MiB minus the worst-case page tables, nine
early DMA pages and 2 MiB of headroom) had 266,240 spare bytes on img32
(`__kernel_end` 0xc0cb6000: 2,363,392 bytes of headroom for 2,097,152
required); netlog leaves about 196 KiB (48 pages) for the update lane's
BearSSL and everything else. The loader's file limit (16 MiB,
`src/boot/ciukldr/elf.inc`; the image recipe fails above 75 %, 12,582,912
bytes, of the debug-stripped kernel) is far: img32's installed kernel is
6,186,376 bytes, about 6.21 MB with netlog. The early ring can drop to
16 KiB (about 12 KiB is logged before `C:\SYSTEM` is read on the T23) if
the boot-map headroom gets tight.

**N5. Sender on the TCP/IP core.** One pass runs from the stack's 250 ms
watch and from one preallocated message posted by the NIC worker after it
has drained frames (`netlog_kick`); no allocation can fail on the posting
side. A pass sends at most 16 datagrams (the hand-off queue holds 16
frames). `ERR_MEM` (queue full) leaves the record queued for the next pass;
other errors count it in `errors` and drop it so one bad record never
stalls the stream. Records go out only after the collector is in the ARP
table (re-queried once a second), so lwIP's two-packet ARP queue never
eats the replay. The first datagram of a boot, and again after the network
comes back, is the hello (`[netlog] hello boot_id= build= boots= identity=
base= collector= port= queued= dropped= prevboot= replay=`); then the tail
(32 KiB) of the previous boot's black box as `prevboot` lines; then the
queue, oldest first: the records of this boot logged before the network
came up are the replay. A `[netlog] sent= dropped= queued= errors= bytes=
boot_id= boots= identity= base=` record is logged every 60 s when the
counters changed (every 10 minutes otherwise); it goes into `BOOT.LOG` too.
A shutdown or restart (`power.c`, also the forced path) logs the final
statistics record and waits at most 1 s for the queue to empty, after the
storage flush (so its records reach the LAN too) and before the device
quiesce stops the network (review L5).

Restart contract for the other lanes (review L5): call
`netlog_flush(NETLOG_FLUSH_MS)` (`<ciuki/netlog.h>`, 1000 ms) right before
`kernel_reboot()`. With interrupts on (task context) it waits at most the
bound while the core sends; with interrupts off it sends the newest 64
records by the polled panic path. `core/reboot.c` defines a weak default
that returns 0, so a kernel or a harness without netlog links without an
undefined weak symbol. The fatal screen's restart already calls it; the
update lane's reboot after applying a package calls it the same way.

**N6. Crash records (panic path).** As netconsole's netpoll: after the
panic records are written (`rec_emit_panicsafe`, which also feeds the
black box), `panic()`, `panic_frame()` and the double-fault handler call
`netlog_panic_flush()`, which sends the newest 64 queued records and the
panic records by polled transmit: `netif_emergency_transmit()` uses the
driver's transmit and its receive poll (to retire a busy descriptor) with
interrupts off, only when no thread owns the device mutex and the device
is a native (not NDIS-hosted) running one, at most 4000 attempts per frame
and three consecutive failures per flush. Frames are built by netlog itself
(Ethernet II, IPv4 with DF and header checksum, UDP with checksum) from the
route the core published (MACs, addresses, ports, host name). When this
cannot send (no route yet, device busy, NDIS driver), the crash record is
still in the black box: the next boot streams it as `prevboot` lines right
after its hello. A software watchdog that restarts through `power.c` is
covered by N5's flush; one that panics is covered here.

**N7. Configuration and precedence.**

1. QEMU only: fw_cfg item `opt/it.alcybercloud.ciukios/netlog` (read when
   SMBIOS says QEMU), same tokens as BOOT.CFG. A QEMU run streams without
   rebuilding the image and without becoming a test request.
2. BOOT.CFG token, like Linux's `netconsole=`: `netlog=<a.b.c.d>[:port]`,
   `netlog=broadcast[:port]` (QEMU only), `netlog=0` (off, wins over
   everything else on the line). The loader, which refuses unknown tokens, accepts
   `netlog=` followed by 1 to 21 printable characters and leaves it in the
   copied options (`src/boot/ciukldr/menu.inc`, 48 bytes of the 647 free);
   the kernel validates the value.
3. `C:\SYSTEM\SETTINGS\netlog.cfg` (at most 1024 bytes; `#`/`;` comments):

   ```ini
   # CiukiOS netlog (trial configuration)
   enabled=1
   collector=192.168.1.20
   port=5514
   ```

   `collector=broadcast` sends to 255.255.255.255, under QEMU only (on
   hardware it is refused: `reason=broadcast_hardware`). `enabled=0`
   disables. This file is the settings source of the trial configuration
   (the update lane's `trial.cfg` carries no `netlog_*` keys). An unknown key, a duplicate key or an
   invalid value makes the file invalid (netlog stays off; the reason is
   logged).

No source means off: release images carry neither the token nor the file.
A trial configuration adds `netlog=<development PC address>` to the
hardware BOOT.CFG, or ships `netlog.cfg`. The decision is logged once:
`[netlog] config source=qemu|boot|file|none reason=token|saved|absent|
invalid|invalid_token|read_failed|broadcast_hardware|not_lan_address
state=on|off collector=... port=... system_logs=0|1 queue=... records=...
dropped=...`. DHCP option 7 (Log Server, RFC 2132 3.7) is not used: QEMU's
user network and consumer routers do not serve it, and requesting it needs
another upstream lwIP patch.

**N8. Identity of a boot.** The boot id (PROCID) is random per boot
(`net_stack_random_id`, the stack's seeded generator). Netlog reads the
update lane's `[update] identity=<id> base=<image sha256>` record and
`[bootstat] bound ... boot=<n>` (the persistent boot counter in CBS1) as
they are logged, and repeats them in the hello and statistics records, so
the collector can name the boot's file without a dependency between the
lanes. Without the update lane's record the hello says `identity=none
base=none`, and the collector uses its `--image-sha` option.

**N9. SYSTEM logs.** What SYSTEM appends to `C:\SYSTEM\LOGS` (its own jobs
and the administrators' maintenance reports `SCANDISK.LOG`, `SFC.LOG`) is
streamed line by line after the write succeeds (`syslog`, APP-NAME = file
name), but only to a unicast collector named explicitly in `netlog.cfg`
or `BOOT.CFG` (`system_logs=1` in the config record): the folder is
`POLICY_SECRET` (`fs/security_policy.c`), so never to a broadcast and not
to the QEMU item's collector (review M6). Per-user logs and crash reports
in profiles are never streamed (the XP Event Log model of `fs/sysvc.c`:
they belong to the user).

**N10. Collector.** `scripts/netlog_recv.py` is a long-lived process the
lead starts once. It parses RFC 5424, keeps one session per (source
address, boot id), and writes `legacy/local/physical/<image-sha8>/net/
boot-<boots>-<identity8>-<boot_id>.log` (untracked) plus an `index.tsv` row
per boot. Files are opened for append only: a new boot always has a new
boot id and so a new file; a restarted collector continues the same boot's
file (its lines wait in memory until a hello or statistics record names
the boot, at most 90 s). Gaps in the capture-ordered sequence ids are
written as `# netlog-recv gap: N record(s) missing before sequenceId=S`;
previous-boot lines start with `[prevboot] `, SYSTEM log lines with
`[syslog <NAME>] `.

### Limits

- UDP is lossy by design (RFC 5426 4.1); loss inside CiukiOS is counted
  (`dropped`), loss on the LAN shows as gaps at the collector.
- The panic path cannot send through an NDIS-hosted driver, while a thread
  holds the device mutex, or before the first successful pass (no route);
  the next boot's `prevboot` lines then carry the crash record.
- The kernel's TCP/IP worker must run for the normal path: a hang with
  interrupts on but the network worker starved delays records until the
  watchdog's restart (N5's flush) or the next boot (`prevboot`).
