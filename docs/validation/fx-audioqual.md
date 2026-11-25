# fx-audioqual — audio engines of the baseline (2026-11-25)

Lane 13b (fx-audio-family-qual) of `build/codex/cxhwmatrix-report.md`. Scope:
every audio engine the 1998–2004 baseline PCs carry; what CiukiOS has; exact
ID tables against Linux v6.12; the missing engine ported in this lane.

## Sources

Linux v6.12 ID tables were read from the tag (raw files, the ymfpci table and
the maestro3 blob through the GitHub contents API):
[intel8x0.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/intel8x0.c),
[via82xx.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/via82xx.c),
[es1968.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1968.c),
[maestro3.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/maestro3.c),
[es1938.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1938.c),
[emu10k1/emu10k1.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1.c),
[cmipci.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cmipci.c),
[ymfpci/ymfpci.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ymfpci/ymfpci.c),
[trident/trident.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/trident.c),
[ali5451/ali5451.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ali5451/ali5451.c),
[ens1370.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c),
[cs46xx/cs46xx.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs46xx/cs46xx.c),
[cs4281.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs4281.c),
[au88x0/](https://github.com/torvalds/linux/tree/v6.12/sound/pci/au88x0),
[isa/sb/sb16.c](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb16.c),
[pci_ids.h](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h).
The tables used by the ledger's upstream rows are identical in the cached
Linux 6.1 tree (`build/downloads/batch2/linux-6.1.tar.xz`), compared table by
table; `hwledger.py check --upstream-root` verified all 17 upstream-only IDs.

## Engine matrix

"Same" means the CiukiOS match set equals the upstream table. Mixer is the
shared AC'97 codec policy unless stated. DOS: every engine feeds DOS VMs
through the virtual SB16 (`src/kernel/vm/dosvm_sb16.c`) and OPL3
(`dosvm_opl.c`, `audio/opl3.c`) rendered into the native mixer; no engine
uses the chip's hardware legacy SB/FM decode.

| Engine | Driver | IDs vs upstream | Playback / capture / mixer | Chip legacy SB/FM decode | Gap |
| --- | --- | --- | --- | --- | --- |
| Intel ICH0–ICH5 AC'97 | `ac97.c` | 2415/2425/2445/2485/24c5/24d5 match; upstream also 25a6 (6300ESB), 266e (ICH6), 27de (ICH7), 2698 (ESB2) as ICH4 class and 7195 (440MX, `fix_nocache`) | yes / yes / codec | n/a | ICH6+ AC'97 is D30:F2: `routed()` proves only D31:F5 on ICH0–ICH5 LPC bridges; 440MX needs write-combined DMA pages |
| SiS 7012 | `ac97.c` | same (1039:7012) | yes / yes / codec | n/a | — |
| nForce / nForce2 / nForce3 | `ac97.c` | 01b1/006a/008a/00da/00ea match; upstream also 003a (MCP04), 0059 (CK804), 026b (MCP51), same DEVICE_NFORCE class | yes / yes / codec | n/a | refused by design (f1-107 test: "outside directed generation"); lead decision |
| ALi M5455 | `ac97.c` | same (10b9:5455) | yes / yes / codec | n/a | — |
| AMD-768 / AMD-8111 | none | upstream 1022:7445/746d (DEVICE_INTEL) | — | — | `audio_pci.c` lacks AMD PIRQ router decoding (Linux `arch/x86/pci/irq.c` amd756 router) |
| VIA VT82C686 / VT8233–VT8237 | `via82xx.c` | 3058 + 3059 rev 20h/30h/40h/50h/60h; upstream matches every 3059 revision (10h pre-8233, 70h VT8251, unknown → 8233) | yes / yes / codec | cleared at 42h, restored | rev 10h/70h refused; ledger labels corrected (20h = VT8233C, 30h = VT8233) |
| ALi M5451 | `ali5451.c` | same (10b9:5451) | yes / yes / codec | refused unless ALSA's disabled value | — |
| ESS Solo-1 | none | upstream 125d:1969 | — | — | port `es1938.c` (not done in this lane) |
| ESS Maestro-1/2/2E | `maestro.c` | same (1285:0100, 125d:1968, 125d:1978) | yes / yes / codec | disabled at 40h, restored | — |
| **ESS Maestro3 / Allegro / Canyon3D-2** | **`maestro3/` (new)** | **same: 125d:1988/1989/1990/1992/1998/1999/199a/199b** | **yes / yes / codec** | **cleared by upstream at 40h, restored** | board evidence |
| Yamaha DS-1 YMF724/740/744/754 | `ymfpci.c` | same (1073:0004/000a/000c/000d/0010/0012) | yes / yes / codec | refused if enabled | — |
| C-Media CMI8338/8738 | `cmipci.c` | same (13f6:0100/0101/0111/0112, 10b9:0111) | yes / yes / native + codec | disabled | — |
| Ensoniq ES1370 | `es137x.c` | same (1274:5000) | yes / yes / AK4531 | traps disabled | — |
| ES1371 / ES1373 / CT5880 | `es137x.c` | 1274:1371/5880 match; upstream also Ectiva EV1938 1102:8938 | yes / yes / codec | traps disabled | EV1938 needs `EV_1938_CODEC_MAGIC` codec access |
| Creative SB16 / AWE (ISA) | `sb16.c` | fixed 220h/IRQ5/DMA1/DMA5 only; upstream `sb16.c` has 46 ISA PnP card IDs (CTL00xx, ESS, ...) | yes / yes (DMA5 ADC) / SB mixer | n/a (is the SB) | no ISA PnP enumeration; no EMU8000 (AWE) synth |
| SB Live! EMU10K1 / Audigy EMU10K2 | `emu10k1.c` | 1102:0002/0004 match; upstream also 0008 (Audigy 2 Value, CA0108); EMU10K2 accepted only for subsystems 1102:0051/0052/0053 rev < 4 | yes / yes / codec + DSP routing | n/a | Audigy 2/ZS (rev ≥ 4, P16V/CA0102) and Audigy 2 Value refused; adapted subset, not the whole upstream directory |
| Aureal Vortex AU8820/AU8830/AU8810 | none | upstream 12eb:0001/0002/0003 | — | — | port `au88x0/` (not done) |
| Trident 4DWave DX/NX | `trident.c` | 1023:2000/2001 match; upstream also SiS 7018 1039:7018 | yes / yes / codec | refused if active | SiS 7018 needs the SI7018 init paths of `trident_main.c` |
| Crystal CS46xx / CS4281 | `crystal/` | same (1013:6001/6003/6004/6005) | yes / yes / codec | n/a | `devices.c` owner list and credits/release classification lacked Crystal (owner list fixed here) |

## Maestro3/Allegro port

Complete, unmodified Linux v6.12 `sound/pci/maestro3.c` plus linux-firmware
20241110 ASSP images, with a private platform adapter; contract
`docs/design/fx-audioqual-maestro3.md`, inputs `third_party/linux-maestro3/`
(`PATCHES.md`: no source edits, platform substitutions listed). Registered as
backend kind 19 (`AUDIO_MAESTRO3`, private `audio_backend.h`; no public ABI
change), name `maestro3`, primary and auxiliary playback lists.

Host model (`tests/host/audio/maestro3_test.c`): an independent port/DSP-memory
model of the ES1998/ES1989 runs the upstream chip init, ASSP download, list
and instance programming, AC-link reset and PCM ops through the production
backend. It checks the eight IDs and refusals (es1968, Solo-1, modem class,
foreign vendor), the downloaded code memory against the firmware (including
upstream's LPF overwrite of minisrc words 175h–17Fh), PCI 40h/50h/58h values for
both clock variants, the ES1988 MASTER double write, BAR-bounded port access,
the 28-bit DMA mask, playback samples and the DSP timer IRQ path, copied
capture with page rebinding on reopen, suspend/resume, refusal of absent and
D3 functions before any port write, unwinding of codec, no-progress and
wild-cursor faults, and retained quarantine for an unproved stop, DSP halt or
configuration restore. Mutations (removing the configuration restore,
removing the DSP-halt readback) make the model fail.

## Verification (this worktree, 2026-11-25)

| Command | Exit | Result |
| --- | --- | --- |
| `nice -n 19 bash tests/host/audio/run.sh --maestro3` | 0 | Maestro3 model PASS; 612 checks |
| `nice -n 19 bash tests/host/audio/run.sh` | see report | full audio suite (includes Crystal and maestro3-target) |
| `python3 src/kernel/drivers/maestro3/firmware.py --check` | 0 | pinned hashes; firmware.inc current |
| `python3 scripts/hwledger.py generate` / `check` | 0 / 0 | 93 families |
| `python3 scripts/hwledger.py check --upstream-root <linux-6.1 subset>` | 0 | 17 upstream IDs verified |
| `python3 -B -m unittest tests.host.test_hwledger tests.host.test_display_driver_names` | 0 | 14 tests |
| `sha256sum -c third_party/linux-maestro3/SHA256SUMS` | 0 | 7 files |

Remaining evidence: QEMU has no Maestro3 model (boot smoke only, lead);
analogue output, amplifier GPIO and IRQ routing need a real board or tester
logs showing `[audio] backend=maestro3 controller=125d:xxxx ...`.
