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
