# fx-netprint: network printing (Windows 98 model)

Recorded 2026-11-07. Branch `wt/fx-netprint` (from `wt/beta-img27`). Host
evidence only; no QEMU, image build or hardware run was made in this lane.

## Defect

The spooler (fx-bc-pr) sends jobs for `\\server\printer` ports through
`cp_network_write/finish/cancel` (`apps/libprint/provider.h`). Only weak
defaults existed and they reported ENETDOWN, so every network job stayed
Offline forever. The defect class was wider than the missing provider:

- the kernel SMB client could only tree-connect `A:` (disk) or `IPC`, so a
  real server (Samba, Windows) refuses a printer share;
- no frontend could open a printer: native `open`, Win32 `CreateFile` and the
  DOS/Win32 legacy table all stat the UNC root first and then treat it as a
  directory, so `COPY FILE \\server\printer` and `CreateFile` printing failed
  too;
- a device-less UNC connection that lost its transport stayed inactive until
  logoff, so a job could never resume after the server came back;
- there was no way to give a printer its password (`np_map` required a
  directory, MPR refused `RESOURCETYPE_PRINT`), no Add Printer network path
  and no Capture Printer Port for DOS programs;
- the nw2 server accepted any tree-connect service string, so it could not
  catch a client using the wrong one.

## Sources

