# libdrm_intel 2.4.33: changes

None; every file is byte-identical to the archive (SHA256SUMS). Round 2 adds
`libdrm_lists.h` and `xf86atomic.h` from the same archive (the headers
`intel_bufmgr_gem.c` includes) and builds `libdrm_intel_la_SOURCES` of
`intel/Makefile.am` unchanged through `sdk/mesa/drivers/i915/recipe.py`, with
`HAVE_LIBDRM_ATOMIC_PRIMITIVES=1` as configure would define it for GCC's
`__sync` builtins. The CiukiOS personality (`drmIoctl`, `mmap`, the raw
`ioctl`, no libpciaccess) is `sdk/mesa/drivers/i915/{platform.h,i915.c,compat/}`
(docs/design/f7-family-intel-gen2-gen3.md section 12).
