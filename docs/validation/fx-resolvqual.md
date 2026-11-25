# fx-resolvqual — name resolution against independent DNS/WINS/DHCP peers

Recorded 2026-11-25 (`date -Is` 2026-11-25T01:09:14+01:00). Host evidence
only: no QEMU, no image build, no hardware. The implementer report with exact
commands and exit codes is `build/codex/fx-resolvqual-report.md` (ignored
build output; a copy is `build/codex/resolvqual-report.md`). Integration base
16abb7aef.

## Peers and isolation

- **Independent peers.** dnsmasq 2.93 from the host distribution: the DHCP
  server and the first DNS server (10.78.0.1), and a second DNS server
  (10.78.0.3). Samba nmbd 4.25.1: a WINS server (10.78.0.2, `wins support =
  yes`, static `wins.dat` records DUALNAME<00>/<20> -> 10.78.0.71 and
  WINSONLY<00>/<20> -> 10.78.0.72) and a broadcast-only NetBIOS node
  (10.78.0.4, netbios name DUALNAME, alias BCASTONLY, no WINS). nmbd is the
  distribution's own package `samba-2:4.25.1-1.1-x86_64_v4.pkg.tar.zst`
  (CachyOS `cachyos-extra-znver4`), downloaded into
  `build/downloads/samba-host/` and extracted there, not installed; SHA-256
  `0a671a62bbb31b3c1f854ecbfda2214ce9505ae8e961d356d32f5a3d71fbd248`, equal
  to `%SHA256SUM%` in the host's pacman sync database (as fx-peerqual).
  10.78.0.8 and 10.78.0.9 are addresses with no host (silent DNS servers).
