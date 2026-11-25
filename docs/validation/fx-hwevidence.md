# fx-hwevidence: hardware support ledger and tester evidence

Directive `docs/directives/fx-hwevidence.md` (lane 1 of the fx-cxhwmatrix
plan), implemented 2026-11-25 in `wt/hwevidence`. Contract:
`docs/design/hardware-baseline.md`, section "Hardware evidence". Host evidence
only: no QEMU, no image build, no hardware run. No ABI or public SDK header
changed (no syscall or message number allocated).

## What exists now

| Piece | Files | State |
| --- | --- | --- |
| Ledger, schema | `config/hardware-support.json`, `config/hardware-support.schema.json` | 81 families, 630 ID entries, no evidence (nothing was observed by this lane, so nothing is recorded) |
| Generator / checker / ingest / record / report | `scripts/hwledger.py` | `generate [--check]`, `check [--upstream-root]`, `ingest`, `record`, `report [--format md\|json] [--all]` |
| Bundle manifest | `apps/hwreport/hwmanifest.[ch]`; `report.[ch]` (`hr_build_parse`, `hr_source.monitor`); `native.[ch]` (EDID summary query) | `HARDWARE/HWMANIFEST.JSON`, schema `ciukios-hwmanifest/1` |
| Bundle hookup | `build/codex/hwevidence-testerlogs-hook.patch` (not applied: fx-testerlogs is unmerged) | adds the manifest as a third `hr_bundle_extra` and `hwmanifest.c` to the hwreport sources |
| Host tests | `tests/host/test_hwledger.py`, `tests/host/hwmanifest_test.c` | 10 tests |

## Families and where each ID comes from

Every GPU row of the matrix has its own family (S3 Savage, ViRGE/Trio3D,
Trio64; Mach64 2D-only, early Rage, Rage Pro; Rage 128; Radeon R100, R200,
R300, R4xx; RIVA 128; NV04/05, NV1x/2x, NV3x/4x, PCX-bridged; Banshee,
Voodoo3, VSA-100; G200, G400/G450/G550; i740, i810/i815, gen2, i915G; SiS 300,
315; UniChrome; Cirrus GD54xx; Trident Blade; VMware SVGA II; NeoMagic; HiQV;
VESA fallback: 34 display families), and so has every device class: 17 audio families (including
the AC'97 codec table, SB16, both Crystal controllers), 11 network, 10
ATA/ATAPI, 5 USB, PS/2 and serial input, APM and ACPI.

- **From the driver's own match site** (the generator reads it; a change in
  the driver breaks `generate --check` until the ledger follows):
  `display_match` tables of the 22 display drivers, `savage_ids.h`
  (`SAVAGE_DEVICE`), `RADEON_CHIPS` (split by its R100/R200/R300/R4XX
  groups), `nv2d/matches.h` (split by device ranges), and the `*_match` /
  `*_detect` functions of the audio, network and ATA drivers. Match functions
  are read vendor-aware: each device literal belongs to the vendor literal
  before it, so one function that tests several vendors (`ac97.c
  supported()`, `cmipci_match`, `ata_addin_match` + `pdc_new_id`) is split
  correctly.
- **Hand-listed with labels and revision ranges**, each still verified against
  the driver's match site: Mach64 (split by the upstream DDX's own rule,
  `xf86-video-mach64 6.9.7 atiscreen.c:401-407`: direct rendering starts at
  the 3D Rage Pro; IDs named by its `PCI_CHIP_MACH64xx` defines), Matrox 0525
  (G400 below 80h, G450 from 80h: `xf86-video-mga-1.4.13 src/mga_driver.c:1616`
  `is_Gx50 = ... ChipRev >= 0x80`), VIA 3059 (only revisions 20/30/40/50/60,
  `via82xx_match`), HighPoint 0004 (HPT366/368, 370, 370A, 372N by revision,
  refused above 06h: `ata_addin.c:61,111-113`), 3dfx (names from
  `xf86-video-tdfx-1.5.0 tdfx.h:78-82`).
