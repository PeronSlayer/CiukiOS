# Browser networking and Microsoft Networks completion (fx-netgaps)

## Point and Print follow-up

The owner's separate fx-pointprint directive has an accepted
[design](printing-point-and-print.md), Round 2 session-bound discovery and
SMB driver-share copy/staging components for the held-out network-printer item.
Round 3 supplies private native source descriptors and the native staging adapter.
Round 4 adds a private INF/model/media plan and tested flat-file staging bridge.
Round 5 adds native source-media copy with subdirectories/renames and bounded
SZDD expansion, retaining source/plan hashes. The next continuation adds bounded
INF-named CAB sources (NONE/MSZIP/standard LZX) and the complete native
INF/media-to-owned-package handoff. Explicit local/mounted media now has a
same-account adapter and model-only wizard Have Disk/Retry/Cancel flow. Linked
cabinet sets (split members and CFDATA blocks, located by link name on declared
or adjacent media) are supported; interactive disk swapping and a plan disk
table remain open.
Round 6 adds typed HKR AddReg source plans and an independently checked registry/
media digest; no protected registry installation is supplied by that planner.
Round 7 adds immutable PE/NE import/export and relocation-chain inspection, plus
bounded dependency/forwarder resolution against a host-export oracle; production
host binding and original printer DDI qualification remain open.
Round 8 binds complete immutable package snapshots to retained metadata/source
plans and manifests, with a concrete sealed-staging reader and owned-image graph.
The shared preparation controller now binds discovery/confirmation, native
copy/media snapshots, retries and cancellation; the Printers worker uses real
discovery instead of an unconditional missing-driver message. Installation,
driver execution, NetWare and end-to-end acceptance remain open; the compatibility
item is not complete or qualified.

The private local-source/controller interface also accepts explicit disk-ID
roots for simultaneously mounted media. It binds the canonical root map,
checks declared removable tags independently of per-file subdirectories, and
separates same-named cabinets on different disks. This is byte preparation;
the wizard still collects one INF root. Interactive media swapping, disk-set
UI collection and native removal/namespace lifetime qualification remain open.

The wizard now also covers Windows 98's "Insert Disk" situation (Retry, Browse,
Cancel) over the disk-ID map, a plan disk table that locates continuation
cabinets on other disks, KWAJ source files and the "Enter Network Password"
answer for a denied share (continuation 15 of printing-point-and-print.md). Native
removal/namespace lifetime qualification and the rest of P1/P3-P8 remain open.

## Interactive domain logon: accepted Round 2 plan

The last section of `docs/directives/fx-netgaps.md` accepts this plan and
settles local fallback, the require-validation and synchronous-script policies,
unified credentials, resource-specific password prompts and job/notice ownership.

Windows 98 Resource Kit chapter 16, `wrkc16_4.htm`, makes Client for Microsoft
Networks domain validation conditional on its logon configuration. Chapter 18,
`wrkc18_2.htm`, distinguishes network validation from local Windows access and
requires the assigned script to come from the controller that validated logon.
The existing RAP NetWkstaUserLogon primitive can supply the script assignment;
an authenticated IPC$ connection alone does not supply that assignment.

Accepted constraints:

1. The ACCOUNT service, after local interactive authentication, checks Client
   for Microsoft Networks, primary logon and domain policy. It submits one
   asynchronous, SYSTEM-authorized domain validation job bound to the actual
   authenticated user and new session. The logon coordinator never does SMB
   I/O. Unlock, failed authentication and background account queries do not
   trigger it. Repeated submissions for the same logon are idempotent.
2. Resolve the domain controller group using the existing WINS/broadcast/
   LMHOSTS path. Validate the supplied account against a controller and obtain
   the account's assigned logon script with the existing RAP operation. Bound
   controller retries and total time. Keep validation copies only while needed and erase them on every return.
   The accepted kernel-only unified credential envelope survives local fallback
   and is wiped on required-validation refusal, cancellation, logoff, expiry
   before binding and session replacement. Never log the account or credential. A network
   password must not become a local account password or a persistent cache
   entry without the existing password-list consent.
