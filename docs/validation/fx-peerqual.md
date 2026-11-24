# fx-peerqual — independent SMB file/print/name peer qualification

Recorded 2026-11-24 (`date -Is` 2026-11-24T21:52:38+01:00). Host evidence
only: no QEMU, no image build, no hardware. The implementer report with exact
commands and exit codes is `build/codex/fx-peerqual-report.md` (ignored build
output; a copy is `build/codex/peerqual-report.md`).

## Peer and isolation

- **Independent peer:** Samba 4.25.1 from the host distribution. The host has
  the `smbclient` package (smbclient, nmblookup 4.25.1) but not `samba`
  (smbd, nmbd). The distribution's own package
  `samba-2:4.25.1-1.1-x86_64_v4.pkg.tar.zst` (CachyOS `cachyos-extra-znver4`)
  was downloaded into `build/downloads/samba-host/` and extracted there, not
  installed. SHA-256 `0a671a62bbb31b3c1f854ecbfda2214ce9505ae8e961d356d32f5a3d71fbd248`,
  equal to `%SHA256SUM%` in the host's signed pacman sync database. Its
  `/usr/lib/samba` modules are overlaid on the host's in the private mount
  namespace. No vendored Samba exists in the tree. `CIUKI_SAMBA_ROOT` or a
  host `smbd` takes precedence (`tests/host/net/test_peerqual.py`).
- **Isolation:** one unprivileged user + mount + network namespace
  (`unshare --map-root-user --map-auto --setgroups allow`; smbd needs
  setgroups(2)). Inside it, a second network namespace joined by a veth pair:
  CiukiOS 10.77.0.1/24, Samba 10.77.0.2/24. Samba's state, sockets and logs
  live in the test folder bind-mounted on `/mnt`. `/run` is a private tmpfs.
  A `ciuki` account (uid 0 in the namespace) is bind-mounted into
  `/etc/passwd` there only. The host's network services, `/run`, `/etc` and
  Samba installation are not touched. The test skips without Samba, the tools
  or the namespace.
- **CiukiOS side, production code:** the MPR DLL entry points
  (`sdk/win32/mpr`, `W32_HOST_MODEL` as in `mpr_test.c`), the session router
  and password list (`network_provider.c`), the SMB provider
  (`network_smb.c`), the SMB1 client (`apps/files/smb_client.c`), the spooler
  and network print provider (`apps/libprint/print.c`, `netprint.c`), the NBNS
  codec (`network_name.h`, `sdk/libciuki/name_wire.h`), and the whole File
  and Printer Sharing daemon (`apps/netshare`, `ns_daemon`) on real sockets.
- **Harness code:** `tests/host/net/peer_transport.c` follows
  `src/kernel/net/network_tcp.c` over Linux sockets instead of lwIP: H-node
  NBNS name resolution, TCP 445, then TCP 139 with an RFC 1002 session
  request. `peer_server_test.c` substitutes only the daemon's host interface
  literal (`PEER_LINK`) and adds `PEER_TRACE` diagnostics. The client
  harness's gdi32 capture entry point calls the native capture record
  (`cp_capture_connect`). "LPT1 output" is the spooler job that the DOS VM
  capture submits for the captured printer; the DOS INT 17h producer is not
  part of this run.

## Primary sources

