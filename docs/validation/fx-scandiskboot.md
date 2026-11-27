# Dirty fixed-volume startup checks

The fx-scandiskboot directive requires a visible, cancellable integrity check
after an unclean shutdown, followed by live write admission. Skipping keeps
the fixed volume read-only. This supersedes the earlier fixed-volume Skip
write-admission policy; the removable-media policy is unchanged.

## Primary sources and implementation decision

- Windows 98 Resource Kit, chapter 10, **Disks and File Systems**:
  `build/rskt/wrkc10_1.htm`, paragraphs on improper shutdown;
  `wrkc10_6.htm`, **How Win.com Determines Improper Shutdown**;
  `wrkc10_5.htm`, **Using ScanDisk** (owner's read-only extraction in the
  main checkout). Startup examines the dirty/hard-error indications. Standard
  checks allocation metadata, files and directories; Thorough adds a surface
  test. A standard dirty-volume check must not read file payload or every
  data sector. The local licensed Resource Kit text is the source consulted.
- Microsoft [KB Q152404, preserved original text](https://helparchive.huntertur.net/document/106461):
  startup checks apply to the affected drives; cancelling or failing a check
  leaves their indications for another start. AutoScan controls startup
  prompting. This is the Windows 95 OSR2/98 VFAT path.
- Microsoft [FAT specification 1.03](https://yunes.informatique.univ-paris-diderot.fr/wp-content/uploads/cours/PROGAVANCEE/datas/fatspec.pdf),
  **FAT Data Structure** and **FAT32 FSInfo**: use the low 28 FAT32 bits,
  distinguish free, bad and end-of-chain entries, preserve reserved high
  bits, and treat FSInfo as a hint. Dirty/error indications do not prove
  ownership or mirror agreement.

Repository audit: `storage_enable_write()` returns on `mount_pending` before
`boot_scandisk()`. Large D: therefore uses `storage_census_service()`, not the
synchronous boot engine. That worker previously scheduled every integrity
turn at `now + 3 * spent + 20 ms`, behind boot-service/writeback work on its
single task. Its dirty path first streamed both FATs, then allocated/cleared
ownership pages, walked the directory tree, checked FAT entries again, and
performed another directory/reclamation pass even for a dirty flag alone.
There was no progress record or UI action for this path.

The supplied local trial log (`build/codex/t23-2240.txt`) includes startup
flags 0x00100208, with ScanDisk Skip set. It records the large data volume's
1,920,597-cluster census completing after 12,475 ms and a subsequent
successful, unlabelled admission record retaining the dirty indication.
Association of that record with D: is an inference. The original D: pending
card is closed later without a completion notification. The physical log
does not establish a permanent pending gate; the host model establishes
concrete scheduling/discovery costs, and the UI lacked an updated outcome.

The class audit also found a bottleneck before ownership validation:
`fat_layout_probe_step()` searched the root for a layout recovery marker
with at most three single-sector reads per worker turn. A 65,536-slot root
was still in this probe after 1,000 turns (3,000 commands, zero ownership
passes). The probe now borrows the existing census buffer, reading contiguous
directory sectors within the caller's sector budget and three-command cap.
No recovery marker is skipped. Ordinary standalone probes retain their
single-sector stack buffer. The FAT specification's directory-chain and
end-marker rules apply equally to this discovery pass.

Implementation keeps the bounded metadata proof and ordered recovery
barriers. Dirty FAT32 checks walk the directory tree and stream the FAT
copies once for ownership/free-space validation, with extra passes only
where actual recovery or bounded bitmap fallback requires them. Pending
write admission uses cooperative worker turns, still yielding to waiting
foreground users; an ordinary writable free-space census keeps its idle
maintenance pacing. Query/Skip/Start share the volume reservation with the
worker, so Skip takes effect between bounded steps. Only a completed proof
and successful durable write-session admission report Ready.

All fixed volumes receive their write requests before C:'s startup settle;
each settle pass can also advance D:. The writer services admission before
boot-service setup and writeback. Device generation loss/quarantine produces
a terminal failure; editor leases remain temporary and retry after release.
The tray queries all drive states once so a check that finished before logon
still produces a completion notice. Later polls watch active checks and
read-only inventory rows. Each drive has one replaceable notification, with
an explicit Skip or ScanDisk action; English source text has Italian catalog
translations.

Host measurements and exact verification commands are recorded in
`build/codex/fx-scandiskboot-report.md`. QEMU, image builds and hardware
qualification belong to the lead.
