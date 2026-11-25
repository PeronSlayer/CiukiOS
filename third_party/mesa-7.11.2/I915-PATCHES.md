# Mesa 7.11.2 i915 classic driver: changes

None. `src/mesa/drivers/dri/i915/` (51 sources and its Makefile) and the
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
