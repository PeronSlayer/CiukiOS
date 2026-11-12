# fx-w32gate8: strict 31-unit Wine UI gate, round 7

Written 2026-11-12. Directive: fx-w32gate8 (lead: Claude), rows CD-3, CD-8, CD-9. Base: `wt/beta-img34it`
at 80dab5733 (rounds 5 and 6 of `docs/validation/fx-bc-w32q.md` included). Host only: no QEMU, no image.

## Measurement before any change

The core was built with `scripts/win32/builtins.py`, the Wine upper DLLs with
`scripts/win32/wine_upper.py cached-build --keep-intermediates` (all recorded PE hashes reproduced) and
the upstream test programs with `wine_upper.py conformance-build build/win32/upper`. Gate:
`python3 -m unittest tests.host.win32.wine.test_w32a_controls`.

- **28 of 31 units pass, 0 counted failures in them** (78 excused: the 4 activation-context assertions
  in each of 19 comctl32 units, propsheet's todo success at 1296, txtsrv 846).
- **3 units never reach their summary**: comdlg32 `filedlg` and riched20 `editor` were killed at the
  300 s timeout; riched20 `richole` ended with `TERMINATE 3221225477` (access violation) after
  `richole.c:5006: Copy failed: 0x800401d0` (CLIPBRD_E_CANT_OPEN: the clipboard was still held by the
  `editor` process killed before it).

Every item the directive lists from round 4 (printdlg 3, fontdlg 1, propsheet 3, treeview 5, listview 5,
updown 2, tooltips 1, editor 2, txtsrv 1, monthcal, datetime, tab/pager erase sequences) was already at
0 counted failures: rounds 5 and 6 fixed them. The only failures were the three hung or crashed units.

## Root cause: alertable waits fail on the H1 host

Diagnosis (H1 `stacks=1` option, addresses resolved against the unstripped upper build): the main
thread waited for ever in `RPCRT4_start_listen` (`RpcServerRegisterIfEx` <- combase
`rpc_register_interface` <- `rpc_start_remoting` <- `marshal_object`), that is in standard marshalling.
Wine 10.0 `dlls/rpcrt4/rpc_server.c`:

- `RPCRT4_start_listen` creates `RPCRT4_server_thread` and then `RPCRT4_sync_with_server_thread`
  waits on `server_ready_event` with `INFINITE`;
- `RPCRT4_server_thread` waits for connections in `rpcrt4_protseq_np_wait_for_new_connection`
  (`rpc_transport.c`, patch 0001) with `WaitForMultipleObjectsEx(count, objs, FALSE, INFINITE, TRUE)`:
  an **alertable** wait; on `WAIT_FAILED` it returns -1 and the thread ends without setting the event.

CiukiOS kernel32 (`sdk/win32/kernel32/core.c` `wait`, unchanged since f5-06) registers its APC
dispatcher with the kernel op `W32_APC` (`W32_APC_REGISTER`, `sdk/win32/kernel32/apc.c`) before every
alertable wait and fails the wait when the registration fails. The production kernel implements the op
(`src/kernel/proc/win32/apc.c`); the H1 game-exec host answered `KERNEL ENOSYS op=0x00000102`. So on
H1 every alertable wait failed, the RPC server thread died at once, and the first marshal of the
program (`RegisterDragDrop` of the Explorer-style file dialog's shell view, `OleSetClipboard` of the
rich edit copy) hung. Whether the caller then hung or went on depended on the host's wait path: with
another program thread alive the main thread polled for ever (filedlg, editor, richole); with none, the
wait returned and the marshal continued without a server (the new fixture's marshal case on the old
host). The same tree at 75e1b2b42 (round 6), exported with `git archive` and built here, hangs in
`filedlg` the same way; the round-6 record of 31/31 could not be reproduced on this host.

A second H1 deviation of the same class appeared once the first was fixed: the adapter's DllMain call
(`tests/host/win32/adapter/linux.c` `invoke`) always passed `lpReserved = NULL`. The loader's own call
(`sdk/win32/ldr/loader.c` `call`) passes non-NULL for the detach at process exit, as Windows does
([DllMain](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain): "lpvReserved is NULL if
FreeLibrary has been called or the DLL load failed and non-NULL if the process is terminating"). With
NULL, Wine RPCRT4's `DLL_PROCESS_DETACH` (`rpcrt4_main.c`: `if (lpvReserved) break;`) ran
`RPCRT4_destroy_all_protseqs` and synchronised with its server thread, which ExitProcess would have
terminated; the process hung in its exit.

Both are differences between the H1 test host and the production kernel/loader. Neither is a defect of
the production code: on the image the kernel records the dispatcher and the loader passes lpReserved.

## Fix

- `tests/host/win32/installers/h1_game.c`: `W32_APC` is answered in game-exec mode.
  `W32_APC_REGISTER` is accepted for a dispatcher in the builtin region, with the production kernel's
  range check (`CIUKI_W32_APP_LIMIT` .. `CIUKI_W32_BUILTIN_LIMIT`, error 87 otherwise). The host
  delivers no APC, so `W32_APC_QUEUE` is refused with error 120 (ERROR_CALL_NOT_IMPLEMENTED) instead
  of being accepted and never run; an alertable wait is then an ordinary wait. `W32_APC_RETURN` (only
  after a delivered APC) is refused with 87.
- `tests/host/win32/wine/upper_h1.c` and `tests/host/win32/adapter/linux.{c,h}`: H1 records the
  `W32_S_EXIT_THREADS` request of ntdll `CiukiProcessExit` (`host.process_exiting`); from then on the
  adapter passes `lpReserved = (void *)1` to `DLL_PROCESS_DETACH`, as the loader does at exit. Other
  adapter users never set the flag and keep their behaviour.

Not changed, recorded: H1 still answers `ENOSYS` for `W32_S_EXIT_THREADS` (other host threads are not
terminated before the detach; the process ends right after it) and passes NULL for the static
`DLL_PROCESS_ATTACH` at process start (Windows passes non-NULL). The many `KERNEL ENOSYS op=0x00000200`
lines are `W32_SERVICE` requests other than the desktop connection, unchanged since the units were
qualified and present in passing units.

## Regression

`tests/host/win32/wine/test_h1_alertable.py` with the authored PE
`tests/win32/fixtures/kernel32/alertable.c` on the H1 game-exec host (production kernel32, Wine
OLE32/COMBASE/RPCRT4). Expected values are the documented Windows answers
([WaitForSingleObjectEx](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobjectex),
[WaitForMultipleObjectsEx](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitformultipleobjectsex),
[SleepEx](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepex),
[QueueUserAPC](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-queueuserapc),
[CoMarshalInterface](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-comarshalinterface)):
an alertable wait with timeout 0 on an unsignalled event is `WAIT_TIMEOUT`, on a signalled one
`WAIT_OBJECT_0`; a worker's alertable `INFINITE` wait ends when the event is set; `QueueUserAPC` either
runs at the next alertable `SleepEx` (`WAIT_IO_COMPLETION`) or is refused, never dropped;
`CoMarshalInterface(MSHCTX_LOCAL)` of an `IUnknown` and `CoReleaseMarshalData` return `S_OK`; the
program exits with code 0.

On the old host the test fails: four cases fail (the waits return `WAIT_FAILED`, error 87; the queued
APC is "accepted" with error 87 reported) and the program hangs in `DLL_PROCESS_DETACH` of rpcrt4.dll
until the 120 s timeout. With the fix it passes in 8 s.

## Result

Strict gate after the fix: **31 of 31 units pass**, 224,887 tests, 79 failures, all recorded excuses
(72 activation-context assertions, propsheet's 4 plus its todo success, editor 9228, txtsrv 846). Per
unit counts are in `docs/validation/fx-bc-w32q.md`, "Round 7". No expectation or excuse list changed.
