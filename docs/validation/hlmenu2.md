# hlmenu2: the launcher's invisible menu buttons, RedrawWindow ported from Wine

Lane `wt/hlmenu2`, 2026-11-20, on the integration tip with area3d rounds 1
and 2, w32crash, ddraw8 and hlacc. It follows `area3d-r2.md`, where the
defect was not reproduced because the launcher stopped at its CD-key
prompt. Trial-machine evidence: the Half-Life session of update upd12e and
its screenshot (private, read in place under `legacy/local/physical/`, not
quoted here). The owner's disc image and CD key were used only under the
ignored `build/` tree. The key was never printed, logged or stored, and
every frame of the CD-key dialog was deleted.

## 1. Reproduction on the host

The real 1998 `hl.exe` now runs on the H1 twin (`tests.host.win32.installers.test_halflife`, production PE DLLs of this tree) from a fresh install, past the CD-key dialog, to its main menu at 640x480x16:

- **The disc.** `CIUKI_HL_CD` (new) points `test_is5boot.CD` at a local copy
  of the disc. Here that is the owner's image extracted under
  `build/hlmenu2/Halflife`; the directory name is the volume label.
- **The core outputs.** `scripts/win32/builtins.py` builds them in this tree.
  The reused Wine DLLs come from a read-only upper build that matches
  `config/wine-upper.json` (`CIUKI_IS5_UPPER`).
- **Records.** `CIUKI_SYS_DEBUG_WRITE` is now answered by the twin
  (`h1_game.c`). The DLLs' bracketed records, such as `[user32] ownerdraw`,
  appear as `W32 debug` lines; no program text is printed.

**Before the fix** the menu looks exactly like the trial screenshot:

- the background, title band and lower help texts are drawn;
- all eight left-column buttons are missing;
- several help texts are missing.

The diagnostics show why:

- `[user32] ownerdraw` records for every button, with a full clip box
  (`0,0-196,26`, type 2): every button gets a drawable DC and draws.
- API traces (`apicount=2 apiargs=...`) show the layout routine:
  1. `LockWindowUpdate(dialog)`.
  2. Per row: `ShowWindow`, `MoveWindow(TRUE)`, then on the text
     `InvalidateRect` and `UpdateWindow`.
  3. `InvalidateRect(dialog, NULL, TRUE)`.
  4. `LockWindowUpdate(NULL)`.
  5. `RedrawWindow(dialog, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN)`.
- **Inside that `RedrawWindow`:**
  - Every button and text painted **first**.
  - Then the dialog's own WM_PAINT copied the whole 640x480 background with
    its 18-rectangle update region.
  - That region still covered the button column: x 50-246 lay inside
    `0,170-640,250` and the rectangles below it.

## 2. Cause

Two faults in `sdk/win32/user32/paint.c` combine; both let a parent without
`WS_CLIPCHILDREN` paint over children that have already painted.

1. **`RedrawWindow` with `RDW_ALLCHILDREN`.** The old code ran the whole
   `RedrawWindow` on each child before painting the window itself,
   `RDW_UPDATENOW` included. So the children painted first, then the
   parent. It also handed the parent's rectangle to each child unconverted,
   in the child's own coordinates.

   Wine 10.0 works differently (`dlls/win32u/dce.c NtUserRedrawWindow`,
   `server/window.c redraw_window`):
   - It first changes the update regions of the whole tree. Each child gets
     the part of the area over it, in its client coordinates, and is always
     erased with its frame.
   - Then it paints once from the named window. `update_now` and
     `get_window_update_flags` look at the window itself before its
     children, so the parent paints first.

2. **The 64-rectangle update region.** When a child begins painting,
   BeginPaint removes the child's area from the update regions of its
   non-clipping ancestors (Wine `validate_parents`, ported in fx-hlrun).
   - With many children (the launcher has 22, with staggered rows), the
     difference outgrows `U32_RECTS`.
   - `piece()` then merged the region into its bounding box. That gave back
     the area of children that had already painted and were no longer
     pending.
   - The parent then painted over them, and nothing repainted them.

   In the launcher, fault 1 put the children first, and fault 2 turned
   their validated areas back into dirty ones.

