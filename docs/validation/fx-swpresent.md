# fx-swpresent: the software copy present in bands

Directive: `docs/directives/fx-swpresent.md`. Host work only; the QEMU and
hardware evidence is listed at the end.

## Evidence

acc-quake3 run `61ad9735` (beta-img10, QEMU TCG, `qemu-t23` profile) leased
640x480x32 (`[display] mode=322 640x480x32 pitch=2560`) to the Quake III demo:

- `present_lease=first-frame pid=15 token=61102 ms=424 path=copy`;
- six `[win32] syscall-slow … name=Display op=513 action=0 … ms=290..305
  wait=none blocked_ms=0` records, one for each frame it presented.

`fx-acc10b.md` (game gaps) attributes about 200 ms of each call to kernel CPU
in `frame()`.

## What one 640x480 frame cost (before)

`core/display_present.c` `frame()` walked the scanout in tiles of 256 pixels:
1,440 tiles for a 640x480 frame. Each tile:

1. `memset` the tile buffer;
2. `ua_read` the tile's source pixels (a transaction pin and a page walk each time);
3. take the lease lock and re-run `valid()`;
4. `cvp_surface_row` on a one-row surface: per pixel, `surface_pixel` with
   three gamma loads, then one byte store per output byte;
5. `fbdev_present_native`: take the presenter lock, `live()`, `present_begin`,
   acceleration sync, **one `volatile` byte store per framebuffer byte**,
   `present_end` with its write drain;
6. drop both locks and call `kpreempt_point`.

The render3d CPU copy (`display_present_render3d`) had the same tile loop.
f1-40 had already moved the desktop's own present (`fbdev_present_to`) to
`rep movsd` rows. The lease path had kept the byte loop.

Host measurement: `tests/host/display_present_frames_test.c --bench`, built
with `-O2` without sanitizers, 50 frames. It uses the production
`display_present.c`, `fbdev.c`, `swdib.c` and `vga_presenter.c` on the
`display_test.c` service fixture, with a 640x480 XRGB8888 source, scale 1 and
identity gamma.

| Per frame | Before, 32 bpp | After, 32 bpp | Before, 16 bpp | After, 16 bpp |
| --- | ---: | ---: | ---: | ---: |
| lease lock holds | 1,443 | 43 | 1,443 | 43 |
| presenter lock holds (native write calls) | 1,440 | 40 | 1,440 | 40 |
| `ua_read` calls | 1,440 | 40 | 1,440 | 40 |
| `ua_read` bytes | 1,228,800 | 1,228,800 | 1,228,800 | 1,228,800 |
| conversion calls | 1,440 `cvp_surface_row` | 480 in-place X clears | 1,440 `cvp_surface_row` | 480 `cvp_surface_convert` rows |
| framebuffer stores | 1,228,800 byte | 480 `rep movsd` rows (307,200 dwords) | 614,400 byte | 307,200 halfword (see note) |
| write drains (`framebuffer_write_drain`) | 1,440 | 40 | 1,440 | 40 |
| `kpreempt_point` | 1,440 | 40 | 1,440 | 40 |
| host cycles (x86-64, -O2) | 5.40 M | 0.31 M | 4.09 M | 0.88 M |
| host time | 1.29 ms | 0.07 ms | 0.97 ms | 0.20 ms |

Note: the fixture maps the 640x480 BIOS modes at `phys & 4095 = 3`, so the
16 bpp destination is misaligned against the band. `swdib_write` then takes
its halfword loop. On a page-aligned LFB the same rows go through `rep movsd`,
at 153,600 dwords. The cycle counts measure RAM-to-RAM work on this
workstation. They are not TCG or T23 figures.

## Sources and decisions

