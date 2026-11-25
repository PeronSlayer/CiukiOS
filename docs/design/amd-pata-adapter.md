# AMD 74xx / nForce PATA adapter

fx-ataamd, 2026-11-25. This extends the private boot-time ATA controller
seam; it does not introduce a Linux driver framework or a userspace ABI.

## Sources and decisions before implementation

The exact Linux v6.12 sources are pinned under `third_party/linux-pata-amd/`:

- [pata_amd.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/pata_amd.c):
  exact PCI IDs, channel enable bits, FIFO, Serenade, cable policy and
  `timing_setup` register layout/clock encoding.
- [libata-pata-timings.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-pata-timings.c):
  ATA timing minima, IDENTIFY extended cycle minima, quantization, PIO and
  peer merging, and active/recovery correction.
- [pci_ids.h](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h):
  numeric PCI and subsystem IDs. Files were retrieved directly from that
  repository/tag through the GitHub connector.

The existing NVIDIA implementation only writes the UDMA byte. The new
shared AMD/NVIDIA timing planner also computes PIO0–4 and MWDMA0–2, including
extended IDENTIFY timing and shared command timing. Boot DMA admission stays
within the existing UDMA0–6 seam: this directive does not change the transport
to negotiate MWDMA or select faster PIO modes. Generic PIO fallback retains
firmware timing and makes no chipset writes. The boot UDMA plan uses PIO0
and preserves slower existing command, setup and data timing, since the peer
may not have been identified yet. No assumption about a fast peer is needed.

AMD matches only `1022:7401,7409,7411,7441,7469`. These are exact IDE
function matches; `pata_amd` does not require a separate ISA/host bridge
match (unlike VIA/SiS), so no bridge ID is invented here. Require IDE class,
type-0 header, I/O decode, valid channel and enabled channel before admission;
the existing resource binder validates native/legacy BARs and routing.
CS5536 and SATA functions are outside the AMD74xx scope and stay generic PIO.
NVIDIA keeps its existing seven early exact IDE IDs; later MCP devices in
upstream are outside the baseline extension and are not newly admitted.

AMD7401 is UDMA2, 7409 UDMA4, 7411/7441 UDMA5, and 8111 UDMA6 except
subsystem `1022:36c0` (Serenade), which is UDMA5. The 7409 revision distinction
affects unsupported SWDMA, not these modes. AMD7401 assumes 40 wires;
7409/7411/7441 use upstream unknown-host cable policy (drive word 93 limits
UDMA above 2); 8111 uses config byte 0x42 channel masks 0x03/0x0c as well.
NVIDIA ignores unreliable cable reports and uses each drive's saved BIOS
UDMA byte, with the existing conservative UDMA2 default when ACPI GTM is
unavailable. A drive's BIOS ceiling must not leak to its peer.
Post-SET IDENTIFY verification uses that same NVIDIA cable policy while
still checking a single selected supported mode, DMA/word88 validity, no
simultaneously selected MWDMA, and unchanged device identity.

Detection and planning are read-only. Timing/FIFO writes occur only through
the existing mutex-owned idle transaction with byte readback and both bus
masters idle. AMD FIFO is disabled conservatively on the whole channel,
including the broken AMD7411 FIFO and any not-yet-identified ATAPI peer;
the other channel's bits and low nibble remain intact. Early AMD simplex
handling remains the existing primary-only fallback; no unowned BM-status
write is added. ATAPI DMA remains PIIX-only. Issued-command or timing-write
failures retain existing quarantine semantics; no panic path is added.

## Evidence

Host tests compare every supported clock/mode against the unmodified pinned
Linux timing computation and replay PCI byte-register transactions, masks,
peer preservation, cable/BIOS limits, exact-match refusals, disabled channels,
Serenade, FIFO and write/readback failures. The lead runs leak detection and
any i386 H1 gates outside the sandbox. Real AMD/nForce boards must still
confirm cable wiring, clock assumptions, native IRQ routing, DMA data/error
handling, flush and resume; host evidence is not physical qualification.

## Context-loss timing replay (round 2)

Linux v6.12 `pata_amd.c:amd_reinit_one` resumes the PCI device, clears AMD
FIFO state and lets libata re-establish transfer modes. Ciuki uses its
existing saved byte-register plans and sleep fence for the equivalent
timing replay. The boot programmer must continue refusing writes after
`modes_published`; a separate restore entry accepts only an identified
device's saved plan while the channel is sleeping and its sleep owner
holds the channel mutex. All normal admission, idle-engine and byte
readback checks still apply. No arbitrary post-publication timing plan is
accepted, and publication is never temporarily cleared.

Replay timings before restoring SET FEATURES, multiple-sector and standby
settings. A failed timing replay or transfer-mode restore after context
loss makes the channel uncertain: quarantine the whole channel before
releasing the sleep fence, disable DMA on both units, and issue no commands
to a sibling after that failure. A sleep cycle without context loss does
not write timing registers. Physical PCI power/BAR restoration remains
the platform's responsibility; this seam does not claim a full PCI power
management framework. The original UDMA transport boundary above remains;
the directive's PIO/MWDMA requirement is implemented by the upstream timing
planner, without introducing a new common ATA transport contract.
