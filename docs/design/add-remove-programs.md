# Add/Remove Programs (f2-87)

## Windows Setup and Startup Disk (fx-cp-setup)

Research checked on 2026-10-29, before implementation:

- Microsoft [KB142181, How to Install and Remove Programs in Windows](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/142/181.HTM)
  (Microsoft-authored KB, archived mirror): Windows Setup selects optional
  components with check boxes; Install/Uninstall retains application uninstallers.
- Microsoft [KB296532, How to Create a Windows 98 Startup Disk](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/296/532.HTM)
  (Microsoft-authored KB, archived mirror): Startup Disk / Create Disk prompts
  for a diskette in the drive.
- The licensed Windows 98 Resource Kit was read in place, without copying:
  `wrkappb_3.htm`, Contents of the Windows 98 Startup Disk, says the applet
  requests the Windows CD when its local startup files are unavailable;
  `wrkc03_2.htm`, Optional Components, describes grouped selection, sizes and
  dependencies; `wrkc25_2.htm` distinguishes registered uninstallers and shared
  files. These are Windows 98 behaviours; no NTVDM assumption is involved.
- Microsoft [FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf),
  BPB, FAT and directory sections: a boot signature alone cannot establish
  that the kernel and rescue applications are present or executable.

Repository comparison and implementation decisions:

- The installed system mounts the ISO namespace; the Setup boot FAT is
  published as C: only in Setup mode (`storage_setup_identify`). Optional
  files therefore need explicit ISO sources. The existing payload map and
  `config/cd-components.json` generate `/system/SETUP.LST`; the CD stages
  exactly those files in `COMPONEN`, using numbered 8.3 names and hard links
  during staging. This avoids introducing a second FAT reader or a raw-disk
  privilege to the applet. Each file retains its size, SHA-256 and destination.
  A read-only comparison with the lead's existing payload manifest found
  1,641 optional files / 34,432,228 bytes; its existing CD manifest reports
  196,007,936 bytes of headroom. These are planning measurements for that
  existing source state, not qualification of the changed image. The lead
  accepted this extension of O1-A's ISO layout in round 2 and runs the normal
  CD size/hash qualification; the bulk system payload stays in the boot FAT image.
- Selectable groups cover existing native games, accessories, NetSurf,
  multimedia examples, developer tools, soundfonts, DOS and Windows support,
  a FreeDOS reference when present, Radeon firmware and the bundled installer.
  Only files actually in the payload map appear. The kernel, core drivers,
  the system licence catalogue and account provisioning are excluded. DOS titles inside UNIFIED.IMG
  retain the existing Install/Uninstall machinery; the separate DOS support
  group disables the whole personality when removed. Network client means NetSurf, not unloading kernel networking.
- Component mutation requires a live administrator query and a catalogue-bound
  SYSTEM job, plus the kernel path policy. File copies verify hashes, flush temporary files and
  rename; removal preserves modified files and uses the uninstall shortcut
  and icon cleanup. Partial operations report an error and refresh actual state.
  Group presence is computed from installed files, not a claimed success flag.
- Startup Disk is deferred until after 1.0.0 beta (fx-cp-setup-r2). Create Disk
  remains disabled, with the Setup CD Rescue page named as the recovery medium.
  No bootable rescue floppy is claimed. The fixture-only memory copy adapter
  lives in the storage test; FM-33 and raw diskette copies share the safe final
  sector-zero publication helper.
- SYSTEM updates SFC's sealed verification companion after component changes.
  Removed files show their component name and do not count as changed/deleted;
  verified re-addition restores their entries. The round-2 format, authority and
  full coverage details are recorded below.

The existing Control Panel applet owns one sorted list and confirmation. It
combines the copied HKLM/HKCU registry adapter, bundled game provenance already
installed in `/system/licenses/*-UPSTREAM.json`, and user program directories.
System components remain visible and protected. No installer engine is added.

Research (rechecked 2026-10-21):

- Microsoft, [Uninstall registry key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key):
  DisplayName, DisplayVersion, Publisher, InstallLocation, EstimatedSize and
  UninstallString are installer-owned metadata. Re-read after the process exits;
  never delete a registry entry to pretend an uninstaller succeeded.
