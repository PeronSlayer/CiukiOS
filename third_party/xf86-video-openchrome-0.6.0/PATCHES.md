# OpenChrome 0.6.0 compilation adaptations

No upstream file is modified. `upstream/` is the complete release extraction;
`xf86-video-openchrome-0.6.0.tar.bz2` is the exact release archive.
`SHA256SUMS` and `UPSTREAM.json` cover both. `ciuki/generate.py --check`
verifies that inventory and every generated C/header compilation view.

1. `ciuki/config.h`: freestanding native xddx profile, libpciaccess, package
   version 0.6.0. The standard C allocators name the shared X allocation heap,
   as other DDX ports do. The X server DRI extension is currently absent:
   HAVE_DRI and HAVE_UDEV remain undefined. Consequently the Makefile's
   conditional via_dri.c, via_kms.c and via_xvmc.c are retained in the
   archive/extraction but not compiled. This does **not** implement the
   required Mesa/VIA DRM handback or qualify the whole port.
2. Generated `via_driver.h`: `iga1_crtc_funcs` and `iga2_crtc_funcs` gain
   `extern`. The definitions remain in via_display.c. These declarations
   otherwise produce duplicate definitions under Clang's kernel profile.
3. Generated `via_vt1632.h` and `via_sii164.h`: the same `extern` correction
   for via_vt1632_funcs and via_sii164_funcs, whose definitions remain in
   their respective C files. No initializer or callback changes.
4. Generated `via_memcpy.c`: the i386 benchmark branch additionally requires
   `!CIUKI_NO_FPU`. Kernel and host builds of this port define that macro and
   select upstream's existing generic libc_YUV42X implementation. The Linux
   /proc/cpuinfo benchmark and MMX/SSE copy routines cannot run in the kernel
   profile, which preserves users' FPU state. No new copy algorithm is added.
5. Every C/header view without a listed patch is byte-for-byte the release.
   Views reside together so quoted includes find the three corrected headers.
   The pristine source inventory is never searched through a private server
   shim: all X server vocabulary comes from the shared xddx tree and the
   single xorg-server 1.7.7 import.
6. Build recipe: all 23 non-DRI C units from src/Makefile.am, shared xddx sources,
   release NDEBUG (no new panic/abort service), implicit function declarations
   are errors. GL constants use the already imported Mesa 7.11.2 header.
   No register sequence, mode table, panel code, DPMS or acceleration hook is
   replaced. `combine()` refuses missing server services and a missing port
   boundary. The normal kernel undefined-symbol allowlist is unchanged.

The shared header additions are compilation vocabulary only. They do not
provide a working RandR, EXA, DDC, shadow or Damage implementation. See
`docs/design/openchrome-ddx-port.md` and the lane report for admission gaps.
7. Generated `via_regs.h`: VIASETREG/VIAGETREG retain their 32-bit width,
   offset and value but use shared MMIO_OUT32/MMIO_IN32. This is necessary
   for platform bounds and shared wait supervision; direct dereferences
   would bypass both and the host register model. VGA/CRTC programming
   continues through the original upstream vgaHW callbacks.
8. Generated `via_exa_h2.c` and `via_exa_h6.c`: construct modeMask with an
   unsigned 64-bit one and narrow to CARD32. The release's signed `1 << 32`
   at 32 bpp is undefined (and signed `1 << 31` would be undefined as well).
   The widened expression produces the intended 8-, 16- and 32-bit masks
   without changing a command or register. Host UBSan checks all depths.
9. Generated `via_rop.h`: cast the copy/pattern ROP byte to CARD32 before
   shifting it into bits 31:24. UBSan rejected the release's signed shift
   for GXcopy (0xCC/0xF0). The unsigned expression preserves those exact
   register bits. The model checks literal register values for both ROPs.
