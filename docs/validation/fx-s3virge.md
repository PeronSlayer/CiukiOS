# fx-s3virge: S3 ViRGE family on the X.Org DDX (validation record)

Date 2026-11-16. Worktree branch `wt/fx-s3virge`. Host evidence only: no
QEMU (no ViRGE model exists there), no image, no hardware.

## Sources

| Source | Version and pin | Used for |
| --- | --- | --- |
| [xf86-video-s3virge](https://www.x.org/releases/individual/driver/xf86-video-s3virge-1.10.4.tar.bz2) | 1.10.4, SHA-256 `1cd00d6e71fdbd70dafe3beb8911d22cbdc5ef7b32d2d81c454ac8a18c967fb8` (staged archive) | The driver: all of `src/` compiled unmodified |
| [xorg-server](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) | 1.7.7, SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff` (downloaded for this lane; kept in `build/downloads/fx-s3virge/`) | Vendored interface headers, `vgaHW.c`, `xaaROP.c`, default modes; reference for the server routines `xddx` follows (`xf86Helper.c`, `xf86Mode.c`, `xf86Modes.c`, `xf86cmap.c`, `xf86HWCurs.c`, `xf86Cursor.c`, `xaaInit.c`, `xaaFillRect.c`, `modeline2c.awk`) |
| [S3 ViRGE data book](https://vgamuseum.info/images/doc/s3/virge.pdf) | August 1996 | Register numbering of the host model |
| MesaLib [7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2), [6.5.3](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz), [21.3.9](https://archive.mesa3d.org/mesa-21.3.9.tar.xz); [Linux v6.1](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm?h=v6.1) | staged trees | No ViRGE 3D driver or DRM module to port |

Driver pack (`third_party/drivers`, `third_party/Ultimate Windows Driver
Pack`): no file matching ViRGE/S3V/86C325; nothing taken from it.

## Decisions

See `docs/design/f7-family-s3-virge.md` ("Decisions") and
`docs/design/xddx.md`. In short: unmodified upstream on a shared X server
service layer; 3D stays software because upstream has none; exact soft-float
instead of an integer rewrite of the clock code; supervised waits; default
VESA modes; 16 and 24 bpp shell screens and the four legacy VBE tuples; a
driver DPMS entry in `accel_ops`; the old independent ViRGE 2D backend and
S3d candidate deleted.

## Defect class

The directive's class is "display code that reimplements what a complete
upstream driver already does". For this family both instances are removed
(the Haiku-derived 2D engine with firmware-mode dependence, and the S3d
candidate); the regression test fails on the old tree in every part:
`tests/host/test_s3virge_ddx.py` needs the port, and its wiring test asserts
that the old files, their build entries and their tests are gone and that
the glue contains no register programming.

## Host results (this worktree, `nice -n 19`)

| Command | Result |
| --- | --- |
| `python3 -B tests/host/test_s3virge_ddx.py` | 6 tests OK: integrity (26 + 37 imported files), model for 8 chips (55,201 checks, 0 failures) in the native ASan/UBSan build and in the 32-bit soft-float build, 1,040 digests equal to the golden file in both, soft-float differential, glue, kernel-flag objects, wiring |
| `python3 -B tests/host/test_s3legacy.py` | 4 tests OK (Trio64 backend and shared lifecycle after the ViRGE backend left it) |
| other suites | see `build/codex/fx-s3virge-report.md` for the numbers of the run that closed the lane, including failures that exist on the base branch |

## What the model observed about upstream (kept, to check on hardware)

- CR38/CR39 (S3 register locks) are never written; the driver relies on the
  state the BIOS leaves.
- `S3VLeaveVT`/`S3VCloseScreen` return every sequencer, CRTC, graphics,
  attribute and DAC register and the four MMPR registers, except: the cursor
  registers CR45-CR4F, CR59/CR5A (rewritten with the same PCI address), CR85
  = 1Fh on GX2/MX/Trio3D-2X (upstream's final primary-stream threshold),
  CR40 bit 0 on the Trio3D, and SR0D after a DPMS call (upstream keeps bits
  1-0 only).
- `S3VScreenInit` ends with the screen blanked (`vgaHWBlankScreen(pScrn,
  FALSE)`); the X server's `SaveScreen(SCREEN_SAVER_FORCER)` unblanks it, and
  so does the port.
- The 1,023-pixel virtual width upstream clamps 32 bpp to is not a multiple
  of the CRTC's 8-byte offset unit; the port refuses that layout.
- `S3VInitVideo` passes the address of a local variable to
  `xf86XVScreenInit`; the service keeps only the count.
- `pci_device_read_rom` into `find_bios_string`'s 1,024-byte buffer would
  overrun with a real ROM; the service supplies at most 1,024 bytes.

## Not covered by host evidence

Everything in "Hardware confirmations" of the family document; the kernel
link and FPU audit of the canonical build (`s3virge_ddx.o`, about 100 KiB of
text, plus a 160 KiB arena in `.bss`); the display service's provider and
DPMS paths end to end (`display.c`, `fbdev.c` changes are compiled by the
existing host suites but have no ViRGE fixture there).
