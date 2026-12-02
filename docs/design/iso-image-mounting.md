# ISO image mounting

fx-isomount, 2026-12-02. Mode 1 images contain 2048-byte logical sectors.
The existing ISO 9660/Joliet driver validates the descriptors and extents;
the file provider supplies sectors without loading the image into memory.

Primary sources checked before implementation:

- [Microsoft Mount-DiskImage](https://learn.microsoft.com/en-us/powershell/module/storage/mount-diskimage):
  ISO attachments are read-only, need no administrator on Windows clients,
  and a second attachment of the same file fails as in use.
- [Microsoft Dismount-DiskImage](https://learn.microsoft.com/en-us/powershell/module/storage/dismount-diskimage):
  an ISO can be ejected by its device; no administrator is required on clients.
- [AttachVirtualDisk](https://learn.microsoft.com/en-us/windows/win32/api/virtdisk/nf-virtdisk-attachvirtualdisk):
  the attached device receives a security descriptor (by default the source
  file's). Opening the backing file as SYSTEM would discard that boundary.
- [CreateFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea):
  a live handle's sharing restrictions apply until it closes.
- [Microsoft AutoRun notifications](https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-reg):
  media arrival notification and AUTORUN.INF feed the shell's ordinary
  AutoPlay policy. Image attachment publishes the same notification.
- [GetDriveType](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdrivetypea):
  an optical volume reports DRIVE_CDROM (5).
- [ECMA-119](https://ecma-international.org/publications-and-standards/standards/ecma-119/):
  volume descriptors and directory records belong to the CD file system.
- [Linux v6.12 loop.c](https://github.com/torvalds/linux/blob/v6.12/drivers/block/loop.c):
  retain the backing file, derive capacity from its size, and serialize
  configuration/rundown independently of file I/O.
- Windows 98 Resource Kit, chapter 10, `wrkc10_7.htm` (local read-only
  research text): CDFS sits above the CD-specific storage driver and serves
  protected-mode and DOS file access. Chapter 28, `wrkc28_5.htm`, describes IFSMgr/CDFS for
  Windows 98 DOS sessions, distinct from NTVDM.

The repository already has the descriptor validator, Windows 9x ISO serial,
generation-checked VFS namespace, media notifications, shell AutoPlay and
Win32 CD volume queries. Image attachments use those same paths. They do
not emulate a Windows SCSI miniport or audio tracks.

Each mount retains a subject-bound VFS table and deny-write source handle.
An image-source description also denies delete. Duplicate attachment uses
the open object identity, so aliases cannot bypass it. At most eight image
devices exist, allocated on demand; exhausted slots or letters fail cleanly.
Their letters are independent of the physical ATAPI slots and are released
on eject. The retained device record outlives stale handles, while namespace
and device generations prevent those handles from observing a replacement.

Lead decision fx-u13isomount: an attached image is globally visible to local
sessions, like a physical CD drive. This is the project's explicit device
policy; AttachVirtualDisk's source-descriptor inheritance is not implemented.
Opening the source still uses the mounting user's retained subject. Eject
is permitted to that uid and administrators, with authority rechecked under
the target reservation.
The original session owns the lifetime. Its end retires the device through
the optical service; logoff and shutdown release the backing handle. No
mount state is saved. Mount permission always comes from the source file
resolver, never from a supplied uid or session field.

`IMGMOUNT path.iso`, `IMGMOUNT /LIST` and `IMGMOUNT /EJECT X:` are the native
Terminal/SSH interface. Files offers Mount and opens the returned root.
AutoPlay receives the ordinary optical publication and keeps its existing
AUTORUN.INF prompt and per-volume remembered-choice policy.

Raw 2352-byte BIN/CUE images need a track/layout parser and data-sector
extraction; NRG container interpretation needs a separate parser. Only a
validated 2048-byte ISO sector stream is admitted. An `.img` that really
contains ISO sectors can be mounted explicitly through IMGMOUNT;
extension alone never certifies its format.

Source readiness is checked before cached ISO views can be used, and by the
optical service once a second. A changed backing mount/device or ended
session invalidates the target generation and retires its source handle.
Eject checks the caller's uid again under the target reservation, so a
letter reused during the request cannot authorize ejecting another user's
image.

The provider re-enters the same VFS for its source. A cross-volume operation
can already own both letters' guards. The source's retained deny-write
description then borrows the same task's existing guard; it still reads
through the ordinary private FAT reader and checks its frozen grant and
generation. The cross-volume MoveFile host case caught a self-wait before
this admission was added. RO-provider readiness, reads and expiry use namespace-only I/O windows when
borrowing a guard already owned by their logical caller. These nested windows
do not replace or clear the outer io_owner, io_mode, sequence or hold state. No new panic path is introduced.

DOS follows the existing data-CD selection: at VM creation E: maps the first
removable volume, otherwise the first mounted ISO volume visible to that
VM's retained subject. This includes file-backed images. DOS D: remains the
host system-volume view. An already running VM keeps its existing mapping;
its generation checks reject removed media. The separate MSCDEX CD-audio
transport still describes physical TOCs/WAV tracks, not a Mode 1 image.


fx-u13isomount review implementation decisions (2026-12-02):

- Media commands copy their request once. Safe Remove determines image versus
  physical authority under the target reservation, and checks session authority
  again before any physical fallback. Mutable user memory cannot change the
  authorized drive.
- Native `/mnt/<letter>/...` source names become equivalent absolute legacy
  drive paths before the subject-bound open; ordinary native-root names use C:.
- Virtual letter allocation snapshots every session's network mapping outside
  namespace, retains the candidate drive guard, then validates the current
  mapping mask and publishes the slot in one router-locked callback that takes
  namespace. A conflicting candidate is never published. Router mapping and
  local slot publication both take router then namespace; the callback does no
  device I/O and acquires no drive reservation. No namespace-to-router lock
  acquisition is introduced.
- Production optical poller startup, service, physical coexistence and storage
  shutdown refusal/retry must be covered by the canonical ISO host gate.

Sources rechecked for this revision: [Mount-DiskImage](https://learn.microsoft.com/en-us/powershell/module/storage/mount-diskimage),
[AttachVirtualDisk](https://learn.microsoft.com/en-us/windows/win32/api/virtdisk/nf-virtdisk-attachvirtualdisk),
[AutoRun](https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-reg),
and [Linux v6.12 loop.c](https://github.com/torvalds/linux/blob/v6.12/drivers/block/loop.c).
The local Resource Kit `wrkc10_7.htm` and `wrkc28_5.htm` confirm reuse of the
CDFS/storage layering, including redirected network device support.

Second-review corrections (2026-12-02; workstation `date` checked): blockers
input uses a complete per-call allocated snapshot; namespace protects shared
output only. Nested source-provider boundary regressions check outer owners,
modes, sequences, hold tokens and hold records during readiness, reads and
expiry as well as after each call. AutoPlay tests retain keyboard navigation
and use deskprops' offered-row calculation for mouse selection and disabled
rows. [WNetAddConnection2](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetaddconnection2w)
defines local-device redirection and rejects assigned local devices; mapping
access must remain valid throughout ISO allocation, including revalidation.
The local Resource Kit `wrkc28_5.htm` describes IFSMgr arbitration of local
and redirected devices. These sources motivate atomic namespace publication;
the lock protocol is an implementation decision specific to this VFS/router.
