# CD identity and WGL lookup corrections

Research checked on 2026-11-23 for directive fx-cxrevcd.

- [Microsoft CDFS CdQueryFsAttributeInfo](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/filesys/cdfs/volinfo.c)
  sets FILE_UNICODE_ON_DISK for Joliet. The mounted ISO hierarchy, rather
  than DRIVE_CDROM, must supply that capability to Win32 and DOS 71A0h.
  Keep the existing plain ISO/Storm flags and the existing FAT/NTFS flags.
- [Microsoft file identity contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/ns-fileapi-by_handle_file_information)
  associates the file index with the volume containing that file. Validate
  the open node's generation and mount binding with px_ro_check_locked before
  reporting the provider serial/index; a replacement disc cannot supply
  identity for an old handle. Use the existing I/O error path.
- [Wine 10.0 mountmgr VOLUME_GetSuperblockSerial](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/mountmgr.sys/device.c)
  computes four byte-lane sums, with Windows 9x byte order. Zero is a possible
  checksum: track validity separately from its numeric value. Preserve the
  existing boot-sector identity fallback for providers without this checksum.
- [Wine 10.0 OpenGL lookup](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/opengl32/unix_wgl.c)
  checks the current context's extension/version as well as driver symbol
  availability. Generate capability requirements from Mesa's pinned API XML
  for both existing procedures and generated aliases/thunks. Do not cache a
  global lookup result across contexts. Keep Half-Life's advertised Savage
  extensions and GL 1.1 export exclusion.

Host evidence: optical tests (23), kernel32 files/wrappers (2) and the two
InstallShield/CD fixture groups pass. Independent UBSan runs pass the WGL
capability matrix and real Mesa/Savage/Half-Life cases (209 advertised
procedures), DOS including protected-selector 71A0h, the Half-Life MCI CD
check, and ABI layout (4,898 checks plus command and opcode uniqueness).
Kernel files complete 32,903 functional checks but report a recovered
misaligned int64_t store at unchanged proc/clock.c:151. The same diagnostic
and check count reproduce with the changed native-harness inputs restored
from HEAD 7729f9ebe. This is a baseline finding requiring lead disposition;
the kernel-files UBSan lane is not sanitizer-clean. The disk wire appends
filesystem_flags at offset 120, size 124, with every field offset asserted in abi_layout_test.c.

Canonical WGL, ABI, kernel files, DOS and MCI ASan runs are blocked by
LeakSanitizer's ptrace restriction; leak detection was not disabled to get
past it. Exact commands, sanitizer policies and outstanding integration work
are recorded in `build/codex/cxrevcd-report.md`. No QEMU or image qualification
is claimed.
