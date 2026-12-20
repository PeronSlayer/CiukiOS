# NV03 xf86-video-nv 2.1.17 compilation views

No upstream file is modified. `upstream/` currently contains all 60 files of
release tag `xf86-video-nv-2.1.17`, commit
`71321d0ddecf1ab5327c754353d31db5d1f3c6bf`, authenticated against Git blob
hashes through the connected preserved upstream mirror. **The exact release
archive is not present yet.** `UPSTREAM.json` records this admission blocker
without inventing an archive SHA-256. `SHA256SUMS` covers the complete staged
source inventory. The archive must be obtained and compared before admission.

`ciuki/generate.py` generates all eight `riva_sources` C files and their
headers into `ciuki/gen/`. Exact text anchors fail if the upstream input
changes. The native X server services are shared with every other DDX at
`src/kernel/drivers/video/xddx/`; no server shim is copied into this vendor
directory. All changes to the compilation view follow.

1. **Configuration and includes.** `config.h` supplies the 2.1.17 version,
   pciaccess and XAA configuration and the shared server vocabulary. `Xcalloc`
   uses the same tracked X server allocator as `xalloc`. Each view includes
   `riva_access.h` before its unchanged upstream include list. Headers are
   copied into the same view directory so quoted includes reach the checked
   `riva_hw.h` FIFO macro. NV04+ `nv_*`, G80, Linux fbdev and an X DRI server
   are not additional NV03 owners.
2. **Checked device access.** Direct volatile register arrays, typed FIFO
   object lvalues, the cursor array and scanline FIFO stores become
   `RIVA_READ16/32` and `RIVA_WRITE32`. Original expressions, widths, order,
   table values, barriers and pointer-address calculations are preserved.
   The five token-pasted table macros use the same checked stores. The
   `RIVA_FIFO_FREE` macro reads its 16-bit free count through the common
   MMIO service. `FifoEmptyCount` is updated only if that read succeeded;
   a synthetic timeout-unwind value must never poison a later idle proof.
3. **Failed mappings and allocations.** `Riva3Setup` initializes its temporary
   map pointer, stops at the first failed map, and PreInit checks the fault
   before proceeding. Driver-private, PCI entity and clock-range allocation
   failures return refusal. Cursor conversion allocation failure latches a
   fault, rather than reporting a successful image upload. Existing optional
   acceleration/I2C refusals remain optional. The shared VGA allocation
   fixes are documented in the server `PATCHES.md`.
4. **VGA access initialization.** After mapping its VGA register windows,
   `Riva3Setup` calls the original `vgaHWGetIOBase`. This must precede the
   first colormap snapshot: `vgaHWSaveColormap` uses palette callbacks before
   `vgaHWSaveMode` would initialize IOBase. Without it a reused attribute
   latch can overwrite attribute register 0 during a new generation.
5. **Firmware scanout attachment.** The `RivaModeInit` view first asks the
   port whether this is a kept boot screen. The port validates the saved
   PFB format/pitch, zero CRTC origin and pixel pan, disabled firmware cursor,
   enabled PFIFO/PGRAPH and absence of a DMA producer. It computes the
   engine state with upstream `RivaDACInit`, deep-copies the saved VGA state
   with `vgaHWCopyReg`, and calls upstream `LoadStateExt`/`RivaResetGraphics`.
   While kept, `LoadStateExt` skips the all-unit PMC reset, PTIMER, PFB and
   display/PLL programming; its original engine and cursor-address sequences
   still run. The boot framebuffer must have DAC mask FFh; other masks are
   refused before the colormap snapshot. ScreenInit does not blank a kept
   screen, and its initial AdjustFrame does not pan it. An explicit admitted
   resident viewport call temporarily permits the original AdjustFrame;
   the boot-attachment guard remains in effect outside that call. The common
   server likewise skips its default colormap/unblank while `scanout_kept`
   is true. Explicit modes
   execute the complete original mode/state programming.
6. **VT return.** A kept screen normally restores only upstream engine and
   cursor state; its scanout was never changed. If DPMS, palette or resident
   viewport calls changed the display, the full original saved-state restore
   runs. Explicit modes always use upstream full restoration. A failed start retains checked
   mappings after a hardware fault so a fresh upstream Busy proof and the
   original LeaveVT can finish before the platform releases leases. This
   never clears the owner's sticky quarantine.
   CloseScreen checks the latched access fault after restoration and before
   unmap/free, retaining its records for retry. The common checked server
   likewise retains the active screen/maps/VT flag when drain or restoration
   fails. Private `xddx_destroy`/`riva_port_destroy` return negative errno and
   retain the port until close succeeds; production callers keep its handle
   on refusal. The NV03 wrappers
   validate layout tuples before closing the previous screen. Palette/DPMS
   updates mark the kept display dirty before accessing hardware, and failed
   full restores retain that marker until the whole restore succeeds.
   Failed ScreenInit is retained by the shared server until its private
   `xddx_driver_abort_start` hook proves idle with upstream RivaSync and
   restores with upstream LeaveVT. It clears vtSema only after success;
   close, destroy and a new enter cannot discard or overwrite the snapshot.
   This replaces the port's previous ad hoc failed-start restore search.
   The production restore helper retains maps for its final idle proof;
   idle refuses a closed generation after its mapping sentinel is cleared.
