# area3d round 2: the launcher's owner-drawn menu, and Wine's DIB engine in gdi32

Lane `wt/area3d`, 2026-11-19/20, on top of round 1 (`e002d7a58`,
`docs/validation/area3d.md`). Trial-machine evidence: the Half-Life session
of 20:45 and the screenshot of 20:47 of update upd12e (private, read in
place under `legacy/local/physical/`, not quoted here), plus the earlier
sessions of builds 5aa45cc4 and upd12a for comparison.

## 1. The invisible menu buttons: what the launcher does

The 1998 launcher (`hl.exe`, `pe=36580dc5:00127000`) was read from the
owner's CD (InstallShield `data1.cab`, group "Half-Life Program Files", and
`valve/pak0.pak` for `gfx/shell/*`). Everything was extracted under the
ignored `build/area3d-r2/` and deleted at the end. Addresses below are
`hl.exe` virtual addresses.

**The main-menu window.**
- It is dialog template 144, class `HalfLifeLauncher`, `WS_POPUP`, **without
  `WS_CLIPCHILDREN`**.
- Eleven owner-drawn buttons (`BS_OWNERDRAW`) are created **hidden**
  (`0x4001000b`). Four of them carry `WS_EX_TRANSPARENT`. MFC's
  `PreCreateWindow` of the button class (`0x43cf40`) adds `WS_CLIPSIBLINGS`.
- Eleven help-text statics follow (`0x50020000`), then three small
  controls.
- The `SysAnimate32` title control is created later
  (`WS_CHILD|WS_VISIBLE|ACS_TRANSPARENT|ACS_AUTOPLAY`, 640x100 at y 70).
  It is at the bottom of the z-order.

**WM_PAINT and WM_ERASEBKGND of the dialog** (`0x45ee60`, `0x45f270`).
Both copy the whole 640x480 background through a memory DC. The
background is the 4-bit `gfx/shell/splash.bmp` with 11 colours and
`biSizeImage` 0, drawn with the DIBLOOK `SetDIBitsToDevice` painter at
`0x461920`. With no `WS_CLIPCHILDREN`, this covers the children.

**The layout** (`0x45f620`) runs on `WM_SHOWWINDOW` and when the state
changes:
1. `LockWindowUpdate(dialog)`.
2. For each row:
   - `EnableWindow`, then `ShowWindow(SW_RESTORE)`;
   - `MoveWindow(button, 50, 180 + 32*k, w, h, TRUE)`;
   - `SetWindowText` with the label;
   - `MoveWindow(text, w + 60, y + 6, 370, 20, TRUE)`;
   - the text is set, then `InvalidateRect` + `UpdateWindow` on it.
3. `InvalidateRect(dialog, NULL, TRUE)`, then `LockWindowUpdate(NULL)`.
4. `RedrawWindow(dialog, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN)`.

The button size comes from a string of the language DLL. It is parsed with
`%i %i` at `0x412500`; the Italian DLL gives 196x26, the default is 156x26.

**Drawing a button.** `CODBlendBtn::DrawItem` (`0x43cf80`), from the
parent's reflected `WM_DRAWITEM`:
1. Memory DC 1 gets a compatible bitmap and a `FillRect`.
2. The background under the button is copied into DC 1 (`0x40e800`). The
   button's rectangle is mapped into the parent through `GetWindowRect` and
   `ScreenToClient`.
3. Memory DC 2 gets the button image (`0x43ea20`). The image comes from
   `gfx/shell/btns_main.bmp`: 200x4836, 24-bit, 62 images of 3 states.
   - It is drawn only when that bitmap is loaded (flag `+0xc0` of the
     background object, loader `0x40f230` and COM_LoadFile `0x412b70`).
   - Otherwise the button shows only the background, which is exactly the
     trial screenshot.
4. The images are blended: `0x40e970` (`GetDIBits` of both bitmaps,
   per-channel max/darken, `SetDIBitsToDevice`), or `BitBlt SRCPAINT`.
5. One `SRCCOPY` `BitBlt` goes into the `DRAWITEMSTRUCT` DC.

**Erase handlers.**
- The button's `WM_ERASEBKGND` (`0x43da60`) is MFC's: it opens its own
  `CPaintDC` (BeginPaint), copies the background's top-left corner, and
  returns TRUE.
- On Windows and Wine, inside the button class's WM_PAINT that BeginPaint
  finds the region already validated, so it draws nothing. The button is
  drawn by `WM_DRAWITEM`.
- The text class's erase handler (`0x432d30`) calls its paint routine
  (`0x4329a0`: BeginPaint, memory DC, background copy, `DrawTextExA`,
  `BitBlt`, `ValidateRect`).

**WM_ACTIVATE** (`0x45f490`) moves the dialog to the place and size it
already has, with repaint.

**The startup message box.**
- In every recorded session (5aa45cc4, upd12a, upd12e), the launcher shows
  its own message box (dialog 174, two owner-drawn buttons) right after the
  first show. Its text comes from string block 4 (ids 48-63).
