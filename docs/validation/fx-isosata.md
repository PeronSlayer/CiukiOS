# fx-isosata: destination and boot identity

Research and implementation record, 2026-12-14. Host evidence and lead reruns
are recorded in `build/codex/isosata-report.md`.

Primary sources:

- [Linux v6.12 libata-core.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-core.c),
  `ata_dev_same_device`, `ata_dev_reread_id`, `ata_dev_revalidate`: IDENTIFY
  model/serial and capacity distinguish a device from its current number.
- [Linux block ABI](https://www.kernel.org/doc/html/latest/admin-guide/abi-stable.html),
  `sysfs-block`: disk sequence identifies a device incarnation, not a persistent
  disk number.
- [Linux dracut manual](https://www.kernel.org/pub/linux/utils/boot/dracut/dracut.html),
  `root=PARTUUID`: the root volume can be selected by durable media identity
  independently of enumeration order.
- Microsoft Windows 98 Resource Kit, owner's read-only extracted original,
  `wrkc02_3.htm` (Setup) and `wrkc10_1.htm` (disks/filesystems), under
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`. Setup destination selection
  and DOS drive-letter assignment are separate from physical disk identity.
  This is the Windows 9x model; NT NTVDM is unrelated.
- [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf),
  sections 3.2 and 3.3: the volume serial is at BPB offset 39 for FAT16 and
  67 for FAT32. Both loader and native resolver use the appropriate field.
- [POSIX.1-1990, section 5.1.2.2](https://www.govinfo.gov/content/pkg/GOVPUB-C13-bf1fc57a5dbcaa993cebad99aca83f64/pdf/GOVPUB-C13-bf1fc57a5dbcaa993cebad99aca83f64.pdf#page=106):
  a directory stream covers all directory entries. The old `/dev` listing
  hard-coded four ATA entries independently of lookup; it now lists all
  exposed slots before the existing COM/LPT nodes, retaining seek order.

Repository comparison: the driver and mount layer already hold 16 ATA slots,
but the public raw nodes, libdisk and Setup exposed only four. Setup selected
disk 0 even after enumeration; mount assigned C: from disk 0's first primary.
The loader already uses incoming BIOS DL for reads and writes.

Decision: expose all existing slots, preserve the exclusive transaction lease,
and verify a controller/channel/unit plus IDENTIFY/capacity identity before
destructive steps. After formatting, a fresh MBR signature plus FAT volume ID
and exact partition extent becomes the persistent boot-volume identity. The
loader conveys those values from the actual BIOS boot disk; kernel enumeration
must resolve exactly one matching volume before binding C:. Ambiguity or a
missing match is an error, never a guess at disk 0. Old loader handoffs retain
their existing disk-0 compatibility path.

An unreadable unrelated disk retains its individual scan error; it does not
hide a healthy identified system volume. Only readable, matching identities
can nominate C:. No matches or multiple matches are refused.

Loader file budget: [NASM RESB](https://www.nasm.us/doc/nasm03.html#section-3.2.2)
reserves uninitialized storage without adding initialized bytes to the image.
The VBE mode scratch moved from the fixed file into the existing reserved
real-mode segment, after `mode_list`. `mode_query` clears all 256 bytes before
firmware access; `display_panel_read` clears its complete 32-byte input/output
area. The existing 40 KiB segment bound and `loader_bss_end` remain unchanged.
The fixed 48-sector image retains at least 711 free bytes across the four
version strings in the boot-mode suite; its 512-byte minimum was not lowered.

Native SATA ATAPI remains outside this lane. It needs PACKET command support
in the native transport, DMA direction/residual handling, sense and unit
attention/media generations, TOC/session handling and the existing optical
mount/Setup CD-view binding, with transport tests and hardware evidence.

QEMU qualification detail: stock q35 exposes Intel ICH9 AHCI `8086:2922`.
[QEMU v9.2.0 ich.c](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/ide/ich.c)
sets that ID and exposes six ports. The repository's existing positive AHCI
match table is ICH6/ICH7 only (`2652`, `2653`, `27c1`, `27c5`); this directive
does not expand controller support. Therefore stock q35 is a negative
unsupported-controller check, not positive evidence for the supported SATA
lane. Positive SATA boot evidence needs supported hardware or a separately
qualified emulator/controller configuration. No generic taskfile fallback was
added for ICH9 or other unsupported AHCI controllers.

Unresolved preservation policy: `add_scanned_partition` still invokes
`fat_convert_recover` in Setup mode. A committed conversion journal can
therefore replay physical writes on an unselected fixed disk before a lease.
The resize boot path already excludes Setup; conversion recovery does not.
The ordinary non-target tests do not cover that pending-recovery state.
Recovery was preserved under the directive's prohibition on disabling or
deferring features. The lead must specify a read-only redo view for Setup or
amend its recovery policy; unconditional non-target preservation remains
unqualified until that decision and a pending-conversion regression pass.