- Windows 98 Resource Kit (read-only extraction at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`): `wrkc18_4.htm` (Peer Resource
  Sharing: share-level security as in Windows for Workgroups, user-level only
  with an NT/NetWare authority); `wrkc18_2.htm` (password caching, "Save this
  password in your password list"); `wrkc16_4.htm` (Quick Logon requires
  password caching); `wrkc18_3.htm` (browsing, the NetBIOS names <00>, <03>,
  <20>, <1D>, <1E>); `wrkc15_3.htm` (h-node: WINS first, then broadcast if
  the server is unavailable or the name is not registered); `wrkc31_9.htm`
  (MSTCP NodeType 8 = h-node, NameSrvQueryCount 3, NameSrvQueryTimeout 750 ms,
  `InitialRefreshT.O.` 16 min, "the interval over which to contact WINS to
  refresh the name"); `wrkc11_1.htm` / `wrkc11_4.htm` (network printing,
  `NET USE LPT1: \\server\printer`).
- [MS-CIFS] v20251121, local copy
  `build/downloads/ms-cifs/ms-cifs.pdf` from
  https://winprotocoldoc.z19.web.core.windows.net/MS-CIFS/%5bMS-CIFS%5d.pdf:
  2.2.4.33.1 (the transaction Name is Unicode when SMB_FLAGS2_UNICODE is
  set), 2.2.8.1.7 (NextEntryOffset "MUST be zero" on the last entry),
  2.2.8.3.5/.6/.8 (EA, NAME and ALL query-information levels), 3.2.4.2.4
  (signing policy table; guest/anonymous never signed), 3.2.5.3 ("the
  client MUST verify the signature of this response ... a sequence number of
  1"), 3.1.5.1 ([Receiving Any Message](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/35839d07-0f69-4d20-af2f-2c45aa7522b3)).
- [MS-BRWS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/):
  [2.2.2 AnnouncementRequest](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/12ed4892-b92c-4f5f-8242-f839893954e3)
  (sent by a local master browser at startup),
  [3.2.5.1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/37e20e38-0d5a-435c-931d-8d8e0d2ffb9b)
  ("MUST generate a random number in the range of [0, 30] seconds" before
  answering), [3.2.6](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/b3ab9903-7158-4869-82b0-f44dda04a52e)
  (HostAnnouncement 1, 1, 2, 4, 8, 12 minutes),
  [3.3.6](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/eb955ab5-470a-4810-b18e-6c3659a5199e).
- RFC 1001/1002 (NetBIOS name, datagram and session services).
- Samba sources (behaviour reference only, no code copied):
  [smb1_sesssetup.c](https://raw.githubusercontent.com/samba-team/samba/master/source3/smbd/smb1_sesssetup.c)
  (signing activated only after the reply is built), and
  [smb_signing.c](https://raw.githubusercontent.com/samba-team/samba/master/libcli/smb/smb_signing.c)
  (`si->seqnum = 2` at activation, "BSRSPYL " placeholder);
  [clirap.c](https://raw.githubusercontent.com/samba-team/samba/master/source3/libsmb/clirap.c)
  (`cli_qfileinfo_basic`: FILE_ALL_INFORMATION unless `cli->win95`);
  [client.c](https://raw.githubusercontent.com/samba-team/samba/master/source3/client/client.c)
  (`print` is `cli_open` plus a write on the printer tree). Samba 4.25.1
  `testparm` rejects `security = share` ("Ignoring invalid value 'share'"):
  Samba has no share-level server.

## Defects found against the peer and fixed (with regressions)

Each regression fails on the preserved `HEAD` (1f26524ed) code and passes on
the fix (commands in the report).

1. **Server: RAP over a Unicode transaction** (`apps/netshare/server.c`). The
   `\PIPE\LANMAN` name was always parsed as OEM text. Samba's `smbclient -L`
   (any client that negotiates CAP_UNICODE) got STATUS_NOT_SUPPORTED, and the
   share list was empty. The name now follows SMB_FLAGS2_UNICODE (MS-CIFS
   2.2.4.33.1). Regression: `netshare_test.c` `test_rap` Unicode case, which
   also checks that the same bytes without the flag stay refused.
2. **Server: missing NT query levels** (`server.c`). SMB_QUERY_FILE_EA_INFO
   (0x103), _NAME_INFO (0x104) and _ALL_INFO (0x107) were not supported, by
   FID or by path. Samba's `get` and `allinfo` stopped with "getattrib:
   NT_STATUS_NOT_SUPPORTED", because Samba uses ALL_INFO after every open on
   a CAP_NT_SMBS server. Added; EaSize is 0; the name is share-relative.
   Regression: `netshare_test.c` `test_files` levels loop.
3. **Server: live sessions dropped as idle** (`apps/netshare/daemon.c`).
   `receive()`/`transmit()` stamp a client with a fresh `now_ms()`, later than
   the loop's `now`. The unsigned `now-c->touched` then wrapped and the
   session was disconnected whenever the clock ticked in between. Against
   smbclient this showed as random CONNECTION_RESET/DISCONNECTED at any
   protocol step. Regression: `netshare_clock_test.c` (real `ns_daemon`
   loop, socketpair client, every clock read advances 1 ms):
   `test_netshare.py` `test_session_clock`.
4. **Server: AnnouncementRequest storm** (`daemon.c`). Every periodic
   announcement also broadcast an AnnouncementRequest, and any received
   request, including the daemon's own looped-back broadcast (Linux loops
   broadcasts to local sockets), reset the announcement timer to "now". The
   daemon then answered itself forever, and nmbd on the segment stopped
   answering WINS queries. Now: only a newly elected local master browser
   sends one AnnouncementRequest (MS-BRWS 2.2.2, 3.3.6); a request from
   another computer is answered after a random 0–30 s delay (3.2.5.1); the
   computer's own request is ignored. Regression: `netshare_announce_test.c`
   (real loop, looping segment, 10 simulated minutes: 11 HostAnnouncements
   and 1 request, against 2501 + 2501 before the fix): `test_announcements`.
5. **Server: H-node never returned to WINS** (`apps/netshare/registration.c`,
   `share.h`). If no WINS server answered at start, the names were held by
   broadcast and re-broadcast every 150 s, with no further attempt to
   contact WINS until a configuration change. A computer booted before its
   WINS server therefore never registered there. Windows 98 keeps contacting
   WINS to refresh its names (MSTCP `InitialRefreshT.O.`). Each period now
   starts again from the primary server. A re-contact is a registration, not
   a refresh, until a WINS server has accepted the name. A broadcast-held
   name is released by broadcast. Regression: `netshare_browse_test.c`.
6. **Client: Samba directory listings refused** (`apps/files/smb_client.c`).
   The client poisoned the session when the last FIND entry carried a
   non-zero NextEntryOffset. Samba sends the aligned entry size there
   (contrary to MS-CIFS 2.2.8.1.7). Every `dir` of a Samba share failed with
   EPROTO. SearchCount already ends the walk, so a last offset is now
   accepted when it is zero or stays inside the reply. A hostile offset
   (`corrupt==4`) is still refused. Regression: `smb_client_test.c` with
   `smb_peer.h` `samba_next`.

## Witnesses (final run)

`nice -n 19 python3 tests/host/net/test_peerqual.py` (2026-11-24, exit 0):
"32 witnesses: 28 passed, 4 recorded limits (GAP), 0 failed". The CiukiOS
binaries are rebuilt with ASan/UBSan on every run, so no image hash applies;
the row list is written to `build/host/peerqual/results.json`. Every PASS row
below was observed in that one run (three setup rows are omitted here). GAP
rows are recorded limits and never count as passes.

| Row | Witness | Result |
| --- | --- | --- |
| NW-12 server | `smbclient -L //CIUKIPC`: RAP NetShareEnum lists PUBLIC, READONLY, DEPENDS, OPEN and printer LASER | PASS |
| NW-12 server | share-level **Full** password: put 70 004 random bytes (+0x00 0x1A CR LF); the CiukiOS disk holds identical bytes | PASS |
| NW-12 server | TCP 139 RFC 1002 session, called name CIUKIPC: get returns identical bytes | PASS |
| NW-12 server | mkdir, rename into a long-name directory, list; delete, rmdir | PASS |
| NW-12 server | `allinfo` through SMB_QUERY_FILE_ALL_INFO (times, size) | PASS (8.3 alt-name level 0x108 still NOT_SUPPORTED, gap) |
| NW-12 server | wrong share password refused at tree connect | PASS |
| NW-12 server | **Read-Only** password: get works, put → NT_STATUS_ACCESS_DENIED, nothing created | PASS |
| NW-12 server | **Depends on Password**: read password read-only, full password writes | PASS |
| NW-12 server | share without password: anonymous put | PASS |
| NW-12 server | shared printer: wrong password refused; `smbclient print` → CiukiOS spool → FILE port holds the RAW bytes unchanged | PASS |
| NW-13 names | `nmblookup -U 10.77.0.1 CIUKIPC` (unicast) and `-B 10.77.0.255 CIUKIPC#20` (broadcast) answered by CiukiOS | PASS |
| NW-13 names | `nmblookup -A 10.77.0.1` node status: CIUKIPC<00>/<20>, CIUKINET<00> group | PASS (no <03>/<1E> in the list, MAC 00-00-00-00-00-00: gap) |
| NW-13 names | CiukiOS H-node registration with Samba nmbd as WINS: WINS answers CIUKIPC<20> → 10.77.0.1 | PASS |
| NW-12 client | Z: on `\\SAMBAPEER\files`, user-level, NTLMv2 (Samba audit log `[NTLMv2] ... NT_STATUS_OK`), name via h-node, TCP 445: 70 000-byte long-name write/read in 16 KiB requests, list, stat, rename, set write time, truncate, byte-range lock conflict (-EAGAIN) and release across two handles, volume; a file the client wrote is byte-identical on Samba's disk, a file placed by Samba reads back identically | PASS |
| NW-12 client | the same over TCP 139 RFC 1002 with NTLMv1 (Samba audit `[NTLMv1]`) | PASS |
| NW-12 client | MPR `WNetAddConnection3A(CONNECT_INTERACTIVE)`: Samba's refusal opens the password sheet, a wrong typed password is refused and kept out of the list, the accepted saved one is listed; a second share reuses the session credentials with no prompt; a read-only ACL refusal returns EACCES on the live tree; reconnect after disconnect from the list; logoff wipes the list, the stored list unlocked at the next logon connects with no prompt; a printer share prompts once, then its saved entry serves | PASS |
| NW-12 client | spooler RAW job (9 000 bytes incl. 0x00/0x1A/CR/LF) via the network print provider, and `WNetAddConnection2A(LPT1)` Capture Printer Port → capture record → LPT1 job: both reach Samba's print command byte-identical; ending the capture clears the record | PASS |
| NW-12 client | RAP NetShareEnum on `\\SAMBAPEER\IPC$` lists files, readonly, lp | PASS |
| NW-13 names | CiukiOS NBNS codec: h-node query SAMBAPEER<20> (WINS answers its own computer name negatively, broadcast answers), b-node query, an unknown name unanswered, WINS answer for the CiukiOS-registered CIUKIPC | PASS |
| NW-12 browse | the CIUKINET browse list (NetServerEnum2 on either master) names the other computer | PASS |
| NW-12 client | Samba `server signing = auto` and `= mandatory`: the CiukiOS client offers signing (MS-CIFS policy Enabled); Samba never signs a raw (non-SPNEGO) NT1 session; the client refuses the unsigned tree-connect reply (EPROTO) | GAP (decision needed) |
| NW-12 client | control: Samba's own `smbclient` with `client use spnego = no`, `client signing = required` is refused by the same Samba (`smb1_signing_check_pdu: BAD SIG: seq 1`, session setup ACCESS_DENIED) | GAP (Samba limitation) |

Samba-side settings the run needs, all documented in the test: `server min
protocol = NT1`, `ntlm auth = ntlmv1-permitted`, `raw NTLMv2 auth = yes`
(Samba otherwise logs "Rejecting raw NTLMv2 authentication" and answers
STATUS_INVALID_PARAMETER to the Windows 98-style non-SPNEGO NTLMv2 session
setup), `disable spoolss = no` (smbd queues SMB1 print files through its
spoolss service), `server signing = disabled` for the main client pass.

## Recorded limits and decisions

- **Decision needed: client signing policy.** fx-bc-nw1 chose "negotiate
  optional signing ... do not silently downgrade". Samba 4.25.1 advertises
  signing on SMB1 by default, but never activates it on the raw NT LM 0.12
  session setup that Windows 98 and CiukiOS use (seqnum starts at 2 and the
  setup reply carries "BSRSPYL "; later replies carry no MAC in either
  `auto` or `mandatory` mode). The CiukiOS client therefore cannot use a
  default Samba SMB1 share. Options: (a) keep the policy (Samba shares need
  `server signing = disabled`); (b) MS-CIFS policy "Disabled" (sign only when
  the server requires it); (c) Samba-client behaviour (turn signing off when
  it is not required and the first signed reply is unsigned), which is the
  downgrade the earlier decision rejected. The Windows 98 DSClient default
  (KB 230545) could not be retrieved, so it is not claimed here. A tolerance
  for the "BSRSPYL " setup reply alone was tried and reverted: Samba then
  leaves every later reply unsigned too, so it gains nothing.
- **Share-level client path:** Samba 4 has no share-level server. The CiukiOS
  client's share-level path (tree-connect LM response) is witnessed only
  against the CiukiOS server (nw2/fx-netprint host fixtures). A Windows 98 peer
  is needed.
- **Server gaps observed, not changed:** the 8.3 alternate-name query (0x108)
  and the FIND short-name field are empty (no alias source on the host
  filesystem); the daemon's node status lists only CIUKIPC<00>/<20> and the
  workgroup <00>, with a zero unit ID. Windows 98 also lists <03> and <1E>
  and its adapter MAC (`wrkc18_3.htm`). On CiukiOS the kernel NetBIOS engine
  answers ASTAT with the MAC; which answers UDP 137 node status on a guest is
  a guest check. An IP-literal called name on TCP 139 gets a RETARGET to the
  NCB engine port (fx-bc-nw3 design); smbclient then retries `*SMBSERVER`.
- **HostAnnouncement period:** the daemon announces every 60 s. MS-BRWS 3.2.6
  recommends (SHOULD) 1, 1, 2, 4, 8, then 12 minutes. Not changed.
- **Not qualifiable here (guest/hardware/other peers):** domain logon and
  DFS against a domain controller (lead decision g61 round 4); the NDIS
  miniport path (ND13 exact-hash profile, NW-1); modem/PPP/DCC/PPTP peers
  (NW-11); the lwIP transport and the DOS INT 17h/INT 21h producers on a
  booted image; the native/USER password sheets on screen (their host frames
  are pinned by fx-cxsmb); an original Windows 98 peer for share-level
  security, Win9x RAP and print-queue behaviour; physical printers.