## 3. Fix (Wine 10.0 behaviour)

Wine 10.0 sources: `build/downloads/wine-10.0.tar.xz`, SHA-256
`c5e0b3f5f7efafb30e9cd4d9c624b85c583171d33549d933cd3402f341ac3601`
(`config/wine-pin.json`).

| Upstream file | Function |
| --- | --- |
| `server/window.c` | `redraw_window`, `crop_region_to_win_rect`, `get_window_update_flags`, `get_child_update_flags`, `find_child_to_repaint`, `validate_parents` |
| `dlls/win32u/dce.c` | `NtUserRedrawWindow`, `update_now`, `erase_now`, `NtUserValidateRect` |

The expected results are those of Wine's conformance test
`dlls/user32/tests/msg.c test_paint_messages`, which also passes on Windows:

- `InvalidateParentChild`, `WmParentPaintNc`;
- "validate doesn't cause RDW_NOERASE or RDW_NOFRAME in child";
- "WS_CLIPCHILDREN doesn't exclude children from update region";
- the `RDW_INTERNALPAINT` cases.

**`redraw_tree` and `redraw_children`** (new) port `redraw_window`. Each
call updates the window itself:

- RDW_INVALIDATE: client area, plus the frame under RDW_FRAME, plus the
  erase flag under RDW_ERASE;
- RDW_VALIDATE: with RDW_NOFRAME and RDW_NOERASE;
- the internal-paint flags.

It then recurses into the visible children:

- all of them under RDW_ALLCHILDREN;
- otherwise only when the parent lacks WS_CLIPCHILDREN;
- none under RDW_NOCHILDREN or below a minimized window.

Each child gets the cropped area in its own client coordinates. An
invalidated child gets RDW_FRAME | RDW_ERASE. No message is sent while this
runs.

**`RedrawWindow`** runs the tree once, then paints once from the named
window (`update_now` for RDW_UPDATENOW, `u32_erase_now` for RDW_ERASENOW),
as `NtUserRedrawWindow` does. Rectangles are ordered (Wine `order_rect`). An
empty rectangle changes no region but still paints what is pending.

**`InvalidateRect`, `InvalidateRgn`, `ValidateRect` and `ValidateRgn`** go
through the same tree, as `NtUserInvalidateRect` and `NtUserValidateRect`
do:

- `ValidateRect` on a parent without WS_CLIPCHILDREN now also validates
  its children.
- `u32_invalidate_children` keeps its callers' meaning: children only.

**BeginPaint's ancestor validation** applies the difference only when it
fits (`region_sub_exact`). Otherwise the ancestor keeps its region, and the
painting child stays pending, erased again: it repaints after the ancestor.
The final pixels are those the exact difference would give. Wine's regions
are unbounded; ours are not, and this is the conservative equivalent.

**Not changed:**

- `LockWindowUpdate` stays a no-op, as in Wine 10.0, where it is a partial
  stub that only records the window.
- Windows 98 really defers drawing in a locked window. The launcher does not
  depend on that once the paint order is right.

## 4. A cost found on the way (title animation)

The comctl32 title animation creates two bitmaps per frame (Wine 10.0
`animate.c ANIMATE_PaintFrame` and `ANIMATE_TransparentBlt`): a 640x100
compatible bitmap of 128 KB and an 8 KB mask. Both are cleared by ntdll's
`w32_fill`.

- `w32_fill` and `w32_copy` (`sdk/win32/ntdll/rtl.c`) were byte loops; they
  also implement RtlFillMemory, RtlMoveMemory and RtlZeroMemory.
- On i386 they now move a dword at a time with the P6 fast-string
  instructions, `rep movsl` and `rep stosl` (Intel SDM vol. 1, 7.3.9.3).
- The results are the same. Overlapping moves still copy backwards byte by
  byte. Other builds keep the loops.
- In the profiled animation thread, ntdll falls from 109 to 3 samples.

## 5. Launcher CPU on the T23 model

All figures are host-side. A test-only adapter option, `profthread=N`,
profiles one program thread.