- **Write combining.** Intel SDM Vol. 3A, 253668-084US, sections 12.3/12.3.1
  and 9.2.5 (<https://cdrdv2-public.intel.com/825758/253668-sdm-vol-3a.pdf>):
  - consecutive stores to WC memory combine in the WC buffers;
  - a partially filled buffer drains at the next serializing event.
  So the band writer issues each row as one sequential `rep movsd`
  (`swdib_write`, the f1-40 helper) with a compiler barrier per row and one
  `framebuffer_write_drain()` per band, at `present_end`. The `volatile` byte
  stores are gone.
- **Fast strings.** Intel SDM Vol. 1, "Fast-String Operation" (MOVS/STOS since
  the P6 family), and Vol. 1 4.1.1 (unaligned word and dword accesses are
  legal), <https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>.
  - `rep movsd` stays within the i686 baseline (`-march=pentiumpro`).
  - MMX/SSE are not used: the kernel is built with `-mno-mmx -mno-sse`, and
    `build_kernel.py` admits FPU/SIMD instructions only in the FPU context
    switch. A 32-bit `rep movsd` already moves whole cache lines on the P6 WC
    path, so MMX would also need FPU state save/restore in the syscall for no
    proven gain.
- **16 bpp rows.** `swdib_write` now uses:
  - `rep movsd` when the source and destination have the same dword phase;
  - halfword stores otherwise;
  - never a byte store per byte.
  The same function serves the f2-92 `fbdev_accel_write` band, so that path
  gains as well.
- **The rest of the defect class: byte loops on per-frame framebuffer paths.**
  - `display_fullscreen_write` (`core/display.c`) copies the DOS VBE shadow
    pages of a full-screen DOS game to the LFB with one `volatile` byte store
    per byte. Its sources and destinations are page aligned, so it now
    stores `volatile` dwords and keeps a byte tail.
  - `fbdev_capture` (the one-shot screenshot) reads aligned dwords instead
    of single bytes.
  - The cursor and probe single-pixel accessors in the family drivers are
    not frame paths and stay as they are.
- **Conversion.**
  - `cvp_surface_lut_init` folds gamma, palette and the target layout into
    four 256-entry tables once per frame. Palette and gamma cannot change
    while `frame_running` is set (an existing rule).
  - `cvp_surface_convert` is one pass per row.
  - For an XRGB8888 source on an x8r8g8b8 scanout with identity gamma, the
    user rows are read straight into the native band and only X is cleared
    in place. VBE 3.0 (<https://www.cs.utexas.edu/~dahlin/Classes/UGOS/reading/vbe3.pdf>)
    and `fbdev.c` keep reserved bits zero.
  - `tests/host/present_surface_test.c` proves the converter byte-identical
    to `cvp_surface_row`: 3,456 random rows over 4 source formats,
    4 target layouts, scales 1–3, and no, identity and non-identity gamma.
- **Bands and real time.** `docs/design/win98-class-resource-management.md`
  R1 sets ≤1 ms between safe points.
  - A band is at most `FBDEV_NATIVE_BAND_BYTES` (32 KiB) of native rows,
    and `fbdev_present_native_rows` refuses more.
  - Writing a band at the f1-40 T23 target of 150 MB/s takes about 0.2 ms;
    with its conversion, a band stays well inside the budget.
  - The frame yields between bands with no lock held.
  - A 640x480 XRGB8888 frame is 40 bands of 12 rows at both depths. At
    16 bpp the 32 KiB source band, not the native band, sets the 12 rows.
- **Security and ownership** (`f5-presenter-display.md`, F5-08), unchanged:
  - the user range is pinned with `ua_pin` before any read;
  - every read is `ua_read` on the holder's own address space;
  - every band is written under the lease lock after `valid()`, inside one
    presenter hold, so revocation still waits for at most one bounded write
    and no write follows it (`display_present_test.c`: pthread race, and
    revoke at pin, read, yield, pacing and death).
  - The band buffers are static and belong to the `frame_running` owner, so
    frames no longer allocate: the old ENOMEM schedule is now a success.
- **Damage.**
  - The FRAME record had no damage field. `first` and `count` were unused
    for FRAME, and every client (ddraw, opengl32, libgl native, the desktop
    probe) zeroes them.
  - `present_abi.h` (kernel and SDK copies, `docs/developer-api.md`
    regenerated) now defines `count=0` as the whole surface. Otherwise
    `first=y<<16|x` and `count=height<<16|width` give one rectangle in
    surface pixels. This follows the destination rectangle of DirectDraw
    `IDirectDrawSurface7::Blt`
    (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-blt>).
  - Only the damaged source rows are pinned, and only the rectangle's native
    pixels are written.
  - The first frame of a lease, and the frame after a PALETTE or GAMMA call,
    are presented whole whatever their damage.
  - A rectangle outside the surface is refused with EINVAL.
  - No client sends damage yet. DirectDraw's `frame()` presents its whole DIB.
- **Record.** The new record is:

  ```
  [display] present at=first|periodic|revoke path=copy|copy-damage|render3d-copy|render3d us= bytes= bands= reads= frames= avg_us= max_us= scale= dst=WxHxBPP
  ```

  - `us` is wall time per frame, measured with the serialized TSC, from the
    first user read to the last band write, preemption included.
  - `bytes`, `bands` and `reads` count one frame.
  - `frames`, `avg_us` and `max_us` cover the lease so far.
  - It is logged with `klog` for the first frame and at revoke, and with
    `klog_periodic` at most every 2 s in between.

## Tests

- `tests/host/display_present_frames_test.c` (new; `test_presenter_display.py`
  `test_copy_frames` and `test_copy_frame_cost`):
  - 96 leases, each compared pixel by pixel with `cvp_surface_blit`:
    - 1024x768x32 at pitch 4112;
    - 640x480x32 at pitch 2576;
    - 640x480x16 at pitch 1296;
    - XRGB8888, RGB565, XRGB1555 and INDEX8 (palette through the
      production PALETTE call);
    - scales 1–3;
    - widths 333, 217, 640 and 1, with and without source pitch padding;
    - gamma;
    - X bytes set in the source;
    - a stale scanout under the lease.
  - It also checks partial damage, three refused rectangles, a whole first
    frame and a whole frame after a palette change.
  - Per-frame bounds: ≤64 user reads, ≤64 presenter holds, ≤72 lease holds
    and ≤64 drains per 640x480 frame, with exactly 1,228,800 bytes read.
  - On the old code the first damaged frame fails
    (`FAIL damage: row 164 byte 612`). With damage removed, the bounds still
    fail at 1,440 reads and holds.
- `tests/host/present_surface_test.c`: the converter equivalence above.
- `tests/host/display_present_test.c`: the band writer mock with the same
  revocation, race, cleanup and render3d schedules.
- `tests/host/test_lock_levels.py`: the display.lease → fbdev.presenter
  nesting now goes through `fbdev_present_native_rows`.
- `fbdev_present_native` remains as a one-row wrapper, so the `display_test.c`
  checks on generation, bounds, acceleration failure and count >256 are
  unchanged.

## Still open: QEMU and hardware

- **QEMU (acc-quake3, lead):**
  - `[display] present at=first path=copy … bytes=1228800 bands=40 reads=40 …
    dst=640x480x32`;
  - no `[win32] syscall-slow … name=Display op=513` record at the 250 ms
    threshold;
  - `game-never-not-responding` no longer charged to `Display`.
- **Real hardware (the next trial image):**
  - the same record's `us`, `avg_us` and `max_us` for the Quake III demo on
    the software OpenGL path, at the lease mode the game picks (32 or 16 bpp);
  - the `at=revoke` line gives the whole run's average.