- Microsoft, [ARPNOREMOVE](https://learn.microsoft.com/en-us/windows/win32/msi/arpnoremove)
  and [ARPNOMODIFY](https://learn.microsoft.com/en-us/windows/win32/msi/arpnomodify):
  NoRemove prohibits removal, including when UninstallString is absent.
  NoModify alone does not prohibit removal. Protected entries remain visible
  as required by the directive, rather than using older Windows' hiding behavior.
- Windows 98 Resource Kit, chapter 25, `wrkc25_2.htm`, Installing Applications
  Locally / Using Add/Remove Programs with Win32-based Applications, read in
  place from the lead checkout's `build/rskt/`: Add/Remove finds Setup/Install
  on selected drives; DOS applications normally run their own Setup.exe.
  `wrkc31_10.htm` describes stale entries after manually deleting a program.
  The licensed book is not copied or redistributed.

The bundled image is a logical FAT volume. Removal must use the existing kernel
FAT driver with exclusive access to the backing file, retaining the C: write
gate and refusing while a VM holds its read/deny-write handle. All errors,
including failed durability barriers and partial cleanup, must be reported.
Licences remain in /system/licenses. Shortcut cleanup matches path components,
not display-name substrings, and is covered by the same confirmation.


Implementation decisions (f2-87 continuation, 2026-10-21):

- Keep the existing applet and copied registry adapter. Read both hives;
  preserve the adapter's 32-record ceiling and use a 96-entry combined list.
  The applet sorts names case-insensitively. Win32 size is the installer-owned
  EstimatedSize in KB; directory/native sizes come from allocated stat blocks,
  and bundled sizes include the FAT clusters of files and directories.
- A user `.ciuki` file uses the shell's existing CIUKLNK3 record format. There
  was no separate `.ciuki` launch schema in the repository. Discover these
  records and shell `.lnk` records for `/Games` and `/Programs`; keep the
  executable, arguments and working directory in that established format.
- Protected native identities, DOS kernels, w32srv and fonts are visible.
  NoRemove and SystemComponent prohibit removal; NoModify alone permits it.
  The confirmation names the selected application and includes shortcut
  removal. Bundled-game confirmation explains the system-reinstall requirement.
- GAME_QUERY (12) and GAME_REMOVE (13) extend DOSVM version 1 with fixed game
  IDs only. They grant no VM/display capability. A single owner mount uses the
  existing VFS sharing and C: write authority, a logical block provider, and
  the production FAT driver. Traversal is bounded to depth 16 and 16,384
  entries, with a read-only preflight before removal and FAT ownership
  validation before write enable. Queries do not enable writes. Kernel and
  SDK compiler frame limits remain unchanged.

  Amendment 3 keeps f3-52 WAIT_PRESENT at operation 11 and assigns management
  operations 12/13. The kernel header is also the SDK's public ABI source;
  the layout dump discovers constants from it, while the independent host
  oracle fixes their expected values. Registry metadata and removal semantics
  above are unchanged by this numbering correction.
- Remove clears the digest cache after attempted FAT mutation and deletes
  matching game/kernel COW files. A live backing-file read/deny-write handle
  prevents removal. Preserve every installed licence/provenance file. Report
  I/O, sharing, bounds and partial-cleanup failures instead of claiming success.
- The Win32 adapter re-resolves protection and UninstallString. Its existing
  launch helper can report the child's exit status before returning; the
  adapter waits for that result and the applet re-reads registry metadata.
  A surviving key is an incomplete removal, not a fabricated registry deletion.
- Shortcut cleanup compares normalized path components, including DOS C:
  spellings. It checks shell Programs, both Desktop locations, and external
  `.ciuki` records under Games/Programs. Native FAT has no symlink ABI; host
  fixtures reject symlinks during tree preflight. Forget removed shortcut
  positions in desktop.cfg and bundled per-game launcher preferences.
- DESK_SETTINGS_PROGRAMS (9) requests native inventory and launcher refresh
  after settings persistence. The existing shell discovery worker queries
  bundled presence; Games omits removed IDs. DOS Box's create path also checks
  presence and explains that a removed bundled game requires reinstallation.
- Install uses the shared file dialog and its removable/CD Places. The
  launch-owned Control Panel sends an existing DESK_LAUNCH request named
  `install`; the desktop validates a SETUP.EXE/INSTALL.EXE/BAT under /mnt/d..z
  and hands it to the existing launch worker. No installer engine is added.
  BAT classification follows the existing DOS route; mounted-media DOS paths
  translate to their drive letter. Ordinary clients retain their launch rights.

Validation belongs to `build/codex/f2-87-report.md`. The changed Add/Remove
frames were visually inspected in both existing themes before updating their
pixel baselines. Fixture FAT operations never modify the canonical games disk.


Continuation validation notes: the device-manager render fixture still lacked
its existing Programs page filename/count, causing a UBSan bounds failure.
After repairing that fixture, three older reference frames (System category,
Display and Fonts) were reproduced with the unmodified HEAD Control Panel
sources and matched the current renderer exactly. They were visually reviewed
and their stale hashes refreshed, alongside the new Programs frame. This did
not change those three production views. The Add/Remove references were also
reviewed in Ciuki Blue and Platinum. Detailed commands/results are in the
implementation report.

For uninstall keys without InstallLocation, a private uninstaller's containing
directory is used only to identify shortcuts. Shared/system directories are
never inferred as ownership of all their shortcuts. Record I/O errors propagate
as incomplete cleanup; malformed records are not treated as executable launch
records. User preference writes keep the existing asynchronous settings writer.


Amendment 1 (2026-10-21) supersedes the inventory ceiling and removal-lifecycle
notes above:

- Rechecked Microsoft's [Uninstall registry key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key),
  [NoRemove](https://learn.microsoft.com/en-us/windows/win32/msi/arpnoremove) and
  [NoModify](https://learn.microsoft.com/en-us/windows/win32/msi/arpnomodify)
  documentation against the copied adapter. Preserve installer-owned fields
  and the existing protection behavior; retain separate HKCU identity even
  when HKLM fills the requested buffer. Bounded results explicitly flag
  omissions; uninstall completion checks the selected key directly instead
  of inferring absence from a truncated list. The combined list preserves
  protected rows by displacing
  removable rows, and explains the limit without clearing the inventory.
- Read the owner's Resource Kit in place: `wrkc25_2.htm` (Installing
  Applications Locally), `wrkc31_10.htm` (stale uninstall registration), and
  `wrkc05_7.htm` (irreversible removal confirmation). Keep Setup/Install
  discovery and the installer-owned uninstall path. No private text or
  media is copied into tracked files.
- The owner-side block callbacks supply the mandatory seek-position output.
  Host validation mounts an independent FAT image inside an outer FAT/VFS
  fixture, exercising the real owner provider, rather than only the tree walker.
- The execution contract now specifies management-only delegation, matching
  game reservation across both DOS kernels, and the durable pending identity.
  Cleanup is retryable after an absent subtree or a settings/COW failure.
  Icon ownership is collected and durably saved before shortcut deletion;
  the marker is removed only after those steps succeed.
- Native inventory refresh has a distinct flag, consumed independently of
  wallpaper/settings reload. External-only launch records in `/Games` and
  `/Programs` establish ownership. Bundled shortcuts normalize DOS Box paths
  and match executable tokens independently of optional switches and case.
- DOS installer preparation returns to the existing desktop launch mailbox.
  Its main thread calls `desk_task_launch` for DOS Box, preserving supervisor
  delegation. The unprivileged shell helper refuses a DOS spawn.

fx-4 (2026-10-23) amends the owner provider: since f3-63 the titles live in
`C:\SYSTEM\DOS\UNIFIED.IMG`, whose reference MBR holds one active FAT16
partition of type `0Eh` at LBA 63. The provider recognised only type `06h`,
mounted the MBR as a BPB and refused every query, launch and removal with
`EINVAL` (DOOM and Quake `error=-5` on the T23 trial of image `9a60215f`).
It now selects the partition with `partition_dos_primary()`, the rule the
VM uses for C: (`docs/design/dos-dpmi-contract.md`, fx-4 section, with the
Microsoft and FreeDOS sources), and reports the failed step and the FAT
diagnostic for the creation refusal record. Host evidence:
`test_actual_owner_provider_partitioned` in
`tests/host/desktop/test_add_remove.py`.

fx-4b: removal first stops a running background check of `UNIFIED.IMG`
(it holds the image deny-write), deletes the verified stamp
`C:\SYSTEM\DOS\UNIFIED.VFY` after committing its `REMOVEn.PND` marker, and
re-arms the check when it ends (`dos-dpmi-contract.md`, fx-4b section).

Focused host evidence and environmental sanitizer limitations are recorded in
`build/codex/f2-87-report.md`. Guest evidence remains the lead's responsibility.

## Round 2 lead decisions and SFC verification policy

Research checked 2026-10-29: Windows 98 Resource Kit `wrkc27_2.htm`,
Tables 27.3–27.4 and the uninstall note immediately after them, describes
updating verification information after deliberate changes and deletions.
Microsoft [KB231793](https://ftp.zx.net.nz/pub/mirror/ftp.microsoft.com/MISC/KB/en-us/231/793.HTM)
confirms this Windows 98 verification-table workflow. `wrkc03_2.htm`,
Optional Components and Dependencies, describes required components and forbids
cycles. These sources were read before round-2 implementation; modern NT SFC
is not the behavioral reference.

The lead's fx-cp-setup-r2 decisions supersede the unresolved prerequisites above:
Startup Disk is deferred until after 1.0.0 beta; the Setup CD Rescue page is the
recovery medium. COMPONEN is accepted; the existing measured headroom remains
196,007,936 bytes, pending canonical CD qualification by the lead.

Component file changes use a new administrator-only call-99 SYSTEM job. The
SYSTEM-sealed SETUP.LST supplies the only permitted destinations, sizes and
hashes; source bytes are read as the caller. A private deny-write description streams
large soundfonts and DOS images in 4 KiB chunks, without applying the
executable-loader snapshot limit or retaining whole files in memory. The same job removes or restores
each file and updates the SYSTEM-sealed SFC.CMP verification companion. Its
first 32 bytes bind it to SETUP.LST's SHA-256; the remaining 2,048 bytes are
removed-component bits in catalogue file order (at most 16,384 files). Missing
state means the original installed baseline. Invalid state fails the scan.
This preserves the immutable build hashes in SFC.LST, grants no baseline editor
to the applet, and bounds state storage independently of operation count.
Partial operations return errors; successful per-file state survives retries.
The applet tracks disagreements between file presence and verification bits,
so Apply can retry a failed verification write even after bytes were published
or removed.
SFC lists removed-component entries with their component name without counting
them as changed or deleted. Re-add verifies original bytes and clears the bit.
A VFS writer turn covers the final modified-file check and publication or
deletion, preventing shared sample edits from racing that check.
Concurrent component jobs receive EBUSY rather than overwriting each other's
verification state. Direct writes to the catalogue and companion are sealed.


Round-2 catalogue coverage is manifest-backed: native games, accessories,
NetSurf, multimedia, developer tools, soundfonts, Windows application support,
DOS application support, FreeDOS reference (when present), Radeon CP firmware,
and the Quake III demo installer. The system licence catalogue and linked-in kernel parts
(lwIP, jitterentropy) remain installed. DOS reference requires DOS support;
the Windows installer requires Windows support. Warnings describe the OPL MIDI
fallback, loss of DOS/Windows applications and loss of Radeon CP acceleration.
Selection asks before also removing dependents or adding their prerequisites;
execution removes dependents before their prerequisites and adds prerequisites
first.

Read-only round-2 measurement against the lead's existing payload manifest:
1,898 optional files / 318,808,838 bytes, with the reference group absent there.
This exceeds the previously measured 196,007,936-byte CD headroom by
122,800,902 bytes before ISO directory/alignment overhead. The figure is a
planning warning, not a changed-CD measurement. The lead must resolve capacity
at qualification; no image was built to infer a new qualified size or hash.

The fixture-only memory-buffer floppy adapter was removed from production and
kept in the storage test. Fixture filenames are ordinary DATA*.TXT, not DOS
kernel/shell names. The sector-zero publication helper is shared with FM-33's
real formatting path, which now reads back the final sector and attempts to
invalidate a failed publication. Existing raw diskette-copy functionality still
uses that helper; no test claims a working Startup Disk.