- In the upd12a session the Video submenu's owner-drawn buttons were drawn
  correctly (screenshot). That message is therefore not a failure to load
  `btns_main.bmp`: the submenus draw from the same bitmap.
- The failure is specific to the main menu. The main menu is the only page
  that combines:
  - hidden-at-creation buttons;
  - `WS_EX_TRANSPARENT` buttons;
  - `LockWindowUpdate`;
  - the `SysAnimate32` thread.

## 2. Reproduction on the host

1. **The real hl.exe on the H1 twin.**
   - Path: `tests/host/win32/installers/test_halflife.py`, game mode
     `h1_game.c`.
   - It needs the installed tree, the CD mounted, and the owner's CD key
     (`build/host/win32/halflife/cdkey`).
   - The launcher asks for the key (dialog 194) before it builds the main
     menu. No key file exists on this host, so the main menu cannot be
     reached on the twin. No bypass was attempted.
2. **Reference under Wine 11.20.**
   - Run in a headless `kwin_wayland --virtual --xwayland` session with a
     private prefix.
   - Without `pak0.pak` the launcher stops with its bitmap-open message
     (string 59, "gfx/shell/btns_main.bmp"). With the pak it asks for the CD
     key.
   - The same limit applies: no Windows-98-like reference picture of the
     main menu could be produced here.
3. **A replay of the launcher's exact USER/GDI sequence** in the production
   USER + gdi32 host fixture. This is the new
   `tests/host/win32/user32/ownerdraw_menu_test.inc`, generic, with no game
   data:
   - a dialog of its own class from an in-memory `DLGTEMPLATEEX`, without
     `WS_CLIPCHILDREN`;
   - hidden owner-drawn buttons, the first four transparent, with
     `WS_CLIPSIBLINGS`;
   - subclassed texts;
   - a 640x480x16 lease with the dialog as the primary window;
   - two centred prompts and a hidden video child before the layout;
   - the title child below every control;
   - the layout above;
   - title frames drawn through `GetDC` between the rows;
   - the `WM_ACTIVATE` `MoveWindow`;
   - the erase handlers of both control classes, with their own
     BeginPaint.

   It checks each button's colour and each text at its row on the screen
   copy the kernel reads. It **passes on the current tree**. A local run
   with the program's own bitmaps (`CIUKI_OD_ASSETS`, `CIUKI_OD_ROWS`,
   `CIUKI_OD_WIDTH`) gives the frame in
   `build/area3d-r2/od-assets.png` (not tracked; deleted with the
   extraction). Every button is drawn from the real strip with its correct
   background, and every text is present.

Conclusion: the defect is **not reproduced** on the host. Every USER/GDI path
the main menu uses, in the launcher's order, draws correctly in the
production USER and gdi32. What the host twin does not have:
- the real comctl32 animation thread, drawing concurrently with the main
  thread and the presenter;
- the real MFC message loop;
- timers and mouse glow.

The two diagnostic records added in this round (section 4) decide it on the
next trial run.

## 3. Launcher CPU: Wine 10.0 DIB engine in gdi32

The fork of this lane ported the Wine 10.0 DIB engine; `third_party/wine/PATCHES.md`
("area3d round 2") lists every change to upstream.

- **Upstream:** Wine 10.0 `dlls/win32u/dibdrv/{primitives.c, dc.c,
  objects.c, bitblt.c, dibdrv.h}` from `build/downloads/wine-10.0.tar.xz`
  (SHA-256 `c5e0b3f5f7efafb30e9cd4d9c624b85c583171d33549d933cd3402f341ac3601`,
  `config/wine-pin.json`). There are also two verbatim extracts:
  `get_default_color_table` (`dlls/win32u/dib.c` lines 1067-1156) and
  `free_heap_bits` (`dlls/win32u/bitblt.c` lines 166-169).
- **Where:** vendored in `third_party/wine/dibdrv/`, with the hashes in
  `third_party/wine/dibdrv-sources.json`.
- **The recorded patch:** `0001-dibdrv-ciukios.patch`, applied with
  `patch -p1 --fuzz=0`. A test reproduces the vendored files byte for byte.
- **Compiled by:** `sdk/win32/gdi32/wine_dibdrv.c` (glue in `wine_dib.h`),
  in `gdi32.SOURCES`, so every image and host build carries it.
- **Through the engine:**
  - unstretched `BitBlt`, `StretchBlt`, `PatBlt`, `StretchDIBits` and
    `SetDIBitsToDevice` with all 256 ROP3 codes (Wine's opcode table and
    `execute_rop`), on 1-, 4-, 8-, 16-, 24- and 32-bit targets with
    DWORD-aligned rows;
  - solid, pattern and opaque-hatch brushes;
  - `SetDIBits`/`GetDIBits` row conversion (`convert_to`);
  - the colour-to-monochrome mask;
  - unstretched `AlphaBlend` (`blend_rect`).