7. **Single cursor owner.** The common server destroys the registered cursor
   record after CloseScreen; the DDX view omits its duplicate destruction.
   `generation_end` clears stale pointers and frees records left by failed
   ScreenInit. It invalidates the persistent setup pointer; the next
   RivaMapMem remaps via upstream Riva3Setup. The shared server implements
   the original 32-bit source/mask interleave for 32x32 NV03 cursors.
8. **VRAM limits.** After upstream VRAM detection, PreInit verifies the
   platform's independently supplied firmware total when present. The
   upstream local-VRAM context limit and PTE loop are bounded to the detected
   2/4/8 MiB, retaining zero PTEs beyond it rather than mapping an assumed
   8 MiB. No host-memory address, AGP aperture or DMA submission is added.
9. **Port descriptor and consumers.** `riva_port.c` provides the NV03-only
   Probe dispatch that `nv_driver.c` normally supplies, the private interface,
   wait descriptors, mode bounds and server-generation cleanup. It does not
   program replacement chip sequences. The source's depths are 8, 15 and 24
   (stored in 8, 16 and 32 bits); RGB565 is refused. Linux fbdev, Rotate,
   ShadowFB and ShowCache options are refused because their X/Linux consumers
   have no CiukiOS counterpart. The complete shadow, DGA and XAA source is
   compiled. X GC point/arc fallbacks have no window-system consumer and
   latch `x_gc_unavailable` if called; they are not advertised by a native API.
10. **2D hand-back entry (fx-gpuhist round 15).** `riva_port.c` adds
   `riva_port_reset_graphics`, a thin owner of the upstream `RivaResetGraphics`
   (pattern shape, clip, `currentRop` re-seed, as a VT re-entry runs it) for the
   hand-back after a Utah-GLX 3D client programmed the shared ROP/clip objects.
   It writes no register itself and is only called by the RIVA128 3D owner
   (`src/kernel/drivers/video/riva128/nv3_3d_owner.c`) after the engine drained.

10. **Uninitialized memory clock.** Before kept or explicit mode calculation,
    the view validates the memory PLL M/N fields and the integer memory
    frequency used by `nv3UpdateArbitrationSettings`. Zero, absent and
    zero-frequency values return `memory_clock_invalid`, avoiding division
    by zero. Valid clock arithmetic remains upstream's.

11. **Failed pixel PLL calculation.** `CalcStateExt` now checks the original
    `CalcVClock` return and refuses `pixel_clock_invalid` before passing a
    zero clock into arbitration. `RivaModeInit` checks the resulting fault
    before programming any mode registers. The upstream clock search and
    every successful PLL/arbitration calculation are unchanged. The native
    320x240@60 doublescan fixture reproduces the previous divide by zero;
    clocks with no upstream solution fall back rather than trap.

The shared server provides the original X server 1.7.7 I2C master, checked
multi-window mapping, bounded waits, EDID transport and monitor mode records,
DPMS, palette, cursor conversion and XAA consumers. Its generic changes are
listed in `third_party/xorg-server-headers/PATCHES.md` and `docs/design/xddx.md`.
The eight-block E-DDC storage/time bound marks truncated raw data incomplete.
The shared XAA consumer routes a scanline buffer backed by checked register
memory through dword MMIO stores; RAM buffers retain the existing byte-copy
path. Both original NV03 FIFO and buffered expansion branches run.
NV03 has no upstream mobile-panel path and no established Mesa/DRM hardware
3D pair. Neither is invented by this port.


## fx-nvops: bridge identity in platform glue

No additional upstream source modification. `nv_driver.c:712-758,895-923`
resolves 00f/02e aliases and checks the full supported table, with no NV30
lower bound. `nv2d/engine.c` now follows that whole-table resolution;
`adapter.c` rechecks the actual alias before native entry. The v3.3 owner
keeps the actual PCI requester/config identity while separately verifying
the resolved GPU programming identity. Exact source comparison, original
DDX models and remaining front/PM integration are in
`docs/validation/fx-nvops.md`; no physical bridge qualification is claimed.
