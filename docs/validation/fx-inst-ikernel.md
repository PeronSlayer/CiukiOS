# fx-inst-ikernel: InstallShield 6/7 IKernel engines over DCOM local servers

Directive: `docs/directives/fx-inst-ikernel.md` (lane 4 of fx-instcensus, upd12). Host evidence only (H1); the
QEMU case `acc-installer-is6` and the guest checks are the lead's. This record concerns Windows 95/98 Win32
installers and Windows 98 SE DCOM; Windows NT's NTVDM is not involved.

## 1. Family facts and sources

- **InstallShield 6 (IKernel).** The sample (a 2000 game demo, see 5) is an InstallShield self-extractor
  (PackageForTheWeb: `pftw1.pkg` in `%TEMP%\pftNNNN~TMP`) holding `Setup.exe`, `Setup.ini`, `setup.inx`,
  `data1.cab`/`data1.hdr`/`data2.cab`, `layout.bin` and `ikernel.ex_`. `Setup.exe` expands `ikernel.ex_` to
  `C:\Program Files\Common Files\InstallShield\engine\6\Intel 32\IKernel.exe`, runs it with `/REGSERVER` and then
  calls `CoCreateInstance({91814EC0-B5F0-11D2-80B9-00104B1F6CEA}, CLSCTX_LOCAL_SERVER)` ("InstallShield setup
  kernel", ProgID `Setup.Kernel.1`). The registration it writes (measured on H1): `LocalServer32` = the short path
  of `IKernel.exe`; the type library `{91814EB1-...}` 1.0 = `IKernel.exe` itself; 39 interfaces
  (`ISetupKernel`-family: `ISetupCABFiles`, `ISetupCopyFiles`, `ISetupRegistry`, `ISetupShell`, `ISetupReboot`,
  `ISetupSharedFiles`, `ISetupFileRegistrar`, ...) all with `ProxyStubClsid32` = `{00020424-...}`
  (PSOAInterface, the OLE Automation type-library marshaler) and `TypeLib` = `{91814EB1-...}`. Their type library
  imports the OLE Automation library (`StdOle32.tlb`, `{00020430-0000-0000-C000-000000000046}`).
  `IKernel.exe` is a single-threaded-apartment server (`CoInitialize`); `Setup.exe` is an STA client, and IKernel
  calls back into objects of `Setup.exe`.
- **DCOM on Windows 98.** Local servers: Microsoft
  [LocalServer32](https://learn.microsoft.com/en-us/windows/win32/com/localserver32),
  [CoRegisterClassObject](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-coregisterclassobject);
  RPCSS on Windows 9x is an ordinary process (KB Q165101, see `docs/validation/fx-bc-oleoop.md`). Standard
  marshalling: [MS-DCOM](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/4a893f3d-bd29-48cd-9f43-d9777a4415b0)
  (an IPID is an opaque 128-bit interface identifier, meaningful only to the exporting object exporter);
  type-library marshalling (PSOAInterface) and the OLE Automation library STDOLE2.TLB / STDOLE32.TLB in the
  Windows system directory: Microsoft
  [Type libraries and the Object Description Language](https://learn.microsoft.com/en-us/windows/win32/automat/type-libraries-and-the-object-description-language),
  [LoadRegTypeLib](https://learn.microsoft.com/en-us/windows/win32/api/oleauto/nf-oleauto-loadregtypelib).
- **Wine 10.0** (the pinned archive): `dlls/combase/rpc.c` (`create_server`, `start_rpcss`, `CoWaitForMultipleHandles`
  in `combase.c`), `dlls/combase/stubmanager.c` (`generate_ipid`, `ipid_to_ifstub`), `dlls/combase/apartment.c`,
  `dlls/ole32/usrmarshal.c` (`IClassFactory_LockServer_Proxy`), `dlls/stdole2.tlb`, `dlls/stdole32.tlb`,
  `include/unknwn.idl` (`[call_as(LockServer)] RemoteLockServer`).
- **USER.** Microsoft [GetQueueStatus](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getqueuestatus)
  and [MsgWaitForMultipleObjectsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjectsex)
  (`QS_ALLPOSTMESSAGE` 0x0100); [CharNextExA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-charnextexa),
  [CharPrevExA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-charprevexa) (Windows 98 USER32
  exports; Wine 10.0 `dlls/kernelbase/string.c`).
- **File mappings.** Microsoft [CreateFileMapping](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createfilemappinga),
  [MapViewOfFile](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-mapviewoffile),
  [UnmapViewOfFile](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-unmapviewoffile):
  a read-write section larger than the file extends it; a view keeps its section, a section its file.

- **TEB.** The NT 5.x TEB layout past `TlsSlots` (`TlsLinks` 0xF10, `ReservedForNtRpc` 0xF1C, `ReservedForOle` 0xF80,
  `TlsExpansionSlots` 0xF94): Geoff Chappell, [TEB](https://www.geoffchappell.com/studies/windows/win32/ntdll/structs/teb/index.htm);
  Wine 10.0 `dlls/rpcrt4/rpcrt4_main.c` (`get_or_create_threaddata`: `NtCurrentTeb()->ReservedForNtRpc`) and
  `dlls/combase/combase.c` (`ReservedForOle`).
- **Compound files and locks.** Microsoft [LockFileEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex)
  / [LockFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfile) (a second handle's
  conflicting request fails with ERROR_LOCK_VIOLATION, an unlock must match a held range with ERROR_NOT_LOCKED);
  Wine 10.0 `dlls/ole32/filelockbytes.c` (`get_lock_error`, `FileLockBytesImpl_LockRegion`) and the CiukiOS kernel's
  `W32_F_LOCK` (`src/kernel/proc/win32/files.c`).
- **C++ exceptions.** The Visual C++ 6 runtime's `__CxxFrameHandler` validates its function-info, handler and
  throw-info pointers with `IsBadReadPtr`/`IsBadCodePtr` and calls `terminate()` on failure (Microsoft Visual C++ 6.0
  CRT source `frame.cpp`, `_ValidateRead`/`_ValidateExecute`); ILog.dll imports `IsBadReadPtr`, `IsBadWritePtr` and
  `IsBadCodePtr`.
- **Waits.** Microsoft [MsgWaitForMultipleObjectsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjectsex)
  (`MWMO_INPUTAVAILABLE`: without it only input that arrived since the last queue call ends the wait) and the kernel's
  `wait_ready` (`src/kernel/proc/win32/wait.c`).

## 2. Defects found and decisions

The census row of the IS6 sample went, in order: refused at load (USER32 `CharNextExA`) -> "not enough space on
drive C:" (H1 refused a read-write file section) -> "file in use" -> "Setup failed to launch installation engine"
(E_INVALIDARG) -> RPC_E_INVALID_OBJECT -> TYPE_E_CANTLOADLIBRARY (no stdole) -> a cross-process deadlock (H1) ->
"Error extracting support files: (0x80030001)" (H1 had no byte-range locks) -> IKernel `abnormal program termination`
(a first-chance access violation in rpcrt4, then a C++ exception judged corrupt) -> Setup runs to its exit; see
section 5 for the current stage.

### Production (image) changes

1. **USER32 `CharNextExA`/`CharPrevExA`** (`sdk/win32/user32/text.c`): implemented as Wine 10.0 kernelbase does
   (a DBCS lead byte of the given code page and its trail byte are one character); USER imports
   `IsDBCSLeadByteEx`. Before, every program importing them (InstallShield's launcher) was refused at load.
2. **USER32 `QS_ALLPOSTMESSAGE`** (`sdk/win32/user32/messages.c`, `w32/user32.h`): `MsgWaitForMultipleObjectsEx`
   refused the bit with ERROR_INVALID_PARAMETER; Wine's `CoWaitForMultipleHandles` waits with
   `QS_SENDMESSAGE | QS_ALLPOSTMESSAGE | QS_PAINT` in every single-threaded apartment, so every outgoing
   cross-process call of an STA client failed with E_INVALIDARG (0x80070057). USER waits for it as
   `QS_POSTMESSAGE` (the kernel's wake bits stay the Windows 98 set); `GetQueueStatus` reports it.
3. **combase IPID apartment tag** (Wine patch `0040-combase-apartment-ipid-tag.patch`): upstream puts the low 16
   bits of an STA's thread id in IPID `Data2` and finds the apartment by comparing them with the full 32-bit id.
   That holds only for Windows NT's small client ids; Windows 98 thread ids are 32-bit values, and CiukiOS's grow
   through the session (`src/kernel/proc/thread.c`: a global counter up to 0x7fffffff). After 65,535 thread
   creations in a session (kernel32 creates one per pending overlapped pipe call), and always on H1 (Linux ids),
   every call into an out-of-process STA object failed with RPC_E_INVALID_OBJECT (0x80010114). Decision: each STA
   gets a 16-bit tag unique among the live apartments of its process (never 0, the MTA marker, or 0xffff, the
   IRemUnknown marker); `ipid_to_ifstub` resolves a tag only for IPIDs of its own process (`Data3`). IPIDs stay
   opaque to other processes ([MS-DCOM]); the RPC protocol is unchanged.
4. **OLE Automation type libraries** (`scripts/win32/wine_upper.py` TYPELIBS, `upper_dlls.stage_typelibs`,
   `scripts/build_image.py`, `scripts/win32/wsh_registration.py` OLE_DLLS, `apps/w32srv/ole_defaults.inc`, OLE
   table version 3): Wine 10.0's data-only `stdole2.tlb` (2.0) and `stdole32.tlb` (1.0, `widl --oldtlb`) are built
   with the upper recipe (no code; resource-only PEs) and staged as `C:\WINDOWS\SYSTEM\STDOLE2.TLB` and
   `STDOLE32.TLB`, where Windows 98 keeps them; their own WINE_REGISTRY scripts give
   `HKCR\TypeLib\{00020430-...}\1.0` and `\2.0`. They are listed first in OLE_DLLS so OLEAUT32's rows for the
   stdole2 dispinterfaces keep their names and proxies. Without them OLEAUT32 built no proxy or stub for any
   IDispatch-derived typelib-marshalled interface (TYPE_E_CANTLOADLIBRARY 0x80029c4a, "failed hreftype").
5. **ole32 `IClassFactory::LockServer` through a proxy** (Wine patch `0042-ole32-classfactory-lockserver.patch`):
   upstream answered E_NOTIMPL; `unknwn.idl` declares `[call_as(LockServer)] RemoteLockServer`, so the proxy now
   sends RemoteLockServer and the stub calls the class object's `LockServer` (as `CreateInstance` already does).
   The authored local-server pair (`oleoop.exe`) locks and unlocks its server this way.
6a. **TEB layout** (`sdk/win32/include/w32/ntdll.h`, `docs/design/win32-personality-contract.md`): the core's private
    TEB extension began at `0xF10`, inside the NT 5.x TEB fields the reused Wine DLLs use (`ReservedForNtRpc` `0xF1C`,
    rpcrt4's per-thread data; `ReservedForOle` `0xF80`, combase's). `kernel32` keeps a TLS generation word per slot in
    `CoreTlsGeneration[]`: once IKernel's C runtime used TLS slot 3 the word at `0xF1C` was 1, rpcrt4 took it for its
    thread-data pointer, `EnterCriticalSection(1 + 8)` faulted in the first outgoing call and the engine saw
    RPC_E_... / 0xC0000005 from every proxy call (`IRemUnknown_RemRelease`, callbacks into Setup) until it aborted.
    The extension moves to `0x1000` (`NtReserved[0x1000-0xF10]` pad, `_Static_assert`), inside the kernel's `private2`
    region of the frozen 8 KiB `ciuki_w32_teb` (no kernel record changes). Windows 9x's own TEB differed anyway; no
    application reads these words.
6. **Upper record.** `combase.dll` and `ole32.dll` change hash; no base moves. The set was built twice
   identically, re-recorded (`wine_upper.py record`), the H0 binding and H1 DllMain evidence rerun and
   `record-evidence` requalified the 20 PEs (see the report for the hashes). Upstream conformance units must be
   rerun by the lead (`wine_upper.py conformance-build`, then `test_h1_upstream_conformance_units`).

### H1 harness (test-only) changes

7. **Named pipes across processes** (`tests/host/win32/installers/h1_npipe.c`, kind-6 requests, `h1_game.c`
   `npipe_gate`): H1 answered call 102 with ENOSYS, so RPCSS, local servers and every ncalrpc endpoint failed.
   The broker keeps the call-102 semantics of the host model `npipe_gate.c` in the fixture services, shared by all
   processes of a run, with per-process descriptors; a call that would block is retried by the adapter with its
   ticket lock released.
8. **Full-size worker TEBs** (`h1_game.c`): H1 gave worker threads a one-page TEB; the kernel maps
   CIUKI_W32_TEB_SIZE (8 KiB) and ntdll's `__wine_dbg_strdup` buffers lie in the second page (RPC server threads
   faulted at their first debug string).
9. **DETACHED_PROCESS and priority classes** accepted by the H1 spawn (combase starts RPCSS and every local server
   with DETACHED_PROCESS).
10. **Read-write file sections** (`h1_services.c`): PAGE_READWRITE / PAGE_WRITECOPY sections, FILE_MAP_WRITE and
    FILE_MAP_COPY views, write-back of changed pages at flush/unmap, file growth, section lifetime tied to its
    handle and views (with a duplicate of the file handle); `DuplicateHandle` within a process (`host_services.py`).
11. **Message-aware handle waits** (`h1_game.c` `thread_wait`): a `MsgWaitForMultipleObjects(Ex)` with handles now
    also ends on the queue's wake bits, as the kernel's wait does; before, an STA waiting for an outgoing call never
    ran the incoming call posted to its apartment window, and IKernel and Setup hung on each other.
12. **System files staged as on the image** (`test_is5boot.stage_upper_files`): RPCSS.EXE, STDOLE2.TLB, STDOLE32.TLB.
14. **Byte-range locks** (`host_services.py` actions 20/21 = `W32_F_LOCK`/`W32_F_UNLOCK`, as `src/kernel/proc/win32/files.c`):
    H1 answered ERROR_CALL_NOT_IMPLEMENTED (120); Wine's `FileLockBytes` (compound files, `StgCreateDocfile`, which
    IKernel uses for InstallShield's log database) maps it to `STG_E_INVALIDFUNCTION` ("Error extracting support
    files"). Locks belong to the file handle, conflict across handles when either is exclusive
    (ERROR_LOCK_VIOLATION 33; the waiting form fails too, the fixture has no second thread to release it),
    an unlock must name a held range (ERROR_NOT_LOCKED 158), and they end with their handle.
15. **VirtualQuery of stack pages** (`h1_services.c` `memory()`, `h1_game.c` `h1_game_stack_query`): the adapter
    reported thread stacks as free memory, so `IsBadReadPtr`/`IsBadWritePtr` (which use the query path) failed on every
    automatic object, and a Visual C++ 6 runtime's `__CxxFrameHandler` (ILog.dll) judged a thrown exception's records
    invalid and terminated the process (`abnormal program termination`).
16. **Session pump and new-input waits** (`h1_game.c`): `W32_SVC_SESSION` answers "none pending" as the kernel does
    (every message dispatch polled it and logged an ENOSYS record; a long-running installer's capture filled with
    them); a handle wait without `MWMO_INPUTAVAILABLE` (`W32_WAIT_NEW_INPUT`) ends only for input that arrived since the
    queue was last read (`changed`, set by posts and newly marked classes, cleared by a peek), as `wait_ready` does.
    Before, `CoWaitForMultipleHandles` (which dispatches only COM calls) spun on a pending paint.
13. The fx-instcensus harness fixes (desktop keyword, accessibility-publication RESULT) are applied with identical
    text, so the merge with that lane is mechanical.

## 3. Tests that fail on the old code

- `tests/host/win32/installers/test_ikernel.py`
  - `BrokerTests` (3): call-102 semantics across processes (connect, message mode, peek, EPIPE after a client
    exit, WaitNamedPipe deadline, cancel generations, dup/close, hostile records). Old code: no broker.
  - `LocalServerTests.test_local_server_round_trip`: the authored client/LocalServer32 pair
    (`src/probes/win32_oleoop/localsrv.c`) on H1 with RPCSS.EXE: class object, LockServer, CreateInstance,
    QueryInterface, revoke. Old code: CreateNamedPipe ENOSYS, CoGetClassObject E_INVALIDARG; then the worker TEB
    fault; then LockServer E_NOTIMPL.
  - `EngineSurfaceTests.test_engine_surface` (`ikernel_fixture.c`): CharNextExA/CharPrevExA, a read-write
    mapping written back, the file free again after the section, file growth, DuplicateHandle. Old code: load
    refusal (CharNextExA), then the read-only H1 sections.
  - `EngineSurfaceTests.test_engine_surface` also covers, each failing on the old code: byte-range locks of two handles
    (`lock-conflict`, `unlock-unheld`, `lock-freed-by-close`: error 120 before), the NT TEB tail
    (`teb-nt-tail`: `0xF1C` held 1 after TLS slot 3 was set), committed stack pages (`stack-readable`,
    `stack-writable`: free before) and new-input waits (`wait-after-peek`: returned at once before).
- `tests/host/win32/test_registry.py` (the OLE table reproduces from the new upper PEs) and
  `tests/host/win32/wine/test_wine_upper.py` (record, typelib set and install paths).

## 4. Guest check (lead, QEMU `acc-installer-is6`)

Also: the guest TEB change (6a) means every Win32 process maps its private extension at `0x1000`; `[win32]` records and
the `w32-upper-dlls` exercise must show no change. RPC proxy calls from an STA after a TLS slot above 2 is allocated
(IKernel) must return their HRESULTs instead of faulting.

On an image built from this tree: `C:\WINDOWS\SYSTEM\STDOLE2.TLB` and `STDOLE32.TLB` present (staged by the image
script), `HKLM\Software\CiukiOS\Components\OLE` `Installed` = 3, and the OLEOOP lines of
`docs/validation/fx-bc-oleoop.md` section 4 all with `hr=0x00000000` (lock/unlock included). For the IS6 demo:
`RPCSS.EXE` and `IKernel.exe -Embedding` start, no `[w32]` fault line, the program folder and its Uninstall key
are written. `[win32] is5 path=` records are unchanged (this lane does not touch the IS5 chain).

## 5. Census rows (H1, 2026-11-18, this tree; `tests/host/win32/installers/census.py`)

| id | Stage | What runs / first blocker |
| --- | --- | --- |
| `is6-mdk2` | `ui`, Setup and the SFX exit 0 | PackageForTheWeb SFX -> `Setup.exe` -> language dialog -> engine copied to Common Files, `IKernel.exe /REGSERVER`, `CoCreateInstance` over DCOM, 14 calls through typelib-marshalled proxies, support files (ILog.dll, a log database in a compound file) extracted and registered, `/UNREGSERVER` twice, Setup exits 0 after the "preparing" window: its script does not reach a wizard dialog, no game files are copied; the `-Embedding` IKernel instance does not exit when Setup has released its objects (census timeout). |
| `is-ar505` | `ui` | `RP505ENU.EXE` (IS 5.5, PE engine `_INS5576._MP`) needs a writable download folder (it opens its own file for writing; the read-only D: gives "The media is write protected"): `census.py` copies it to `C:\DOWNLOAD` (`WRITABLE`). It extracts the whole product (132 files, 42 MB) to `%TEMP%`, starts `_INS5576._MP`, which reads `_INS0432.INI`, `_isenv31.ini`, `layout.bin` and `os.dat` and calls `ExitProcess(4)` after an `CreateFileA("")`; `Setup.exe` then waits. This is the IS5 engine chain (`is5boot`, owned by fx-wormsauto), not IKernel. |
| `isx2` | `ui` | PackageForTheWeb wizard (438x312) shows; the harness' Enter creates two 640x480 windows and the dialog never advances (idle message loop, nothing written). |

Measured on the final tree after `make`-equivalent steps: core `builtins.build()`, `wine_upper.py cached-build`.

## Merge with wt/beta-img53L (2026-11-18)

- The Wine patch `0041-ole32-classfactory-lockserver.patch` is renamed `0042-` (the Windows Installer lane owns `0041-msi-windows-installer-2.patch`);
  `config/wine-upper.json` was re-recorded from two identical builds of the merged patch set, H0/H1 evidence and the upstream conformance run
  repeated (all reused PEs qualified), `docs/design/win32-wine-dependency-audit.md` rendered again.
- `GetQueueStatus`/`MsgWaitForMultipleObjectsEx` keep the integration's `u32_queue_mask` (QS_RAWINPUT, QS_TOUCH, QS_POINTER ignored) and the
  QS_ALLPOSTMESSAGE reporting of this lane. H1 sections keep this lane's read-write/copy-on-write model; byte-range locks and the
  `W32_SVC_SESSION` answer are the integration's.
- Open: `test_msi.LifecycleTests.test_dll_custom_actions_in_the_custom_action_server` (planned for when the H1 named pipes landed) hangs at
  the client's COM wait in the merged tree, so it is skipped unless `CIUKI_MSI_CA_SERVER=1`.
