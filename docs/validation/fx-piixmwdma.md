# fx-piixmwdma: PIIX/ICH multiword DMA

Directive: [fx-piixmwdma](../directives/fx-piixmwdma.md). Rules and sources:
[peripheral-driver-coverage.md, "PIIX/ICH multiword DMA"](../design/peripheral-driver-coverage.md#piixich-multiword-dma-fx-piixmwdma)
and the speed-down section of [ata-error-handling.md](../design/ata-error-handling.md).
Host evidence from 2026-12-23 (workstation `date` checked), on branch
`wt/piixmwdma` based on `8ba98dc1a`, with the uncommitted lane diff. The
exact commands, exit codes and logs are in `build/codex/piixmwdma-report.md`.
QEMU and hardware runs are outside the directive.

## Finding

On QEMU pc-i440fx, PIIX3 (8086:7010) ran PIO: `[ata0] unit=0 kind=ata
mode=pio4 reason=piix3_no_udma`, and Setup copied at about 0.2 MB/s. Linux
v6.12 `ata_piix.c` gives PIIX3 `piix_pata_mwdma` (MWDMA1-2, no UDMA), and
the drive (QEMU `ide_identify`) reports MWDMA0-2 in word 63.

## Host evidence

The new cases are in `tests/host/ata_piix_mwdma_test.inc` (run by
`ata_test piix`). The register oracle is a transcription of Linux
`piix_set_timings` and of the MWDMA branch of `do_pata_set_dmamode`. It runs
on 16-bit configuration words, independently of the byte plans of
`ata_piix.c`.

| Case | Result |
| --- | --- |
| Detection, all 21 PATA PCI IDs of `piix_pci_tbl` x 2 channels | PASS: MWDMA mask 06h (`ATA_MWDMA12_ONLY`), 04h on 27DFh/269Eh (`ATA_MWDMA2_ONLY`); PIIX3 has no UDMA; channel disabled and the 450NX erratum (rev 0, or rev < 5 with bit 14) clear MWDMA too; non-Intel families and unknown IDs have none |
| Planner, 1240 cases: PIIX3, PIIX4, ICH0, ICH2, ICH7 x channel x unit x 4 drive kinds x 5 word-63 values x 8 word-65 values | PASS: the mode follows word 63, the port mask and the word-65 rule; after `ata_chipset_program` the PCI register file equals the Linux model byte for byte (IDETIM, SIDETIM, UDMACTL; TIME/IE/PPE/DTE, with DTE in 832 cases); PIIX3 never writes UDMACTL; UDMA wins on every port that has it; word 49 bit 8 clear refuses both |
| PIIX3 with QEMU's disk (words 49/53/63/64/65-68/88 as `ide_identify`) | PASS: `[ata0] dma mode=mwdma2 unit=0 bm=c000`, chipset `mode=mwdma reason=negotiated`, SET FEATURES 03h/22h, IDENTIFY word 63 reports MWDMA2 selected, 8 bus-master writes/reads of 1-64 sectors, power-command replay resends 22h |
| PIIX4 secondary slave, MWDMA-only drive (no word 88) | PASS: MWDMA2, slave nibble of SIDETIM, UDMACTL bit 3 cleared (0Fh to 07h), `[ata1] dma mode=mwdma2 unit=1 bm=c008`, DMA read/write |
| Word 65 = 150 ns on PIIX3 and ICH2 | PASS: MWDMA1 (PIO3 timing), SET FEATURES 21h, IDETIM ISP/RTC 2/1 |
| Word 65 = 181 ns | PASS: PIO4, `reason=identify_no_dma` (MWDMA0 is outside every PIIX mask) |
| SET FEATURES 22h refused (ABRT), PIO2 drive | PASS: PIO without quarantine (`set_features_refused`); the MWDMA host timing with DTE stays, so PIO data cycles keep compatible timing; PIO read works |
| QEMU CD-ROM (word 65 = 180 ns) on PIIX3; the same drive on ICH2-M | PASS: MWDMA1 with PIO3, IDENTIFY PACKET verification, READ(10) by bus master, registers equal to the Linux model; ICH2-M uses UDMA2 |
| Speed-down on PIIX3 MWDMA2 (interface CRC errors) | PASS: 4 errors give MWDMA1 (SET FEATURES 21h, IDETIM reprogrammed); 4 more give `ATA_DNXFER_40C`, unchanged; the 7th after that gives PIO (masks cleared, PIO4 timing equal to Linux `piix_set_timings`); data intact |
| UDMA unit whose drive also reports MWDMA0-2 (`ataerr` speed-down) | PASS: UDMA5, UDMA4, UDMA2, then PIO; never MWDMA, as `ata_down_xfermask_limit` |
| EH units (`ata_eh_unit_test`, 147 checks) | PASS: `ATA_DNXFER_DMA` on MWDMA 06h gives 02h and then refuses; 40C gives -1; FORCE_PIO and FORCE_PIO0; a UDMA unit never touches MWDMA; the MWDMA chain through `ata_eh_speed_down`; `ata_eh_verify_xfer` with MWDMA only |
| Donor oracle (`tests/host/ata_piix_sources_test.py`, 55 checks over 4 pinned files) | PASS: port masks per PCI ID against the test table; ISP/RTC table; control bits, masks 0xccf0/0xff0f/0x4000 as the byte masks used; UDMACTL; `needed_pio[]`; PIO/MWDMA cycles; the word-65 rule; ISP+RTC clocks x 30 ns equal the PIO2-4 cycles; the `ata_id_xfermask`, `ata_down_xfermask_limit` and `ata_verify_xfer` lines |

All ATA families, the default run (`ata/blkpart host tests: PASS`), `pccard`,
the SATA suite, the native layout gate, `gen_log_schema.py --check`,
`test_testerlogs.py`, `test_hwreport.py`, `test_selftest.py`,
`test_acceptance.py`, `test_area_selftest.py` and `devices_test` pass. Every touched kernel unit
compiles with the `scripts/build_kernel.py` CFLAGS (`-Wframe-larger-than=4096`).

Mutants (each one restored afterwards) are all detected:

- MWDMA1 on PIO4 timing;
- MWDMA1 enabled on ICH7;
- the word-65 rule weakened;
- DTE never set;
- set_dmamode with the MWDMA PIO as the device PIO;
- the MWDMA branch of `ata_eh_down_xfermask_limit` removed;
- `ata_eh_verify_xfer` ignoring MWDMA.

## Records

The selected mode and reason appear in the existing records:

- `[ataN] dma mode=mwdmaN`
- chipset `mode=mwdma reason=negotiated`
- packet `mode=mwdmaN`
- EH `mode=mwdmaN was=mwdmaN`
- optical bind `mode=mwdmaN`
- self-test detail `udma=-1 mwdma=N`, with figures `disk0_mwdma=N`
- Device Manager `MWDMAn`

`apps/hwreport/log_schema.inc` was regenerated. Before this change the base
tree passed `--check`.

## Round 2 (review rv-piixmwdma)

Host evidence from 2026-12-23 23:30 to 2026-12-24 00:06 CET (`date` checked) on
`wt/piixmwdma` at `f02e63703` with the uncommitted round-2 diff. Rules and
the class audit: [peripheral-driver-coverage.md, "Device
quirks"](../design/peripheral-driver-coverage.md#device-quirks-fx-piixmwdma-round-2).

| Case | Result |
| --- | --- |
| `lib/glob.c` semantics, 43 vectors: the `[02]`, `[34]`, `[HJN]`, `[5-9]` and `[!a]` classes, `*` (trailing, backtracking, `*aaaaa`), `?`, `\` escapes, a malformed `[`, the whole string | PASS: `ata_glob_match` gives the expected result and agrees with POSIX `fnmatch(pat, str, 0)` on every vector; the oracle's Python transcription of `glob_match` agrees as well |
| The table through IDENTIFY words 27-46/23-26, 38 cases | PASS: exact rows (WDC AC22100H), firmware rows (WDC AC32100H `24.09P07` matches, `24.09P08` does not), pattern rows (CRD-8480B/8482B yes, 8481B no; HITACHI CDR-8335/8435 yes, 8535 no; VRFDFC22048UCHC-TE*), `CRD-84` matches only itself, Linux's kept leading space of " 2GB ATA Flash Disk", the IVB rows by firmware; QEMU HARDDISK/DVD-ROM have no quirk |
| Planner, every family (PIIX/ICH, VIA, SiS, ALi, NVIDIA, AMD), UDMA5 + MWDMA2 drive | PASS: WDC AC22100H refused with `reason=nodma_quirk` and no register write; WDC AC22000H negotiated |
| WDC AC22100H (MWDMA0-2) on PIIX4 8086:7111 and on PIIX3 8086:7010 | PASS: PIO4 (SET FEATURES 0Ch), `[ata0] unit=0 kind=ata mode=pio4 reason=nodma_quirk`, chipset `mode=pio reason=nodma_quirk`, no `dma mode=` record, EH masks empty, PIO reads/writes, no bus-master start; the same drive named WDC AC22000H runs MWDMA2 (22h) |
| WDC AC32100H firmware 24.09P07 on ICH2 (UDMA5 drive) | PASS: PIO, `nodma_quirk`; firmware 24.09P08 runs UDMA5 (45h) |
| Firmware-restore path (no chipset plan), firmware UDMA5 selected | PASS: WDC AC22100H stays PIO with `reason=nodma_quirk`; WDC AC22000H restores UDMA |
| ATAPI on PIIX3: CRD-8400B; SAMSUNG CD-ROM SN-124 firmware N001 and N002 | PASS: CRD-8400B and SN-124/N001 keep PIO3 (`kind=atapi type=5 packet_bytes=12 mode=pio3 reason=nodma_quirk`), READ(10) by PIO; SN-124/N002 runs MWDMA2 |
| `ATA_QUIRK_IVB`: QUANTUM FIREBALLlct10 05 / A03.0900, word 93 = 2000h, on ICH2 | PASS: UDMA5 with `cable80=1` (verification passes too); firmware A03.0901, a host 40-conductor report, or word 93 = 4000h give UDMA2 with `cable80=0` |
| Speed-down records of an MWDMA unit | PASS: `eh unit=0 mode=mwdma1 was=mwdma2 reason=speed_down`, then `mode=pio was=mwdma1` |
| PIIX3 with word 49 bit 8 clear | PASS: `identify_no_dma` (other ports keep `identify_no_udma`) |
| Device Manager (`devices_test`) | PASS: `MWDMA2; PIIX/ICH rev 02; PCI native`; `PIO; PIIX/ICH rev 02: nodma_quirk` for the unit's own NODMA quirk, even when the channel's last reason is another one |
| Self-test (`selftest_checks_test`) | PASS: `disk0_udma=5 disk0_mwdma=-1`, then `disk0_udma=-1 disk0_mwdma=2` and detail `udma=-1 mwdma=2 nodma_quirk=0`; a NODMA disk and CD-ROM report `nodma_quirk=1` |
| Donor oracle (`ata_piix_sources_test.py`, 61 checks over 5 pinned files) | PASS: the 32 ported rows equal the pinned v6.12 `__ata_dev_quirks` rows with `ATA_QUIRK_NODMA`/`ATA_QUIRK_IVB` (lines 3949-3978, 4064, 4066), in order; the 36 unported rows between the two groups cannot shadow a ported one; the cited line numbers; `ata_dev_quirks`' first-match loop and `ata_id_c_string`; the bit numbers; the NODMA clause of `ata_dev_xfermask`; `ata_is_40wire` and `ata_drive_40wire(_relaxed)`; the planner's order; `libata-pata-timings.c` read from the `linux-pata-amd` pin, the `linux-sata` duplicate gone |

The ATA families (`tests/host/ata_chipset_run.sh`), `pccard`, the SATA suite
(30 pins again), `devices_test`, `test_selftest.py`, `test_hwreport.py`,
`test_testerlogs.py`, `test_acceptance.py`, `test_area_selftest.py`,
`test_credits.py`, the layout gate (`unclassified=0; stale=0`) and
`gen_log_schema.py --check` pass. Every touched kernel unit compiles with the
`scripts/build_kernel.py` CFLAGS; `scrub.c` and `shell.c` compile with
`ciuki-cc`.

Mutants, each restored afterwards, are all detected: no NODMA refusal in the
planner; the firmware-restore path ignoring NODMA; the glob class inversion
flipped; the firmware revision ignored; IVB not relaxed in `ata_is_40wire`;
the verification ignoring IVB; a trailing `*` that needs one character;
PIIX3 back to `identify_no_udma`; an EH `was=` class wrong; a C table row
changed and a row dropped (the oracle); Device Manager without the quirk
(`devices_test`); the self-test field stuck at 0 (`selftest_checks_test`).

`apps/hwreport/log_schema.inc` was regenerated. The readable listing now
has `was= mwdma{dec} | udma{dec}` (it had a `{text}` slot), the EH templates
`mode=mwdma{dec} was=mwdma{dec}`, `mode=pio was=mwdma{dec}` and the two UDMA
ones as before, and the self-test key `nodma_quirk=`.

## Not established

- QEMU evidence, the expected records being MWDMA2 for the disk and MWDMA1
  for the CD-ROM.
- Physical PIIX3/PIIX4 qualification, and any physical drive from the
  quirk table.
- SWDMA, MWDMA0, MWDMA on other PATA families, and SATA; the quirks on the
  PATA ports of SATA controllers and on native SATA.
