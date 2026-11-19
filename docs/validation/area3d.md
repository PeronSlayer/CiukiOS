# area3d — 3D games area: Half-Life on the trial machine, intro videos, renderer paths

Lane `wt/area3d`, 2026-11-19. Trial-machine evidence: update upd12e (build
`e5b329c1e`), Half-Life session of 20:45 and the screenshot of 20:47 (private
logs, read in place, not quoted here).

## 1. What the 20:45 session shows

The session never reached the game engine.

- `hl.exe` (`pe=36580dc5:00127000`) is the 1998 retail launcher. It imports
  `DDRAW.dll` (`DirectDrawCreate`, `DirectDrawEnumerateA`) itself: it sets
  640x480x16 with DirectDraw and draws its menu with GDI. The
  `load check=authored-ddraw-scoped module=ddraw.dll` and
  `demand ... dll=DDRAW.dll symbol=DirectDrawCreate` records are hl.exe's own
  import, not hw.dll. The `ddraw-wined3d@1(hw.dll)` shim is scoped to hw.dll.
- No `sw.dll`, `hw.dll` or `opengl32.dll` demand at all. hw.dll or sw.dll is
  loaded only when a game starts (New Game, Hazard Course, Load Game):
  `VID_SetGameMode` -> `Eng_Load` (fx-hlplay-gl, reading the binary).
- `load check=registry-once-present`: `EngineType=2` (OpenGL) and
  `EngineGLDriver=Default` were already in `HKCU\Software\Valve\Half-Life\Settings`.
  This hl.exe reads `EngineType` (1 software, 2 OpenGL, 3 Direct3D; strings
  `EngineType`, `EngineD3DDevice`, `EngineGLDriver`, `VT_OpenGL` in hl.exe).
  It has no `-gl`, `-d3d` or `-soft` switch, and no `EngineDLL` string value;
  those belong to later launchers.
- The CPU figures are the launcher's.
  - Before the title animation, the main thread runs the launcher's idle loop.
    Its hot spot `7001b000` is in ntdll (`0x70000000` + `0x1b000`, from the
    builtin store map of the main build). `[3d] ops` show about 5,400
    USER peeks and 2,700 calls of op 512 per second.
  - After `SysAnimate32` is created, thread 106 (task 155) uses about
    530 ms/s. Its hot spots `703b1000`-`703b3000` are in gdi32 (`0x70380000`
    + `0x31000`).
  - That thread is comctl32's animation control. It plays `media\logo.avi`
    (MS-RLE8, 640x100, 110 frames at 24 fps) in a loop. Wine 10.0
    `dlls/comctl32/animate.c` draws each frame with `SetDIBits` (8 to 16 bpp),
    a monochrome mask blit and three `BitBlt`s (`ACS_TRANSPARENT`), all on
    our software DIB engine.
  - Animate style from hl.exe at `0x45e0b8`: `0x50000006`, that is
    `WS_CHILD|WS_VISIBLE|ACS_TRANSPARENT|ACS_AUTOPLAY`. Then `ACM_OPENA
    "media\logo.avi"` and `ACM_PLAY(-1, 0, 0xffff)`, an endless loop.
- The title band in the screenshot is a legitimate animation frame.
  - It matches frame 13 of `logo.avi` (decoded with ffmpeg, best offset row
    70; the glow phase, with no crisp letters) in its top half.
  - Its lower half is an earlier frame.
  - It has speckles where the frame's top-left colour is made transparent
    (`ACS_TRANSPARENT`, Wine `ANIMATE_TransparentBlt`).
  - Our MS-RLE8 decoder output, through the file's palette, equals
    ffmpeg's RGB decode on all 110 frames (0 differing pixels).
