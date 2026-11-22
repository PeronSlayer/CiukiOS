# F1-24 framebuffer write combining

Implementation of `docs/directives/f1-24-framebuffer-write-combining.md`.
QEMU and physical qualification belong to the lead.

## Research and decision (2026-10-12)

Intel [SDM Vol. 3A, 253668-084US](https://cdrdv2-public.intel.com/825758/253668-sdm-vol-3a.pdf),
§12.11.1–4 defines capability checks, physical-address masks and aligned
power-of-two ranges; §12.11.7.2–8 gives the cache/TLB update procedure.
§12.5.2.2, Table 12-7, and §12.12 describe PAT/MTRR composition: WC with
page WB gives WC, while page UC overrides WC. §12.3.1 and §9.2.5 cover
draining buffered writes with locked instructions. The implementation uses
MTRR WC and PAT index zero (verified WB), without changing PAT. The
pre-PAT path clears PCD/PWT. Missing extended CPUID uses the MTRR-specific
36-bit fallback in §12.11.2.3.

QEMU [v10.1.0 MSR helpers](https://github.com/qemu/qemu/blob/v10.1.0/target/i386/tcg/system/misc_helper.c)
implement the eight variable pairs, DEF_TYPE and MTRRCAP, including WC.
Its [CPUID implementation](https://github.com/qemu/qemu/blob/v10.1.0/target/i386/cpu.c)
exposes `TCGTCGTCGTCG` in leaf 40000000h. This supports attempting the
same sequence when MTRR/MSR are advertised, with MSR readback checked.
[TCG documentation](https://www.qemu.org/docs/master/devel/multi-thread-tcg.html#memory-control-and-maintenance)
says cache behaviour is not modeled; a successful emulated update cannot
establish a physical speed improvement.

Repository inspection found two independent UC aliases: the early console
and `fbdev_init` both called `vmm_map_mmio(..., true)`. The RAM direct map
already excludes the LFB. Both callers will use `vmm_map_framebuffer`, which
configures WC before creating the first alias and retains its decision for
the two initial boot aliases. Generic MMIO mappings keep their existing
attributes. No framebuffer PTE exists during the MTRR update.

## Range and fallback policy

Use only invalid variable pairs; leave valid BIOS pairs and fixed MSRs intact.
First try the smallest power of two covering the frame at its physical base.
If alignment or overlap prevents that, try two adjacent aligned ranges, with
the final range rounded up. Refuse a request needing more than two pairs.
Check the complete rounded extent against every active BIOS range and E820
RAM/ACPI/NVS entry. Malformed active BIOS masks cause refusal.

Never round below the LFB base. The entire extent must fit within VBE's
reported video memory from that base; if unavailable, permit only the
page-rounded frame. Reject bases below 1 MiB, non-page-aligned bases,
overflow, unsupported WC, disabled fixed/variable MTRRs, unavailable pairs,
non-WB PAT entry zero or non-UC PAT entry three. The legacy VGA aperture
retains UC PTEs, including those used by DOS display grants. No shutdown
restoration is added. This procedure is for the existing UP kernel only;
starting additional CPUs would require the SDM rendezvous protocol.

## Measurement

Successful full-screen copies to the live framebuffer are timed with serialized
TSC reads, using the existing PIT calibration. Drain WC writes before the final
timestamp and before releasing console/presenter ownership. Verbose (`L`)
boot emits the first timed copy and then at most one record per second, with
sample count, cumulative/last/maximum microseconds and TSC kHz. Partial,
failed, fill and fixture copies are excluded. Copy time includes preemption;
mutex wait, composition and serial output are outside the measured interval.
Without calibrated TSC, no microsecond result is claimed.
Intel [SDM instruction reference, RDTSC](https://cdrdv2-public.intel.com/868137/325462-089-sdm-vol-1-2abcd-3abcd-4.pdf)
requires ordering against both earlier and later instructions. Surround each
read with CPUID for the P6 baseline; the reported interval includes boundary
serialization overhead. Older hardware can change TSC rate with power state:
the existing boot calibration is a comparison aid, not an invariant clock.

## F1-23 merge: runtime modes (2026-10-12)

The [Linux MTRR documentation](https://docs.kernel.org/arch/x86/mtrr.html)
explains that the framebuffer physical base can move and the range must use
that reported address. The Intel update/combination rules cited above apply
also after a mode switch. Inspection found that F1-23 revokes both console
and presenter aliases before firmware, but its replacement mapped UC pages;
F1-24 initially configured only the immutable boot extent.

Keep the initial boot decision shared between the console/presenter aliases.
After firmware confirms a mode (including rollback/watchdog restore), use a
separate framebuffer replacement API: revoke the reusable window, re-evaluate
WC for the confirmed base and pitch*height, then publish matching pages to both
console and presenter. Reprogram the one/two OS-owned variable pairs on each
runtime remap rather than growing the boot range or accumulating pairs. Verify
the owned MSR values still match before reclaiming them; firmware changes
cause UC fallback without overwriting that pair. Restore original invalid pair
contents when retiring a slot. Never overwrite a valid BIOS pair. Recheck CPU,
PAT, E820 and aperture bounds through the existing planner. Use the bootinfo-v2
video memory extent when present, falling back to the original VBE controller
or the page-rounded frame. Unsupported, unaligned or unsafe extents retain UC.
Generic MMIO replacement remains UC. Drain writes before revoking mappings.
No LFB alias exists during the UP MTRR update; firmware has returned and
registry ownership is claimed before remapping. Physical qualification is pending.

## fx-dosvesa amendment: several pairs for an odd VBE aperture (2026-11-17)

Trial evidence (Duke Nukem 3D in VESA 800x600, S3 SuperSavage/IX):
`[display] mtrr wc base=e8000000 size=15532032 result=unsafe-range ranges=0`.
The full-screen DOS window maps the BIOS VRAM extent, 237 x 64 KiB
(0xED0000 bytes); no one or two power-of-two pairs cover it inside that
extent, so the guest's linear framebuffer stayed UC while the desktop (3 MiB,
padded to 4 MiB) was WC.

The planner now walks up from the base and covers the window with as many
naturally aligned power-of-two pairs as it needs (Intel SDM Vol. 3A 12.11.3;
same document as above), up to eight: the remainder is taken in one padded
block when that block is aligned and stays inside the aperture, otherwise the
largest aligned block that does not pass the end of the frame. The trial
window becomes 8 + 4 + 2 MiB + 512 + 256 + 64 KiB (six pairs). Linux keeps the
same constraint and uses several ranges where one does not fit: the Savage
DRM programs three WC ranges for the Savage3D BAR
(`third_party/linux-savage-drm/savage_bci.c`, Linux v6.1.100,
`savage_driver_firstopen`), and vesafb searched downwards for a power of two
that `mtrr_add` accepts
([vesafb.c, v4.0](https://github.com/torvalds/linux/blob/v4.0/drivers/video/fbdev/vesafb.c)).
MTRR WC (not PAT WC) stays the mechanism on the P6 family: Linux clears PAT
on family 6 models below 15 because of the "page with PAT WC while the MTRR
is UC may consolidate to UC" erratum
([intel.c, v6.1](https://github.com/torvalds/linux/blob/v6.1/arch/x86/kernel/cpu/intel.c),
`early_init_intel`).

When the free pairs run out before the end of the window, the covered prefix
(visible frame and DOS window first) is kept only if the default memory type
is UC and no BIOS pair touches the rest: the window is mapped with PAT index 0,
so the uncovered tail stays UC through the MTRR default (SDM Table 12-7).
Otherwise the old UC fallback applies (`no-free-range`). Every block is still
checked against all BIOS pairs and E820 entries; any overlap refuses the plan.
The record gains `covered=` and keeps one `result=ok slot=N` line per pair.
Host coverage: `tests/host/mtrr_test.c` `odd_aperture_tests`.

## fx-animfluid round 4 amendment: the display driver's off-screen rows (2026-11-21)

Lead decision of 2026-11-21 21:41 (`docs/directives/fx-animfluid.md`, round 4 item 1): the
desktop's off-screen video memory is written by a write-combined CPU copy, as Linux's
`ioremap_wc` and Windows' write-combined frame-buffer mapping do, under the display-owner model.

Trial evidence (T23, boots 52-57, private netlogs read in place): the boot frame (1024x768x32,
3 MiB) is WC through one padded 4 MiB pair (`[display] mtrr wc base=e8000000 size=3145728
result=ok ... covered=3145728`, `size=4194304 result=ok slot=1`); the Savage owner leases rows
768-2047 as off-screen memory (`[accel] savage offscreen first=768 end=2048 claim=1`), so rows
1024-2047 are UC (MTRR default) and every write into the lease was BCI host data, one uncached MMIO
store a pixel (fx-animhw: 40 ns a byte plus 30 us a 4 KiB band on the machine).

Sources (fetched 2026-11-21):
- Linux `drivers/gpu/drm/savage/savage_bci.c` (v6.1.100, `third_party/linux-savage-drm/savage_bci.c`
  lines 586-631, `savage_driver_firstopen`): `arch_phys_wc_add(fb_base, 0x08000000)` covers the
  whole Savage4 frame buffer and aperture, three ranges for the Savage3D; the SuperSavage's
  "Automatic MTRR setup will do the right thing". xf86-video-savage 2.3.9 `savage_driver.c`
  lines 2979-3001 maps the frame buffer with `PCI_DEV_MAP_FLAG_WRITE_COMBINE`, and
  `savage_exa.c` line 120 makes that mapping EXA's `memoryBase`.
- xorg-server EXA (XQuartz mirror of xorg-server, commit 0ea9b595891f, `exa/exa_migration_classic.c`
  lines 44-62 and 219-245; `exa/exa.c` lines 283-336 and 1078-1095): when the driver's
  `UploadToScreen` is absent or refuses, `exaCopyDirty` calls `ExaDoPrepareAccess`, which calls
  `exaWaitSync` ("ensures that all drawing has been completed ... before relying on the framebuffer
  contents ... from a CPU perspective"), and copies the rows with `exaMemcpyBox` (memcpy a row).
- Linux PAT documentation, <https://docs.kernel.org/arch/x86/pat.html> section 13.3: "Drivers
  should use ioremap_[uc|wc] to access PCI BARs with [uc|wc] access types"; with PAT absent or
  disabled, `arch_phys_wc_add` programs the MTRR; an `ioremap_wc` or WB mapping inside an MTRR WC
  range is WC.
- Microsoft Learn, `MEMORY_CACHING_TYPE`
  (<https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ne-wdm-_memory_caching_type>):
  `MmWriteCombined`, "The requested memory should not be cached by the processor, but writes to the
  memory can be combined by the processor"; `MmMapIoSpaceEx`
  (<https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-mmmapiospaceex>):
  `PAGE_WRITECOMBINE`.
- Intel SDM Vol. 3A (the edition cited above): Table 12-7 (MTRR WC with PAT WB gives WC; PAT UC
  overrides), 12.11.8 (the update sequence), 12.3.1 (draining buffered writes).

Decision and implementation:
- MTRR WC stays the mechanism (the P6 PAT erratum of the fx-dosvesa amendment).
  `mtrr_framebuffer_extend(phys, bytes)` grows the current WC range from its base while the frame's
  aliases stay mapped, as Linux's `arch_phys_wc_add` does at runtime. Only a plan that covers the
  whole request, and so every byte the current pairs cover, is programmed (same SDM 12.11.8
  sequence, interrupts off): pages already WC stay WC, the newly covered pages have no PAT-0 alias
  yet, and a UC alias inside (the cursor page, mapped with PCD|PWT) stays UC. Any refusal (BIOS pair
  or E820 overlap, owned pair changed by firmware, another base, WC not enabled) writes nothing and
  keeps the old range and decision. The boot decision for a later identical alias still answers WC
  inside an extended range.
- `vmm_alias_write_combined(window, capacity, phys, bytes)` maps a kernel-only alias with PAT
  index 0 only when every page is inside the programmed WC range (`mtrr_framebuffer_covers`);
  otherwise nothing is mapped. No MSR is touched.
- The Savage owner (`owner.c offscreen_map`) extends the range to its off-screen lease (2048 rows:
  8 MiB at 1024x768x32, one pair) at every engine activation and give-back from the 3D owner, maps
  the alias of rows [first, end) and hands it to fbdev through `accel_ops.offscreen_cpu` only while
  the rows are its own and proven. The alias is revoked before the off-screen claim is quiesced,
  released, given to the 3D owner or the driver stops (`offscreen_idle`, `cache_transfer(take)`,
  `relinquish_access`, the stop path). Records: `[display] mtrr wc extend base= size= result=
  ranges= covered=`, `[accel] savage offscreen-cpu first= end= bytes= wc= mapped=`.
- `fbdev_accel_write_epoch` writes an off-screen band through the alias after `marker_settle` and
  the driver's sync/cpu_ready (exaWaitSync), then `framebuffer_write_drain` (the engine may copy
  those rows next); the answer is 0, as for an engine write. Rows outside the lease, a stale cache
  epoch, a missing alias or an engine that is not idle keep the old path or answer. `CIUKI_ACCEL_QUERY`
  sets `CIUKI_ACCEL_CAP_OFFSCREEN_WC` (abi.h, value 8) while the alias serves the current lease.
  Record: `[display] offscreen-write path=cpu-wc ... bands= bytes=` at the first band and at 1024,
  4096, 16384... bands.
- Host coverage: `tests/host/mtrr_test.c` `offscreen_extend_tests` (live superset extension, one
  8 MiB pair, the alias's PTEs, an unaligned first row, refusals change nothing),
  `tests/host/display_driver_test.c` `offscreen_cpu_writes` (CPU copy after the engine settles, the
  drain, the QUERY bit, the engine path otherwise), `tests/host/savage2d_test.c` (the owner's alias
  lifecycle and a WRITE without BCI upload).

## fx-anim3d round 2 amendment: the Savage 3D heap's texture uploads (2026-11-22)

- The Savage 3D owner (`savage3d_owner.c heap_wc_map`) extends the same WC range
  (`mtrr_framebuffer_extend`) to the end of the 3D heap a Mesa client reserves (about 14.8 MiB at
  1024x768x32 on the T23: one 16 MiB pair replaces round 4's 8 MiB one) and maps a kernel-only alias of the
  heap (`vmm_alias_write_combined`), as Linux v6.1 `savage_bci.c` `savage_driver_firstopen` maps the whole
  frame buffer `_DRM_WRITE_COMBINING` (647-648). Not for the boot's 3D qualification. The alias is drained
  and revoked in `release_proof` before the heap claim is quiesced; the 2D owner's own alias was revoked
  when it gave its rows to the 3D owner (round 4).
- Only the kernel's transfer of a client's texture bytes writes through it (`savage3d_mesa_transfer`,
  engine idle, `cpu_write_drain` after each 64 KiB window), and the lazy zeroing of the desktop client's
  texture heap. Record `[3d] texture-wc heap_first= bytes= wc= mapped=` when the state changes.
- Host coverage: `tests/host/savage3d_owner_test.c` variant 83 (the alias at 1024x768x32, the uncached
  fallback without an MTRR range at 640x480x32 and 400x300x32, `texture_wc_bytes`/`texture_uc_bytes`).
