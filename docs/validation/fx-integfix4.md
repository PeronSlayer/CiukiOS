# Integration ledger and tester-log fuzz corrections

Research date: 2026-11-26 (`date --iso-8601=seconds` read before writing).

The [official X.Org release index](https://xorg.freedesktop.org/archive/individual/driver/)
lists the pinned Cirrus 1.5.3, Intel 2.21.15 and Trident 1.4.0 releases.
The online source viewers were unavailable; chip names and grouping were
checked in the repository's pristine copies of those exact releases:

- [xf86-video-cirrus 1.5.3](https://www.x.org/releases/individual/driver/xf86-video-cirrus-1.5.3.tar.bz2),
  `src/cir_driver.c` (`CIRChipsets`, `CIRProbe`) and `src/cir_pcirename.h`:
  GD5434-8 and GD5480 join the GD54xx Alpine row. GD7548/7555/7556 get
  a mobile Alpine row; GD5462/5464/5464BD/5465 get a separate Laguna row,
  following upstream's explicit Alpine/Laguna split. All use the merged
  complete DDX through native ownership; host evidence does not qualify boards.
  The 2D tier is implemented, following the ledger's complete-path definition;
  field status remains a separate observation, as for the existing S3 DDX rows.
  Alpine has no hardware GL provider; Laguna's 3D engine has no merged renderer.
- [xf86-video-intel 2.21.15](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2),
  `src/i915_pciids.h`, and [Linux v6.1 `include/drm/i915_pciids.h`](https://raw.githubusercontent.com/torvalds/linux/v6.1/include/drm/i915_pciids.h)
  (also checked against the vendored v6.1.100): E7221 belongs with 915G;
  915GM, 945G and 945GM/GME use their own upstream groups. Preserve native
  intel2d 2D tiers: the whole DDX candidate still lacks production admission
  (`docs/design/intel-ddx-port.md`). Record partial GL for gen2's Mesa 7.11.2
  classic i915 and gen3's Mesa 21.3.9 Gallium i915 over Linux v6.1.100,
  with E7221 using the classic client (`i915_platform.c`, `layout`),
  as registered by the merged `intel2d/driver.c`; boot qualification is required.
  Mark 945G/GM/GME beyond the 1998–2004 baseline, following the existing
  Intel design's scope record; retain all their driver matches.
- [xf86-video-trident 1.4.0](https://www.x.org/releases/individual/driver/xf86-video-trident-1.4.0.tar.xz),
  `src/trident_driver.c` (`TRIDENTChipsets`, `TRIDENTPciChipsets`):
  9540 = CyberBlade/e4, 9910 = BladeXP, 2100 = CyberBladeXP4, 2200 = XP5.
  Add these to the existing Blade/CyberBlade row with the merged complete DDX.
  The [upstream DRI status](https://dri.freedesktop.org/wiki/Trident/) calls
  the historical driver unfinished. The recovered Mesa 6.5.3 CyberBladeXP
  client/DRM probes remain private host experiments with no runtime backend
  (`docs/design/gpu-historical-ports.md`); GL therefore remains absent.

The [Linux v6.1 nouveau BIOS implementation](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c)
prints hexadecimal version components separated by dots (five upstream;
four in the CiukiOS platform record). `192.168.7.77` fully matches the
platform record's four hexadecimal slots, so this fuzz value cannot prove
a leak for that key. Build an independent full-value matcher from each
schema pattern's escaped literals and hex/decimal slots; reject every other
slot class. Only a complete numeric/literal pattern match adds a fuzz
exception. Preserve the existing hardware-name and diagnostic-symbol cases,
and keep the same privacy fuzz for prose, unknown keys and all other keys.
Neither the production logger nor `apps/hwreport/scrub.c` needs changing.

Initial reproduction: the ledger checker reported 18 uncovered PCI IDs.
The full tester-log suite failed only collector ingest and the four-part
BIOS value (one of 90,022 fuzz lines). Ingest validates the complete ledger
before accepting evidence, so uncovered driver IDs block even the unrelated
Savage collector fixture. Regenerating a complete ledger is the ingest fix;
no collector exception is appropriate. Final command results are recorded
in `build/codex/integfix4-report.md`.
