# CiukiOS update, recovery and LAN access (fx-ota)

- **Directive:** `docs/directives/fx-ota.md` (owner decisions 2026-11-08 23:53-23:55).
- **Lanes:** three lanes share this document and each owns its section:
  **netlog** (live log streaming), **update** (signed update packages,
  boot-time apply, rollback, Last Known Good loader fallback, trial
  settings, host tools; sections 1-10) and **ssh** (SSH server, remote
  shell, trial control; sections 11-13). The SSH server replaces the custom
  LAN debug service first named in the directive. The lead merged the lane
  copies of this file keeping every section.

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

## 11. SSH server: research and decisions (SSH lane)

### 11.1 Sources

| Topic | What was read | Source |
| --- | --- | --- |
| Dropbear 2026.94 (23 July 2026) | release list, `CHANGES` (2026.93 fixed an X11 use-after-free and an out-of-bounds read in utmp handling; 2026.94 fixed the scp build and ipv6 bracket printing), `LICENSE` (MIT for Dropbear, libtomcrypt and libtommath, public-domain curve25519/ed25519 reference code), `INSTALL.md`, `MULTI.md`, `SMALL.md`, `src/default_options.h`, `src/sysoptions.h`, `src/config.h.in` (158 configure macros), `Makefile.in` object lists, `svr-main.c`, `svr-chansession.c`, `svr-auth.c`, `svr-authpubkey.c`, `common-session.c`, `dbrandom.c`, `netio.c`, `sshpty.c`, `scp.c` | [matt.ucc.asn.au/dropbear/releases](https://matt.ucc.asn.au/dropbear/releases/), [CHANGES](https://matt.ucc.asn.au/dropbear/CHANGES); archive `build/downloads/dropbear/dropbear-2026.94.tar.bz2`, SHA-256 `e098034a…ae81` pinned in `config/dropbear.json` |
| Dropbear porting requirements | POSIX sockets with `getaddrinfo` (IPv4 is enough: `fake-rfc2553.c` supplies `getnameinfo`, `sockaddr_storage`, `in6_addr` when the platform lacks them); `fork()` per connection and per shell, or `vfork()`+re-exec on uClinux (no-MMU targets, `DROPBEAR_VFORK`); `openpty()` or `/dev/ptmx` for the session pty, `tcgetattr`/`tcsetattr` for the RFC 4254 terminal modes; `crypt()` for password authentication (`svr-authpasswd.c`); entropy from `getrandom()` or `/dev/urandom` (`dbrandom.c` `seedrandom`); host keys loaded from files or generated at the first connection with `-R` (`DROPBEAR_DELAY_HOSTKEY`, `svr-kex.c svr_ensure_hostkey`); bundled libtomcrypt and libtommath selected by `tomcrypt_dropbear.h`; ed25519 host and user keys (`DROPBEAR_ED25519`, default on) | the files above |
| TinySSH | server only, no password authentication, ed25519 only, depends on tcpserver/inetd for the accept loop and on the platform's `fork`/`execvp` for the shell; smaller but a less common client-compatibility surface (no RSA/ECDSA user keys, no scp/sftp program) | [tinyssh.org](https://tinyssh.org/) |
| OpenSSH `sftp-server` vs scp | `sftp-server` is a separate program spoken over the "sftp" subsystem (RFC 4254 6.5), needs `fstatat`, `readlink`, `utimes`, `chmod`/`chown`, symlinks and `openat`; Dropbear ships scp (a BSD scp with a `-t`/`-f` server side started as an ordinary command over the session) and no sftp-server | OpenSSH `sftp-server.c`, Dropbear `src/scp.c`, `default_options.h` `DROPBEAR_SFTPSERVER`/`SFTPSERVER_PATH` |
| SSH protocol | transport (RFC 4253: key exchange, host key authentication, encryption, MAC), user authentication (RFC 4252: "publickey", "password" methods, failure/success messages), connection (RFC 4254: sessions, pty-req, env, shell/exec/subsystem, window-change, exit-status, terminal mode encoding in section 8) | [RFC 4253](https://www.rfc-editor.org/rfc/rfc4253), [RFC 4252](https://www.rfc-editor.org/rfc/rfc4252), [RFC 4254](https://www.rfc-editor.org/rfc/rfc4254) |
| RFC 1918 | private address blocks 10/8, 172.16/12, 192.168/16 | [RFC 1918](https://www.rfc-editor.org/rfc/rfc1918) |
| CiukiOS processes | no `fork`/`vfork`/`exec` (`sdk/libciuki/excluded.c`, ENOSYS); `ciuki_spawn(path, argv, envp, fd map, count, flags)` (system call 16, `proc/spawn.c`) with an explicit `{source, target}` descriptor map; a child inherits the parent's credential and only mapped descriptors (`proc_inherit`, same credential required); `waitpid` with `WNOHANG`, `SIGCHLD`; `ciuki_proc_terminate` (call 71); the Terminal's `apps/terminal/native_commands.c` runs programs over pipes this way | `src/kernel/proc/spawn.c`, `process.c`, `sdk/libciuki/posix.c` |
| CiukiOS POSIX subset | newlib libc plus libciuki: BSD sockets over lwIP (`AF_INET` only, 48 sockets, 16 per process, listen backlog 4, `SO_REUSEADDR`, `TCP_NODELAY`, `poll`/`select` on sockets and pipes, `O_NONBLOCK`), `pipe()` (4 KiB kernel ring, pollable), `getentropy()` (call 91, 256 bytes per call, EAGAIN until seeded), `getpwnam` through the ACCOUNTS service; no pty, termios, `setsid`, `crypt`, `syslog`, `utmp`, `getnameinfo`, `fnmatch`, `writev`, `getrlimit`, `gethostname`, `basename`; signals INT, ILL, ABRT, BUS, FPE, KILL, USR1, SEGV, USR2, PIPE, TERM, CHLD; `sigaction` accepts only `SA_SIGINFO` | `sdk/libciuki/*.c`, `src/kernel/net/lwip/sockets.c`, `src/kernel/proc/syscalls_signal.c`, `build/tools/ciuki-sdk/sysroot/include` |
| Console/terminal programs | the Terminal (`apps/terminal`) is a desktop program with its own command interpreter; a native child gets pipes as fds 0-2 and no tty; `/dev/console` is write-only and returns POLLNVAL to `poll`; `isatty()` is always 0 | `apps/terminal/native_commands.c`, `src/kernel/fs/devnodes.c`, `sdk/libciuki/posix.c` |
| User accounts and roles | SYSTEM uid 0, CiukiAdministrator 500, Guest 501, users from 1000; Administrators 544; the ACCOUNTS service (open to everyone for LOOKUP: name, uid, type) and the AUTH service (password verification, a challenge flow bound to the console's LOGON instance; only the LOGON and LOGON_UI roles may call it: `security_service_allowed`, `acct_submit`); fixed role images started by PID 1 (`security_role_image`, `supervisor_spawn_security_role`); one interactive session at a time (`session_reserve` EBUSY); `SPAWN_CREDENTIAL` (another user's credential) only for the LOGON role and without a descriptor map; administrator checks: SYSTEM with session 0 or group 544 (`sysvc_admin`), `security_admin` | `src/kernel/proc/security.c`, `apps/accounts/service.c`, `docs/design/user-security-kernel.md` |
| Power and display | call 73 authorizes the session desktop, Setup, LOGON and LOGON_UI (`power_authorized`); the panel can be read by the kernel's `fbdev_capture()` (native-byte snapshot) used by the desktop's `W32_DISPLAY_CAPTURE` | `src/kernel/core/power.c`, `display_present.c`, `drivers/fbdev.c` |

### 11.2 Decisions

- **D1. Dropbear, not TinySSH or an own implementation.** Dropbear is the
  server used by embedded Linux for twenty years, MIT licensed, bundles its
  crypto (no external dependency), supports ed25519/ECDSA/RSA user keys and the
  OpenSSH client's default algorithms (curve25519-sha256, chacha20-poly1305,
  aes-ctr, hmac-sha2-256), ships scp, and keeps its per-platform
  assumptions behind configure macros that a hand-written `config.h` can set.
  TinySSH needs an external inetd and `fork`/`exec` for the shell (the very
  things CiukiOS lacks) and would still need the same port work; an own
  implementation would be new crypto code. Dropbear's own crypto is the only
  cryptography added (the update lane uses BearSSL for signatures; the two do
  not share code and are not expected to).
- **D2. Process model: spawn instead of fork, and the shell runs in the
  service's SYSTEM lineage.** The listener accepts and starts a second copy of
  the service image with the socket as fd 0 and the pre-authentication pipe as
  fd 3 (`sshd -i -2 3`: Dropbear's own inetd and re-exec paths, upstream code
  with two guarded hunks). The session spawns `/Programs/ciuki-shell` over
  pipes. A kernel credential switch for the remote shell was examined and
  deferred: `SPAWN_CREDENTIAL` is LOGON-only, refuses descriptor maps and needs
  a session, and the kernel allows one interactive session (the console
  desktop) at a time; giving remote shells their own session kind touches the
  session, console and launch records of `security.c`. Instead the shell knows
  the authenticated account and its type (`CIUKI_SSH_USER`, `CIUKI_SSH_ADMIN`
  from the ACCOUNTS LOOKUP) and enforces the rule itself: a standard account
  gets the read-only built-ins (help, whoami, ciuki-status, ciuki-logs, dir,
  type); programs, `ciuki-update`, `ciuki-run`, `ciuki-stop`,
  `ciuki-screenshot`, reboot and shutdown need an administrator account. The
  environment comes from the service, never from the client (Dropbear accepts
  no client `env` requests). This is the Windows service model (a service runs
  as LocalSystem and checks the caller's token); the kernel-level remote
  session is listed as a follow-up (13.2).
  **Review amendment (lead decision, 2026-11-09):** because the shell is
  SYSTEM, (a) only enabled, non-guest **administrator** accounts may
  authenticate at all (`ciuki_auth.c`: the LOOKUP flags' enabled bit and the
  ACCT_ADMIN type; others are ENOENT like unknown names) and the shell exits
  for anything else; a standard account would otherwise read `users.dat`,
  the host key, the registry hives, other profiles and the SECRET logs
  through `type`/`dir`/scp; (b) an SSH administrator is accepted **for trials
  only with these limits**: scp destinations and screenshots go under
  `/Documents/` (the update lane's staging input `/Documents/Updates`) or a
  profile, SECRET and SEALED paths (the kernel's `security_policy.c` defaults
  plus `/System/Update`, `/System/Rollback`, `/System/Settings/SSH`,
  `trial.cfg`) are refused for every read or write by the shell's own
  classification (`shell/paths.c`), system files change only through
  `ciuki-update`'s signed manifest, `ciuki-stop` refuses SYSTEM processes
  that are not the shell's own `ciuki-run` descendants, `type` refuses binary
  files, and every refusal is logged. `ciuki-run <program>` still starts
  programs as SYSTEM: that is the trial administrator's authority, recorded
  in the log.
- **D3. Keys live under `/System/Settings/SSH/u<uid hex>/authorized_keys`.**
  A profile folder exists only after the account's first logon, so a trial
  image cannot carry `~/.ssh/authorized_keys` for an account that has never
  logged on at the console. `/System/Settings` is PROGRAM class (everyone
  reads, administrators and SYSTEM write), so a standard account cannot add
  keys for itself or another account; public keys are public. OpenSSH's
  `authorized_keys` syntax is kept (Dropbear parses it, options included).
  The folder is keyed by uid like the profile roots (CiukiAdministrator is
  `u000001f4`), so a renamed account keeps its keys and names with spaces or
  mixed case never appear in a path.
- **D4. Public keys first; the account password fallback is compiled out
  (`DROPBEAR_SVR_PASSWORD_AUTH 0`) until the kernel offers a verification
  route to the SSH role.** Password verification is the AUTH service's
  challenge flow, reserved to the LOGON and LOGON_UI roles and bound to the
  console's logon instance (`acct_submit`: `subject.role == LOGON`,
  `console`/`authentication_epoch`); the SDK has no `crypt()` and the account
  verifiers never leave the service. Adding a "verify for a remote session"
  operation to the sealed account service and the kernel's service table is a
  change to the audited security contract and is written up as follow-up
  13.1; with it, Dropbear's `svr_auth_password` needs a four-line hook.
  The trial configuration installs the owner's and the lead's keys, which is
  what the autonomous cycle needs.
- **D5. Pseudo-terminal: pipes plus a line discipline in the shell.** CiukiOS
  has no tty layer; the directive asks for "the pty/console plumbing the port
  needs". Dropbear's pty request is answered by `ciuki_pty_open` (a handle and
  the window size), the shell is spawned over pipes with stderr merged into
  stdout and `CIUKI_PTY=1`, `COLUMNS`, `LINES` in its environment, and the
  shell echoes, edits the line (Backspace, DEL, Ctrl-U, Ctrl-C, Ctrl-D,
  escape sequences), ends lines with CR LF and relays `ciuki-run` programs
  with Ctrl-C mapped to `ciuki_proc_terminate`. The client's terminal modes
  (RFC 4254 8) are decoded and dropped (`tcsetattr` reports ENOTTY); a later
  window change is not propagated (no SIGWINCH). A kernel pty device would
  add a tty layer the rest of the system does not use.
- **D6. LAN only, port 22, off by default.** The accept loop refuses, before
  any protocol byte is sent, a peer outside RFC 1918/loopback, a connection
  whose local address is not an Ethernet interface's address with the link up
  (`ciuki_net_info` CONFIG lists the NICs only; dial-up, DCC and PPTP
  addresses live in the dial-up record and never qualify), and a peer outside
  that interface's subnet (`port/ciuki_guard.c`); QEMU user-mode connections
  arrive from 10.0.2.2 on the guest's 10.0.2.0/24. The listener also refuses a
  connection while `CIUKI_SSH_SESSIONS_MAX` (4) session processes are alive
  (counted through `ciuki_proc_list`), and Dropbear is built with
  `MAX_CHANNELS 2` and `MAX_UNAUTH_CLIENTS 2`, so a client cannot exhaust the
  64-process table or the 48 sockets. PID 1 starts
  `/System/Services/sshd` (kernel role `CIUKI_SECURITY_ROLE_SSHD` 9) only when
  `C:\SYSTEM\SETTINGS\trial.cfg` has `ssh=1` or the boot options carry the
  token `ssh=1` (`system_settings.c`, `supervisor.c`); release images have
  neither. The loader's menu entry "CiukiOS with network access for
  development" is the real-mode side of the same token and is a follow-up
  (13.3): the kernel accepts the token today through `BOOT.CFG`
  (`ciuki_boot_config_set`, administrators).
- **D7. One ed25519 host key, generated crash-safely at service start under
  the SECRET folder.** When `/System/Security/SSH/dropbear_ed25519_host_key`
  is missing or does not load (a short file after a power cut), the listener
  generates a key from the kernel entropy source (`getrandom()` over
  `getentropy`, system call 91) into `<key>.new`, `fsync`s it, moves an
  unreadable old file to `<key>.bad`, renames `.new` into place and `fsync`s
  the folder (`svr-runopts.c ciuki_hostkey_prepare`); Dropbear's own
  link-then-fallback path is not used because `link()` is ENOSYS and the
  fallback rewrites the final name in place. The kernel's `open()` accepts
  only `O_ACCMODE|O_CREAT|O_EXCL|O_TRUNC|O_APPEND|O_NONBLOCK|O_DIRECTORY|O_CLOEXEC`
  (`file_open_flags`), so `O_NOFOLLOW` is defined as 0 for the port (FAT has
  no links). RSA and ECDSA are compiled out (`DROPBEAR_RSA 0`,
  `DROPBEAR_ECDSA 0`: a 2048-bit RSA generation on a Pentium III takes
  minutes, and one key type means one file to make safe), so only ed25519
  *user* keys are accepted either; `ciuki_ssh_setup.py` refuses other key
  types. The post-quantum hybrids (sntrup761, mlkem768) are off for the same
  CPU reason; OpenSSH falls back to curve25519-sha256.
- **D8. Logging: every session and command twice, sanitised.** Control
  characters in a logged line (a command line may carry `\n` or escape
  sequences) become `.` (`port/ciuki_text.c`) so no record can be forged and
  no terminal driven by a log viewer. Dropbear's log lines
  (`LOG_COMMANDS 1`: "User X executing 'cmd'", key fingerprints, failures,
  exits) and the shell's audit lines ("shell user=… cmd …", refusals,
  screenshots, power requests) go to the kernel log (system call 2, "[user
  <pid>] [sshd] …" in the serial capture and `BOOT.LOG`, streamed by the
  netlog lane) and are appended to `C:\SYSTEM\LOGS\SSH.LOG` (rotated to
  `SSH1.LOG` at 256 KiB). `ciuki-logs ssh` prints it.
