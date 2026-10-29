# Pointer schemes and animated cursors (fx-shell-gaps6 A)

Lead amendment 1 research/decision, 2026-10-29: Appendix H's pointer
size/colour/animation controls and the Microsoft CUR/ANI APIs cited below
remain the behaviour contract. The ACON specification's sequence maps steps
to frames and rates to jiffies: deadlines therefore skip adjacent steps
referencing the same frame, including across the cycle boundary; a timeline
referencing only one frame has no visual deadline. Settings role decoding
moves to a single sleeping worker with immutable requests and generation
checks at adoption. Browse uses the panel's completion job mechanism and
rejects results after a pointer-settings or page change. Rendering retains
the installed scheme until the replacement is ready. Standard, Large and
Extra Large use the same 32-pixel source scaled to 32/48/64 viewports,
preserving scheme IDs 0/1/3. Decoded 3D animations receive the same inner
top-left grey bevel as static artwork. These are implementation decisions,
not claims that Microsoft specifies Ciuki artwork sizes or bevel pixels.

Research and implementation decision, 2026-10-29 (fx-cursors).

Sources checked before implementation:

- Windows 98 Resource Kit, Appendix H, `wrkapph_2.htm` in the owner's
  read-only `build/rskt`: additional pointer schemes are installed with
  Accessibility Tools. Chapter 3 `wrkc03_2.htm` identifies Mouse Pointers
  as an optional Setup component. Appendix H `wrkapph_3.htm`
  ("Customizable Display for the Mouse Pointer"): pointer size, colour and
  animation are chosen from the Scheme list on Mouse > Pointers, with
  sample pointers in the lower list. These describe Windows 98, not NTVDM.
