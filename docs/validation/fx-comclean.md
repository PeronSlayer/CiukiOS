# fx-comclean: out-of-process COM servers are released when their client dies

Directive: `docs/directives/fx-comclean.md` (2026-12-08). Base `1d728f97b` (upd13s).
Record written 2026-12-08 05:15 CET; round 2 (review of `5a389d28a`, SHIP WITH FIXES) on
2026-12-08 06:34 CET. Host evidence only (H1); no image was built.

## 1. Sources

- [MS-DCOM] (Microsoft Learn, revision 25.0, 2024-09-16), read section by section:
  - [3.2.6.1 Pinging](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/8abedee5-e226-43e7-bb7c-34d0ac6a3c38):
    the client's OXID resolver pings the set of OIDs it holds (SimplePing/ComplexPing); an OID
    whose STDOBJREF carries SORF_NOPING is not added to the set.
  - [3.2.2 Timers](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/523a794e-1e72-44b9-8fea-e7142bbb4358):
    "The timer period MUST be at most 2 minutes and SHOULD be exactly 2 minutes."
  - [3.1.2.6 Timer Events](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/66450ce3-8c03-4b22-b3f9-9821fd28a7a5):
    "When the ping set timer expires, the object resolver SHOULD assume that the client is either
    dead or is unreachable": each OID's count in the set is decremented and objects at zero are
    reclaimed by their exporter.
  - [3.1.1.6.2 Object Reclamation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/9080a9ff-0ae5-49dc-951d-b09e11e57f43)
    and [3.1.1.6.1 Pinging](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/e719224c-fd13-426a-83f3-a55380f65ee3).
  - [3.1.1.5.6.1.3 IRemUnknown::RemRelease (Opnum 5)](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/4383e2aa-ae3c-4da6-a094-30233ac4b285):
    `RemRelease([in] unsigned short cInterfaceRefs, [in, size_is(cInterfaceRefs)] REMINTERFACEREF InterfaceRefs[])`.
  - [2.2.13 ORPCTHIS and ORPCTHAT](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/83d07e6f-8af0-4612-af9f-52eaa3b1a455)
    (NDR-marshalled) and [3.1.1.5.4 ORPC Invocations](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/98c08086-d94a-443c-b7c6-167e82652885).
  - [2.2.18.2 STDOBJREF](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/5ee74828-43a8-400b-9629-2bb4e707d7ec):
    "SORF_NOPING 0x00001000: The client is requested to not perform garbage collection pinging".
  - Not found in the pages read: the number of missed pings (often quoted as three). KB 171414
    (support.microsoft.com/en-us/kb/171414) answers 404.
- Wine 10.0, the pinned archive (`config/wine-pin.json`), read only:
  - `programs/rpcss/irotp.c` `IrotContextHandle_rundown`: Wine's RPCSS already uses an RPC
    context handle whose rundown releases what an ended client registered in the ROT. The
    reference set below follows that pattern.
  - `dlls/combase/marshal.c`: `ifproxy_get_public_ref`, `ifproxy_release_public_refs`,
    `Proxy_MarshalInterface` and `unmarshal_object` (the public references a proxy holds;
    `NORMALEXTREFS` = 5); `dlls/combase/stubmanager.c` (`stub_manager_ext_release`).
  - `dlls/combase/rpc.c`: `get_rpc_endpoint` (`\pipe\OLE_%016I64x` per OXID),
    `ClientRpcChannelBuffer_GetBuffer` (version 0.0, transfer syntax left empty),
    `register_ifstub` (`RpcServerRegisterIfEx` with an empty transfer syntax),
    `unmarshal_ORPCTHIS`.
  - `dlls/rpcrt4/rpc_server.c` `RPCRT4_find_interface` (exact transfer-syntax match at bind) and
    `rpc_assoc.c` `RpcAssoc_BindConnection` (REASON_TRANSFER_SYNTAXES_NOT_SUPPORTED gives
    RPC_S_SERVER_UNAVAILABLE).
  - `dlls/rpcrt4/cproxy.c` `NdrProxyErrorHandler` ("a proxy call failed").

