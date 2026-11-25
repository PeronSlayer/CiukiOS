# Linux v6.12 pata_amd adaptation

Every file in `upstream/` is byte-for-byte upstream. `SHA256SUMS` also
covers the deterministic source-subset archive; this is not a repackaging
of the complete Linux kernel release. No upstream file has been patched.

The Ciuki port is `src/kernel/drivers/ata_amd.c`, with NVIDIA admission in
`ata_nv.c` and dispatch/idle transaction glue in `ata_chipset.c`.
Changes from `pata_amd.c` / `libata-pata-timings.c`:

- Replace Linux/libata/PCI services with private bounded byte-register
  plans, the existing config callbacks and channel mutex/idle/readback
  transaction; no Linux registration, SCSI, interrupt or power framework.
- Admit AMD7401/7409/7411/7441/8111 and retain the existing seven early
  NVIDIA exact IDE IDs. Do not admit CS5536, SATA or later MCP IDs.
- Check IDE class/header/I/O decode and channel enable before admission
  and again before timing writes. Upstream AMD requires no separate bridge
  identity; the existing resource binder owns BAR/IRQ validation.
- Preserve 33.333 MHz timing calculations, extended IDENTIFY minima,
  PIO0–4/MWDMA0–2/UDMA0–6 tables, peer 8-bit timing merge, clock encodings
  and mode5/6 overrides. Unsupported SWDMA/CFA modes are refused.
- Fail without a partial plan if timing minima exceed the encoding or the
  bounded plan is full, instead of silently saturating an unsafe timing.
- Runtime remains the existing UDMA transport. Boot plans compute PIO0
  and retain any slower firmware setup/data/shared-command fields so that
  a peer not yet identified is never accelerated. Explicit PIO/MWDMA plans
  are tested/programmed by the host register model, without introducing
  new device transfer negotiation into the ATA transport.
- Disable AMD channel FIFO conservatively (including 7411) rather than
  enabling it before the peer's ATA/ATAPI identity is known. Preserve
  the other channel and low nibble. Keep generic PIO fallback write-free.
- Keep the existing primary-only handling of simplex BM engines; do not
  clear simplex via unowned bus-master status writes.
- Honor 8111 Serenade subsystem UDMA5 and upstream AMD cable policies.
  NVIDIA uses per-drive cached BIOS ceilings, ignoring unreliable cable
  bits. Without an ACPI GTM service, retain the conservative UDMA2 default.
  Apply the same cable exception during post-SET IDENTIFY verification
  (`ata.c`/`ata_dma.c`), preserving every selected/support/identity check.
- Leave ATAPI DMA admission PIIX-only and preserve existing quarantine,
  power timing replay and no-panic failure semantics.
- Context-loss replay uses a separate saved-device-plan entry under the
  sleeping channel's owner and mutex. Keep normal post-publication timing
  writes refused. Restore timings before SET FEATURES; a failed replay or
  mode restore quarantines both units before releasing the sleep fence.
  This adapts the purpose of `amd_reinit_one` to Ciuki's existing power
  boundary; PCI power/BAR restoration remains a platform responsibility.

The host-only oracle includes the unmodified libata timing `.c` with tiny
test headers under `tests/host/ata_amd_linux/`. Its three exported Linux
functions are renamed `ciuki_amd_oracle_*`; the sole test wrapper is
`ata_amd_oracle`. No unprefixed Linux timing symbol is linked. These test
headers are not kernel services and are never on the production include path.
The oracle scopes `-Wmissing-field-initializers` off around the upstream
include because its final table sentinel is intentionally `{ 0xFF }`.
