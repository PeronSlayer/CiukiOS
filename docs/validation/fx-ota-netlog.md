# fx-ota netlog: live log streaming to the development PC

- **Directive:** `docs/directives/fx-ota.md`, item 1, and its "Autonomous
  operation" addendum (crash records streamed before the automatic restart;
  a long-lived collector handling many boots).
- **Design, sources and decisions N1-N10:**
  [`docs/design/ciukios-update.md`](../design/ciukios-update.md), "netlog".
- **Operating note:** `docs/build-and-run.md`, "LAN log streaming (netlog)".

## What was missing

Before this change the kernel's records reached only COM1, the screen, the
black box and `C:\SYSTEM\LOGS\BOOT*.LOG`. Reading them after a trial meant
removing the disk or a serial cable; nothing left the machine over the LAN,
and a crash record was readable only after the disk was read back.

## Change

| Part | File |
| --- | --- |
| Record queue (early 32 KiB ring, 256 KiB of NORMAL pages when enabled, drop-oldest with counters), RFC 5424 formatter, settings and BOOT.CFG grammar, Ethernet/IPv4/UDP frames, panic flush | `src/kernel/core/netlog.c`, `src/kernel/include/ciuki/netlog.h` |
| Sender on the TCP/IP core (ARP-gated start, hello, previous-boot tail, replay, 16 datagrams a pass, statistics record, bounded shutdown flush, off-link refusal) | `src/kernel/net/lwip/netlog_udp.c` |
| Every boot-log record offered to netlog before the disk sink's checks | `src/kernel/core/bootlog.c` (`capture`) |
| Panic records and the emergency flush in `panic`, `panic_frame`, the double-fault handler | `src/kernel/core/output.c` |
| Polled transmit with interrupts off (netconsole/netpoll model) | `src/kernel/drivers/net.c` (`netif_emergency_transmit`) |
| Core pass from the 250 ms watch; worker kick after the hand-off queue drains | `src/kernel/net/lwip/stack.c`, `src/kernel/net/lwip_handoff.c` |
| Configuration: QEMU fw_cfg item, BOOT.CFG token, `C:\SYSTEM\SETTINGS\netlog.cfg` | `src/kernel/net/settings.c` |
| SYSTEM log appends streamed (machine scope only) | `src/kernel/fs/sysvc.c` |
| Final records before the storage flush and the device quiesce | `src/kernel/core/power.c` |
| Collector (one file per boot, append-only, background service) | `scripts/netlog_recv.py` |
| Loader accepts `netlog=` + 1..21 printable characters (it refused every unknown token: a fatal `SELECT_ERROR`) | `src/boot/ciukldr/menu.inc`, `scripts/test/loader_model.py` |

No ABI record, syscall or devctl number was added (no `abi_layout` rows).

## Host evidence

| Test | Covers | On the old code |
| --- | --- | --- |
| `tests/host/netlog_test.c` (in `scripts/test/host_kernel_tests.sh`) | queue model (60,000 random operations: newest suffix retained in order, `captured = consumed + dropped + queued`), early-to-enabled move preserving order, OFF empties and stops capture, line splitting and 1024-octet continuation, kinds and app names, identity/boot-counter sniffing, settings/BOOT.CFG grammar, exact RFC 5424 output (timestamp, NILVALUE, PRI, meta, control bytes, 1472-octet bound, sequence wrap), frame checksums, panic flush (newest 64 + panic record, no route, busy device) | does not build (no netlog) |
| `tests/host/bootlog_test.c` `netlog_feed` | every boot-log record reaches netlog with its class, including budget-suppressed statistics, a disabled (failed) disk sink and a 1500-byte bulk record | **fails**: `FAIL bootlog 124: netlog_calls == 3 ...` (checked against `HEAD:src/kernel/core/bootlog.c`) |
| `tests/host/lwip/run.py` (`--case fx-ota-netlog`, also run by the default invocation) | real pinned lwIP 2.2.1 and the synthetic Ethernet server: no send without interface; ARP query first, then hello (identity, base, boots, boot id) + two `prevboot` lines + the four records logged before DHCP, in sequence; route published for the panic path; a full hand-off queue keeps 40 records queued with no error or drop; the worker kick drains them in order; the 250 ms watch sends; the shutdown flush empties the queue and leaves the statistics record; an off-link collector is refused | case absent |
| `tests/host/test_netlog_recv.py` | the kernel formatter's own datagrams parsed (`netlog_test --emit`), SD escaping, one file per boot keyed by base SHA/identity/boot counter, gap note, a second boot in a new file without touching the first, collector restart appends to the same boot after the statistics record names it, unknown identity after the wait uses `--image-sha`, 30 boots in a row = 30 files, a real UDP socket run | script absent |
| `tests/host/test_boot_modes.py` (assembled loader vs model) | `netlog=` tokens accepted and copied to the kernel's options, 22 characters, tab, empty value and `xnetlog=` refused; loader budget 599 bytes free | **fails** on the old loader (model/assembly mismatch, token refused) |
| `tests/host/lwip/run.py --kernel` | production i686 flags (`-Werror`, 4 KiB frames), relocatable link; network ceiling 3,493,888 < 4,194,304 bytes | n/a |