- **Comctl32's animation thread.**
  - It draws a frame, then waits the AVI's `dwMicroSecPerFrame`
    (`ANIMATE_AnimationThread`). `media/logo.avi` runs at 41,667 µs, which
    is 24 fps, at 640x100.
  - A CPU share `f` therefore means `d = 41.7 ms * f / (1 - f)` of drawing
    per frame.
- **The trial machine.** On the per-pixel engine, the thread took
  417-528 ms/s, which is `d` = 30-47 ms, 40 ms at the mean.
- **Calibration in the twin.** Same thread, same launcher; only the engine
  and the ntdll loops differ:

| Twin build | Thread ms/s | `d` per frame |
| --- | ---: | ---: |
| per-pixel engine, byte-loop ntdll | 267.9 | 15.3 ms |
| this tree | 48.9 | 2.14 ms |

- **The factor `k`.** The T23 takes 40 / 15.3 = 2.6 times the twin's time
  per frame (2.0-3.1 over the trial range).
- **Prediction for the trial machine:** `d` = 5.6 ms (4.2-6.5), so the
  thread uses **11.8 % of the CPU (9.2-13.6 %)**, under the 15 % budget.
- **The repository's generic 32x factor does not fit this workload.** It
  would put the old engine at 86 %, while the trial measured 49 %.
- **Where the thread's time goes in the twin:**
  - 61 % Wine dibdrv: `convert_to_1` and `rgb_to_pixel_mono` (the
    transparency mask), `copy_rect_16`, `convert_to_16`;
  - 33 % the twin's adapter: system calls and frame publication;
  - 4 % the codec.
- **The twin's main thread spins (~890 ms/s).** This is the H1 adapter's
  PeekMessage idle loop, not the machine's: the trial shows 90-200 ms/s for
  that thread.

## 6. New Game and OpenGL

- **New Game in the twin.** The mnemonic opens the difficulty dialog, and
  Enter takes the default. The launcher then runs its disc check and shows
  "Insert the Half-Life CD": an extracted image has no audio tracks, and the
  twin answers MCI cdaudio only with the drive's real TOC (`cdtoc=`,
  `test_halflife.cd_toc`). No TOC was invented. The run needs the owner's
  disc in the drive.
- **The OpenGL path on the Mesa Savage twin** (`tests/host/test_mesa_wgl.py`,
  hw.dll's GoldSrc call sequence on the production WGL front end, the
  complete Mesa Savage driver and the DRM verifier):
  - `renderer=Mesa DRI SuperSavage`;
  - `fallback=0 software_spans=0` in 16 bpp and 32 bpp;
  - `PASS fx-hlplay-gl`.

## 7. Regression test

`tests/host/win32/user32/redraw_order_test.inc` (`test_redraw_order`, run by
`test_user32` with the production gdi32) uses a 640x480 window without
WS_CLIPCHILDREN that paints its whole client area, and 30 children in
staggered rows.

| Part | What it does | Expected now | Old code |
| --- | --- | --- | --- |
| 1 | `InvalidateRect` + `RedrawWindow(RDW_UPDATENOW \| RDW_ALLCHILDREN)` | parent paints first, every child visible | 30 children before the parent, 25 hidden |
| 2 | children updated one by one before the parent | all visible | 25 hidden; with the new RedrawWindow but the old collapsing subtraction, still 25 hidden |
| 3 | `RedrawWindow(rect, RDW_INVALIDATE \| RDW_ALLCHILDREN)` | the child's region is `0,0-40,30` | `0,0-48,30` |
| 4 | `ValidateRect(parent, NULL)` | validates the children without WS_CLIPCHILDREN, not with it | children not validated |

Each part was checked alone against the old code.

**Real program, after the fix:**

- the twin's frame shows all eight buttons, all help texts and the
  minimize and close buttons;
- with the old `paint.c` the same run showed none of the eight, as on the
  trial machine.

**A plain push button now appears at the top left.** It is control 1167 of
template 144: `WS_VISIBLE | WS_TABSTOP`, 8,6 33x11 dialog units. The program
subclasses it but never paints it, so USER draws it as a push button, as
Windows would. Before, the dialog's background covered it too. Whether
Windows 98 shows it the same way has to be seen on the trial machine.
