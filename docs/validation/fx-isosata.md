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

Round 1 qualification detail (superseded by the Round 2 decision below):
stock q35 exposes Intel ICH9 AHCI `8086:2922`.
[QEMU v9.2.0 ich.c](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/ide/ich.c)
sets that ID and exposes six ports. The repository's existing positive AHCI
match table is ICH6/ICH7 only (`2652`, `2653`, `27c1`, `27c5`); this directive
does not expand controller support. Therefore stock q35 is a negative
unsupported-controller check, not positive evidence for the supported SATA
lane. Positive SATA boot evidence needs supported hardware or a separately
qualified emulator/controller configuration. No generic taskfile fallback was
added for ICH9 or other unsupported AHCI controllers.

Round 1 preservation finding (resolved by the Round 2 decision below):
`add_scanned_partition` still invokes
`fat_convert_recover` in Setup mode. A committed conversion journal can
therefore replay physical writes on an unselected fixed disk before a lease.
The resize boot path already excludes Setup; conversion recovery does not.
The ordinary non-target tests do not cover that pending-recovery state.
Recovery was preserved under the directive's prohibition on disabling or
deferring features. The lead must specify a read-only redo view for Setup or
amend its recovery policy; unconditional non-target preservation remains
unqualified until that decision and a pending-conversion regression pass.

## Round 2 research and implementation decision

The lead's two decisions in `docs/directives/fx-isosata.md` authorize a
read-only conversion view during Setup and generic AHCI matching. Primary
sources checked before implementation:

- [Linux v6.12 drivers/ata/ahci.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/ahci.c),
  `ahci_pci_tbl`: its final generic entry matches class `01:06:01` with mask
  `ffffff`. Device entries precede it. `ahci_intel_pcs_quirk` is conditional
  on the matched board's PCS flag; it is not a generic Intel-vendor rule.
- [Linux v6.12 libata-core.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libata-core.c),
  `ata_dev_reread_id`, `ata_dev_same_device`, `ata_dev_revalidate`: reread
  IDENTIFY and compare model, serial and capacity before retaining authority.
