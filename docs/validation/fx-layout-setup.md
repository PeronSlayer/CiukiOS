# Native Setup installation

Implementation research checked 2026-11-15. This lane follows the lead's
R3-1, R3-4 and R3-8 in [fx-layout](fx-layout.md): the image configuration
selects the source layout; Setup preserves it on the CD and fresh disk.

- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  defines directory attributes and long/short entries. The bootstrap anchor
  keeps hidden and system attributes; filesystem views are kernel metadata,
  never FAT junctions or duplicate payload trees.
- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  requires component-aware, case-insensitive matching. Placement uses the
  existing native image planner, including pinned boot files and command views.
- [GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya)
  and [CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  distinguish compatibility directory paths from personal/common storage.
  Logical catalogue/SFC paths remain unchanged; native payload placement is
  recorded separately for the fresh destination, which has no bound views yet.
- The owner's read-only Windows 98 Resource Kit, `wrkc07_3.htm:12–52` and
  `wrkc10_7.htm:57–96`, was checked for profile contents, case preservation
  and actual filesystem-generated short names. No book text is redistributed.

Repository audit: `build_cd.py` previously extracted payloads by logical name
with raw mtools; `libsetup` copied those names onto an unbound fresh volume;
its provisioning/configuration writers and libdisk's phase markers assumed
the old tree. All require destination-aware handling. `cdview.c` verifies
only `SYSTEM/BOOT.CFG` and `SYSTEM/VMM.ELF`; both are pinned physical inputs
on either layout, so its raw lookup needs no change.

The private CD manifest adds physical paths and the selected layout without
changing public SDK records. Setup verifies copied files before publication.
For boot-image files the physical path names both source and destination;
ISO `SOURCES/` records keep their optical source path and place the installed
archives in `CiukiOS/System/Sources`. Optional component catalogues continue
using logical paths, so later component removal/reinstallation uses the views.
The native marker is withheld until configuration, origin-2 provisioning,
boot configuration and installed state are durable; libdisk writes and checks
it immediately before sealing and publishing the canonical MBR. First boot
ACCOUNT allocates the native profiles through the existing OWNER layout reply.
Layout 0 retains the old install path. Execution evidence and outstanding
integration work are recorded in `build/codex/fx-layout-setup-report.md`.
