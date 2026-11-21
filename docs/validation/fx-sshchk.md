# fx-sshchk: defects found over SSH on the trial machine (upd12m)

Directive `docs/directives/fx-sshchk.md`. Evidence: `legacy/local/physical/upd12m/sshcmd-check*.txt`
(private, read in place). Host work only, 2026-11-21. Each item names its root cause, its class and
what the lead checks again over SSH.

## Results

| # | Item | Before (machine) | Root cause | After (host-verified) |
| --- | --- | --- | --- | --- |
| 1 | `startup`, `startup list` | `startup: Broken pipe (error 32)`, exit 1 | The registry broker loads one HKCU hive and re-bound it whenever the caller's (uid, **session**) differed from the bound subject. The SSH REMOTE session of the console's own user (another session id) was refused with EBUSY while the console desktop's links held the hive; `reg_remote_win32` failed, `desk_w32_exchange` mapped it to 1062 (ERROR_SERVICE_NOT_ACTIVE), `native_error` to EPIPE. | HKCU follows the user, not the session (`apps/registry/broker.c`): the same user's REMOTE session shares the loaded hive; another user's REMOTE session or SYSTEM is served in its own scope (HKLM/HKCR, no foreign HKCU: error 2); an interactive (console) logon takes the hive from REMOTE/service links. `STARTUP` explains a provider failure instead of a bare errno. |
| 1b | same class: `PROGRAMS UNINSTALL` of a Windows program | not reached (list failed first) | The documented ENOTSUP for a session without a desktop was a weak symbol; cmd also links `win32_launch.c` (for STARTUP), whose strong definition started the uninstaller's helper with no window station. | `registry_run` answers ENOTSUP unless the caller is a member of an interactive session (`CIUKI_CRED_INTERACTIVE`); the front-end prints "runs on the CiukiOS desktop". |
| 2 | `programs list` (and the Control Panel page, same provider) | listed `Readme.htm`, `Common Files`, `Sierra On-Line`, `areatest`, `Installers`; missed Half-Life, Worms Armageddon, the Quake III demo | (a) item 1's EPIPE: the Uninstall registry was unreadable and `program_list` silently treated EPIPE as "no Windows programs"; (b) every folder of `/Programs` without an uninstall key was a "CiukiOS program", named after any shortcut into it (a Readme), including shared folders and unregistered Windows folders; (c) in-box programs were listed as protected rows. | Rows are: registered uninstallers (DisplayName; SystemComponent=1 hidden: by programs.c for a complete listing, by the registry provider for a page, so pages keep their order), the bundled DOS games and the three protected CiukiOS entries, DOS/native programs (a shortcut to a DOS/native program, or a native ELF). Never: documents, Common Files, unregistered PE/NE folders, in-box programs. An unreadable registry is reported (`registry_state`) by both front-ends. Size: EstimatedSize, else the install folder (InstallLocation, the private uninstaller's folder, or the folder of the uninstall log named by `IsUninst.exe -f"…Uninst.isu"`, `uninstal.exe …\INSTALL.LOG`, `UNWISE.EXE …\INSTALL.LOG`). Both front-ends format sizes with the shared Windows formatter (`ciuki/sizefmt.h`). |
| 3 | `systeminfo` | `OS Version: schema=1`; `Boot Options` broken before ` hwprofile=0` | The provider printed BUILD.TXT's first line (key=value since `scripts/build_identity.py`). BOOT.CFG ends with a line break (`DEFAULT_CONFIG = b"safe=0 serial=1\n"`); the kernel copied it into the diagnostic record and appended ` hwprofile=`. | `OS Version: 1.0.0-beta.1 Build 22b79d987d15` (uname version + build id, ciuki-status `build=`). The kernel's diagnostic record (`devices.c`) and SYSTEMINFO make every field one line (control bytes to spaces, runs of spaces collapsed: the CPUID brand padding too). ciuki-status `boot_options=` and the Control Panel label get the same fix. |
| 4 | `vol`, `chkdsk`, `dir`: serial `1234-ABCD` | every dd-installed machine had the same serial | `mkfs.fat --invariant` (dosfstools' constant volume ID 0x1234abcd) in `scripts/build_image.py`. Also: the kernel FORMAT gave `previous serial + 1`, and a partition format (Disk Management, DISKPART FORMAT) serial 1. | Image: `--invariant -i <serial>` with the serial computed from the build clock by FORMAT's date/time rule (reproducible per build, distinct between builds). Kernel FORMAT (removable and partition): FORMAT's date/time rule, never the volume's previous serial. Setup CD installs keep their random (entropy) serial. No serial change on an installed volume. |

## Decisions and sources

- HKCU per user: Microsoft Learn, "Predefined Keys" (HKEY_CURRENT_USER: "The mapping between
  HKEY_CURRENT_USER and HKEY_USERS is per process and is established the first time the process
  references HKEY_CURRENT_USER. The mapping is based on the security context of the first thread
  to reference HKEY_CURRENT_USER"), <https://learn.microsoft.com/windows/win32/sysinfo/predefined-keys>.
  Deviation kept: Windows maps a user whose hive is not loaded to HKEY_USERS\.DEFAULT; CiukiOS
  answers ERROR_FILE_NOT_FOUND because its broker holds one user hive and `.DEFAULT` is the
  protected template (`wr_key_policy`).
- Add/Remove Programs: Microsoft Learn, "Uninstall Registry Key"
  (<https://learn.microsoft.com/windows/win32/msi/uninstall-registry-key>: DisplayName,
  UninstallString, InstallLocation, EstimatedSize; SystemComponent hides the entry); R. Chen,
  "How does Add/Remove Programs get the size and other information?", The Old New Thing,
  2004-07-09 (size from the install folder when EstimatedSize is missing); Windows 98 Resource Kit
  ch. 25 (in-box programs are Windows Setup components, already cited by fx-accuninst).
  This supersedes fx-accuninst's listing of in-box `/Programs` entries as protected rows; their
  removal stays refused (`cp_program_remove_begin`).
- InstallShield 5 `IsUninst.exe -f<log>` (Half-Life, Worms Armageddon: `Uninst.isu` in the
  install folder, `docs/validation/fx-wormsinst.md`), VISE `uninstal.exe <folder>\INSTALL.LOG`
  (Quake III demo, `C:\Q3Ademo`), Wise `UNWISE.EXE <folder>\INSTALL.LOG`
  (`docs/validation/fx-instcensus.md`): the log's folder is the program's.
- Volume serial: Microsoft, "FAT: General Overview of On-Disk Format" (Hardware White Paper,
  1.02, 1999), BS_VolID: "This ID is usually generated by simply combining the current date and
  time into a 32-bit value." FORMAT's combination (low word (month<<8|day)+(seconds<<8|hundredths),
  high word (hours<<8|minutes)+year) is the MS-DOS/Windows FORMAT rule. Windows 98 Resource Kit
  ch. 10 ("Windows 98 does not perform volume tracking based on the volume serial number because
  … some might have duplicate serial numbers (as is the case with bulk-formatted floppy disks)"):
  a duplicate serial is legal and nothing in Windows renumbers an imaged volume.
- No first-boot re-serialization: on CiukiOS the serial is an input of every OWNER proof
  (`owner_proof_raw`), of `bootstrap.state` (`ciuki_provision_volume_id`) and of the broker's and
  restart journal's volume identity; changing it on an installed volume would need the
  fx-resizeowner relocation of every record. Existing installations keep their serial
  (dd-installed machines `1234-ABCD`) until a Setup CD install or a new image.

## What the lead checks over SSH (after the package)

1. `startup` and `startup list` exit 0 and list the Run/StartUp entries (Control Panel Startup tab
   shows the same); `startup disable <name>` / `enable` round trip.
2. `programs list`: Half-Life, Worms Armageddon and Quake III Arena Demo listed with sizes (tens of
   MB); no `Readme.htm`, `Common Files`, `Sierra On-Line`, `areatest`, `Installers`; exit 0. The
   Control Panel's Add/Remove page shows the same rows and the same sizes (Windows units).
3. `programs uninstall "Worms Armageddon" /Y` over SSH: exit 1 and "runs on the CiukiOS desktop"
   (nothing started); the same from the Control Panel runs the uninstaller.
4. `systeminfo`: `OS Version: 1.0.0-beta.1 Build <ciuki-status build=>`, `Boot Options` on one line
   ending `hwprofile=0`; `ciuki-status`/`ciuki-logs` `boot_options=` on one line.
5. `vol C:` on the trial machine still `1234-ABCD` (expected: no re-serialization); a new image
   gives a different serial per build; `format A:` (or a USB stick) gives a date/time serial.