- The menu buttons are absent and so are the help texts of the top six rows.
  Those buttons are owner-drawn (`BS_OWNERDRAW`, style `0x5001000b` in every
  hl.exe dialog template), so they are drawn through `WM_DRAWITEM`. This
  failure was already recorded by hlmenu on 5aa45cc4 and is not reproduced on
  the host. Without the buttons the owner cannot see "Nuova partita", so no
  game started in this round or in the hlmenu round. That is why the
  OpenGL-path fixes of fx-hlplay-gl never ran on the trial machine.

## 2. The intro video error 296

Error 296 is `MCIERR_INVALID_FILE` (`MCIERR_BASE + 40`, Wine 10.0
include/mmsystem.h), with the text "The file cannot be played by this device".

The launcher sends these strings, from hl.exe:
`open %s type AVIVideo alias %s parent %d style child wait`, then
`window %s handle %d state restore wait`, then `play %s wait`, with
`media\%s.avi`. The installed intros (CD `data1.cab`, group "Half-Life
Program Files") are:

| File | Container | Video | Audio |
| --- | --- | --- | --- |
| `media\valve.avi` | AVI 1.0 | Cinepak `cvid`, 640x480, 24-bit, 15 fps, 150 frames | PCM 8-bit mono 22,050 Hz |
| `media\sierra.avi` | AVI 1.0 | Cinepak `cvid`, 640x480, 24-bit, 15 fps, 240 frames | PCM 16-bit stereo 22,050 Hz |
| `media\logo.avi` (menu title, comctl32 Animate) | AVI 1.0 | MS-RLE8 `mrle`, 640x100, 8-bit palette | none |

No Indeo is involved.

**Cause.** The ICM Cinepak decoder was CiukiOS's own bounded reimplementation
(`sdk/win32/codecs/video.c cinepak()`).

- It refused 109 of the 150 frames of valve.avi and all 240 frames of
  sierra.avi, mostly `ICERR_BADSIZE`.
  - Its exact-size checks reject a vector chunk that ends with pad bytes, and
    a strip or frame whose length is not consumed exactly.
  - The 1998 encoder writes such frames. Wine's decoder says so in its source:
    "AVIs tend to have a size mismatch".
- The effect on MCI depends on the frame.
  - On sierra.avi the first frame already failed, so `open` returned 296.
  - On valve.avi a later frame failed during `play`, and
    `avi_service -> show_frame` returned 296.
- Reproduced on the host with the production mciavi.c, avifil32, msvfw32 and
  winmm harness, running the launcher's exact three commands. The new
  `avi_test --hl=<file>` mode:
  - old tree: `valve.avi`: open 0, window 0, **play 296**; `sierra.avi`:
    **open 296**;
  - new tree: all three 0. The last frame shown equals ffmpeg's Cinepak
    decode pixel for pixel on valve.avi, and within 1 on sierra.avi.

**Fix: Wine 10.0 iccvid, complete driver.**

- `third_party/wine/codecs/iccvid/iccvid.c` and `iccvid_private.h` are the
  upstream files from the pinned archive, plus the recorded patch
  `0001-iccvid-hardening.patch`. The patch makes five changes:
  - reads stop at `biSizeImage`, and bytes past it read as zero;
  - a strip's chunk loop ends at the frame end (a zero chunk size read past
    the end would otherwise never decrease the strip size and loop forever);
  - codebook chunks write at most the 260 entries a codebook holds (upstream
    turns a truncated 0x2400/0x2600 header into 0xffffffff entries, a heap
    overflow that ASan found on a truncated frame);
  - the codebook count never shrinks, so every allocated codebook is freed
    (upstream leaks the codebooks beyond a later frame's strip count);
  - `* 2` replaces a left shift of a negative `char`.

  Upstream plus the patch reproduces the vendored file byte for byte.
- `sdk/win32/codecs/wine_iccvid.inc` (included by `video.c`) compiles the
  whole file. The ICM manager (`vcm.c`) sends every 'cvid' decompression
  message to `ICCVID_DriverProc`, as Windows' msvfw32 sends them to
  iccvid.dll:
  - `ICM_DECOMPRESS_QUERY`, `_GET_FORMAT`, `_BEGIN`, `ICM_DECOMPRESS`,
    `_END` and `ICM_DECOMPRESSEX`;
  - `DRV_OPEN` on first use, `DRV_CLOSE` at `ICClose`.
- The ActiveMovie QuickTime path calls the same `decode_cinepak`.
- The decoder accepts what Windows' iccvid accepts: padded and size-mismatched
  frames, and 16-, 24- and 32-bit RGB output.
- The Cinepak encoder (`ICCompress`) stays the CiukiOS one. Wine's iccvid has
  no compressor.

**Wine mciavi32 (not ported in this lane).** Wine's `dlls/mciavi32` is an
installable MCI driver: `DriverProc` with `MCI_OPEN_DRIVER`, plus
`mciGetDriverData`, `mciSetDriverData`, `mciDriverNotify` and its own command
table resource. Our winmm MCI core loads its devices through the private
`CiukiMciDriver` boundary and parses strings with the built-in digital-video
table. Porting Wine's mciavi32 therefore means first adding the installable
MCI-driver interface to winmm (Windows 98 `[mci32] avivideo=mciavi32.dll`).
That is a lane of its own. The failure the owner saw was the decoder, not the
MCI device. With Wine's iccvid the current mciavi32 plays all three files of
this game through the launcher's exact sequence.

**Still CiukiOS code.** These decoders were not ported in this lane:

- MS-RLE (`msrle32`): equals ffmpeg on all frames of `logo.avi`;
- MS Video 1 (`msvidc32`).

Their Wine 10.0 sources (`dlls/msrle32/msrle32.c`, `dlls/msvidc32/msvideo1.c`)
build over the same compatibility headers. Porting them the same way is the
next codec step (owner rule: port upstream).

## 3. Sources

- Wine 10.0 `dlls/iccvid/iccvid.c` (pinned archive `build/downloads/wine-10.0.tar.xz`,
  `config/wine-pin.json`), `include/vfw.h`, `include/mmsystem.h`.
- Wine 10.0 `dlls/comctl32/animate.c` (`ANIMATE_PaintFrame`,
  `ANIMATE_TransparentBlt`, `ANIMATE_DrawFrame`).
- Wine 10.0 `dlls/mciavi32/` (`mciavi.c`, `mmoutput.c`, `wnd.c`, `info.c`)
  for the MCI-driver interface it needs.
- Microsoft Video for Windows ICM messages: the Platform SDK `vfw.h`, as
  mirrored by Wine's `include/vfw.h`.
- Multimedia Cinepak format: Wine's decoder (derived from Dr. Tim Ferguson's
  1996 decoder), checked against FFmpeg's `libavcodec/cinepak.c` output with
  `ffmpeg -c:v cinepak`.
- The installed Half-Life binaries, read from the owner's CD image in place
  (`build/lead-scratch/private-hl/hl.iso`, `data1.cab` via unshield). They are
  extracted only under the ignored `build/codex/area3d-hl/` and never tracked.

## 4. Decisions

1. Cinepak: the Wine driver replaces the reimplementation in every image
   (msvfw32, avifil32, iccvid, msrle32, msvidc32). Our manager stays,
   because Windows' own msvfw32 is not ported.
2. Hardening patch 0001 instead of a containment copy. A reader that stops at
   the frame size changes nothing for valid frames, and it keeps the ASan fuzz
   gate of the codec suite.
3. The test expectations that encoded the reimplementation's refusals were
   changed. Truncated and padded Cinepak frames now return `ICERR_OK`, as
   Wine and Windows return. The bounds property stays under ASan in
   `tests/host/win32/codecs/fuzz.c`.
4. The renderer default: no new per-title setting. `registry-once` already
   writes `EngineType=2`. The 1998 launcher on Windows 98 also starts in
   software until the user picks OpenGL in its Video dialog. The owner's
   requirement (automatic hardware OpenGL) is met by that default once a game
   starts.
