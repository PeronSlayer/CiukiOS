# fx-comclean: out-of-process COM servers are released when their client dies

Directive: `docs/directives/fx-comclean.md` (2026-12-08). Base `1d728f97b` (upd13s).
Record written 2026-12-08 05:15 CET. Host evidence only (H1); no image was built.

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

- `include/wine/irpcss.idl`: `typedef [context_handle] void *irpcss_ref_set`,
  `irpcss_refs_open`, `irpcss_refs_note`. They are appended, so no procedure number moves.
- `dlls/combase/marshal.c` `ifproxy_note_refs`, called from:
  - `ifproxy_get_public_ref` (+5, after the RemAddRef succeeded);
  - `ifproxy_release_public_refs` (−n before RemRelease, +n back if it failed);
  - `Proxy_MarshalInterface` (−shared, when references are handed to another apartment);
  - `unmarshal_object` (+cPublicRefs).

  Not noted: objects of the noting process (the OXID carries its exporter's PID), the
  IRemUnknown proxies, and SORF_NOPING / no-lifetime-management references.
- `dlls/combase/rpc.c` `rpcss_note_refs`: one set per process, opened lazily. It never starts
  RPCSS. On RPC_X_SS_CONTEXT_MISMATCH or an unavailable or failed RPCSS, the handle is dropped
  with `RpcSsDestroyClientContext`.
- `programs/rpcss/rpcss_main.c`:
  - `irpcss_refs_note` keeps (OXID, IRemUnknown IPID, IPID, count), clamped at zero.
  - `irpcss_ref_set_rundown` runs when the client's connections close at process end. On a
    thread of its own it calls `IRemUnknown::RemRelease` for each IPID still held, through
    `\pipe\OLE_<oxid>`, with the IRemUnknown IPID as the object UUID.
  - The request is built as combase's channel builds one: version 0.0, empty transfer syntax,
    a 32-byte ORPCTHIS with ORPCF_LOCAL and no extensions, then `cInterfaceRefs`, the
    conformance and one REMINTERFACEREF. A MIDL-generated client stub was tried first; combase
    refused its bind (NDR transfer syntax against an empty registered one, RPC_S_SERVER_UNAVAILABLE).
  - A server that has ended answers with an error, and nothing is left to release there.

Decisions taken here:

1. **Exact per-IPID release.** RPCSS gives back exactly the public references the dead client
   held. [MS-DCOM] instead decrements per OID and reclaims the OID at zero. On one machine
   RPCSS knows each interface's count, which is the same outcome without a reclaim
   primitive in Wine's stub manager.
2. **Notes never start RPCSS.** A process that notes references already talks to RPCSS through
   activation.
3. **At most 4096 entries per set**, so a misbehaving client cannot grow RPCSS without bound.
4. **Local process death replaces ping timeouts** (the directive allows this). There is no
   remote DCOM on CiukiOS (Windows 9x default `EnableRemoteConnect=N`; fx-oopcom).
5. **H1 fidelity.** `host_services.py` keeps the code TerminateProcess gave (the kernel's
   behaviour); the host process itself is killed with SIGKILL.
6. **Census fix.** `census.py` polls every child before it reads exit codes.

## 5. Evidence

Upper PEs, built twice from the recipe (byte-identical) and recorded in `config/wine-upper.json`:

| File | SHA-256 |
| --- | --- |
| combase.dll | `0bbf2013e7bd009df5eeab28c7df636b51395018c5dcaea5c7735f41dd3a9a5f` (was `f48abbf583e6…`) |
| rpcss.exe | `9dbc2857d08ff3ba90a7ac2d95ba1fefb1f68897c8fd35dabd4ebb219eb7f391` (was `84a8d3108c24…`) |

combase's SizeOfImage grows from 0x41000 to 0x42000. Its 64 KiB-aligned successor is unchanged
(oleaut32 at 0x746a0000), so no recorded base moves. 30 DLLs stay qualified.

The `oopcom` matrix (`test_ikernel.LocalServerTests.test_oopcom_scenarios`):

| Step | With the fix | HEAD rpcss.exe (no rundown) |
| --- | --- | --- |
| orphan-killed (holder TerminateProcess(99)) | server gone in 33 ms | timeout 20 s |
| orphan-exit (holder ExitProcess without Release) | server gone in 29 ms | timeout 20 s |
| orphan-stays (own object, second holder killed) | server stays (wait 258), Add 20+22 = 42 | — |
| orphan-shared (after own Release) | server gone in 4 ms | timeout 20 s |
| every earlier fx-oopcom step | pass | pass |

The `—` in the orphan-stays row: in the control run the server from the earlier steps was still
there and timed out during this step (0x800706ba).

Host suites (nice 19, one at a time): `test_ikernel` (6), `test_registry` (29), `test_npipe`,
`test_rpc_np_transport` (which now applies 0040 and 0054 whole and checks 0054's entry points),
`test_comm_io`, `test_kernel_core` (12), `test_host_services` (33) and `test_wine_upper`
(26, conformance skipped: no `conformance-build` here). All pass.

## 6. Remaining gaps

- No ping-timeout path: a client hung forever (alive, never releasing) keeps its server, as on
  Windows until the client ends.
- References in flight at the moment of death are released at most once. A gain is noted only
  after it is made, so a process that dies in that window leaves those references behind, as
  before the fix.
- A crashed or killed *server* can leave its class registration in RPCSS (unchanged Wine
  behaviour, not examined here).
- A single-threaded server that never pumps messages blocks the RPCSS release thread for that
  client; other clients are not affected.
- {AA7E2066-…} still fails to marshal after `iKernel /UNREGSERVER` (Wine reads the proxy/stub
  registration from the registry at each marshal). It does not keep IKernel alive and was not
  changed.