3. Publish a typed result to the initiating logon only: validated, bad network
   password, unavailable controller, cancelled, or script failure. Continue
   local logon after network failure under the default Windows 98 policy;
   explicitly configured require-network-validation policy must be represented
   and reviewed before it can block access. Do not silently equate failure to
   successful network authentication. Restore domain mappings only after
   validation. A stale completion cannot change a later session.
4. Read the assigned relative script from that controller's NETLOGON share on
   its authenticated session. Reject absolute paths, traversal, embedded NULs
   and paths outside NETLOGON. Bound script bytes, read time and execution.
   Dispatch a batch file to the existing DOS/Terminal command processor, or a
   supported executable through the ordinary loader, in the user's token and
   session, never SYSTEM. Do not write a second ad-hoc command interpreter.
   Script absence is a successful logon with no script; inaccessible/malformed
   assignment and execution failure are separate notices. A cancelled/logged
   off session neither runs a downloaded script nor restores mappings.
5. Host tests must drive the production ACCOUNT/coordinator boundary and a
   byte-level controller: policy on/off, local failure, wrong domain password,
   no controller, retry/deadline, cancel/logoff races, script on validating
   controller, missing/oversized/escaping script, user execution context,
   mapping restore order, secret erasure and no credential-bearing diagnostics.

Round 2 implementation uses ACCOUNT's existing serialized worker after successful
local authentication (including eligible autologon), before delivering the outcome.
Unlock, enrollment, Safe Mode recovery and failed local authentication do not
stage network work. An administrator's proof for ending an existing console
session is not a new logon. Safe Mode keeps its existing local recovery path.
Only the sealed ACCOUNT role may prepare/cancel; only LOGON may consume an
attempt into a new session of the authenticated uid. LOGON polls a worker for
this bind and never performs network or profile I/O in its coordinator loop.
Pending attempts expire after 30 seconds. SMB validation/NETLOGON download has
one 20-second request budget and at most two transport attempts; credential
refusal is not retried. Domain discovery uses the existing <domain><1C> resolver.
The controller's NETLOGON tree shares its validated SMB uid/signing context;
no referral, second authentication or caller-selected script path is used.
[MS-RAP response Code](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/ea3ec04f-f6ca-4fe5-9be0-19fd27cf43c2)
is checked separately from the RAP transaction status: standalone, unvalidated,
restricted and expired-account results cannot satisfy REQUIRE; a script-error
code remains a validated logon with a separate script notice.
Script data is limited to 64 KiB. Failed assignment/read is a script notice,
not a claim that the domain rejected an otherwise validated password.

The v2 configuration's REQUIRE (4) and SYNC (8) bits default off and persist
with existing Client options. REQUIRE blocks failed domain validation; default
failure produces a local logon and desktop notice. The synchronous override
is implemented as explicitly accepted by the lead, not inferred from modern
Windows NT Group Policy documentation. Session defaults preserve the full local UTF-8 secret (512-byte envelope),
remain kernel-only and are never enumerated or saved. The existing resource
password-list format and explicit mapping bounds are unchanged. The password list continues to use its existing
protected unlock/storage path; accepting a session default does not save a new
password-list entry. Existing target connections and saved resource passwords
remain authoritative for those targets. An implicit server/DFS connection can
then try the unified logon account, never the namespace server's explicit
password. A refusal queues the target share for the existing Files “Enter
Network Password” dialog and its consent checkbox. Referrals still do not
replay failed mutations automatically.

The desktop launcher worker copies script bytes into a private profile Temp
subdirectory and converts its path through the existing DOS path adapter.
The input thread launches an ordinary CiukiDOS box; BAT/CMD use COMMAND.COM /C,
EXE/COM use the ordinary DOS loader. No SYSTEM token or descriptor is handed
to it. Async scripts overlap the desktop; SYNC holds console activation until
completion. The script job has a 110-second execution window; restoration has a 20-second
request budget and its failure reports a network notice while preserving local
access. The kernel activation fence expires at 180 seconds. Session end cancels member processes
and wipes defaults, prompts and downloaded kernel bytes. Credential buffers
are erased on every completed transport, rejected outcome and cancellation.

