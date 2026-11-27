# Windows NT domain logon and DFS in the SMB client (fx-gap61 G2 round 2, NW-6 / NW-12)

Status 2026-11-19: the domain validation primitive (`NET LOGON`) and the DFS referral client are implemented and
host-tested; two integration steps need a lead decision because they cross a security boundary (this note is the
review package for them). Nothing here changes the logon coordinator, the ACCOUNT service or a syscall.

## Sources

- Windows 98 Resource Kit (`build/rskt`): `wrkc18_2.htm` ("Logging on to Windows 98": the Domain box appears only
  when the computer logs on to a Windows NT domain; "After the user name and password pair are validated by the
  network server, the user is allowed to use resources on the network. If the user is not validated, the user
  cannot gain access to network resources"; policies "Log On To Windows NT" and "Display Domain Logon
  Validation"; the logon script runs at start-up or at the network logon), `wrkc16_4.htm` (Client for Microsoft
  Networks: Log on to Windows NT domain, Quick logon / Logon and restore), `wrkappf_2.htm` (LMHOSTS `#DOM`).
- Domain controller discovery: NetBIOS name `<domain><1C>` (RFC 1001/1002 group name of the domain controllers;
  CiukiOS resolves it through WINS, broadcast and LMHOSTS `#DOM` in the Windows 98 h-node order, `ciuki_netbios_resolve`).
- Validation: an NTLMv2 SMB session setup with the account and domain, then a tree connect to the controller's
  `IPC$` share, the way Samba's client libraries and `smbclient -U domain\user` check credentials
  ([MS-NLMP] 3.3.2 NTOWFv2, [MS-CIFS] 2.2.4.53 SESSION_SETUP_ANDX, 2.2.4.55 TREE_CONNECT_ANDX). Success proves the
  controller accepted the password; `STATUS_LOGON_FAILURE` family answers map to a wrong password.
- DFS: [MS-DFSC] 2.2.2 REQ_GET_DFS_REFERRAL, 2.2.4 RESP_GET_DFS_REFERRAL, 2.2.5.1-2.2.5.4 referral entries, 3.1.4.1
  step 8 and 3.1.5.1 (STATUS_PATH_NOT_COVERED), 1.5.1/2.1 (TRANS2_GET_DFS_REFERRAL 0x0010, CAP_DFS 0x00001000,
  SMB_SHARE_IS_IN_DFS 0x0002, SMB_FLAGS2_DFS 0x1000); text read from the Microsoft protocol document of 2024-09-16.

## Implemented

1. **`NET LOGON user [password] /DOMAIN:name [/YES] [/SAVEPW:NO]`** (Terminal, `apps/terminal/network_use.inc`; also
   `domain\user`). It resolves `<domain><1C>`, makes the existing device-less `CIUKI_NETWORK_MAP` (letter 0) to
   `\\<controller>\IPC$` for the user, closes it at once and saves nothing. Results: validated; "The domain password you
   supplied is not correct." (server refused: `-EACCES`); "No domain server was available to validate your
   password." (no controller, no connection, any other failure). The English wording follows the Windows 9x logon
   messages from memory; the Resource Kit does not quote them (recorded as unverified).
2. **DFS referral client** in the shared SMB1 client (`apps/files/smb_client.c`): on a CAP_DFS server a tree
   connect answered with SMB_SHARE_IS_IN_DFS turns on `SMB_FLAGS2_DFS` and the `\server\share\path` form of every
   name; STATUS_PATH_NOT_COVERED is `-EXDEV`; `smb_dfs_referral()` sends TRANS2_GET_DFS_REFERRAL (MaxReferralLevel 3,
   Unicode path) and parses version 1-3 (4 has the version 3 layout) responses with PathConsumed in **bytes**, joins
   the unconsumed rest of the request to each target, skips NameListReferral entries, keeps at most four targets
   and refuses (poisoning the stream) every malformed or non-`\\server\share` answer.

## Decisions needed (security boundary)

### A. Automatic validation at logon (the row's remaining part)

Client for Microsoft Networks with "Log on to Windows NT domain" validates the typed password at logon. In
CiukiOS the typed secret travels UI -> coordinator -> ACCOUNT service in the version 3 `SUBMIT_AUTH` body
(`apps/logon/logon_proto.h`, `LGN_SUBMIT_BYTES`); the coordinator wipes it after relaying and neither side keeps it.
The only place that sees the plaintext after local verification is the ACCOUNT service. Proposal for review:

- hook: ACCOUNT service, after a successful local LOGON (action 2) only, and only when the network policy
  (`ciuki_network_admin2`: Client for Microsoft Networks installed, primary logon = client, LOGON_DOMAIN with a
  domain) says so; a SYSTEM-only request to the kernel with (session, domain, user, secret) that runs the
  `NET LOGON` sequence inside the kernel network provider and wipes the copy; the answer is a notice the logon UI
  shows once ("No domain server..." / "password ... not correct" / the policy "Display Domain Logon Validation");
- failure never blocks or alters the local logon; Windows 98 continues without network access;
- network I/O is bounded (the transport deadline of the SMB provider, one controller at a time, at most three) and
  never on the logon coordinator's thread; the request returns immediately and the result is polled;
- no name or password in the serial log lines (sec-user-06: action and status only);
- Logon and restore (`LOGON_RESTORE`) runs only after a successful validation when the domain option is set
  (Windows 98: without validation there is no network access);
- logon script from `NETLOGON`: Windows 98 reads the script path from the domain account (RAP NetUserGetInfo); the
  RAP client has resource and server enumeration only. Not implemented.

This is a new syscall operation and a new message of the logon notice channel, so it is left for the lead's
security review rather than added blind (no QEMU in this lane).

