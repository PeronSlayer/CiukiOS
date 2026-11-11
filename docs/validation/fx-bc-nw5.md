# fx-bc nw5: browser Internet Options, HTTP Digest/NTLM, named windows, Dial-Up Server

Lane `nw5` of `docs/directives/fx-bc-round7.md` (rules: `fx-bc.md`), inventory
rows NW-8 and NW-11. Recorded on 2026-11-11 (`date` 07:15 +01:00); worktree
base `589921fd8`. Host evidence only: the QEMU and hardware checks are listed
at the end for the lead.

## Sources consulted

HTTP authentication:

- [RFC 9110 section 11](https://www.rfc-editor.org/rfc/rfc9110.html#section-11):
  challenge grammar (several challenges per field, auth-param vs token68),
  401/WWW-Authenticate, credentials per protection space.
- [RFC 7617](https://www.rfc-editor.org/rfc/rfc7617) (Basic: UTF-8 user-pass,
  no colon in the user id).
- [RFC 7616](https://www.rfc-editor.org/rfc/rfc7616): 3.3 (`stale=true`
  retries with the new nonce), 3.4 (response with `qop=auth`, `nc`, `cnonce`),
  3.4.2 (`-sess` A1), 3.4.4 (`userhash`, computed after the other hashes),
  3.7 ("the client SHOULD use the first challenge it supports" among several
  Digest challenges), 3.9.1 (MD5 and SHA-256 test vectors).
  [RFC 2617 section 3.5](https://www.rfc-editor.org/rfc/rfc2617#section-3.5)
  (the classic MD5 example) and RFC 2069 compatibility (no `qop`).
  [RFC 8187](https://www.rfc-editor.org/rfc/rfc8187) (`username*` for names
  that are not a plain quoted-string).
- [MS-NLMP](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-nlmp/):
  2.2.1.1-2.2.1.3 (NEGOTIATE/CHALLENGE/AUTHENTICATE layouts), 2.2.2.1 (AV
  pairs, MsvAvTimestamp = 7), 3.1.5.1.2 (with a server timestamp the client
  sends Z(24) as LmChallengeResponse), 3.3.2 (NTOWFv2, temp, NTProofStr,
  LMv2), 4.2.4 test vectors (User/Domain/Password, server challenge
  0123456789abcdef, client challenge aa*8: NTOWFv2 0c868a40..., NTProofStr
  68cd0ab8..., LMv2 86c35097...). The values were cross-checked against
  Chromium's [net/ntlm/ntlm_test_data.h](https://cobalt.googlesource.com/cobalt/+/master%5E/net/ntlm/ntlm_test_data.h).
  [MS-NTHT](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-ntht/)
  (NTLM over HTTP: the three legs travel on one keep-alive connection).
  [RFC 1320](https://www.rfc-editor.org/rfc/rfc1320) (MD4, appendix A.5 vectors).
- curl [lib/http.c `pickoneauth()`](https://github.com/curl/curl/blob/master/lib/http.c)
  (CURLAUTH_ANY: ask without credentials, then the safest offered scheme;
  Digest before NTLM before Basic in the 8.x releases).
- NetSurf 3.11 (pinned archive): `content/fetchers/curl.c` (a 401 is
  `FETCH_AUTH` with the first realm; credentials come from
  `urldb_get_auth_details(url, NULL)`; `Accept-Language` from the
  `accept_language` option), `content/llcache.c` `llcache_fetch_auth()`
  (refetch once with stored credentials, then `NSERROR_BAD_AUTH`),
  `desktop/browser_window.c` (`about:query/auth` logon form, credentials
  stored with `urldb_set_auth_details` per realm).

Named windows and events:

- WHATWG HTML: [rules for choosing a navigable](https://html.spec.whatwg.org/multipage/document-sequences.html#the-rules-for-choosing-a-navigable)
  (a name is searched among all top-level traversables of the user agent,
  `_self`/`_parent`/`_top`/`_blank`), [`window.open()`](https://html.spec.whatwg.org/multipage/nav-history-apis.html#dom-open)
  (an existing named window is navigated, an empty URL does not navigate it,
  the result is its WindowProxy), [`close()`](https://html.spec.whatwg.org/multipage/nav-history-apis.html#dom-window-close)
  (only script-closable windows), [CrossOriginProperties](https://html.spec.whatwg.org/multipage/nav-history-apis.html#crossoriginproperties-(-o-))
  (the members usable without access to the other document).
- [DOM Standard, dispatch](https://dom.spec.whatwg.org/#concept-event-dispatch):
  the event target's listeners run once, in the AT_TARGET phase; capture and
  bubble paths are its ancestors. libdom 0.4.2 (and upstream
  [master](https://github.com/netsurf-browser/libdom/blob/master/src/core/node.c))
  put the target itself in both paths.

Internet Options:

- Windows 98 Resource Kit (owner's copy, read in place) chapter 20,
  `wrkc20_2.htm`: Connection tab with a proxy per protocol and Exceptions
  ("207.68*.*", "*.microsoft.com"), automatic configuration (PAC), Temporary
  Internet files settings, security zones with High/Medium/Low/Custom and
  Table 20.1 defaults, NTLM logon per zone (send automatically, prompt or
  deny). Chapter 20 `wrkc20_3.htm` (Browse in a new process).
- [CSS 2.1 section 6.4.1](https://www.w3.org/TR/CSS21/cascade.html#cascading-order):
  user normal declarations yield to author ones, user `!important` wins.

Dial-Up Server:

- Windows 98 Resource Kit chapter 19, `wrkc19_6.htm` (Configuring and Using
  the Windows 98 Dial-Up Server: one caller at a time, No/Allow caller access,
  share-level password with Change Password, Server Type: Default answers
  PPP and falls back to the Windows for Workgroups/NT 3.1 RAS protocol,
  "Require encrypted password", Disconnect User, settings apply to future
  calls) and `wrkc19_1.htm`/`wrkc19_3.htm` (no TCP/IP routing: IP callers reach
  the server itself; gateway only for IPX/NetBEUI).
- ITU-T [V.250](https://www.itu.int/rec/T-REC-V.250) (Hayes command set: E0,
  V1, S0 auto-answer register, RING result, A answer, CONNECT, DTR drop
  hang-up with &D2).
- lwIP 2.2.1 `doc/ppp.txt` (`ppp_set_passive`, `pppapi_listen`, server-side
  address and authentication setup) and the existing patch
  `0011-ppp-server-any-user.patch` (any peer name with an empty local user).

## Decisions

### HTTP authentication (NW-8)

1. **Flow.** As curl with CURLAUTH_ANY, a job that has credentials for its
   URL (urldb, filled by NetSurf's own `about:query/auth` form) asks without
   them; a 401 is answered inside `net.c` with the preferred offered scheme
   and only the final response reaches NetSurf. The 401's headers are held
   (only `Set-Cookie` passes), its body is drained, and the request is sent
   again on the same connection when it is reusable, else on a new one.
   POST bodies are sent again, as every browser does for an authentication
   round (the server refused them unprocessed).
2. **Prompt.** A final 401 is reported to the core as `FETCH_AUTH` with the
   challenge's realm (NTLM has no realm: the host is used, so one logon covers
   the site). llcache then refetches with stored credentials or shows the
   upstream logon page. The old "Origin authentication is unsupported" error
   is gone. A server that offers only unsupported schemes (Negotiate, Bearer)
   gets an explicit error instead of a prompt loop.
3. **Selection.** Digest > NTLM > Basic across schemes; among several Digest
   challenges the first supported one (RFC 7616 3.7). Digest: MD5, MD5-sess,
   SHA-256, SHA-256-sess, `qop=auth` or no qop (RFC 2069), `stale=true` gets
   one more answer, `userhash`, `username*` for non-ASCII names. `auth-int`
   only and SHA-512-256 challenges are skipped (no implementation; BearSSL
   has no SHA-512/256 IV). Wrong credentials (a second 401 for the same
   scheme) end with the 401.
4. **NTLM.** NTLMv2 only (MS-NLMP 3.3.2), the security every current server
   requires; "DOMAIN\user" as IE 5 accepts it; workstation from
   `gethostname`; the server's MsvAvTimestamp is used and LmChallengeResponse
   is then Z(24), else LMv2. No key exchange, signing or sealing (HTTP needs
   none) and no MIC (a SHOULD: servers accept its absence without the
   `MsvAvFlags` MIC bit). A connection closed between CHALLENGE and
   AUTHENTICATE ends with an explicit error, since the legs are connection
   bound. Upper-casing of the user name for NTOWFv2 covers ASCII and Latin-1
   (Windows uses RtlUpcaseUnicodeString).
5. **Zone policy.** Security > Custom Level > Logon per zone: "Prompt" (IE's
   prompt) or Anonymous logon, which never sends credentials and shows an
   explicit refusal. Automatic logon with the current Windows password is not
   offered: CiukiOS does not keep the session password in clear.
6. **Proxy authentication** stays Basic with the existing 407 prompt
   (fx-netsurf2); the lane's scope was origin servers.
7. **Credentials** are never logged (fetch records carry no headers) and
   copies are wiped when a job ends.

### Named windows and WindowProxy (NW-8)

1. **Registry.** Every browser window process publishes
   `<profile>/Windows/W-<pid>` (handle, name, script-opened flag), written
   atomically. Dead processes' entries are removed on lookup (`kill(pid, 0)`
   ESRCH, the profile lock's test). Commands to a window are single-use files
   `M-<pid>-<random>`: `navigate <record token>` (the fx-netsurf2 bounded
   navigation record, now version 2 with name, handle and script flag),
   `focus` and `close`. The target polls every 250 ms on NetSurf's scheduler.
2. **Targets.** A link or form `target=name` not found among the process's
   own frames, and `window.open(url, name)`, look the name up in the registry
   first: an existing window of another process is navigated (POST bodies
   included) and raised, without the pop-up blocker (as browsers do for an
   existing window). Otherwise a new window carrying the name is opened under
   the existing activation rules. `_self`, `_top`, `_parent` and the window's
   own name navigate this window; names starting with `_` other than the
   reserved ones open an unnamed window (NetSurf's rule).
3. **WindowProxy.** `window.open()` returns this window's object, null when
   blocked, or a cross-process proxy with `closed`, `name`, `location`
   (assign, `href`, `assign()`, `replace()`), `focus()`, `blur()` and
   `close()`; `close()` acts only on windows a script opened.
   `window.open("", name)` returns an existing window without navigating it.
   Document access, `postMessage` and frames across processes are not
   available (a different process has no shared JavaScript heap).
4. **Window names** follow `window.name`: a change re-publishes the entry.
5. **libdom double dispatch (class fix).** Testing the proxy showed that one
   click ran an element's `onclick` handler twice: libdom 0.4.2 includes the
   event target in the capture and bubble paths as well as in the AT_TARGET
   phase. Every handler on a clicked element ran twice (toggles undid
   themselves, the second `window.open` of a click was refused as "still
   opening"). Patch 0029 builds the paths from the target's parent, per the
   DOM Standard. Upstream master still has the defect.

### Internet Options (NW-8)

Implemented with a real effect in the browser:

| Place | Setting | Browser effect |
| --- | --- | --- |
| General | Use Default / Use Blank | home page `about:welcome` / `about:blank` |
| General > Colors | Windows colors, text, background, visited, unvisited, hover | user style sheet (normal priority) |
| General > Fonts | proportional font, text size (5 steps) | `font_default`, `font_size` 9.6-19.2 pt |
| General > Languages | ordered language list | `Accept-Language` with IE 5 q-values |
| General > Accessibility | ignore colors / font styles / font sizes, my style sheet | user style sheet `!important` rules plus the user's file (32 KiB) |
| Security > Custom Level | Logon (Prompt/Anonymous) per zone; Reset a zone to High/Medium/Medium-low/Low | logon policy; preset of scripts, cookies, downloads, forms |
| Connections > LAN Settings | same proxy for all protocols, Secure proxy and port, Exceptions with `*` and `<local>` | per-request proxy choice in the fetcher |
| Advanced | Show pictures, Play animations, Underline links (Always/Never/Hover), Search from the Address bar, Print background colors and images | NetSurf options, user style sheet, address bar search with `q=` |

The user style sheet is NetSurf's `resource:user.css`, served by the
frontend as a `data:` URL built from the options (no file). Not implemented,
recorded: automatic proxy configuration (PAC/WPAD, would run a JavaScript
proxy script per request), Dial-up "dial whenever a network connection is not
present" (the browser has no autodial path), Temporary Internet Files on disk
(the browser keeps only a memory cache), and the Programs tab's mail/news
clients (none exist). Levels: High disables scripts, cookies and downloads;
Medium, Medium-low and Low enable them (the Resource Kit's Table 20.1 lists
only High/Medium/Low/Custom; Medium-low is the IE 5 addition).

### Dial-Up Server (NW-11)

1. **Kernel.** `CIUKI_DUN_ANSWER` on the serial slot: `ATE0V1`, `ATS0=0`
   (the server answers itself), wait for `RING`, `ATA`, `CONNECT`, then the
   PPP server (passive LCP) with the share-level password. "Require encrypted
   password" offers CHAP/MS-CHAP/MS-CHAPv2 only; without it PAP is accepted
   too. Any caller name (patch 0011). Addresses 169.254.55.1/.2 as the DCC
   host: Windows 98's dial-up server does not route TCP/IP, IP callers reach
   only the server, and the automatic private range is what Windows uses
   without a DHCP server. After each call (hang-up, lost carrier, refused
   password, failed negotiation, Disconnect User) the server drops DTR,
   re-initialises the modem and monitors again; only No caller access
   (DISCONNECT) ends it, normally (OFFLINE, no error). `DISCONNECT` with
   `CIUKI_DUN_CALLER` is Disconnect User. An unresponsive modem is a
   configuration error (-ENODEV), not a call. Administrators only (syscall 90
   gate shared with the DCC host). The file and printer server serves the
   caller's link like a cable link.
2. **Window.** Dial-Up Networking > "Dial-Up Server..." opens the Windows 98
   dialog (hosted by the `dcc` program, `--dial-up-server`, allowed by the
   Files launch list): modem port and speed, No/Allow caller access, Change
   Password (typed twice, never stored), comment, status (Idle, Monitoring,
   verifying, Connected: caller address), Disconnect User, Server Type,
   OK/Cancel/Apply. Closing the window leaves the server answering, as
   Windows does; reopening shows it. Changed settings restart it once idle.
3. **Not implemented, recorded.** The Windows for Workgroups/NT 3.1 server
   type (RAS over NetBEUI: no transport) is refused with a message, so
   Default answers PPP only. Software compression is shown disabled: lwIP
   negotiates no CCP compression. User-level security (a list of users) is
   not offered: PPP authentication needs a clear-text or NT-hash secret per
   user, which CiukiOS accounts do not expose; share-level protection is the
   Resource Kit's other mode. One modem at a time, as Windows 98.

## Host evidence

All runs with `nice -n 19` on this worktree (results in the lane report).

| Command | What it shows |
| --- | --- |
| `python3 -B -m unittest tests.host.netsurf.test_httpauth` | MD4 (RFC 1320), NTOWFv1, Digest RFC 2617 3.5 and RFC 7616 3.9.1 MD5/SHA-256, sess, stale, userhash, `username*`, challenge grammar and preference, MS-NLMP 4.2.4 NTOWFv2/NTProofStr/temp/LMv2, NEGOTIATE/AUTHENTICATE messages, MsvAvTimestamp; LMv2 recomputed independently with Python `hmac`. |
| `python3 -B -m unittest tests.host.netsurf.test_network.NetworkTests.test_origin_authentication` | Real lwIP stack fixture peers verify independently (BearSSL): Basic on one connection with the 401's cookie kept and its headers hidden; Digest with a stale nonce (three requests, one connection), also for POST; NTLM NEGOTIATE/CHALLENGE/AUTHENTICATE on the connection that received the CHALLENGE (NTProofStr checked with the spec's NTOWFv2); connection closed after CHALLENGE; wrong and missing credentials end with the realm; Accept-Language. |
| `python3 -B -m unittest tests.host.netsurf.test_network.NetworkTests.test_browser_origin_authentication_prompt` | The real browser shows NetSurf's logon form with the realm for a 401. |
| `python3 -B -m unittest tests.host.netsurf.test_netsurf2.BrowserGaps.test_named_windows_across_processes` | Real core, Duktape and frontend with a live second window process: link and form targets reach it, new named windows, WindowProxy members, close policy, blocking, `window.name`, incoming commands, one handler run per click. |
| `python3 -B -m unittest tests.host.desktop.test_internet_options` | Applet pages and dialogs through the real toolkit with seven review frames; storage round trip and older files. |
| `python3 -B tests/host/lwip/dunserver_run.py` | Two processes, production serial slot: modem answer, PPP server, TCP session, two calls, caller hang-up, Disconnect User, refused password with monitoring kept, No caller access, encrypted-password variant. |
| `python3 -B -m unittest tests.host.desktop.test_accessories.AccessoriesTests.test_dunsrv` | Dial-Up Server window over a kernel slot model with five review frames. |
| `python3 -B -m unittest tests.host.desktop.test_deskui.DeskuiTests.test_network_objects` | Files Dial-Up folder launches the server window (frames re-pinned after review). |

Failing on the old code: the old `net.h` has no credentials field and the old
fetcher turned every 401 into "Origin authentication is unsupported"; the old
`Window.open` returned null and libdom ran a click handler twice (`clicks 2`);
the old options record has none of the new fields; the old kernel refused
`CIUKI_DUN_ANSWER` with -EINVAL (checked by building `dunserver_test.c`
against the base `dialup.c`).