- **From Linux 6.1 tables** for families with no CiukiOS driver yet:
  `r8169_main.c rtl8169_pci_tbl`, `sis900.c sis900_pci_tbl`, `forcedeth.c
  pci_tbl`, `cs46xx.c snd_cs46xx_ids`, `cs4281.c snd_cs4281_ids`,
  `pata_amd.c amd[]`, read from `build/downloads/batch2/linux-6.1.tar.xz`
  (SHA-256 `2ca1f17051a430f6fed1196e4952717507171acfd97d96577212502703b25deb`,
  the lead's `SHA256SUMS`). The matrix names v6.12; the IDs of these
  1998-2004 parts are the same table rows. Parts after 2004 (PCIe
  RTL8168/8136/8125, MCP51+ Ethernet and IDE) are left out and named in the
  family notes. `check --upstream-root` verified all 30 IDs.

## Primary sources and the resulting decisions

- Microsoft, [Identifiers for PCI Devices](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices)
  (fetched 2026-11-25; page metadata ms.date 2024-05-02, updated 2025-07-18):
  hardware IDs "in order of increasing generality",
  `PCI\VEN_v(4)&DEV_d(4)&SUBSYS_s(4)n(4)&REV_r(2)`, then without REV, then
  `VEN&DEV&REV`, `VEN&DEV`, `VEN&DEV&CC`. Decision: the ledger matches in the
  same order and records an observation's full IDs; an entry the observation
  cannot decide is never replaced by a less specific one.
- PCI Local Bus Specification 3.0, sections 6.2.1 (vendor, device, revision,
  class code) and 6.2.4 (subsystem vendor ID 2Ch, subsystem ID 2Eh): the
  manifest exports exactly those fields from the existing device record
  (`ciuki_device_record`); no new ABI was needed.
- VESA E-EDID 1.3/1.4 base block; Linux 6.1 `include/drm/drm_edid.h` `struct
  edid` (read from the same archive): bytes 08h-0Bh manufacturer and product,
  0Ch-0Fh serial number, 10h-11h week/year. Decision: the manifest keeps the
  manufacturer, product code, monitor name, year, ranges and native mode;
  never the serial, the raw block or the week (week+year+product narrows to
  one unit).
- DMTF SMBIOS 2.5 type 0/1 strings: vendor, product, BIOS vendor/version/date
  only (call 76 never collects serials or the UUID, `docs/design/hardware-report.md`).
- Intel SDM CPUID leaf 01h: signature (EAX) and feature words (EDX/ECX); the
  processor serial leaf 3 is never read.
- Windows 98 Resource Kit (local copy, read-only): chapter 27
  `wrkc27_2.htm` table 27.1 (Windows Report Tool gathers a Microsoft System
  Information snapshot that MSInfo views for a remote system), appendix I
  `wrkappi_3.htm` and chapter 2 `wrkc02_3.htm` (the Hardware Compatibility
  List of hardware that works), chapter 31 `wrkc31_5.htm` (a hardware ID per
  enumerated device). Decision: the ledger is the HCL, built only from such
  reports and lab records; a detected ID is not a compatible one.
- `docs/design/area-selftest.md` section 5: the `CHECK PASS|FAIL <id>` grammar
  of `AREAREPORT.TXT`, which the ingest maps to functions (display 2D/OpenGL,
  audio playback/capture, network, ATA, USB, optical, power).
- fx-testerlogs (`wt/testerlogs`, unmerged, read in place): the bundle
  writer takes caller texts as `hr_bundle_extra` and filters them again with
  `scrub.c`. Checked in a scratch build of that `scrub.c` with known names:
  the manifest (and a hostile copy with an address, e-mail, URL and user path
  in its strings) stays valid JSON after the filter; the fixture manifest is
  unchanged by it.

## Decisions taken in this lane (for review)

1. **Status only from the field.** `works/partial/fails/untested` uses
   hardware and tester evidence only; host and QEMU evidence is listed as lab
   evidence and never sets a status. A bound driver with nothing exercised is
   `untested`. `works` needs every function whose tier is implemented,
   partial or fallback to be observed working.
2. **Bindings are evidence of binding, not of function.** Every resolved
   device yields a `binding` entry (`bound`, `detected` with no driver,
   `fails` when quarantined or absent); only self-test PASS/FAIL lines yield
   function results.
3. **Attribution only when unique.** A self-test check is attributed to a
   device only when exactly one candidate exists (the active display by its
   PCI ID; the single ready sound, network, IDE, USB-host or optical device;
   the power provider). Otherwise it is printed as unattributed and recorded
   nowhere. With two USB host controllers (common) the USB checks are
   therefore not attributed; a per-controller self-test result would fix it.
4. **Unknown stays unknown.** A PCI/USB device that matches no entry, or whose
   revision is outside every listed range (VIA 3059 rev 10h, HighPoint 0004
   rev 07h), goes to `unknown_devices` with the report ids, never to a family.
5. **Privacy at both ends.** The device writes no serials, addresses or file
   names; the host drops any value that looks like an IP/MAC address, e-mail,
   URL or user path before it reaches the ledger, and `check` refuses a
   ledger containing one.
6. **Tiers** follow the matrix and the lead decisions of 2026-11-25.
   `not-applicable` only where the lead decided it (Cirrus GD54xx, Mach64
   GX/CX/CT/ET/VT/VT3/VT4); Trio64, NeoMagic and HiQV 3D are `undecided`.
   A CiukiOS 3D path that is not the mandated complete upstream stack is
   `partial` with that stated in its basis (Intel gen2, VMware SVGA3D).

## Verification (host, 2026-11-25, `nice -n 19`, one at a time)

| Command | Exit | Result |
| --- | --- | --- |
| `python3 -B tests/host/test_hwledger.py` | 0 | 10 tests OK, including `hwmanifest_test.c` under ASan/UBSan |
| `python3 scripts/hwledger.py check` | 0 | 81 families, schema, sources, overlaps, evidence and privacy rules |
| `python3 scripts/hwledger.py generate --check` | 0 | families current |
| `python3 scripts/hwledger.py check --upstream-root <scratch extract of linux-6.1.tar.xz>` | 0 | 30 upstream-only IDs verified in 6 tables |
| `jsonschema` 4.26 `Draft202012Validator` on schema and ledger | 0 | valid |
| `python3 -B tests/host/test_hwreport.py` | 1 | 3/4 OK; `test_smbios_identity` fails at `src/kernel/include/ciuki/task.h:345` through `thinkpad_ec.c` (untouched; same failure reported by fx-testerlogs); the BUILD.TXT cases of the refactored parser all pass |
| `python3 -B scripts/l10n.py check --domain hwreport`; `tests/host/l10n/test_gaps.py` | 0; 0 | catalogs complete (no new strings); 13 OK |
| `python3 -B scripts/native_layout_inventory.py --check-classes --summary`; `tests/host/test_native_layout_inventory.py` | 0; 0 | unclassified=0 stale=0; 11 OK |
| `ciuki-cc -O2 -Wall -Wextra -Werror -Wframe-larger-than=4096 ...` on `apps/hwreport/{hwmanifest,report,native,main,archive,textlink}.c` | 0 each | i686 |
| Same flags on a scratch merge of fx-testerlogs + this lane + the hook patch (`collect, collect_ui, bundle, native, report, hwmanifest, main`) | 0 each | the patch compiles |

## Evidence each piece still needs

| Piece | Host | QEMU | Real board | Tester logs |
| --- | --- | --- | --- | --- |
| Manifest from a live inventory (monitor query, real PCI records) | done (fixture) | one boot: collect logs, ingest the ZIP | T23 and E500 bundles | first beta reports |
| Ledger statuses | rules done | QEMU evidence via `record --tier qemu` with image SHA-256 | `ingest --board` | `ingest` |
| Upstream-only families | IDs verified | n/a | n/a (no driver) | detected IDs only |

## Remaining

- The hook patch is applied at the fx-testerlogs merge; the Setup CD rescue
  collection (`apps/setup/rescue.c`) runs in Setup's process without
  `hr_native`, so rescue bundles carry no manifest yet (ingest falls back to
  `CIUKIREP.TXT` when present).
- The inventory does not report AC'97 codec IDs, serial mice or per-USB-
  controller self-test results, so those families cannot receive field
  evidence yet.
- No evidence was seeded: the lab records in `docs/validation/` predate the
  current image and carry no boot-log SHA-256; the lead records new runs with
  `ingest --board` or `record`.
