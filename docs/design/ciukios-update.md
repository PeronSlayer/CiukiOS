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

## Shared shell links (fx-commondesktop, lead round-2 amendment)

Keep the cup=1/2 container, INCLUDE set and device update agent unchanged.
The host INCLUDE tuple selects package files. The existing device
`update_path_allowed()` applies a deny-list and path grammar, not an INCLUDE
allow-list; its broader signed-path acceptance remains unchanged by the
amendment. The boot installer separately restricts destination paths to the
listed Desktop/Programs leaves.
The image builder stages builder-owned common Desktop/Programs links under
`/System/Assets/shell-links/`, an existing INCLUDE and SFC root. Public and
private manifests are separate; private staging records require the existing
`--with-private-payloads` opt-in and are excluded from SFC/BUILD identity.
Opt-in base manifests/states supply previous private records for replacement
and deletion; an image sidecar is trusted only when its image hash matches.
Public state files retain prior private ownership evidence without shipping
those files, so a later opt-in removal remains possible. INCLUDE and SFC
selection rules themselves do not change.
Each manifest line is `sha256 relative-shell-path`, UTF-8, LF terminated;
objects use their SHA-256 as an ASCII filename. This carries Unicode names
without extending the update agent's printable-ASCII path grammar.

A kernel boot step after update/rollback and before files bootstrap reconciles
these manifests into `/Windows/Desktop` and `/Windows/Start Menu/Programs`.
It runs with a kernel VFS table, before any user session, and never scans
shell folders to infer ownership. State outside the update/SFC roots records
each relative name and last installed SHA-256. An absent, unseen path is
installed; an existing matching fresh-image link is adopted; a different
existing link is blocked permanently. Recorded missing or changed links are
preserved. An upgrade replaces only matching installed bytes; retirement
removes only matching installed bytes. Retired entries distinguish system
removal from user deletion so reverting the staged manifests restores the
previous owned set. Unknown/modified user links survive rollback as well.

State is SYSTEM-only (`POLICY_SEALED`) and retains at most 256 names over
its lifetime; exhaustion fails with ENOSPC instead of discarding tombstones.
State uses two checksummed generations. An operation records its intent
before deleting/renaming a target; its verified temporary link stays outside
update roots until publication. Resume completes only an absent target or a
matching old/new copy and preserves any user modification. Invalid manifests
or unrecoverable state fail closed with a boot-log error, without a panic.
A first rollback into a kernel predating this installer restores staging
files through cup=1/2 but cannot execute the new reconciliation hook. This
bootstrap rollback limitation needs the lead's disposition; it does not
require two packages for forward installation. Between installer-capable
versions, restored catalogues reconcile the previous owned set.
Host tests do not qualify physical power-cut durability; the round-1 FAT
directory-growth crash regression is saved separately for the storage lane.

Research: the local Microsoft Windows 98 Resource Kit
`build/rskt/wrkc07_3.htm` (profile contents), `wrkc07_4.htm` (application
installation note) and `wrkc08_6.htm` (custom shell folders) describe optional
per-user Desktop and Start Menu folders. They do **not** establish automatic
common-folder merging: the installation note says other users create their
own shortcuts. CiukiOS retains its existing common-folder merge as explicitly
required; Microsoft's [CSIDL common folders](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
document the all-user behavior. `users_profile()` provides personal paths;
`links_list()` also scans both common roots for every profile.
[Wine wineboot](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c)
distinguishes Win9x WININIT preboot operations from NT pending renames and
from per-user logon startup. That supports boot ordering here, not using a
user StartUp link. Microsoft's [MoveFileEx](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa)
likewise documents ordered reboot operations and privileged callers; this
is a separate NT mechanism, not evidence about Win98 profiles.

## 1. Reference behaviour and sources

### Native image path handling (fx-updlayout)