## 2. Cause

Wine 10.0 has no OXID resolver and no pinging. A client process that ends while it holds public
references on another process's objects (TerminateProcess, a crash, ExitProcess without Release)
leaves the server's stub managers referenced, so the server's last Release never runs and a
local server stays for the rest of the session.

Reproduced on H1 with `src/probes/win32_oleoop/oopcom.c` (new `orphan` and `holder` roles) and
the HEAD `rpcss.exe` (no rundown): `orphan-killed`, `orphan-exit` and `orphan-shared` time out at
20 s, because the orphan server never leaves.

## 3. The InstallShield 6 cancel path

Census entry `is6-mdk2` (the operator cancels the setup), H1, with the Wine error texts printed
by a temporary local ntdll diagnostic build (removed):

- The interface behind the two marshalling errors is
  **{AA7E2066-CB55-11D2-8094-00104B1F9838}**. `IKernel -Embedding` calls back into Setup and
  passes an interface pointer of that IID. Once Setup's cancel path has run `iKernel /UNREGSERVER`,
  the interface's proxy/stub registration is gone: "No PSFactoryBuffer object is registered",
  "Failed to marshal the interface ... hr 0x80004002". The error comes from IKernel's client proxy
  (`cproxy.c`), four times. Later, while IKernel shuts down, `CoReleaseMarshalData` fails with
  0x8001011d ("Could not map OXID"). Neither error keeps IKernel alive.
- Setup releases everything it holds before it exits. RPCSS's rundown of its set finds no
  references left (count 0).
- `IKernel -Embedding` ends together with Setup. A one-second timeline, every child polled:
  Setup exit 0 at T+25 s, `IKernel -Embedding` exit 0 at T+25 s. This holds with this fix and
  with the HEAD `rpcss.exe`.
- The second attempt in the same session (same RPCSS) works: a new `IKernel -Embedding` starts
  at T+31 s, the setup reaches the same UI stage, and both exit at T+38 s.
- The census reported `IKernel -Embedding` as running (exit None) because of its own
  bookkeeping. `result['timeout'] = any(c.process.poll() is None ...)` stops at the first child
  still running, which is RPCSS (it never exits) and is listed before the engine. So the
  engine's Popen was never polled, its zombie was never reaped, and `returncode` stayed None.
  A /proc sample showed the engine's host process as a zombie from T+25.2 s until teardown.
  `census.py` now polls every child. This also accounts for the "running at the deadline"
  reading in the fx-oopcom report (row 17).

## 4. Fix (patch 0054, CiukiOS glue in Wine's own structure)

As revised in round 2 (§7):

- `include/wine/irpcss.idl`: `irpcss_refs_note(pid, oxid, IRemUnknown IPID, IPID, delta)`,
  appended, so no procedure number moves. The round-1 context handle is gone.
