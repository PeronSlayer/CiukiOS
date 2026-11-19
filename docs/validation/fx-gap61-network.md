# fx-gap61 G2 network: NW-1, NW-6, NW-9, NW-10, NW-11, NW-12, NW-13, SS-2

Lane `g61network` of `docs/directives/fx-gap61.md`, method `docs/directives/fx-areas.md`. Round 1 (sections below up to
"Runtime checks") and round 2 (the last section).
Recorded after `date -Is` returned `2026-11-19T13:51:20+01:00`; base `efe73e7d0`. Host evidence only;
QEMU and hardware checks are listed at the end and in `build/codex/fx-gap61-network-report.md`.

## Per-row table

| Row | Before | After (this lane) | Status |
| --- | --- | --- | --- |
| NW-10 | Telnet without Fonts, Background Color and mouse selection; Edit > Copy copied the whole screen | Preferences > Fonts... (fixed-pitch faces, size, style, text colour) and Background Color...; the cell, caret, grid and window follow the face; drag selection with inverted cells; Copy copies the selection and is disabled without one | done (host) |
| SS-2 | Passwords = own-password change and Other Passwords; Remote Administration "no provider installed"; no User Profiles statement | Remote Administration... (administrators): enable/disable with a share-level password, ADMIN$ and C$ hidden full-access shares on the peer server; User Profiles statement on the page | done (host) |
| NW-13 | Remote IPX networks refused (ENETUNREACH); frame validator rejected every routed frame; NSPROTO_SPXII refused | RIP route discovery and cache, router next hop, routed-frame validation, IPX_GETNETINFO through RIP; SPX II sockets fall back to SPX | done (host); SPX II wire extensions recorded as a limit |
| NW-12 | Non-ASCII NTLMv2 account names refused (EOPNOTSUPP) | Unicode uppercasing of the account (shared simple case table); server side of remote administration (SS-2) | partial: domain logon, DFS, NTLMSSP/SPNEGO, Point and Print remain (handover) |
| NW-6 | #DOM Browser/Logon service missing | unchanged: the Logon service is the domain logon of NW-12 | partial (handover) |
| NW-9 | WAB dialogs, vCard methods, Backup/Import, named properties, binary .wab through WAB_PARAM, .wab distribution lists missing | unchanged | partial (handover) |
| NW-11 | "only qualification remains" | audit: Windows 98 "Enable software compression" (MPPC) is missing in Server Types and in the Dial-Up Server | partial (handover with the port plan) |
| NW-1 | NDIS host without a qualified miniport | unchanged | partial (handover) |

## Sources consulted

