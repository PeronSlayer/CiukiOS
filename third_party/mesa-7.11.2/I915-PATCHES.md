# Mesa 7.11.2 i915 classic driver: changes

## Patches (fx-i915 round 6, 2026-11-25)

One change, applied exactly (`patch --fuzz=0`) by `sdk/mesa/drivers/i915/recipe.py`
(`PATCHES`, `patched`) to a copy in `build/external/mesa-7.11.2-i915-ciuki/`;
the vendored file below stays byte-identical to the archive.

- `sdk/mesa/drivers/i915/patches/0001-i915-upload-program-declarations.patch`,
  `src/mesa/drivers/dri/i915/i915_program.c` `i915_upload_program` (549-557):
  the hardware copy of the fragment program is replaced when its declarations
  differ too, not only its instructions. Upstream compares from the first
  instruction on, so two programs that differ only in a `DCL S n` sample type
  (the same texture combiner on a 2D map and on a cube or volume map) are
  taken for one program and the hardware keeps the earlier declaration: a
  cube map is sampled through a 2D declaration, or a 2D map through a cube
  or volume declaration, which reads that layout's extent past the 2D map's
  object (the CiukiOS verifier refuses such a batch, `verifier.c`
  `check_maps3`, and Mesa then exits in `do_flush_locked`). The comparison is
  unchanged up to the last classic release (Mesa 21.3.9 `i915_program.c`
  549-557). Found by the E7221 host end to end
  (`tests/host/mesa_i915_kernel_test.c`: a 2D map and a cube map drawn with
  the same combiner); the i830 context (gen2) has no fragment programs.

## Round 7 (2026-11-25): no new patch

The driconf option `texture_tiling` keeps Mesa 7.11.2's default (true,
`intel_screen.c` 54-56; no chip-specific default, no drirc in the release):
round 6's override in the personality is gone, and the personality gives
tiled objects the fenced GTT view Linux gives them (the adapter's GTT_COPY
request; `docs/design/f7-family-intel-gen2-gen3.md` 18.2-18.4). The shared
classic core's `prog_cache.c` backport is listed in `CORE-PATCHES.md`
(cross-driver). The one i915 patch above is kept (owner decision 2026-11-25
16:10).

## Round 8 (2026-11-25): no new patch

libdrm 2.4.33's `drm_intel_gem_bo_map_gtt` reaches the kernel as on Linux: its
GEM_MMAP_GTT is the module's (the object's mmap offset) and its mmap(2) of
that offset the adapter's MAP request, which maps the aperture through the
object's fence register (`docs/design/f7-family-intel-gen2-gen3.md` 19); the
personality's GTT view copy and the GTT_COPY request of round 7 are gone.

## Unchanged files

`src/mesa/drivers/dri/i915/` (51 sources and its Makefile) and the
shared headers of `src/mesa/drivers/dri/intel/` are byte-identical to
`MesaLib-7.11.2.tar.bz2` (SHA-256
57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357);
`I915-SHA256SUMS` lists every file. In the archive the `intel/*.c` files are
hard links of the `i915/*.c` files of the same name (byte-identical, checked
at import), so only the `i915/` copies are kept; the i915 Makefile compiles
those. fx-i915 round 1 imported the sources; round 2 builds them unchanged
(the Makefile's `DRIVER_SOURCES`, with `-DI915` as its `DRIVER_DEFINES`) through
`sdk/mesa/drivers/i915/recipe.py`. Everything CiukiOS needs is outside these
files: `sdk/mesa/drivers/i915/platform.h` (forced include: the DRI loader
symbols renamed for the shared static library, `drmIoctl`, `mmap`/`munmap` and
the one raw `ioctl` bound to the CiukiOS personality, the PE profile's
`clock_gettime`/`getuid`), `i915.c` (DRI2 loader and libdrm personality),
`wire.c` and `compat/` (`pciaccess.h`, `pthread.h`, `strings.h` for the PE
profile); see `docs/design/f7-family-intel-gen2-gen3.md` section 12.