- **Isolation.** One unprivileged user + mount + network namespace
  (`unshare --map-root-user --map-auto --setgroups allow -nm`). In it a
  bridge joins the CiukiOS TAP device and one veth end per peer; each peer
  has its own network namespace, each nmbd its own mount namespace with a
  private `/run` (nmbd's compiled-in `/run/samba` sockets). The work folder
  is bind-mounted on `/mnt` so that Samba's messaging sockets fit `sun_path`.
  The host's network services, `/run`, `/etc` and Samba installation are not
  touched. The test skips without dnsmasq, nmbd, nmblookup, the namespace
  tools or `/dev/net/tun`.
- **CiukiOS side, production code** (`tests/host/lwip/resolvqual_build.py`,
  ASan/UBSan): the pinned lwIP 2.2.1 with the CiukiOS patches; the Ethernet
  port, DHCP client and DNS server wiring (`src/kernel/net/lwip/stack.c`);
  the kernel resolver `net_resolve` / `net_resolve_query`
  (`src/kernel/net/lwip/sockets.c`); the settings transactions
  (`control.c`, NET_INFO); the NetBIOS engine and its lwIP binding
  (`src/kernel/net/netbios.c`, `netbios_runtime.c`: UDP 137/138 through the
  IP input hook, the DOS-VM submission path); the Win32 Winsock facade
  (`sdk/win32/offline/wsock.c`, as `stack_test.c`'s Winsock suite links it).
- **Harness code and fixtures** (`tests/host/lwip/resolvqual_test.c`,
  `resolvqual_posix.c`, `tests/host/net/test_resolvqual.py`): the process and
  descriptor model of `stack_test.c`; `network_name_policy_node` is a copy of
  `src/kernel/fs/network_runtime.c` with the machine VFS router replaced by
  the three Network-applet WINS fields; the NIC layer's interface count for
  NET_INFO; the settings folder (`/system/settings/...`, `D:` as `/mnt/d`)
  is a host folder matched case-insensitively as FAT. NetBIOS requests go
  through `netbios_vm_submit` (the DOS INT 5Ch path) instead of
  `netbios_user` (the `/dev/net` copy-in/out), which this model does not
  link. The native libc resolver (`sdk/libciuki/netdb.c`, `names.c`) and
  the kernel SMB provider's NBNS loop (`network_tcp.c`) are not linked
  (unit and compile evidence only).

## Primary sources

- Windows 98 Resource Kit (read-only extraction
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`): `wrkc15_3.htm` ("Using DNS
  for Name Resolution": up to three DNS servers, "If no response is
  received, Windows 98 goes to the second server in the list"; "If Windows 98
  attempts to check a host name with the first server and receives a message
  that the host name is not recognized, the system does not try the second
  DNS server"; the domain name "is appended to your query" for short names;
  Domain Suffix Search Order of up to five suffixes; WINS: b/p/m/h node
  types, "If WINS is enabled ... h-node by default"; up to twelve WINS
  servers); `wrkc31_9.htm` (MSTCP `BcastNameQueryCount` 3,
  `BcastQueryTimeout` 750, `NameSrvQueryCount` 3, `NameSrvQueryTimeout` 750,
  `CacheTimeout` 360,000 ms, `NodeType` and the "Changing TCP/IP Node Types"
  table; ServiceProvider `LocalPriority` 499, `HostsPriority` 500,
  `DNSPriority` 2000, `NetbtPriority` 2001); `wrkappf_2.htm` (LMHOSTS
  `#PRE`, `#DOM`, `#INCLUDE`, `#BEGIN_ALTERNATE`/`#END_ALTERNATE`, `\0xnn`).
  The directive's "chapter 17 TCP/IP" is chapter 15 in this edition.
- Microsoft KB 172218, "Microsoft TCP/IP Host Name Resolution Order"
  (https://jeffpar.github.io/kbarchive/kb/172/Q172218/): own name, HOSTS,
  DNS, then NetBIOS as a backup.
- Microsoft KB 119493, "NetBIOS over TCP/IP Name Resolution and WINS"
  (https://jeffpar.github.io/kbarchive/kb/119/Q119493/): m-node "first uses
  b-node and then p-node"; h-node order local name, cache, WINS, broadcast,
  LMHOSTS, then HOSTS/DNS.
- Microsoft KB 121005, "DHCP Options Supported by Clients"
  (https://jeffpar.github.io/kbarchive/kb/121/Q121005/): Windows 95 uses
  options 1, 3, 6, 15, 44, 46, 47, 51, 58, 59.
- Microsoft KB 216249 (https://jeffpar.github.io/kbarchive/kb/216/Q216249):
  "Secondary servers are queried only if no response is received from the
  primary server"; Windows 95 Resource Kit, "Using DNS for Name Resolution"
  (https://techshelps.github.io/MSDN/DNWIN95/HTML/S63FA.HTM): the local
  domain is appended to short names, then the Domain Suffix list.
- Microsoft Learn: `hostent`
  (https://learn.microsoft.com/en-us/windows/win32/api/winsock2/ns-winsock2-hostent:
  h_name "the Fully Qualified Domain Name (FQDN) that caused the server to
  return a reply. If using a local hosts file, it is the first entry after
  the IPv4 address"), `gethostbyname`, `gethostbyaddr` ("capable of returning
  a NetBIOS name"), `gethostname`.
- RFC 2131 3.1, 4.4.5 (T1 0.5 and T2 0.875 of the lease), 4.4.6
  (DHCPRELEASE); RFC 2132 3.3, 3.5, 3.8, 3.17 (option 15), 8.5 (44), 8.7
  (46: 1 B, 2 P, 4 M, 8 H), 8.8 (47), 9.2, 9.11/9.12 (58/59); RFC 1034 3.6.2
  (CNAME), 5.3.3; RFC 1035 3.5 (IN-ADDR.ARPA), 4.1.1 (RCODE 3 Name Error);
  RFC 1001 10.1-10.3 (B, P, M nodes), 15.1.2; RFC 1002 4.2.12-4.2.14 (name
  query, positive and NEGATIVE NAME QUERY RESPONSE: RR_TYPE NULL 0x000A, TTL
  0, RDLENGTH 0), 4.2.17/4.2.18 (node status).
- Samba 4.25.1 source, `source3/nmbd/nmbd_winsserver.c`
  `send_wins_name_query_response` and `nmbd_packets.c`
  `reply_netbios_packet` (WINS_QUERY with an error RCODE: `rr_type =
  RR_TYPE_NULL`), fetched from
  https://raw.githubusercontent.com/samba-team/samba/samba-4.25.1/ to read
  the peer's behaviour.

## Defects found against the peers and fixed (with regressions)

1. **DHCP option 15 never requested or used** (NW-2). lwIP's parameter
   request list lacked 15, so dnsmasq never sent the domain name and short
   names went to DNS bare (dnsmasq: REFUSED). Patch 0015 requests it (KB
   121005); `stack.c` keeps it with the lease (validated RFC 1035 name) and
   `net_stack_search_domain` uses it when no domain is configured; Release
   clears it. Witnesses: parameter list, option 15 suffix, short name.
2. **A DNS Name Error failed over to the next server and was reported as a
   failure** (NW-2, NW-7). lwIP asked the next server after any error RCODE,
   against the Resource Kit, and its callback could not tell NXDOMAIN from a
   timeout, so the kernel answered status 3 (Winsock WSANO_RECOVERY 11003,
   libc EAI_FAIL). Patch 0016 adds `LWIP_HOOK_DNS_FOUND_STATUS` (1 no such
   name / no A record / no DNS server, 2 no server answered, 3 server
   failure) and ends the lookup on RCODE 3; `sockets.c` maps it to the
   resolver status (Winsock 11001 / 11002 / 11003). Witnesses: NXDOMAIN
   status 1, no query to the second server, gethostbyname/getaddrinfo 11001,
   every server silent 11002.
3. **The resolver gave up before the third DNS server** (NW-2). The kernel
   waiter's 10 s deadline cut lwIP's per-server schedule (sends at 0, 1, 2,
   4 s, given up at 7 s): the third server was never asked. The deadline is
   now `DNS_MAX_SERVERS` x 7 s + 1 s; lwIP ends the lookup first. Witness:
   two silent servers, the third answers at 14 s.
4. **The NetBIOS engine ignored WINS negative answers** (NW-13, NW-6). RFC
   1002 4.2.14 carries the NEGATIVE NAME QUERY RESPONSE RR as type NULL
   (0x000A), which nmbd sends; the engine accepted only NB (0x0020), so an
   h-node waited out three 750 ms tries on every WINS server before
   broadcasting, and a p-node took 4.5 s to fail. `netbios.c` accepts the
   NULL RR for an error RCODE. Regression: `tests/host/net/netbios_test.c`
   (the fixture now answers in the RFC layout, and once without an RR).
   The same class in the shared wire parser (`cu_name_answer` recognises
   only positive answers) is fixed with `cu_name_negative()`
   (`sdk/libciuki/name_wire.h`): the Winsock PTR lookup ends on a Name
   Error instead of asking the next DNS server, the SDK resolver's exchange
   stops on a negative answer (Name Error = ENOENT, no further DNS server),
   and the kernel SMB provider's NBNS loop moves to the node type's next
   step on a WINS negative answer. Regression: `name_wire_test.c`.
5. **NetBIOS name cache kept answers 10 minutes** (NW-13). Windows 98
   `CacheTimeout` default is 360,000 ms; `CACHE_MS` is now 360000.
   Regressions: `netbios_test.c` (cached at 359 s, asked again at 360.5 s)
   and the peer witnesses at 359 s / 361 s.
6. **Winsock looked up its own host name through DNS/NetBIOS; gethostname
   was the constant "CiukiOS"** (NW-7). KB 172218 step 1 / MSTCP
   `LocalPriority` 499: the facade now answers an adapter's configured host
   name (alone or with its domain) before HOSTS, and `gethostname` returns
   the first adapter's host name ("CiukiOS" without one).
7. **HOSTS aliases gave h_name = the queried alias** (NW-6, NW-7).
   `cu_hosts_lookup_name` returns the first name after the address, the
   official name (Microsoft Learn hostent); `gethostbyname` uses it.
8. **Winsock's LMHOSTS fallback ignored #INCLUDE** (NW-6). The facade used
   `cu_lmhosts_lookup` without an opener; it now scans with the same drive
   and UNC mapping as the native resolver (`C:\path`, `D:` under `/mnt/d`,
   `\\server\share\file` as `//server/share/file`), with
   `#BEGIN_ALTERNATE` semantics.

## Witnesses

The table is generated from `build/host/resolvqual/results.json` (this
tree) and the same harness run on the unmodified integration sources
(16abb7aef, built from `git archive HEAD` under
`build/host/resolvqual/baseline/`).

This tree: 70 witnesses, 62 PASS, 8 GAP, 0 FAIL. Integration base: 70 witnesses, 40 PASS, 7 GAP, 23 FAIL.

| Row | Witness | Result | Integration base 16abb7aef |
| --- | --- | --- | --- |
| setup | Dnsmasq version 2.93  Copyright (c) 2000-2026 Simon Kelley (DHCP 10.78.0.1, DNS 10.78.0.1 and 10.78.0.3); Version 4.25.1 WINS 10.78.0.2 (static DUALNAME/WINSONLY), broadcast node 10.78.0.4 (DUALNAME, BCASTONLY) | PASS | PASS |
| setup | CiukiOS endpoint (production stack on the TAP port) leases an address | PASS | PASS |
| NW-2 DHCP | lease from dnsmasq: address in the scope, option 1 mask 255.255.255.0, option 3 router 10.78.0.254, option 51 lease 120 s (RFC 2131 3.1, RFC 2132 3.3/3.5/9.2) | PASS | PASS |
| NW-2 DHCP | option 6: both DNS servers in order (10.78.0.1, 10.78.0.3) (RFC 2132 3.8; Resource Kit: up to three, asked in order) | PASS | PASS |
| NW-2 DHCP | parameter request list carries 1, 3, 6, 15, 44, 46, 47 (KB 121005 client options) | PASS | FAIL |
| NW-2 DHCP | option 15 domain name corp.ciuki.test becomes the DNS suffix of short names (RFC 2132 3.17; Resource Kit "To set the DNS domain name") | PASS | FAIL |
| NW-13 DHCP | options 44 (two WINS servers) and 46 (node type 8, h-node) reach the NetBIOS engine policy (RFC 2132 8.5/8.7) | PASS | PASS |
| NW-2 DHCP | option 12 host name CIUKIPC registered with the lease (dnsmasq lease file) | PASS | PASS |
| NW-2 DNS | A record: alpha.corp.ciuki.test -> 10.78.0.61 from the first server only (RFC 1035 3.4.1) | PASS | PASS |
| NW-2 DNS | CNAME: www.corp.ciuki.test (alias of alpha) -> 10.78.0.61 (RFC 1034 3.6.2) | PASS | PASS |
| NW-2 DNS | short name: alpha + DHCP domain -> alpha.corp.ciuki.test 10.78.0.61 (Resource Kit: the domain name is appended to short names) | PASS | FAIL |
| NW-2 DNS | Name Error (NXDOMAIN) from the first server: status 1 "not found", the second server is not asked (Resource Kit "Using DNS for Name Resolution"; Win95 RK; KB 216249; RFC 1035 4.1.1) | PASS | FAIL |
| NW-2 DNS | a name only the second server knows: the first server's Name Error ends the lookup (no failover on a negative answer) | PASS | FAIL |
| NW-7 Winsock | asynchronous resolver (v2 START/POLL, WSAAsyncGetHostByName path): alpha -> 10.78.0.61 | PASS | PASS |
| NW-7 Winsock | gethostbyname(alpha.corp.ciuki.test): h_name = the FQDN, address 10.78.0.61 | PASS | PASS |
| NW-7 Winsock | gethostbyname(www.corp.ciuki.test) through a CNAME: address 10.78.0.61 | PASS | PASS |
| NW-7 Winsock | gethostbyname through a CNAME: h_name is the queried alias, not the canonical name, and h_aliases is empty (Windows: h_name is the official name; lwIP returns only the address) | GAP | GAP |
| NW-7 Winsock | gethostbyname(alpha) through the DHCP suffix: address 10.78.0.61 | PASS | FAIL |
| NW-7 Winsock | gethostbyname(alpha) through the suffix: h_name stays "alpha", not the FQDN that answered (the kernel resolver does not return the queried name) | GAP | FAIL |
| NW-7 Winsock | gethostbyname of an unknown name: WSAHOST_NOT_FOUND (11001) after DNS and NetBIOS | PASS | FAIL |
| NW-7 Winsock | getaddrinfo(alpha.corp.ciuki.test, "80"): 10.78.0.61 port 80 | PASS | PASS |
| NW-7 Winsock | getaddrinfo of an unknown name: EAI_NONAME = WSAHOST_NOT_FOUND (11001) | PASS | FAIL |
| NW-7 Winsock | gethostbyaddr(10.78.0.61): PTR 61.0.78.10.in-addr.arpa -> alpha.corp.ciuki.test (RFC 1035 3.5) | PASS | PASS |
| NW-7 Winsock | getnameinfo(10.78.0.61:80): host alpha.corp.ciuki.test, service http | PASS | PASS |
| NW-7 Winsock | gethostbyaddr(10.78.0.77): the first server's Name Error ends the lookup although the second server has a PTR; fails with 11004 (WSANO_DATA 11004), one query, server 2 not asked | PASS | FAIL |
| NW-6 HOSTS | HOSTS before DNS: beta.ciuki.test -> 10.78.0.88 from HOSTS (DNS has 10.78.0.62), no DNS query (KB 172218 order: local name, HOSTS, DNS, NetBIOS) | PASS | PASS |
| NW-6 HOSTS | HOSTS alias: h_name is the first name after the address (beta.ciuki.test; Microsoft Learn hostent) | PASS | FAIL |
| NW-7 Winsock | own host name first: gethostbyname(ciukipc) -> 10.78.0.125 without DNS or NetBIOS traffic (KB 172218 step 1) | PASS | FAIL |
| NW-7 Winsock | own FQDN (host name + DHCP domain) is the local name too | PASS | PASS |
| NW-7 Winsock | gethostname: the configured host name CIUKIPC (Microsoft Learn gethostname) | PASS | FAIL |
| NW-4 DHCP | T1 renewal: dnsmasq T1 60 s (option 58); lwIP renews with DHCPREQUEST for 10.78.0.125 and the ACK restarts the lease (RFC 2131 4.4.5) | PASS | PASS |
| NW-4 WinIPCfg | Renew: DHCPREQUEST/ACK for the same address at once | PASS | PASS |
| NW-4 WinIPCfg | Release: DHCPRELEASE reaches dnsmasq, the lease file drops the address, the adapter has no address, DNS suffix and DHCP WINS servers (RFC 2131 4.4.6) | PASS | PASS |
| NW-4 WinIPCfg | Renew after Release acquires a lease again (DISCOVER/OFFER/REQUEST/ACK) | PASS | PASS |
| NW-13 h-node | DUALNAME<20> from WINS (10.78.0.71), WINS asked first, no broadcast (KB 119493: h-node tries the WINS server, then broadcast) | PASS | PASS |
| NW-13 cache | the answer is in the name cache: the second query sends nothing (KB 119493 step 2) | PASS | PASS |
| NW-13 h-node | BCASTONLY<20>: WINS negative answer, then broadcast -> 10.78.0.4 | PASS | FAIL |
| NW-13 h-node | unknown name: WINS (negative), three broadcasts at 750 ms, then failure (BcastNameQueryCount 3, BcastQueryTimeout 750) | PASS | FAIL |
| NW-13 WINS | NCB ADDNAME CIUKIAPP<03> registers with the WINS server: nmbd answers 10.78.0.125 for it | PASS | PASS |
| NW-13 status | NCB ASTAT of BCASTONLY: node status (RFC 1002 4.2.17/18) from nmbd lists DUALNAME<00>, BCASTONLY<20> and the CIUKINET<00> group | PASS | PASS |
| NW-13 m-node | option 46 = 4 (m-node): DUALNAME<20> by broadcast first (10.78.0.4), WINS not asked (KB 119493: first b-node, then p-node) | PASS | PASS |
| NW-13 m-node | WINSONLY<20>: three broadcasts unanswered, then WINS -> 10.78.0.72 | PASS | PASS |
| NW-13 p-node | option 46 = 2 (p-node): BCASTONLY<20> asked of WINS only, never broadcast, unresolved (RFC 1001 10.2) | PASS | FAIL |
| NW-13 p-node | DUALNAME<20> from WINS (10.78.0.71) | PASS | PASS |
| NW-13 b-node | option 46 = 1 (b-node): WINSONLY<20> broadcast only, WINS never asked, unresolved | PASS | PASS |
| NW-13 b-node | DUALNAME<20> by broadcast (10.78.0.4) | PASS | PASS |
| NW-13 policy | WINS from DHCP without option 46: m-node (Resource Kit "Changing TCP/IP Node Types": DHCP sets WINS -> NodeType 4) | PASS | PASS |
| NW-13 policy | the same Resource Kit chapter also states "if WINS servers are specified and NodeType is not, the default is 8 (h-node)" (MSTCP NodeType); CiukiOS follows the node-type table for DHCP WINS | GAP | GAP |
| NW-13 policy | WINS set manually: h-node (NodeType 8) | PASS | PASS |
| NW-13 policy | WINS disabled: b-node (NodeType 1) | PASS | PASS |
| NW-6 LMHOSTS | #PRE: DUALNAME is answered from the preloaded cache (10.78.0.98) before WINS, nothing sent (Resource Kit App. F: "#PRE entries ... are looked up and cached prior to WINS lookup") | PASS | PASS |
| NW-6 LMHOSTS | #DOM:CIUKIDOM with #PRE: CIUKIDOM<1C> group record (10.78.0.99) | PASS | PASS |
| NW-6 LMHOSTS | LMHOSTS after WINS and broadcast: gethostbyname(LMONLY) -> 10.78.0.91 after DNS NXDOMAIN, WINS negative, three broadcasts (KB 119493 h-node order) | PASS | FAIL |
| NW-6 LMHOSTS | #INCLUDE C:\SYSTEM\SETTINGS\LMHOSTS.INC is followed: INCNAME -> 10.78.0.92 | PASS | FAIL |
| NW-6 LMHOSTS | #BEGIN_ALTERNATE: the missing first include is skipped, D:\SHARED\ALT.INC answers ALTNAME -> 10.78.0.93 | PASS | FAIL |
| NW-6 LMHOSTS | #BEGIN_ALTERNATE: after one successful include the group is done (NEVERNAME unresolved) | PASS | PASS |
| NW-6 LMHOSTS | #INCLUDE of a UNC path (\\server\share\lmhosts) needs the redirector, not linked in this endpoint; covered by the fx-bc-net7 host fixtures | GAP | GAP |
| NW-2 static | static address, mask, gateway, DNS list and domain applied (Network applet, no DHCP) | PASS | PASS |
| NW-2 static | short name with the configured domain: alpha -> alpha.corp.ciuki.test 10.78.0.61 | PASS | PASS |
| NW-2 DNS | first server silent: after its retries the second server answers (secondonly -> 10.78.0.63); elapsed 6191 ms; Resource Kit: "If no response is received, Windows 98 goes to the second server" | PASS | PASS |
| NW-2 DNS | first and second servers silent: the third server answers (elapsed 14000 ms) | PASS | FAIL |
| NW-2 DNS | no server answers: status 2 "try again" after every server's retries (elapsed 14000 ms) | PASS | FAIL |
| NW-7 Winsock | gethostbyname with every DNS server silent: WSATRY_AGAIN (11002) | PASS | FAIL |
| NW-13 cache | WINSONLY still cached 359 s later: no query (CacheTimeout default 360,000 ms, Resource Kit ch. 31) | PASS | PASS |
| NW-13 cache | after 361 s the cached name has expired: WINS is asked again | PASS | FAIL |
| NW-13 engine | the NetBIOS engine reads the lease's WINS servers and node type every 2 s: a name query in the first 2 s after Release/Renew still uses the previous settings (observed in round 1 of this harness; Windows 98 NetBT is told by the DHCP client) | GAP | GAP |
| NW-6 #DOM | domain logon (#DOM Logon service, logon script, domain browse) has no domain controller to qualify against: recorded limit (owner decision, fx-gap61 round 4) | GAP | GAP |
| NW-2 DNS | server failures other than Name Error (SERVFAIL, REFUSED) move to the next server (lwIP); no Windows 98 source states that case and dnsmasq here gives no SERVFAIL: not witnessed | GAP | GAP |
| NW-6 Domain Suffix Search Order | the Resource Kit list of up to five suffixes has no CiukiOS setting: only the domain (configured or DHCP option 15) is appended; decision needed (ABI field) | GAP | GAP |
| harness | CiukiOS endpoint exits cleanly under ASan/UBSan | PASS | PASS |

## Recorded limits and decisions

- **Domain logon** (NW-6 `#DOM` Logon service, logon script, domain
  browse): no domain controller exists to qualify against (owner decision,
  fx-gap61 round 4). Recorded limit.
- **h_name of a CNAME or suffix answer.** Windows returns the official
  (canonical) name or the FQDN that answered; CiukiOS returns the queried
  name and no aliases, because lwIP's resolver API returns only the
  address and the kernel resolver does not report the name it queried.
  Decision needed: an lwIP patch that keeps the owner name of the A record
  and a resolver status record that returns it (ABI change).
- **Domain Suffix Search Order** (up to five suffixes): no CiukiOS setting
  or ABI field; only the domain (configured, else DHCP option 15) is
  appended. Decision needed (Network applet and `ciuki_net_config`).
- **Node type when DHCP gives WINS without option 46.** The Resource Kit
  table says m-node (followed); the MSTCP `NodeType` entry says h-node "if
  WINS servers are specified and NodeType is not". Kept as the table.
- **Other DNS server errors** (SERVFAIL, REFUSED) still move to the next
  server, as lwIP does; no Windows 98 statement covers them and the peers
  here do not produce SERVFAIL (not witnessed).
- **Engine configuration latency.** The NetBIOS engine re-reads the lease's
  WINS servers and node type every 2 s (`netbios_runtime.c`); a query in
  the first 2 s after Release/Renew used the previous settings in round 1
  of this harness.
- **UNC `#INCLUDE`** needs the SMB redirector, not linked in this endpoint
  (fx-bc-net7 fixtures and fx-peerqual cover the redirector).
- **NetBIOS reverse lookup.** Microsoft Learn says `gethostbyaddr` "is
  capable of returning a NetBIOS name"; the facade asks HOSTS and DNS PTR
  only. No primary source gives the order; not changed.
- **T2 rebinding** (RFC 2131 4.4.5) is not witnessed: the peer answers every
  renewal.

## How to run

```
nice -n 19 python3 -m unittest tests/host/net/test_resolvqual.py
```

About 190 s on the workstation; no QEMU, no image.
