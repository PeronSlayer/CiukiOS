# fx-bc nw3: NetBIOS for programs and games, network passwords and volume space

Lane `nw3` of `docs/directives/fx-bc-round7.md` (rules: `fx-bc.md`), inventory
rows NW-13 and FM-36. Recorded after `date -Is` returned
`2026-11-10T23:34:46+01:00`; base revision `571800816`. Host evidence only:
QEMU and hardware checks are listed at the end for the lead.

## Sources consulted

Primary documentation and specifications:

- Microsoft, [Netbios function](https://learn.microsoft.com/en-us/windows/win32/api/nb30/nf-nb30-netbios)
  and [NCB structure](https://learn.microsoft.com/en-us/windows/win32/api/nb30/ns-nb30-ncb):
  command set, return codes, ASYNCH semantics (`ncb_retcode`/`ncb_cmd_cplt` =
  NRC_PENDING, event reset on acceptance and set on completion, `ncb_post`),
  `ncb_event` without ASYNCH or together with `ncb_post` is NRC_ILLCMD,
  NCBRESET (`ncb_lsn`, `ncb_callname[0]` sessions, `[2]` names, `[3]`
  NAME_NUMBER_1), NCBCANCEL naming its target through `ncb_buffer`, name
  number 1 and 2..254, `ncb_rto`/`ncb_sto` in 500 ms units.
- [RFC 1001](https://www.rfc-editor.org/rfc/rfc1001) and
  [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002): first-level name
  encoding with scope (RFC 1001 14.1), name registration/defence/release/
  refresh/query/node status packets (RFC 1002 4.2), B-node registration retry
  (250 ms x 3, section 6), the datagram service header and DIRECT_UNIQUE /
  DIRECT_GROUP / BROADCAST types (4.4), and the session service: request,
  positive/negative responses with their error codes 0x80..0x83/0x8F, SESSION
  RETARGET (4.3.5), message framing with the 17-bit length and keep-alive.
- Ralf Brown's interrupt list, [INT 5Ch NetBIOS](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-6395.htm):
  ES:BX -> 64-byte real-mode NCB, AL = status, the field offsets, bit 7 =
  no-wait, FFh = command pending.
- Microsoft KB [Q62562](https://jeffpar.github.io/kbarchive/kb/062/Q62562):
  the DOS NetBIOS post routine is an `interrupt far` routine entered with
  ES:BX -> the completed NCB (so it ends with IRET).
- Windows 98 Resource Kit (owner's read-only extraction, `build/rskt`):
  `wrkc31_9.htm` (MSTCP NodeType: b/p/m/h-node, h-node = "WINS, then
  broadcast"; BcastNameQueryCount 3, BcastQueryTimeout 750 ms,
  NameSrvQueryCount 3, NameSrvQueryTimeout 750 ms), `wrkappf.htm` (LMHOSTS is
  used when WINS cannot resolve the name), `wrkc18_2.htm` (password caching:
  "Save this password in your password list", the user then sees no network
  prompt).
- Microsoft [WNetAddConnection3](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetaddconnection3a)
  flags: CONNECT_INTERACTIVE "may interact with the user for authentication";
  "if the connection fails because of an invalid password and the
  CONNECT_INTERACTIVE value is set ... the function displays a dialog box
  asking the user to type the password"; CONNECT_PROMPT does not use default
  user names or passwords without offering an alternative.
- MS-CIFS 2.2.6.4 TRANS2_QUERY_FS_INFORMATION (subcommand 3, through the
  [command index](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/990c096a-110d-4614-ae4a-b850f532616f))
  and its information levels: [SMB_INFO_ALLOCATION](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/194f7dd3-a019-4789-a70c-b28e029e6409)
  (1: idFileSystem, cSectorUnit, cUnit, cUnitAvailable, cbSector),
  SMB_INFO_VOLUME (2), SMB_QUERY_FS_VOLUME_INFO (0x102),
  SMB_QUERY_FS_SIZE_INFO (0x103) and SMB_QUERY_FS_ATTRIBUTE_INFO (0x105); the
  NT levels require CAP_NT_SMBS. The level numbers match Samba's `trans2.h`.

Upstream source read (Wine 10.0, local `build/external/wine-10.0`):
`dlls/netapi32/netbios.c` (Netbios front end: ENUM, RESET, CANCEL rules,
ASYNCH on a worker thread that calls the post routine or sets the event),
`dlls/netapi32/nbt.c` (ADAPTER_STATUS fields: rev_major 3, adapter_type 0xFE,
remote NODE STATUS name flags; FIND_NAME_BUFFER address placement),
`dlls/mpr/pwcache.c` (WNetCachePassword family: resource bytes, type byte,
PASSWORD_CACHE_ENTRY). Samba `nmbd` was not consulted; the name defence and
answer rules follow RFC 1002 directly.

## Repository comparison

- No Netbios API existed: no netapi32 builtin, no INT 5Ch handler (the ROM
  stub for vector 5Ch answered CF/AH=86h), no NetBIOS session or datagram
  service for programs. `apps/netshare` (nw2) owns UDP 137/138 and TCP 139 for
  file and printer sharing, answers only its own names, and refused any other
  called name with 0x83/0x82.
- `sdk/libciuki/names.c` resolved LMHOSTS first, then broadcast; it had no
  WINS. The kernel SMB transport (`net/network_tcp.c`) already queried the
  configured/DHCP WINS servers before broadcast.
- FM-36: `W32_F_DISK` answered DRIVE_REMOTE with ERROR_NOT_SUPPORTED for
  space and volume data; the unified DOS IFS had no space answer for a
  redirected letter (no DPB); the SMB client had no FS-information query.
  Files prompted only for remembered drive letters; MPR's CONNECT_INTERACTIVE
  always showed the dialog; no password list existed (nw1 decision: passwords
  never saved).

## Decisions

1. **One machine NetBIOS engine in the kernel** (`src/kernel/net/netbios.c`,
   transport-agnostic, host-tested), run on the lwIP tcpip thread by
   `net/netbios_runtime.c`. As Windows 9x VNETBIOS over VNBT, Win32 programs
   and every DOS VM share one LANA 0 and one name table. Each caller is an
   environment (a Win32 process's `/dev/net` description, or one DOS VM): its
   commands are cancelled, sessions aborted and names released when it ends.
   Adding a name held by another environment (unique, or unique vs group) is
   NRC_DUPNAME ("duplicate name in local name table"). Environments are
   created on first use with default limits (16 sessions, 16 names) instead of
   NRC_ENVNOTDEF, for programs written for Windows 9x that never reset.
2. **Ports.** The sharing server keeps 137/138/139. The engine reads name and
   datagram packets in lwIP's IP input hook, before UDP demultiplexing, lets
   them through to the server's sockets, and consumes them only when no socket
   is bound (no port-unreachable). It sends from 137/138 through unbound send-
   only PCBs. It never answers a unicast query for a name it does not hold,
   and stays silent on node-status requests while the server answers them.
   Sessions: the engine listens on TCP 7139 (`CIUKI_NETBIOS_RETARGET_PORT`)
   and on 139 while no socket wants it (a socket binding 139 makes it yield);
   the sharing server answers any called name other than its own `<20>` name
   or `*SMBSERVER` with RFC 1002 SESSION RETARGET to that port on the same
   address. The engine's own CALL follows up to three retargets.
3. **Name service.** H-node when WINS servers are configured (explicit or
   DHCP option 44), as the directive orders; B-node otherwise. Registration:
   WINS unicast (3 x 750 ms per server; WACK extends; ACT_ERR/CFT_ERR is
   NRC_INUSE), else three broadcasts at 250 ms; refresh at TTL/2; release on
   delete. Query: WINS (NAM_ERR falls through), then three broadcasts at
   750 ms, then the SDK resolver reads LMHOSTS. Answers are cached for ten
   minutes. Note for the lead: the Resource Kit says Windows 98 runs m-node
   (broadcast, then WINS) when DHCP supplies WINS without a node type; the
   engine follows the directive's H-node order in both cases.
4. **Commands.** ADDNAME/ADDGRNAME/DELNAME (NRC_ACTSES while sessions live),
   CALL/LISTEN (local sessions between local names, as VNETBIOS; `*`
   callers), SEND/SENDNA/CHAINSEND/CHAINSENDNA (65535 / 131070 bytes),
   RECV (NRC_INCOMP keeps the rest), RECVANY (by name number or FFh), HANGUP
   (waits for queued sends, then closes), DGSEND/DGRECV/DGSENDBC/DGRECVBC
   (512 bytes; every pending broadcast receive gets a copy; unmatched
   datagrams are dropped), ASTAT (local or remote NODE STATUS; MAC of the
   first adapter), SSTAT, FINDNAME, ENUM, RESET, CANCEL (cancelling a send or
   hang-up aborts the session; non-cancellable targets give NRC_CANCEL;
   finished ones NRC_CANOCCR), UNLINK. Receive time-outs give NRC_CMDTMO and
   keep the session; a send time-out aborts it. Session data beyond 64 KiB
   queued closes the TCP window instead of buffering without bound.
5. **Win32** (`sdk/win32/netapi32`, `netapi32.dll`, export `Netbios`): one
   blocking `NET_NETBIOS` control per NCB on a process-lifetime `/dev/net`
   descriptor; ASYNCH commands run on a worker thread (as Wine). The kernel
   copies send data in and results out; a caught signal or a stopping process
   cancels the waiting command. ABI record `ciuki_netbios_ncb` (72 bytes).
6. **DOS** (`src/kernel/vm/dosvm_netbios.c`): the INT 5Ch ROM stub reaches the
   monitor; wait commands return in AL through a ROM poll loop (STI; INT FEh;
   JNZ; IRET) that keeps interrupts serviced and yields the CPU; no-wait
   commands return AL=0 and NCB_CMD_CPLT=FFh; completions are written back at
   the next IRQ-delivery boundary and a post routine is entered through a ROM
   trampoline (PUSHF; CALL FAR; RETF) with ES:BX -> NCB, AL = code, IF=0, in
   V86 or (for a DPMI client) through a real-mode call, like the IPX ESR
   upcall. IBM RESET: NCB_LSN = sessions. Buffers must be resident
   conventional/UMB memory. VM teardown closes the environment.
7. **SDK resolver**: `ciuki_netbios_resolve` asks the engine (local names,
   cache, WINS, broadcast; private `CIUKI_NETBIOS_RESOLVE`) and reads LMHOSTS
   last; without the control (older kernel) it broadcasts itself first.
8. **FM-36 volume space**: `smb_volume` sends TRANS2_QUERY_FS_INFORMATION
   (0x103/0x102/0x105 with CAP_NT_SMBS, else and on refusal levels 1/2), a new
   appended `np_ops.volume` and `np_volume`/`vfs_network_space` carry it to
   `W32_F_DISK` (GetDiskFreeSpace(Ex), GetVolumeInformation on mapped letters
   and UNC roots; a provider without the operation keeps the old
   ERROR_NOT_SUPPORTED) and to the unified DOS IFS (AH=36h on a redirected
   letter and the redirector's 110Ch used by 7303h; 16-bit cluster counts
   scaled as for local drives).
9. **Password list** (Windows 98 .PWL behaviour): router entries keyed by
   resource and type; MAP with `CIUKI_NETWORK_SAVE_PASSWORD` keeps an accepted
   share password; a connection without a password (restored letter, implicit
   UNC access, map without password) uses it. Loaded when the session is
   restored at logon, wiped from memory at logoff, cleared on request
   (`CACHE_REMOVE` with an empty name and type 256). Windows 98 encrypts
   USERNAME.PWL with the logon password; CiukiOS's logon never gives the
   kernel that password, so the list is stored per account under the
   SYSTEM-only `/System/Security` tree (policy SECRET), written atomically.
   MPR exports WNetCachePassword, WNetGetCachedPassword,
   WNetRemoveCachedPassword and WNetEnumCachedPasswords (Wine semantics);
   the redirector's own share entries (type 6) are never returned to
   programs, a deliberate hardening over Windows 98.
10. **Unmapped UNC prompt**: Files asks "Enter Network Password" (resource,
    user, password, domain, "Save this password in your password list",
    checked by default) when an unmapped `\\server\share` refuses access, maps
    it device-less with the save flag and opens the original folder; a
    refusal on a live connection stays an access error. MPR
    CONNECT_INTERACTIVE now connects first and prompts only on
    ERROR_ACCESS_DENIED/ERROR_INVALID_PASSWORD; CONNECT_PROMPT always prompts.
    The MPR dialog itself is unchanged (its pinned frames stay valid); it has
    no save check box.

## Host evidence

Commands (all with `nice -n 19`; ASan/UBSan with `ASAN_OPTIONS=detect_leaks=0`
where the runner does not set leak checking itself):

| Suite | Result |
| --- | --- |
| `tests/host/net/netbios_run.py` | engine (5-node simulated LAN with WINS server and retargeting 139), DOS INT 5Ch, netapi32 Netbios, SDK resolver: all PASS; 17 i686 kernel units compile |
| `python3 -m unittest tests.host.net.test_smb` | 11 tests OK (wire incl. volume levels, provider incl. password list and np_volume, MPR incl. interactive/password cache and the PE build, Files shared worker, Files UI frames, i686 target) |
| `python3 -m unittest tests.host.net.test_network_integration` | OK (Win32 drives with server space, unified DOS 36h/110Ch, all earlier modes) |
| `python3 -m unittest tests.host.net.test_netshare` | 10 tests OK (transport incl. retarget) |
| `tests/host/net/control_admin_run.py` | PASS incl. 11 i686 objects |
| `tests/host/lwip/run.py` and `--kernel` | PASS (real stack; 92 production translation units) |
| `scripts/test/host_abi_tests.sh` | PASS, 4093 checks; devctl codes distinct |
| `scripts/test/host_kernel_tests.sh --dosvm` | 24 groups, 0 failed |
| `python3 -m unittest tests.host.win32.test_kernel32` | 22 OK |
| `scripts/test/host_fs_tests.sh` | 79 groups; policy-coverage needed the NET_NETBIOS mapping, rerun OK |
| `tests.host.desktop.test_deskui` Files explorer/navigation/model | 3 OK |
| `scripts/l10n.py check` | catalogs complete (7673 strings) |
| `scripts/gen_api_reference.py --check` | current after regeneration |

New frame `network-unc-password` was rendered through the real toolkit and
reviewed (legible labels, masked password, disabled resource field, checked
password-list box); the seven earlier network frames are unchanged.

Fails before the fix: the resolver fixture against the base `names.c` fails
three checks (LMHOSTS answered before WINS; no engine query); the netshare
transport retarget case gets the old 0x83/0x82 answer; the integration
`drives` mode expects success where the base returned ERROR_NOT_SUPPORTED;
the engine, DOS, netapi32, volume and password-list fixtures do not compile
against the base (no engine, `smb_volume`, `np_volume`, `np_cache_*`,
`device_less`).

## Remaining limits

- Remote node status of a CiukiOS machine lists the sharing server's names
  only while that server runs (it answers 137; the engine stays silent).
- Windows callers that ignore SESSION RETARGET cannot reach an NCB LISTEN on
  a CiukiOS machine whose sharing server is running.
- DOS NCBs must be real-mode: a DPMI program's protected-mode NCB pointer is
  not translated. Datagram fragmentation (more than 512 user bytes) is not
  supported, as NetBIOS datagrams are bounded at 512.
- The MPR prompt has no "save password" box; the list is filled from Files'
  prompt and the WNetCachePassword API.