- **Still on the per-pixel engine, with the reason:**
  - stretched or mirrored transfers: Wine's stretch needs `clip_line`, and
    its row choice differs from the pinned stretch oracle;
  - HALFTONE: floating point, and gdi32 is built `-mno-80387`;
  - `TransparentBlt` and `MaskBlt`: Wine builds them from GDI calls, which
    is a port of its own;
  - RLE coverage and colour keys;
  - null or transparent-hatch brushes;
  - sources partly outside their bitmap;
  - rows that are not DWORD-aligned;
  - overlapping 1- or 4-bit self copies.
- **Decisions:**
  - Bits a pixel does not use (X of XRGB8888, bit 15 of 555) are kept, as
    before.
  - Wine is the reference where it differs from the old engine:
    - 8-bit targets fed by another format use Wine's colour cache (158 of
      3546 ROP requests differ);
    - 10:10:10 layouts use Wine's top-8-bit rule (463 requests);
    - `AlphaBlend` rounds to nearest (at most 2 units).
  - All 569 pinned frames stay bit-identical.
- **Upstream defect found and corrected in the patch:**
  - In `execute_rop`, `OP_ARGS(PAT,SRC)` moves the brush origin by
    `DST - SRC`. The correct offset is `SRC - DST`, so upstream misplaces
    the pattern by twice the offset whenever the source and destination
    rectangles differ.
  - The lane reports Wine 11.20 on the build host showing it: ROP 0x0C at
    x = 3 takes pattern column x - 6, PATCOPY column x.
  - Found by the new equivalence test (`tests/host/win32/gdi32/wineblt_test.c`,
    every ROP3 against the per-pixel engine). It is worth reporting upstream.
- **Cost:** the gdi32 PE grows from about 262 KB to 510,464 bytes. The
  builtin bases after gdi32 move, so the recorded builtin-store and PE
  hashes are refreshed by the next `make apps`.

**The launcher title loop on the host twin.**
`tests/host/win32/gdi32/animate_bench.c` replays one Wine 10.0 comctl32
`ACS_TRANSPARENT` frame (`ANIMATE_PaintFrame`/`ANIMATE_TransparentBlt`) on a
640x100 16-bit RGB565 window, with synthetic frames, through the production
gdi32. The host was loaded (load average about 22), so the figures are
noisy:

| | per frame | at 24 fps |
| --- | --- | --- |
| HEAD per-pixel engine | 9.9-10.6 ms (6.7-12.6 in other runs) | 237-253 ms/s |
| Wine engine | 0.60-0.85 ms (1.41 ms in the suite's loaded run) | 14-20 ms/s (33.8 in the suite run) |
| Same-process comparison | 11-18x | |

- **Checksum:** the window checksum is identical before and after (240
  frames).
- **Per step, before → after:**

  | Step | before | after |
  | --- | --- | --- |
  | SetDIBits 8→565 | 548 µs | 27 µs |
  | fill | 256 µs | 2 µs |
  | colour→mono mask | 1338 µs | 250 µs |
  | SRCAND | 1514 µs | 105 µs |
  | SRCPAINT | 1908 µs | 44 µs |

- **Trial estimate:** the trial machine's 530 ms/s, divided by that factor,
  gives roughly 35-50 ms/s for the animation thread. Only the trial
  machine can confirm it.

## 4. Diagnostics added for the next trial run

These are bounded USER records, at most 48 of each per process, on the
existing `CIUKI_SYS_DEBUG_WRITE` channel:

- `[user32] ownerdraw hwnd= id= parent= item=WxH at=X,Y clip=l,t-r,b type=`
  is written for each owner-drawn button paint, just before its
  `WM_DRAWITEM`. It gives the button's screen place and the visible box of
  the DC the program draws into:
  - `type=1` means an empty DC;
  - no record at all means no `WM_DRAWITEM` was sent.
- `[user32] erase-validated hwnd= parent= handled=` is written when an
  erase-now `WM_ERASEBKGND` handler painted and validated the window with
  its own BeginPaint. The window then gets no WM_PAINT for that update.
  Windows behaves the same way.

## 5. Sources

- Wine 10.0, pinned archive:
  - `dlls/win32u/dibdrv/*`;
  - `dlls/win32u/dce.c` (`NtUserBeginPaint`, `send_ncpaint`,
    `send_erase`, `erase_now`, `get_update_region`);
  - `dlls/win32u/window.c` (`set_window_pos` erase-now);
  - `dlls/user32/button.c` (`OB_Paint`);
  - `dlls/comctl32/animate.c` (`ANIMATE_PaintFrame`, the animation thread,
    `ACM_OPEN` resize);
  - `server/window.c` (`find_child_to_repaint`, `clip_children`).
- Microsoft Learn:
  - [BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint);
  - [RedrawWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-redrawwindow);
  - [LockWindowUpdate](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-lockwindowupdate);
  - [DRAWITEMSTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-drawitemstruct).
- The owner's Half-Life CD (1998, Italian), read in place: `hl.exe`, the
  language DLL's string table, dialog templates and `pak0.pak` directory. No
  game bytes or text are tracked.
