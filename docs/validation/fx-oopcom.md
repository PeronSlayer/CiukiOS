# fx-oopcom: out-of-process COM activation (LocalServer32), InstallShield 6 engine

Directive: `docs/directives/fx-oopcom.md` (2026-12-07). Base `9958bff9b` (upd13r, boot 153).
Owner report: the Grand Theft Auto III setup (InstallShield 6) stops with "The InstallShield Engine
(iKernel.exe) could not be launched. The parameter is incorrect."

## 1. Sources

- Microsoft Learn, [Process Creation Flags](https://learn.microsoft.com/en-us/windows/win32/procthread/process-creation-flags):
  `DETACHED_PROCESS` (0x8): a console process does not inherit its parent's console; "cannot be
  used with CREATE_NEW_CONSOLE". `CREATE_NO_WINDOW` (0x08000000): a console application run
  without a console window; "ignored if the application is not a console application, or if it
  is used with either CREATE_NEW_CONSOLE or DETACHED_PROCESS".
- Microsoft Learn, [LocalServer32](https://learn.microsoft.com/en-us/windows/win32/com/localserver32),
  [CoRegisterClassObject](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-coregisterclassobject)
  (REGCLS_SINGLEUSE, REGCLS_MULTIPLEUSE), [CoCreateInstanceEx](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-cocreateinstanceex),
  [EnableDCOM](https://learn.microsoft.com/en-us/windows/win32/com/enabledcom).
- MSDN (archived), [Remote Connections and Activation in Windows 95](https://techshelps.github.io/MSDN/COM/devdoc/live/com/comext_9jsl.htm):
  Windows 9x cannot launch a server for a remote client; `HKLM\Software\Microsoft\OLE\EnableRemoteConnect`
  is "N" by default, so remote clients cannot even connect to a running server.
- Wine 10.0 (the pinned archive, `config/wine-pin.json`), read only:
  - `dlls/combase/rpc.c`:
    - `start_rpcss` (CiukiOS patch 0002: `CreateProcessW(<system>\rpcss.exe, DETACHED_PROCESS)`);
    - `create_server` (LocalServer32 + " -Embedding", `DETACHED_PROCESS`);
    - `create_surrogate_server` (`DETACHED_PROCESS`);
    - `rpc_get_local_class_object`: a CreateProcess failure is returned as
      `HRESULT_FROM_WIN32(GetLastError())`; a server that exits before registering gives
      E_NOINTERFACE; one that never registers gives E_NOINTERFACE after `MAXTRIES` = 30
      one-second waits.
  - `dlls/combase/combase.c` `com_get_class_object`: `CLSCTX_REMOTE_SERVER` gives
    REGDB_E_CLASSNOTREG, and no network activation is attempted.
  - `programs/rpcss/rpcss_main.c`: a class registered without REGCLS_MULTIPLEUSE or
    REGCLS_MULTI_SEPARATE is `single_use` and leaves the class table at its first activation.
  - `dlls/kernelbase/process.c` `create_process_params`: neither `DETACHED_PROCESS` nor
    `CREATE_NEW_CONSOLE` children inherit the console.
  - `dlls/oleaut32/typelib.c` `TLB_register_interface`: RegisterTypeLib maps an
    [oleautomation] interface to the typelib marshaller (PSOAInterface).
  - `dlls/shell32/shelllink.c` `run_winemenubuilder` and `dlls/msvcrt/process.c` (`_P_DETACH`):
    further `DETACHED_PROCESS` callers.
  - `dlls/kernelbase/registry.c` `RegDeleteKeyExW` opens the named subkey with `DELETE` and calls
    `NtDeleteKey` on that new handle; `server/registry.c` `delete_key` checks `DELETE` on it. The
    parent handle needs no right.
  - `dlls/oleaut32/typelib.c` `UnRegisterTypeLib` deletes `0\win32`, `0`, `FLAGS` and `HELPDIR`
    through a `KEY_READ | KEY_WRITE` handle.
  - `dlls/combase/combase.c` `DllMain`: `DLL_PROCESS_DETACH` calls `com_revoke_local_servers`, an RPC
    to RPCSS, while the process exits.
  - `dlls/combase/apartment.c` `apartment_release` and `marshal.c` `std_release_marshal_data`: the
    apartment leaves the global list before its local-server stream is released, so the release
    cannot find the OXID and prints `ERR("StdMarshal ReleaseMarshalData failed ...")` (also
    discussed on [wine-devel](https://list.winehq.org/archives/list/wine-devel@list.winehq.org/message/PB3V6X25DTE7JLRY3M2ICG6KQWPEA42R)).
- Microsoft Learn, [RegDeleteKeyExA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regdeletekeyexa)
  and [Synchronous and Asynchronous I/O](https://learn.microsoft.com/en-us/windows/win32/fileio/synchronous-and-asynchronous-i-o)
  (an overlapped call may complete at once; the caller then reads the result as for a pending one).

## 2. Cause

The guest kernel's `W32_PROCESS` call (`src/kernel/proc/win32/process.c`) accepted only an
explicit list of creation flags, and `DETACHED_PROCESS` was not on it. Every CLSCTX_LOCAL_SERVER
activation goes through `rpc_get_local_class_object`:

1. `start_rpcss` starts RPCSS.EXE with `DETACHED_PROCESS`. The kernel refused with
   ERROR_INVALID_PARAMETER (87), and combase reported `ERR("Failed to start ...")`. That is the
   `__wine_dbg_output` call in the boot 153 log, whose text went nowhere (section 4).
2. `create_server` starts `<LocalServer32> -Embedding` with `DETACHED_PROCESS`, which was refused
   the same way. `CoCreateInstance` returned `HRESULT_FROM_WIN32(87)` = 0x80070057, which
   InstallShield shows as "The parameter is incorrect".

IKernel's first run (`/REGSERVER`) is started by Setup with ordinary flags, which is why
boot 153 shows one IKernel process and never the second.

The host suites had passed because the H1 adapter's spawn model
(`tests/host/win32/installers/host_services.py`) carried its own list of flags, and that list
did accept 0x8.

Reproduced on the old code:
- `kernel_core_test` built from the base kernel fails on the new `DETACHED_PROCESS` check;
- the oleoop pair on H1 with the base mask (0x040003f4) gives
  `OLEOOP client getclassobject hr=0x80070057`.

## 3. Decisions

1. **Port Wine's behaviour, do not change combase.** The Wine 10.0 activation code (with
   patches 0001/0002/0040/0042) is unchanged. The guest kernel now accepts what Windows 98 and
   Wine's kernelbase accept:
   - `DETACHED_PROCESS` (0x8) and `CREATE_NO_WINDOW` (0x08000000) are added to
     `W32_SPAWN_CREATION_FLAGS` (`src/kernel/include/ciuki/w32_core.h`);
   - every other flag still gives 87;
   - `DETACHED_PROCESS | CREATE_NEW_CONSOLE` is accepted, and the new console wins, as in
     Wine's `create_process_params` (Microsoft documents the pair as invalid).
2. **The console.** kernel32's CreateProcessA attaches a child to the caller's console only when
   neither `CREATE_NEW_CONSOLE` nor `DETACHED_PROCESS` is given (`sdk/win32/kernel32/process.c`),
   as Wine's `create_process_params`.
3. **One mask.** The H1 adapter reads `W32_SPAWN_CREATION_FLAGS` and `W32_SPAWN_PRIORITY_FLAGS`
   from the kernel header instead of keeping its own list, so the host model cannot drift from
   the kernel again.
4. **Wine debug messages are recorded without their text.** `__wine_dbg_header` now sends one
   `[win32] wine pid=.. tid=.. class=err|fixme channel=<channel> function=<function>` record per
   distinct (channel, function), at most 64 per process. The kernel bounds the records again and
   refuses anything that is not a token. The message text is never recorded: it may carry file
   names, registry data or command lines. WARN and TRACE stay silent, as with Wine's default
   `WINEDEBUG`.
5. **No DCOM network activation.** Wine's `CLSCTX_REMOTE_SERVER` answer (REGDB_E_CLASSNOTREG,
   no transport) is kept: it matches a Windows 98 machine with the default
   `EnableRemoteConnect=N` serving nothing remote. `EnableDCOM` (outgoing) is not modelled, so
   outgoing remote activation fails as well.
6. **Pipe I/O while the process exits.** During `ExitProcess`'s DLL detach (the loader lock held,
   the other threads terminated) kernel32 no longer starts a helper thread for an overlapped
   named-pipe operation that would pend: the detaching thread performs it and the `OVERLAPPED`
   completes synchronously; a pending listen is aborted (`ERROR_OPERATION_ABORTED`)
   (`sdk/win32/kernel32/npipe.c`). The helper thread would have waited for the loader lock in its
   `DLL_THREAD_ATTACH`, and the detaching thread for the helper, so a COM server that ended
   inside a call (or any server whose combase detach revoked its classes at RPCSS) never exited
   and its clients waited for ever. Wine completes pipe I/O in wineserver, without a user thread.
7. **Deleting a named subkey checks the target.** The registry server
   (`apps/w32srv/registry.c`) checked `DELETE` on the handle passed to `RegDeleteKey`, even for a
   named subkey. Windows and Wine check `DELETE` on the subkey itself. Wine's
   `UnRegisterTypeLib`, given a `KEY_READ | KEY_WRITE` handle, therefore left the `TypeLib` tree
   behind (every engine's `/UNREGSERVER` uses it). The server now asks no right of the handle for a
   named subkey and applies the `DELETE` policy to the target. The empty name (`NtDeleteKey` on the
   handle, f5-20B) still needs `DELETE` on the handle, and the compatibility tree, the predefined
   keys, the broker's subtree and the `HKU` root stay refused as before.

## 4. Changes

| File | Change |
| --- | --- |
| `src/kernel/include/ciuki/w32_core.h` | `W32_SPAWN_PRIORITY_FLAGS`, `W32_SPAWN_CREATION_FLAGS` (adds 0x8 and 0x08000000) |
| `src/kernel/proc/win32/process.c` | `w32_process_call` checks the mask; one priority class at most |
| `sdk/win32/kernel32/process.c` | a `DETACHED_PROCESS` child does not share the caller's console |
| `sdk/win32/ntdll/wine_debug.c` | `[win32] wine` record from `__wine_dbg_header` (ERR, FIXME) |
| `src/kernel/proc/win32/diagnostics.c` | the `wine` event: token check, 64 records and one `suppressed` line per process |
| `tests/host/win32/installers/host_services.py` | the spawn mask parsed from `w32_core.h` |
| `tests/host/win32/installers/h1_game.c` | H1 answers `DESK_V3_THREAD_INPUT` (op 135) with `apps/desktop/thread_input.h` and publishes the changed groups, as `client.c` does |
| `tests/host/win32/installers/h1_services.c`, `h1_services.h`, `tests/host/win32/wine/upper_h1.c` | in the installer modes a builtin is named `C:\System\Win32\<name>`, as `sdk/win32/services/start.c` names it in the image; that name opens the trusted table's host file |
| `sdk/win32/kernel32/npipe.c` | decision 6: overlapped pipe I/O on the calling thread while `RtlDllShutdownInProgress()` |
| `apps/w32srv/registry.c` | decision 7: `DELETE` checked on the deleted subkey, not on the parent handle |
| `src/probes/win32_oleoop/oopcom.c`, `scripts/win32/oleoop_fixture.py` | the scenario fixture (section 5) |
| tests | `kernel_core_test.c`, `test_kernel_core.py`, `abi_layout_test.c`, `diagnostics/kernel_test.c`, `test_diagnostics.py`, `h1_endpoint_test.c`, `test_host_services.py`, `test_ikernel.py`, `registry_test.c`, `test_registry.py`, `kernel32_npipe_test.c`, `test_npipe.py`, and the `RtlDllShutdownInProgress` model in `kernel32_comm_io_test.c` and `rpc_np_transport_test.c` |

No Wine source and no Wine patch changed.

The last two H1 rows are host-model fixes found by reproducing the real IS6 flow; the image
already behaves this way:

- Without the THREAD_INPUT answer, user32 repeated its request and Setup's language dialog was
  never idle.
- With host paths, `GetModuleFileNameA(kernel32)` returned `/home/.../kernel32.dll`. IScript.dll
  retries a script's Win32 call with an "A" suffix (`KERNEL32.GetVersionEx` becomes
  `GetVersionExA`) only when the base name after the last backslash is kernel32, user32 or gdi32.
  On H1 the script therefore stopped with InstallScript error 0x80040703 ("Failed to find DLL
  function"), then 0x80040706, and Setup unregistered the engine.

## 5. Scenarios

`src/probes/win32_oleoop/oopcom.c` is one authored i386 PE in every role: client, second client,
and servers in each registration mode. `scripts/win32/oleoop_fixture.py` (`OOPCOM`) builds it.
`tests.host.win32.installers.test_ikernel.LocalServerTests.test_oopcom_scenarios` runs it on H1,
with the real builtin DLLs, RPCSS and the C registry server. Results of the run of 2026-12-07:

| Step | Model | Result |
| --- | --- | --- |
| regserver | `/RegServer`: LocalServer32 classes, CreateTypeLib2 library, `LoadTypeLibEx(REGKIND_REGISTER)` | S_OK, exit 0 |
| sta | STA server with a message loop, `REGCLS_MULTIPLEUSE` (the IKernel model) | create, `Add` = 5, `Pid` = server pid, `Echo(BSTR)` = 5 (typelib marshaller) |
| sta-dispatch | IDispatch through PSDispatch | `GetIDsOfNames` = 7, `Invoke` = VT_I4 42 |
| sta-queryservice | IServiceProvider through ACTXPRXY (MIDL proxy/stub) returning IOopTest | 42 |
| sta-unknown | IUnknown QueryInterface (IRemUnknown) | S_OK |
| client2 | second client process (MTA) while the first holds its object | same server pid, `Add` = 42 |
| single | two activations of a `REGCLS_SINGLEUSE` class | two server processes |
| remote | `CoCreateInstanceEx(CLSCTX_REMOTE_SERVER, "OTHERPC")` | 0x80040154 (REGDB_E_CLASSNOTREG), no process started |
| crash | the server calls `ExitProcess(9)` inside a call | the call: 0x800706be (RPC_S_CALL_FAILED); the next call: 0x800706ba (RPC_S_SERVER_UNAVAILABLE); server exit 9 |
| quit | the server exits 7 before registering | 0x80004002 (E_NOINTERFACE) in about 24 ms |
| silent | the server never registers | 0x80004002 after 30.2 s (Wine's 30 one-second tries) |
| unregserver | `/UnregServer`: classes, `UnRegisterTypeLib` | S_OK; class, TypeLib and Interface keys gone |

Every server revokes its class objects and exits 0 when its last object and lock are released.
Only one RPCSS process runs throughout.

Before decision 7, `unregserver` failed with value 2: the `TypeLib\{libid}` tree was still there.
Before decision 6, the `crash` step hung: the crashed server never exited.

The real flow ran on H1 with the private InstallShield 6 sample (census `is6-mdk2`, local media
under `legacy/local`, never committed):

1. Setup runs `IKernel.exe /REGSERVER` (exit 0).
2. `CoCreateInstance` starts `C:\WINDOWS\SYSTEM\rpcss.exe`, then the short-path
   `IKernel.exe -Embedding`.
3. The wizard reaches file transfer.

The census operator (`defaults=4000,60`) presses Enter after 4 s idle, which cancels the
"preparing" dialog, so the census run stops at stage `copied`. With a 30 s operator the wizard
reaches file transfer with no Wine ERR record.

## 6. Evidence (host, 2026-12-07)

All suites ran one at a time with `timeout 900 nice -n 19`, after the last product-source change.

| Suite | Exit | Result |
| --- | --- | --- |
| `tests.host.win32.test_registry` | 0 | 29 tests (`test_fx_oopcom_subkey_delete_checks_the_target` new) |
| `tests.host.win32.installers.test_ikernel` | 0 | 6 tests (`LocalServerTests.test_oopcom_scenarios` new) |
| `tests.host.win32.test_npipe` | 0 | `PASS fx-oopcom kernel32 npipe during DLL detach`; with the base `npipe.c` the same harness aborts (exit 134, the transact pends) |
| `tests.host.win32.test_comm_io`, `tests.host.win32.test_rpc_np_transport` | 0 | 1 test each |
| `tests.host.win32.test_kernel_core` | 0 | 12 tests |
| `tests.host.win32.diagnostics.test_diagnostics` | 0 | 3 tests |
| `scripts/test/host_kernel_tests.sh --abi` | 0 | 5430 contract checks |
| `tests.host.win32.installers.test_host_services` | 0 | 33 tests |
| `tests.host.win32.wab.test_wab32` | 0 | 5 tests |
| `tests.host.win32.msi.test_msi` | 0 | 7 tests, 1 skipped (pre-existing: DLL custom actions in the H1 custom-action server) |

Compile checks:
- `ciuki-cc -O2 -Wall -Wextra -Werror ...` for `apps/w32srv/registry.c`,
  `sdk/win32/kernel32/npipe.c`, `sdk/win32/kernel32/process.c` and `sdk/win32/ntdll/wine_debug.c`;
- `clang` with the `scripts/build_kernel.py` flags for the two kernel files.

All exit 0. `scripts/gen_api_reference.py --check` exits 0: no reference header changed.

No QEMU or hardware evidence was produced; the directive excludes both. The image needs the
canonical build and `acc-t23` before the owner's retry.

## 7. Audit of LocalServer32 users

All local-server activations go through the same Wine 10.0 path:
`CoCreateInstance`/`CoGetClassObject` → `rpc_get_local_class_object` → `start_rpcss` +
`create_server` (`DETACHED_PROCESS`). Every local-server activation was therefore refused
before this change. The table also lists the other `CreateProcess` callers whose flags were
checked.

| User | How it starts its server | Before | After | Evidence |
| --- | --- | --- | --- | --- |
| InstallShield 6 (IKernel.exe) | Setup: `IKernel /REGSERVER` (flags 0); `CoCreateInstance` → `IKernel -Embedding` (`DETACHED_PROCESS`) | engine "could not be launched" (87) | starts, wizard to file transfer | `is6-mdk2` on H1 (section 5) |
| InstallShield 7 / Pro / Developer (IDriver.exe) | same: `IDriver /REGSERVER`, then local-server activation | refused (same path) | accepted (same path) | analysis only: no local sample |
| msiexec as a server | Wine 10.0 `msiserver.idl` registers the msi classes in-process (`threading(...)`, no LocalServer32); the custom-action server is started with flags 0 (patch 0041) | accepted | accepted | `dlls/msi/msiserver.idl`, patch 0041 |
| DirectPlay lobby | `IDirectPlayLobby::RunApplication`: `CREATE_DEFAULT_ERROR_MODE \| CREATE_NEW_CONSOLE \| CREATE_SUSPENDED`; the lobby objects are in-process (dplayx.dll) | accepted | accepted | `dlls/dplayx/dplobby.c:918` |
| WSH automation of out-of-process servers | `CreateObject`/`GetObject` → `CoCreateInstance(CLSCTX_SERVER)` → local-server path; the running object table is served by RPCSS | refused | accepted | analysis only; the combase path is the one exercised by the scenarios |
| Office-era automation | LocalServer32 `"...\EXCEL.EXE /automation"` + `" -Embedding"` | refused | accepted | analysis only (no Office media) |
| Wine `start_rpcss` (patch 0002) | `rpcss.exe` with `DETACHED_PROCESS` | refused (ERR `start_rpcss`) | accepted | scenarios, census |
| shell32 `run_winemenubuilder` | `DETACHED_PROCESS`; the result is ignored | 87 | 2 (no winemenubuilder.exe) | `dlls/shell32/shelllink.c:312` |
| msvcrt `_spawn*(_P_DETACH)` | `DETACHED_PROCESS` | 87 | accepted | `dlls/msvcrt/process.c:154` |
| spooler / console tools with `CREATE_NO_WINDOW` | 0x08000000 | 87 | accepted (decision 1) | kernel_core_test |

## 8. Records to check when the owner retries GTA III

In the trial log of the image built from this change:

1. `[win32] start pid=<a> exe=...IKernel.exe`: Setup's `/REGSERVER` run.
2. `[win32] start pid=<b> exe=...rpcss.exe`: RPCSS started by combase. Later activations reuse
   it (one RPCSS across the ten processes of the scenarios).
3. `[win32] start pid=<c> exe=...INTEL3~1\IKernel.exe` (the short path): the `-Embedding`
   server, followed by its `[win32] startup pid=<c> ... stage=ready module=IKernel.exe`.
4. There is no `[win32] wine ... class=err channel=ole function=start_rpcss` record, and no
   message box "could not be launched".
5. `[win32] wine pid=.. class=err|fixme channel=.. function=..` records name any other Wine
   ERR/FIXME the setup reached. Known and harmless:
   - `class=fixme channel=ole function=CoCreateInstanceEx`;
   - `class=err channel=ole function=CoReleaseMarshalData`, printed by a server as it leaves
     (upstream Wine, section 1).
   - After a cancel, `class=err channel=ole function=StdMarshalImpl_MarshalInterface` and
     `function=CoMarshalInterface` may follow (section 9).

If the engine still does not start, the first `[win32] wine` record in the Setup or IKernel
process names the Wine function that failed.

## 9. Remaining gaps

- The `CoReleaseMarshalData` ERR at apartment destruction is upstream behaviour. It is not
  patched.
- `comm.c` and the timer helpers in `upper.c` also start helper threads. They are not on
  combase's exit path and were not changed. A similar wait under the loader lock is possible if an
  application starts one from `DLL_PROCESS_DETACH`.
- H1 model fidelity:
  - H1's `ExitProcess` does not terminate the other threads (`W32_S_EXIT_THREADS`), and its
    main-thread `Sleep` returns after about 10 ms. The fixture's silent server therefore loops
    on `GetTickCount`.
  - The image behaves as Windows does on both points.
- An authored MIDL proxy/stub DLL is not tested separately. ACTXPRXY (in the scenarios) and
  InstallShield's `objectps.dll` (in the IS6 flow) cover the path.
- IS7/IDriver, WSH and Office automation were analysed but not run: there are no local samples.
- **IS6 cancel path.** In both `is6-mdk2` census runs (2026-12-07 23:15 and 2026-12-08 00:00)
  the census operator cancelled the "preparing" dialog and Setup exited 0, but the
  `IKernel -Embedding` server was still running at the 480 s deadline.
  - The last run also recorded `class=err channel=ole function=StdMarshalImpl_MarshalInterface`
    and `function=CoMarshalInterface`: an explicit `CoMarshalInterface` failed, as it does when an
    interface has no registered proxy/stub (`marshal.c` `marshal_object`).
  - The same two records appeared in the IKernel server of a diagnosis run of 2026-12-07 22:18,
    after its InstallScript error dialogs. That run predates the `npipe.c` and registry changes,
    so neither change caused them.
  - The records do not name the interface (by design), so it is not yet identified.
  - Wine 10.0 has no reference rundown for a client that ended without releasing: only the ROT
    has a context rundown (`programs/rpcss/irotp.c`). Windows DCOM releases such references
    after missed pings ([MS-DCOM 3.2.6.1 Pinging](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dcom/8abedee5-e226-43e7-bb7c-34d0ac6a3c38);
    [KB 171414](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/171/414.HTM)).
  - The success path is not affected: with a 30 s operator the wizard reached file transfer with
    no such record.