### B. DFS in the redirector (`src/kernel/fs/network_smb.c`)

The client part is complete; following a link needs a second connection (another share, often another server) and
therefore the user's credentials again. Today a connection keeps no password after session setup (a documented
property that `smb_vfs_test` checks). Options: (1) retain the password in the connection while a DFS tree is mapped
and wipe it at disconnect; (2) retain only the NT hash; (3) follow only links that stay on the same server
(a new tree on the existing session, no password) and refuse the rest with `-EACCES`. Recommendation: (3) first,
then (1) behind the password-list option. Until decided, `-EXDEV` reaches the caller as a failed open.

## Evidence

`tests/host/net/smb_client_test.c` (`dfs_tests`: flags, full-path names, `-EXDEV`, v1/v2/v3 responses, name-list
entries, seven damaged-response cases under ASan/UBSan), `tests/host/net/terminal_commands_test.c` (NET LOGON: both
name forms, wrong password, no controller, connection failure, syntax). Runtime: a Windows NT or Samba domain
controller and a Samba `msdfs root = yes` share are needed (lead).

## Round 3 (fx-gap61 G2, 2026-11-19, `date -Is` 2026-11-19T18:27:57+01:00)

### B implemented as option 3 (same-server links)

The redirector (`src/kernel/fs/network_smb.c`) now follows DFS links, choosing the option this note recommended
first because it needs no credential: a request that returns `-EXDEV` (STATUS_PATH_NOT_COVERED) asks the server for
a referral over its `IPC$` tree **on the already authenticated session** (MS-DFSC 3.1.4.1: the referral goes to the
DFS root server's IPC$), and a target on the same server (server name compared case-insensitively with the mapped
one) becomes a further tree of that session through a TREE_CONNECT_ANDX without password (user-level security only;
MS-CIFS 2.2.4.55.1). Targets are tried in referral order (replica failover); a link whose every target is on another
server is refused with `-EACCES` and nothing is sent to that server. The link prefix (`PathConsumed`, now returned as
`smb_dfs.consumed`) must end on a component boundary and make progress, or the answer is a protocol violation and
the connection is retired. Followed links (four per connection) live as long as the connection; file handles opened
under a link carry its slot in bits 16-23 of the provider file id, so read/write/close/lock/flush/truncate/metadata
go to the right tree; a rename across a link boundary is `-EXDEV` (cross-device), as on Windows. A link inside a
followed link is followed the same way (nested trees). Option (1)/(2) (other servers) still needs the lead's
decision; nothing here retains a password.

### The Windows 9x logon record (part of A, usable now by NET LOGON)

Windows 9x learns the logon script from the controller's LAN Manager call NetWkstaUserLogon (RAP opcode 132,
descriptors `OOWb54WrLh` / `WB21BWDWWDDDDDDDzzzD`, level 1). The layout was cross-checked with Samba's server
(`source3/smbd/lanman.c`, `api_WWkstaUserLogon`, branch `v4-0-stable`) and client (`source3/libsmb/clirap.c`,
`cli_NetWkstaUserLogon`); Samba is GPLv3, so only the wire facts are used, the code is independent. The script
path is relative to the controller's NETLOGON share (KB Q150800 for Win95/98 domain logon, Resource Kit
`wrkc18_2.htm`). New:

- `smb_wksta_user_logon()` (shared SMB client): request with name and workstation in upper case and no password in
  the parameter block; reply strings by converter-relative pointers, ASCII only; status 5/86/1326/2221 = `-EACCES`;
  short records, pointers outside the data, unterminated names or unknown privileges poison the session.
- `smb_logon_script_unc()`: `\\controller\NETLOGON\<script>` only for relative paths below NETLOGON (no drive, UNC,
  rooted path, `.`/`..`, empty component or wildcard).
- `CIUKI_NETWORK_DOMAIN_LOGON` (13, `struct ciuki_network_mapping`): the caller's own credentials, one session on
  `\\controller\IPC$` (the session setup is the validation), NetWkstaUserLogon, disconnect; returns the script UNC
  and the privilege (0xFFFFFFFF when a controller validated the session but does not implement the call). Same
  privilege as `CIUKI_NETWORK_MAP`: no new authority, nothing kept.
- Terminal `NET LOGON` uses it and prints "Logon script: \\PDC\NETLOGON\...". It does not run the script (decision).

Decision A (the automatic step after the local logon, run by the ACCOUNT service) is unchanged: it would issue the
same `CIUKI_NETWORK_DOMAIN_LOGON` and then run the script; that is still for the lead's security review.

### #DOM Browser (NW-6)

The Browser half of LMHOSTS `#DOM` is the domain master browser `<domain>[0x1B]` (MS-BRWS 2.1.1.1; KB Q150800: a
Windows 95/98 segment master browser needs `"domain         \0x1b" #PRE` to find the PDC, which it uses to send its
list to and get the domain list from). `apps/netshare` now does both Windows 98 uses: as the segment's local master
it resolves `<workgroup><1B>` every 12 minutes (MS-BRWS 3.3.2 timers), sends GetBackupListRequest to it (2.2.4),
answers its GetBackupListResponse (2.2.5) with a MasterAnnouncement to `<PDC>[0x00]` (2.2.8, 3.3.6) and pulls the
domain-wide server and domain lists with NetServerEnum2 (the existing replication client); and when Network
Neighborhood selects a domain no local master announces, it asks `<domain>[0x1B]` (MS-BRWS 3.1.6) and replicates from
the responder or from the backup browser it names (resolved as `<name>[0x20]`). The h-node lookup (WINS, broadcast,
LMHOSTS with explicit 16th characters, `#PRE`) runs on a worker thread so file service never waits on it.
