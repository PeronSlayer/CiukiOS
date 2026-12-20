# libdrm_intel 2.4.33: changes

None; every file is byte-identical to the archive (SHA256SUMS). Round 2 adds
`libdrm_lists.h` and `xf86atomic.h` from the same archive (the headers
`intel_bufmgr_gem.c` includes) and builds `libdrm_intel_la_SOURCES` of
`intel/Makefile.am` unchanged through `sdk/mesa/drivers/i915/recipe.py`, with
`HAVE_LIBDRM_ATOMIC_PRIMITIVES=1` as configure would define it for GCC's
`__sync` builtins. The CiukiOS personality (`drmIoctl`, `mmap`, the raw
`ioctl`, no libpciaccess) is `sdk/mesa/drivers/i915/{platform.h,i915.c,compat/}`
(docs/design/f7-family-intel-gen2-gen3.md section 12).

## Native XDDX composition (fx-intelops Round 3 continuation)

Retained source bytes and their SHA256SUMS are unchanged. The separate
`src/kernel/drivers/video/intelddx/bufmgr_build.py` compiles **every**
`libdrm_intel_la_SOURCES` member, with the shared server's heap, serialized
mutexes, clock, streams, options, original DRM ioctls and actual CPU/GTT
aliases. `bufmgr_platform.h` remaps C/POSIX names, including the complete
Newlib strtod dependency; no SDK CPU shadow or host POSIX implementation
is used by this profile. Assertions and abort unwind the retained native
DRM execution scope. The shared core owns refused unmap/close retries.

Exact-match whole-unit views in `build/external/libdrm-intel-native/upstream/`
apply only these listed changes:

| Source | Adaptation |
| --- | --- |
| `intel_bufmgr_gem.c`, `aub_build_dump_ringbuffer` | Local array has two words, the exact two words serialized, instead of an unused 4094-word tail. The original packets, ring count and virtual address allocation are unchanged; this removes a 16 KiB kernel frame. |
| `intel_bufmgr_gem.c`, `aub_write_bo_data` | Allocation failure calls the existing native contained abort before a NULL CPU transfer; failed PREAD frees the scratch and contains execution before unwritten bytes can enter the capture. |
| `intel_bufmgr_gem.c`, `drm_intel_bufmgr_gem_set_aub_dump` | Close an existing stream before replacing it and return after disable; the original fell through disable and immediately reopened the file. |
| `intel_bufmgr_gem.c`, destroy | Close an outstanding AUB stream before destroying its manager. |
| `intel_bufmgr_gem.c`, init | Required aperture-query failure or a missing chip ID unwinds the mutex/manager. Native admission may not use the original guessed 128 MiB capacity when transport bookkeeping allocation fails. Optional capability queries retain their upstream fallbacks. |
| `intel_bufmgr_gem.c`, `get_pci_device_id` | `devid` starts at 0 before the I915_PARAM_CHIPSET_ID query (fx-intelops final round). Upstream clears it only under Valgrind (`VG_CLEAR`), so a failed query (transport bookkeeping ENOMEM) returned stack contents, which could pass the chip-ID check and reach the invalid-chip `assert(0)`; it now answers 0 and init takes the missing-chip exit above. |
| `intel_bufmgr_gem.c`, LLC query | Exact backport of `has_llc = *gp.value` from retained libdrm 2.4.110: Linux 6.1.100 returns the capability through the parameter. Gen2/gen3's original unsynchronized-map function must take its synchronized GTT branch; ioctl success does not imply LLC. |
| `intel_bufmgr_gem.c`, `drm_intel_gem_bo_clear_relocs` | Exact backport of the libdrm 2.4.41 fix "intel: Remove the fence count contributions when clearing relocs" (Chris Wilson, January 2013, freedesktop.org bug 59639, a 945GM performance regression with xf86-video-intel 2.20.18+), as retained libdrm 2.4.110 `intel_bufmgr_gem.c` 2198-2205 has it: each cleared target's `reloc_tree_fences` is subtracted from the parent's. xf86-video-intel 2.21.15 UXA alternates two batch objects and clears their relocations (`uxa/intel_batchbuffer.c` `intel_next_batch` 85); without the fix their fence counts grow with every fenced blit, and once they pass the available fences (gen2: 8 - 2) `drm_intel_gem_check_aperture_space` fails every time, so every UXA copy and fill falls back to the CPU (found by `tests/host/test_intel_uxa.py` `test_mesa_wgl_on_uxa`: the X server's DRI2 copy fell back after a few frames). |
| `intel_bufmgr_fake.c`, init | Check its initial calloc and heap construction; on heap failure destroy its mutex and free the manager. |
| `intel_bufmgr_fake.c`, emit relocation | Failed relocation-array allocation unlocks and returns ENOMEM before any target reference or relocation count changes. |
| `intel_decode.c`, decode | Failed scratch allocation sets ENOMEM and returns without changing context/data or output. |

The original unchecked validation-array realloc sites use the common
nonreturning failure transport before a failed assignment can lose a live
pointer. Other allocations retain their original checked return paths;
the original backing-store assertion remains active. All library symbols
are private to the eventual Intel DDX composition. Raw nm audits precede
localization and include the shared server, i915 module and Linux library.
No new unit includes a `.c` file. See `docs/design/intel-ddx-port.md` and the
Intel report for exact commands, model evidence and unfinished admission.
