# fx-cxsmb — network passwords and printer connections

Research recorded 2026-11-24. Host evidence and implementation details are
recorded below as they are verified. No image, QEMU or hardware run belongs
to this worktree.

## Primary sources and implementation decisions

- Windows 98 Resource Kit, owner's read-only extraction at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc16_4.htm` (Quick Logon
  requires password caching), `wrkc18_2.htm` (the per-user password list and
  “Save this password in your password list”), `wrkc18_3.htm` (UNC resource
  access), `wrkc11_1.htm` (Point and Print and redirected LPT ports),
  `wrkc11_4.htm` (`NET USE LPT1: \\server\printer`). Reuse the existing
  session router and profile password list, cache only accepted credentials,
  distinguish authentication from an ACL refusal on a live connection, and
  use the existing spool capture record for every LPT frontend.
- Microsoft [WNetAddConnection3](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetaddconnection3w):
  CONNECT_INTERACTIVE first tries the supplied/default credentials and
  prompts on refusal; CONNECT_PROMPT explicitly offers alternative
  credentials. Preserve resource type and device-less connections in the
  password sheet; do not turn a printer or UNC connection into a disk map.
- Wine [MPR password-cache change](https://www.winehq.org/pipermail/wine-patches/2009-June/074268.html)
  and [MPR tests](https://www.winehq.org/pipermail/wine-cvs/2015-July/107451.html)
  describe the counted cache interface. Direct source retrieval was attempted
  but unavailable through the browser cache; do not claim native PWL binary
  file compatibility. Wine [netapi32.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/netapi32/netapi32.c)
  has a NetUseAdd success stub; it is not evidence for a functional printer
  redirector. Use real router/spooler tests instead.
- Samba [SMB1 RAP source](https://raw.githubusercontent.com/samba-team/samba/master/source3/smbd/smb1_lanman.c)
  and [Classical Printing Support](https://www.samba.org/samba/docs/old/Samba3-HOWTO/classicalprinting.html)
  distinguish Windows 9x's read-only `PRINTER$` from NT/Samba's `print$`.
  Windows printer binaries are not CiukiOS native drivers. A connection that
  cannot supply a supported driver must explicitly offer the installed local
  drivers before creating the queue, as permitted by fx-cxsmb item 3. Do not
  silently label a Generic Text queue as an installed remote driver.

The existing implementation already supplies WNetCachePassword/Get/Remove/Enum,
profile unlock/logoff wiping, Files' UNC password sheet, DOS INT 17h/port/INT
21h capture, GDI capture storage and device-less network print spooling.
This lane completes the frontend gaps and adds regression evidence.

## Changes

- Files separates reconnect-at-logon from saving the password; both fresh
  maps and reconnects preserve the save choice. The shared native Open/Save
  picker nests a masked password sheet over the picker, does authentication
  on a worker, retries a wrong password, and resumes the original folder.
  This includes a mapped-drive filename typed in the name field. A refusal
  on an already connected share does not open a password sheet.
- MPR's dedicated Enter Network Password sheet retains the account, resource
  type and optional local device. A device-less UNC connection stays
  device-less; a printer stays a printer. Save flags survive the print-resource
  conversion. The kernel no longer excludes printers from either password-list
  insertion or lookup. The new real-router regression fails against HEAD's
  original provider and passes with both corrections.
- `NET USE LPT1:` through `LPT3:` connects the printer and writes the existing
  per-user capture record. Query, enumeration and `/DELETE` use that record;
  password input is masked and can be retried (`*` explicitly requests input,
  `/SAVEPW:NO` suppresses saving). MPR's print connection dialog is Capture
  Printer Port. `CreateFileA/W` on a captured port uses the captured UNC queue.
  The existing DOS INT 17h/port capture and native/GDI spooler read the same
  record; no second port registry or DOS transport was introduced.
- Win32 CreateFile asks MPR for authentication after an authentication refusal.
  A known disconnected drive is restored before OPEN. Transport errors such
  as a lost OPEN reply are returned without replay, because a create/truncate
  might already have reached the server. The wrapper fixture checks this rule.
- Point and Print implements the directive's **missing compatible driver /
  local driver list** alternative. Add Printer requires an explicit local
  renderer choice, offers Generic Text, PostScript and PCL 5, and reports the
  missing compatible driver instead of claiming a remote installation.
  There is no `PRINTER$` file transfer, RAP level-52 driver installation,
  Windows driver DLL loader, or new native driver-package format. The existing
  [native printing contract](../design/printing.md) excludes binary Windows
  printer drivers. Captured LPT jobs are RAW and reuse an existing printer's
  renderer configuration without changing it.
- English remains the source/default language. New native strings have
  Italian catalog entries; USER strings include Windows 98 Italian terminology
  (Immissione password di rete, Cattura porta stampante). No ABI or public SDK
  header changed, no vendor code was added, and no panic path was added.

## Host evidence and limits

Exact commands, exit codes and remaining qualification are in the implementer
report, `build/codex/cxsmb-report.md` (ignored build output).

- The native and PE frontend objects compile, including the native 4 KiB
  frame limit, the MPR DLL link, the existing SMB/kernel translation units,
  the print provider and the DOS LPT units.
- The USER/GDI MPR dialog harness, Win32 file wrapper fixture and existing
  common-controls/dialogs harness pass with their repository sanitizer settings.
- Separate **unsanitized assertion diagnostics** pass the real router,
  SMB provider/wire, profile persistence, native/Win32/legacy/canonical DOS
  frontends, native password sheet (English and Italian), NET USE, capture
  store, DOS BIOS/port capture, and all six two-peer print scenarios. These
  diagnostics are not sanitizer evidence. The preserved original router fails
  the new printer-password-list assertion, as required by the regression.
- Suites that enable LeakSanitizer reach their assertions, then fail during
  LSan shutdown because this sandbox denies ptrace. Leak detection was not
  disabled to turn those failures green. The ABI section reports 4898 layout
  checks before the same LSan failure. These suites must pass outside this
  restriction before integration is qualified.
- Reviewed frame pins cover four native password states (English/Italian,
  masked/retry), six new USER states (password/retry/capture in both languages),
  two Point and Print fallback/list states, and the changed Files map/reconnect
  sheets. Existing MPR frame pins remain intact. These are host renders.
- `smbclient` 4.25.1 is installed; `smbd` is absent (also checked
  `/usr/sbin/smbd`). A direct loopback socket probe fails with EPERM at socket
  creation. No independent Samba client/server exchange can run here; the
  two in-process production peers and independent byte fixture are the local
  wire evidence. Original Windows 98/Samba and guest INT 21h execution remain
  lead qualification; no QEMU or image build was run.
- Native-layout classification passes for every changed file: 44 move,
  397 reference and 14 view hits, no new unclassified/stale hit. The two new
  production include files and new C fixtures contain no namespace spelling
  hits; the new Python harness's hits are test references. The full-tree gate
  still has pre-existing failures outside this lane; no catch-all classification
  was added to hide them.

The existing password list is a CiukiOS profile store with Windows 98 logical
logon/cache behaviour, not binary `.PWL` interchange. The existing generic
cache ABI's counted-resource/text-password bounds and embedded-NUL limitation
are unchanged. NW-12 remains partial until its existing original-peer and
image qualification requirements pass.