- Windows 98 Resource Kit, local read-only `build/rskt`:
  - `wrkc23_3.htm`, "Setting Up Remote Administration": "In Control Panel, double-click Passwords, and
    then click the Remote Administration tab. Make sure the Enable remote administration of this server
    check box is selected. If the computer is configured for share-level access control and you have
    configured file and printer sharing, ... Specify the password for remote administration"; "When remote
    administration is enabled on a computer, two special shared directories are created: Admin$ gives
    administrators access to the file system on the remote computer. Ipc$ ...".
  - `wrkc07_1.htm`..`wrkc07_4.htm`, "User Profiles", "Enabling User Profiles" (Passwords > User Profiles:
    "Users can customize their preferences and desktop settings", "Include desktop icons and Network
    Neighborhood contents in user settings", "Include Start Menu and Program groups in user settings").
  - `wrkc15_4.htm`, "IPX/SPX-compatible Protocol" (RIP router selection, NWLink as a client).
  - `wrkc19_6.htm`, "Configuring and Using the Windows 98 Dial-Up Server" and `wrkc19_5.htm` (Server Types:
    "Enable software compression") for the NW-11 audit.
  - `wrkappf_2.htm`, LMHOSTS `#DOM` ("affects how the Browser and Logon services behave in routed TCP/IP
    environments"), `wrkc18_2.htm` (Logging on to Windows 98, domain validation) for the NW-6 handover.
- Remote administration drive shares: Samba mailing list, 1997, "ADMIN$, C$, and D$ shares"
  (<https://lists.samba.org/archive/samba/1997-October/004295.html>): on Windows 95 the C$, D$ shares exist
  only with Remote Administration and appear when ADMIN$ is used.
- Telnet: Windows 98 `TELNET.EXE` Terminal > Preferences (Fonts..., Background Color...); fixed-pitch
  fonts as ChooseFont's `CF_FIXEDPITCHONLY`
  (<https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta>); the OS/2 table
  PANOSE `bProportion` value 9 = monospaced
  (<https://learn.microsoft.com/en-us/typography/opentype/spec/os2#panose>).
- IPX routing: Novell RIP (`wrkc15_4.htm`; Novell, "IPX router specification": request operation 1, response
  operation 2, entries of network/hops/ticks, socket 453h, 16 hops unreachable), Microsoft
  [IPX_NETNUM_DATA](https://learn.microsoft.com/en-us/windows/win32/api/wsnwlink/ns-wsnwlink-ipx_netnum_data)
  (hopcount, netdelay in ticks, router node; IPX_GETNETINFO queries the network, IPX_GETNETINFO_NORIP the
  cache only).
- SPX II: Microsoft KB 177463 "The Basics of Reading SPX Traces"
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/177/463.HTM>), Novell SPX FAQ
  (<https://files.retropc.se/unpacked/hardware/net/novell/strtl6.exe/spxsfaq.txt>), Wireshark
  `epan/dissectors/packet-ipx.c` (control bits 0x08 SPX II, 0x04 negotiate size, 0x01 extended header; a
  14-byte header except on the first packet). None publishes the negotiation or windowing procedure.
- NTLMv2: [MS-NLMP] 3.3.2 NTOWFv2 = HMACMD5(MD4(UNICODE(Passwd)), UNICODE(ConcatenationOf(Uppercase(User),
  UserDom))) and 4.2.4 test vectors
  (<https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-nlmp/>); Windows uppercases with
  RtlUpcaseUnicodeString (simple case mapping, BMP).
- MPPC (handover): FreeBSD `sys/net/mppcc.c`, `sys/net/mppcd.c`, `sys/net/mppc.h` and
  `sys/netgraph/ng_mppc.c` at `release/14.1.0` (2-clause BSD, Jan Dubiec / Alexander Motin), RFC 2118
  (MPPC) and RFC 3078 (MPPE, header bits A/B/C/D).

## Decisions and implementation

### NW-10 Telnet (`apps/serial/telnet_font.[ch]`, `telnet_view.c`, `telnet_model.c`, `telnet_main.c`)

1. The face list is the built-in Inconsolata 12-pixel bitmap (9 points, the old default, one size and
   weight) plus the TrueType faces of `/System/fonts` that are fixed-pitch: PANOSE family kind 2 with
   proportion 9, or equal advances of `i` and `W`. Proportional faces are not offered (ChooseFont
   `CF_FIXEDPITCHONLY`).
2. The Font dialog opens stacked on Terminal Preferences (owned dialog), with sizes 6-20 points and the
   effects group for the text colour; Background Color opens ChooseColor. Both are pending until OK; Cancel
   discards them. Preferences file keys `font`, `font_points`, `font_style`, `text_color`, `background`;
   files without them keep the defaults (black on white, the built-in face).
3. The terminal cell is the face's `M` advance by its ascent + descent + line gap; the grid widget, caret and
   pointer mapping follow it. The window is resizable and opens at the size of the saved face; a face larger
   than the window asks the user to enlarge it (status line) instead of truncating silently.
4. Selection is a stream selection in display lines (scroll-back included), drawn inverted; a click clears
   it, new host output clears it (the lines move). Edit > Copy copies the selection with CR LF and is
   disabled without one, as in Windows 98 Telnet.

### SS-2 Passwords (`apps/control/provider.[ch]`, `provider.inc`, `accounts.inc`, `control.h`, `app.c`)

5. Remote Administration uses the peer server's existing share model: operation
   `CP_PROVIDER_REMOTE_ADMIN` writes `ADMIN$` (`/Windows`, C:\WINDOWS) and `C$` (`/`) as disk shares with
   `NS_PASSWORD`, one full-access password and no read-only password, comments "Remote Admin" and "Default
   share"; names ending in `$` are already hidden from enumeration. Enabling again replaces both in place;
   turning it off removes both. File sharing must be on (share-level remote administration rides on File
   and Printer Sharing, Resource Kit ch. 23) and two share slots must be free; otherwise nothing changes
   (`ENOTCONN`, `ENOSPC`). The owner and generation checks of `ns_save` apply as for every other change.
6. Only the Passwords page of an administrator shows the button. CiukiOS's peer server has share-level
   access control only, so the user-level variant (administrator list) does not apply.
7. User Profiles: the security model keeps one private profile per user, which is Windows 98's "Users can
   customize" with both options; the page states it. No "all users share one profile" mode is offered
   (owner security decision 2026-10-26/27).

### NW-13 IPX (`src/kernel/net/ipx.c`, `src/kernel/include/ciuki/ipx.h`, `ipx_wire.h`, `bridge.c`, `abi.h`, `lwip/sockets.c`)

8. A send or SPX connect to a nonzero network other than the local one looks up the route cache (16
   entries); without a route it broadcasts one RIP request for that network (operation 1, hops and ticks
   FFFFh, socket 453h), returns `EAGAIN` (datagrams) or `EINPROGRESS` (SPX, sent when the route arrives),
   retries every 500 ms three times, then `ENETUNREACH`. One request is outstanding at a time. A datagram
   endpoint waiting for a route is not writable (no POLLOUT), so a blocking sender sleeps until the route
   arrives or the request expires instead of spinning.
9. RIP responses (operation 2 from socket 453h) from any router update the cache; the router with fewer
   ticks, then hops, wins; 16 hops is unreachable; entries age out after 180 s. Directed broadcasts to
   another network are refused (routers do not forward them).
10. Frames to a remote network go to the router's node; the IPX header names the peer. The frame
    validator accepts frames whose MAC addresses differ from the IPX nodes only when source and destination
    networks are both nonzero and different (a routed frame); local senders (native stack and DOS VMs on
    the bridge) must still use their own node as IPX source (`ipx_link_origin`), so the relaxation cannot
    forge a node.
11. `IPX_GETNETINFO` for a remote network returns hops, ticks and router (asking the routers when unknown);
    `IPX_GETNETINFO_NORIP` answers from the cache only.
12. SPX II: `NSPROTO_SPXII` (1257) sockets are accepted and speak classic SPX, the documented fallback of an
    SPX II endpoint facing a peer that does not set the SPX II bit. The SPX II size negotiation and window
    procedure are not in any public source found (KB 177463, Novell SPX FAQ, Wireshark), so they are not
    implemented (AGENTS.md: no invented protocol behaviour); recorded as a limit for the lead.
13. Not changed: the DOS VM IPX API (`dosvm_ipx.c`) has no route lookup for IPX "Get Local Target"; DOS
    programs reach routed networks only through a local router node they know. Recorded.

### NW-12 SMB client (`apps/files/smb_auth.inc`, `src/shared/unicode_upper.inc`, `src/kernel/fs/path.c`)

14. NTOWFv2 uppercases the user name with the Unicode simple uppercase table that the kernel path rules
    already used (Unicode 16.0, BMP; surrogates unchanged). The table moved unchanged from `path.c` to
    `src/shared/unicode_upper.inc`, included by both. The new vector (user "éric") was computed
    independently with Python `hmac`/`hashlib` and a reference MD4 that reproduces the [MS-NLMP] 4.2.4
    "User" proof.

## Host evidence

Commands (all with `nice -n 19`, see the report for the outputs):

- `python3 tests/host/desktop/test_telnet.py`: model, fonts (real Liberation fonts through the FreeType
  port) and window tests; new reviewed frames `telnet-selection`, `telnet-fonts`, `telnet-font-applied`,
  updated `telnet-preferences` (two buttons).
- `python3 tests/host/desktop/test_control_providers.py`: real nw2 store remote-administration cases, the
  toolkit fixture with the baseline regression (HEAD `app.c` fails the new assertion) and the i686 bridge.
- `python3 tests/host/net/test_ipx.py`: routing case on the production stack and the bridge/DOS fixtures.
- `python3 tests/host/net/test_smb.py`: NTLMv2 vectors including the non-ASCII account.
- `python3 tests/host/l10n/test_apps.py`, `test_control_lane.py`: catalogs (new Italian strings for
  Telnet and Passwords; `apps/control/setting_search.h` regenerated).

Old-code failures: the Telnet fixture needs `telnet_font.h` and the new preference fields (absent before);
the provider fixtures use `CP_PROVIDER_REMOTE_ADMIN` and the toolkit baseline reports the failing
assertion; the IPX routing case fails on the old `remote_check` (ENETUNREACH) and on the old validator
(routed frames dropped); the NTLMv2 case expected `EOPNOTSUPP` before.

## Runtime checks for fx-area-selftest

The framework (`wt/areaselftest`, `config/area-selftest.lst`) is not merged here; lines for the lead:

```
check net.telnet kind=program area=3 bound=20000 program=telnet rows=NW-10
check cp.passwords kind=program area=2 bound=20000 program=control arg=--panel=passwords rows=CP-14,SS-2
```

The IPX routing and remote-administration paths need a peer: a two-guest QEMU segment with a RIP router
(see the report) and a second machine connecting to `\\CIUKIOS\ADMIN$`.

## Round 2 (2026-11-19, `date -Is` returned `2026-11-19T15:12:44+01:00`; base: round 1 merged)

| Row | Before | After (round 2) | Status |
| --- | --- | --- | --- |
| NW-11 | no "Enable software compression" (MPPC) anywhere | MPPC (RFC 2118) alone or with MPPE in the lwIP PPP engine (patch 0014 + FreeBSD `mppcc.c`/`mppcd.c`), `CIUKI_DUN_COMPRESS`/`CIUKI_PPP_COMPRESS`, checkbox in Explorer Dial-Up > Server Types and in Control Panel Dial-Up (default on, as Windows 98), always offered by the Dial-Up Server, VPN adapter too | done (host); the qualification against original servers remains |
| NW-6 | `#DOM` Browser/Logon service missing | `NET LOGON` validates against `<domain><1C>`; the logon-screen step is a decision for review (`docs/design/domain-logon-and-dfs.md`) | partial |
| NW-12 | DFS missing, domain logon missing | DFS referral client (flags, full-path names, `-EXDEV`, TRANS2_GET_DFS_REFERRAL v1-v3) and `NET LOGON`; redirector follow-through and automatic logon validation are decisions A and B of the design note | partial |
| NW-9 | untouched | untouched: see "Not done" | partial |
| NW-1 | untouched | not changed: the NDIS contract forbids a generic admission (see "Not done") | partial |

### Sources

- RFC 2118 (MPPC: packet format, bits A/B/C/D, coherency count, synchronisation, literal and copy-tuple encoding with
  the worked examples) and RFC 3078 sec. 3-4, 7-8 (MPPE option bits, stateless/stateful, MPPC before MPPE).
- FreeBSD release/14.1.0 `sys/net/mppcc.c`, `mppcd.c`, `mppc.h`, `sys/netgraph/ng_mppc.c` (2-clause BSD; SHA-256 in
  `docs/licenses/mppc-freebsd-14.1.0-NOTICES.txt`).
- Windows 98 Resource Kit `wrkc19_2.htm`/`wrkc19_6.htm`/`wrkc19_11.htm`: "Software compression on the client is enabled
  by default and is available for PPP connections"; Server Type: "Check that Enable software compression is
  selected. Compression will occur only if the dial-up client and server have enabled it"; the Dial-Up Server
  "supports software compression" (no option: always offered).
- [MS-DFSC] and the Windows 98 `wrkc18_2.htm`/`wrkc16_4.htm` as listed in `docs/design/domain-logon-and-dfs.md`.

### Decisions and implementation

15. **MPPC in lwIP.** The upstream CCP carries MPPC only as an unsupported bit. Patch `0014-ppp-mppc.patch` adds
    `ppp_set_mppc()`, `ccp_options.mppc`, the C bit in `MPPE_OPTS_TO_CI`, and rewrites `mppe_compress`/
    `mppe_decompress` to the `ng_mppc` order (compress, then encrypt; decrypt, then decompress). MPPC alone is stateful
    (H clear); with MPPE the existing stateless/stateful negotiation decides. Compression is optional: a Nak without C or
    a Reject of an MPPC-only request just drops it; MPPE required stays fatal as before. Only the protocols a sender
    passes through `ppp_netif_output` are compressed, in PFC form (RFC 2118 3.1). An expanded frame is sent as it came
    and the history flushed; a frame the decompressor cannot decode, a coherency jump or a CCP Reset-Request makes the
    receiver discard until the FLUSHED frame (RFC 2118 4.3).
16. **`mppc.c` is the FreeBSD code with three safety changes**, listed at its top: unsigned multiply in `HASH()`
    (signed overflow reported by UBSan), memcpy loads in the four-byte match loop, and a signed bit counter in the
    decompressor (upstream wraps the unsigned counter on a truncated code and reads beyond the packet; the caller
    keeps `MPPC_INPUT_PAD` zero bytes after the input). The 8192-byte histories are allocated from the lwIP heap
    when CCP negotiates MPPC and freed on CCP down, PPP restart and PCB free.
17. **Defaults.** New Explorer and Control Panel connections have software compression on (Windows 98); existing
    saved entries keep what they stored (no compress bit). `fn_connection.ppp_flags` bit 16 is the private
    `FN_PPP_COMPRESS`; the kernel carries `CIUKI_PPP_COMPRESS` (8) on `COM_PPP_START` and `CIUKI_DUN_COMPRESS` (512) on
    syscall 90; the Dial-Up Server always sets it. The null-modem cable (DCC) refuses it.
18. **Domain logon and DFS**: see `docs/design/domain-logon-and-dfs.md` (implemented parts, decisions A and B).

### Host evidence (round 2)

- `tests/host/lwip/mppc_test.c`: the RFC 2118 examples (literal, offset and length encodings, the "for whom the bell
  tolls" string both ways), PFC expansion, the FreeBSD codec against the independent codec of `mppc_ref.h` in both
  directions over 2,400+ packets with history, restarts (bit B), flushes and expansion, stateless mode, and 4,000
  hostile inputs, under ASan/UBSan.
- `dialup_test.c`: an independent RFC 1661/1334/2118 peer negotiates option 18 with only the C bit, decodes the
  client's frames with the reference decoder and answers with reference-encoded frames; an incompressible datagram
  expands (sent uncompressed, next frame carries A), a peer Reset-Request is answered and flushes, a skipped
  coherency count makes the client send a Reset-Request and traffic resumes.
- `pptp_test.c`: MPPE-128 + MPPC (H, S, L, C offered; stateless) both directions against the reference codec.
- `dunserver_test.c`: two production stacks over the virtual line, `compress` (both sides on, 3,000 bytes of text each
  way) and `compress-declined` (the server does not offer it; the call still works).
- `apps/files` and `apps/control` toolkit tests with reviewed frames (`dialup-server-types`, `cp-dialup-*`), the
  Dial-Up Server model, the ABI rows (`CIUKI_DUN_COMPRESS`, `CIUKI_PPP_COMPRESS`).
- `smb_client_test.c` (`dfs_tests`) and `terminal_commands_test.c` (NET LOGON) for the DFS client and the domain
  validation.

### Not done in round 2

- **NW-9 WAB.** The wab32.dll is a freestanding PE image with its own heap and string helpers: the vCard, LDIF and
  binary `.wab` code of `apps/mail/wab.c` needs libc (`snprintf`, `malloc`, the MIME decoders) and the people store, so
  sharing it means splitting that file into a libc-free format module first; the dialogs (Address, Details,
  NewEntry, RecipOptions, VCardDisplay, Find) need Win32 dialog templates in a DLL that the host harness
  (`tests/host/win32/wab`) cannot render. No partial change was made: a vCard method without the dialog family
  would leave `IWABObject` half populated.
- **NW-1 NDIS.** The documented contract refuses what the round 1 handover proposed. `ndis-miniport-host-contract.md`:
  "resolve the entire required import set ... of that qualification profile; never provide success-returning
  catch-all stubs" (line 103), "If a profile cannot meet that requirement, leave it disabled" (line 421), and
  [ND13] "Acceptance is tied to the exact locally measured driver/INF hashes and the image SHA-256, not to a
  filename or family", with a first-profile table that needs QEMU and T23 runs. A generic PCI 2.3 admission would
  execute unqualified vendor code in ring 0 with bus-master DMA, which is exactly what the profile gate exists to
  prevent. `profiles.c` stays empty until the lead has measured e1000/rtl8139/pcnet/e100 evidence; no code was
  changed.

## Round 3 (2026-11-19, `date -Is` returned `2026-11-19T18:27:57+01:00`; lane g61netr2, base: round 2 merged)

| Row | Before (round 2) | After (round 3) | Status |
| --- | --- | --- | --- |
| NW-12 | DFS referral client only; links failed with `-EXDEV`; no logon script | the redirector follows DFS links on the same server as further trees of the authenticated session (no credential reused; replica failover, nested links, link handles, cross-link rename `-EXDEV`, other-server links `-EACCES`); RAP NetWkstaUserLogon and the NETLOGON script path (`CIUKI_NETWORK_DOMAIN_LOGON` 13), shown by `NET LOGON` | partial: decision A (automatic validation and script at logon), other-server DFS links (decision B options 1/2) |
| NW-6 | `#DOM` Logon as `NET LOGON`; `<domain><1B>` not used | the Browser half of `#DOM`: segment master announces to and merges from `<workgroup><1B>`, remote domains browsed through `<domain><1B>`; `"domain         \0x1b"` LMHOSTS lines checked | partial: the logon-screen step is decision A |
| NW-9 | wab32.dll without dialogs, vCard methods, Backup/Import, named properties | not changed (see "Not done in round 3") | partial |
| NW-1 | NDIS profile table empty by contract | not changed: ND13 needs exact-hash qualification evidence | partial |
| NW-8 | runtime evidence only | not changed: the row's remainder is native integration/hardware evidence of the browser lanes | partial |
| NW-11 | runtime qualification only | not changed: the host work is complete; original Windows/PPTP/null-modem/modem qualification remains | partial |

### Sources (round 3)

- [MS-DFSC] 3.1.4.1 (referral to the DFS root's IPC$), 3.1.5.1 (STATUS_PATH_NOT_COVERED), 2.2.4 (PathConsumed);
  [MS-CIFS] 2.2.4.55.1 (TREE_CONNECT_ANDX; user-level security sends no share password).
- [MS-BRWS] (Protocol Revision 27.0, 2024-09-16): 2.1.1.1 (`<domain>[0x1B]` unique, domain master browser),
  2.2.4 GetBackupListRequest, 2.2.5 GetBackupListResponse, 2.2.8 MasterAnnouncement (to `<PDCName>[0x00]`), 3.1.6
  (a client sends GetBackupListRequest to `<domain>[0x1B]`), 3.3.2 (MasterAnnouncement and NetServerEnum2 timers
  12 minutes), 3.3.6 (the local master asks the domain master for the domain-wide list with NetServerEnum2),
  3.4.5.1 (the DMB pulls the announcing master's list). https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/
- KB Q150800 "Domain Browsing with TCP/IP and LMHOSTS Files" (Windows 95 and WfW segment master browsers "do not
  perform the NetGetDcName API, so they need entries in the LMHOSTS file that indicate who the PDC is"; the `#DOM`
  line serves logon, the `"domain         \0x1b" #PRE` line lets "the client browser service ... explicitly find
  the PDC"; the SegMB forwards its list to the DomMB and requests the domain list),
  https://techshelps.github.io/MSDN/KB/Source/crossnet/q150800.htm; KB Q246494 (Windows 95/WfW masters that do not
  share their list), https://www.infania.net/misc/kbarchive/kb/246/Q246494/index.html; Resource Kit `wrkappf_2.htm`
  (`#DOM` "affects how the Browser and Logon services behave in routed TCP/IP environments").
- RAP NetWkstaUserLogon: Samba `source3/smbd/lanman.c` `api_WWkstaUserLogon` and `source3/libsmb/clirap.c`
  `cli_NetWkstaUserLogon` (branch `v4-0-stable`, GPLv3: wire layout only, no code), `librpc/idl/rap.idl`
  (`RAP_WWkstaUserLogon = 132`); Resource Kit `wrkc18_2.htm` (logon script at network logon).

### Decisions and implementation (round 3)

19. **DFS follow-through = decision B option 3**, the option the design note recommended first and the only one that
    needs no credential. Details in `docs/design/domain-logon-and-dfs.md` "Round 3". `smb_tree_connect/swap/
    disconnect` (`apps/files/smb_client.[ch]`) add trees to the authenticated session; `struct np_dfs_state` is
    allocated only for a connection that meets a DFS link.
20. **Logon record.** `smb_wksta_user_logon` + `smb_logon_script_unc` (client) and `CIUKI_NETWORK_DOMAIN_LOGON` = 13
    (next free `ciuki_network_mapping` operation after `CIUKI_NETWORK_CACHE_ENUM` = 12; no struct change; target
    carries `\\controller`, NUL, the workstation name). `NET LOGON` now makes one kernel request instead of map +
    disconnect and passes `COMPUTERNAME` (default `CIUKIOS`, as NetSurf's NTLM workstation). A controller that
    validates the session but lacks the call still logs the user on (privilege 0xFFFFFFFF, no script).
21. **Domain master browser** in `apps/netshare/browser.c` (`ns_dmb_target`, `ns_backup_request`,
    `ns_backup_response`, `ns_master_announcement`) and `daemon.c` (`dmb_tick`, `dmb_response`): the 1B lookup runs on a
    detached worker thread through `ciuki_netbios_resolve`; one lookup at a time; retry 30 s for an unanswered remote
    domain, 12 minutes after an answer and for the segment master.

### Host evidence (round 3)

- `tests/host/net/network_dfs_test.c` (new, in `test_smb.py` `test_provider`): the production router, SMB provider and
  client against an independent multi-tree byte peer: first use of a link (PATH_NOT_COVERED, referral on IPC$,
  other-server target skipped with nothing sent, missing replica, case-insensitive same server), read and close on
  the link tree, busy disconnect, direct routing of later names, component boundary (`\linkage`), listing, mkdir,
  rename across/inside a link, other-server-only link `-EACCES`, two hostile referrals retiring the connection with
  the trees disconnected in order, reconnect, nested link through a DFS link tree; the domain logon record over its
  own IPC$ session (script UNC, upper-case name/workstation, no connection kept, `..` script refused, unknown user,
  controller without the call, bad server name). ASan/UBSan with leak detection, allocation balance.
- `smb_client_test.c` `logon_tests`: request bytes (no password in the block), converter-relative strings, NULL script,
  ten escaping script paths, refused users (2221, 86), argument limits, five hostile records (each poisons its own
  session, the non-ASCII one does not), IPC$ only.
- `netshare_browse_test.c`: target selection, the three frames decoded independently (NetBIOS first-level name
  encoding, mailslot, opcodes, token byte order) and hostile GetBackupListResponse frames.
- `netshare_dmb_test.c` (new, `test_netshare.py` `test_domain_master_browser`): the real daemon loop on a simulated
  clock: the election winner resolves `WORKGROUP<1B>`, sends the request, announces to `PDC<00>` and replicates from
  the PDC; selecting `FARDOM` asks `FARDOM<1B>`, gets a list naming only `FARBDC`, resolves `FARBDC<20>` and
  replicates from it; no MasterAnnouncement for a remote domain.
- `netbios_resolver_test.c`: an LMHOSTS `"OFFICE         \0x1b"` line answers `<OFFICE><1B>` and not `<1C>`.
- `terminal_commands_test.c`: `NET LOGON` sends `CIUKI_NETWORK_DOMAIN_LOGON` with the workstation and prints the
  logon script.

### Runtime checks proposed for fx-area-selftest (not added to `config/area-selftest.lst`)

The manifest belongs to fx-area-selftest and a check without a domain controller would prove nothing. With a
Samba controller on the test segment (`domain logons = yes`, `logon script = %U.bat`, `domain master = yes`,
`msdfs root = yes` on a share with a link to another share of the same server):
`net logon <user> <password> /DOMAIN:<dom>` must print "Logon script: \\<pdc>\NETLOGON\<user>.bat"; `dir
\\<pdc>\<dfsroot>\<link>` must list the target share; the browse cache must contain the PDC's domain-wide list
after 12 minutes as segment master. NW-6 can then drop `gap=no_runtime_check_yet`.

### Not done in round 3

- **NW-9 WAB** (unchanged reason): `IWABObject::VCardCreate/VCardRetrieve/Import/Backup` need the vCard and binary
  `.wab` code of `apps/mail/wab.c` inside the freestanding wab32.dll (no libc: `snprintf`, `malloc`, `strcasecmp`,
  `mime_qp_decode`, the people store). Plan: move the format half of `wab.c` (readers, writers, field table, about
  420 lines) into `apps/mail/wab_format.c` over a small `wab_port.h` (string, allocation and output hooks that the
  app maps to libc and wab32 to `wab_heap`/`wab_bytes_*`), have both build it, then implement the four methods and
  named properties on the existing bag; the dialogs (Address, Details, NewEntry, Find, VCardDisplay) are a separate
  step on the Win32 dialog templates. Not started this round, to keep the round's changes reviewable.
- **NW-1**, **NW-8**, **NW-11**: as in the table.

## Round 4 (2026-11-19, `date -Is` returned `2026-11-19T19:27:48+01:00`; lane g61netr3, the lead's network round 3; base `4af545e25`)

| Row | Before (round 3) | After (round 4) | Status |
| --- | --- | --- | --- |
| NW-9 | wab32.dll without dialogs, vCard methods, Import, named properties; formats only inside Mail and News | formats split into the libc-free `apps/mail/wab_format.c` (Mail and wab32.dll build the same code); VCardCreate, VCardRetrieve (file and stream), Import of a binary .wab (by name or through the Open dialog), Backup as documented; GetIDsFromNames/GetNamesFromIDs with a stored id map and named values saved with the contact; a WAB_PARAM .wab file seeds the program's store; Details, NewEntry, VCardDisplay, Address and Find dialogs | partial: .wab distribution lists, vCard X- named properties, NetMeeting/Digital IDs tabs, RecipOptions/LDAPUrl, Import progress window, stable entry ids |
| NW-1 | runtime check `kernel.network.nic` only | `kernel.network.dhcp`, `cp.network`, `cp.devices` also name NW-1 | partial: NDIS by ND13 (exact-hash evidence) |
| NW-8 | runtime check on `about:blank` only | `browser.local_page` (authored local document) and `cp.internet` | partial: runtime evidence pending |
| NW-11 | runtime check `acc.dcc` only | `net.dialup` (Dial-Up Networking folder) and `cp.modems` | partial: peer qualification |
| NW-6, NW-12 | decision A, other-server DFS, no runtime check | not changed (no domain controller on the trial segment; see "Runtime checks proposed" of round 3) | partial |

### Sources (round 4)

- Microsoft Learn, WAB reference (legacy): IWABObject::VCardCreate ("The complete file name must be specified. If
  the file already exists, it will be overwritten."), VCardRetrieve (WAB_VCARD_FILE: path; WAB_VCARD_STREAM: "the full
  contents of the Vcard"), Import ("Imports a .wab file into the user's Address Book"; WABIMPORTPARAM; NULL file name
  "to cause a FileOpen dialog box to open"; MAPI_DIALOG "a dialog box with a progress bar"), Backup ("This method is not
  implemented."), VCardDisplay, Find, IAddrBook::Address/Details/NewEntry ("Not supported ... must be NULL" for the
  Details button callback), "Importing and Exporting Named Properties Through vCards" (PT_TSTRING only, registry
  `HKLM\Software\Microsoft\WAB\WAB4\NamedVCardProps`).
  https://learn.microsoft.com/en-us/windows/win32/api/wabapi/nf-wabapi-iwabobject-vcardcreate (and the sibling pages),
  https://learn.microsoft.com/en-us/previous-versions/windows/desktop/wab/-wab-vcardprops
- mingw-w64 `wabapi.h` (WAB_VCARD_FILE 0, WAB_VCARD_STREAM 1, WABIMPORTPARAM members, IWABObject vtable order),
  `wabdefs.h` (ADRPARM members); Wine 10.0 `include/mapidefs.h` (MAPINAMEID, MNID_ID/MNID_STRING, MAPI_CREATE 2),
  `include/mapi.h` (MAPI_DIALOG 8). Upstream code: Wine 10.0 has no wab32 (checked `dlls/`), so there is no upstream
  WAB dialog or method code to port; the formats are Mail and News's own (fx-bc-net7), now shared.

### Decisions and implementation (round 4)

22. **Format split.** `apps/mail/wab_format.[ch]`: binary .wab reader, vCard/LDIF/CSV readers and writers, field table
    and MAPI ids, over three link-time port functions (`wab_port_alloc/free/charset`); Mail maps them to libc and
    `mime_charset_utf8`, wab32.dll (`sdk/win32/wab32/format.c`) to its heap and `wab_charset_builtin` (the same
    conversion). `struct wab_contact` gains `other`: stored keys the format does not interpret (named properties) are
    carried through native edits. The QP decoder now terminates the line before its soft-break scan (the old code
    could read the previous line's bytes).
23. **IWABObject methods** (`sdk/win32/wab32/vcard.c`, `wab32.c`): VCardCreate writes the IMailUser's properties
    (ours or another provider's, through GetProps) as vCard 2.1; VCardRetrieve returns a new unsaved MailUser
    (SaveChanges adds it), MAPI_E_INVALID_PARAMETER for text without a card; Import reads only the binary .wab format,
    adds under the profile lock and skips same name+address; MAPI_DIALOG is accepted and shows no progress window;
    Backup stays MAPI_E_NO_SUPPORT as documented.
24. **Named properties**: `<book>\names.tsv` ("CiukiOS Address Book Names 1", id, GUID bytes, i|s, number or UTF-8
    name; at most 512, ids 0x8000-0xFFFE, string names case-sensitive as in MAPI); values of named PT_UNICODE/PT_LONG
    properties are stored as `x8000=`/`l8001=` keys in the contact record. WABCreateIProp objects have no names
    (MAPI_E_NO_SUPPORT).
25. **Dialogs** (`sdk/win32/wab32/dialogs.c`): in-memory templates on USER's DialogBoxIndirectParamA and comctl32
    PropertySheetA (as tapi32), comdlg32 GetOpenFileNameA loaded on use (as gdi32's Print to File); English/Italian
    through `W32_TEXT`. Imports grow to user32 and comctl32 (`scripts/win32/wab32.py` route table).
26. **WAB_PARAM .wab file**: the program's private store (`<file>.ciukiwab`) is seeded once from the file's contacts;
    the .wab itself is never written.
27. **Self-test** (`config/area-selftest.lst`): `browser.local_page`, `net.dialup`, `net.wab32` (WABCLIENT.EXE, no
    crash), NW-1 added to `kernel.network.dhcp`, `cp.network`, `cp.devices`; NW-8 to `cp.internet`; NW-11 to
    `cp.modems`. No kernel self-test check was added: the check table is pinned by the fx-selftest fixtures and the
    acceptance list.

### Host evidence (round 4)

- `tests/host/win32/wab/test_wab32.py` `test_methods_and_dialogs` (new): NewEntry, Details (edit, default address,
  cancel), named properties (MAPI_CREATE, PT_ERROR + MAPI_W_ERRORS_RETURNED, GetNamesFromIDs, values after reopen and
  after the dialog), VCardCreate/VCardRetrieve (file, stream, not a card, missing file), VCardDisplay (read-only, Add
  once), Address (typed filter, To/Cc wells, New Contact from inside, ADRLIST with PR_RECIPIENT_TYPE and entry ids),
  Find People, Import (by name, again, through the Open dialog, cancel, short cbSize), Backup, WAB_PARAM .wab seeding;
  the store is then read with the native Address Book code. ASan/UBSan with leak detection. The PE test checks the
  user32/comctl32 imports against the builtins.
- `tests/host/net/mail_news_test.c`: named values survive `wab_from_people`/`wab_to_people`.