- [Microsoft Multimedia Data Standards Update, revision 3.0, pp. 9–11](https://billposer.org/Linguistics/Computation/riffnew.pdf):
  ACON RIFF, 36-byte ANIHEADER, embedded CUR/ICO frames, optional `rate`
  and `seq ` tables, display times in 1/60 second jiffies.
- [Microsoft RIFF](https://learn.microsoft.com/en-us/windows/win32/xaudio2/resource-interchange-file-format--riff-):
  sizes exclude chunk headers and padding; payloads have WORD alignment.
- [LoadCursorFromFile](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-loadcursorfromfilea)
  accepts CUR and ANI. [LoadImage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-loadimagea)
  accepts animated cursors and LR_LOADFROMFILE; callers own non-shared results.
- [About Cursors](https://learn.microsoft.com/en-us/windows/win32/menurc/about-cursors):
  system roles can be replaced individually, with independent hotspots.
- Wine 10.0 `dlls/user32/cursoricon.c` (local copy in
  `build/external/wine-10.0`): `LoadCursorFromFileW` is
  `LoadImageW(IMAGE_CURSOR, LR_LOADFROMFILE | LR_DEFAULTSIZE)`, and
  `LoadImageW` clears `LR_SHARED` for `LR_LOADFROMFILE`, so file cursors are
  owned and destroyed with `DestroyCursor`. Its ANI reader refuses raw
  (non-`AF_ICON`) frames, reads `seq ` only with `AF_SEQUENCE`, ignores the
  header's width/height/bit count/planes, and keeps rates in jiffies.

The existing `iconx` decoder reads only the first ANI frame; USER rejects
cursor files; desktop v3 bitmap cursors are fixed at 32 pixels. Extend the
shared bounded decoder, retain legacy bitmap messages, and add a bounded
file-cursor message. Animation is owned by the compositor's existing turn
and deadline, never a separate thread or periodic static-pointer timer.
Reject malformed tables, zero delays, unsupported raw ANI frames, excess
frames/steps, truncated padding and oversized files. Decode once when a
cursor is installed, never perform file I/O during a render.

Schemes and per-role file paths live in the existing per-user desktop.cfg,
including named user snapshots. Supplied variants derive from shipped free
Ciuki cursor artwork; Windows names describe scheme behaviour and do not
imply redistributed Microsoft artwork. Hardware's legacy monochrome API
still accepts 32x32 masks. Larger, imported and animated cursors use the
64x64 software save-under, common to accelerated presenters and VBE, so no
driver receives a truncated mask or an out-of-range shift.

Implementation bounds: 1 MiB per source, 32 decoded frames, 128 steps,
1..216000 jiffies per step, square output 1..64 pixels. Zero delays and
unsupported raw/PNG frames fail without changing a live cursor. As in Wine,
the header's raw-frame fields (width, height, bit count, planes) and unknown
flag bits are ignored, a `seq ` table without `AF_SEQUENCE` is ignored, and a
zero default rate is valid only when a `rate` table supplies every step. Named user
schemes have four slots and sixteen roles; Save As can replace a user slot.
The fourteen supplied variants preserve the old Standard/Large/Inverted
indices 0/1/2. The Extra Large viewport is 64 pixels; Large and the large
inverted/3D variants use 48. Arrow opaque extents are 13x19, 20x28 and
26x38 in Standard, Large and Extra Large; hotspots use the same source
coordinates scaled by viewport/32. Browse changes one role and validates the whole
file before publishing its path. Missing files at a later logon use the base
scheme. `desktop.cfg` remains in the active user's profile, with a 64 KiB
text ceiling to fit saved per-role paths and unrelated retained keys. Every
reader of the file uses that ceiling (`CFG_TEXT_MAX`, `AP_SETTINGS_MAX`,
`REG_FILE_MAX`, checked equal at compile time): the desktop's theme poll,
USER's appearance merge/read (which refuses oversized results, so an
unrelated Win32 appearance write preserves long pointer profiles), GDI's DPI
read, and the native and Win32 regional readers, which would otherwise fall
back to default regional settings for a profile above 32 KiB.

The desktop reloads pointer roles whenever its settings are reloaded, not
only when the scheme number changes, so a Browse or Use Default applies at
once; unchanged roles are not read again and do not repaint the pointer.
Applying a desktop theme (Display > Themes) selects its scheme and clears
browsed roles, as Windows 98 Desktop Themes replace every pointer; a cancelled
Display preview restores the roles. The Accessibility Options pointer choice
(G25) still applies to the supplied 32-pixel rasters (Standard and
Inverted); a scheme with its own images (Large, 3 and above, or a browsed
role) draws those images instead.

Presenter audit (source inspection of the active registered implementations):

| Path | Existing cursor interface/storage | 64px/imported/animated decision |
| --- | --- | --- |
| Software upload, VBE | shared desktop software overlay, 64x64 save-under | full ARGB raster, clipped alpha rendering |
| Savage | 32x32 legacy masks, 64x64 AND/XOR storage | software overlay; preserve existing 32px upload |
| S3 Trio/ViRGE, Rage128, Radeon, SiS, HiQV, Matrox, 3dfx | 32x32 legacy input padded into 64x64 hardware patterns | software overlay |
| RIVA128, NeoMagic, Mach64 | 32x32 legacy coverage and position/clip logic | software overlay |
| NV2D | 32x32 input; 32 or 64 storage depending on generation | software overlay |
| Intel i740/i810 | shared `video_cursor_bits`, 32x32 coverage padded into 1024 bytes | software overlay |
| VMware SVGA | 32x32 FIFO cursor definition | software overlay |
| Cirrus, Trident, UniChrome | no supported active hardware cursor path | software overlay |

`pointer_capable` refuses every decoded file/generated extended raster
before the legacy masks reach any driver. Existing hide-before-software
ownership and CPU-safe fence rules still govern fallback. No hardware
capability or kernel cursor ABI was enlarged speculatively. This is deliberately
conservative even where the silicon's storage is 64 pixels: the existing
32-bit mask interface cannot carry that raster. The existing Savage primary
source comparison is in `docs/validation/f2-99-cursors.md`; the X.Org GitLab
raw endpoint was unavailable during this session.

`DESK_V3_CURSOR_FILE=102` installs a bounded CUR/ANI blob plus requested
viewport from one validated tightly packed surface; the old bitmap message
is unchanged. 98-101 stay free for integration 12 (`DESK_V3_CONTRAST`,
`DESK_FOLDER_PATH`/`OPEN`, `DESK_DOS_POLICY`/`MODE`, `DESK_SET_WINDOW_FLAGS`).
USER keeps owned file bytes, deep-copies them with cursor copies, releases
them on DestroyCursor/process cleanup, and caches each window's
installation. `LoadCursorFromFileA/W` and `LoadImage(LR_LOADFROMFILE)` return
owned handles, as in Wine. Existing DrawIcon/GetIconInfo code uses a 32px
static preview; the desktop receives the full requested cursor and all ANI
frames.

Known limits: screen-inverting pixels of imported cursors (AND 1, XOR not
zero) keep the shared icon decoder's rule, an opaque colour as shown over
white, not an XOR with the scene; the supplied inverted schemes do XOR. Paint tool and
drag-feedback shapes are not scheme roles and keep the 32-pixel raster.

The directive also references [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
and [WS_EX_TOPMOST](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles).
Those sources were checked; the band/activation implementation belongs to
part B and is outside this worktree's scope.
