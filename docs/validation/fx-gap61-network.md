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
