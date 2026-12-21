# CiukiOS source qualification

## 2026-12-21 — fx-chromeh6

Pin: `rxrbln/via-chrome9` commit
`f27a5925a27d3420b7ffac73e6ec3d6c28ba1543`. `UPSTREAM.json` lists the
immutable URL, Git blob, byte size and SHA-256 of every imported file.
`SHA256SUMS` records the same pristine contents. The complete upstream
`linux/`, `mesa/` and `patches/` trees, and README, are present. No upstream
file is edited. The patches under `patches/` are the author's original
integration patches, not CiukiOS patches; none has been silently applied to
the existing Linux 6.1.100 or Mesa 21.3.9 ports.

The upstream README names Linux 7.2 and Mesa 26.2.2. This source inventory
does **not** make that stack a working CiukiOS driver. Full-module, ownership,
DDX, Gallium screen/context, ring/marker/IRQ and actual-ID runtime qualification
remain required. The source targets VX900 `1106:7122`; no ID is relabeled.

The host qualification helper `tests/host/chrome9_build.py:kernel_view`
generates the **complete** `chrome9_fragment.c` translation unit in
`build/host/chromeh6/view/`, applying exactly two checked replacements:

1. `program = kzalloc_obj(*program);` becomes
   `program = kzalloc(sizeof(*program), GFP_KERNEL);`. Linux 7.2
   [slab.h](https://github.com/torvalds/linux/blob/v7.2/include/linux/slab.h#L1113-L1157)
   defines the omitted flags as GFP_KERNEL and allocates one object of
   the expression's type. The existing Linux 6.1 allocation service has
   precisely the required size/zeroing/failure behavior.
2. `max(width, source->swizzle[component] + 1)` becomes
   `max_t(unsigned int, width, source->swizzle[component] + 1)`. This makes
   the comparison's common type explicit for the older Linux service macro;
   validated swizzle values and the stored result are unchanged.

The complete `chrome9_vertex.c` compiles unchanged. No shader validator,
resource allocation algorithm or device command encoding is replaced.
The shader qualification's Mesa files use the existing core's unchanged
scalar `util/macros.h` and `util/bitscan.h`; this is not a claim that the
new Gallium driver implements the old screen/context/NIR ABI.

The new host fixtures supply allocation, diagnostics, a byte comparison
helper and engine **configuration inputs** to the pure shader compilers.
They provide no MMIO, ring, IRQ, PCI-device or display-owner service. Both
upstream shader selftests run whole; 256 semantic IR/UAPI cases additionally
check constant/sign/swizzle encoding against the original offline encoder.
The oracle separately checks the original kernel's logical c16–31 to native
rows 32–47 relocation, absent from the raw offline template encoder. No
renderer feature is removed or capped to make those tests pass.

Sanitizer compilation uses the repository's existing
`-asan-globals-live-support=0` convention for object collision auditing.
Address/undefined checks remain enabled; the fixture itself leaves leak
detection at its default. The task's sandbox invocation sets
`ASAN_OPTIONS=detect_leaks=0` externally; the lead must rerun without it.
`nm` checks strong external definitions before linking, including both
kernel and Mesa shader units, with no symbol localization hiding duplicates.
The canonical i686 shader objects also receive the no-FPU/SIMD, external
symbol and 4 KiB stack-frame audits. No i386 binary/H1 execution is claimed.

Licensing: upstream retains its per-file copyright and SPDX identifiers.
The kernel driver is GPL-2.0-only; the Gallium driver/tests and both
Chrome9 UAPI copies are MIT. Full license texts already reside
in `third_party/linux-drm-6.1.100/LICENSES/preferred/{GPL-2.0,MIT}` and
`LICENSES/exceptions/Linux-syscall-note` under the same directory (the latter
applies to the existing generic Linux DRM UAPI headers, not Chrome9's MIT
header).
