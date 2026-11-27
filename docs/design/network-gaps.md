# Browser networking and Microsoft Networks completion (fx-netgaps)

## Interactive domain logon: plan awaiting lead review

This section is the review boundary required by fx-netgaps item NW-12(a).
Do not implement the interactive hook or script execution before lead review.
The existing manual NET LOGON command remains the available validation path.

Windows 98 Resource Kit chapter 16, `wrkc16_4.htm`, makes Client for Microsoft
Networks domain validation conditional on its logon configuration. Chapter 18,
`wrkc18_2.htm`, distinguishes network validation from local Windows access and
requires the assigned script to come from the controller that validated logon.
The existing RAP NetWkstaUserLogon primitive can supply the script assignment;
an authenticated IPC$ connection alone does not supply that assignment.

Proposed implementation for review:

1. The ACCOUNT service, after local interactive authentication, checks Client
   for Microsoft Networks, primary logon and domain policy. It submits one
   asynchronous, SYSTEM-authorized domain validation job bound to the actual
   authenticated user and new session. The logon coordinator never does SMB
   I/O. Unlock, failed authentication and background account queries do not
   trigger it. Repeated submissions for the same logon are idempotent.
2. Resolve the domain controller group using the existing WINS/broadcast/
   LMHOSTS path. Validate the supplied account against a controller and obtain
   the account's assigned logon script with the existing RAP operation. Bound
   controller retries and total time. Keep the supplied password in private
   job storage only while needed; wipe on success, error, cancellation, logoff
   and session replacement. Never log the account or credential. A network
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

Review needed: authorize the service/kernel job interface and notice channel,
settle require-validation policy, and confirm executable/batch dispatch and
cancellation ownership. No public ABI is proposed until that review.
The review must also settle a kernel-only default network credential handle
owned by the authenticated session, and a target-server authentication notice
for DFS when neither an existing target connection nor the password list can
authenticate it. The namespace mapping's explicit credential is not a default
credential for unrelated servers. These missing session/prompt interfaces are
reported separately from the implemented target-connection path below.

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
  Missing target credentials return access denied through the existing caller
  error path. Interactive domain defaults remain part of the reviewed hook.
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
target credential must establish/cache that server connection through the
existing mapping UI or NET USE. Automatic domain-logon defaults and a
referral-target-specific prompt depend on the reviewed logon/session work;
they are not claimed complete by the inventory.

Host evidence is in `tests/host/netsurf/test_netgaps.py`, the Internet Options
fixtures, and the existing provider/native/Win32/DOS/profile integration
fixtures. The browser gate relinks changed production units against the
prepared host core and uses an authored HTTP peer over socketpairs. It is
not evidence for an OS image, live modem, Windows domain or independent
network peer. Leak and i386 H1 gates must be rerun outside the sandbox.