Image growth: `netlog.o` text 15,171 bytes, BSS 39,312 bytes; the sender
4,542 + 2,640 bytes in the network section. The img32 kernel left
2,363,392 bytes of boot-map headroom for the 2,097,152 required.

## Still to verify (lead: QEMU, then the T23)

QEMU, user-mode network without `restrict=on`:

```bash
python3 scripts/netlog_recv.py --port 5514 --image-sha <sha256 of build/f0/ciukios.img> &
QEMU_NETWORK_MODE=user \
QEMU_EXTRA_ARGS="-fw_cfg name=opt/it.alcybercloud.ciukios/netlog,string=netlog=10.0.2.2" \
    scripts/qemu_run_full.sh
```

Boot log / serial records: `[netlog] config source=qemu reason=token
state=on collector=10.0.2.2 port=5514 queue=262144 records=<n> dropped=0`,
then `[net] dhcp state=bound`, `[netlog] start collector=10.0.2.2 port=5514
boot_id=<16 hex> replay=<n> dropped=0`, and a `[netlog] sent=` record
within a minute. Collector: `netlog-recv: boot <boot_id> from 127.0.0.1
...`, and its file begins with the hello, `[prevboot]` lines, then the
first kernel lines of the boot (`[serial] loader_uart`, `Ciuki VMM ...
build`) in order with no `# netlog-recv gap`. Restart from the desktop:
`[netlog] sent=` as one of the last lines before `[power] stage=reset`,
and the next boot in a new file. A deliberate panic (probe `panic`) with
netlog on: the PANIC record arrives (`panic` MSGID, `<0>1`) before the
fatal screen; after the restart it also appears as a `[prevboot]` line.

T23 (e100, LAN with the development PC on the same subnet): add
`netlog=<PC address>` (or `netlog=broadcast`) to the hardware `BOOT.CFG`;
the same records with `source=boot`; `[netlog] sent=` counters rising with
`dropped=0` during an hour of trial; `errors=0`. Compare one boot's
collector file with `BOOT.LOG` of the same boot (same lines, nothing
missing before `[net] dhcp state=bound`). The panic path's polled
transmit has run only against the host model so far: confirm it first on
QEMU (default NIC, then `e100`/eepro100) and then on the T23's e100.

## Review fixes (2026-11-09, on d26633345)

| Finding | Fix | Regression (fails on d26633345) |
| --- | --- | --- |
| M6: `C:\SYSTEM\LOGS` (POLICY_SECRET) lines streamed, also by broadcast | broadcast accepted only with `NETLOG_CF_QEMU` (SMBIOS QEMU), refused on hardware (`reason=broadcast_hardware`); SYSTEM log lines only with `NETLOG_CF_SYSTEM_LOGS`, set for a unicast collector from `BOOT.CFG` or `netlog.cfg` (not the QEMU item, never broadcast) | `netlog_test` `exposure` (old `netlog_configure` returns nothing and accepts every broadcast) |
| L4: LAN check was netmask-only | collector must be RFC 1918 or link-local in the parsers, `netlog_configure()` and the sender, besides on-link | `netlog_test` `exposure` (old parser accepts `collector=8.8.8.8`, `netlog=203.0.113.5`); the lwIP case now runs on 10.0.2.0/24 and refuses an off-link 192.168.5.7 |
| L5: flush before the storage flush; restarts without flush | `power.c` flushes after the storage flush and before the quiesce (orderly and forced, 1 s); `netlog_flush` works with interrupts off (polled path), a weak default in `core/reboot.c`, called by the fatal-screen restart; the update lane calls it before `kernel_reboot()` | `power_runtime_test` `test_netlog_order` (`Assertion ... !strcmp(netlog_order, "S")` fails on the old power.c); lwIP case "restart with interrupts off" through `netif_emergency_transmit` |
| L6: kernel size | measured in the design (N4): about 22 KiB code + 45 KiB BSS; img32 boot-map spare 266,240 → about 196 KiB; installed kernel 6.19 MB of the 12.58 MB cap | n/a |
