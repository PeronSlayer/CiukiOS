# DOS calibration media staging

## Sources and decision

The Windows 98 Resource Kit, chapter 28, *File System Architecture*, owner
research copy `build/rskt/wrkc28_5.htm:18–55,88–106`, describes file access
through IFSMgr and protected-mode CDFS; MSCDEX is not required in a Windows
DOS session. Microsoft's [Windows 95 DOS-box explanation](https://devblogs.microsoft.com/oldnewthing/20071224-00/?p=24063/)
also describes INT 21h file operations being routed through the protected-mode
file manager, with per-VM DOS state. These describe Windows 95/98, not NTVDM.
The [Microsoft MS-DOS Programmer's Reference](https://www.pcjs.org/documents/books/mspl13/msdos/dosref33/)
provides the DOS drive/current-directory and file-operation conventions.

Choose directive route (b): unchanged installer ZIP members in the run
overlay's outer `/SYSTEM/MEDIA/<ID>`, visible as `D:\SYSTEM\MEDIA\<ID>`.
This models installation from an existing read-only source tree into the
user's writable `C:\GAME\<DIR>`. It needs no kernel change or CD attachment.

Repository evidence:

- `src/kernel/vm/dos_file_vm.c:194–219`: C: is the private disk; D: maps
  native system C: read-only through the user's identity gate. E: is an
  optional first removable drive, so cannot be assumed available.
- `src/kernel/vm/dos_identity.c:239–252,280–294`: the gate checks real
  components and authorizes reads, including filtered directory searches.
- `src/kernel/vm/dos_unified_ifs.c:85–93,370–382`: guest D: paths are
  translated to the native drive and directory entries pass the identity
  gate before being returned, rather than being filtered by a path allowlist.
- `src/kernel/fs/security_policy.c:98–104,163–177,220–235`: `/System` has `POLICY_PROGRAM`; its
  descendants inherit that policy, which permits reads. Using this existing
  subtree avoids unowned arbitrary root directories. No policy is widened.
- `src/kernel/vm/dosvm_mscdex.c:323–355`: the MSCDEX interface supports
  audio/control but explicitly rejects VTOC/data-sector I/O. Its existence
  does not establish a DOS CD file path. Route (a) cannot currently supply
  installer files; the native desktop CD acceptance case is insufficient.
- `src/kernel/fs/mount.c:1026–1047` and `src/kernel/fs/vfs.c:767–777`:
  native ISO media attach as `ro_volumes`, without setting
  `VFS_DRIVE_REMOVABLE`. The DOS E: mapping selects that flag, so it does not
  provide a second route to the native CD filesystem either.

The nested base and `UNIFIED.SHA` remain byte-identical. A shortened base
may declare a partition longer than its file; the VM zero-fills its tail.
Post-run extraction uses `dos_games.desktop_c()` exclusively, validates the
unchanged base against its sidecar, and reads committed journal sectors over
that base. Missing journals are an explicit extraction failure.

Hexen and Jazz have no installers. A generated `CALCOPY.BAT` in their source
tree creates directories and copies each original member through DOS into
C:, so these writes also persist in the desktop journal. It then registers
exactly those members as `C:\CIUKOWN\<DIR>.OWN` (fx-beta-uninstall); installer
media carry `OWNREG.BAT` only once the title's install is pinned (fx-calimg17). Command steps
explicitly select the drive before changing directory (DOS CD alone does
not change the current drive).

`acc-install-*` currently has no runtime staging hook: `scripts/test/dos_games.py:661`
(`installation_case()`)
produces blocking pending cases without executable actions or `dos_game`.
Their plans use this same D: source; exploration uses the shared media
stager. They remain pending until lead calibration, as before. The separate
gameplay `dos_games.stage()` stages already-installed game fixtures and is
outside this installer-media change.