- Windows 98 Resource Kit (owner's copy, read-only `build/rskt`),
  `wrkc11_1.htm`: Add Printer differs for a network printer only in the
  network path; deferred printing ("If a network printer is not available ...
  that printer will be set to work offline. Any jobs printed to that printer
  are stored on the user's hard disk"); "With the Microsoft protected-mode
  network clients ... you no longer need a physical redirection to a network
  printer ... you can still make a connection ... net use lpt1:
  \\server\printer"; MS-DOS programs spool through the 32-bit spooler.
  `wrkc11_4.htm`: troubleshooting by redirecting LPT1 to the shared printer.
- MS-CIFS command table, [SMB_COM Command Codes](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/32b5d4b7-d90b-483f-ad6a-003fd110f0ec):
  `OPEN_PRINT_FILE` 0xC0 is current; `WRITE_PRINT_FILE` 0xC1 and
  `CLOSE_PRINT_FILE` 0xC2 are deprecated.
- [SMB_COM_OPEN_PRINT_FILE](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/4cce0e9f-ab27-40f7-97cc-6f12b4a9afef)
  and its [request](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/a0199848-ec12-4408-9812-88a5f1c30ceb):
  SetupLength, Mode (0 text, 1 binary: the server MUST NOT modify the data),
  BufferFormat 0x04 and an Identifier the server may use as the job name.
  [Server processing 3.3.5.54](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/0c7577d2-75a2-4d67-af73-8075104fac80):
  the TID must be a printer share.
- [SMB_COM_CLOSE_PRINT_FILE](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/c4993aee-d13b-4a6e-87bd-efdaf7506906):
  "Client implementations SHOULD make use of SMB_COM_CLOSE to close a spool
  file opened by SMB_COM_OPEN_PRINT_FILE."
- [TREE_CONNECT_ANDX request](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/90bf689a-8536-4f03-9f1b-683ee4bdd67c):
  service `A:` disk, `LPT1:` printer, `IPC`, `COMM`, `?????` any;
  [3.3.5.45](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/602e4ab9-7b2a-493f-ba11-caab118fd13b)
  and [3.3.5.40](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/b062f3e3-1b65-4a9a-854a-0ee432499d8f):
  the server checks Service and fails a mismatch with
  `STATUS_BAD_DEVICE_TYPE` (ERRSRV/ERRinvdevice).
- Existing contracts: `docs/design/network-provider-contract.md` (nw1),
  `docs/design/printing-network-provider.md` (pr seam), nw2 server
  (`apps/netshare/server.c`, OPEN_PRINT/WRITE_ANDX/CLOSE submit, teardown
  discards unfinished spool files).

## Decisions

1. **Redirector, not a private SMB client.** The provider
   (`apps/libprint/netprint.c`, linked into `printspool`) opens the UNC
   printer through the kernel network provider, as the Windows 98 spooler
   opens it through VREDIR. Credentials, signing, NetBIOS/445 transport and
   reconnection stay in the session redirector; the worker never holds a
   password.
2. **Wire.** Printer tree with `LPT1:`; `OPEN_PRINT_FILE` binary mode, setup
   length 0, identifier "CiukiOS print job"; data with `WRITE_ANDX`; queue with
   `SMB_COM_CLOSE` (the spec's recommendation over deprecated
   `CLOSE_PRINT_FILE`/`WRITE_PRINT_FILE`). The remote job therefore carries a
   generic name; the document title is not sent (RAP SetInfo after open would
   need the server job id, out of scope).
3. **Print request rule.** A literal UNC share root opened write-only is a
   print request (`np_print_request`). A disk share root can never be opened
   for writing as a file, so the rule is unambiguous; mapped letters are not
   affected. All three frontends skip the root stat for it.
4. **Partial delivery.** A remote spool file exists only while its session
   lives. The provider keeps acknowledged bytes per (queue, token, copy) and
   answers `CP_NETWORK_RESTART` when a copy cannot continue; the spooler
   resends that copy from 0. A `network-done` record per (token, copy) makes a
   repeated write/finish after a worker restart idempotent. Delivery is
   at-least-once: a failed close, or a crash between the server accepting a
   copy and the record, can repeat one copy (Windows 98 shows the same
   behaviour on a failed redirector close).
5. **Cancel.** Closing would queue the partial file, so cancel of a copy in
   transmission force-disconnects the device-less printer connection; the
   server discards the unfinished spool file. This also ends other open print
   files of the same logon session on that printer and wipes that connection's
   password. A stopping worker does the same at exit (`cp_network_abandon`,
   atexit); only a killed worker lets the kernel close (and queue) a partial
   copy.
6. **Offline and server down.** Unreachable printers keep jobs Offline and the
   worker retries every `CP_RETRY_MS`. Device-less connections now keep their
   in-memory password across a transport loss and reconnect on their next use
   (Windows 98 redirector behaviour); mapped letters keep nw1's
   explicit-reconnect rule. Disconnect and logoff still wipe passwords.
7. **Credentials.** Add Printer and Printers > Connect call
   `CIUKI_NETWORK_MAP` with `CIUKI_NETWORK_PRINT` and letter 0 (the
   `WNetAddConnection2(RESOURCETYPE_PRINT)` equivalent; MPR now supports it
   too). The connection holds the password for the logon session. A printer
   that cannot be reached at Add Printer time is added and set to work
   offline, as the Resource Kit describes. nw1's rule of one credential per
   server per session still applies, so a share-level server with different
   passwords for a mapped disk and a printer cannot use both at once.
8. **Capture Printer Port.** The Printers menu gains "Capture Printer Port"
   (Windows 98 puts it on the printer's Details tab) and Add Printer offers
   "capture LPT1". The per-queue record `<queue>/capture`
   (`struct cp_capture`, 16 bytes, private on-disk protocol like `cp_job`)
   binds LPT1..3 to a printer; the DOS VM capture reads it before its
   `/dev/lptN` routing. A capture naming a removed printer falls back to the
   ordinary route. MPR `WNetAddConnection2` with an `LPTn` local name returns
   ERROR_BAD_DEVICE (1200); Terminal `NET USE LPT1:` is not implemented.
9. **Server conformance.** nw2 now validates the tree-connect service
   (MS-CIFS 3.3.5.45). Every existing fixture uses `?????` and keeps passing.

## Host evidence

All commands ran from the worktree at `nice -n 19`; logs are under
`build/host/netprint/logs/` (not tracked).

| Command | Result |
| --- | --- |
| `ASAN_OPTIONS=detect_leaks=1 CIUKI_NETPRINT_BASELINE=HEAD nice -n 19 python3 -B tests/host/net/test_netprint.py` | OK, 3 tests. Six cases pass over the real router, SMB client, spooler, provider and nw2 server (deliver two copies byte-exact over `LPT1:`/0xC0/WRITE_ANDX/CLOSE; cancel mid-document; offline/online; server down and mid-document link loss; password via printer connection and implicit reconnection; worker stop). Baseline HEAD without the provider: all six fail (worker-stop has no provider to exercise and exits 3). Baseline redirector with the new provider: deliver, server-down and credentials fail. i686 compile at `-Wframe-larger-than=4096`, with `cp_network_provider` read through a relocation in print.o. |
| `ASAN_OPTIONS=detect_leaks=1 nice -n 19 python3 -B -m unittest tests.host.net.test_network_integration tests.host.net.test_smb` | OK, 13 tests. New `printer` mode: native descriptor, Win32 `CreateFile` and the legacy table print to `\\server\laser` through the real kernel frontends; HEAD sources fail at the native open. MPR `RESOURCETYPE_PRINT` device-less connection, LPT refusal. Kernel network units compile for i686 with the kernel flags. |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.test_lpt` | OK, 3 tests. New Capture Printer Port case; the HEAD `dosvm_print.c` fails it (job routed to the default printer). |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/test_printing.py` | OK, 3 tests, including the new Printers UI case (network kind, masked password, unreachable printer added offline, Connect, Capture LPT1/LPT2, end capture). |
| `ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/test_fx_bc_pr.py`, `tests/host/desktop/test_printing.py`, `tests/host/net/test_netshare.py` | OK (5, 2 and 7 tests). |
| `nice -n 19 python3 -B -m unittest tests.host.desktop.test_fx_bc_w32b.W32BShellTests.test_i686_printers_link ...test_i686_native_objects` | OK: native Printers ELF links; 15 i686 objects. |
| `nice -n 19 bash scripts/test/host_abi_tests.sh` | PASS, 3922 checks (no new public record or constant). |
| `nice -n 19 python3 scripts/gen_api_reference.py` then `--check` | Regenerated (abi.h comment on `CIUKI_NETWORK_PRINT` in MAP); check exit 0. |

`tests.host.net.test_user_tools.UserTools.test_wire_storage_and_preferences`
fails on this host in `sdk/netsurf/port/download_store.c` (download ENOSPC
case); neither that file nor its test is touched by this lane.

## Remaining evidence (QEMU, peers, hardware)

- Image boot: `printspool` links `netprint.c`; `sdk/tests/check_sdk.py` on the
  built ELFs must report no undefined weak symbols (strong
  `cp_network_provider`/`cp_network_*` were verified on a host-linked ELF).
- Two-machine or QEMU-pair run: CiukiOS client printing to the CiukiOS nw2
  server and to Samba/Windows 98 printer shares: Add Printer `\\HOST\PRINTER`,
  print from Notepad, `COPY FILE \\HOST\PRINTER` in CiukiDOS mode, a DOS
  program with LPT1 captured, cancel in mid-job, pull the cable mid-job, power
  the server off and back on, password-protected share with Connect.
- Records to look for on the server side: one job per copy in its queue with
  byte-identical data; no job after cancel or worker stop; tree connects with
  service `LPT1:` and commands 0xC0/0x2F/0x04 in a capture.
