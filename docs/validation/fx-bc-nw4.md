# fx-bc nw4: network timestamps, mapped network files, MPR password box

Lane `nw4` of `docs/directives/fx-bc-round7.md` (rules: `fx-bc.md`), inventory
row FM-36. Recorded after `date -Is` returned `2026-11-11T05:23:11+01:00`;
base revision `ce28d84d6` (`wt/fx-bc-nw3`). Host evidence only: the QEMU and
hardware checks are listed at the end for the lead.

## Sources consulted

- MS-CIFS 3.2.4.13 [Application Requests Setting File Attributes](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/c43492ca-1d6b-4bb9-8a2c-982b9c547815):
  an open file SHOULD be set through its FID (TRANS2_SET_FILE_INFORMATION), a
  closed one by name (TRANS2_SET_PATH_INFORMATION); SMB_COM_SET_INFORMATION and
  SET_INFORMATION2 are the older commands; SMB_INFO_STANDARD carries the three
  times, SMB_SET_FILE_BASIC_INFO the times plus the extended attributes.
- MS-CIFS 2.2.8.4.3 [SMB_SET_FILE_BASIC_INFO](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/021549da-ef78-4282-ae93-7ae93acaba97):
  CreationTime, LastAccessTime, LastWriteTime, ChangeTime (FILETIME, 0 = "MUST
  NOT change", -1 = suspend updates), ExtFileAttributes, Reserved (40 bytes).
- MS-CIFS 2.2.8.4.1 [SMB_INFO_STANDARD](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/3e6f3a13-6a40-4f76-af70-bb514554ea5b)
  (set form): CreationDate/Time, LastAccessDate/Time, LastWriteDate/Time as
  SMB_DATE/SMB_TIME pairs, then 10 reserved bytes (22 bytes).
- MS-CIFS 2.2.4.52 (NT LM 0.12 negotiate response, ServerTimeZone at word 15
  byte 1, minutes from UTC) and 2.2.4.10.1 (SMB_COM_SET_INFORMATION: attributes,
  LastWriteTime 0 = unchanged, 0x04 + file name).
- Samba 4.21.0 (`samba-4.21.0` tag): `lib/util/time.c` `make_dos_date`/
  `push_dos_date2` (local = UTC - zone offset; date word then time word; 0 is
  "no time"), `libcli/smb/smbXcli_base.c` (ServerTimeZone `SVALS(vwv+15,1)*60`),
  `source3/libsmb/clifile.c` (`cli_setattrE` pushes the three times in the
  server zone), `source3/smbd/smb2_trans2.c` `smb_set_info_standard` (needs at
  least 12 bytes; FILE_WRITE_ATTRIBUTES on the handle: a read-only FID is
  refused, `check_any_access_fsp`).
- Wine 9.0 `dlls/kernelbase/file.c`: `SetFileTime` leaves a NULL time as 0 in
  FILE_BASIC_INFORMATION; `SetFileAttributesW` sends `attributes |
  FILE_ATTRIBUTE_NORMAL` ("make sure it's not zero", since 0 means unchanged).
  `dlls/mpr/wnet.c` has no password dialog (CONNECT_INTERACTIVE returns
  ERROR_BAD_NET_NAME); the Windows 98 box is taken from the Resource Kit.
- Windows 95 SDK, [Interrupt 21h Function 5705h](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/win95/95func_6fqg.htm)
  (BX handle, CX = 0 "time currently not supported", DX date) and
  [5704h](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/win95/95func_6foo.htm);
  Ralf Brown's list [AX=5706h](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-3003.htm)
  and [AX=5705h](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-3002.htm)
  (5706h/5707h: CX time, DX date, SI = 10 ms units 0-199). FreeDOS K2043
  `kernel/inthndlr.c` answers only 5700h/5701h (other AL: error 1).
- Microsoft, [CreateFileMapping remarks](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createfilemappinga):
  views of one file are coherent on one machine; "Although CreateFileMapping
  works with remote files, it does not keep them coherent ... each computer only
  sees its own writes to the page. When the data gets updated on the disk, it is
  not merged." [Creating a File View](https://learn.microsoft.com/en-us/windows/win32/memory/creating-a-file-view):
  writes reach the file lazily; FlushViewOfFile forces them.
- Windows 98 Resource Kit (owner's extraction, read-only): `wrkc18_2.htm`
  (password caching: "Save this password in your password list" on the network
  prompt; afterwards no prompt), `wrkc26_4.htm` and `wrkc26_10.htm`
  (memory-mapped files are paged through the file cache).

## What was wrong (old code)

1. Timestamps. The SMB client had one setter, `smb_set_info`, which always sent
   TRANS2_SET_PATH_INFORMATION at level 0x101 with the write time and the
   attributes: no creation or access time, never by FID, no Windows 9x level
   (a server without CAP_NT_SMBS refused it), attributes 0 sent as 0
   ("unchanged", so clearing all attributes did nothing). The provider record
   had no creation/access fields, so nothing upstream could ask for them.
   - Win32 `SetFileTime` on a network handle returned ERROR_WRITE_PROTECT (19):
     the handle path had no network branch.
   - Native `ciuki_file_info` SET refused creation/access (`-EOPNOTSUPP`).
   - `SetFileAttributes`, DOS 4301h and 7143h BL=1 rewrote the write time with a
     whole-second copy of the last stat; 7143h BL=5/7 (access/creation) were
     silently dropped (only the write time went out).
   - DOS 5701h on a redirected handle failed when the SFT was closed
     (`vfs_handle_times` had no network branch); 5704h-5707h existed on no drive
     (K2043 answers error 1).
   - GetFileTime/FindFirstFile/71A6h had no creation or access time for network
     files; core UTIME fields of a Windows 9x server were read as UTC.
2. Mapped network files. Network reads and writes in `fdtable.c` returned
   before the section coherence hooks, so a WriteFile did not update resident
   mapped pages and a ReadFile did not see unflushed view bytes; `Z:\x` and
   `\\server\share\x` were two different sections. A flush wrote every resident
   page back, including pages this machine only read, over other clients'
   writes; and pages lived as long as the mapping object, so a new view never
   saw the server's later bytes.
3. MPR dialog: no "Save this password in your password list" box (nw3 put the
   password list behind Files only).

## Decisions

- Wire order (MS-CIFS 3.2.4.13): CAP_NT_SMBS server, level 0x101 by FID when the
  handle may write attributes, otherwise by name; only the named fields are
  non-zero; attributes 0 become FILE_ATTRIBUTE_NORMAL (Wine). If the server
  refuses the level (STATUS_INVALID_LEVEL/INVALID_INFO_CLASS/NOT_IMPLEMENTED,
  ERRunknownlevel, ERRnosupport) or has no NT capability, the Windows 9x path is
  used: SMB_INFO_STANDARD (level 1) for the times, in the negotiated server time
  zone, then SMB_COM_SET_INFORMATION by name for the attributes (level 1 has no
  attributes field). A local time outside 1980-2107 is refused before any
  request. Core UTIME reads (OPEN_ANDX, QUERY_INFORMATION) now add the zone.
- A read-only handle (DOS opens a file for reading and still sets its date with
  5701h) sets metadata by name: an NT server refuses the FID without
  FILE_WRITE_ATTRIBUTES (Samba `check_any_access_fsp`). The router keeps each
  file handle's provider path and write access for this.
- Interfaces: `np_info` gains `created`, `accessed`, `created_ms` and `set`
  (NP_SET_ATTRIBUTES/CREATED/ACCESSED/MODIFIED; `set` 0 keeps the old meaning
  "attributes and write time"); `np_ops.metadata` (appended) and
  `np_handle_metadata`; `vfs_handle_set_times`/`vfs_set_times` with
  VFS_TIME_CREATE/ACCESS/WRITE masks. These are kernel-internal: `abi.h` is not
  changed, so no ABI oracle row is added.
- DOS 5704h-5707h: the unified IFS claims AH=57h. AL 4-7 on an owned SFT
  (local FAT, NTFS, mapped or UNC) is answered from the VFS; 5700h/5701h and
  foreign handles chain to K2043 unchanged. 5705h ignores CX (the SDK: "time
  currently not supported"); 5707h with SI > 199 is error 13. The older f3-49
  dispatcher gains the same four calls. LFN 7143h sends only the field it names.
  A UNC name in an LFN mutation no longer checks the current drive's view.
- Mapped files (no oplock is requested on open; the client caches nothing):
  network I/O runs the same coherence hooks as FAT; aliases of one server path
  share one section; for a section on a network file each resident page keeps
  the SHA-256 of the bytes last exchanged with the server, a flush writes only
  pages whose bytes changed, and when the last view is unmapped (after a
  successful flush) the pages are dropped, so the next MapViewOfFile reads the
  server again. Coherence between computers is not promised (Microsoft's
  remarks); stale bytes are never written over another client's change.
- MPR box: "Save this password in your password list", checked by default (as
  Files and the Windows 98 prompt); `mpr_add_connection` passes
  `CIUKI_NETWORK_SAVE_PASSWORD` for a new map and for the reconnect of a
  remembered drive (`np_reconnect_ex`); the kernel stores the password only
  after the server accepted it. Italian: "Salva questa password nell'elenco
  password" (same string as Files).

## Host evidence

| Command (all `nice -n 19`) | Result |
| --- | --- |
| `python3 -m unittest tests.host.net.test_smb` | 11 OK (wire: FID/name level 0x101 bytes, FILE_ATTRIBUTE_NORMAL, refused level -> SMB_INFO_STANDARD in UTC+1 + SET_INFORMATION, no CAP_NT_SMBS, NT creation/access read, server-zone UTIME; i686 target incl. vfs.c, posixpath.c, fdtable.c, files.c, dos_unified_ifs.c) |
| `python3 -m unittest tests.host.net.test_network_integration` | 2 OK, 10 modes incl. new `times` and `mapped`, default mode with unified 5704h-5707h/7143h and older-dispatcher 5704h-5707h |
| `python3 -m unittest tests.host.win32.test_kernel_core` | 6 OK incl. "w32 network section: dirty-only flush, reread after the last view" |
| `python3 -m unittest tests.host.win32.dialogs.test_dialogs.DialogTests.test_mpr_network_dialogs` | OK, frames reviewed and re-pinned |
| `python3 tests/host/net/control_admin_run.py` | PASS (6 fixtures, 11 i686 objects) |

Failing on the old code (each old file put back alone, then restored):
`sections.c` -> kernel core fails "XXXX" (page 0 overwritten); `fdtable.c` ->
`mapped` fails (no sync/changed); `files.c` -> `times` fails
(`W32_F_TIMES` error 19); `dos_unified_ifs.c` -> default mode fails (no AH=57h
claim). The wire and MPR tests use APIs absent before.

Frames: `mpr-map-masked`/`mpr-map-mask-equivalent`, `mpr-browse` and
`mpr-restore` show the new check box (checked; cleared in the restore script);
`mpr-disconnect*` are unchanged. Reviewed at 800x600.

## For the lead: QEMU or hardware checks

1. Map `Z:` to a Windows 98 share and to a Samba share. In a Win32 program,
   `SetFileTime(h, &c, &a, &w)` on a file opened GENERIC_WRITE, then
   `GetFileTime` and the server's Properties: all three times. On the wire
   (pcap): TRANS2 subcommand 0x0008 level 0x0101 to Samba; to Windows 98,
   level 0x0001 (22 data bytes) with dates in the server's local time.
2. DOS box: `COPY` a file to `Z:` (5701h at close keeps the source date),
   `ATTRIB +R Z:\FILE` then `-R` (SET_INFORMATION / level 0x101 with 0x80),
   and a program calling 5707h/5706h/5705h/5704h on `Z:` and on `C:`.
3. Mapped file: two CiukiOS machines map the same `\\server\share\data.bin`;
   A writes page 1 through a view and flushes, B writes page 0 with WriteFile;
   after A's flush page 0 on the server still has B's bytes; A unmaps and maps
   again and reads B's bytes.
4. MPR: `WNetRestoreConnection` / Map Network Drive with the box ticked; log
   off and on, open the drive without a prompt; untick it and the entry is not
   added (`C:\System\Security\PWL<uid>.PWL` changes only when ticked).
5. No new serial or klog records; failures appear as Win32/DOS error codes and
   the existing `[dosvm] ifs-fail fn=5707 ...` record.
