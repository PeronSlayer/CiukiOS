# fx-pppqual — independent PPP / PPTP / Direct Cable Connection peer qualification

Round 2 (2026-11-25, section "Round 2" at the end) supersedes the round 1
counts: **59 witnesses, 51 PASS, 8 GAP (recorded limits), 0 FAIL**.

Round 1 recorded 2026-11-24 (`date -Is` of the qualification run: 2026-11-24T23:34:33+01:00 to
2026-11-24T23:39:33+01:00). Inventory row NW-11. Host evidence only: no QEMU, no image build, no
hardware. Directive `docs/directives/fx-pppqual.md`; worktree base
`513a8af15`. The implementer report with exact commands and exit codes is
`build/codex/fx-pppqual-report.md` (ignored build output; a copy is
`build/codex/pppqual-report.md`).

## What was qualified

The production CiukiOS code — the Dial-Up provider `src/kernel/net/lwip/dialup.c`
(serial slot: Dial-Up Networking client, Dial-Up Server, Direct Cable
Connection host and guest) and the Microsoft VPN Adapter `src/kernel/net/lwip/pptp.c`,
on the pinned lwIP 2.2.1 PPP engine with the CiukiOS patches — against peers
that share no code with it:

- **pppd and chat 2.5.4** (ppp-project), the host distribution's package
  (`ppp 2.5.4-1.1`, unmodified binaries): access server for the DUN client,
  caller for the Dial-Up Server, guest and host for DCC; chat plays the modem
  and the DCC `CLIENT`/`CLIENTSERVER` exchange.
- **pppd 2.5.4 + upstream commit `9117cd9561`** (built from the v2.5.4 tag and
  the upstream patch) for the MS-CHAP v1 + MPPE witness only: the host's 2.5.4
  has an MPPE key defect with MS-CHAP v1 (below).
- **pptpd 1.5.0** (poptop), built from the release tarball: PPTP control
  connection and GRE, with the host pppd behind it.
- **the Linux TCP/IP stack** of the namespace as the data peer (TCP echo,
  ICMP echo, routing to a host beyond the server).

## Isolation and the user-space kernel half

- One unprivileged user + mount + network namespace (`unshare --map-root-user
  -nm --propagation private`). Inside it: a private tmpfs on `/run` (so
  `/dev/log` reaches a local syslog sink in the test, never the host
  journal) and on `/root`, a private `/etc/ppp` (options and secrets of the
  test), TUN interfaces, loopback. The host's network services, `/etc/ppp`
  and journal are not touched. The test skips without pppd, chat, unshare,
  ip, ping or the namespace.
- The serial line is a pty: the CiukiOS endpoint holds the master as its COM
  port (`com_transfer`), pppd opens the slave. Between Dial-Up Server calls the
  harness plays a modem on hook (`IdleModem`: `OK` to the server's
  re-initialisation); when the server drops DTR the harness ends the caller's
  pppd as a carrier loss would.
- `/dev/ppp` is root-only (0600) on the host and a user namespace cannot open
  it, so pppd's kernel half is provided by `tests/host/lwip/pppqual_kernel.c`,
  preloaded into the unmodified pppd: the `/dev/ppp` channel/unit ioctls of
  `linux/ppp-ioctl.h`, the N_PPP async HDLC framing (RFC 1662: FCS-16, ACCM,
  ACFC/PFC, LCP codes 1–7 with the default ACCM), the pppN interface as a TUN
  device with `NPMODE_PASS` gating, and the MPPE data path with the
  rekeying of Linux `ppp_mppe.c` (RC4 and SHA-1 from OpenSSL, CCP
  Configure-Ack peek in `write()` as `ppp_generic` does). Every protocol
  decision (LCP, PAP, CHAP, MS-CHAP, MS-CHAPv2, CCP, MPPE key derivation,
  IPCP) is pppd's own code; the file is transport only. Deflate and
  BSD-Compress are allocatable as on a Linux host, so pppd offers them and
  CiukiOS must reject them. Round 1: RFC 1144 VJ was not provided (pppd ran
  `novj`); round 2 adds it (see "Round 2").

## Primary sources