- **D9. Reboot, shutdown and the screenshot through the kernel, bounded to the
  service lineage.** `power_authorized` and the new `DISPLAY_GET_CAPTURE`
  devctl accept a live SYSTEM process whose own role or whose parent chain
  (at most four hops) holds the SSHD role (`security_sshd_lineage`): the
  service, its session, the shell and the programs the shell starts. A
  user-credential child never qualifies. The capture is the kernel's
  `fbdev_capture_rows()` of the panel, taken in bands of at most 64 KiB of
  native rows and converted to XRGB8888 into the pinned user buffer (no
  frame-sized contiguous kernel allocation whatever the mode), written by the
  shell as a 24-bit BMP under `/Documents` or a profile.

## 12. SSH service: what was built

### 12.1 Images and the build

| Path | Program | Built by |
| --- | --- | --- |
| `/System/Services/sshd` | Dropbear 2026.94 server, CiukiOS port (role image) | `apps/sshd/build_sshd.py` (`apps/build_apps.py`, `scripts/build_image.py`) |
| `/Programs/scp` | Dropbear scp (server side `-t`/`-f`) | same |
| `/Programs/ciuki-shell` | the remote command shell (`apps/sshd/shell`) | same |
| `/system/licenses/dropbear-2026.94.txt` | Dropbear `LICENSE` | same |

