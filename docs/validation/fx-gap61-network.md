# fx-gap61 G2 network: NW-1, NW-6, NW-9, NW-10, NW-11, NW-12, NW-13, SS-2

Lane `g61network` of `docs/directives/fx-gap61.md`, method `docs/directives/fx-areas.md`.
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
