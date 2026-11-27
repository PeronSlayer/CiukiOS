# fx-bc-oleoop: out-of-process OLE (CLSCTX_LOCAL_SERVER)

Directive: `docs/directives/fx-bc-round7.md`, lane `oleoop` (2026-11-11). It takes over the
round-4 handover of `fx-bc-ax8` (`docs/validation/fx-bc-ax8.md` section 8), on top of the
round-4 Win32 named pipes (kernel call 102, `sdk/win32/kernel32/npipe.c`).

## 1. Windows 98 behaviour and sources

- **Local servers.** A class registered under `HKCR\CLSID\{clsid}\LocalServer32` is an EXE
  that COM starts with the `-Embedding` switch; the server calls
  `CoRegisterClassObject(CLSCTX_LOCAL_SERVER)` and the client receives a proxy to its class
  object. Microsoft: [LocalServer32](https://learn.microsoft.com/en-us/windows/win32/com/localserver32),
  [CoRegisterClassObject](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-coregisterclassobject),
  [CoGetClassObject](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-cogetclassobject).
- **RPCSS on Windows 9x.** Windows 95/98 have no service control manager. The COM class table
  and endpoint mapper process, `RPCSS.EXE`, lives in `Windows\System` and runs as an ordinary
  process ([KB Q165101](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/165/101.HTM):
  "make sure that Rpcss.exe in the Windows\System folder is running"; DCOM98 ships RPCSS.EXE,
  [Q196208](https://infania.net/misc/kbarchive/kb/196/Q196208/index.html)). Windows 9x cannot
  launch servers for remote clients; local activation starts them.
- **Wine 10.0** (the pinned archive): `dlls/rpcrt4/rpc_transport.c` (ncacn_np and ncalrpc,
  ncalrpc implemented over `\\.\pipe\lrpc\<endpoint>` named pipes), `dlls/combase/rpc.c`
  (`start_rpcss`, the `irpcss` calls, `rpc_get_local_class_object`, `create_server`,
  `rpc_register_local_server`, `rpc_start_remoting`), `programs/rpcss/rpcss_main.c` (the class
  table, ROT and endpoint mapper), `dlls/actxprxy` (the IServiceProvider proxy that the local
  server's class object travels through).
- This is a Win32 personality feature, not an NTVDM or V86 matter.

## 2. Decisions

1. **Transport over kernel32, not new ntdll calls.** Patch 0001 now keeps Wine's ncacn_np and
   ncalrpc code and replaces only its NT calls by their documented Win32 equivalents on the
   round-4 pipes: `ReadFile`/`WriteFile`/`ConnectNamedPipe` with an OVERLAPPED (layout and
   meaning of Internal/InternalHigh equal the IO_STATUS_BLOCK; ERROR_MORE_DATA is
   STATUS_BUFFER_OVERFLOW), `CancelIoEx` for `NtCancelIoFileEx`. No ntdll surface is added, and
   the kernel32 overlapped machinery (round 4) is the single implementation. TCP and HTTP stay
   out (no remote DCOM, as Windows 9x cannot serve remote activation anyway). A failed listen
   now releases its event (upstream leaked it).
2. **No impersonation.** The Windows 98 model has no tokens. The pipe impersonation returns
   RPC_S_OK without an identity change (the outcome upstream already gives when
   `ImpersonateNamedPipeClient` fails); `GetNamedPipeClientProcessId` (Vista) is not imported
   and the client-PID query returns RPC_S_INVALID_BINDING, upstream's failure value.
3. **RPCSS as the Windows 9x process.** Patch 0002 restores the upstream RPCSS calls,
   local-server activation and remoting in combase; `start_rpcss` starts
   `GetSystemDirectory()\rpcss.exe` detached, waits for `\\.\pipe\lrpc\irpcss` for at most
   30 s (upstream's service bound), fails at once on a non-zero exit, and returns FALSE when the
   endpoint already listens (so a real failure ends the RPCSS retry loop instead of restarting).
   `rpcss.exe` is built GUI-subsystem (no console window) with the system MSVCRT; its
   `wWinMain` serves directly, one instance per session (named mutex `CiukiOS.RpcSs`, a second
   instance exits 0 and the starter keeps waiting). The SCM entry points are not built.
4. **Upstream activation paths kept.** `create_local_service` and the WOW64 branch of
   `create_server` now bind five documented W21 failures (OpenSCManagerW, OpenServiceW,
   StartServiceW, Wow64Disable/RevertWow64FsRedirection), as on Windows 9x; they are recorded
   `f5-20c` decision rows and W21-bound imports in `config/wine-upper.json`.
5. **ACTXPRXY reused.** `rpc_get_local_class_object` unmarshals the server's IServiceProvider;
   its proxy lives in Wine's ACTXPRXY. `actxprxy` joins the upper modules (patch 0025: system
   MSVCRT), and its WINE_REGISTRY rows join the w32srv OLE defaults
   (`scripts/win32/wsh_registration.py` OLE_DLLS, `apps/w32srv/ole_defaults.inc`). The OLE
   component marker carries a table version (now 2), so a persisted hive written with the
   older table receives the new rows at the next start; present values are kept. The upper
   exercise (`src/probes/win32_upper/exercise.c`) gains an ACTXPRXY branch and the
   `w32-upper-dlls-qemu-t23` counts go from 19 to 20.
6. **Recipe and image.** `scripts/win32/wine_upper.py` builds `PROGRAMS` (rpcss) with the
   upper set, records them under `programs` with their install path and resolved imports
   (validate refuses an unresolved import), and `upper_dlls.stage_programs` stages
   `/WINDOWS/SYSTEM/RPCSS.EXE` when the reused DLLs it imports are qualified. `record()` now keeps
   the hand-maintained `direct3d_candidates` section (it dropped it before).
7. **Base packing.** COMBASE and RPCRT4 grew by one page each, so every later upper DLL moved
   and all PEs after OLE32 changed hash; the whole set is requalified (H0/H1) on the new hashes.

## 3. Tests that fail on the old code

- `tests/host/win32/test_rpc_np_transport.py` (new; `rpc_np_transport_test.c`,
  `rpc_np_shim.h`): extracts `rpc_transport.c`, `combase/rpc.c` and `rpcss_main.c` from the
  pinned archive, applies the recipe's patches, and compiles the patched upstream ncacn_np /
  ncalrpc section and `start_rpcss` over the production kernel32 pipe layer (`npipe.c`,
  `files.c`, `wide.c`) and the call-102 model, i686 (`-m32`), ASan/UBSan/LeakSanitizer, real
  threads. It covers endpoint creation and listening through the protseq wait array, two
  connections with handoff and re-listen, RPC fragments read header-first (ERROR_MORE_DATA),
  reads pending in the overlapped worker, the zero-byte wait, close_read and cancel_call,
  broken pipes, the manager event, towers, the local identity calls, and start_rpcss (detached
  `C:\WINDOWS\SYSTEM\rpcss.exe`, no restart while listening, second instance, init failure).
  On the old patches the transport section does not exist ("absent from the patched Wine
  source") and `start_rpcss` is `return FALSE`.
- `tests/host/win32/test_oleoop_fixture.py` (new): the guest fixture builds for i686 and binds
  only real exports; the record carries RPCSS.EXE and ACTXPRXY; the IServiceProvider proxy is
  registered in the OLE defaults (all absent before).
- `tests/host/win32/wine/test_wine_upper.py`, `test_cached_upper.py`: the record (new patch
  names, programs, ACTXPRXY) and the H0/H1 evidence on the new hashes.

## 4. Guest check (lead, QEMU)

`oleoop.exe` (`src/probes/win32_oleoop/localsrv.c`, built by `scripts/win32/oleoop_fixture.py`)
is its own client and LocalServer32. Run it from the desktop (or a runner case) on an image
whose `config/wine-upper.json` qualifies the rebuilt set. Expected `OutputDebugStringA` records
on serial (`/usr/bin/grep -a OLEOOP`), in this order for the client, with the server's lines
interleaved:

```
OLEOOP client registered hr=0x00000000
OLEOOP client init hr=0x00000000
OLEOOP server init hr=0x00000000
OLEOOP server register hr=0x00000000
OLEOOP client getclassobject hr=0x00000000
OLEOOP server lock hr=0x00000000 / OLEOOP client lock hr=0x00000000
OLEOOP server create hr=0x00000000 / OLEOOP client createinstance hr=0x00000000
OLEOOP client queryinterface hr=0x00000000
OLEOOP server unlock hr=0x00000000 / OLEOOP client unlock hr=0x00000000
OLEOOP client PASS hr=0x00000000
OLEOOP server revoke hr=0x00000000
```

Also expected: a `rpcss.exe` process (C:\WINDOWS\SYSTEM\RPCSS.EXE) that stays resident, and no
`[w32]` fault line. `getclassobject` failing with 0x800706ba (RPC_S_SERVER_UNAVAILABLE) points
at RPCSS start; 0x80040154 at the registration; 0x80004002 at the IServiceProvider proxy.

## 5. Known limits

- No remote DCOM (TCP/HTTP transports not built; Windows 9x cannot serve remote activation).
- No impersonation or per-pipe security (no NT tokens).
- The overlapped kernel32 layer runs one worker thread per pending pipe request (round 4
  design); an RPC connection that waits for data holds one worker.