Windows 98 behaviour (Windows 98 Resource Kit, read-only extraction at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`, chapter 19 "Remote
Networking and Mobile Computing"):

- `wrkc19_2.htm`: PPP is the default connection protocol; software
  compression "enabled by default", used when the other computer also
  supports it; data encryption "can be required by either the server or the
  client" and its key "is generated at connection time using Microsoft
  Challenge Handshake Authentication (MS-CHAP)".
- `wrkc19_5.htm`, Server Types: "Require encrypted password. If this option
  is selected, the client will use only ... CHAP and MS-CHAP"; otherwise "the
  client can also perform PAP if the server requests it". "Require data
  encryption ... the client will refuse to connect with any server that does
  not use data encryption." "Record a log file" = PPP log.
- `wrkc19_6.htm`, Dial-Up Server: one caller at a time, "any other client
  running PPP"; share-level password ("Change Password"); "Require encrypted
  password requires the client to send an encrypted as opposed to a text
  password"; "Disconnect User"; software compression supported.
- `wrkc19_8.htm`, PPTP: PPP encapsulated in a modified GRE (RFC 1701/1702),
  TCP port 1723 and IP protocol 47; CHAP, MS-CHAP and PAP; the encryption key
  is generated only with MS-CHAP (40-bit, 128-bit with the US pack, "based on
  the password and a unique MS-CHAP challenge").
- `wrkc19_9.htm`: a PPP or VPN connection becomes the default gateway.
- `wrkc19_10.htm`, Direct Cable Connection: guest and host over a null-modem
  serial (or parallel/infrared) cable; optional host password ("all users
  connecting from the guest computer will be prompted for it"); DCC and
  Dial-Up Networking share the same PPP network interface (Pppmac.vxd).

Protocol specifications (rfc-editor.org):

- [RFC 1661](https://www.rfc-editor.org/rfc/rfc1661) PPP/LCP: option
  negotiation, Terminate-Request/Ack (5.5, 5.6), Protocol-Reject (5.7),
  Echo-Request/Reply (5.8).
- [RFC 1662](https://www.rfc-editor.org/rfc/rfc1662) HDLC-like framing:
  flag 0x7E, control escape 0x7D, FCS-16 (C.2), ACCM, and LCP
  Configure/Terminate/Code-Reject frames sent with the default ACCM and
  without address/control-field compression (7.1, 6).
- [RFC 1332](https://www.rfc-editor.org/rfc/rfc1332) IPCP (IP-Address
  option, Nak with the address to use); [RFC 1877](https://www.rfc-editor.org/rfc/rfc1877)
  Microsoft DNS server options 129/131.
- [RFC 1334](https://www.rfc-editor.org/rfc/rfc1334) PAP;
  [RFC 1994](https://www.rfc-editor.org/rfc/rfc1994) CHAP-MD5;
  [RFC 2433](https://www.rfc-editor.org/rfc/rfc2433) MS-CHAP v1;
  [RFC 2759](https://www.rfc-editor.org/rfc/rfc2759) MS-CHAPv2 (E=691
  authentication failure, authenticator response).
- [RFC 1962](https://www.rfc-editor.org/rfc/rfc1962) CCP;
  [RFC 3078](https://www.rfc-editor.org/rfc/rfc3078) MPPE (CCP option 18:
  H = stateless, S = 128-bit, L = 40-bit, coherency count, FLUSHED bit,
  rekeying every packet in stateless mode, every 256 in stateful mode);
  [RFC 3079](https://www.rfc-editor.org/rfc/rfc3079) MPPE keys from MS-CHAP
  v1 and v2; [RFC 2118](https://www.rfc-editor.org/rfc/rfc2118) MPPC.
- [RFC 2637](https://www.rfc-editor.org/rfc/rfc2637) PPTP: control
  connection (SCCRQ/SCCRP, OCRQ/OCRP, CCRQ/CDN, StopCCRQ/StopCCRP), enhanced
  GRE (4.1), sequence/acknowledgment.
- [RFC 1144](https://www.rfc-editor.org/rfc/rfc1144) VJ header compression
  (round 1: recorded limit; round 2: qualified, see below).

Peer implementations (independent of CiukiOS's lwIP code base):

- pppd/chat 2.5.4, ppp-project, host package `ppp 2.5.4-1.1` (CachyOS).
  Source read for the kernel interface: tag `v2.5.4` of
  https://github.com/ppp-project/ppp (`pppd/sys-linux.c`: `ppp_check_kernel_support`,
  `tty_establish_ppp`, `ppp_generic_establish`, `make_ppp_unit`, `output`,
  `read_packet`, `ccp_test`; `pppd/ccp.c` MPPE key hand-over), downloaded to
  `build/downloads/pppqual/ppp-2.5.4`.
- Linux `drivers/net/ppp/ppp_async.c`, `ppp_generic.c`, `ppp_mppe.c` and
  `include/uapi/linux/ppp-ioctl.h` (torvalds/linux v6.12, ppp_mppe.c v6.6),
  downloaded to `build/downloads/pppqual/linux/`: the behaviour the
  user-space kernel half reproduces.
- pptpd 1.5.0 (poptop), release tarball
  `pptpd-1.5.0.tar.gz` from sourceforge.net/projects/poptop, SHA-256
  `6a724284b1ce00ea23f7d7608d081843a10c8a8d87d951cb2ea86e70aa1b4e77`,
  built by the test into a private prefix; it runs pppd on a pty and carries
  PPP in GRE itself (`pptpgre.c`, `ppphdlc.c`).
- Linux kernel TCP/IP and ICMP (the namespace's own stack) as the data peer.
- Linux recipes for Windows Direct Cable Connection: the guest sends
  `CLIENT`, the host answers `CLIENTSERVER` (Serial-Laplink HOWTO; already
  cited by `dialup.c`), expressed as chat scripts.

## Results (round 1)

51 witnesses: **42 PASS, 9 GAP (recorded limits), 0 FAIL**, row NW-11.
Numbering of this round; the round 2 table below renumbers the full set.


### Dial-Up Networking client

| # | Witness | Result |
| --- | --- | --- |
| 1 | DUN client, PAP: Hayes dial answered (ATE0V1, ATDT, CONNECT), LCP/PAP/IPCP with address and DNS (RFC 1661/1334/1332/1877), TCP both ways and ICMP, Disconnect = LCP Terminate | PASS |
| 2 | DUN client, Use default gateway on remote network (Resource Kit ch. 19, wrkc19_9): a host beyond the server is reached through the PPP link | PASS |
| 3 | DUN client without the default-gateway option: only the link peer is routed (no route to a host beyond it) | PASS |
| 4 | DUN client, Require encrypted password: CHAP-MD5 (RFC 1994), data both ways | PASS |
| 5 | DUN client, Require encrypted password: MS-CHAP v1 (RFC 2433), data both ways | PASS |
| 6 | DUN client, Require encrypted password: MS-CHAPv2 (RFC 2759), data both ways | PASS |
| 7 | DUN client, Require data encryption: MS-CHAPv2 + MPPE 128-bit stateless (RFC 3078/3079), encrypted data both ways | PASS |
| 8 | DUN client, Require data encryption: MS-CHAPv2 + MPPE 40-bit stateless | PASS |
| 9 | DUN client, Require data encryption with MS-CHAP v1 keys (RFC 3079 section 2): MPPE 128-bit; peer pppd 2.5.4 + upstream fix 9117cd9561 | PASS |
| 10 | Host pppd 2.5.4 defect: with MS-CHAP v1 its MPPE receive key is zero (mppe_set_keys clears the shared buffer), so no MS-CHAPv1 + MPPE peer can be decrypted by it; fixed upstream in 9117cd9561 (#650, 2026-10-24), not in a release | GAP |
| 11 | DUN client, Require data encryption, server that also allows MPPE stateful mode (pppd mppe-stateful): CiukiOS requests stateless (H bit), both settle stateless, data both ways | PASS |
| 12 | DUN client, Enable software compression (MPPC offered) to a server without MPPC: CCP settles without compression, data both ways | PASS |
| 13 | DUN client, software compression + Require data encryption to an MPPE server without MPPC: MPPE only | PASS |
| 14 | DUN client answers LCP Echo-Requests (RFC 1661 5.8): pppd lcp-echo-interval 1 keeps the link for 6 s | PASS |
| 15 | DUN client, Require encrypted password refuses a PAP-only server (Resource Kit ch. 19: only CHAP/MS-CHAP) | PASS |
| 16 | DUN client, Require data encryption refuses a server without MPPE (no unencrypted data) | PASS |
| 17 | DUN client, wrong password with PAP: authentication failure reported | PASS |
| 18 | DUN client, wrong password with MS-CHAPv2 (E=691): authentication failure reported | PASS |
| 19 | DUN client, the server ends the call: link down reported, address and DNS released | PASS |

### Dial-Up Server

| # | Witness | Result |
| --- | --- | --- |
| 20 | Dial-Up Server: Allow caller access starts monitoring (DIALING, no address) | PASS |
| 21 | Dial-Up Server, PAP caller (pppd): modem init ATE0V1/ATS0=0, RING, ATA, CONNECT; share-level password, any caller name, 169.254.55.1/.2, TCP both ways and ICMP | PASS |
| 22 | Dial-Up Server, caller hang-up (LCP Terminate-Request): the server hangs up (DTR drop), re-initialises the modem and monitors again | PASS |
| 23 | Dial-Up Server, second call answered on the same line: CHAP-MD5 caller (RFC 1994), data both ways | PASS |
| 24 | Dial-Up Server, Disconnect User: the caller gets LCP Terminate-Request, the server hangs up and keeps monitoring | PASS |
| 25 | Dial-Up Server, MS-CHAP v1 (RFC 2433) caller, data both ways | PASS |
| 26 | Dial-Up Server, MS-CHAPv2 (RFC 2759) caller, data both ways | PASS |
| 27 | Dial-Up Server, wrong password (MS-CHAPv2 caller): refused with CHAP Failure, the server hangs up and keeps monitoring | PASS |
| 28 | Dial-Up Server, No caller access: the server stops normally (OFFLINE, no error) | PASS |
| 29 | Dial-Up Server, Require encrypted password: a PAP-only caller is refused, monitoring continues | PASS |
| 30 | Dial-Up Server, Require encrypted password: an encrypted-password caller connects, data | PASS |
| 31 | Dial-Up Server, software compression offered to a caller without MPPC: plain data both ways | PASS |

### Direct Cable Connection

| # | Witness | Result |
| --- | --- | --- |
| 32 | DCC host (no password) with a Linux pppd guest: CLIENT/CLIENTSERVER, PPP server assigns 169.254.55.2, no DNS change, TCP both ways and ICMP, guest hang-up | PASS |
| 33 | DCC host with a password: MS-CHAPv2 guest (any user name) connects, data | PASS |
| 34 | DCC host with a password: CHAP-MD5 guest connects, data | PASS |
| 35 | DCC host with a password never accepts plaintext: PAP-only guest refused | PASS |
| 36 | DCC host with a password: wrong guest password refused | PASS |
| 37 | DCC guest with a Linux pppd host: CLIENT/CLIENTSERVER, address 169.254.55.2 from the host, no DNS change, TCP both ways and ICMP, Disconnect | PASS |
| 38 | DCC guest to a host requiring MS-CHAPv2 (user guest), data | PASS |
| 39 | DCC guest, wrong host password: authentication failure reported | PASS |

### Microsoft VPN Adapter (PPTP)

| # | Witness | Result |
| --- | --- | --- |
| 40 | PPTP (Microsoft VPN Adapter) to pptpd 1.5.0 + pppd: TCP 1723 control, call, enhanced GRE, MS-CHAPv2 + MPPE 128 (Require data encryption), tunnel address and DNS, TCP both ways and ICMP, Disconnect clears the call and the control connection | PASS |
| 41 | PPTP without data encryption: CHAP-MD5, data through the tunnel | PASS |
| 42 | PPTP with software compression offered to an MPPE server without MPPC: MPPE only | PASS |
| 43 | PPTP, wrong password: authentication failure reported, tunnel torn down | PASS |

Each witness's evidence (endpoint lines, pppd/chat log, kernel-half counters,
pptpd syslog) is in `build/host/pppqual/results.json`. "Data both ways" means:
CiukiOS TCP 20 000 bytes to the peer's Linux echo service and back, Linux ICMP
echo (3) to the CiukiOS address, Linux TCP 30 000 bytes to the CiukiOS echo
service (port 7) and back, all through the PPP link. The MPPE witnesses also
require the kernel half to have started its compressor and decompressor in
the negotiated mode, to have exchanged encrypted frames (protocol 0x00FD) in
both directions with no plain IP frame sent and no decryption error, and pppd
to log "MPPE <bits>-bit stateless compression enabled".

The existing host regressions of the same code (`dialup_run.py`,
`dunserver_run.py`, `dcc_run.py`, `pptp_run.py`, `mppc_run.py`) were run
again on this base and pass.

## Harness corrections during the round (not CiukiOS defects)

Diagnostic runs failed for reasons in the harness, each fixed there:

- CiukiOS wrote the modem command before chat owned the tty; pppd flushes
  the line when it configures it. Every scenario now waits until chat logs
  its first `expect`/`send` (a modem that is on before the call).
- The endpoint parsed numbers with `atoi`, which lwIP's `arch/cc.h` maps to
  its octet parser (`ciuki_lwip_atoi`, values above 255 return 0): waits
  ended at once. The endpoint uses `strtoul`.
- The kernel half peeked pppd's outgoing CCP Configure-Ack asynchronously,
  after pppd had already set `SC_CCP_UP`, so the MPPE compressor never
  started (CiukiOS's `drop_ip` grew, no `tx_mppe`). Linux peeks inside
  `write()` (`ppp_write` → `ppp_xmit_process` → `ppp_ccp_peek`); the preload
  now interposes `write` for the unit descriptor.
- The Dial-Up Server's re-initialisation after a call was consumed by the
  previous caller's pppd or was never answered. The harness now treats the
  server's DTR drop as the modem's hang-up (the caller loses its line) and
  plays a modem on hook between calls; it clears the TIOCEXCL a killed pppd
  leaves on the pty.
- pptpd logs control messages only with `debug`; pppd's `~/.ppprc` warning on
  its tty reached pptpd as a bad frame until `/root` became a private tmpfs.

## Defects

- **CiukiOS: none found.** No production file changed in this round.
- **Peer (host pppd 2.5.4):** with MS-CHAP v1, `mppe_set_chapv1()` passes one
  buffer as send and receive key to `mppe_set_keys()`, which zeroes the send
  copy before copying the receive key: pppd's MPPE receive key is all zeros
  (the user-space kernel half logged `MPPE receive master key 000…0`), so it
  cannot decrypt any MS-CHAPv1 + MPPE peer. Fixed upstream on 2026-10-24
  (ppp-project `9117cd9561`, issue #650), not in a release. The MS-CHAPv1 +
  MPPE witness uses 2.5.4 with that commit; with it CiukiOS's RFC 3079
  section 2 keys interoperate in both directions.

## Observations for the lead (round 1, no change made; round 2 decisions below)

- When CiukiOS ends a link that runs MPPE, lwIP's `ccp_down` re-enters
  `lcp_close` while LCP is still Opened, so the peer receives
  `Terminate-Request "MPPE disabled"` (sometimes twice, new identifier)
  instead of `"User request"`. pppd has the same code path (`ccp.c`
  `ccp_down`); RFC 1661 leaves the data field uninterpreted and every peer
  acknowledged, and the CiukiOS status is a normal disconnect (no error).
- After the caller's Terminate-Request the Dial-Up Server keeps reporting
  CONNECTED until lwIP's LCP Stopping timer ends (FSM_DEFTIMEOUT 6 s, the RFC
  1661 Restart timer, RFC default 3 s), then hangs up and monitors again. The
  link itself is down at once (netif link down).
- The Dial-Up Server's CHAP/MS-CHAP challenges carry the authenticator name
  `lwIP` (lwIP default), not the computer name.

## Recorded limits (round 1)

- **GAP — Physical modem: the Hayes dialogue was answered by chat on a pty, not by a modem on a telephone line.** chat(8) plays the modem; no modem/telephone line on this host
- **GAP — Original Windows 98 / Windows NT RAS peers (Dial-Up Server, DUN client, DCC host/guest, PPTP server).** no original Windows peer available to the harness
- **GAP — MPPC (RFC 2118) against an independent implementation.** pppd 2.5.4 and the Linux kernel have no MPPC; only the declined offer is witnessed here (the RFC 2118 codec has its own independent check in fx-gap61)
- **GAP — MPPE stateful mode (RFC 3078 section 7.1, rekey every 256 packets, Reset-Request on loss) against an independent peer.** pppd always requests stateless mode and CiukiOS requests stateless too; no peer here asks for stateful mode, which Windows 9x/NT RAS peers used before the H bit
- **GAP — Van Jacobson TCP/IP header compression (RFC 1144) data path.** the user-space kernel half has no slhc; pppd runs with novj (VJ is offered by CiukiOS and rejected)
- **GAP — PPTP Stop-Control-Connection exchange (RFC 2637 2.3/2.4) and the 60 s idle Echo-Request.** pptpd 1.5.0 ends the control connection itself after the Call-Disconnect-Notify (one call per connection), so the StopCCRQ/StopCCRP path is not exercised by this peer; the runs are shorter than the 60 s echo interval (both are covered by the RFC 2637 stub of fx-net-scope)
- **GAP — Null-modem cable timing, RS-232 control lines and real UART speeds.** pty without baud rate or modem-control lines
- **GAP — DCC naming and View Host (RFC 1002 node status, SMB) against a Windows host.** not in this harness

## Reproduce

```bash
nice -n 19 python3 -B tests/host/lwip/test_pppqual.py
```

Inputs (ignored, not committed): `build/downloads/pppqual/pptpd-1.5.0.tar.gz`
(SHA-256 `6a724284b1ce00ea23f7d7608d081843a10c8a8d87d951cb2ea86e70aa1b4e77`,
from sourceforge.net/projects/poptop), `build/downloads/pppqual/ppp-2.5.4`
(git checkout of tag v2.5.4, commit `28a7472`) and
`build/downloads/pppqual/ppp-9117cd9561.patch` (SHA-256
`e06eb4e7e03cfa00e8abc0212e47324da03e5fc7b78bc67621451016db8cc831`,
github.com/ppp-project/ppp/commit/9117cd9561.patch). Without the tarball the
PPTP witnesses become a GAP; without the checkout/patch the MS-CHAPv1 + MPPE
witness does. `PPPQUAL_ONLY=dun,srv,dcc,pptp,limits` narrows a diagnostic run.
Output: `build/host/pppqual/results.json` and `build/host/pppqual/last-run-logs/`
(pppd, chat, pptpd syslog, kernel-half and endpoint logs per witness).

## Round 2 (2026-11-25)

Lead decisions of 2026-11-24 23:48 (directive "Round 2"): 1 the Terminate
reason stays as it is (no Windows evidence); 2 the Dial-Up Server status
follows the PPP phase, `FSM_DEFTIMEOUT` unchanged; 3 the Dial-Up Server and
the DCC host challenge with the computer name; 4 VJ (RFC 1144) is in scope:
an RFC 1144 codec in the harness's user-space channel half and VJ variants of
the client and server witnesses; 5 nothing reported upstream.

### Research

- [RFC 1994](https://www.rfc-editor.org/rfc/rfc1994) 4.1: the Challenge's
  Name field is "the identification of the system transmitting the packet";
  RFC 2433 and RFC 2759 keep the CHAP Challenge format for MS-CHAP v1/v2
  (MS-CHAPv2 hashes the peer's user name, not the authenticator's name, so
  the change is informational for authentication). lwIP 2.2.1 `auth.c`
  `link_established` passes `PPP_OUR_NAME` (default `"lwIP"`,
  `ppp_opts.h`) to `chap_auth_peer`.
- Windows 98 Resource Kit ch. 19 (`wrkc19_6.htm`): the Dial-Up Server
  serves one caller at a time, "Disconnect User" ends the current caller;
  the Resource Kit gives no status wording for the hang-up interval, so the
  lead's decision 2 is the reference.
- [RFC 1661](https://www.rfc-editor.org/rfc/rfc1661) 3.2 / 4: after a
  received Terminate-Request the link leaves the Network phase (lwIP
  `fsm_rtermreq` → Stopping, `lcp_down` → `link_down` → phase Establish)
  and the Restart timer runs before the link is terminated.
- [RFC 1144](https://www.rfc-editor.org/rfc/rfc1144) 3.2.1–3.2.4 (packet
  format, change mask C/I/P/S/A/W/U, SPECIAL_I and SPECIAL_D, connection
  number in the IP protocol field of an uncompressed packet), 4.2 (error
  recovery: toss until a C bit or an uncompressed packet) and appendix A
  (`sl_compress_tcp`, `sl_uncompress_tcp`, `ENCODEZ`);
  [RFC 1332](https://www.rfc-editor.org/rfc/rfc1332) 3.2
  (IP-Compression-Protocol option, 0x002d, Max-Slot-Id, Comp-Slot-Id).
- Linux v6.12 `drivers/net/slip/slhc.c` (downloaded to
  `build/downloads/pppqual/linux/slhc.c`, SHA-256
  `b392c2c838fa2b9f22c7c82289e3ae44c3697df8094f7ef78c70afa3519ec7f9`) and
  `ppp_generic.c` (round 1 copy): `PPPIOCSMAXCID` (low 16 bits transmit
  slots − 1, high 16 bits receive slots − 1, default 16), VJ before the
  compressor in `ppp_send_frame` (SC_COMP_TCP, SC_NO_TCP_CCID), VJ after the
  decompressor in `ppp_receive_nonmp_frame` (SC_REJ_COMP_TCP), `slhc_toss`
  on a receive error. The harness codec was compared with `slhc_init`,
  `slhc_compress`, `slhc_uncompress`, `slhc_remember` and `slhc_toss` and
  matches them (encode = ENCODEZ for every delta; SYN/FIN/RST/non-ACK and
  fragments as plain IP; constant-field and option checks; the "case 0"
  retransmission rule; `xmit_current`; IP checksum check of an uncompressed
  header; toss at start).
- pppd 2.5.4 `sys-linux.c` `sifvjcomp`: `PPPIOCSMAXCID` with the peer's
  Max-Slot-Id, then SC_COMP_TCP and SC_NO_TCP_CCID from the negotiated
  options; without `novj` pppd requests and accepts VJ (`ipcp.c` defaults:
  `neg_vj`, `maxslotindex` 15, `cflag` 1).

### Changes

Production (kernel, app, ABI comment):

- `src/kernel/net/lwip/lwipopts.h`, `arch/cc.h`: `PPP_OUR_NAME` is
  `ciuki_ppp_our_name(pcb)` (weak hook, `"lwIP"` when absent) — no lwIP
  source patch; the shared `build/external/lwip-2.2.1` is untouched.
- `src/kernel/net/lwip/dialup.c`: for the server roles (`CIUKI_DUN_ANSWER`,
  `CIUKI_DUN_CABLE_HOST`) the record's `user` field is the computer name
  (0–15 characters 0x21–0x7e, `EINVAL` otherwise; empty → `CIUKIOS`, the
  Sharing default) and becomes the Challenge Name. The Dial-Up Server sets a
  PPP phase callback: when a connected call leaves the Running phase (the
  caller's Terminate-Request, Disconnect User's close) the status becomes
  DIALING (monitoring) with address, peer and DNS cleared and the sockets
  told the address is gone; LCP still finishes its Stopping/Closing timer
  (`FSM_DEFTIMEOUT` 6 s unchanged) before the hang-up. The 45 s negotiation
  deadline no longer applies once a call reached CONNECTED (otherwise a long
  call shown as monitoring would end LCP early).
- `apps/accessories/dcc_main.c` (Direct Cable Connection and Dial-Up Server
  windows): on CONNECT of a server role with an empty user field the window
  fills in the computer name read (read-only) from the sharing record
  (`NS_CONFIG`, as the window's `sharing()` already reads it), `CIUKIOS`
  when there is none.
- `src/kernel/include/ciuki/abi.h`: comment on `CIUKI_DUN_ANSWER` documents
  the server roles' `user` field and the monitoring status; no new record,
  constant, syscall or message number; `docs/developer-api.md` regenerated.

Harness (`tests/host/lwip/`):

- `pppqual_vj.h` (new): the RFC 1144 compressor/decompressor given to the
  peer pppd; `pppqual_vj_test.c` (new): its unit test (31 419 checks: every
  encoding, SPECIAL_I/D, 16-bit and zero deltas, push, urgent, the
  retransmission rule, plain-IP cases, option changes, 24 connections over 16
  slots with connection-number compression on and off, toss and resync,
  malformed frames).
- `pppqual_kernel.c`: `PPPIOCSMAXCID` allocates the VJ state; transmit
  compresses before MPPE while SC_COMP_TCP is set; receive decompresses after
  MPPE; a bad FCS or an MPPE error tosses; counters `rx_vjc`, `rx_vju`,
  `tx_vjc`, `tx_vju`, `vj_err`, `vj_tossed`.
- `pppqual_test.c`: `stats` command (lwIP IP/TCP checksum errors and drops,
  TCP retransmissions).
- `test_pppqual.py`: VJ variants (pppd without `novj`), computer names in
  the server connects, the new witnesses below, witness details keep head
  and tail. `pppqual_build.py` builds the codec test and rebuilds the lwIP
  objects when the port headers change.
- `dunserver_test.c` (existing regression): name validation (16 characters,
  a blank, a control character refused; the name is returned in the
  record), monitoring observed before the hang-up after the caller's
  Terminate-Request (`dtr_drops` still 0), Disconnect User waits for the
  hang-up before checking the drop count.

### Round 2 witnesses (new or changed)

| Witness | Result | Evidence |
| --- | --- | --- |
| Harness self-check: RFC 1144 codec of the peer side | PASS | 31 419 checks; random traffic 4797/1203 (CID off) and 4771/1229 (CID on) compressed/uncompressed |
| DUN client, VJ (PAP) with pppd | PASS | IPCP `<compress VJ 0f 01>` acked both ways; peer rx 44 compressed + 2 uncompressed, tx 45 + 2; 0 VJ errors; Linux `InCsumErrors` 0, `InHdrErrors` 0; CiukiOS `tcp_chkerr` 0, `ip_chkerr` 0, 0 retransmissions |
| DUN client, VJ inside MPPE 128 | PASS | as above, all VJ frames inside MPPE (no clear IP sent), pppd "MPPE 128-bit stateless compression enabled" |
| Dial-Up Server: a computer name of 16 characters refused | PASS | `ERR connect -22`, state OFFLINE |
| Dial-Up Server, caller hang-up: monitoring at once, hang-up after LCP Stopping | PASS | DIALING with no address 0.02 s after the Terminate-Request (`dtr_drops` 0); DTR drop 6.0 s after it; modem re-initialised (`ATE0V1`, `ATS0=0`) |
| Dial-Up Server, Disconnect User | PASS | first status after the command already DIALING, no address, before the hang-up |
| Dial-Up Server challenges with the computer name | PASS | CHAP-MD5, MS-CHAP, MS-CHAPv2 callers: `name = "CIUKI-DUN"` ×3 |
| Dial-Up Server, VJ with an MS-CHAPv2 pppd caller | PASS | 44/2 received, 45/2 sent, 0 errors, no checksum error either side |
| DCC host challenges with the computer name | PASS | MS-CHAPv2 guest: `name = "CIUKIHOST"` |
| DCC host challenges with the default name | PASS | CHAP-MD5 guest, empty name field: `name = "CIUKIOS"` |
| PPTP, VJ inside MPPE 128 (pptpd 1.5.0 + pppd) | PASS | 52/2 received, 55/2 sent, 0 errors, no checksum error; CiukiOS `ip_drop` 1 (not a checksum error), call clear seen by pptpd |

The RFC 1144 codec of the harness follows appendix A and Linux
`slhc_uncompress` in one respect that the unit test documents: URG is cleared
only by a frame that takes the default (non-special) branch, so a
SPECIAL_D/SPECIAL_I frame right after an urgent segment would keep URG at
the receiver. No witness depends on it.

### Full set, final run

Run 2026-11-25T00:12:05+01:00 to 00:17:29+01:00, `nice -n 19 python3 -B
tests/host/lwip/test_pppqual.py`, exit 0: **59 witnesses, 51 PASS, 8 GAP,
0 FAIL**, row NW-11 (the harness self-check is counted among the PASS).

| # | Witness | Result |
| --- | --- | --- |
| 1 | Harness self-check: the RFC 1144 codec given to the peer pppd (pppqual_vj.h, from RFC 1144 appendix A and Linux slhc) round-trips every encoding, slot reuse and error recovery | PASS |
| 2 | DUN client, PAP: Hayes dial answered (ATE0V1, ATDT, CONNECT), LCP/PAP/IPCP with address and DNS (RFC 1661/1334/1332/1877), TCP both ways and ICMP, Disconnect = LCP Terminate | PASS |
| 3 | DUN client, Use default gateway on remote network (Resource Kit ch. 19, wrkc19_9): a host beyond the server is reached through the PPP link | PASS |
| 4 | DUN client without the default-gateway option: only the link peer is routed (no route to a host beyond it) | PASS |
| 5 | DUN client, Require encrypted password: CHAP-MD5 (RFC 1994), data both ways | PASS |
| 6 | DUN client, Require encrypted password: MS-CHAP v1 (RFC 2433), data both ways | PASS |
| 7 | DUN client, Require encrypted password: MS-CHAPv2 (RFC 2759), data both ways | PASS |
| 8 | DUN client, Require data encryption: MS-CHAPv2 + MPPE 128-bit stateless (RFC 3078/3079), encrypted data both ways | PASS |
| 9 | DUN client, Require data encryption: MS-CHAPv2 + MPPE 40-bit stateless | PASS |
| 10 | DUN client, Require data encryption with MS-CHAP v1 keys (RFC 3079 section 2): MPPE 128-bit; peer pppd 2.5.4 + upstream fix 9117cd9561 | PASS |
| 11 | Host pppd 2.5.4 defect: with MS-CHAP v1 its MPPE receive key is zero (mppe_set_keys clears the shared buffer), so no MS-CHAPv1 + MPPE peer can be decrypted by it; fixed upstream in 9117cd9561 (#650, 2026-10-24), not in a release | GAP |
| 12 | DUN client, Require data encryption, server that also allows MPPE stateful mode (pppd mppe-stateful): CiukiOS requests stateless (H bit), both settle stateless, data both ways | PASS |
| 13 | DUN client, Enable software compression (MPPC offered) to a server without MPPC: CCP settles without compression, data both ways | PASS |
| 14 | DUN client, software compression + Require data encryption to an MPPE server without MPPC: MPPE only | PASS |
| 15 | DUN client answers LCP Echo-Requests (RFC 1661 5.8): pppd lcp-echo-interval 1 keeps the link for 6 s | PASS |
| 16 | DUN client, VJ TCP/IP header compression (RFC 1144; IPCP option 0x002d, RFC 1332 3.2) with pppd: compressed and uncompressed TCP both ways, data both ways, no checksum error | PASS |
| 17 | DUN client, VJ inside MPPE 128-bit (Require data encryption; RFC 1144 under RFC 3078): VJ frames encrypted both ways, data both ways | PASS |
| 18 | DUN client, Require encrypted password refuses a PAP-only server (Resource Kit ch. 19: only CHAP/MS-CHAP) | PASS |
| 19 | DUN client, Require data encryption refuses a server without MPPE (no unencrypted data) | PASS |
| 20 | DUN client, wrong password with PAP: authentication failure reported | PASS |
| 21 | DUN client, wrong password with MS-CHAPv2 (E=691): authentication failure reported | PASS |
| 22 | DUN client, the server ends the call: link down reported, address and DNS released | PASS |
| 23 | Dial-Up Server: a computer name longer than 15 characters is refused (EINVAL), nothing starts | PASS |
| 24 | Dial-Up Server: Allow caller access starts monitoring (DIALING, no address) | PASS |
| 25 | Dial-Up Server, PAP caller (pppd): modem init ATE0V1/ATS0=0, RING, ATA, CONNECT; share-level password, any caller name, 169.254.55.1/.2, TCP both ways and ICMP | PASS |
| 26 | Dial-Up Server, caller hang-up (LCP Terminate-Request): the status shows monitoring at once (round 2), the server hangs up (DTR drop) after LCP Stopping, re-initialises the modem and monitors again | PASS |
| 27 | Dial-Up Server, second call answered on the same line: CHAP-MD5 caller (RFC 1994), data both ways | PASS |
| 28 | Dial-Up Server, Disconnect User: the caller gets LCP Terminate-Request, the server hangs up and keeps monitoring | PASS |
| 29 | Dial-Up Server, MS-CHAP v1 (RFC 2433) caller, data both ways | PASS |
| 30 | Dial-Up Server, MS-CHAPv2 (RFC 2759) caller, data both ways | PASS |
| 31 | Dial-Up Server challenges with the computer name (round 2; RFC 1994 4.1 Name, RFC 2433, RFC 2759): CHAP-MD5, MS-CHAP and MS-CHAPv2 callers receive name "CIUKI-DUN" | PASS |
| 32 | Dial-Up Server, wrong password (MS-CHAPv2 caller): refused with CHAP Failure, the server hangs up and keeps monitoring | PASS |
| 33 | Dial-Up Server, No caller access: the server stops normally (OFFLINE, no error) | PASS |
| 34 | Dial-Up Server, Require encrypted password: a PAP-only caller is refused, monitoring continues | PASS |
| 35 | Dial-Up Server, Require encrypted password: an encrypted-password caller connects, data | PASS |
| 36 | Dial-Up Server, software compression offered to a caller without MPPC: plain data both ways | PASS |
| 37 | Dial-Up Server, VJ TCP/IP header compression (RFC 1144) with an MS-CHAPv2 pppd caller: compressed and uncompressed TCP both ways, data both ways, no checksum error | PASS |
| 38 | DCC host (no password) with a Linux pppd guest: CLIENT/CLIENTSERVER, PPP server assigns 169.254.55.2, no DNS change, TCP both ways and ICMP, guest hang-up | PASS |
| 39 | DCC host with a password: MS-CHAPv2 guest (any user name) connects, data | PASS |
| 40 | DCC host challenges with the computer name (round 2): the guest pppd receives name "CIUKIHOST" | PASS |
| 41 | DCC host with a password: CHAP-MD5 guest connects, data | PASS |
| 42 | DCC host challenges with the default computer name when none is configured (round 2): the guest pppd receives name "CIUKIOS" | PASS |
| 43 | DCC host with a password never accepts plaintext: PAP-only guest refused | PASS |
| 44 | DCC host with a password: wrong guest password refused | PASS |
| 45 | DCC guest with a Linux pppd host: CLIENT/CLIENTSERVER, address 169.254.55.2 from the host, no DNS change, TCP both ways and ICMP, Disconnect | PASS |
| 46 | DCC guest to a host requiring MS-CHAPv2 (user guest), data | PASS |
| 47 | DCC guest, wrong host password: authentication failure reported | PASS |
| 48 | PPTP (Microsoft VPN Adapter) to pptpd 1.5.0 + pppd: TCP 1723 control, call, enhanced GRE, MS-CHAPv2 + MPPE 128 (Require data encryption), tunnel address and DNS, TCP both ways and ICMP, Disconnect clears the call and the control connection | PASS |
| 49 | PPTP without data encryption: CHAP-MD5, data through the tunnel | PASS |
| 50 | PPTP with software compression offered to an MPPE server without MPPC: MPPE only | PASS |
| 51 | PPTP, wrong password: authentication failure reported, tunnel torn down | PASS |
| 52 | PPTP with VJ TCP/IP header compression (RFC 1144) inside MPPE 128: compressed and uncompressed TCP both ways through the tunnel, no checksum error (round 2) | PASS |
| 53 | Physical modem: the Hayes dialogue was answered by chat on a pty, not by a modem on a telephone line | GAP |
| 54 | Original Windows 98 / Windows NT RAS peers (Dial-Up Server, DUN client, DCC host/guest, PPTP server) | GAP |
| 55 | MPPC (RFC 2118) against an independent implementation | GAP |
| 56 | MPPE stateful mode (RFC 3078 section 7.1, rekey every 256 packets, Reset-Request on loss) against an independent peer | GAP |
| 57 | PPTP Stop-Control-Connection exchange (RFC 2637 2.3/2.4) and the 60 s idle Echo-Request | GAP |
| 58 | Null-modem cable timing, RS-232 control lines and real UART speeds | GAP |
| 59 | DCC naming and View Host (RFC 1002 node status, SMB) against a Windows host | GAP |

### Limits after round 2

The VJ limit of round 1 is closed. The other limits stay (rows 53–59 above):
physical modem; original Windows 98 / NT RAS peers; MPPC against an
independent implementation; MPPE stateful mode against an independent peer;
PPTP StopCCRQ/StopCCRP and the 60 s echo with a real server; null-modem
timing and RS-232 control lines; DCC naming and View Host against a Windows
host. VJ against an original Windows peer is part of the "original Windows
peers" limit. The round-1 observation 1 (Terminate-Request reason "MPPE
disabled") stays as it is (decision 1). NW-11 stays `partial`.

### Regressions (round 2 source state)

`dunserver_run.py`, `dcc_run.py`, `dialup_run.py`, `pptp_run.py`,
`mppc_run.py` pass; the ABI section of `scripts/test/host_kernel_tests.sh`
passes (4982 checks); `test_folder_ids.py`, the native-layout inventory and
the apps l10n lint pass; `dcc_main.c` compiles with `ciuki-cc` and the 35
lwIP PPP/port files with the `build_kernel.py` flags. Commands and exit codes:
`build/codex/fx-pppqual-report.md`, section "Round 2".
