# fx-net-scope: Virtual Private Networking and Direct Cable Connection

Recorded 2026-11-07 (lane nw1, network-client scope for the 1.0 beta;
owner decision 2026-11-05: every partial row of the network area is
completed in the beta). Host evidence only; the QEMU and hardware checks the
lead runs are listed at the end.

## Sources

- Windows 98 Resource Kit (owner media, read only, `build/rskt`):
  chapter 19 `wrkc19_8.htm` (Implementing Virtual Private Networking: PPTP,
  the two-connection ISP + tunnel scenario, "Connect To" with user name and
  password, MS-CHAP and the RAS shared-secret encryption) and `wrkc19_9.htm`
  (Technical Notes: the tunnel assigns a new default gateway, "Use default
  gateway on remote network", "Dial-Up Networking automatically creates a
  host route to the VPN tunnel server"); appendix D `wrkappd_3.htm` (the
  Direct Cable Connection and Virtual Private Networking components).
- [RFC 2637, Point-to-Point Tunneling Protocol](https://www.rfc-editor.org/rfc/rfc2637):
  control messages and sizes (SCCRQ/SCCRP 156, OCRQ 168, OCRP 32, CCRQ 16,
  CDN 148, Echo 16/20, StopCCRQ/StopCCRP 16, SLI 24, WEN 40), result codes,
  TCP 1723, 60 s keep-alive and reply timeouts, enhanced GRE (section 4.1:
  K/S/A bits, version 1, protocol 0x880B, payload length + peer Call ID key),
  sequence/acknowledgment rules (4.3: out-of-order and duplicate packets are
  silently discarded, no retransmission), sliding window (4.2) and adaptive
  acknowledgment timeout (4.4).
- [RFC 2784](https://www.rfc-editor.org/rfc/rfc2784) and
  [RFC 1701](https://www.rfc-editor.org/rfc/rfc1701): GRE header and key field.
- [RFC 1661](https://www.rfc-editor.org/rfc/rfc1661) (PPP, ACFC/PFC must still
  be received uncompressed), [RFC 1332](https://www.rfc-editor.org/rfc/rfc1332)
  and [RFC 1877](https://www.rfc-editor.org/rfc/rfc1877) (IPCP, name servers),
  [RFC 2759](https://www.rfc-editor.org/rfc/rfc2759) (MS-CHAPv2),
  [RFC 3078](https://www.rfc-editor.org/rfc/rfc3078) and
  [RFC 3079](https://www.rfc-editor.org/rfc/rfc3079) (MPPE, key derivation).
- [RFC 1001](https://www.rfc-editor.org/rfc/rfc1001) /
  [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002): first-level name
  encoding, NODE STATUS REQUEST/RESPONSE (4.2.17/4.2.18), session request 0x81
  and positive response 0x82 on TCP 139.
- Microsoft Knowledge Base 298446 "How to Install and Configure the Direct
  Cable Connection Feature" (Windows 95/98/98 SE): host/guest roles, the host
  password, the guest uses the host's shared folders, null-modem serial and
  parallel cables, "DCC actually uses the Dial-Up Networking architecture"
  ([archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/298/446.HTM));
  KB 306065 (Windows 98 needs the Dial-Up Adapter for DCC,
  [archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/306/065.HTM));
  KB 814986 (directly cabled computers use 169.254.x.y with a 255.255.255.255
  mask, [archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/814/986.HTM)).
- The Windows direct serial exchange "CLIENT" / "CLIENTSERVER" before PPP:
  [Linux Serial Laplink HOWTO](https://tldp.org/HOWTO/Serial-Laplink-HOWTO/)
  (Windows DCC guest against pppd),
  [Digi, Windows Direct Cable Connection Primer](https://www.digi.com/Support/knowledge-base/windows-direct-cable-connection-primer),
  [Keil RL-ARM direct serial link](https://www.keil.com/support/man/docs/rlarm/rlarm_tn_ser_link_direct.htm),
  KB Q122318 (RAS null-modem CLIENT/SERVER script,
  [archive](https://techshelps.github.io/MSDN/KB/Source/winnt/q122318.htm)).
- [lwIP 2.2.1](https://download.savannah.nongnu.org/releases/lwip/) (pinned):
  `ppp_impl.h` link callbacks, `pppol2tp.c` as the model of a non-serial
  lower layer, `ppp.c` (`ppp_input` expects the protocol field; `ppp_close`
  carrier/soft close), `ccp.c`/`mppe.c` (stateless MPPE), `auth.c`
  (`get_secret`/`auth_check_passwd` server checks), `ip4.c`
  (`LWIP_HOOK_IP4_ROUTE` runs after the subnet and point-to-point matches,
  before the default interface).

This is a Windows 98 (9x Dial-Up Networking) model. Windows NT/2000 RAS and
NTVDM are not used.

## Decisions

1. **PPTP client in the kernel stack** (`src/kernel/net/lwip/pptp.c`). The
   control connection uses the lwIP raw TCP API and the data path a raw IP
   protocol-47 PCB, both on `tcpip_thread`, so no worker thread and no user
   pointer reaches the core. The upstream lwIP PPP engine runs over a new
   link (`ppp_new` with GRE link callbacks, modelled on `pppol2tp.c`); the
   existing PAP/CHAP/MS-CHAP/MS-CHAPv2 and CCP/MPPE configuration of the
   Control Panel Dial-Up path is reused unchanged.
2. **Tunnel framing.** No HDLC, ACCM or field compression inside GRE
   (RFC 2637 section 4): PFC/ACFC/asyncmap negotiation is off and frames are
   sent with `FF 03` + protocol, which every peer must accept (RFC 1661).
   MRU/MTU 1400 (the Windows PPTP value) keeps GRE + IP within a 1500-byte
   lower link, because the stack has no IP fragmentation (`IP_FRAG 0`).
3. **Sequencing and windows.** Sequence numbers start at zero; received
   packets that are not newer than the last are dropped; acknowledgments ride
   on data or go alone after 200 ms. The send window starts at half the
   peer's Packet Receive Window (minimum one), opens by one per fully
   acknowledged window and halves on an acknowledgment timeout computed with
   the RFC 2637 4.4.1 gains seeded from the Packet Processing Delay; overflow
   is discarded (no retransmission).
4. **Routing (Resource Kit wrkc19_9).** `LWIP_HOOK_IP4_ROUTE` gives the
   tunnel server a host route through the interface that reached it before
   the tunnel (LAN or a Dial-Up link). With "Use default gateway on remote
   network" the tunnel becomes the default interface; without it the
   class-based network of the assigned address is routed into the tunnel
   (the Windows remote-access client behaviour). On close the previous
   default returns; if it disappeared meanwhile (an ISP link closed under
   the tunnel) the first configured broadcast adapter is used.
5. **DNS.** Server-assigned name servers (the Windows 98 default) replace the
   resolver list while the tunnel is up. On close a still-connected serial
   Dial-Up link gets its own servers back; otherwise the adapter
   configuration is restored (`net_stack_restore_dns`). A serial link that
   closes under a live tunnel leaves the resolver to the tunnel.
6. **ABI.** The existing 380-byte `struct ciuki_dialup` and syscall 90
   operations are kept. `CIUKI_DUN_VPN` (16) selects the separate tunnel slot
   on every operation, as the Windows 98 tunnel is a second connection beside
   the ISP link; the record's `phone` holds the server host name or dotted
   address (the field Windows 98 itself relabels "Host name or IP address").
   `CIUKI_DUN_CABLE_GUEST` (32) and `CIUKI_DUN_CABLE_HOST` (64) select the
   Direct Cable Connection roles on the serial slot. ABI oracle rows added.
7. **Direct Cable Connection over serial.** As Windows 98 does, DCC runs on
   the Dial-Up architecture: the guest sends `CLIENT`, the host answers
   `CLIENTSERVER`, then PPP. The host is the PPP server (lwIP `PPP_SERVER`,
   passive LCP) and assigns 169.254.55.2 to the guest, keeping 169.254.55.1
   (the automatic private range and /32 mask of KB 814986). Neither side
   changes its default route or DNS. A host also accepts a guest that starts
   PPP without the exchange. The host waits until Disconnect, and the
   window listens again after its guest hangs up.
8. **Host password.** The DCC host checks only its password, whatever user
   name the guest presents. lwIP's server compares the peer name with its
   configured user, so patch `0011-ppp-server-any-user.patch` accepts any
   name when the configured user is empty (CHAP/MS-CHAP `get_secret` and
   PAP `auth_check_passwd`). The host offers CHAP, MS-CHAP and MS-CHAPv2
   (no plaintext PAP); no password means no authentication, as in Windows.
   Passwords are never saved by the DCC window.
9. **Parallel cables are refused** with a clear message: CiukiOS has no LPT
   network transport (no parallel "Dial-Up adapter" driver, no ECP/UCM
   link). Only the null-modem serial cable is offered as a working choice.
10. **Share browsing.** The guest names the host with an RFC 1002 node-status
    query to UDP 137 of the peer address (the answer is the production
    netshare responder) and "View Host" opens Files at `\\169.254.55.1`; the
    existing SMB client/provider then lists the host's shares (port 445,
    then RFC 1002 sessions on 139 with `*SMBSERVER`). The address form is
    used because NetBIOS broadcast name resolution does not cross a /32
    point-to-point link; the host name is shown in the window.
11. **Peer server on point-to-point only computers.** The netshare daemon
    served shares only after registering names on a broadcast adapter, so a
    DCC host without a LAN adapter (the usual laptop case) served nothing.
    With no adapter it now serves on every connected transport (TCP 139/445
    on any address) and answers node-status queries; with adapters, name
    registration keeps governing as before.
12. **Session lifetime.** Both slots belong to the verified interactive
    UID/session, cleared secrets in every returned record, generations for
    mutations, and logoff of the owning session closes the tunnel without
    an error (same contract as the serial slot).
13. **Memory.** Three PPP PCBs (Explorer folder link, serial/DCC session,
    tunnel), two PPPoS interfaces and one more raw PCB. The i686 network
    budget proof still passes (PPP PCB pool 17,619 bytes; fixed pools
    236,457 bytes of the 508 KiB bucket; ceiling 3,481,600 of 4 MiB).

## User interface

- My Computer > Dial-Up Networking (Explorer folder, Windows 98's place for
  VPN connections): the connection's General tab has "Connect through the
  Microsoft VPN Adapter"; the number field becomes "Host name or IP address",
  COM port, speed and flow control are disabled, and the Server Types tab's
  "Require data encryption (VPN)" asks for MPPE. Such entries are stored in
  the same `.cdial` format with COM port 0 (the adapter) and connect through
  the kernel tunnel slot (syscall 90); the folder shows the tunnel's state
  and Disconnect ends it. Modem entries keep the serial relay.
- Control Panel > Internet > Connections > Dial-Up Networking: each
  phonebook entry has a device type, "Modem or cable" or "VPN adapter". For a
  VPN entry the number field is "VPN server" (host name or IP address), port
  and speed are disabled, and Connect/Disconnect/Refresh act on the tunnel
  slot; the status line reads "Connecting to the VPN server" / "Connected
  through the VPN". Switching the type keeps what was typed.
- Programs > Accessories > Direct Cable Connection (`/Programs/dcc`): host or
  guest, port (COM1-COM4, "Parallel cable on LPT1" refused), speed, host
  password protection; then Listen/Connect, View Host, Change and Close, with
  Windows-style messages for a wrong password, a busy or missing port, no
  answer and a dropped cable, and a notice when File and Printer Sharing is
  off on the host.

## Host tests (all with `nice -n 19`)

| Command | Result |
| --- | --- |
| `python3 -B tests/host/lwip/pptp_run.py` | PASS: independent RFC 2637 server stub (minimal TCP responder, control protocol, enhanced GRE, PPP peer with MS-CHAPv2, stateless MPPE-128 decrypted/encrypted with RFC 3079 keys, IPCP, DNS responder). Default gateway, host route, class route, host name resolution, duplicate drop, Echo both ways, server CDN and StopCCRQ, wrong password, OCRP busy, SCCRP not authorized, keep-alive timeout, ownership, generations, logoff. |
| `python3 -B tests/host/lwip/dcc_run.py` | PASS: two processes, production serial slot on both ends of a socketpair null-modem with fragmented UART transfers; CLIENT/CLIENTSERVER, password with any guest name, addresses, no default route/DNS change, node status answered by the netshare responder and parsed by the DCC model, RFC 1002 session on TCP 139 across the cable, normal hang-up; wrong password refused on both ends. |
| `python3 -B tests/host/lwip/dialup_run.py` | PASS (existing modem DUN regression on the changed slot). |
| `python3 -B -m unittest tests.host.desktop.test_accessories.AccessoriesTests.test_dcc` | PASS: settings, record, node status against `ns_nb_reply`, parallel refusal, guest connect/name/View Host, host listen/password/re-listen, sharing notice, serial slot conflicts; four frames. |
| `python3 -B -m unittest tests.host.desktop.test_deskui.DeskuiTests.test_network_objects` | PASS: folder VPN device switch keeping typed text, host-name validation, save/readback of the adapter entry, tunnel worker CONNECT record (flags, `DOMAIN\user`, host), state mirroring, Disconnect and a refused password; frames re-pinned after review. |
| `python3 -B -m unittest tests.host.desktop.test_control_extensions` | PASS: phonebook VPN entries on the tunnel slot; toolkit VPN type switch, save, connect, disconnect; goldens re-recorded for the deliberately changed sheet. |
| `python3 -B -m unittest tests.host.net.test_netshare` | PASS including the point-to-point serving policy. |
| `python3 -B tests/host/lwip/run.py --kernel` | PASS: production i686 flags with `-Wframe-larger-than=4096`, 90 translation units, budget proof. |
| `python3 -B tests/host/lwip/run.py` | PASS (focused real-stack harness). |
| `bash scripts/test/host_abi_tests.sh` | PASS (3,978 checks, native -m32). |

Failing-before evidence: with the pre-change `dialup.c` the tunnel and cable
records are refused (`flags & ~15u` returns -EINVAL), so `pptp_test` fails at
its first connect and `dcc_test` at the first CONNECT; the HEAD phonebook
rejects the VPN entry (`dialup_storage_test.c:40`); the HEAD Files folder has
no adapter device or tunnel worker (the folder test does not compile against
it); the HEAD netshare daemon has no point-to-point policy
(the transport regression does not compile against it).

## Remaining and qualification

- Dial-Up Server (answering a modem call) is not part of this lane (NW-11
  assigns it to nw2); the PPP server role used by the DCC host is the
  building block it needs.
- No original Windows 98/NT PPTP server, Windows 98 DCC peer or physical
  null-modem cable was available to this lane: these are lead checks.