`make_update.py` reads raw FAT volumes through mtools. The upstream
[mtools manual](https://www.gnu.org/software/mtools/manual/mtools.html)
defines `-i image` and `::/path` as paths inside that physical volume; these
tools cannot apply CiukiOS namespace views. Before extraction, read the
physical `/System/Update/NATIVE.LAY` marker. With it, resolve logical names
through `scripts/native_layout_views.py` plus the marker's machine views,
exactly as the image builder proves its `placed` map and the kernel binds
`native_namespace.c`. Without it, retain layout-0 paths. Base and target are
detected independently; the host's current image-layout configuration is
irrelevant. `config/native-layout-classes.json` classifies consumers for the
layout audit; the executable mapping comes from the shared folder/view table
and the image's marker, including bundled applications and native commands.
Malformed markers are refused. Recursive inventories of DOS/Web map their
physical prefixes back to logical names. All extraction, delta base lookup,
private payloads and split identities use that same boundary.

CUP entries, SFC lines and build/state manifests retain **logical paths**.
The installed VFS resolves every update open, mkdir, rename and delete; paths
inside the pinned Update/Rollback trees retain their logical suffix as an
archive key. `native_layout_boot()` runs before `update_boot_service()`.
SFC/recovery use the same VFS view. VMM.ELF, BOOT.CFG, HWPROF.CFG,
DOSBOOT.CFG, DOS, Update and Rollback remain in the physical `/System`
anchor, including the loader fallback `/System/Rollback/System/VMM.ELF`.
Updates preserve the installed marker; they do not migrate layouts or install
new namespace views. An added file uses the installed view of its logical
parent. In particular, an update from a differently laid out image still
keeps the installed system's namespace.

This preserves the early ordered replacement model documented by upstream
[Wine wineboot](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c)
(Win9x `wininit`, distinct from NT pending renames). The Windows 98 Resource
Kit, `build/rskt/wrkc27_3.htm`, “Checking for Correct File Versions” and
“Replacing Corrupted Files”, requires checking altered/deleted system files
and backing up the current file before restoration. That supports retaining
the logical SFC baseline and rollback copies while changing only FAT access
on the package-building host.

### fx-updateux: live installation and consent (supersedes D1)

Research: Microsoft's [System Reboots](https://learn.microsoft.com/en-us/windows/win32/msi/system-reboots)
and [Restart Manager](https://learn.microsoft.com/en-us/windows/win32/rstmgr/about-restart-manager)
describe detecting holders, offering to close applications, and requesting a restart
when critical files remain in use. This is a behaviour model, not a claim that
Vista's Restart Manager exists in Windows 98. Microsoft's [MoveFileEx](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa)
documents ordered NT PendingFileRenameOperations. Microsoft's archived [MoveFileEx reference](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_9oe0.htm)
and [KB 300920](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/300/920.HTM)
document the distinct WININIT.INI [rename] mechanism (vendor text on mirrors). The local Windows 98
Resource Kit, `wrkc27_2.htm` (Using Windows Update), describes selecting updates
and retaining the previous version through Restore.

Decision: new packages sign a restart-file count and a live/restart classification.
The kernel recomputes it; missing classification in an older package means restart.
Boot components, drivers, settings and hives are conservative restart classes.
DOS `.IMG` bases are live candidates only when no VFS holder uses that exact
file: `dosvm_disk.c` retains `base_open` through the VM lifetime and closes it
at disk close. Existing immutable BASES retention in the builder is unchanged.
Applications and their private assets, libraries, help and documentation can be
live candidates; open descriptions and loaded programs override that candidate.
Mixed packages stay whole: CUP signs one final identity and has no dependency
graph or intermediate identity to justify a split.

Live apply reuses the verified staging, rollback records and idempotent apply.
A deferred application/DOS/driver-file update can continue the installing start:
only publication of VMM.ELF requires reloading the kernel with an extra restart.
A resumed apply that finds VMM.ELF already installed also continues that start.
During preflight and publication an admission fence refuses new filesystem opens
from other tasks and new process starts, and excludes competing namespace
publication after draining an earlier writer; unrelated existing handles keep working.
Win32 loader source basenames are retained until process exit (at most 256
per process, allocation failure defers conservatively); matching a basename also
covers Windows/native aliases conservatively. Native executables and their app
folders are checked against live and preparing processes. Open native, DOS and
kernel descriptions are checked against the resolved FAT object. Fonts already
loaded by `sdk/libfont/font.c` use an independent memory buffer and
[FT_New_Memory_Face](https://freetype.org/freetype2/docs/reference/ft2-face_creation.html#ft_new_memory_face);
the file is closed after reading, so those buffers do not pin the source file.
Holders are named, never killed. The bounded list is refreshed on Retry; after
listed holders close, any remaining holders are shown. The user may close them and retry or leave the
package pending for a normal restart. Desktop polling exposes remote staging,
progress, outcome and restart consent, including at the next logon. The default
deployment tool never initiates a restart; explicit `--restart` is unattended use.

| Power cut during live apply | Recovery at the next start |
| --- | --- |
| Before PENDING is durable | Installed files unchanged; staging can be retried |
| PENDING exists, before any publication | Boot apply verifies and installs the complete package |
| Rollback copy, temporary file or in-place publication | Same signed rollback manifest identifies this transaction; boot apply resumes idempotently from retained staged/rollback bytes |
| Identity/version bookkeeping, before PENDING removal | Boot apply repeats finalization and removes PENDING |
| After PENDING removal | Complete file set and APPLIED.TXT are durable; rollback set remains selectable |
| Recoverable I/O failure during apply | Existing apply restores the rollback set; if restoration also fails, PENDING/recovery evidence remains for startup recovery |

This is the existing FAT durability contract, not a claim of hardware qualification.
With physical FAT metadata write-behind (`fat-metadata-write-behind.md`),
ordinary rename/delete success is cache completion. The updater explicitly
flushes rollback records before changing originals and final install names
before returning. It flushes restored targets before discarding rollback,
PENDING removal before reclaiming staged sources, and a purge's earlier
deletions before removing its retained manifest. Final flush errors propagate;
the transaction markers and on-disk formats are unchanged.
The fence is volatile; startup recovery runs before user programs can open targets.
A durable `RECOVER` marker distinguishes apply from rollback. It survives PENDING
removal while rollback runs, and is removed only after durable completion. An
interrupted rollback therefore resumes even if staging was already cancelled;
an interrupted final cleanup after publication only removes staging remnants.
If a resumed rollback restores VMM.ELF while the loader had loaded the newer
kernel (rather than FALLBACK), the recovery start reloads the restored kernel.
New staging and user cancellation refuse to discard an unfinished transaction.
Read-only STATUS uses a cached snapshot after its first query; verification/copy
updates that snapshot without disk reads, while boot-status counters refresh in
memory. Standard users can observe progress but cannot change update files.

| Model | What CiukiOS takes from it | Source |
| --- | --- | --- |
| Windows 98 `WININIT.INI` `[rename]` | Pending file operations recorded while the system runs and performed at the **next start, before the rest of the system loads**; `NUL` as the destination deletes; entries run in order; the file is renamed `WININIT.BAK` afterwards so the operations run once | Wine `programs/wineboot/wineboot.c` (`wininit()`: "Performs the rename operations dictated in %SystemRoot%\Wininit.ini", processed before `pendingRename()`), [raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c); the Resource Kit's "Finished updating files, continuing to load Windows" message (`build/rskt/wrkappd_3.htm`, `wrkc27_1.htm`, read in place) |
| Windows NT/XP `PendingFileRenameOperations` | The same model with the operation list in the registry; "the system moves the file immediately after AUTOCHK is executed, but before creating any paging files"; delete = empty destination; administrators or LocalSystem only; operations complete "in the same order that they were issued" | [MoveFileExA, MOVEFILE_DELAY_UNTIL_REBOOT](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa) |
| Windows 98 System File Checker | The sealed baseline of system files with size and SHA-256 (`C:\SYSTEM\SFC.LST`, G14 section 2.6); "Restore file" backs the current file up before replacing it | Resource Kit "Using System File Checker" (`build/rskt/wrkc27_3.htm`), `docs/design/startup-recovery.md` 2.6 |
| Windows 98 Registry Checker `scanreg /restore` | A bounded set of previous good copies kept on the system volume, restorable at start | Resource Kit (`build/rskt/wrkc31_3.htm`), `startup-recovery.md` 2.5 |
| Windows Me System Restore | Restore points created before installs and by the update agent, stored on the system drive (`_RESTORE`, a bounded data store), system files only (user documents excluded), restorable from Safe Mode | Microsoft KB 267951 "Description of the System Restore utility in Windows Millennium Edition" ([mirror](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/267/951.HTM)); [Wikipedia, System Restore](https://en.wikipedia.org/wiki/System_Restore) |
| Windows XP Last Known Good Configuration | The control set that reached a **successful logon** becomes the known-good one; the user chooses it from the F8 Startup menu when the current one fails; "changes made since the last successful startup are lost" | Microsoft KB 307852 ([mirror](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/307/852.HTM)); [Computer Hope, Last Known Good](https://www.computerhope.com/issues/ch000626.htm) |
| Windows 10 `bootstatuspolicy` | Automatic recovery after **two** consecutive failed starts (the default of `BOOTSTAT_UPDATE_DEFAULT_LIMIT`) | BCD `bootstatuspolicy` documentation |
| BearSSL 0.6 | ECDSA over P-256 with SHA-256, DER signatures (`br_ecdsa_i31_vrfy_asn1` on `br_ec_p256_m31`, "1 on success, 0 on error"); `br_ec_public_key {curve, q, qlen}` with `BR_EC_secp256r1 = 23`, "all curve points are represented in uncompressed format" | [bearssl.org API, bearssl_ec.h](https://bearssl.org/apidoc/bearssl__ec_8h.html); `third_party/bearssl/inc/bearssl_ec.h` (upstream verbatim, MIT) |
| CiukiOS storage contract | C2 ordering: data initialization, detached chain, link publication, directory publication, FSInfo; delete and rename keep their operation-specific ordering; "ordinary overwrite contents are not crash-atomic" | `docs/design/win98-class-resource-management.md` C2, `docs/design/vfs-storage-contract.md` "Publication groups" |
| CiukiOS boot status | Partition sector 9 `CBS1`: byte 4 is the loader's, outside the CRC; the kernel owns every other byte | `docs/design/startup-recovery.md` 2.1, `src/kernel/include/ciuki/bootstat.h` |

Decisions taken from them:

- **D1 (original; superseded by fx-updateux above). Apply at the next start, before any system file is opened, by the running
  (old) kernel; then restart once.** The real-mode loader reads FAT only
  (`startup-recovery.md` 2.1), so WININIT's "before the system loads" point is
  the first thing the kernel does after the system volume is mounted
  (`core/init.c`, right after `storage_init`): no driver, font, DLL or program
  has been opened yet. The new files are then on disk while the old kernel is
  in memory, so the apply boot restarts (one extra start, like Windows Update's
  restart). The identity switches only after the whole set is in place.
- **D2. Previous version always selectable: a rollback set, never a second
  image.** Every replaced or removed file's previous bytes go to
  `C:\SYSTEM\ROLLBACK\<path>` before the new bytes are published; the set stays
  until the next update replaces it, so "0. Previous CiukiOS version" in the
  Startup menu always works for the last update (XP keeps one Last Known Good
  control set, not a history).
- **D3. Last Known Good counted by the loader in its own byte.** The loader
  cannot write a FAT file, and recomputing the record's CRC in real mode costs
  loader bytes; byte 4 of the record (already the loader's and already outside
  the CRC) carries the failed-start count and the fallback request
  (section 5). The kernel confirms the version when the desktop presents its
  first full frame (XP: the successful logon), or when `ciuki-update confirm`
  runs in the trial configuration.
- **D4. The signature is the authority on what an update may touch, with
  kernel-side path rules as the floor.** The kernel verifies the signature and
  every file hash as SYSTEM, and refuses paths outside the system file set
  (section 3.3) whatever the manifest says.
- **D5. One package format for every transport.** The same `.cup` bytes go
  over scp (the trial cycle), HTTP on the LAN (`make_update.py serve`) or a
  share; the CiukiOS side reads a file.

## 2. Identities

- **Installed identity** = SHA-256 of `C:\SYSTEM\SFC.LST`, the sealed baseline of
  system files (`sha256 size path` per file, written by `scripts/build_image.py`
  `stage_sfc` from the same records as `build-manifest.json`). Every update ships
  the new `SFC.LST` as its **last** file, so the identity changes only once the
  whole set is in place; `scripts/make_update.py` recomputes the base identity
  from the base build's manifest (`sfc_list_text`) and the kernel reads it from
  the volume (`update_identity`).
- **Base image** = SHA-256 of the image the machine was installed from. An image
  cannot contain its own hash (`BUILD.TXT` says "see release page"), so the first
  package applied records it (`C:\SYSTEM\UPDATE\BASE.TXT`) from its
  `base_image_sha256` line; until then the kernel prints `base=unknown`. A later
  package built for another base image is refused (`ESTALE`).
- **Build identity** (`/System/BUILD.TXT`, `build_manifest_id`) is the source
  provenance quoted by the Hardware Report; it is replaced by the update like any
  system file.

The boot log prints, at every start, right after the system volume is mounted:

```
[update] identity=<sha256 of SFC.LST> base=<image sha256|unknown> applied=<first 16 hex of the target|none|failed|deferred-readonly> rollback=<none|present|armed|restored|failed|deferred-readonly>
```

(at most about 200 of the log line's 254 bytes; the `apply result=` record
names the target identity in full)

`applied=` names the identity this start installed (the apply boot, which then
restarts); `rollback=armed` means a rollback set exists and the version has not
been confirmed yet; `restored` means the loader asked for the previous version
and this start put it back. The `[update] apply result=...`, `[update]
rollback result=...`, `[update] armed ...` and `[update] confirmed ...` lines
give the details (`fs/update_boot.c`, `core/bootstat.c`).

## 3. The package (`.cup`)

### 3.1 Container

```
offset 0   "CUP1"
offset 4   u32 manifest bytes (m, <= 262144)
offset 8   u32 signature bytes (s, <= 80: DER ECDSA)
offset 12  u32 payload bytes (p)
offset 16  manifest text (ASCII, LF lines)
16+m       DER ECDSA P-256 signature of SHA-256(manifest text)
16+m+s     the files' bytes (a patch: its delta), concatenated in manifest order, no padding
```

`src/kernel/include/ciuki/update.h` defines the limits; `scripts/make_update.py`
writes it; `fs/update.c` reads it through a bounded `update_source`.
The complete container is at most `UINT32_MAX` (4,294,967,295) bytes,
including header, manifest and signature; payload and file sizes are u32.
System-volume space for upload, staging and rollback further limits usable
packages. Agents through img48 had a 32 MiB executable-snapshot ceiling;
fx-cupsize replaces that path with a bounded file stream and advertises
`package-stream=u32`. Research and limits: `docs/validation/fx-cupsize.md`.

### 3.2 Manifest

```
cup=1                      (2 when the package has a patch line)
version=<version_full of the new build>
created=<ISO 8601 UTC>
base_image_sha256=<64 hex|unknown>
base_identity=<64 hex|any>
target_identity=<64 hex>
file replace <size> <sha256> <path>
file add <size> <sha256> <path>
file remove 0 - <path>
file patch <size> <sha256> <base size> <base sha256> <delta size> <delta sha256> <path>   (cup=2 only)
```

Header lines come first, in any order, unknown keys tolerated (a newer tool's
fields are still covered by the signature); `base_identity` is always the
installed identity the package was built for (no wildcard, review L3); `file`
lines follow, at most 4096.
Paths are the `SFC.LST` spelling (`/System/VMM.ELF`, `/Programs/desktop`), at
most 159 bytes. Payload offsets are the running sum of the add/replace sizes
and the patches' delta sizes. A `file patch` line (fx-delta-update, 3.4) is
signed like every other line, so the signature covers the base the delta was
built against, the delta's own SHA-256 and the result's size and SHA-256. An
agent older than cup=2 refuses such a package as malformed; this agent
refuses cup 3 and later with "the package needs a newer update agent (this one
reads cup=1,2 patch=cdl1)", a string `make_update.py` looks for in the
installed `VMM.ELF` before it emits patches.

**Signing key.** ECDSA P-256 generated on the development PC
(`make_update.py keygen`): the private key stays untracked in
`legacy/local/update-key/update-private.pem` (mode 600); the public half is
tracked twice, `config/update-public-key.pem` and the kernel's
`src/kernel/include/ciuki/update_key.h` (the 65-byte uncompressed point), and
`tests/host/test_update_package.py` checks they are the same key. Replacing the
key means a new image: a machine verifies only with the key its kernel carries.
The host tool signs with `openssl dgst -sha256 -sign` and verifies the result
with the public PEM before writing the package; the kernel verifies with
BearSSL's `br_ecdsa_i31_vrfy_asn1` (`fs/update_sign.c`, sources listed in
`src/kernel/lib/bearssl/build.py`, compiled into `VMM.ELF` by
`scripts/build_kernel.py`).

### 3.3 What an update may touch

`make_update.py` ships only the SFC baseline set (`SFC_INCLUDE` of
`scripts/build_image.py`: `/Programs/`, `/System/VMM.ELF`, fonts, icons, assets,
hwids, rescue, cursors, sounds, Win32, NetSurf, wallpapers, firmware,
`/Windows/System/`, `/Windows/Fonts/`, the two `/Windows/*.exe`) plus
`/System/DOS/`, `/System/Web/`, `/System/BUILD.TXT` and `/System/SFC.LST`.
`/System/Services/` (accounts, logon, logon-ui, registry) is part of the SFC
baseline and of the identity since review M4 (`scripts/build_image.py`
`SFC_INCLUDE`): a kernel ABI change ships them with the kernel.
`/System/fatresz` is likewise a sealed executable in the SFC baseline, not
deferrable data. Automatic splitting keeps it in the first package with
VMM.ELF and modules. Manual `--defer` preserves the same atomic group:
it must select either none or all changed members of `/System/VMM.ELF`,
`/System/modules/*` and `/System/fatresz` (including additions and removals,
case-insensitively). A partial selection is refused before signing or
writing packages, with the selected and unselected paths in the diagnostic.
Deferring the whole changed group is allowed by the manual split in section 8:
the intermediate target retains the complete old group, and the next package
replaces it together. Rollback of that package therefore restores the complete
old group. Unchanged members do not constrain prefix selection. This is a
CiukiOS packaging invariant; the replacement sources below establish ordering
and backup, not dependency grouping. It uses the ordinary signed payload hash,
staging, backup and replacement
protocol, and receives its new SFC digest before SFC.LST is published last.
The resize launcher currently pins a fixed protected path, not a compiled-in
helper digest (`proc/resize_program.c`); there is no separate kernel seal to
regenerate. This follows D4 and section 2, rather than introducing a second
update authority. The Windows 98 Resource Kit's "Using System File Checker"
(`wrkc27_3.htm`, read in place) backs up a file before restoring it;
[Wine's wininit implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/programs/wineboot/wineboot.c)
places Win9x pending replacement before startup. These support the existing
replacement/rollback model, not an NT-only rename mechanism.
The kernel (`update_path_allowed`) refuses, whatever the signature says:
relative paths, root-level files, `.`/`..`, `//`, `\`, DOS-invalid characters,
FAT alias names (`~`, review M3), components with a trailing dot or space or a
leading space, `<path>.cup` (its own temporary name), and anything under
`/System/Update`, `/System/Rollback`, `/System/Security`, `/System/Registry`,
`/System/Logs`, `/System/Settings`, `/System/SysBckup`, `/System/Drivers`,
`/Windows/Profiles`, `/Documents`, `/System/PAGEFILE.SWP`, `/System/DOSBOOT.CFG`,
`/System/BOOT.CFG` (the loader's real configuration). User data, settings, logs
and secrets are never part of an update (System Restore excludes My Documents
for the same reason).

### 3.4 CDL1 deltas (fx-delta-update)

Research and decision: `docs/validation/fx-delta-update.md`. A CDL1 delta is
the VCDIFF instruction model (RFC 3284) reduced to COPY from the base file at
an explicit offset and ADD of literal bytes, in one window, without RUN,
address caches or secondary compression:

```
offset 0   "CDL1"
offset 4   u32 base bytes
offset 8   u32 target bytes
offset 12  u32 op count
16         ops: u32 word (bit 31: COPY, else ADD; bits 0-30: length >= 1)
           COPY: + u32 base offset;  ADD: + the literal bytes
```

Little-endian, nothing after the last op. `fs/update_delta.c` decodes it in a
stream with one 4 KiB buffer: the target comes out in order, every op is
bounds-checked against the base, the target and the delta before any byte
moves, and the output is hashed as it goes. `scripts/make_update.py`
(`cdl_diff`) builds it deterministically with rsync/xdelta-style block
matching: same-offset runs first (a disk image changes in place), then a
CRC-32 index of the base at 256-byte boundaries, matches extended both ways.
A replaced file of 64 KiB or more ships as a patch when its delta is below
`--delta-threshold` (default 0.5) of the file and the base bytes are known
(`--base` is an image, or `--base-image`). Measured on the real
`/System/DOS/UNIFIED.IMG` (54,607,872 bytes): a new 90,112-byte COMMAND.COM and
a new CIUKISH.COM written by mtools give a 92,324-byte delta in 0.08 s.

**In place.** A file of `update_inplace_min_bytes` (8 MiB) or more is published
by rewriting the target (truncate, write, commit) instead of through
`<path>.cup`, except `/System/VMM.ELF` and `/System/DOS/KERNEL.SYS`, which the
loader reads before any apply can resume. The source of such a rewrite (the
staged copy, or the rollback copy plus the staged delta) is never modified and
outlives the operation, so a cut leaves a torn target that the resumed run
rewrites from the source alone: the rollback copy is the journal (Android's
block OTA needs a stash because it patches the source blocks themselves).

## 4. Staging (the update client, administrators only)

`ciuki-update stage <package>` (and `ciuki-update <package>`) calls system call
99 op `CIUKI_RECOVERY_UPDATE` action `STAGE` (`abi.h`, `struct ciuki_update_job`).
The kernel (`proc/syscalls_sysvc.c` -> `fs/update.c update_stage`):

1. checks the caller is a live administrator or SYSTEM (`sysvc_admin`), opens
   the package **as the caller** (`file_stream_open_as`: a retained regular-file
   description with READ authorization and write/delete denial until close,
   chunked positioned reads, no executable snapshot or loader size limit);
2. verifies the header, the signature, parses the manifest, checks the payload
   total, every path (3.3), the base identity against the installed one
   (`ESTALE` otherwise, unless `base_identity=any`), the base image against
   `BASE.TXT` when both are known, every patch's base (the installed file's
   size and SHA-256 must be the manifest's, `ESTALE` otherwise), and the free
   space in real bytes, rounded to clusters: the staged files (whole files,
   deltas) plus the apply's peak (section 6, step 2) less an older rollback
   set the apply purges first, plus 4 MiB (fx-delta-update; it was twice the
   payload, which a delta no longer measures);
3. refuses while an earlier update is still **armed** (`EBUSY`: confirm or roll
   back first), and removes the leftovers of an earlier staging;
4. streams each add/replace file into `C:\SYSTEM\UPDATE\STAGE\Fnnnnnnn.BIN`
   (index = manifest position), hashing while writing; a mismatch is `EILSEQ`
   and the staging is undone. A patch stages its delta (hash checked the same
   way), then runs it over the installed base with the output hashed: a result
   other than the signed file is `EILSEQ` ("a patch does not produce the file
   the signed manifest names");
5. writes `C:\SYSTEM\UPDATE\MANIFEST.CUP` (header + manifest + signature, payload
   length 0) and **last**, committed, `C:\SYSTEM\UPDATE\PENDING`: its presence
   arms the apply. A power cut before it leaves nothing armed; a later staging
   or `ciuki-update cancel` cleans up.

`/System/Update` and `/System/Rollback` are `POLICY_SEALED`
(`fs/security_policy.c`): only SYSTEM writes them. `ciuki-update status` prints
`identity= base= state= fails= limit= generation= pending= target= version=
files= rollback_set= trial= held= reason=` as `key=value` text for scripts.

## 5. Boot status: Last Known Good in the loader's byte

Partition sector 9 (`CBS1`, `startup-recovery.md` 2.1) gains, with no change of
version or CRC rule:

| Offset | Owner | Field |
| --- | --- | --- |
| 4 | loader | bit 0 start in progress (as before); **bits 1-3** consecutive failed starts of a trial machine (review M5: at 5 the loader opens the Startup menu instead of restarting forever; cleared when a start completes); **bits 4-6** failed starts of the ARMED version; **bit 7** the rollback set is wanted (counted limit, or the Startup menu's 0) |
| 60 | kernel | `update_state`: 0 NONE, 1 ARMED (a new version boots for the first time), 2 FALLBACK (the kernel's own request, `ciuki-update rollback`) |
| 61 | kernel | reserved, 0 |
| 62 | kernel | `update_limit`: failed starts before the fallback, 1-7 (default 2) |
| 63 | kernel | flags: bit 0 TRIAL (trial configuration), bit 1 ROLLBACK_SET (a set exists) |
| 64 | kernel | `update_generation`: updates applied on this installation |

Byte 4 stays outside the CRC, so the loader keeps writing it without
arithmetic; all eight bits are now used.

**Loader** (`src/boot/ciukldr/startup.inc` `bootstat_read`/`bootstat_write`,
`elf.inc` `rollback_kernel`; model `bootstat_loader_state` in `bootstat.h` and
`scripts/test/loader_model.py`):

- at `bootstat_read`: byte 63 bit 0 sets `startup_trial`; byte 4 bit 0 set
  (the previous start never completed) sets `CBI_F_BOOT_FAILED`, and opens the
  failure menu only when not in trial configuration (the kernel's Automatic
  Skip Driver still runs); when byte 60 is ARMED the failure count in bits 4-6
  goes up by one (saturating at 7) and, at `update_limit`, bit 7 is set;
- bit 7 (new or recorded) or byte 60 = 2 sets `update_fallback`: `elf_load`
  then opens `SYSTEM/ROLLBACK/SYSTEM/VMM.ELF` (three `directory_find` steps,
  folders checked, `L:ROLLBACK` on the serial line) and falls back to
  `SYSTEM/VMM.ELF` when the set has no kernel. When `SYSTEM/VMM.ELF` itself is
  missing (a cut between an update's delete and rename) the loader also takes
  the rollback copy: that is the old kernel, which resumes the apply;
- the Startup menu's new item `0. Previous CiukiOS version` selects Normal and
  sets `update_fallback`;
- `bootstat_write` writes byte 4 = the computed byte | bit 0 | (bit 7 when
  `update_fallback`), nothing else.

**Kernel** (`core/bootstat.c`): `bootstat_decode` reads the counts and the
fallback bit from byte 4 (`update_state` becomes FALLBACK when bit 7 is set);
`bootstat_update_arm(limit, rollback_set, complete)`: before the apply with
`complete=false` (ARMED, fails 0, this start **stays in progress**, so a crash,
hang or watchdog inside the apply is a counted failure and the second one
loads the rollback kernel, which restores the set and cancels the package:
review H1), after the apply with `complete=true` (state 0, generation+1: the
apply boot is not a failure of the new version). Completion of a start
(`complete_locked`: first full desktop frame and no class active) settles an
ARMED version to NONE, `[update] confirmed generation=<n> boot=<n>`; the
rollback set stays and the ROLLBACK_SET flag keeps the menu item meaningful.
`bootstat_hold_completion(true)` (trial `update_confirm=manual`) keeps the start
"in progress" past the first frame until `ciuki-update confirm` releases it, so
a version that reaches the desktop but never answers SSH still counts as a
failed start at the next boot. An **orderly shutdown** of such a held start
(`bootstat_clean_shutdown`, called by `core/power.c` after the storage flush)
ends it with state 0, still ARMED: only unclean ends count (review L2).

## 6. Boot-time apply and rollback (`fs/update.c`, `fs/update_boot.c`)

`update_boot_service()` runs in `core/init.c` right after `storage_init()`
(and `file_clock_start`), before `files_bootstrap`, the audio, network and USB
classes and the desktop: no system file has been opened. It skips probe boots
(`CBI_F_TEST_REQUEST`), Setup mode and Safe mode without disks. It reads the
trial settings (5.4), then:

- **FALLBACK** (byte 4 bit 7 or byte 60 = 2): waits (up to 60 s) for the system
  volume's write session, then `update_boot_rollback`, `bootstat_update_settle`,
  the record; the start continues: the loader already loaded the rollback
  kernel, which is the one the restored files belong to, so no restart is needed.
- **PENDING present**: `bootstat_update_arm(..., complete=false)` **first** (a
  start that dies inside the apply counts toward the fallback, and the loader
  loads the rollback kernel once that exists), `update_boot_apply`, the record,
  `bootstat_update_arm(..., complete=true)`. If VMM.ELF changed during this
  run, `storage_sync()`,
  `netlog_flush(NETLOG_FLUSH_MS)` (weak; the netlog lane's streamed records
  reach the collector) and `kernel_reboot()` reload it. Otherwise this
  start continues without an extra restart. A failed apply (review H2) never
  leaves a mixed system:
  `update_boot_apply` itself restores the set and cancels the package
  (`rolled_back`), the kernel settles the boot status and the start continues
  on the previous files with `applied=failed rollback=restored`; a failure
  inside that restore is reported as `rollback=failed` for the lead.
- A probe, Setup or Safe mode without disks cannot touch the volume or the
  boot status: a FALLBACK request then stays recorded (`[update] skipped ...`)
  and the next ordinary start restores the set (review L1).
- otherwise, the record; with `update_confirm=manual` and an ARMED version,
  the completion hold.

`update_boot_apply` (idempotent, resumable at any point):

1. `PENDING` present, `MANIFEST.CUP` re-verified (signature, grammar);
2. room (`plan_space`, fx-delta-update): walking the manifest in order with
   cluster-rounded sizes, each existing target not yet copied adds its
   rollback copy, each publication adds its temp (then the old file goes) or,
   in place, the growth new - old; the peak of that running total, less an
   older set purged in step 3, plus 1 MiB, against `vfs_free_space`. `ENOSPC`
   cancels the package before anything is touched (review H2); on a resumed
   run (the set is this update's) it takes the step 6 path instead, since
   files have already changed. A rollback manifest that cannot be read leaves
   everything as it is and PENDING for the next start;
3. the rollback set: an old (confirmed) set is purged, manifest last; the
   manifest is copied to `ROLLBACK\MANIFEST.CUP` (a set that already holds the
   same manifest is this update's interrupted run);
4. for each entry in manifest order, **whatever its action says** (review M2):
   an existing target without a copy yet is copied to `ROLLBACK\<path>.cup`
   then renamed to `ROLLBACK\<path>` (a torn copy is redone); an absent target
   is recorded as `ROLLBACK\<path>.absent`; a remove deletes the target; a
   target that already has the new size and hash is skipped; otherwise the
   staged bytes go to `<path>.cup` (hash checked while copying), then **delete
   target, rename temp** (the storage contract's delete/rename ordering;
   "ordinary overwrite contents are not crash-atomic"). A patch rebuilds the
   bytes from the rollback copy and the staged delta (hash checked while
   writing; a rollback copy that is not the base fails here and step 6
   restores the set). A file of 8 MiB or more (not the kernel) is rewritten in
   place from its source (3.4), which needs no second copy of the file;
5. `APPLIED.TXT` (target identity, version), `BASE.TXT` when still unknown,
   then `PENDING` deleted first and the staged bytes removed;
6. on any failure after step 2: `update_boot_rollback` (the set goes back,
   the package is cancelled), `rolled_back` reported.

A cut between the delete and the rename leaves `<path>.cup`; the next run finds
it complete (hash) and renames it. A torn rename can leave the temp as a bare
short entry (its LFN slots lost); the in-place FAT rename then has no slot for
the final name's LFN (`fat_rename`: "keep the owning short entry at the same
index"), so `install_file` recopies the temp into fresh slots and renames
again. The same steps run for the rollback copies.

`update_boot_rollback` (reverse order): a file with a rollback copy is put back
through the same temp/delete/rename sequence (in place from the copy for a file
of 8 MiB or more, 3.4) (skipped when the target already
matches the copy); a target recorded `.absent` is deleted; an entry the apply
never reached (neither copy nor record) is left alone. Then the set is purged (manifest
last), `APPLIED.TXT` says `rolled_back=1`, and a pending package of the version
being abandoned is cancelled first.

Power-cut evidence: `tests/host/fs/test_update_apply.c` cuts every device event
of a staging (143), an apply (381) and a rollback (211) once, and of a cup=2
patch package (fx-delta-update: kernel patched through `<path>.cup`, a 64 KiB
image rewritten in place with the harness threshold at 32 KiB) a staging
(115), an apply (547) and a rollback (281), on the production
FAT/VFS over the fake media; after each cut the volume must still boot
(`SYSTEM/VMM.ELF` complete, or its rollback copy), the resumed operation must
reach the same final state as an uninterrupted one, and both FAT copies scan
clean.

### 6.1 Trial settings (`C:\SYSTEM\SETTINGS\trial.cfg`)

One `key=value` per line (LF or CRLF, `#`/`;` comments), parsed by
`update_trial_parse`; **only the keys below**: the lead decided that netlog
keeps its own `netlog.cfg`, so a foreign key makes the file invalid (defaults
apply, `[update] trial.cfg invalid`). The file is shared with the SSH lane:
its one key `ssh` is validated by this parser (`0`/`1`) and read at boot by
`system_ssh_parse` (`ciuki/system_settings.h`), which looks only for the line
`ssh=1` and ignores the update keys. Written by `ciuki-update trial on [key=value ...]` /
`trial off` (system call 99 `SETTING` id `CIUKI_SYSTEM_SETTING_TRIAL`, validated
by the same parser; the command carries the current `ssh` line over, see
below), by `scripts/ciuki_ssh_setup.py` (which refuses any other key) or by
the trial image's preparation.

fx-ota-rt (img34 QEMU, 2026-11-09): before the `ssh` row was added the parser
refused the file `ciuki_ssh_setup.py` writes
(`ssh=1`, `trial=1`, `fatal_restart_seconds=60`, `boot_watchdog_seconds=300`,
`update_confirm=desktop`) and the whole trial configuration fell back to the
defaults (`[update] trial.cfg invalid error=-22; defaults`: no automatic
restart, no watchdog). `tests/host/update/update_test.c` and
`tests/host/sshd/port_test.c` parse those exact bytes, and `test_sshd.py`
checks the script still writes them.

| Key | Values | Effect |
| --- | --- | --- |
| `ssh` | `0`/`1` | SSH lane (12.4): `1` makes PID 1 start `/System/Services/sshd`; ignored by the update agent. `ciuki-update trial on|off` keeps it: an explicit `ssh=` argument, else the current file's line, else `1` when run inside an SSH session (`CIUKI_SSH_USER`), so a remote `trial on/off` never locks the lead out |
| `trial` | `0`/`1` | bit 0 of boot-status byte 63: the loader never opens the failure menu or waits for a key; enables the two settings below |
| `update_fallback_boots` | 1-7 (default 2; 8 and 9 were accepted and clamped before fx-ota-rt, now refused like 0) | `update_limit` of the next apply |
| `update_confirm` | `desktop` (default) / `manual` | manual: the start completes only when `ciuki-update confirm` runs |
| `fatal_restart_seconds` | 0-3600 (0: wait for a key) | `core/fatal.c`: the fatal screen restarts the machine by itself after the crash record is on the serial line and in the black box (`blackbox_panic` emergency write); a key still decides earlier |
| `boot_watchdog_seconds` | 0 or 60-3600 | `update_watchdog_poll` (the storage writer's one-second turn): a start without a desktop frame within the limit panics, which restarts (above) and counts as a failed start. Suspended while the apply or the rollback runs, and exempt for probes, self-test, hardware check, Safe mode, command prompt, step-by-step, a shown menu and a start that runs ScanDisk (review M5) |

**Restart cap (review M5).** Every failed start of a trial machine (byte 4 bit
0 set at the next boot) counts in bits 1-3; at 5 consecutive failures the
loader opens the Startup menu (30 s countdown) instead of restarting forever;
a completed start clears the count.

## 7. User-space interface

- **`/WINDOWS/COMMAND/ciuki-update`** (`apps/update/update_main.c`, console only):
  `status` (default), `stage <package.cup>` or `<package.cup>`, `confirm`,
  `cancel`, `rollback`, `retry`, `trial on [key=value ...]`, `trial off`. Output is
  `key=value` lines and `result=<0|-errno> [error=...]`; exit 0 success, 1
  refused/failed, 2 usage. STAGE/RETRY also return `disposition=applied-live`,
  `waiting-user` or `refused`. The restart that applies a staged package is the
  caller's (the desktop's Restart, or the SSH lane's reboot command): system
  call 73 belongs to the desktop (`ciuki/power.h`).
- **SDK:** `int ciuki_update(struct ciuki_update_job *)` (`ciuki/recovery.h`,
  `sdk/libciuki/recovery.c`); errors: `EPERM`, `EILSEQ`, `ESTALE`, `EBUSY`,
  `ENOENT`, `ENOSPC`, `EINVAL`.
- **ABI:** `CIUKI_RECOVERY_UPDATE 13u`, `struct ciuki_update_job` (version 2: 1172 bytes; the 640-byte version-1 prefix remains accepted,
  rows in `tests/host/abi_layout_test.c`), `CIUKI_SYSTEM_SETTING_TRIAL 10u`,
  `ESTALE 116`.

## 8. Host tools and the one-command trial cycle

fx-sfoptional keeps `make_update.INCLUDE == build_image.SFC_INCLUDE`: both
cover the required reduced `FluidR3_Ciuki.sf2`, excluding the optional full
bank and user-added banks. `UPDATE_ONLY` separately retains the existing
DOS/web update roots and identity records. Normal diffs preserve previously
installed full banks, even when the base image's historical SFC listed one.

`make_update.py soundfont --base <installed manifest or image> --base-image
<installed image> --out <optional.cup> [--free-bytes N]` creates the separate
signed full-bank payload from the pinned prepared source. It requires a
streaming-capable installed agent for the real 148,398,306-byte bank and
checks staging space independently of an OS update. The package preserves
SFC identity and all MIDI preferences. Install with `ciuki-update stage`:
an unused bank applies live; otherwise close its holders and retry, or choose
a normal restart and then confirm. Verify the bank in Control Panel's SoundFonts
catalogue. Deployment checks the returned disposition as well as identity,
because this optional payload preserves the SFC identity.
Source validation and delivery details: `docs/validation/fx-sfoptional.md` and
`assets/audio/soundfonts/README.md`.

- `scripts/make_update.py keygen | build | soundfont | inspect | serve` (section 3; usage in
  `docs/build-and-run.md`). `keygen` creates the private key under `umask 077`;
  `serve` binds the interface toward the LAN by default and refuses clients
  outside RFC 1918/loopback/link-local (review L3). `build` reads the new image's `build-manifest.json`,
  diffs it against the base (`build-manifest.json` or the base `ciukios.img`,
  whose `SFC.LST`/`BUILD.TXT` are read with `mcopy`), extracts the changed
  files from the new image with `mcopy`, signs, verifies with the public PEM and
  writes `build/f0/update/<version>-<identity8>.cup`. fx-delta-update:
  fx-dosrebase ([owner directive](../directives/fx-dosrebase.md)): a replaced
  `/System/DOS/UNIFIED.IMG` carries the verified previous image as
  `/System/DOS/BASES/<sha256>.IMG`. `--retain-dos-base <older OS image>` adds
  another historical base (repeatable). Existing retained bases are carried
  forward; without a census of all users' journals they are never removed.
  Retained bases are SEALED system files and belong to both builders' SFC
  baseline. A split installs them before switching UNIFIED. A manifest-only
  base needs `--base-image` to supply their bytes. The installed SFC identity
  includes the retained files, so it may differ from the pristine image.
  A retention update always emits its `.state.json` file, including a single
  package; use that installed state as the following update's `--base`.
  The [fx-dosrebase2 lead decision](../directives/fx-dosrebase2.md) keeps
  these additions as raw payloads: the installed CUP2 patch syntax has only
  one path, and staging/apply use that same file as the source. It cannot
  reconstruct BASES from UNIFIED at a different path. The builder prints each
  retained raw payload's size and every package's conservative staging space
  requirement, including upload, staged files, apply peak and margin.
  `--free-bytes N` refuses before writing any package if a part exceeds the
  available space (accounting for preceding parts and rollback credit).
  This option does not request splitting; `--budget` still does.
  See [the implementation record](../validation/fx-dosrebase.md).
  `--base-image`, `--delta auto|always|never` and `--delta-threshold` (3.4;
  `auto` only when the installed kernel reads patches). `--max-part-bytes`
  limits complete package bytes and splits even without `--budget`; its
  default is the installed kernel's capability (32 MiB through img48 or
  unknown base bytes, u32 container with `package-stream=u32`). An explicit
  limit can lower, but cannot raise, that ceiling. Manifest/file-count limits
  also apply. An indivisible file or code group that cannot fit is refused
  before any package is written. `--budget <free bytes
  before the upload>` (with `--rollback-bytes`, `--cluster-bytes`) splits the
  update automatically into `<out>-<k>of<n>.cup` packages that each pass the
  kernel's staging check (its space model, mirrored as `space_model`) on the
  room the earlier parts leave: every change outside the data trees of
  `DEFERRABLE` (`/System/DOS/`, fonts, icons, cursors, sounds, wallpapers,
  assets, NetSurf, Web, `/Windows/Fonts/`) and `BUILD.TXT` stay in the first
  part, so code and services change together; each part writes
  `<out>-<k>of<n>.state.json`, the next part's base. State records retain the
  unabridged `version_full`; BUILD.TXT remains the image's original payload.
  The device's `char version[48]` accepts at most 47 ASCII bytes. Intermediate
  labels append `~k/n`; the final label has no part marker. If necessary,
  recognized `<release>+build.<12 hex>.g<12 hex>[-dirty]` versions use the
  explicit display form `<release>+b<8 hex>.g<8 hex>[-dirty]` with a stderr
  diagnostic. All part labels are checked before any package is written;
  other overlong labels are refused, never sliced. Abbreviation does not
  affect the SHA-256 identity or signature. The complete build grammar is
  checked with Python's [re.fullmatch](https://docs.python.org/3/library/re.html#re.fullmatch).
  Intermediate `SFC.LST`
  files carry a `; partial update ...` comment line, so every part has its own
  identity even when it changes only `/System/DOS/` (outside the SFC
  baseline). `--defer` keeps the manual split. A base `ciukios.img` now lists
  and hashes `/System/DOS/` and `/System/Web/` too.
- `scripts/ciuki_deploy.py --host <ip>`: build the package against the last
  deployed manifest (`legacy/local/deploy/installed-manifest.json`; `--base` the
  first time), `scp` it to `/Documents/Updates/`, `ssh ... ciuki-update stage`.
  `applied-live` verifies the target identity without rebooting. `waiting-user`
  stops the series without confirming or advancing installed state; the desktop
  user chooses Restart now or Later. Explicit `--restart` enables the unattended
  reboot, waits for SSH, polls `ciuki-update status` until `identity=` is the
  target (or `state=fallback`), and runs `ciuki-update confirm`. Completed parts save
  the deployed manifest, collect `ciuki-logs` and the netlog files into
  `legacy/local/physical/<identity>/deploy-<timestamp>/`, one result line, and a
  JSON line per deployment in `legacy/local/deploy/journal.jsonl`. Plain
  `ssh`/`scp` with the lead key (`legacy/local/ssh/lead_ed25519`).
  fx-delta-update/fx-cupsize: `--budget`, `--max-part-bytes`, `--base-image`, `--delta`, `--rollback-bytes`
  pass to `make_update.build_packages`; the parts are deployed in order (stage,
  live completion or an explicitly requested restart, identity, confirm when armed),
  and after each completed part its state file
  becomes the installed manifest; `--package` takes several files.

## 9. Interfaces with the other lanes

| Who | What | Where |
| --- | --- | --- |
| SSH lane (Dropbear) | runs `/WINDOWS/COMMAND/ciuki-update stage <path>` with administrator authority after an scp into a folder the session may write (default `/Documents/Updates/`); provides the reboot command (`ciuki_deploy.py --reboot-command`, default `ciuki-reboot`) and `ciuki-logs`; installs the lead key in the trial configuration | section 7, `scripts/ciuki_deploy.py` |
| SSH lane | may hold the Last Known Good decision: with `update_confirm=manual` the start completes only on `ciuki-update confirm`; a liveness watchdog of its own may call `panic()` so the fatal restart and the loader's count run | section 5, 6.1 |
| netlog lane | independent; keeps its own `netlog.cfg` (lead decision: `trial.cfg` accepts only the keys of 6.1); the `[update] identity=...` record is one of the streamed lines; `ciuki_deploy.py` copies the netlog files under `legacy/local/physical/<identity>/net/` written since the deployment started | section 2, 8 |
| Image build | `build/f0/update/` holds packages; `config/update-public-key.pem` and `ciuki/update_key.h` must agree (`test_update_package.py`) | section 3.2 |

### 9.1 Still needing physical access

- Power loss during the apply or the rollback is safe (section 6) but a machine
  whose BIOS boot order, disk or cable is wrong needs a hand; the loader cannot
  be updated by a package (`/CIUKILDR` is refused): a loader change needs the
  disk rewritten (`dd` of a new image).
- A boot-status record overwritten by foreign data (`bootstat_decode` false)
  disables the counting for that installation until the sector is reinitialized
  by an image write.
- Both the new and the rollback kernel failing before `storage_init` leaves the
  machine at the fatal screen (trial: restarting every `fatal_restart_seconds`);
  the loader keeps loading the rollback kernel, so only a disk rewrite recovers.

## 10. Lead's end-to-end check (QEMU)

1. Boot the integrated image; the boot log shows
   `[update] identity=<I0> base=unknown applied=none rollback=none`.
2. Change one line (a program or a font), `make build-full`, then
   `python3 scripts/make_update.py build --base <manifest of step 1> --image build/f0/ciukios.img`
   (the base manifest is the one saved from step 1's build directory, or
   `--base <step 1 image>`).
3. Push the package (scp once the SSH lane lands, or copy it into the guest's
   `/Documents/Updates/` through the overlay), `ciuki-update stage ...`, reboot.
   Expected serial records, in order: `[update] armed limit=2 generation=1`,
   `[update] apply result=0 files=N changed=N ...`, `[update] identity=<I1>
   base=<image sha256> applied=<I1> rollback=armed`, `[update] restarting after
   apply`; then the new version: `[update] identity=<I1> ... rollback=armed`,
   `[update] confirmed generation=1 boot=<n>` at the desktop.
4. Rollback: `ciuki-update rollback`, reboot: the loader prints `L:ROLLBACK`,
   the boot log `[update] rollback result=0 files=N restored=N ...` and
   `[update] identity=<I0> ... rollback=restored`; the Startup menu's `0`
   does the same after a confirmed update.
5. Automatic fallback: stage a package whose kernel panics early (or set
   `boot_watchdog_seconds=60` with a version that never presents the desktop);
   after two starts the loader prints `L:ROLLBACK` and the old identity is back.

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
| CiukiOS POSIX subset | newlib libc plus libciuki: BSD sockets over lwIP (`AF_INET` only, 48 sockets, 16 per process, listen backlog 4, `SO_REUSEADDR`, `TCP_NODELAY`, `poll`/`select` on sockets and pipes, `O_NONBLOCK`), `pipe()` (4 KiB kernel ring, pollable), `getentropy()` (call 91, 256 bytes per call, EAGAIN until seeded), `getpwnam` through the ACCOUNTS service; no pty, termios, `setsid`, `crypt`, `syslog`, `utmp`, `getnameinfo`, `fnmatch`, `writev`, `getrlimit`, `gethostname`, `basename`; signals INT, ILL, ABRT, BUS, FPE, KILL, USR1, SEGV, USR2, PIPE, TERM, CHLD; the kernel's `sigaction` record takes only `SA_SIGINFO`, the libc also accepts `SA_NOCLDSTOP` (fx-ota-rt, below) | `sdk/libciuki/*.c`, `src/kernel/net/lwip/sockets.c`, `src/kernel/proc/syscalls_signal.c`, `build/tools/ciuki-sdk/sysroot/include` |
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
  with two guarded hunks). The session spawns `/WINDOWS/COMMAND/ciuki-shell` over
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
  **Second review amendment (lead decision, 2026-11-09, supersedes the
  SYSTEM shell above and 13.2):** the allow-list could not be the boundary
  (case-sensitive dispatch against a case-insensitive `/Programs` lookup,
  `scp -r -f` walking under a checked top path, `\`-separated scp record
  names, any other `/Programs` program running as SYSTEM, missing hive and
  boot-input names, 8.3 aliases). Once authentication succeeds the session
  child (the shell, scp and everything the shell starts) runs under the
  authenticated administrator's **own kernel credential**, so
  `security_policy.c` enforces SECRET (no access) and SEALED (read-only)
  exactly as for that administrator at the console. The mechanism is the
  logon path's, not a new one: LOGON creates the console session
  (`SESSION_CREATE`: credential template + committed profile, one ACTIVE
  session) and starts the desktop with `SPAWN_CREDENTIAL`
  (`proc_spawn_credential`: `proc_prepare`, `security_session_attach`, the
  profile-checked `credential_environment`, `px_security_cwd` to
  `<profile>/Documents`, `security_exec_open` as the child, `prepare_image`,
  publish), user-security-kernel.md K5 and the SESSION_CREATE/SPAWN_CREDENTIAL
  rows. A remote shell cannot use that session (K5 keeps one console session;
  console grants, the desktop launch records and the committed-profile
  requirement belong to it), so the SSH role gets one sibling operation,
  **`CIUKI_SECURITY_SPAWN_REMOTE` (16)** of system call 101,
  `proc_spawn_remote` beside `proc_spawn_credential` in `proc/spawn.c`: the
  same preparation steps, with `security_credential_attach` in place of the
  session attach. It accepts only a live SYSTEM caller whose lineage reaches
  the SSHD role (the listener or its per-connection session; an
  administrator-credential process of the lineage gets EPERM), a credential
  template of the authenticated uid with exactly Administrators+Users,
  primary group Users, no session id and no interactive flag (SYSTEM, Guest,
  standard users and any other shape are EINVAL), the profile root
  `/Windows/Profiles/u<uid>` (environment keys checked against it as for
  the console; UTC when its zone cannot be read; only `CIUKI_SSH_*` and
  `CIUKI_PTY` among the `CIUKI_` keys) and a descriptor map of pipe ends
  only, handed over with `channel_endpoint_handoff` (the service loses them).
  Every start writes `[security] remote session: uid=… program=… pid=… by
  pid=…`, every refusal `[security] remote session refused: …`. The kernel
  trusts the service's authentication as it trusts LOGON's: the result can
  only lower the caller's SYSTEM authority. sshd keeps SYSTEM for the
  listener, the per-connection session and the host-key file only.
  `ciuki-update` reaches the update lane through its administrator-checked
  call (system call 99 `CIUKI_RECOVERY_UPDATE`, `sysvc_admin` on the
  credential, the package read as the caller); `ciuki-logs` reads the SECRET
  `C:\SYSTEM\LOGS` through the administrator-checked, read-only Event Viewer
  service (call 99 `CIUKI_RECOVERY_LOG`, MACHINE scope, LIST/READ);
  `ciuki-status` reads only files an administrator reads at the console
  (`SFC.LST` and `/System/Update` are SEALED, `BUILD.TXT` PROGRAM). The shell
  refuses to run unless its own credential is a sessionless administrator
  (`ciuki_security_self`). `shell/paths.c` stays as defence in depth only:
  case-insensitive dispatch (every scp spelling, `ciuki-run scp` included,
  goes through one check), no `\`, `:` or `..` component in any argument,
  scp record names checked in Dropbear's sink (patch 0002,
  `ciuki_scp_name_allowed`), `-r` only under `/Documents` and the profiles,
  the hive slots, profile `Settings/Registry|Restart`, the boot inputs and
  8.3 aliases under `/System`, `/Windows` and `/Programs` listed, C1 control
  bytes sanitised in log text, `ciuki-stop` refusing when the credential
  query fails.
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
  `SSH1.LOG` at 256 KiB). `ciuki-logs ssh` prints it. Since the second
  review only the SYSTEM service writes `SSH.LOG`; the shell's and scp's
  lines (administrator credential) go to the kernel log only, beside the
  kernel's own `[security] remote session` line.
- **D9. Reboot, shutdown and the screenshot through the kernel, bounded to the
  service lineage.** `power_authorized` and the new `DISPLAY_GET_CAPTURE`
  devctl accept a live process whose own role or whose parent chain (at most
  four hops) holds the SSHD role (`security_sshd_lineage`): the SYSTEM
  service and its session, then the shell and the programs the shell starts
  under the administrator's credential (second review: every hop must be
  SYSTEM or an administrator, the role hop SYSTEM). A standard or Guest
  credential never qualifies. The capture is the kernel's
  `fbdev_capture_rows()` of the panel, taken in bands sized for the
  XRGB8888 output (at most 64 KiB, 4 bytes a pixel; the native 16- or 32-bit
  rows are read into the same band and widened in place, backwards),
  copied into the pinned user buffer (no frame-sized contiguous kernel
  allocation whatever the mode; 8-bit and other modes are ENODEV), written by
  the shell as a 24-bit BMP under `/Documents` or a profile. The first
  banded version sized the band with the mode's bytes per pixel and overran
  it by up to 64 KiB at 16 bpp (second review, item A).

## 12. SSH service: what was built

### 12.1 Images and the build

| Path | Program | Built by |
| --- | --- | --- |
| `/System/Services/sshd` | Dropbear 2026.94 server, CiukiOS port (role image) | `apps/sshd/build_sshd.py` (`apps/build_apps.py`, `scripts/build_image.py`) |
| `/WINDOWS/COMMAND/scp` | Dropbear scp (server side `-t`/`-f`) | same |
| `/WINDOWS/COMMAND/ciuki-shell` | the remote command shell (`apps/sshd/shell`) | same |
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
| `ciuki_port.h` | force-included: `SA_NOCLDSTOP 0` only for an SDK older than fx-ota-rt (the SDK defines it as 1 and the libc keeps it from the kernel), the signal numbers Dropbear names in its table, `struct rlimit`, `AF_UNIX`/`PF_UNSPEC`, mode bits, `F_OK`, `timercmp`, prototypes of the port |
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
| `CIUKI_SECURITY_SPAWN_REMOTE 16u`: the SSH lineage's SYSTEM hops start a program under an authenticated administrator's own sessionless credential with a pipe-only descriptor map; audited (second review, D2) | `abi.h` (+ `abi_layout_test.c` row), `proc/security.c` (`remote_credential_template`, `security_credential_attach`, dispatcher), `proc/spawn.c` (`proc_spawn_remote`, `remote_descriptors`), `security.h` |
| `DISPLAY_GET_CAPTURE 0x53540007` + `struct ciuki_display_capture` (48 bytes), `display_capture_system()` | `abi.h`, `core/display_present.c`, `proc/syscalls_file.c`; rows in `tests/host/abi_layout_test.c`, devctl uniqueness check |

### 12.4 Enabling and provisioning

`scripts/ciuki_ssh_setup.py --stage DIR` (or `--image <trial image>`, mtools
at LBA 2048) reads `legacy/local/ssh/owner_ed25519.pub` and
`lead_ed25519.pub` (public `ssh-ed25519` lines only; a private key or another
key type is refused) and writes
`System/Settings/SSH/u000003e8/authorized_keys` (`--account-uid`, default 1000
= CiukiUser, the enabled administrator of a freshly written image;
CiukiAdministrator, uid 500, stays disabled and unset on such an image, as the
built-in Administrator of Windows XP, so its keys would never authenticate:
lead correction after the img34 QEMU end-to-end check; SYSTEM and Guest refused) and `System/Settings/trial.cfg`
with `ssh=1`, `trial=1` and any `--trial-cfg key=value` (merged into an
existing file). The canonical `build/f0/ciukios.img` is refused and no image
is copied by the script: `--image` is for the trial image the build chain
already produces for the hardware or a QEMU run (before its SHA-256 is
recorded), `--stage` for build-time staging. `ciuki-update trial on ssh=1`
from the machine does the same at run time (`ssh` is one of the 6.1 keys;
any other key makes the update agent discard the file, so the script refuses
it).

### 12.5 The remote shell

`ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@<ip>` gives the
interactive shell (administrator accounts only, D2); `ssh … CiukiUser@<ip> 'ciuki-update status'` runs
one command; `scp -i … file CiukiUser@<ip>:/Documents/Updates/`
transfers (the session runs `/WINDOWS/COMMAND/scp -t /Documents/Updates/`).
Built-ins: `help`, `whoami`, `ciuki-status` (build id, installed identity =
SHA-256 of `SFC.LST`, base image from `/System/Update/BASE.TXT`, `BUILD.TXT`
lines, uptime, boot options, network), `ciuki-logs [list|boot|boot1|boot2|ssh|name]`,
`dir`, `type` (text files, not protected paths), `exit`, `ciuki-update …`
(`/WINDOWS/COMMAND/ciuki-update`, the update lane), `ciuki-run <program> [args]`
(relayed console, Ctrl-C ends it, output drained for at most 2 s) and
`ciuki-run --list`, `ciuki-ps`, `ciuki-stop <pid|name>` (never a SYSTEM
process outside the shell's own descendants), `ciuki-screenshot <file.bmp>`
(under `/Documents` or a profile), `reboot`/`ciuki-reboot`, `shutdown`, `scp
-t|-f <path>` with the path rule of D2, and any other `/Programs/<name>` as a
program. `scripts/ciuki_deploy.py` (update lane)
should be called with `--user CiukiUser`; its defaults
`--reboot-command ciuki-reboot` and `--logs-command ciuki-logs` match.

### 12.6 Runtime fixes after the img34 end-to-end run (fx-ota-rt)

QEMU evidence of img34: the listener started (`Generated host key`, `Not
backgrounding`), every per-connection re-exec logged `[sshd] Early exit:
signal() error`, and the listener died the same way after a session child
exited (the supervisor restarted it). Cause (`docs/validation/fx-ota-rt.md`):
Dropbear's `commonsetup()` and `sigchld_handler()` fill a stack
`struct sigaction` member by member, as POSIX allows; the SDK libc copied the
whole structure to the kernel, whose record has a `reserved` word that must be
0 (`proc_sigaction`, `src/kernel/proc/syscalls_signal.c`), so the call failed
`EINVAL` whenever that stack word was not zero. The same defect was present for
`select()` (`struct timeval` padding refused by the libc itself), `nanosleep()`
and `pthread_cond_timedwait()` (`struct timespec` reserved word refused by the
kernel), `SO_RCVTIMEO`/`SO_SNDTIMEO` (timeval) and `sin_zero` in
`bind`/`connect`/`sendto`. The libc now builds every kernel record from the
POSIX members only; the kernel contracts are unchanged. `SA_NOCLDSTOP` (1) is
defined by the SDK and handled in the libc. Every `dropbear_exit` after a
failed system call on the port's path names the call and the errno (patch
hunks in `svr-main.c`, `common-session.c`, `svr-chansession.c`, `dbutil.c`,
`dbrandom.c`, `svr-kex.c`).

## 13. Follow-ups and what needs physical access (SSH lane)

- **13.1 Password fallback.** Needs an account-service operation "verify
  credentials for a remote session" permitted to the SSHD role (kernel
  `security_service_allowed` + `acct_submit`'s role rule + a non-console
  branch in `acct_auth_execute`), then `DROPBEAR_SVR_PASSWORD_AUTH 1` with
  `svr_auth_password` calling it instead of `crypt()`.
- **13.2 Per-account kernel credential for remote shells.** Done in the
  second review (D2 amendment, `CIUKI_SECURITY_SPAWN_REMOTE`) for
  administrator accounts. Standard accounts stay refused at authentication;
  admitting them later needs only the template to accept Users alone.
- **13.2a Tool location (lead decision, 2026-11-09).** scp, ciuki-shell and
  ciuki-update are command-line tools and live in `C:\WINDOWS\COMMAND`
  (`/WINDOWS/COMMAND/...`, the image's existing spelling), as Windows 98
  keeps its command-line tools out of the Start menu; the desktop lists
  every ELF of `/Programs` as a Start menu row. `/Windows` is PROGRAM class
  (administrators write, everyone reads and runs). The remote shell looks a
  name up in `/WINDOWS/COMMAND` first, then `/Programs`.
- **13.2b No network access in remote sessions (beta).** The remote
  credential has no console session id, and the network facilities are keyed
  to one: `pn_identity` (`src/kernel/proc/network_native.inc`) refuses
  network paths and their stored credentials without a session, and sockets,
  dial-up and PPTP record the console session. Programs that need the
  network run from the console for the beta; the shell's help says so. A
  later step gives the remote session its own network identity.
- **13.2c Account check by the kernel (second re-review).** Before a remote
  credential is attached the kernel reads the ACCOUNT store itself
  (`owner_system_account`: `/System/Security/accounts.db`, layout and self
  digest as `ev_current`, no generation older than the committed OWNER
  evidence) and requires the uid to exist, be enabled and have the
  Administrator type; the service's lookup is not trusted. Every refused
  operation-16 call leaves one `[security] remote session refused: uid=…
  by pid=… error=…: <reason>` line. The SYSTEM hold folder of profile-less
  user logs (`sysvc.c`) is reserved to the first-boot bootstrap session
  (`security_session_bootstrap`); a sessionless administrator has no USER
  log scope.
- **13.3 Loader menu entry** "CiukiOS with network access for development"
  writing `ssh=1` into the boot options (real-mode `menu.inc`, byte budget).
- **13.4 sftp.** OpenSSH's `sftp-server` needs `openat`/`fstatat`/symlinks the
  SDK lacks; scp covers the trial cycle.
- **Physical access:** a machine whose network is not up (no DHCP lease, no
  cable, a NIC without a driver) cannot be reached; the SSH service never
  changes the network configuration. Everything else of the trial cycle (stage,
  reboot, confirm, rollback, logs, screenshots) runs from the development PC.

## 14. Update distribution: feed, download cache and Automatic Updates (fx-updatedist)

Directive: `docs/directives/fx-updatedist.md` (2026-12-17). Before this
section, a machine installed from the ISO could take an update only from a
console (`ciuki-update stage <file>`) or from the update centre's Browse.
This section adds a signed update feed on the site, a per-machine download
cache in the sealed `C:\SYSTEM\UPDATE`, the Windows Me/XP Automatic Updates
model (agent, three settings, tray notice, administrator installation), the
release tooling and the console commands. The `.cup` package, its signature
and its base checks (sections 3-6) stay the final authority: the feed only
tells a machine which package to fetch.

### 14.1 Research: how Windows 98, Me and XP distributed updates

Sources read for this section (2026-12-17):

- *Microsoft Windows 98 Resource Kit*, chapter 27, "Windows Update"
  (`wrkc27_2.htm` in the owner's Resource Kit copy): Windows Update "scans your
  system, generates a list of items that can be updated, and then installs the
  files for the items you choose to update"; "Device drivers, system patches,
  or hot fixes can be uninstalled using the Restore page from the Web site. If
  you are unable to connect to the Windows Update Web site, you can uninstall
  the latest updates by using Update Wizard Uninstall (Upwizun.exe) [...]
  Existing files and drivers are automatically backed up before the new ones
  are installed."
- Critical Update Notification for Windows 98, KB 224420
  (<https://mskb.pkisolutions.com/kb/224420>, archived copy
  <https://www.infania.net/misc/kbarchive/kb/224/Q224420/index.html>): a
  background tool that checks the Windows Update site on a schedule when the
  computer is connected and tells the user that critical updates are
  available; installation remains a visit to Windows Update.
- Windows Me Automatic Updates, KB 268331
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/268/331.HTM>)
  and KB 294871
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/294/871.HTM>):
  three settings, "Automatically download the updates, and notify me when they
  are ready to be installed" (the default), "Notify me before downloading any
  updates and notify me again before installing them on my computer" and "Turn
  off automatic updating. I want to update my computer manually"; the
  computer is checked about once every 24 hours while it is connected; the
  download runs in the background using idle network bandwidth and resumes
  where it stopped after a disconnection; a globe icon in the notification
  area and a balloon announce updates that are ready; a declined update can
  be restored to the list later.
- Windows XP Automatic Updates: KB 306525
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/306/525.HTM>),
  KB 328010
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/328/010.HTM>),
  KB 327838 and the Windows Server Update Services client settings: the
  detection frequency, by default 22 hours minus a random offset
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2008-R2-and-2008/dd939923(v=ws.10)>),
  and `ElevateNonAdmins`, which decides whether non-administrators may
  approve installations
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2008-R2-and-2008/dd939844(v=ws.10)>);
  the Windows Server 2003 help on Add or Remove Programs: "Only
  administrators can add or remove programs, including updates."
  (<https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc780490(v=ws.10)>).
  Automatic Updates runs as a service per machine; non-administrators are not
  offered the installation by default; a restart is announced and, after an
  installation, postponed by the logged-on user (the Microsoft Update team's
  note on restarts:
  <https://learn.microsoft.com/en-us/archive/blogs/mu/windows-update-and-automatic-reboots>);
  downloads go through BITS, which transfers in the background with idle
  network bandwidth (<https://learn.microsoft.com/en-us/windows/win32/bits/about-bits>).
- The Update Framework specification 1.0.37
  (<https://theupdateframework.github.io/specification/latest/>): sections
  1.5.2 (rollback and freeze attacks), 4.3 (metadata versions and expiry) and
  5.4 (a client never replaces trusted metadata with a lower version, and
  rejects expired metadata).
- RFC 9110 (<https://www.rfc-editor.org/rfc/rfc9110>): sections 14.2 (Range),
  14.4 (Content-Range), 15.3.7 (206 Partial Content), 15.5.17 (416 Range Not
  Satisfiable) and 13.1.5 (If-Range).

What CiukiOS takes from them (decisions of this section):

1. The model is Windows Me's, with Windows XP's administrator rule: an agent
   per logged-on session checks the feed about every 24 hours when a network
   route exists, downloads in the background at the lowest priority with
   Range resume (Me, BITS), and announces a ready update with a tray icon and
   a balloon; only an administrator installs (XP, Add or Remove Programs help above). The three
   Automatic Updates settings are Me's, default "download and notify",
   per machine, changed by administrators only (XP's per-machine policy).
2. The feed is the CUN/Windows Update catalogue reduced to what CiukiOS
   needs: one signed text file per channel lists, per installed identity and
   edition, the package that brings it to the current release.
3. A feed carries a sequence number and an expiry (TUF 5.4): a client never
   goes back to a lower sequence, accepts the same sequence only with the same
   bytes, and refuses an expired feed, so a mirror or a network attacker can
   neither replay an old feed nor freeze a machine on one indefinitely.
4. The package signature and the base-identity checks of sections 3-6 remain
   the final authority (TUF's targets role is the `.cup` signature itself);
   the feed signature only protects the choice of package.
5. Update history and Restore are the existing history and rollback of
   sections 5-6 (Windows 98's Restore page and Update Wizard Uninstall).
6. No restart without consent: the existing live-or-restart consent of
   fx-updateux applies unchanged (XP's postponable restart prompt).

### 14.2 The feed (`feed.txt`)

Location `<feed base>/<channel>/feed.txt` with the detached signature
`<feed base>/<channel>/feed.sig`; the default feed base is
`https://ciukios.com/updates` and the default channel `beta`
(`C:\SYSTEM\SETTINGS\update.cfg`, 14.7). Text, UTF-8, LF line ends, at most
65,536 bytes; no CR, NUL or other control byte; every line is `key=value`
with a key of `[a-z][a-z0-9_]*` (at most 32 bytes) and a value of at most 255
bytes. Header lines come first:

| Key | Value |
| --- | --- |
| `format` | `1` (a client refuses any other format) |
| `channel` | `[a-z0-9][a-z0-9-]{0,30}`, must equal the configured channel |
| `sequence` | decimal 1-4294967295, no leading zero; grows with every signed feed |
| `issued`, `expires` | UTC `YYYY-MM-DDTHH:MM:SSZ`, `expires` later than `issued` |

then one record per package, each started by `package=<n>` (n = 1, 2, 3 ...
in order, at most 64 records):

| Key | Value |
| --- | --- |
| `from_identity` | the installed identity the package applies to (SHA-256 of `SFC.LST`, 64 lowercase hex) |
| `from_version` | optional: the public label of that release, for messages |
| `edition` | `[a-z][a-z0-9-]{0,15}`: `base` or `games` (the VM images are `base`) |
| `dos_sha256` | optional: SHA-256 of the from-release's `/System/DOS/UNIFIED.IMG` (the content of its `UNIFIED.SHA`); a client whose `UNIFIED.SHA` differs skips the record. The Games edition keeps the base edition's `SFC.LST`, so this is what tells the two editions apart |
| `to_identity` | the identity after the package |
| `version` | the public label, for example `1.0 Beta 2` (UTF-8, 1-47 bytes, no control byte) |
| `url` | the package, relative to the feed: `[A-Za-z0-9._-]` segments separated by `/`, no leading `/`, no `.`/`..` segment, at most 160 bytes |
| `size`, `sha256` | the package's bytes (1-4294967295) and SHA-256 |
| `restart` | `live` or `restart` (the package's signed `apply=` classification) |
| `notes_it`, `notes_en` | the short release notes pages, relative URLs as `url` |
| `free_space` | bytes the machine needs free on C: for the download, the staging and the apply (decimal) |

A key repeated in the header or in one record, a header key after the first
`package=`, a missing required key, a record number out of order, a value
outside its grammar or a line that is not `key=value` makes the whole feed
malformed. Unknown keys are tolerated (a newer tool's fields; the signature
covers them). A client takes, for its installed identity, the record whose
`from_identity` matches and whose `dos_sha256` (when present) matches its own
`UNIFIED.SHA`; a machine whose identity is some record's `to_identity` is up to
date.

### 14.3 The feed signature (`feed.sig`)

DER ECDSA P-256 over SHA-256 of `"CiukiOS-update-feed-1"` followed by one
NUL byte (the 22-byte domain prefix) and then the exact bytes of `feed.txt`,
with the same update key as the packages (`config/update-public-key.pem`,
`ciuki/update_key.h`). A package signature covers SHA-256 of the manifest
text alone, and a manifest is ASCII without NUL, so it never starts with the
domain prefix: a package signature never verifies as a feed signature and a
feed signature never verifies as a package signature. Since this section the
kernel's manifest parser also refuses a header line with a control byte.

### 14.4 Release tooling (`make_update.py feed-init`, `release`, `feed-resign`)

`python3 scripts/make_update.py release --release <release.json> --notes
<notes.txt> --out <dir> --sequence <n> [--previous-feed <published feed.txt>]
[--valid-days 90] [--key <private PEM>] [--pub <public PEM>] [--delta
auto|always|never] [--force]` builds, from one description file, everything a
release publishes. `release.json` names the channel, the public label
(`version`, 1-47 printable ASCII bytes), the date, the new build per edition
(`new.base.image`, `new.games.image`, each beside its `build-manifest.json`)
and the earlier public releases (`earlier[]`, each with a label and, per
edition, the installed-state file the earlier release's tooling wrote and its
image). For every earlier release and edition it builds one package (the
existing `build` path: full files or CDL1 deltas, signed), then writes:

| Output | Content |
| --- | --- |
| `<out>/updates/<channel>/packages/*.cup` | `ciukios-<to>-from-<from>-<edition>.cup`; when one label and edition appear twice (a release installed two ways) the name gains `-<first 8 hex of the from identity>`; the same identity and edition twice is refused |
| `<out>/updates/<channel>/feed.txt`, `feed.sig` | the feed (14.2) and its signature (14.3), sequence `--sequence`, `issued` now, `expires` after `--valid-days` |
| `<out>/updates/<channel>/notes/<to>-it.html`, `-en.html` | short release notes pages from the `[it]`/`[en]` sections of `--notes`, escaped, no script |
| `<out>/updates/<channel>/site.json` | for ciukios.com: channel, sequence, issued/expires, latest version and notes, one row per package (file, url, size and its text, sha256, identities, restart, Italian and English "For computers with ..." labels) |
| `<out>/states/*.state.json` | the installed state each package produces, the next release's `earlier[]` input; never under `updates/` |
| `<out>/states/releases.json` | round 3: the release record, one row per feed `release` signed in this `--out` (`channel`, `version`, `sequence`, `issued`; schema 1, written atomically); local with `states/`, never uploaded |

The key is read from the path given (`--key`; the default is the owner's
`legacy/local/update-key/update-private.pem`, read in place and never
copied); every signing command (`build`, `soundfont`, `feed-init`, `release`,
`feed-resign`) first checks that the file exists and refuses plainly
otherwise, before any image is read; `--pub` is checked against it.

Round 2 guards (always on):

- **Sequence.** A new feed's `--sequence` must exceed the sequence of every
  earlier feed of the channel: the `--previous-feed` (the published
  `feed.txt`) and a `feed.txt` already in `--out`. `--force` only allows
  replacing the files in `--out`; it never lowers this bar. `release` refuses
  to run without an earlier feed (pass `--previous-feed`, or `--out` holding
  one): the first feed of a channel is made by `feed-init`.
- **Coverage.** Every `to_identity` of the previous feed (a computer that
  installed one of its packages) must be the `from_identity` of a package in
  the new release, or one of its targets (a re-release of the same build:
  those computers are current); otherwise `release` removes what it built,
  writes no feed and names the missing ones (`<version> <edition> (<first 12
  hex>)`), so no earlier public release is stranded. Round 3: the
  `from_identity` of every previous record counts as well (a computer the
  previous feed still offered a package to may not have installed it), named
  by its `from_version` or "the version before <version>".

`feed-init --channel <c> --out <dir> --sequence <n> (--previous-feed <f> |
--first-release) [--valid-days 90] [--force]` signs a header-only feed (no
package records) for a channel with no earlier release and writes `feed.txt`,
`feed.sig` and a `site.json` with `latest: null` and no packages. Computers
installed from that release's ISO then read "up to date" instead of a missing
feed (404). It refuses a previous feed that already offers packages (a
header-only feed would hide them). The first `release` of the channel names it
as `--previous-feed` and exceeds its sequence. Round 3: a channel's first feed
is stated, not assumed. Without an earlier feed (`--previous-feed` or a
`feed.txt` in `--out`) `feed-init` needs `--first-release`, and it refuses
when the release record of `--out` lists a release of that channel (it names
the last one and asks for `--previous-feed`). `--first-release` is refused
when the channel already has a feed. A damaged release record refuses every
signing command that reads it.

`feed-resign --feed <feed.txt> --sequence <n> [--valid-days]`
renews `issued`, `expires` and the sequence of a published feed without
touching its records and signs it again (the feed must be re-signed before it
expires, or clients report "expired" and do nothing; 14.10). Nothing is
uploaded by the tools: publishing is the owner's copy of `<out>/updates/` to
the site. `<out>/states/` is never uploaded: it is the input of the next
release and stays with the release records.

### 14.5 Kernel: the download cache and the accepted-feed record

`C:\SYSTEM\UPDATE` is sealed (only SYSTEM writes there,
`fs/security_policy.c`), while the agent runs in a user's session. Round 7
(14.16): its files are SYSTEM-only (`POLICY_SECRET`) except `NATIVE.LAY`,
and sessions read `FEED.TXT`, `APPLIED.TXT` and `BASE.TXT` through `READ`. Windows XP
solves the same problem with a system service (Automatic Updates, BITS); here
the kernel does the few writes itself through one new operation of call 99,
`CIUKI_RECOVERY_UPDATE_CACHE` (op 18; record `struct ciuki_update_cache`, 388
bytes, rows in `tests/host/abi_layout_test.c`), implemented in
`fs/update_cache.c` and admitted in `proc/syscalls_sysvc.c`:

| Action | Effect |
| --- | --- |
| `INFO` | the cache state (selected, complete, total, held, name, SHA-256) and the channel's accepted sequence; round 6: takes the update flag (waits up to 2 seconds, then `EBUSY`); round 7: takes the reader flag instead, which `STATUS` does not report as busy |
| `READ` (round 7, action 8) | the bytes of `FEED.TXT` (`name` empty or `FEED.TXT`; `FEEDTXT.NEW` when `FEED.TXT` is absent), `APPLIED.TXT` or `BASE.TXT` into the caller's buffer (`data`, `length` 1 to 65536): `held` bytes copied, `total` the file's size, `offset` its write time in UTC seconds (0 unknown); `ENOENT` absent, `EINVAL` another name; any session, under the reader flag (14.16) |
| `FEED` | only for the channel of `update.cfg` (`EINVAL` otherwise, before the signature); verifies `feed.sig` over the domain prefix and the feed with the update key, parses the feed, refuses a sequence lower than the channel's accepted one or the same sequence with other bytes (`ESTALE`), then stores `FEED.TXT`, `FEED.SIG` and the row `channel sequence sha256` in `FEEDSEQ.TXT` (at most 8 channels; written as `FEEDSEQ.NEW`, then renamed). An unreadable `FEEDSEQ.TXT` (any error but "absent") refuses the feed. Round 3: a feed whose `expires` is before the kernel's time is refused (`EINVAL`, "the feed has expired") when that time is valid (a qualified RTC reading from 2026-01-01); a row of `FEEDSEQ.TXT` that cannot be parsed is damage, not an absent row (below). Round 4 (14.13): the floor is the channel's own, never another channel's; a channel whose floor is unknown is refused (`EIO`) until `REPAIR`; at a floor whose feed bytes are not recorded (a floor-only row, a damaged hash) the signed feed of that same sequence is accepted again. Round 5 (14.14): the floor is the highest of the channel's record, the boot memory and the stored `FEED.TXT` when that is the channel's authentic feed; the record is written before `FEED.TXT`. Round 6 (14.15): the record is version 2 (checked rows, `rows=`), `FEED.TXT` and `FEED.SIG` are written as `FEEDTXT.NEW`/`FEEDSIG.NEW` and renamed, a busy file is `EBUSY` |
| `BEGIN` | selects one package (name, size, SHA-256) only when the channel's accepted feed offers it to this computer (round 2: a record with that SHA-256, size and file name whose `from_identity` is the running identity and whose `dos_sha256`, when present, is the DOS image's; `ESTALE` otherwise, `ENOENT` without an accepted feed, the cache untouched); the same description resumes, another one replaces the old download; refuses when drive C: lacks its size plus 16 MB (`ENOSPC`) |
| `WRITE` | appends at most 32 KB at exactly the held offset (`ERANGE` otherwise); at the declared size the kernel checks the SHA-256, the container and the manifest signature, and marks the download complete or removes it (`EILSEQ`) |
| `CLEAR` | removes the download; a standard user cannot remove a complete download that the accepted feed still offers (`EACCES`), only an incomplete or stale one. Round 6 (14.15): refused only when `FEED.TXT` is authentic, is the configured channel's feed at its floor and offers the download |
| `REPAIR` (round 3, action 6; round 4) | administrators and SYSTEM only (`EPERM`): for one channel (`channel`, empty for the configured one) writes a floor-only row (or keeps a readable row that already holds it with its SHA-256) at the channel's recovered sequence, the highest of its own readable row and damaged lines, the highest sequence the kernel saw for it in this boot, and the administrator's `sequence` (0: none); refused (`EINVAL`) when none of them is known. Other channels' damaged lines stay as they are; lines that name no channel are removed. A channel whose record is not damaged is left as it is (14.13; `[update] cache repair channel=<c> sequence=<n> source=record|boot|given ...`). `ciuki-update repair [channel=<name>] [sequence=<n>]` calls it. Round 5 (14.14): the recovered floor also comes from the stored `FEED.TXT` (its SHA-256 goes into the row when it is the feed at the floor); `sequence` only for an unknown floor, never above a known one; lines naming no channel removed only for the configured channel or while its floor is known. Round 6 (14.15): the floor's "known" is the one `INFO` reports; a version 1 record is upgraded |
| `RESET` (round 6, action 7) | administrators and SYSTEM only (`EPERM`): sets one channel's floor (`channel`, empty for the configured one) to exactly `sequence` (`EINVAL` for 0), lower or higher, with a floor-only row and the boot memory; a `FEED.TXT` of the channel above it is deleted after the record; can be run again (14.15). `ciuki-update reset [channel=<name>] sequence=<n> [confirm=<n>]` |
| `STAGE` (round 2) | administrators only (`EPERM`): installs the complete download only when its SHA-256 equals the caller's expected one (`sha256`, the record the caller shows, read at install time) and the channel's accepted feed still offers it to this computer and, when the kernel's clock is valid, has not expired (round 4; `ESTALE` otherwise, also when no accepted feed offers it, "check for updates again"; `EIO` when the channel's floor is unknown; `ENOENT` when incomplete); then the op 13 stage path with every check of sections 3-6. The admission runs under the update lock before the status view is reset, so a refusal leaves the last status as it was |

Files: `Cache\PACKAGE.CUP` (the bytes), `Cache\PACKAGE.INF` (the
description, written before the first byte), `FEED.TXT`, `FEED.SIG`,
`FEEDSEQ.TXT` (and, between a write and its rename, `FEEDSEQ.NEW`,
`FEEDTXT.NEW`, `FEEDSIG.NEW`; round 6).

Damaged record (round 3; per channel since round 4, 14.13). Every row must
be `channel sequence sha256` with a valid channel, a decimal sequence and 64
hex digits, at most 8 distinct channels, under the header line; an empty,
unterminated, over-long, duplicate or NUL-bearing row, a ninth channel or a
damaged header is damage. A damaged line whose first field is a channel
name belongs to that channel only: when its sequence field reads as a
number, that number is the channel's floor (a damaged SHA-256 alone keeps
it), together with the channel's own readable row; when it does not, the
channel's floor is unknown. A damaged line that names no channel, or a list
longer than the kernel writes, leaves every channel without a readable row
of its own unknown. A known floor refuses `FEED` below it, accepts a feed
above it and the signed feed of the floor's own sequence (TUF 1.0.37
5.4.3.1); an unknown floor refuses `FEED`, `BEGIN` and `STAGE` with `EIO`
("the record of accepted feeds is damaged; an administrator must repair
it"; the user errno set has no `EUCLEAN`). The feed record says
`record=damaged` or `record=unknown`. An accepted feed rewrites only its own
channel's lines; every other damaged line is kept byte for byte. An
administrator's `REPAIR` gives the channel a floor-only row (sequence, 64
zeros) at its recovered sequence (above). A power cut at any device event leaves either the previous
state or a resumable prefix (`tests/host/fs/test_update_cache.c` cuts every
event of the completing write and of the feed record). Callers: `INFO`
and `READ` (round 7) answer anyone; `FEED`, `BEGIN`, `WRITE` and `CLEAR` need an administrator or
SYSTEM, or a live member of Users with a logon session who is not in Guests
(the agent of a standard user downloads, as Windows Me's does); a Guest and a
service subject without a session get `EPERM` before the cache is touched
(`tests/host/security/system_services_test.c`, `test_update_cache_admission`;
policy census row in `tests/host/security/policy_census.py`). Mutating actions
are serialised with the update lock (`EBUSY`).
Installation from the cache is `STAGE` (above); `ciuki-update install` and
the window's Install pass the SHA-256 of the feed record they show. The
older path, `CIUKI_UPDATE_STAGE` (op 13) of any `.cup` file by an
administrator (Install from File..., `ciuki-update stage`), keeps every check
of sections 3-6 and does not consult the feed. Round 3: op 13 refuses any
path inside `C:\SYSTEM\UPDATE\CACHE` (`EACCES`, "the downloaded update is
installed from CiukiOS Update, not from its cache folder"), whatever its case
or spelling (sub-folders, `.` and `..`, the layout-1 spelling), judged on the
resolved node (`px_update_cache_member`, `proc/posixpath.c`); the download is
staged only through op 18 `STAGE`, with its feed admission.

The Automatic Updates settings are system setting 14
(`CIUKI_SYSTEM_SETTING_UPDATES`, `C:\SYSTEM\SETTINGS\update.cfg`), written
through the existing administrator-only `ciuki_system_setting_set` after the
kernel parses it (`update_config_parse`, `ciuki/update_feed.h`). Why a kernel
change at all: without it the sealed directory leaves either a world-writable
cache (any program could plant a package or a feed record) or downloads only
while an administrator is logged on; both contradict the directive. Next free
numbers after this lane: call 99 op 19, system setting 15 (round 3 uses op
18 action 6, `CIUKI_UPDATE_CACHE_REPAIR`, round 6 action 7,
`CIUKI_UPDATE_CACHE_RESET`, round 7 action 8, `CIUKI_UPDATE_CACHE_READ`; no
new op or setting).

### 14.6 The client: CiukiOS Update, the agent and `ciuki-update`

The engine is `apps/update/ota.c` (no platform calls; host-tested with an
HTTP double, `tests/host/update/ota_test.c`) over a small I/O table that
`apps/update/ota_native.c` fills with the resolver, TCP, the browser's TLS
(`sdk/netsurf/port/tls.c`, pinned anchors, server name checked) and call 99.
Round 3: the TLS session is `ciuki_tls_create_system`, the machine trust
store only (14.12), never the user's personal roots.
HTTP/1.1 framing is the browser's parser (`sdk/netsurf/port/http.c`), every
body bounded (feed 64 KB, signature 80 bytes, package its feed size).

- **The window** (`/Programs/update`, `apps/accessories/update_*.c`;
  Start > Programs > Accessories > System Tools > CiukiOS Update and the
  Control Panel applet CiukiOS Update under System and Maintenance): Check
  Now and Download and Install (on a worker thread, one sentence per result,
  the release notes link opens the browser), Install from File..., Update
  History with Restore (sections 5-6), and the Automatic Updates dialog
  (Windows Me's three choices; administrators change it, others read it). A
  standard user sees the administrator notice. Command lines:
  `--page=install`, a `.cup` path, `--agent`. The `.cup` type opens it
  (`HKCR\.cup` = `CiukiOS.Update`, open = `"/Programs/update" "%1"`,
  installed once on new and existing hives without overwriting a user's
  association; Files type and the `type:.cup` icon). The program keeps its
  English name in Italian too, as Windows Update does.
- **Check** (`ota_check`): no network route, no request; no qualified
  clock (round 2, `ciuki_tls_clock`: an RTC reading after 2026-01-01), no
  request either: result `clock`, "check the date and time"; fetch `feed.txt`
  and `feed.sig` (at most 3 redirects to an absolute URI or an absolute path
  on the same host, never from https to http; 60 s idle timeout), parse,
  match (14.2), refuse another channel or an expired feed (UTC clock), then
  hand the feed to the kernel (`FEED`), which has the last word on the
  signature and the sequence. Results: up to date, found, other version
  (the installed version is not one the feed serves: the message names the
  versions it serves, this computer's version, and points to the complete
  installation of the latest release on ciukios.com), offline, connection, TLS, timeout, HTTP, protocol, bad feed, bad
  signature, old feed, expired, busy, denied, clock (the date is not set, or
  the server's certificate is not valid at it: "The date and time of this
  computer are not correct ... Set them in Control Panel > Date and Time",
  Italian "La data e l'ora di questo computer non sono corrette ..."), not
  offered; round 3: certificate (the server's certificate is outside its
  validity while this computer's date is plausible, 14.12) and record (the
  kernel's record of accepted feeds is damaged, `EIO`).
- **Download** (`ota_download`): a complete download of the same record
  needs no network; otherwise the record's `free_space` minus the bytes
  already held is compared with drive C:'s free space (`/dev/media`
  `MEDIA_GET_SPACE`; a count still running is not trusted and the kernel's
  `ENOSPC` decides), and a shortfall is refused before any request, naming
  the space in MB ("CiukiOS needs N MB of free space on drive C: to download
  and install this update.", Italian "Per scaricare e installare ... N MB");
  `BEGIN`, then `GET` with `Range: bytes=<held>-`
  (RFC 9110 14.2); a `206` must start at the held offset and describe the
  feed's size, a `200` (a server without ranges) has its held prefix skipped,
  a `416` restarts once from zero; bytes go to the kernel in 32 KB `WRITE`s;
  up to 3 reconnections while bytes keep arriving. A hash or signature
  mismatch removes the download (damaged).
- **Agent** (`apps/update/agent.c`, `update --agent`): started by the desktop
  in every session (not in Safe Mode) with a notification channel
  (`CIUKI_NOTIFY_FD=3`, shared with the print spooler's notices; the
  `update:install`/`update:download` actions and the tray icon
  `SH_TRAY_UPDATE` open `update --page=install`); lowest priority
  (`nice(19)`); first check 5 minutes after logon, then every 24 hours (a
  clock set back by a day counts as due), one hour after a failure (24 hours
  when the failure is the clock's: no hourly retries while the date is
  wrong; a server certificate failure, round 3, takes the hourly retry),
  nothing
  without a route; with the setting "download" it downloads and announces
  "Updates are ready to install" ("Aggiornamenti pronti per l'installazione")
  with an Install action; with "notify" it announces "Updates are available"
  with a Download action; with "off" it does nothing. One notice per version.
  A staged package waiting for its restart stops it; a download left from an
  installed version is removed. A standard user's notice says that an
  administrator must install it. In a Guest session the kernel refuses the
  feed and the agent ends.
- **`ciuki-update check | download | install`**: key=value records
  (`channel`, `identity`, `sequence`, `expires`, the record's fields,
  `downloaded`, `held`, `download`, `installed_version`, `latest`, `needs`,
  `reason`, `result=<word>`). `install` stages a complete download without
  touching the network (an SSH session has no network, 13.2b) when the stored
  accepted feed still offers it, passing that record's SHA-256 (round 2);
  otherwise it checks, downloads and stages. Round 3: the stored feed passes
  the checks a fetched one does (its channel, and its `expires` against the
  UTC clock, `ota_stored_feed`); otherwise `stored_feed=<word>` and
  `stored_reason=` are printed and the online path runs, whose kernel `FEED`
  refuses an expired feed as well. Before staging it compares the
  record's `free_space` with drive C: (`needed_mb=`, `result=no-space`). Staging keeps the live-or-restart consent of
  fx-updateux. `ciuki-update config [automatic=...] [feed=...] [channel=...]`
  prints the Automatic Updates settings and, with arguments, changes them
  (administrators; 14.7), so the whole cycle runs from an SSH session.
  Round 3: `ciuki-update repair` (op 18 `REPAIR`; round 4: `[channel=<name>]`,
  default the configured channel, and `[sequence=<n>]`, the last feed
  sequence an administrator knows, for a channel whose own sequence is
  damaged; prints `repair=done|refused`, `channel=`, `sequence=`) and `ciuki-update trust list | add <root.cer> |
  remove <sha256>` (the machine trust store, 14.12; `result=ok|exists|
  refused|invalid|absent`).

### 14.7 Automatic Updates settings (`update.cfg`)

`automatic=download|notify|off` (Windows Me's three choices; default
`download`), `feed=<http:// or https:// base>` (default
`https://ciukios.com/updates`), `channel=<name>` (default `beta`). One file per
machine; only administrators change it (the update centre's Automatic Updates
dialog is read-only for other users). A missing or unreadable file means the
defaults.

### 14.8 Log records

Kernel records (boot log and netlog): `[update] feed channel=<c>
sequence=<n> result=<errno>`, `[update] cache begin bytes=<n> result=<e>`,
`[update] cache verify bytes=<n> result=<e>`, `[update] cache action=<a>
uid=<u> result=<e> <reason>` (a plain successful `WRITE` is not logged);
round 3: the feed record gains ` record=damaged` while a damaged row keeps a
floor; round 4: ` record=unknown` when the channel's floor is unknown,
`[update] cache admit bytes=<n> result=<e>` (the `STAGE` admission) and
`[update] cache repair channel=<c> sequence=<n> source=record|boot|given|-
rows=<n> dropped=<n> lost=<n> result=<e>` (`dropped`: the damaged lines
read; `lost`: other channels whose record could not be kept).
Client records (standard error of the agent and of `ciuki-update`, and the
session's own log `UPDATE.LOG`, appended through call 99 LOG with a UTC time
stamp, which Collect logs gathers as `ulog:UPDATE.LOG`): `[update] check
channel=<c> sequence=<n> http=<status> result=<word>`, `[update] download
package=<file name> held=<n> size=<n> result=<word>`, `[update] agent
start|stop|notify=ready|available`; round 3: `[update] tls certificate-date
verdict=clock|certificate` (the client's own date check of a refused server
certificate, 14.12). Per-user logs are never streamed to
netlog (fx-ota), so the netlog sees the kernel records only. No record
carries a URL, a host name, credentials or a user's file name; the package
name is the feed's file name.

### 14.9 Tests

| Test | What |
| --- | --- |
| `tests/host/test_update_release.py` | feed grammar (accepted and refused texts), `release` with 2 earlier releases x 2 editions = 4 packages, feed, signature, notes, `site.json`, states, `feed-resign`, duplicate releases; the client (`ota_test --release`) reads the real output with a real key; round 2: `feed-init` (header-only, read "up to date" by the client), the sequence guard with and without `--force`, the coverage guard (refused naming the stranded versions, accepted when covered), a missing or directory signing key for every signing command |
| `tests/host/test_update_fixture.py` | round 2: the update host of `scripts/test/https_fixture.py` (per-run CA, `ciukios.com` leaf for that SNI only, single byte ranges, 416, ignored multi-ranges, refused paths, an interrupted package resumed with 206) |
| `tests/host/test_update_client.py` | `ota_test`: up to date; found per identity and DOS image; other version; chunked; offline; expired; bad, bare and replayed signatures; malformed; other channel; HTTP error; redirect; Guest; download complete, resumed with 206, from a server ignoring Range, wrong 206, 416, unverified whole, hash mismatch, no space, busy, 404; the agent's schedule and the three settings with an administrator and a standard user; round 2: the clock (no request, agent retry after 24 hours, the TLS clock and certificate-date failures of `ota_tls.h`), redirects to an absolute path and never to http, a configured test channel, a download the feed does not offer, free space before download and install, `Content-Range` forms of a 206, install by the record shown (incomplete, no space, standard user, another record, stale) |
| `tests/host/fs/test_update_cache.c` (`scripts/test/host_kernel_tests.sh`) | the kernel cache over the production FAT/VFS, including power cuts at every device event; round 2: configured channel only (`qemu` only when set), unreadable `FEEDSEQ.TXT`, BEGIN of an offered package only (identity, size, name, DOS image in either hex case), STAGE admission (incomplete, other SHA, stale feed), a standard user's CLEAR |
| `tests/host/security/test_system_services.py`, `test_policy_coverage.py` | call 99 op 18's admission (Guest and session-less subjects refused, INFO open, malformed records) and setting 14 (administrators only, parsed as the agent parses it); the policy census rows |
| `scripts/test/host_abi_tests.sh` | `struct ciuki_update_cache` and the new constants |
| round 3 rows | `test_update_release.py`: coverage by a previous record's `from_identity`, `feed-init` with `--first-release`, refused without it, refused when the release record lists the channel, and the record `release` writes; `test_update_client.py` (`ota_test` round 3): `UNIFIED.SHA` folded before validation as the kernel does, `EIO` from FEED/BEGIN/STAGE as `record`, the DER validity walk (UTCTime and GeneralizedTime, compared with OpenSSL certificates), the certificate-date verdicts, the hourly retry of `certificate`, no balloon for clock or certificate failures, the stored feed's channel and expiry; `fs/test_update_cache.c` round 3: damaged rows of every kind, the floor, a feed above it, another channel's floor row, `REPAIR`, an expired feed by a valid kernel clock; `security/system_services_test.c`: `REPAIR` admission, FEED's clock only when valid, op 13 refusing the cache folder in every spelling while op 18 `STAGE` still stages; `logupload_tls_test.c`: the machine store ignores personal roots and honours a machine root; `test_update_scenario.py`: the QEMU update scenarios of 14.12 (selection, inputs by name, refusals, the stick, the fixture, QEMU arguments, the verdict) |
| round 4 rows | `fs/test_update_cache.c` (`round3`, `round4`): a damaged sequence field makes only its channel unknown; `beta 57` with a damaged SHA-256 refuses feed 3 and accepts 57 and 58; five damaged sequence fields refused until `REPAIR` with a given sequence; repair from the boot memory and from the given value, older feeds refused afterwards; three channels, two damaged, kept byte for byte by a feed and a repair of the third; a line naming no channel; a list longer than the kernel writes (`lost`); STAGE refusing an expired accepted feed by a valid clock; `security/system_services_test.c`: the `REPAIR` channel and sequence pass-through, STAGE with and without a valid clock, op 13 refusing `C:\CiukiOS\System\Update\Cache` in six spellings; `update/ota_test.c`: STAGE `ESTALE` (expired or not offered) shown as not offered |
| round 5 rows | `fs/test_update_cache.c` (`round5`): review r4's probes A-H (a changed channel name, a cut list, a header-only list, a lost list in the same boot and after a restart, a changed digit, a line naming no channel with another channel's `REPAIR` refused on a new boot, the bytes at the floor known from `FEED.TXT`, a mistyped `sequence=` never above a known floor), the two-space rule, the lost-rows line, `INFO` flags; power cuts of a feed with kept damaged lines, of `REPAIR` from `FEED.TXT` and with a given sequence, and of a computer's first feed; `update/ota_test.c` (`test_round5`): the repair preview |
| round 6 rows | `fs/test_update_cache.c` (`round6`): version 2 rows and the probes N1/N2 (bit flips in each field, other spacing, no check), `rows=` mismatches; N6 and probe A's phantom row in versions 1 and 2; `RESET` (N7, N8, lower, same, higher, again, 0, a bad name, `FEED.TXT` at and above the floor, a version 1 record); N3, N11 and `FEEDSIG.NEW` as proof of lost rows; N4 and the `.NEW` fallbacks; `EBUSY` from held `FEEDSEQ.TXT`, `FEED.TXT`, `PACKAGE.INF` and `PACKAGE.CUP`; the standard user's `CLEAR` rule; the verified-feed memory (signature checks counted); N12 with long version 1 and 2 records; the upgrade keeping floors; power cuts of `RESET` and whole `FEED.TXT`/`FEED.SIG` after every feed cut; `security/system_services_test.c`: `RESET` admission and pass-through, `INFO` waiting for the update flag; `update/ota_test.c` (`test_round6`): `EBUSY` as `OTA_BUSY` in check, download and install, the reset preview, the sequence parser and confirmation |
| round 7 rows | `fs/test_update_cache.c` (`round7`): a read-only bit on `FEEDSEQ.TXT`, `FEED.TXT`, `FEED.SIG` (FEED, RESET) and `PACKAGE.CUP`/`PACKAGE.INF` (WRITE, CLEAR) cleared and the action done; a folder entry named `FEEDSEQ.TXT` (FEED, REPAIR, RESET: `EIO` with ScanDisk; INFO: floor unknown; RESET's `FEEDSEQ.NEW` read once the entry is gone) or `FEED.SIG`; a failed signature check not repeated for the same bytes, repeated for other signature bytes and after a restart; `FEEDSIG.NEW` verifying `FEED.TXT`; probe U1 (version 1 upgrade keeps `FEED.TXT`'s floor) and U2 (`RESET` keeps `FEED.SIG`, a later lost list is `EIO`); `update_feed_decimal` maxima and `rows=` 10 and 17; `READ` of each name, `FEEDTXT.NEW`, short buffer, `EINVAL`, `EBUSY`, `EIO`, and `FEED` after a read; `security/system_services_test.c` (`test_update_round7`): `C:\SYSTEM\UPDATE` files denied to an administrator, two standard users and Guest (open and create), `NATIVE.LAY` readable, op 18 `READ` (copy, size, UTC time, name kept, short buffer, `ENOENT`, `EINVAL`), `STATUS` not busy during `INFO` or `READ`, a writer waiting for the reader (released, or `EBUSY` after 2 s), a reader waiting for a writer, op 18 `STAGE` reading `PACKAGE.CUP` through the kernel; `desktop/update_test.c`: Install's `EBUSY` with STATUS idle, ARMED and PENDING; `update/ota_test.c` (`test_round7`): `ota_repair_confirm_needed` when `INFO` fails or the floor is unknown; `testerlogs_native_test.c`: the `update:BASE.TXT` source |

### 14.10 Open decisions (fx-updatedist)

- **Standard users.** CiukiOS has no "run as administrator" elevation path
  (`docs/design/user-security-contract.md`); the notice therefore follows
  Windows XP without `ElevateNonAdmins`: it tells a standard user that an
  administrator must log on and install. A credential prompt would need a
  separate contract.
- **Feed lifetime.** A feed is valid 90 days by default; the owner must run
  `feed-resign` (new sequence) before it expires, or machines report
  "expired" and download nothing.
- **Shared toolkit change.** Check boxes and option buttons whose box holds
  two lines or more and whose label does not fit now wrap the label
  (Windows' `BS_MULTILINE`, `apps/libdeskui/widgets.c`), for the long
  Automatic Updates choices; the toolkit, small-screen and keyboard
  navigation pins still pass. Round 2: the wrapped label keeps its mnemonic
  (`du_label_wrap`, the `&` letter underlined on whichever line it falls),
  so the three Automatic Updates choices have access keys (`&Automatically`,
  `&Notify`, `&Turn off`; Italian `&Scarica`, `&Avvisa`, `&Disattiva`).
- **Plain HTTP mirrors.** `feed=` accepts `http://` bases (the lead's QEMU
  scenario serves one from the host); signatures make that safe for
  integrity, not for privacy. Restricting it to `https://` is a one-line
  change in `update_config_parse`. A redirect never leads from `https://` to
  `http://` (round 2).

### 14.11 Round 2: channels, clock and free space (fx-updatedist)

- **Channels.** The kernel accepts a feed, a download and a staging only for
  the channel of `update.cfg` (default `beta`): a test channel such as `qemu`
  works only on a computer whose administrator set `channel=qemu`
  (`ciuki-update config channel=qemu`). Each channel has its own sequence row,
  but test feeds never use the public channel; public sequences start above
  any sequence a test ever used, and test packages and feeds are deleted after
  the test (`build/codex/updatedist-qemu.md`).
- **Clock.** The client reads UTC only from a qualified real-time clock
  (`ciuki_tls_clock`, the same date the TLS verifier uses). Without one it
  does not fetch, and the feed's `expires` is never skipped silently: the
  result is `clock` and the message asks to set the date and time. A TLS
  failure because the certificate is expired or not yet valid at the
  computer's date (RFC 5280 4.1.2.5; BearSSL `BR_ERR_X509_EXPIRED`, or
  `BR_ERR_X509_TIME_UNKNOWN` with no time) is the same `clock` result
  (`apps/update/ota_tls.h`). The agent then waits for its next daily check
  instead of retrying every hour. (Superseded in round 3, 14.12: a
  certificate date failure is `clock` only when the client's own date check
  puts this computer's clock before the certificate's validity; otherwise it
  is `certificate`, retried hourly.)
- **Free space.** The feed's `free_space` (the conservative staging bound of
  `make_update.py`, package included) is compared with drive C:'s free space
  before downloading (less the bytes already held) and before installing;
  the refusal names the space in MB (1 MB = 1,048,576 bytes, rounded up).
- **HTTPS by host name (QEMU design).** The guest keeps the production feed
  URL; its HOSTS file maps `ciukios.com` to the QEMU guestfwd address and the
  user's Trusted Roots (round 3: the machine trust store, 14.12) hold a
  per-run synthetic CA, for which
  `scripts/test/https_fixture.py` presents a `ciukios.com` leaf and serves
  the release tree with byte ranges (`tests/host/test_update_fixture.py`).
  The case and its expected records are in `build/codex/updatedist-qemu.md`.

Sources: RFC 9110 (HTTP Semantics), <https://www.rfc-editor.org/rfc/rfc9110>:
10.2.2 (Location, a URI reference resolved against the request target), 14.1.2
(byte range forms), 14.2 (a server may ignore Range), 14.4 (Content-Range),
15.3.7 (206), 15.5.17 (416 with `bytes */length`); RFC 5280, 4.1.2.5
(certificate validity), <https://www.rfc-editor.org/rfc/rfc5280>; The Update
Framework specification 1.0.37, 5.4 (rollback: a version never lower than the
trusted one), <https://theupdateframework.github.io/specification/latest/>;
BearSSL `inc/bearssl_x509.h` (X.509 status codes 53 and 54,
`third_party/bearssl`).

### 14.12 Round 3: review findings, machine trust store, QEMU scenarios (fx-updatedist)

- **One hash fold (finding 1).** The client and the kernel read the DOS
  image's `UNIFIED.SHA` with the same function, `update_feed_dos_sha`
  (`ciuki/update_feed.h`): the first 64 bytes are folded to lower case and
  then validated, so an upper-case file names the same image on both sides.
- **Damaged record (finding 2), op 13 and the cache (finding 3), feed expiry
  in the kernel (finding 7):** 14.5. `ciuki-update install` checks a stored
  feed's channel and expiry before it uses it offline (14.6).
- **Coverage and the first feed (finding 4):** 14.4.
- **Server certificate dates (finding 5).** BearSSL reports a certificate
  outside its validity as `BR_ERR_X509_EXPIRED` (54) for both ends of the
  interval, and `BR_ERR_X509_TIME_UNKNOWN` (53) without a time
  (`third_party/bearssl/inc/bearssl_x509.h`). The client then decides by its
  own check of the date (`ota_tls_date`, `apps/update/ota_tls.h`): it reads
  the leaf's validity from the DER the server presented (a bounded walk of
  `TBSCertificate`, UTCTime years 50-99 as 19xx and GeneralizedTime from 2050,
  RFC 5280 4.1.2.5) and answers `clock` only when this computer's UTC time is
  before 2026-01-01, before the `issued` time of the last feed it accepted,
  or before the leaf's `notBefore`; otherwise `certificate`: "The security
  certificate of the update server has expired or is not valid yet, so
  CiukiOS did not connect. CiukiOS will try again later. If the date and time
  of this computer are wrong, correct them in Control Panel > Date and Time."
  (Italian in `apps/accessories/po/it.po`), retried at the normal one-hour
  interval. A clock running ahead beyond `notAfter` cannot be told apart from
  an expired certificate without a trusted time source, which is why the
  message also names the date.
- **Machine trust store (lead decision, Windows XP model).** CiukiOS Update
  and Automatic Updates open TLS with `ciuki_tls_create_system`: the pinned
  anchors plus the roots and intermediates an administrator installed for the
  whole computer in `C:\SYSTEM\SETTINGS\Trusted Roots` (`Intermediate`
  below it), spelled through the folder-ID helper (`ciuki_settings_path`,
  folder 50) and written only by administrators (the SETTINGS policy); a
  user's personal Trusted Roots, intermediates and client identity are never
  read. In Windows the local machine store is "local to the computer and
  global to all users on the computer", and the current user stores other
  than Personal inherit it; CiukiOS keeps the two stores apart for this
  client so a user cannot add a root that the system's updater trusts.
  `ciuki-update trust list | add | remove` manages the machine store from a
  terminal or an SSH session. The agent shows no balloon for a clock or
  certificate failure (none for any failure); the window and `UPDATE.LOG`
  keep the message.
- **QEMU scenarios.** `tests/suites/f9-update.json` holds four acceptance
  cases on the `qemu-t23` profile: `update-check` (the feed reads "up to
  date"), `update-resume` (the fixture cuts the first package GET at 40 % and
  the client resumes with `Range`, 206), `update-install` (download, install,
  restart, the identity is the record's `to_identity`, the updated computer
  reads "up to date"; a package that changes `VMM.ELF` adds the kernel's own
  restart) and `update-rollback` (an older signed feed served after a newer
  one is refused as `old-feed`, TUF 1.0.37 5.4.3). Each case names its
  inputs, `build/test-runs/update-inputs/<scenario>/updates/qemu/` (and
  `updates/replay/qemu/` for the older feed), which the lead signs at run time
  with `make_update.py`. `scripts/test/update_scenario.py` opens only the
  files that layout names, refuses any other name unopened (a key never
  travels with the inputs and is never read), checks the feed with
  `config/update-public-key.pem`, and generates the steps: the ready image's
  automatic logon, a FAT USB stick written for the run (`PREP.BAT`: HOSTS maps
  `ciukios.com` to the fixture, `ciuki-update trust add` installs the run's
  synthetic CA in the machine store, `ciuki-update config automatic=off
  feed=https://ciukios.com/updates channel=qemu`; `RUN.BAT`, `AFTER.BAT`), the
  Terminal, and the kernel records to wait for. The fixture
  (`scripts/test/https_fixture.py`) serves the inputs over HTTPS by host name
  on a restricted user network; the verdict combines its request records with
  the result files the guest wrote to the stick. The selection is the suite
  case at run time; like every acceptance case the boot carries no fw_cfg
  request, so the production update path runs without a test hook. The
  overlay, the per-run certificates and the stick live under
  `build/test-runs/f9-update/` and are deleted with the inputs when the run
  passes. Commands: `docs/build-and-run.md` (QEMU update scenarios).

Sources: BearSSL `inc/bearssl_x509.h` (`BR_ERR_X509_TIME_UNKNOWN` 53,
`BR_ERR_X509_EXPIRED` 54; `third_party/bearssl`); RFC 5280, 4.1.2.5 (validity:
UTCTime and GeneralizedTime), <https://www.rfc-editor.org/rfc/rfc5280>; The
Update Framework specification 1.0.37, 5.4.3 and 5.5.5 (rollback: a version
never lower than the trusted one) and 5.4.4 and 5.5.6 (freeze: metadata whose
expiry is not after the update start time is refused),
<https://theupdateframework.github.io/specification/latest/>; Microsoft,
"Local Machine and Current User Certificate Stores",
<https://learn.microsoft.com/en-us/windows-hardware/drivers/install/local-machine-and-current-user-certificate-stores>,
and "System Store Locations" (`CERT_SYSTEM_STORE_LOCAL_MACHINE`,
`CERT_SYSTEM_STORE_CURRENT_USER`),
<https://learn.microsoft.com/en-us/windows/win32/seccrypto/system-store-locations>;
RFC 9110, 14.2 (Range), 15.3.7 (206), <https://www.rfc-editor.org/rfc/rfc9110>.
That the Windows XP Automatic Updates service runs as LocalSystem and so
uses the local machine store is the lead's decision record for this round;
the Microsoft pages read here define the stores but do not name the
service's account.

### 14.13 Round 4: per-channel floors, repair, STAGE expiry (fx-updatedist)

- **A channel's floor is its own (finding 1).** `FEEDSEQ.TXT` holds one row
  per channel; the floor of a channel comes only from its own lines. A
  damaged line is attributed to the channel named by its first field when
  that field is a valid channel name, the line is no longer than a row (107
  bytes without the LF) and holds at most two spaces. Its sequence field
  counts when it is a decimal number followed by a space: a damaged SHA-256
  alone keeps the floor (`beta 57 <hash with one bad digit>` refuses feed 3,
  accepts 57 and 58). A line whose sequence cannot be read makes the floor
  unknown: `FEED`, `BEGIN` and `STAGE` for that channel answer `EIO` ("the
  record of accepted feeds is damaged; an administrator must repair it")
  and the client shows `OTA_RECORD`. A line that names no channel may have
  been any channel's row, so every channel without a line of its own is
  unknown; a list of 1023 bytes or more (longer than the header and eight
  rows of 108 bytes) is truncated as read, so every channel is unknown.
- **Equal sequences.** A floor whose feed bytes are not recorded (a
  floor-only row, a damaged SHA-256) accepts the signed feed of that same
  sequence, as TUF 1.0.37 5.4.3.1 treats an equal version as the trusted
  one ("In case they are equal ... This is normal and it shouldn't raise any
  error"); the publisher signs one feed per sequence (`make_update.py`'s
  sequence guard, 14.4). A floor whose row holds the SHA-256 still refuses
  other bytes at that sequence (`ESTALE`). Lower sequences are always
  refused (5.4.3.1, 5.5.5).
- **Other channels are left alone (finding 3).** An accepted feed rewrites
  its own channel's row and removes its own damaged lines; every other
  damaged line is written back byte for byte, never with another channel's
  sequence. `INFO` reports the configured channel's own floor.
- **Repair (finding 2).** `REPAIR` (op 18 action 6; `channel` empty for the
  configured channel; `sequence` the administrator's value, 0 for none)
  writes a floor-only row at the recovered sequence, the highest of: the
  channel's readable row and damaged lines, the boot memory, and the given
  value. The boot memory is the highest sequence the kernel saw for each
  channel in this boot: the clean readable rows of channels without damaged
  lines (in a list the kernel could have written), each accepted feed, each
  repair. It is touched only under the update flag (`INFO` never changes
  it) and is lost at restart. With none of the three known, `REPAIR`
  answers `EINVAL` ("the last feed sequence of this channel is unknown; an
  administrator must give it") and writes nothing; the administrator then
  runs `ciuki-update repair sequence=<n>` with the last sequence the
  publisher released for the channel (the feed's `sequence` line). After
  the repair, older feeds stay refused. Lines that name no channel are
  removed; channels the boot memory knows that no longer have a line get a
  floor-only row, and the reason says "other channels may have lost their
  record" (such a line may have held the row of a channel this boot never
  saw; that channel reads as having no record until its next feed). When the other channels' damaged lines cannot be kept (a
  list too long to be read whole, or no room for them) each becomes a
  floor-only row at its known floor; a channel without one is counted in
  `lost=` and the reason says so ("other channels lost their record"). A
  channel whose record is not damaged is not rewritten (0, "not damaged for
  this channel").
- **`STAGE` checks the feed's expiry (finding 4).** The admission of a
  download compares the accepted feed's `expires` with the kernel's time
  when that time is valid, as `FEED` does (14.5): an expired feed refuses
  (`ESTALE`, "the accepted update feed has expired; check for updates
  again"), as does a channel with no accepted feed to offer the download
  (the floor-only row after a repair). The client shows both as "not
  offered" (`OTA_NOT_OFFERED`), never as an interrupted download. TUF
  1.0.37 5.4.4 and 5.5.6 refuse metadata whose expiry is not after the fixed
  update start time; the installation is the moment the accepted feed is
  used again.
- **The client's message (`OTA_RECORD`).** "CiukiOS Update could not use
  the record of the updates this computer has accepted: the record is
  damaged, or drive C: could not read or write it. Check drive C: with
  ScanDisk, then click Check Now again. If this message appears again, an
  administrator can repair the record with the command ciuki-update
  repair." It is true for an unknown floor, a read error and a write error
  (Italian in `apps/accessories/po/it.po`).
- **Op 13 (finding 6).** The layout-1 spelling
  `C:\CiukiOS\System\Update\Cache` of the cache folder is refused by op 13
  in six spellings (`tests/host/security/system_services_test.c`,
  `test_update_stage_cache_native`).
- **Limits.** The record carries no checksum: damage that turns one valid
  channel name into another, or one decimal sequence into another, reads as
  a valid row and cannot be detected. ABI: no new call, op, action, record
  field or constant; `struct ciuki_update_cache.sequence` is also the
  `REPAIR` input. Next free numbers are unchanged: call 99 op 19, system
  setting 15.

Sources: The Update Framework specification 1.0.37 (8 October 2026),
5.4.3.1 (the trusted timestamp version is lower than the new one; an equal
one is normal and ends the cycle without error), 5.4.4 and 5.5.6 (freeze:
the expiry is after the fixed update start time) and 5.5.5 (rollback: a
listed version never lower than the trusted one),
<https://theupdateframework.github.io/specification/latest/>
(raw text read from
<https://raw.githubusercontent.com/theupdateframework/specification/master/tuf-spec.md>).

### 14.14 Round 5: one damaged byte never lowers the floor (fx-updatedist)

Review r4 showed that one damaged byte in the channel or sequence field of
`FEEDSEQ.TXT`, a truncated record or a lost one still left the only
configured channel at floor 0, so a standard user could have an older signed
feed accepted. Round 5 takes the floor from more than the record.

- **Research.** TUF keeps no separate version counter: the client's trusted
  version is the persisted signed metadata itself. The specification
  (1.0.37, 2026-10-08) says "Persist timestamp metadata. The client MUST
  write the file to non-volatile storage as FILENAME.EXT (e.g.
  timestamp.json)" (5.4.5), compares every new timestamp with "the trusted
  timestamp metadata file" (5.4.3.1) and, under `VERSION`, "Clients MUST NOT
  replace a metadata file with a version number less than the one currently
  trusted". The reference client (python-tuf `ngclient/updater.py`,
  `_load_timestamp`) loads the stored `timestamp.json`, verifies it with the
  trusted root keys (`update_timestamp`) and only then compares; a missing
  or invalid local copy is logged ("Local timestamp not valid as final") and
  treated as absent. CiukiOS takes the first half (the stored signed feed,
  verified, is a floor source) and not the second: a missing or damaged
  record is damage, never "no record".
- **The floor (finding 1a).** A channel's floor is the highest of its own
  record (readable row and damaged lines), the boot memory (`seen[]`, the
  highest sequence the kernel saw for it in this boot) and the stored
  `FEED.TXT` when that parses as a feed of the channel and is authentic: a
  readable row of the record holds its SHA-256 (the row the kernel wrote
  after verifying it; no ECDSA needed), or `FEED.SIG` verifies over the
  22-byte domain prefix and the text with the built-in key. `FEED`, `BEGIN`
  (through the offer check), `STAGE`'s admission, `CLEAR`, `INFO` and
  `REPAIR` all use it. Probes A-E of the review: `bfta 57 <hash>` (the row
  still holds `FEED.TXT`'s hash), `bet` (cut), the header alone, a lost
  `FEEDSEQ.TXT` and `beta 17 <hash of 57>` all keep 57 while `FEED.TXT` is
  beta's 57; feed 3 or 20 is `ESTALE`.
- **Lost rows.** The kernel writes the record before `FEED.TXT` (below) and
  every record it writes has a row. So a record with no line but its header
  (`FEEDSEQ.TXT` empty or cut to the header; a `FEEDSEQ.NEW` alone like that
  next to a `FEED.TXT`), or a missing record next to an existing `FEED.TXT`,
  has lost its rows: every channel without another floor (boot memory,
  `FEED.TXT`) is unknown (`EIO` until `REPAIR`). An empty `FEEDSEQ.NEW` with
  no `FEED.TXT` is a first record cut short: no record yet. When an accepted
  feed rewrites such a record it adds the line `# rows lost: a channel
  without a row needs ciuki-update repair`, a line that names no channel, so
  other channels stay unknown until a `REPAIR` removes it (rule 3).
- **Write order.** `FEED` now writes the record (`FEEDSEQ.NEW`, delete,
  rename, flush), then `FEED.TXT`, then `FEED.SIG`, then flushes. A cut
  leaves the new floor with the older `FEED.TXT` (no accepted feed until
  the next check repeats the same feed) and never a `FEED.TXT` without its
  record; a cut between `FEED.TXT` and `FEED.SIG` leaves a `FEED.TXT` whose
  SHA-256 its row holds. This replaces the round 2 order, which on a
  computer's first feed would have left a `FEED.TXT` without a record.
- **Damaged lines (finding 1b).** A damaged line names the channel of its
  first field only when it has exactly the two spaces of a row; with fewer
  or more (`bet`, `betax57 <hash>`, `beta 57`, `beta 5 7 <hash>`) it names
  no channel.
- **Equal sequences.** The bytes at the floor are known when the row holds
  them or `FEED.TXT` is the channel's feed at the floor; then other bytes at
  that sequence are refused (probe G). Only when neither is known is the
  same sequence accepted again (decision D1 of round 4).
- **REPAIR (findings 2, 3).** The recovered floor is the record, the boot
  memory and `FEED.TXT` (so a repair after a restart needs no `sequence=`
  whenever `FEED.TXT` is the channel's). The row holds `FEED.TXT`'s SHA-256
  when `FEED.TXT` is the feed at the floor (the row its acceptance wrote),
  else 64 zeros. The administrator's `sequence=` is used only when none of
  these gives the floor, and never raises a known one (probe H: 570000
  typed for 57 leaves 57). Lines naming no channel (and lost rows) are
  removed only by a repair of the configured channel, or when the
  configured channel's floor is known without them (its own lines, the boot
  memory or `FEED.TXT`); otherwise `EINVAL`, "repair the record for the
  configured update channel first" (probe F). The channels the boot memory
  or `FEED.TXT` knows that then have no line get their row back. A row
  behind the boot memory or `FEED.TXT` counts as damaged and is raised.
- **`INFO` and the client.** `INFO` reports the floor above and two new
  flags, `CIUKI_UPDATE_CACHE_DAMAGED` (4: `REPAIR` has work) and
  `CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN` (8: `REPAIR` needs `sequence=`).
  `ciuki-update repair` prints `floor=<n>|unknown`, `record=damaged|sound`
  and, when a `sequence=` will not be used, `given=<n> used=no`, before the
  repair writes anything (`ota_repair_preview`). `INFO` reads the boot
  memory without the update flag: an entry is complete before the count
  that publishes it (release/acquire), and `INFO` never changes it.
- **Messages.** `OTA_NOT_OFFERED` covers a withdrawn package, an expired
  accepted feed and no accepted feed after a damaged or repaired record, so
  its text is now neutral: "CiukiOS Update must check for updates again
  before it can install this update. Click Check Now." ("Prima di
  installare questo aggiornamento, CiukiOS Update deve verificare di nuovo
  la disponibilità di aggiornamenti. Fare clic su Verifica ora."). The
  Italian `OTA_RECORD` text calls the record "elenco", not "registro", so it
  is not confused with the Registry.
- **Errors.** `FEED`: `ESTALE` older or other bytes at a known floor,
  `EINVAL` malformed, expired or another channel, `EILSEQ` bad signature,
  `EIO` floor unknown or a drive C: error. `BEGIN`: `ENOENT` no accepted
  feed, `ESTALE` not offered, `EIO` floor unknown or a drive C: error.
  `STAGE`: `ENOENT` no complete download, `ESTALE` another or withdrawn
  package, no accepted feed or an expired one, `EIO` floor unknown or a
  drive C: error. `REPAIR`: `EINVAL` floor unknown without `sequence=`, not
  a channel name, or lines naming no channel while the configured channel's
  floor is unknown.
- **Limits.** Without a checksum (decision D7 of round 4, still out), a
  record damaged into another valid row is detected only through the boot
  memory or `FEED.TXT`: with the last accepted feed of the configured
  channel in `FEED.TXT` (always so with one channel) the floor holds; with
  `FEED.TXT` lost or of another channel and a new boot, a record damaged
  into a valid lower row reads as that row. The boot memory holds at most
  eight channels. ABI: two new flag constants, no layout change; next free
  numbers unchanged (call 99 op 19, system setting 15).

Sources: The Update Framework specification 1.0.37 (2026-10-08), 5.4.3.1,
5.4.5 and the `VERSION` definition,
<https://raw.githubusercontent.com/theupdateframework/specification/master/tuf-spec.md>;
python-tuf `tuf/ngclient/updater.py` (`_load_timestamp`,
`_load_local_metadata`),
<https://raw.githubusercontent.com/theupdateframework/python-tuf/develop/tuf/ngclient/updater.py>.

### 14.15 Round 6: checked rows, RESET, busy files (fx-updatedist)

Review r5 (`build/codex/evidence/updatedist-review-r5.md`, probes N1-N12)
found that a row still holding the authentic `FEED.TXT`'s SHA-256 under
another channel or sequence was believed, that a floor raised by a damaged
number or a mistyped `sequence=` could not be lowered, that a lost record
next to `FEED.SIG` or a download read as "no record", that `FEED.TXT` and
`FEED.SIG` were written in place, that another program's sharing mode read
as "access denied", and that the preview and `REPAIR` judged "known floor"
in two places. Round 6 closes these and adds the row check left out in
round 4 (decision D7), before the first published ISO, so no installed
record needs a migration.

- **Research.** python-tuf persists every trusted metadata file through
  `Updater._persist_file`: "Write a file to disk atomically to avoid data
  loss", a `tempfile.NamedTemporaryFile(dir=self._dir, delete=False)` in the
  same folder, then `os.replace(temp_file.name, filename)`
  (`tuf/ngclient/updater.py`, MIT OR Apache-2.0). The specification asks
  the client to persist the timestamp it trusts (TUF 1.0.37, 5.4.5) and to
  compare every new one with it (5.4.3.1); it says nothing about a damaged
  local copy beyond refusing it ("Local timestamp not valid as final" in
  `_load_timestamp`). CiukiOS follows the atomic write for `FEED.TXT` and
  `FEED.SIG` and keeps its own rule that damage of the record never lowers
  a floor.
- **Version 2 of the record (D7).** `FEEDSEQ.TXT` starts with `# CiukiOS
  Update accepted feeds 2: rows=<n>`; each row is `channel sequence sha256
  check`, where `check` is the first 4 bytes (8 lowercase hex digits) of
  SHA-256 over the 25-byte domain prefix `CiukiOS-update-feedseq-2\0`
  (`UPDATE_FEED_ROW_DOMAIN`, `ciuki/update_feed.h`) and `channel sequence
  sha256`. Only a line with exactly three spaces, a channel name, a decimal
  sequence, 64 hex digits, a matching check and its LF is a row; every
  other line names no channel and its numbers are never a floor (probes
  N1/N2: `beta 5 7 <hash>`, `betax57 <hash>`, a bit flip in any field).
  A row that repeats a channel or is a ninth channel is damage of its
  channel at its checked sequence. When the header's `rows=` differs from
  the number of rows (a row cut away whole), the record has lost rows (14.14).
  The check is an integrity check against accidental damage, not a
  signature: SYSTEM alone writes the folder.
- **Version 1.** A round 5 record (its header, `channel sequence sha256`
  rows, damaged lines by the round 5 rules) is still read. The kernel
  writes only version 2, so the first `FEED`, `REPAIR` or `RESET` upgrades
  it: readable rows get their check; a channel whose round 5 floor is known
  (a damaged line with a readable number, the boot memory, `FEED.TXT`) gets
  a checked floor-only row at that floor (`FEED.TXT`'s SHA-256 when it is
  the channel's authentic feed at that sequence) and its damaged lines go;
  a channel whose round 5 floor is unknown loses its readable row and its
  damaged lines stay, now naming no channel, so it stays unknown until
  `REPAIR`. When eight rows leave no room the lines stay as they are.
- **The feed's own row (finding 1).** When `FEED.TXT` is authentic (its
  `FEED.SIG` verifies, or a row of its channel and sequence holds its
  SHA-256), a readable row that holds its SHA-256 with another channel or
  another sequence is damage of `FEED.TXT`'s channel at exactly
  `FEED.TXT`'s sequence: `REPAIR` has work, the row is not read as a floor
  of the channel it names, and, like a line naming no channel, it leaves
  every channel without a row of its own unknown (probe N6; the phantom row
  left by probe A, `bfta 57 <hash>`). A `FEED`, `REPAIR` or `RESET` of
  `FEED.TXT`'s channel removes the phantom row; a rewrite for another
  channel keeps it and adds the lost-rows line, because the next
  `FEED.TXT` may no longer prove whose row it was.
- **RESET (finding 2).** op 18 action 7, `CIUKI_UPDATE_CACHE_RESET`,
  administrators and SYSTEM only (`EPERM`): for one channel (`channel`,
  empty for the configured one) sets the floor to exactly `sequence`
  (`EINVAL` for 0 or a bad name), whatever the record, the boot memory or
  `FEED.TXT` say: a checked floor-only row (`FEED.TXT`'s SHA-256 when it is
  the channel's authentic feed at exactly that sequence), the boot memory
  set to it (also lowered), the damaged lines handled as `REPAIR` does
  (lines naming no channel only by the configured channel's reset or while
  its floor is known; `EINVAL` "repair the record for the configured update
  channel first" otherwise), and a `FEED.TXT` of the channel above the new
  floor deleted with `FEED.SIG` and the `.NEW` copies after the record is
  written. A power cut before the delete leaves the higher floor; RESET can
  always be run again. `[update] cache reset channel=<c> sequence=<n>
  previous=<p>[(unknown)] rows=<r> dropped=<d> lost=<l> result=<e>`.
  `ciuki-update reset [channel=<name>] sequence=<n> [confirm=<n>]` prints
  the floor, the record and `reset=<n>`, `change=lower|same|higher|unknown`
  (`ota_reset_preview`) and always asks for the number twice: `confirm=<n>`
  or, at a terminal, typed again (`confirm=needed`, `confirm=mismatch`
  otherwise). `ciuki-update repair ... sequence=<n>` asks twice too when
  `INFO` says the floor is unknown.
- **Lost record (finding 3a).** A record with no rows, or a missing one, has
  lost its rows also when `FEED.SIG` (or `FEEDSIG.NEW`) or
  `Cache\PACKAGE.INF` exists: the kernel writes those only after the record
  (probes N3, N11: `EIO` until `REPAIR`). An empty `FEEDSEQ.NEW` with none
  of them is still a first record cut short.
- **Atomic feed files (finding 3b).** `FEED` writes the record
  (`FEEDSEQ.NEW`, delete, rename), then `FEEDTXT.NEW` renamed to
  `FEED.TXT`, then `FEEDSIG.NEW` renamed to `FEED.SIG`, then flushes. The
  readers take `FEEDTXT.NEW` (`FEEDSIG.NEW`) when the final name is
  missing, the state a cut between delete and rename leaves; a cut never
  leaves a partly written `FEED.TXT` or `FEED.SIG` (the power-cut test
  compares both with the previous or the new bytes at every event).
- **Busy files (finding 4).** The cache opens its files with sharing modes
  (`FEEDSEQ.TXT` and `FEED.TXT` read with deny-write, written with
  deny-all). Another program's sharing conflict or byte-range lock, and a
  delete or rename of a file that is open, are `EBUSY` with "another
  program is using the update files; try again later", never `EACCES`
  (the same mapping makes a read-only attribute on these files `EBUSY`;
  only SYSTEM can set one in the sealed folder). `INFO` now takes the update
  flag too, waiting up to 2 seconds (10 ms steps) for a running action
  before it answers `EBUSY` ("an update operation is in progress; try again
  later"). The client maps `EBUSY` to `OTA_BUSY` (it does not stop the
  agent for the session as `OTA_DENIED` does), and the download returns
  `OTA_BUSY` when `INFO` is busy before `BEGIN`; the window says "CiukiOS
  Update is busy: an update is being installed or downloaded, or another
  program is using its files. Try again later." A `FEED` that finds
  `FEED.TXT` busy after its record advanced answers `EBUSY`; the next check
  publishes the same feed again (`FEEDTXT.NEW` already holds it).
- **One "known floor" (finding 5).** `channel_view` computes the flag once:
  known when the channel's own record is not unknown, or the boot memory or
  an authentic `FEED.TXT` gives the floor, or a clean readable row of its
  own exists. `INFO`'s `CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN`, the preview and
  `REPAIR`'s use of `sequence=` all read it.
- **CLEAR (finding 6).** A standard user's `CLEAR` of a complete download is
  refused (`EACCES`) only when `FEED.TXT` is authentic, is the configured
  channel's feed at its floor and offers the download (record, size, name,
  identity, DOS image); otherwise it removes it (an unknown floor no
  longer blocks it; this changes R5-D8). Removal deletes `PACKAGE.INF`
  before `PACKAGE.CUP`.
- **Verified feed (finding 7).** The kernel remembers, under the update
  flag, the SHA-256 of the `FEED.TXT` whose `FEED.SIG` it verified in this
  boot (or that it stored); `INFO` and the other actions compare the hash
  and skip the ECDSA check for the same bytes. `INFO` may set this memory,
  never the boot memory of floors.
- **Errors.** `FEED`, `BEGIN`, `WRITE`, `CLEAR`, `STAGE`, `REPAIR`, `RESET`
  and `INFO` add `EBUSY` (sharing or the update flag). `RESET`: `EPERM`
  not an administrator, `EINVAL` no sequence, a bad channel name, too many
  channels or the configured channel's floor still unknown, `EIO` a drive
  C: error.
- **ABI.** `CIUKI_UPDATE_CACHE_RESET` (7), op 18's `sequence` is RESET's
  exact floor; no layout change (`struct ciuki_update_cache` stays 388
  bytes). Next free numbers unchanged: call 99 op 19, system setting 15.

Sources: python-tuf `tuf/ngclient/updater.py` (`_persist_file`,
`_load_timestamp`),
<https://raw.githubusercontent.com/theupdateframework/python-tuf/develop/tuf/ngclient/updater.py>;
The Update Framework specification 1.0.37 (2026-10-08), 5.4.3.1 and 5.4.5,
<https://raw.githubusercontent.com/theupdateframework/specification/master/tuf-spec.md>.

### 14.16 Round 7: SYSTEM-only update files, reads through the kernel, damaged entries (fx-updatedist)

Review r6 (`build/codex/evidence/updatedist-review-r6.md`) found that the
window's Install showed the confirmation text for any `EBUSY`, that a
read-only bit or a folder entry on an update file read as "try again later"
for ever and that `RESET` could not replace an unreadable list, that any
process could hold an update file open against the kernel's writes, that
`INFO` made `STATUS` report a busy update and verified a bad signature on
every call, that only a missing `FEED.SIG` fell back to `FEEDSIG.NEW`, that
the version 1 upgrade ignored `FEED.TXT`'s floor, that `RESET` deleted
`FEED.SIG` (the evidence of a lost list), that `update_feed_decimal` let a
single digit exceed its maximum, and that `repair ... sequence=` skipped the
second confirmation when `INFO` failed. Round 7 closes findings 1-5 and
7-10; finding 6 (version 1 lists keep round 5's gaps until their first
write) stays accepted as in the review.

- **Research.** Win32: "If the file is a read-only file, the function fails
  with ERROR_ACCESS_DENIED" and "To delete a read-only file, first you must
  remove the read-only attribute" (`DeleteFileA`, Remarks);
  `FILE_ATTRIBUTE_READONLY`: "Applications can read the file, but cannot
  write to it or delete it" (File Attribute Constants). Windows 98 removes
  attributes with `Attrib.exe` ("Add or remove file attributes", Resource
  Kit appendix B, `build/rskt/wrkappb_3.htm`) and ScanDisk "checks and fixes
  problems" in the "Directory tree structure" (Resource Kit chapter 10,
  "Using ScanDisk", `build/rskt/wrkc10_5.htm`). TUF 1.0.37 5.4.3.1/5.4.5 and
  python-tuf `_persist_file` (14.15) still govern the feed files.
- **SYSTEM-only files (finding 3).** Every entry of `C:\SYSTEM\UPDATE`
  (`FEEDSEQ.TXT`, `FEED.TXT`, `FEED.SIG`, `Cache\`, `APPLIED.TXT`,
  `BASE.TXT`, the staged package, `PENDING`, ...) is `POLICY_SECRET`
  (`fs/security_policy.c`, `update_folder`, in both layouts: the physical
  chain `C:\SYSTEM\UPDATE` and the `/CiukiOS/System/Update` node; round 7
  matched the folder by name only, which missed layout 1's physical folder,
  corrected in round 8, 14.17): no session opens
  them, administrators included, so no program can hold one against the
  kernel's writes. The folder itself stays sealed (traversal and listing),
  and `NATIVE.LAY` stays sealed because DOSBox (`apps/dosbox/realmode_views.h`)
  and account creation (`apps/accounts/owner_kernel.c`) read it as the user.
  Sessions read `FEED.TXT` (the agent's last check time, the client's
  known clock moment, `ciuki-update`'s offered download),
  `APPLIED.TXT` (Update History, System File Checker's catalogue trust) and
  `BASE.TXT` (the terminal's `status`, the log bundle's
  `SYSTEM/BASE.TXT`, source `update:BASE.TXT`) through op 18 `READ`
  (action 8, `CIUKI_UPDATE_CACHE_READ`; libciuki `ciuki_update_read`):
  name `FEED.TXT` (or empty; `FEEDTXT.NEW` when `FEED.TXT` is absent),
  `APPLIED.TXT` or `BASE.TXT` (any case; `EINVAL` otherwise), at most
  `length` bytes (1 to 65536) into `data`; `held` the bytes copied, `total`
  the size, `offset` the write time in UTC seconds (0 unknown). The kernel
  opens the file with deny-write for the length of the call. op 18 `STAGE`
  reads `Cache\PACKAGE.CUP` through the kernel's own table too; op 13
  (Install from File...) still opens its path as the caller, so the cache
  folder is refused there by the policy before the round 3 check.
- **Reader flag (finding 4).** `INFO` and `READ` take a reader flag instead
  of the update flag; `STATUS` reports `BUSY` only for the update flag. A
  reader waits up to 2 seconds while a writer holds the update flag; a
  writer (every other action and an installation) takes the update flag,
  then waits up to 2 seconds for the reader and gives the flag back with
  `EBUSY` when the reader does not finish. One reader at a time.
- **Failed signature check remembered (finding 4).** When `FEED.TXT` is not
  vouched for by a row or by this boot's verified hash and its signature
  files do not verify, the kernel remembers the SHA-256 of `FEED.TXT` and a
  key over `FEED.SIG` and `FEEDSIG.NEW` (both as read, absent ones
  included) for the boot; the same bytes are not checked again (no ECDSA on
  every `INFO`), other bytes are.
- **`FEEDSIG.NEW` (finding 5).** When `FEED.SIG` does not verify, the kernel
  also tries `FEEDSIG.NEW` (`FEED` renames `FEEDTXT.NEW` before
  `FEEDSIG.NEW`: a cut or a held `FEED.SIG` between the two renames leaves
  the new `FEED.TXT` beside the old `FEED.SIG`).
- **Damaged entries (finding 2).** Only SYSTEM writes the folder, so an
  `EACCES` on an update file is either another holder's sharing mode
  (`EBUSY`, as in round 6) or damage. A write, delete or rename refused
  because the file's read-only bit is set clears the bit (`vfs_attrib`) and
  tries once more (`[update] cache read-only bit file=<f> cleared=yes|no`);
  when the bit cannot be cleared the action answers `EIO` "an update file
  is damaged and could not be repaired; run ScanDisk on drive C:". An entry
  with the directory bit where a file belongs (`EISDIR`, `ENOTDIR`, or the
  bit found by `vfs_stat`) is never removed by the kernel: `EIO` "an update
  file is damaged (a folder entry); an administrator must run ScanDisk on
  drive C:" (`[update] cache damaged file=<f> kind=entry|attribute`). `INFO`
  keeps reporting such a list as an unknown floor (round 5).
- **RESET of an unreadable list (finding 2).** Any error reading the list
  other than `EBUSY` and `ENOMEM` (a folder entry, a read error) is a lost
  list for `RESET`, which writes the new version 2 list (`[update] cache
  reset record=unreadable error=<e>`). With a folder entry in place of
  `FEEDSEQ.TXT` the new list stays in `FEEDSEQ.NEW` (the delete fails with
  the ScanDisk words) and the boot memory is not set; once ScanDisk removed
  the entry, the readers take `FEEDSEQ.NEW` as the list.
- **Version 1 upgrade (finding 7).** The upgrade asks `channel_view` for
  each channel's floor (its damaged lines, the boot memory and an authentic
  `FEED.TXT`): a channel whose floor is known gets a checked floor-only row
  (with `FEED.TXT`'s SHA-256 when it is the feed at that floor), one whose
  floor is unknown keeps its lines as before (probe U1).
- **RESET keeps `FEED.SIG` (finding 8).** `RESET` below `FEED.TXT` deletes
  `FEED.TXT` and `FEEDTXT.NEW` only; `FEED.SIG` stays as the evidence that a
  list existed (14.15, finding 3a), so a list lost later is `EIO`, never a
  first feed (probe U2). Without `FEED.TXT` it gives no floor.
- **Decimals (finding 9).** `update_feed_decimal` refuses a digit above the
  maximum (`9` with maximum 8); `rows=` is read up to twice the kernel's
  row limit (16), so a list with repeated rows is damage of those rows, not
  a damaged header.
- **CLI confirmation (finding 10).** `ciuki-update repair ... sequence=<n>`
  asks for the number twice when `INFO` fails as well as when it reports an
  unknown floor (`ota_repair_confirm_needed`).
- **Install's `EBUSY` (finding 1).** The window shows "still waiting for
  confirmation" only when `STATUS` is ARMED or has `PENDING`; otherwise the
  `OTA_BUSY` text.
- **ABI.** `CIUKI_UPDATE_CACHE_READ` (8); `struct ciuki_update_cache` keeps
  its 388 bytes (`data`, `length`, `name`, `total`, `held`, `offset` reused).
  Next free numbers unchanged: call 99 op 19, system setting 15.

Sources: Microsoft Learn, `DeleteFileA` (Remarks),
<https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea>;
File Attribute Constants,
<https://learn.microsoft.com/en-us/windows/win32/fileio/file-attribute-constants>;
Microsoft Windows 98 Resource Kit (local, `build/rskt`, read-only):
appendix B "Setup Files Overview" (`wrkappb_3.htm`) and chapter 10 "Disk
Management", "Using ScanDisk" (`wrkc10_5.htm`); The Update Framework
specification 1.0.37, 5.4.3.1 and 5.4.5,
<https://raw.githubusercontent.com/theupdateframework/specification/master/tuf-spec.md>.

### 14.17 Round 8: the update folder on layout 1, readers that wait, publish's rename (fx-updatedist)

Review r7 (`build/codex/evidence/updatedist-review-r7.md`) found that the
round 7 SECRET rule did not apply on layout 1, the layout of every canonical
image (`config/native-layout-image.json`, `"image_layout": 1`): the native
policy table had no node for the physical folder `C:\System\Update`, so
`policy_child` matched only the `/CiukiOS/System/Update` node and the files
stayed SEALED (readable by every session, holdable against the kernel's
writes). It also found that Update History waited up to 2 seconds on the UI
thread and showed "No update has been installed" when `READ` answered
`EBUSY` or `EIO`, that Setup Rescue could not collect `update:BASE.TXT`, that
`publish` did not clear a read-only bit before its rename, and that a failed
`vfs_stat` after `EACCES` answered `EBUSY`. Round 8 closes all five.

- **Research.** The Windows 98 Resource Kit names the update history and
  its undo: "If you are unable to connect to the Windows Update Web site,
  you can uninstall the latest updates by using Update Wizard Uninstall
  (Upwizun.exe) found on the Tools menu of Microsoft System Information",
  and System Information "Lists complete driver history" (chapter 27,
  `build/rskt/wrkc27_2.htm`). Microsoft's guidance for UI threads: "Write
  event handlers to return quickly. In cases where a non-trivial amount of
  work needs to be performed, schedule it on a background thread and
  return." ("Keep the UI thread responsive"). Win32 file attributes and
  ScanDisk as in 14.16; python-tuf `_persist_file` as in 14.15 (write the
  new file, then replace the old one by a rename).
- **Layout 1 (finding 1).** The native policy table
  (`config/native-layout-policy.json`, generated `fs/native_policy.inc`)
  has a `/System/Update` SEALED node (52 native nodes, `POLICY_RULES` 64).
  `policy_child` labels every child of the update folder but `NATIVE.LAY`
  SECRET when the folder is found by its physical chain, `Update` under the
  root-level `System` (layout 0's default rule, layout 1's new node), or is
  the `/CiukiOS/System/Update` node (`node_named`). Labels are computed on
  the physical chain (`px_policy_label_locked`), so the logical spellings
  `/System/Update` and `/CiukiOS/System/Update`, which layout 1 pins as
  views onto `C:\System\Update`, resolve to the same rule. The same class
  of defect was in op 13's cache check: `px_update_cache_member` matched
  `Cache` only under a `System` directory found by its fixed name, not
  under layout 1's root-level `System`; it now matches both chains.
- **Update History (finding 2).** The window reads `APPLIED.TXT` on its own
  thread (one at a time); History is disabled while that read runs and
  while the window stages an update, so the UI thread never waits for the
  reader flag. The result never covers another dialog: it opens when that
  dialog closes, and a closing window drops it. `ENOENT` shows "No update
  has been installed..."; any other error shows "The update history cannot
  be read now. Try again later." in an information box (no Restore button).
  Signature Verification reports an unknown catalogue (`SV_CATALOG_UNKNOWN`)
  when `APPLIED.TXT` or `SFC.LST` cannot be read (errors other than
  `ENOENT`; an absent `SFC.LST` after an update stays a mismatch): no file
  is trusted and the log says "not checked (... try again later)".
  `ciuki-status` prints `base=busy` on `EBUSY`, `base=unknown` when no
  update ran (`ENOENT`) and `base=unreadable` on other errors.
- **Setup Rescue (finding 3).** `rescue_path` maps `update:<name>` to
  `SYSTEM\UPDATE\<name>` on both layouts (the physical folder); a name
  that is empty or contains `/`, `\` or `:` is `ENOENT`. Setup reads the
  installed disk offline, without the kernel's policy.
- **publish (finding 4).** The rename of the staged `.NEW` file over the
  final one goes through `cfault` with `mutate=true` (`crename`), as the
  write and the delete do: a read-only bit on the staged file is cleared
  and the rename tried once more.
- **stat after EACCES (finding 5).** When `vfs_stat` fails after an
  `EACCES`, the action answers that error through `cerr` (`EBUSY` for a
  sharing conflict, `EIO` for a read error), not `EBUSY`.
- **ABI.** No new number or record; the `abi.h` and `recovery.h` comments
  now say the rule holds on both layouts. Next free numbers unchanged:
  call 99 op 19, system setting 15.

Sources: Microsoft Windows 98 Resource Kit (local, `build/rskt`,
read-only), chapter 27, "Troubleshooting Tools", `wrkc27_2.htm`; Microsoft
Learn, "Keep the UI thread responsive",
<https://learn.microsoft.com/en-us/windows/uwp/debug-test-perf/keep-the-ui-thread-responsive>;
the sources of 14.15 and 14.16.

### 14.18 The QEMU scenarios run: step order, PREP.BAT's end, drive paths (fx-f9update)

QEMU runs `bf180dbc` (`update-check`) and `3ad7eb38` (`update-rollback`) of
the `ca3fc9272` image never typed `RUN.BAT`, and `TRUST.TXT` on the stick
read `root=- / result=invalid error=22`.

- **Step order.** `acceptance.py` runs a step as wait, settle, actions
  (`Session._advance`). `update_scenario.command()` typed `RUN.BAT` in the
  step that waited for its `[update] feed` record, so the wait ran first and
  timed out after 600 s. Every typed batch is now its own step, followed by
  `<name>-started` (the kernel's `[launch-stage] name=ciuki-update` record of
  its first program, 120 s: a keystroke the Terminal did not take fails
  here), `<name>-done` (the scenario's records) and `<name>-end`.
- **PREP.BAT's end.** `prep-done` waits for `[sysvc] setting saved uid=<n>
  setting=14 bytes=<n> result=0`, the record the kernel writes when PREP.BAT's
  last command, `ciuki-update config`, saves `update.cfg`
  (`CIUKI_SYSTEM_SETTING_UPDATES`, `sysvc_jobs.c`; `bf180dbc` line 892), then
  for the stick's `[storage] quick_removal drive=<usb> ... result=0`
  write-back; a refused save (`result=-<n>`) fails the step at once. A
  5 s settle follows before `RUN.BAT` is typed: a Terminal running a batch
  drops keys (`apps/terminal/app.c`).
- **The batch's end.** `RUN.BAT` and `AFTER.BAT` end with `ciuki-update
  status > <usb>:\END.TXT`. `<name>-end` waits for its launch record (every
  earlier line ended) and then the stick's quick-removal write-back
  (`STORAGE_QUIET_MS` after the last change), so the result files are on the
  medium before the Terminal is closed and QEMU stops.
- **Drive paths.** The Terminal passes a native program its arguments as
  typed, and the native C runtime handed `E:\FIXTURE.CER` to the kernel,
  whose public path parser refuses `:` and `\` (`posixpath.c` `px_validate`).
  The C runtime's file calls now respell a path that starts with a drive
  prefix (`X:`, `X:\...`, `X:/...`) with the system drive mapping; any other
  `\` or `:` still fails with EINVAL ([posix-subset.md](posix-subset.md),
  fx-f9update amendment, round 2). The run's CA in DER parses as before;
  `trust add` of the same CA in PEM works too. `ciuki-update stage
  E:\PKG.CUP` (and `ciuki-update E:\PKG.CUP`) converts its package argument
  with the same helper before the UPDATE call (`update_main.c`
  `stage_argument`); the kernel's stage call still takes a native absolute
  path only.
- **Round 2 (review r1).** The typing step of `command()` takes a settle:
  1 s for `RUN.BAT` (after `prep-done`'s 5 s), 8 s for `AFTER.BAT`, typed
  into a new Terminal on the first start after an update was applied (as
  `PREP.BAT`). `<name>-started` has a fallback: when no launch record comes
  in 120 s, it presses Esc (the Terminal empties its input line), types the
  line once more and waits 120 s again; the step passes then, recorded as
  `fallback_used`. `<name>-done` fails at once on the kernel's record of a
  refused feed (`[update] feed channel=qemu sequence=<n> result=-<errno>`,
  `update_cache.c`), except the rollback scenario's expected `-116` for the
  replayed older feed.

Host tests: `tests/host/test_update_scenario.py`
(`test_no_step_types_and_waits`, `test_runner_order_with_a_guest_model`: the
real acceptance session against a guest whose records follow the keys that
cause them, through each scenario's last step, `after-end` and `close` for
install; the step shape of `ca3fc9272` times out there as in QEMU;
`test_dropped_line_is_typed_again`, `test_feed_refusal_ends_run_done`) and
`tests/host/test_native_windows_paths.py`. No ABI change.