- [libATA guide, v6.12](https://www.kernel.org/doc/html/v6.12/driver-api/libata.html):
  FIS controllers use their own transport; SFF taskfile helpers apply to
  IDE-compatible hardware. Generic AHCI must use the native FIS driver.
- Microsoft Windows 98 Resource Kit, `wrkc02_3.htm` and `wrkc10_1.htm`,
  read from the owner's extracted original at the path above: Setup's space
  choice and filesystem conversion do not identify a physical disk by its
  drive letter. No proprietary text is redistributed.
- [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf),
  BPB and volume ID fields: identity must use the committed FAT32 BPB, not
  the converter's deliberately invalid physical locator BPB.

Repository comparison: the converter already validates every redo record
before physical replay, but mount invokes that replay before Setup has a
destination lease. The loader already reads the committed redo view. The
native kernel resolver instead reads only the physical BPB. Guarded data
writes reread IDENTIFY under the transport lock, while flushes do not.

Decision: share journal validation between replay and an indexed read-only
view, use that view for Setup and boot identity resolution, and replay the
selected disk under its lease before partition writes. Guard flushes with
the same live IDENTIFY check as writes. Add the generic class match after
the existing chip table, retain its existing quirks, and discover generic
AHCI port count from CAP/PI after resource ownership. No invented vendor
quirks or taskfile fallback are added. Stock q35 becomes positive AHCI
qualification; its six ports fit the existing six non-legacy ATA channels.

Round 2 regressions reproduce the reviewed failures on `31e4a9ab2`:

| Finding | Retained regression |
| --- | --- |
| Setup replays an unselected conversion | `test_boot_conversion.py`: mount/read the committed view, lease and write disk 14, require zero writes/flushes and an unchanged whole-disk SHA-256 on disk 12; then select disk 12 and require every replay write to hold its lease/identity guard. |
| v4 rejects a conversion locator | The same suite binds C: to slot 12 through a partially replayed journal; `bind-final` also covers FAT32 MBR publication before the final BPB write. |
| Flush uses cached identity | `ata_test.c` rejects serial/capacity/unplug changes before WRITE and FLUSH; `sata_native_test.c` swaps IDENTIFY between the last write and FLUSH and requires zero replacement flush commands. |
| Italian capacity identifies disk 0 | `setup_test.c` asserts both translated capacity messages say `disco selezionato`; only the `it-components` frame baseline changes. |
| Generic AHCI missing | `sata_controller_test.c` exercises q35/ICH9, VirtualBox, VMware and an unknown class-compatible ID, rejecting other classes; the native owner fixture discovers six ports before channel assignment and performs I/O on port 5. |

The original mount/ATA/class-match sources were compiled separately against
the new assertions in an untracked host fixture; the expected failures were
observed, including boot binding after MBR replay but before the last BPB.
That fixture also passes the current Setup/lease/boot paths. Existing libdisk,
libsetup, ATA/SATA, storage and disk-management suites pass; ABI validation
passes 5,602 target/native checks (i386 runtime unavailable under seccomp).
The full command/result table and remaining lead qualification are in
`build/codex/isosata-report.md`. Host results do not qualify an image;
LSan/H1 execution, canonical builds and guest/hardware evidence remain with
the lead.

## Round 2 inventory finding (resolved by lead decision 3)

The generic match alone does not close the directive's VMware/later-PC
coverage when a controller advertises more ports than the existing inventory
can hold. `sata_native_channels` correctly reports the discovered CAP.NP count;
`ata_bind_resources` rejects the entire controller when `slot + n` exceeds
`ATA_CHANNELS` (8, with the first two channels reserved for legacy IDE).
Consequently a 30-port HBA with only one attached disk is still refused.
The six-port q35 case fits and is covered by the host models. The VMware-ID
host model currently uses six ports; it is not evidence for a real wider HBA.

[Broadcom VMware Desktop Hypervisor KB 315435](https://knowledge.broadcom.com/external/article?legacyId=80755)
documents controllers exposing tens of SATA devices and a port-count
optimization setting. This makes the inventory limitation relevant, rather
than merely the AHCI specification's theoretical 32-port maximum.

The lead must specify either a larger inventory/public slot contract (with
the required memory analysis and ABI/SDK oracles), or a mapping of physical
AHCI ports to the existing inventory that preserves empty-port/hotplug
behavior. No port count was silently clamped, empty ports disabled, or new
taskfile fallback added. The directive's constraint against capping or
deferring features prevents choosing such a policy without a lead decision.
Full wide-port generic-AHCI acceptance remains open; the four reviewed
recovery/flush/translation fixes are independently implemented and tested.

## Round 3 research and implementation decision

Lead decision 3 supplies the inventory policy: assign present implemented
AHCI ports first, in physical port order, then other implemented ports until
the existing channels are occupied. Log every implemented port left without
a channel. The map is fixed at probe time; a later link change cannot move
an installed disk to another channel. Assigned empty ports retain their
existing hotplug path. This resolves the preceding decision request without
changing the public slot inventory.

Primary sources checked before implementation:

- [Linux v6.12 drivers/ata/ahci.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/ahci.c),
  `ahci_init_one`: port extent uses both CAP.NP and the highest PI bit;
  unimplemented ports are dummy ports. `ahci_pci_tbl` assigns `8086:2829`
  and `8086:2922` to `board_ahci_pcs_quirk`. `ahci_intel_pcs_quirk`
  reads a PCI word at PCS_6 and ORs the implemented-port map only when
  enable bits are missing, preserving other bits.
- [Linux v6.12 drivers/ata/ahci.h](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/ahci.h):
  HOST_PORTS_IMPL is `0x0c`, PORT_SCR_STAT is `0x28` within each port,
  and PCS_6 is PCI offset `0x92`.
- [Linux v6.12 drivers/ata/libahci.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/ata/libahci.c),
  `ahci_save_initial_config`: PI is the implemented-port bitmap, including
  sparse layouts. AHCI port registers start at `0x100`, stride `0x80`.

Repository comparison: Round 2 uses CAP.NP alone to size generic AHCI,
masks PI to that extent, and reserves one ATA channel per possible port.
Consequently the ATA binding rejects a 30-port HBA even with one disk.
The generic match also loses the two reviewed Intel board assignments.

Decision: retain every PI bit and validate its register extent against BAR5;
snapshot PxSSTS.DET after controller configuration and ownership, and map
DET=3 ports before empty implemented ports. Keep the physical port number
in the native transport and disk identity. Apply Linux's PCS word operation
to exactly the two newly reviewed Intel IDs, before sampling link presence;
other controller quirk paths retain their existing behavior. No generic
taskfile fallback or new panic path is introduced.

Round 3 host evidence: the register model checks the two PCS assignments,
word access, preserved bits, idempotence and exclusion of other IDs. The
native-owner model covers a 30-port VMware HBA with one, six and seven disks,
q35's six ports with I/O on physical port 5, sparse PI through port 31,
stable mapping after a link change and a diagnostic for every omitted port.
The independent ATA resource harness checks that a wider reported inventory
does not reject the whole controller. All three new regression groups were
also compiled against their respective `eaf13484e` drivers: each exits 1 with
the expected failures and no sanitizer errors; current drivers pass.

Libdisk, libsetup, ATA/SATA, storage, production conversion/mount/boot binding,
four loader suites and all 21 log-collection tests pass under ASan/UBSan
with the explicit sandbox LSan exception. The regenerated schema passes
`gen_log_schema.py --check`, and unassigned-port diagnostics survive the
production collection filter. Canonical i686 compilation and target `nm`
checks pass. No public ABI/SDK header changed; the API reference check passes.
Full commands/results and lead LSan/H1 and guest/hardware reruns are in
`build/codex/isosata-report.md`. These models do not qualify a real VMware
controller or a shipping image; that evidence remains with the lead.