`build_sshd.py` extracts the pinned archive (`config/dropbear.json`: URL,
size, SHA-256, no download) under `build/external/dropbear-2026.94/`, applies
`apps/sshd/patches/0001-ciukios-port.patch` (every hunk guarded by
`__CIUKIOS__`, the SDK's own macro), generates `default_options_guard.h` the
way `ifndef_wrapper.sh` does, and compiles with `ciuki-cc` the upstream server
object list (`sshpty.o` and `svr-authpasswd.o` replaced by the port),
libtomcrypt and libtommath (configured by `tomcrypt_dropbear.h`) and the port
layer, using `apps/sshd/port/config.h` and `localoptions.h` instead of
`./configure`. The three ELFs pass `sdk/tests/check_sdk.py` (static i386,
three LOAD segments, no undefined symbols, x87 only).

### 12.2 The port layer (`apps/sshd/port`)

| File | Role |
| --- | --- |
| `config.h`, `localoptions.h` | configure results and options (11.2) |
| `ciuki_port.h` | force-included: `SA_NOCLDSTOP 0` (the kernel accepts only `SA_SIGINFO`), the signal numbers Dropbear names in its table, `struct rlimit`, `AF_UNIX`/`PF_UNSPEC`, mode bits, `F_OK`, `timercmp`, prototypes of the port |
| `include/` | `termios.h` (Linux values for the RFC 4254 mode table), `sys/ioctl.h`, `sys/un.h`, `sys/uio.h`, `sys/random.h`, `syslog.h`, `netinet/ip.h` |
| `ciuki_compat.c` | `setsid`, `getrlimit`/`setrlimit`, `gethostname`, `clearenv`, `initgroups`, `lstat`, `access`, `utimes`, `ioctl`, `getrandom` (over `getentropy`), `writev`, `syslog` stubs, `gethostbyaddr`, folder creation |
| `ciuki_peer.c` | the RFC 1918 rule (host-testable) |
| `ciuki_guard.c` | Ethernet-interface/subnet admission and the live-session count (D6) |
| `ciuki_text.c` | log line sanitising (D8, host-testable) |
| `ciuki_log.c` | kernel log line + `SSH.LOG` append/rotation |
| `ciuki_auth.c` | account lookup (ACCOUNTS LOOKUP, admin flag, fixed profile root and shell), `authorized_keys` path |
| `ciuki_spawn.c` | the session spawn (`sshd -i -2 3`) and the command spawn over pipes |
| `ciuki_pty.c` | pty handles, window size, `tcgetattr`/`tcsetattr` (ENOTTY) |
| `ciuki_scp_compat.c` | `fnmatch` for scp |

The patch touches `svr-main.c` (folders, LAN rule, spawn), `svr-chansession.c`
(pty emulation, `ciuki_command` with the environment builder),
`common-session.c` (`fill_passwd`), `svr-auth.c` (no `/etc/shells`),
`svr-authpubkey.c` (key path and FAT permissions), `svr-runopts.c` (`-2`,
foreground, `ciuki_hostkey_prepare`), `svr-session.c` (log route),
`sysoptions.h` (`MAX_CHANNELS` overridable), `runopts.h`.

### 12.3 Kernel changes

| Change | Where |
| --- | --- |
| `CIUKI_SECURITY_ROLE_SSHD 9u`, role image `/System/Services/sshd`, `security_sshd_lineage()` | `abi.h`, `proc/security.c`, `security.h` |
| PID 1 starts the role after LOGON when `system_ssh_enabled()`; `trusted_roles` sized by the new role (restart on death like the other roles) | `proc/supervisor.c` |
| `ssh=1` from `trial.cfg` (header-only `system_ssh_parse`) or the boot options | `core/system_settings.c`, `ciuki/system_settings.h` |
| `power_authorized` accepts the lineage (SYSTEM route: REBOOT, OFF) | `core/power.c` |
| `DISPLAY_GET_CAPTURE 0x53540007` + `struct ciuki_display_capture` (48 bytes), `display_capture_system()` | `abi.h`, `core/display_present.c`, `proc/syscalls_file.c`; rows in `tests/host/abi_layout_test.c`, devctl uniqueness check |

### 12.4 Enabling and provisioning

`scripts/ciuki_ssh_setup.py --stage DIR` (or `--image <trial image>`, mtools
at LBA 2048) reads `legacy/local/ssh/owner_ed25519.pub` and
`lead_ed25519.pub` (public `ssh-ed25519` lines only; a private key or another
key type is refused) and writes
`System/Settings/SSH/u000001f4/authorized_keys` (`--account-uid`, default 500
= CiukiAdministrator; SYSTEM and Guest refused) and `System/Settings/trial.cfg`
with `ssh=1`, `trial=1` and any `--trial-cfg key=value` (merged into an
existing file). The canonical `build/f0/ciukios.img` is refused and no image
is copied by the script: `--image` is for the trial image the build chain
already produces for the hardware or a QEMU run (before its SHA-256 is
recorded), `--stage` for build-time staging. `ciuki-update trial on ssh=1`
from the machine does the same at run time (the update lane's parser keeps
unknown keys).

### 12.5 The remote shell

`ssh -i legacy/local/ssh/lead_ed25519 CiukiAdministrator@<ip>` gives the
interactive shell (administrator accounts only, D2); `ssh … CiukiAdministrator@<ip> 'ciuki-update status'` runs
one command; `scp -i … file CiukiAdministrator@<ip>:/Documents/Updates/`
transfers (the session runs `/Programs/scp -t /Documents/Updates/`).
Built-ins: `help`, `whoami`, `ciuki-status` (build id, installed identity =
SHA-256 of `SFC.LST`, base image from `/System/Update/BASE.TXT`, `BUILD.TXT`
lines, uptime, boot options, network), `ciuki-logs [list|boot|boot1|boot2|ssh|name]`,
`dir`, `type` (text files, not protected paths), `exit`, `ciuki-update …`
(`/Programs/ciuki-update`, the update lane), `ciuki-run <program> [args]`
(relayed console, Ctrl-C ends it, output drained for at most 2 s) and
`ciuki-run --list`, `ciuki-ps`, `ciuki-stop <pid|name>` (never a SYSTEM
process outside the shell's own descendants), `ciuki-screenshot <file.bmp>`
(under `/Documents` or a profile), `reboot`/`ciuki-reboot`, `shutdown`, `scp
-t|-f <path>` with the path rule of D2, and any other `/Programs/<name>` as a
program. `scripts/ciuki_deploy.py` (update lane)
should be called with `--user CiukiAdministrator`; its defaults
`--reboot-command ciuki-reboot` and `--logs-command ciuki-logs` match.

## 13. Follow-ups and what needs physical access (SSH lane)

- **13.1 Password fallback.** Needs an account-service operation "verify
  credentials for a remote session" permitted to the SSHD role (kernel
  `security_service_allowed` + `acct_submit`'s role rule + a non-console
  branch in `acct_auth_execute`), then `DROPBEAR_SVR_PASSWORD_AUTH 1` with
  `svr_auth_password` calling it instead of `crypt()`.
- **13.2 Per-account kernel credential for remote shells.** A non-interactive
  session kind in `security.c` (`session_reserve` allows it beside the
  console session; `SPAWN_CREDENTIAL` accepts a pipe map for the SSHD role);
  then the shell runs as the account and the administrator rule becomes the
  kernel's. Until then D2 applies.
- **13.3 Loader menu entry** "CiukiOS with network access for development"
  writing `ssh=1` into the boot options (real-mode `menu.inc`, byte budget).
- **13.4 sftp.** OpenSSH's `sftp-server` needs `openat`/`fstatat`/symlinks the
  SDK lacks; scp covers the trial cycle.
- **Physical access:** a machine whose network is not up (no DHCP lease, no
  cable, a NIC without a driver) cannot be reached; the SSH service never
  changes the network configuration. Everything else of the trial cycle (stage,
  reboot, confirm, rollback, logs, screenshots) runs from the development PC.