Additional primary sources researched for this implementation:
[Microsoft WNetAddConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetaddconnection2w)
documents default account/password selection and interactive resource prompting;
its modern parameter allowances are not treated as Windows 98 requirements.
[MS-DFSC](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dfsc/611b8b01-ee75-46af-a5ae-ca11920d6354)
and [MS-CIFS client state](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/4a242e20-b3ca-426b-8727-c04e0cfbbd5a)
keep target connections and signing context per server. [Samba's Windows 9x/Me logon sequence](https://www.samba.org/samba/docs/old/Samba3-HOWTO/samba-pdc.html)
and [MS-RAP opcodes](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/231c9549-4248-41aa-8e6c-ff97df1379d7)
confirm IPC$, NetWkstaUserLogon (132), then NETLOGON on the controller. Local Resource Kit
`wrkc18_2.htm` sections “Unified System Logon Overview”, “Setting Network Logon
Options with System Policies” and “Using Logon Scripts with Microsoft Networking”,
and `wrkc16_4.htm` “Configuring Logon and Reconnection Options”, are the
Windows 98 behavioral references. They are read from the owner's read-only
Resource Kit extraction; no private text is copied or redistributed.

## Independent browser/DFS/signing implementation decisions

Primary references checked against the current code:

- Local Windows 98 Resource Kit chapter 20 `wrkc20_2.htm` describes cache
  folder, disk allowance and checks for updated pages; `wrkc20_3.htm` describes offline
  reading; `wrkc20_9.htm` describes Internet connections through Dial-Up
  Networking. Chapter 16 `wrkc16_2.htm` describes a DFS namespace spanning
  servers. Chapters 16/18 above govern logon and password-list ownership.
- [Microsoft automatic configuration documentation](https://learn.microsoft.com/en-us/archive/msdn-magazine/2005/august/take-the-burden-off-users-with-automatic-configuration-in-net)
  specifies downloading a configured script and trying FindProxyForURL's
  proxy list in order. Its WPAD/modern platform details are not stock IE4
  requirements. Use an explicit PAC URL, bounded script, independent JS
  runtime and ordered DIRECT/PROXY results. Do not pass userinfo, cookies,
  origin authentication or proxy credentials to the script or its download.
- [QuickJS embedding API](https://www.bellard.org/quickjs/quickjs.html)
  provides runtime memory/stack limits and an interrupt handler. Reuse the
  already vendored engine, without DOM or native filesystem/module bindings.
  The repository uses [QuickJS-NG's embedding API](https://quickjs-ng.github.io/quickjs/developer-guide/intro/)
  (its interrupt callback takes JSContext). The [Sun/Netscape vendor PAC manual](https://docs.oracle.com/cd/E19392-01/816-6826-10/autoconf.html)
  documents the classic helper functions and ordered proxy fallback.
- [MS-CIFS negotiation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/8ab14111-9b41-4ede-ac94-dbea557451c6)
  and [client policy](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/4a242e20-b3ca-426b-8727-c04e0cfbbd5a)
  distinguish enabled from required signing. The existing client advertises
  support, signs when enabled/required by the server, and verifies signed
  responses. It never sets a client requirement or rejects an unsigned-only
  server solely for lacking signing. Keep that policy and add boundary tests.
- [MS-DFSC referral request](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dfsc/611b8b01-ee75-46af-a5ae-ca11920d6354)
  carries referrals over SMB. Each cross-server target needs an independent
  authenticated session with its own signing sequence/key. Resolve credentials
  from the caller's live target-server connection or unlocked target password
  list; never forward the namespace server's password to a referred server.
  Missing or refused target credentials queue that target for the session's
  Enter Network Password dialog. Round 2 adds the accepted unified defaults.
- [RFC 9111](https://www.rfc-editor.org/rfc/rfc9111.html) governs HTTP cache
  storage. Persist complete successful public GET responses only, exclude
  credentials, cookies, no-store/private and Vary responses, and replay
  stale documents during explicit Work Offline or the user's Never-recheck
  policy. Online Automatic uses explicit max-age freshness (Age and Date
  contribute to current age); absent/invalid freshness requires the network.
  Every Visit uses the network; At Startup checks each document at least once
  per process. The existing core still owns memory-cache validation. Disk budget follows Internet
  Options; disk quota does not become the browser's memory cache quota.

## Implemented bounds and qualification

PAC scripts are limited to 64 KiB, eight DIRECT/PROXY results, a separate
2 MiB JS heap and a 50 ms execution deadline with an interrupt-count backstop.
Four evaluation workers at most share the existing browser network pool.
DNS helpers run off the UI thread; native myIpAddress reads configured
adapter/PPP addresses. Script fetch/evaluation failure reports a fetch error;
it never invents a DIRECT result. Proxy failover only retries before the
origin request was transmitted, before response data, and never after a
certificate failure. Proxy authentication stays bound to its configured
endpoint, including after failover.

The cache uses the profile's Temporary Internet Files folder by default, or
the explicitly selected folder. It stores normalized decoded HTTP responses,
checks SHA-256 and URL on read, publishes by fsync/rename, serializes quota
eviction between windows, removes abandoned dead-writer files, and never
publishes partial/cancelled responses. Its disk allowance is 0–16 MiB with
an 8 MiB per-document ceiling. Authenticated, cookie-bearing, partial/range,
private, no-store, no-cache, must-revalidate and Vary responses are excluded
(conservative storage: these continue to use the core's online cache).
Offline misses do not dial
or run PAC. Ctrl+Shift+O changes online/offline mode in the current window.
Scheduled Web subscriptions are not part of this directive.

Automatic Dial-Up uses the Control Panel phonebook and existing DUN control
operations. A main-thread Connect / Work Offline / Cancel dialog precedes
the password prompt; the secret edit masks the text. A worker owns phonebook
I/O, dialing and status/deadline waits. It cancels only the generation it
started and wipes the password; it never saves a new password or disconnects
an already active connection owned elsewhere. The default remains no
automatic dialing until the user selects a saved connection.

Cross-server DFS retains the existing four-link/three-hop bounds and does
not replay failed mutating operations. Target connections own their own
transport and signing key/sequence. Logoff/disconnect retires them along
with the namespace connection. No extra plaintext password is retained by
the SMB calldown after authentication; target secrets are temporary router
copies, wiped on every completed lookup/connection attempt. A caller with no
target credential, or whose default is refused, gets the target resource's
password dialog through the desktop; accepting its consent checkbox uses the
existing successful-connection password-list storage path. Round 2 supplies
the automatic domain hook and session defaults described above.

Host evidence is in `tests/host/netsurf/test_netgaps.py`, the Internet Options
fixtures, and the existing provider/native/Win32/DOS/profile integration
fixtures. The browser gate relinks changed production units against the
prepared host core and uses an authored HTTP peer over socketpairs. It is
not evidence for an OS image, live modem, Windows domain or independent
network peer. Leak and i386 H1 gates must be rerun outside the sandbox.

Round 2 host evidence: `tests/host/net/test_network_logon.py` exercises the
byte-level controller/DFS peer, production /dev/net authorization and desktop
worker/launch boundary; `AccountTests.test_network_logon_boundary` drives the
production ACCOUNT authentication core, and
`LogonServiceTests.test_domain_logon_binding_and_sync` drives the production
coordinator and security activation with asynchronous bind and sync fence.
The target-object gate also checks included SMB-engine external definitions
with `nm`. These are host evidence; native guest/domain and leak/H1 acceptance
remain lead qualification.