- `dlls/combase/marshal.c` `ifproxy_note_refs`, called from:
  - `ifproxy_get_public_ref` (+5, after the RemAddRef succeeded, under `remoting_mutex`);
  - `unmarshal_object` (+cPublicRefs, now under the proxy manager's `remoting_mutex`);
  - `ifproxy_release_public_refs` (−n before RemRelease; the RemRelease is sent only when
    RPCSS applied the note; a failed RemRelease is not noted back);
  - `Proxy_MarshalInterface` (−shared when references are handed to another apartment;
    unless applied, the references stay with the proxy and the receiver gets its own).

  Not noted: objects of the noting process (the OXID carries its exporter's PID), the
  IRemUnknown proxies, and SORF_NOPING / no-lifetime-management references.
- `dlls/combase/rpc.c` `rpcss_note_refs`: no lock; it never starts RPCSS. It returns whether
  a loss may reach the server: the note was applied, or RPCSS holds nothing of this process
  (no gain note was applied or failed after it was sent: every one so far failed to connect,
  `RPC_S_SERVER_UNAVAILABLE`, or was refused by RPCSS; and none is in flight).
- `programs/rpcss/rpcss_main.c`:
  - one set per client process: a signed count per (OXID, IPID), never clamped; zero removes
    the entry;
  - the set holds a SYNCHRONIZE handle to the process (`OpenProcess`); one thread waits on all
    of them and on a wake event (`WaitForMultipleObjects`);
  - when a process ends, its set leaves the list and its positive counts are released with
    `IRemUnknown::RemRelease` through `\pipe\OLE_<oxid>` with the IRemUnknown IPID as the
    object UUID, one OXID after the other on a thread of their own, each OXID's calls on a
    worker that is abandoned after 5 s;
  - the request is built as combase's channel builds one: version 0.0, empty transfer syntax,
    a 32-byte ORPCTHIS with ORPCF_LOCAL and no extensions, then `cInterfaceRefs`, the
    conformance and one REMINTERFACEREF. A MIDL-generated client stub was tried first;
    combase refused its bind (NDR transfer syntax against an empty registered one,
    RPC_S_SERVER_UNAVAILABLE).

Decisions taken here:

1. **Exact per-IPID release.** RPCSS gives back exactly the public references the dead client
   held. [MS-DCOM] instead decrements per OID and reclaims the OID at zero. On one machine
   RPCSS knows each interface's count, which is the same outcome without a reclaim
   primitive in Wine's stub manager.
2. **Notes never start RPCSS.** A process that notes references already talks to RPCSS through
   activation. Without RPCSS (OLE drag-and-drop or the OLE clipboard before any activation)
   nothing is noted and the client releases as before; those references are not covered.
3. **Bounds:** at most 4096 interfaces per process, a note or a balance of at most 0x10000
   references either way, 63 watched processes (one `WaitForMultipleObjects` beside its
   event; CiukiOS runs at most 64 processes, `CIUKI_PROCESS_MAX`), a release call abandoned
   after 5 s, at most 16 abandoned release threads.
4. **Local process death replaces ping timeouts** (the directive allows this). There is no
   remote DCOM on CiukiOS (Windows 9x default `EnableRemoteConnect=N`; fx-oopcom).
5. **Process identity by handle.** RPCSS waits on a handle to the client process, so the set
   belongs to the process, not to its RPCSS connections, and a recycled process id cannot
   inherit it (a set whose process has ended is skipped by later notes). The caller's
   process id comes from the note: the Windows 98 model has no `GetNamedPipeClientProcessId`
   (patch 0001 makes rpcrt4's `inquire_client_pid` answer RPC_S_INVALID_BINDING); where
   rpcrt4 can name the caller, a note for another process is refused.
6. **H1 fidelity.** `host_services.py` keeps the code TerminateProcess gave (the kernel's
   behaviour), and models `OpenProcess` by id as the kernel does
   (`src/kernel/proc/win32/objects.c`: SYNCHRONIZE to any process, error 6 for an unknown id).
7. **Census fix.** `census.py` polls every child before it reads exit codes.

## 5. Evidence

Upper PEs (round 2), built twice from the recipe (byte-identical). Only these two entries, the
`fit` totals they change, combase's two evidence hashes and the 0054 pin change in
`config/wine-upper.json` (finding 3):

| File | SHA-256 |
| --- | --- |
| combase.dll | `5d83c319c6a4d1958fe5dfbdd1d7433c810800166153575b4f2d6a6eff9b09f2` (base `f48abbf583e6…`) |
| rpcss.exe | `3e89a79683d2a99b98e5acd108d677a20c87b848b3f02a2bd0f17b2a4f93b88b` (base `84a8d3108c24…`) |

combase's SizeOfImage grows from 0x41000 to 0x42000. Its 64 KiB-aligned successor is unchanged
(oleaut32 at 0x746a0000), so no recorded base moves. 30 DLLs stay qualified. The recipe
without 0054 rebuilds the base hashes exactly.

The `oopcom` matrix (`test_ikernel.LocalServerTests.test_oopcom_scenarios`), round 2 PEs:

| Step | Round 2 | Mutant RPCSS (releases 4× the count) | Round 1, HEAD rpcss.exe (no rundown) |
| --- | --- | --- | --- |
| orphan-killed (holder TerminateProcess(99)) | server gone in 31 ms | gone in 23 ms | timeout 20 s |
| orphan-exit (holder ExitProcess without Release) | server gone in 30 ms | gone in 24 ms | timeout 20 s |
| orphan-stays (own object, second holder killed) | server stays, Add = 42 | passes (does not see over-release) | — |
| orphan-shared (after own Release) | server gone in 2 ms | gone in 2 ms | timeout 20 s |
| orphan-share-killed (holder of the client's own proxy killed) | server stays, Add = 42 | **0x800706be** (the server left under the client) | — |
| orphan-share-exit (that holder releases, CoUninitialize, exits) | server stays, Add = 42 | **0x800706be** | — |
| orphan-share-gone (after the client's release) | server gone in 7 ms | **timeout 20 s** | — |
| every earlier fx-oopcom step | pass | pass | pass |

Both share holders report the server's process id that the client's object reports. The
mutant is the round-2 `rpcss_main.c` with `value = ref->refs * 4` in `release_held_ref`
(built from the recipe into a scratch output, swapped in for one run, then restored).

`tests/host/win32/rpcss_refs_test.c` was checked against three mutants of the patched sections
(the zero clamp back in RPCSS; a failed loss always allowed; any non-connection failure of a
gain, RPCSS's own refusal included, marking RPCSS as holding): each one aborts the test.

InstallShield 6 cancel flow, census `is6-mdk2` (H1, 60 s, round-2 PEs): as in §3, Setup exit 0,
`IKernel -Embedding` exit 0, `iKernel` exit 0, RPCSS the only process still running, the same
three Wine `err:` records.

## 6. Remaining gaps

- No ping-timeout path: a client hung forever (alive, never releasing) keeps its server, as on
  Windows until the client ends.
- RPCSS never releases more than a process held, under any ordering or failed note; the cost is
  that some failures leave references behind (the server stays, as before the fix):
  - a gain noted only after it is made: a process that dies in that window;
  - a gain note that failed (a transport error, a refused note, a cap);
  - a client RPCSS cannot watch: on the kernel, `OpenProcess` of another user's or session's
    process fails for a non-administrator RPCSS (`src/kernel/proc/security.c`
    `security_query_process`), RPCSS refuses its notes, and the client releases as before 0054
    (a refused note was not applied, so its losses go ahead) but is not covered;
  - a loss note that failed while RPCSS may hold this process's gains: the reference stays
    held and RPCSS releases it when the process ends, unless the failed note had in fact been
    applied (an ambiguous transport error), in which case nobody releases it;
  - a RemRelease that failed after its note was applied;
  - a set of an ended process whose RPCSS ended too (RPCSS restarted in the session).
- A crashed or killed *server* can leave its class registration in RPCSS (unchanged Wine
  behaviour, not examined here).
- A server that never answers a release is abandoned after 5 s per OXID (the thread stays
  blocked; at most 16 such threads), and the references it should have released stay.
- References of cross-process COM used before any activation started RPCSS (OLE drag-and-drop,
  the OLE clipboard) are not noted and not covered.
- **Security gap (predates this lane): COM pipes are not isolated per user or session.**
  `\pipe\OLE_<oxid>` and `lrpc\irpcss` live in the one global named-pipe namespace with no
  credential checks (`src/kernel/proc/channel_npipe.inc`), the kernel has no pipe
  impersonation, RPCSS is one machine-wide Windows 9x-style process (patch 0002), and Wine's
  stub manager keeps no per-client accounting. Any process that learned an OBJREF can already
  call RemRelease on its owner's pipe; with patch 0054 it can also note references it never
  held under its own (or, because RPCSS takes the process id from the note, another live
  process's) id, and RPCSS releases them when that process ends. The bounds of §4 limit the
  amount (0x10000 per interface, 4096 interfaces, 63 processes, 5 s per release call). IPIDs
  carry about 62 random bits (`UuidCreate`), so they cannot be guessed without an OBJREF.
  Closing this needs per-user pipe ACLs or a kernel-provided client identity on pipes (the
  role of `GetNamedPipeClientProcessId`, which 0054 already uses through
  `I_RpcBindingInqLocalClientPID` when rpcrt4 can answer it); it belongs to the security
  contract's gap list.
- {AA7E2066-…} still fails to marshal after `iKernel /UNREGSERVER` (Wine reads the proxy/stub
  registration from the registry at each marshal). It does not keep IKernel alive and was not
  changed.

## 7. Round 2 (review of `5a389d28a`: SHIP WITH FIXES)

Review: `build/lead-scratch/comclean-review.md` (main tree). Every change stays inside patch
0054.

| Finding | Change |
| --- | --- |
| 1 (medium): zero clamp plus a gain noted outside `remoting_mutex` could over-release | RPCSS keeps signed counts, never clamped, and releases only positive ones; `unmarshal_object` adds and notes its gain under the proxy manager's `remoting_mutex` |
| 2 (low): rundown tied to the RPCSS connection; failed notes | RPCSS waits on a SYNCHRONIZE handle to the client process (one watcher thread, `WaitForMultipleObjects`); a loss reaches the server only after its note was applied; a failed RemRelease is not noted back; combase no longer holds a set handle (no lock, nothing to drop) |
| 3 (medium, record) | `config/wine-upper.json` carries only the combase.dll and rpcss.exe entries, the `fit` totals combase changes, combase's two `load/*/pe_sha256` lines (`validate()` refuses a qualified PE whose evidence hash differs) and the 0054 pin. The core, evidence, adapter and newlib hashes of this worktree are not recorded |
| 4 (medium, tests) | `oopcom.c`: orphan-share-killed, orphan-share-exit, orphan-share-gone (the client's own proxy marshalled to a holder with `CoMarshalInterface`); `tests/host/win32/rpcss_refs_test.c` compiles the patched RPCSS and combase sections natively |
| 5 (low, security) | caps (§4 decision 3), release calls bounded to 5 s per OXID, the security gap recorded in §6 |
| 6 (speed) | measured below; no further change (the process-wide lock went with finding 2) |
| 7 (nit) | comment at the `I_RpcSendReceive` call |

### Cost of a note (finding 6)

Scratch probe on H1 (not committed): an `oopcom` client with one single-threaded apartment
server, three rounds of 400 `IOopTest::Add` calls and 400 cycles of
`CoMarshalInterface` + `CoUnmarshalInterface` + Release of its proxy in its own apartment.
Each cycle makes exactly two notes with 0054 (−2 shared, +2 unmarshalled) and no server call.

| PEs | 400 Add calls | 400 marshal cycles |
| --- | ---: | ---: |
| base (recipe without 0054, `f48abbf5…`/`84a8d310…`) | 4116, 4114, 4112 ms | 32, 30, 29 ms |
| round 2 (`5d83c319…`/`3e89a796…`) | 4117, 4108, 4118 ms | 2794, 2845, 2850 ms |

A note costs about 3.5 ms on H1, a third of one cross-process call there (10.3 ms); calls
without reference changes are unaffected. H1 timings are the host model's (a socket per
request, waits polled every millisecond), not the guest kernel's. A reference change already
costs a server round trip in most paths (RemAddRef, RemRelease, activation); the notes add one
local call to RPCSS per change, and a proxy's whole life (unmarshal, release) two. This is not
significant for the COM traffic of installers (the IS6 flow) and was not changed further.

### Host suites (round 2)

`test_ikernel` (6), `test_rpc_np_transport` (2, the new `test_reference_notes`),
`test_npipe`, `test_kernel_core` (12), `test_registry` (29), `test_host_services` (33),
`test_wine_upper` (26; skipped: the conformance unit and the local audit, whose core PEs differ
from the record here; the local audit passes against this worktree's full local record). Exact
commands and exit codes: `build/codex/comclean-report.md` (worktree).
