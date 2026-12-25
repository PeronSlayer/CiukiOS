# F5-08 presenter and delegated display interface

Research before implementation, 2026-10-19. The checked-in VGA presenter consumes
model DAC indexes, the framebuffer device accepts XRGB8888, and call 74 restricts
mode setting to the desktop. F5-04 supplies authenticated desktop channels but
no delegated presentation operation. These amendments retain that authority.

Primary sources inspected:

- Microsoft [DDPIXELFORMAT](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddpixelformat): explicit RGB masks and indexed formats.
- Microsoft [SetEntries](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawpalette-setentries): first entry/count updates to a palette object.
- Microsoft [SetGammaRamp](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawgammacontrol-setgammaramp) and [DDGAMMARAMP](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddgammaramp): three 256-entry WORD channel ramps.
- Microsoft [memory DCs](https://learn.microsoft.com/en-us/windows/win32/gdi/memory-device-contexts) and [Blt](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-blt): retained RAM surfaces and explicit transfers.
- [VESA VBE 3.0](https://www.cs.utexas.edu/~dahlin/Classes/UGOS/reading/vbe3.pdf), functions 01h–03h: use the confirmed pitch, masks and linear framebuffer; existing mediated mode transactions remain responsible for validation and rollback.
- [X.Org Savage driver](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c) and [Linux savagefb](https://raw.githubusercontent.com/torvalds/linux/master/drivers/video/fbdev/savage/savagefb_driver.c): existing chip-specific programming stays in the qualified providers. This amendment introduces no register programming.
- [Intel SDM Vol. 3A](https://cdrdv2-public.intel.com/825758/253668-sdm-vol-3a.pdf), memory types and write-buffer ordering, and [Linux MTRR documentation](https://docs.kernel.org/arch/x86/mtrr.html): reuse framebuffer serialization and write draining, including on revocation; never add a user framebuffer alias.

Decisions: convert RGB565, XRGB1555, INDEX8 and XRGB8888 into native RGB
masks with a per-channel gamma LUT. Expand 5/6-bit source values by bit
replication; truncate gamma WORDs to their high byte, then to target precision.
Palette values are 0x00RRGGBB. Scale by 1, 2 or 3, centre, and keep borders
black even with a gamma ramp whose zero entry is nonzero. Timer pacing follows
the Win32 contract's 60 Hz monotonic policy. Hardware retrace is unavailable.

## Handoff to f5-09 (shared interface; desktop wire remains f5-09-owned)

`ciuki/present.h` is the shared surface description: five u32 fields
width,height,pitch,size,format. Formats 1..4 are XRGB8888, RGB565, XRGB1555,
INDEX8; pitches are positive and can have padding. Only the last active row
must fit size. Colours/palettes are little-endian 0x00RRGGBB; X bits are
ignored. Gamma is three arrays of 256 u16 values (red,green,blue).

The compositor can reuse `cvp_surface_row` for its translated/scissored bands
and `cvp_surface_blit` for centred full surfaces with half-open destination
clipping. Source rectangles remain in logical source pixels; multiply damage
coordinates by the selected integer scale before clipping in physical space.
The client retains the backing until synchronous consumption completes. Pins
prevent unmapping; clients must not modify backing while it is consumed.
Palette/gamma replacement, resize, format changes and activation require full
surface damage; ordinary paints carry only changed rectangles. Windowed gamma
is per surface and never changes the desktop framebuffer's global state.
Window generations and wire opcodes belong to f5-09; these formats do not
change existing native surface creation or v1/v2 protocols.

`ciuki/present_abi.h` freezes the additive call-101 copied record operation
`W32_DISPLAY=0x201` (80 bytes). This is separate from desktop wire opcodes.
The supervisor-authorized, registered desktop must have accepted the client's
F5-04 service endpoint; both endpoint descriptors must still match. It alone
can GRANT/REVOKE, with the client's PID and, on revoke, exact token/generation.
GRANT supplies source layout, listed hardware mode and scale 0..3. Scale 0
chooses the largest fitting scale <=3. `ciuki_present_choose_mode` implements
the contract's exact mode / integer multiple / smallest enclosing preference.
The desktop uses this helper, stops compositing, invokes GRANT, and transmits
the returned token, framebuffer generation and scale to its client. A holder
submits FRAME, PALETTE or GAMMA through the same record operation. All except
GRANT zero the unused layout/mode/scale fields. PALETTE uses first/count; the
other operations zero them. Records return result=1 or positive native errno
in error; the Win32 DLL translates revoked EACCES/EIO into SURFACELOST.

The kernel hides the old hardware cursor on grant. The desktop must reset its
accelerator/cursor cache and fully repaint on return, including a lease that
used the same native mode and framebuffer generation.

The desktop must synchronously REVOKE for its contract hotkeys, system modal
UI and normal cooperative mode; then notify activation/surface loss and paint
its restored mode. DOS native takeover and desktop call 74 also revoke in the
kernel. Process teardown and a 10 ms display-worker poll recover stopped
holders. No framebuffer mapping, display descriptor or mode authority is
handed to a game. The existing native and VBE providers are unchanged.

## Lease state machine and ordering

`idle -> transfer -> active(pid, token, framebuffer generation, layout, scale)`.
A failed mode set uses existing confirmed rollback. A failure after a successful
switch restores the saved desktop mode before returning. The desktop grant is
suspended before the mode transaction, after proving there is no in-flight
desktop submission. It stays suspended across confirmation, the final
live-process/endpoint check and publication; failure resumes it after rollback.

`active -> transfer (invalid) -> idle` on revocation. The lease lock serializes
final validation and each native band write (at most 32 KiB of whole native
rows since fx-swpresent; before it, a 256-pixel tile) with revocation. Native
writes also hold the framebuffer presenter mutex, validate registry/generation,
synchronize acceleration and drain WC writes before returning. Revocation
keeps the desktop grant suspended until restoration completes, then resumes
it. Revocation waits for any such write; no old-holder write can begin after the invalidation. User
pinning, reading, pacing and yields run outside the lease lock and revalidate
before a write. The last old frame must unwind before a new lease is granted.
Palette/gamma updates are refused while a frame is in progress, so a frame
cannot contain mixed LUT generations. Full FRAME submissions include borders.

fx-swpresent (2026-11-02): a copy frame reads each contiguous source run with
one `ua_read`, converts it in one table-driven pass (`cvp_surface_convert`,
byte-identical to `cvp_surface_row`; an XRGB8888 source on an x8r8g8b8 scanout
with identity gamma is only cleared of X) and writes each band with one
presenter hold through `swdib_write` (`rep movsd` rows). A FRAME may name one
damaged source rectangle (`first`/`count`, `present_abi.h`); the first frame of
a lease and the frame after PALETTE or GAMMA stay whole, and only the damaged
rows are pinned. The `[display] present at=first|periodic|revoke` record gives
per-frame `us`, `bytes`, `bands` and `reads` and the lease's `avg_us`/`max_us`
([fx-swpresent](../validation/fx-swpresent.md)).

No mutex crosses firmware. The transfer flag excludes concurrent transactions
while mode switching is asleep. Desktop death is recovered while its grant is
still attached during process cleanup. Restoration failure is reported and the
existing display code keeps unconfirmed framebuffer mappings unavailable.
A delegated mode also retains a 10 s first-frame deadline, revoked by the
display worker if no complete valid frame succeeds. The 10 s desktop frame
watchdog remains the last resort after return; a new lease does not satisfy a pending desktop repaint. Desktop authority is still
required by every mode transaction.

Frames are admitted one at a time and paced against absolute 60 Hz monotonic
slots. The implementation rounds deadlines up to the millisecond PIT clock;
missed slots are skipped. This is neither detected refresh nor vsync. Costs
measured on the host are RAM conversion timings, not T23 framebuffer evidence.

## Host evidence

The implementation report is written to `build/codex/f5-08-report.md`. The
host test entry point is `tests/host/test_presenter_display.py` (also included
in `host_kernel_tests.sh`). Its independent per-pixel oracle pins 24 FNV-1a
32-bit digests over padded targets; full byte comparisons and allocation
canaries accompany those digests. The real lease implementation is exercised
at pin/read/copy/pacing/death boundaries and with a pthread revoker blocked
behind an in-progress native write. Driver tests cover stale generations,
quarantine, extent rejection, accelerator synchronization and write draining;
display-service tests cover queued DOS takeover and the restored-frame wait.
Host evidence remains separate from the pending T23 tests above.

## F5-09B continuation: atomic desktop transaction (2026-10-19)

The lead amendment selects GRANT as the single mode transaction: it executes
under the desktop's call-74 authority, suspends composition, hides the cursor,
confirms VBE state and rolls back before returning an error. The desktop must
not issue a separate call 74 first. The existing kernel transaction and
`ciuki_present_choose_mode` are reused without changing presenter authority.
The v3 lease event adds the returned token/framebuffer generation, retained
source layout, scale and native mode; v1/v2.1 records are unchanged.

Primary sources reviewed for this continuation: Microsoft
[SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
and [RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
require exclusive ownership and restoration of the original display. This
is implemented by the existing f5-08 transaction, not by giving clients a
display descriptor. Microsoft
[ExpandEnvironmentStringsA](https://learn.microsoft.com/en-us/windows/win32/api/processenv/nf-processenv-expandenvironmentstringsa)
specifies case-insensitive, single-pass percent-variable expansion with
unknown variables preserved; uninstall REG_EXPAND_SZ uses these semantics
with bounded output before the existing command-line parser.
[QEMU fw_cfg](https://www.qemu.org/docs/master/specs/fw_cfg.html) supplies
the explicit probe selector; only the kernel controller emits evidence,
never fixture stdout. Host replay remains host evidence.

The actual copied-record transport is the public `CIUKI_SYS_W32 = 96`;
older call-101 prose above does not renumber that frozen enum.

A follow-up comparison with [Wine 10.0 environment expansion](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/env.c) confirms that unknown percent-delimited spans are copied and consumed as a whole. The adapter retains empty pairs and unmatched percent signs, handles adjacent references, and never rescans substituted values.

## DOS full-screen present wait (fx-acc-round4 Amendment 1)

The shared display transaction waits for a desktop present already in flight
using `deadline_after_ms(250)` and `deadline_passed()`. Scheduler wake-ups do
not measure elapsed milliseconds: Microsoft's
[Sleep documentation](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep)
explains that expiry only makes a thread ready and scheduling can occur later.
The 250 ms deadline is CiukiOS policy from the directive, not a Windows timing
guarantee. Switching, active full-screen ownership, a delegated presenter and
an unreclaimed pending frame retain their refusal conditions. The host display
fixture covers a 300 ms oversleep, irregular 3/17/90/4/136 ms wake-ups and a
present that completes within the deadline.

## Lease pointer (fx-gamecursor, 2026-11-20)

Lead decision of 2026-11-20 (directive `fx-gamecursor`): over an exclusive
DirectDraw or other full-screen lease the system pointer behaves as on
Windows 98. Before this amendment the desktop dropped its pointer, the
kernel hid the hardware cursor at the grant and every desktop display request
answered EBUSY, so no pointer could appear over a leased screen
([fx-gamemenus §4](../validation/fx-gamemenus.md)).

Primary sources:

- Microsoft [ShowCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showcursor):
  "The cursor is displayed only if the display count is greater than or equal
  to 0"; the initial count is 0 with a mouse. [About Cursors](https://learn.microsoft.com/en-us/windows/win32/menurc/about-cursors):
  the counter is per thread.
- Microsoft [SetCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursor):
  NULL removes the cursor; the cursor is a shared resource.
  [ClipCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor),
  [CURSORINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-cursorinfo).
- Microsoft [IDirectInputDevice8::SetCooperativeLevel](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417921(v=vs.85)):
  "If the system mouse is acquired in exclusive mode, the pointer is removed
  from the screen until the device is unacquired."
- Wine 10.0 `dlls/dinput/mouse.c`: `mouse_acquire` calls `ShowCursor(FALSE)`
  for `DISCL_EXCLUSIVE`, `mouse_unacquire` `ShowCursor(TRUE)`;
  `dlls/win32u/cursoricon.c` `NtUserShowCursor`/`NtUserSetCursor` and
  `server/queue.c` `set_cursor`: `new_cursor = cursor_count < 0 ? 0 : cursor`.
- Wine 10.0 `dlls/ddraw/ddraw.c` `ddraw_set_cooperative_level`: exclusive mode
  only clips the cursor (`ClipCursor`); DirectDraw never hides it. Microsoft's
  [clipper and system cursor](https://learn.microsoft.com/en-us/previous-versions/aa454310(v=msdn.10))
  page: page-flipping exclusive programs draw their own pointer.
- Windows 95 DDK "Cursor Support" (display minidrivers without a hardware
  cursor use the DIB engine's software cursor) and the Windows 3.1 DDK
  MoveCursor/cursor exclusion pages (save-under and exclusion of a software
  cursor), cited in `drivers/pointer_track.c`.

**Rule.** While a present lease is active the leased program's pointer is
shown on the leased screen when its effective display count is >= 0 and no
exclusive DirectInput mouse holds it, with the shape of its newest SetCursor
(a system shape or its own cursor image) at the desktop's pointer position,
confined to the leased screen and to its ClipCursor rectangle. A program that
hides it (ShowCursor below 0, SetCursor(NULL), exclusive DirectInput) gets no
second pointer.

**Authorization (the only change to the suspended grant).** While the lease
suspends the desktop's display grant, `proc/grants.c` (`grant_lease_cursor`)
admits `CIUKI_ACCEL_CURSOR_SET`, `CIUKI_ACCEL_CURSOR_MOVE` and
`CIUKI_ACCEL_CURSOR_SHOW` on the desktop's own session display grant when
`display_present_cursor_admit(pid, generation)` holds: the caller is the
desktop that granted the active lease (not in transfer) and the request names
the lease's framebuffer generation. Every other display request (query, fill,
copy, write, flip, batch, present, palette, display info) stays EBUSY, as do a
trusted grant, a concealed console or another active session (`grant_domain`),
a suspension without a lease (DOS full screen, a lease transaction) and any
other generation. fbdev still checks the generation under the presenter lock.

Security argument: the three requests carry a 32x32 two-colour shape and a
position; none reads or writes the leased pixels, the palette or the mode.
They are accepted only from the process that already composes the holder's
windows and can revoke the lease at any moment, only for the generation of
that lease, so they cannot reach another session's or the trusted desktop's
screen. The cursor covers at most 32x32 pixels, as the Windows pointer does.
The revoke invalidates the tuple before it changes the mode, then disarms the
motion-time tracker and hides the cursor (`display_present.c revoke`), so a
lease pointer never survives on the desktop's or the trusted console's screen
(a same-mode return keeps the cursor registers otherwise).

**Desktop.** `apps/desktop/compositor.c desk_lease_pointer_tick` runs every
frame turn: the source is the holder's client with the newest
`DESK_SET_CURSOR` (USER publishes shape, cursor id and effective count;
`sdk/win32/user32/icons.c`), or the lease window's Win32 client (arrow, count
0) before any. A native holder (gfxdemo, a libdeskui client) keeps today's
behaviour (no pointer) until it sets a pointer during its lease; a DOS full
screen is not a present lease. The shape is the system raster with the
pointer scheme options, or the program's image reduced to two colours
(alpha >= 128 opaque, luminance >= 128 white). The position is the lease
window's client position mapped to the centred, scaled surface. When that map
is the identity, the motion-time tracker (`INPUT_POINTER_TRACK`) is armed on
the lease generation with the leased screen and the holder's ClipCursor as
clip; while `INPUT_LEASE_ROUTE` carries the mouse, `proc/lease_input.c` moves
the tracker to the route's position (`pointer_track_route`).

**USER.** The display count is per thread. An exclusive DirectInput mouse
(`CiukiUserInputPointer` flag 2, `DESK_V3_HIDDEN`) counts as Wine's
`ShowCursor(FALSE)`/`ShowCursor(TRUE)` pair for the exclusive window's thread
(`u32_cursor_count`), without a stored decrement that a lost acquisition could
leave unpaired: ShowCursor's result, `GetCursorInfo` and the published count
are Wine's.

**Not covered (superseded by fx-gamecursor2, next section).** A leased
mode without a hardware cursor (VESA, a driver without cursor registers, the
software-cursor graphics policy) answered -EOPNOTSUPP: that lease had no
pointer. Colour and animated program cursors were shown as their two-colour
reduction (the first animation frame); scaled leases moved the pointer once
per desktop turn.

**T23 evidence.** One bounded record per lease, written when it ends:
`[desktop] lease-pointer pid= generation= cursor=hw|none|unused shows= hides=
shapes= moves= tracked= count= hidden= errors= refused= last_error=`
(`cursor=none`: no hardware cursor in that mode; `unused`: the program never
showed it). The kernel's `[pointer] track` record counts the motion-time
moves. Host evidence: `tests/host/grant_lease_cursor_test.c`,
`tests/host/pointer_track_route_test.c`, the admit checks in
`tests/host/display_present_modes_test.c`, the route checks in
`tests/host/lease_input_test.c`, `tests/host/desktop/lease_pointer_test.c` and
the DirectInput block of `tests/host/win32/user32/w32r4_test.inc`.

## Lease pointer completion (fx-gamecursor2, 2026-11-20)

Directive `fx-gamecursor2` completes the lease pointer above: every leased
mode shows it, colour and animated cursors keep their colours and frames,
and it follows every mouse movement on scaled leases and while the mouse is
routed to the game.

Primary sources (in addition to the section above):

- Windows 95 DDK, display minidrivers, [Cursor Support](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2807.HTM)
  (unofficial MSDN mirror): "Minidrivers for display adapters that do not
  support a hardware cursor can use the DIB engine cursor functions to set,
  move, and manage a software cursor"; "The DIB Engine's software cursor
  supports color cursors"; a driver that does not set C1_COLORCURSOR "will
  never be passed a color cursor"; "Most minidrivers should just let the DIB
  Engine's software cursor code handle the drawing of the color cursor"; "A
  driver has to dynamically 'turn off' its hardware cursor and 'turn on' the
  DIB Engine's software cursor".
- Windows 95 DDK [DIB_BeginAccess](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S287E.HTM)
  (CURSOREXCLUDE: "Exclude the cursor (if a software cursor) from the given
  rectangle"), [DIB_EndAccess](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S287F.HTM),
  [DIB_CheckCursorExt](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S287A.HTM)
  ("the driver has removed the cursor before doing a blt or some other
  drawing operation").
- Windows 3.1 DDK [MoveCursor](https://dos-help.soulsphere.org/ddag31qh.hlp/MoveCursor.html)
  (community conversion of ddag31qh.hlp): "screen bits under the current
  cursor position are restored and the bits under the new position are
  saved"; called at mouse-interrupt time.
- Microsoft KB 123334 (Windows 95/98/ME, [archived copy](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/123/334.HTM)):
  animated cursors need a display driver at 8 bpp or higher that supports
  colour cursors. The ANI format: RIFF `ACON` with `anih`, `rate` and
  `seq ` chunks, rates in jiffies of 1/60 s (the desktop's existing
  `apps/libdeskui/cursorx.h`).
- xf86-video-savage 2.3.9 `src/savage_cursor.c` (the code `drivers/video/s3savage`
  ports): `HARDWARE_CURSOR_TRUECOLOR_AT_8BPP` on every chip but the Savage4
  ("With streams engine the Cursor seems to be ALWAYS TrueColor except at
  least the Savage4"), and `SavageSetCursorColors` writes the foreground and
  background as three bytes each to the CR4A/CR4B colour stack ("With the
  streams engine on HW Cursor seems to be 24bpp ALWAYS"). VGADOC `S3.TXT`
  (CR4A/CR4B: the stacked cursor colours). GetSystemMetrics SM_CXCURSOR /
  SM_CYCURSOR: the nominal cursor size (32 on Windows 98 displays).

**1. Software pointer (modes without a usable hardware cursor).** While a
present lease is active, fbdev (`drivers/fbdev.c`, section fx-gamecursor2,
pixels in `drivers/lease_cursor_core.h`) answers the desktop's CURSOR_SET/
MOVE/SHOW with a software pointer when the leased mode has no hardware cursor
(no accelerator, an accelerator without capability bit 1, or the
software-cursor graphics policy). It is the DIB engine's model:

- *Save-under, draw, restore.* Per page (row 0 and the flip's second page)
  it keeps the pixels under the pointer (at most 32x32, native bytes), draws
  the shape over them and puts them back exactly.
- *Exclusion.* Every write of the program's picture passes fbdev: the CPU
  band writers (`fbdev_present_native_rows`/`_spans`, `fbdev_flip_rows`) and
  the engine band writer (`flip_rows`' `write_rect`) first restore the
  pointer's pixels where the band overlaps it; the shown page gets the
  pointer again right after the band. The 3D scanout paths
  (`render3d_scanout`, a Mesa `CIUKI_DRM_PRESENT(_PLANE)` swap) are
  bracketed by `fbdev_lease_cursor_exclude`/`_include`
  (`core/display_present.c`): the pointer leaves row 0 before the engine
  writes and returns after (a busy presenter forgets the save-under instead
  of keeping one the engine may overwrite).
- *Flips.* `fbdev_flip_show` draws the pointer on the page it is about to
  show, before the display start moves, and again after (a move during the
  flip); a hidden page keeps an old pointer only with its save-under, and
  that page's own frame writes and the next flip remove it before it is
  shown. A new second page carries none; a flip that stops shows row 0 with
  the pointer. The engine's second page is reached through the uncached
  window the capture already uses (`capture_page`).
- *Reads.* `fbdev_capture_rows` (the desktop's CAPTURE, the SSH
  screenshot) returns the saved pixels, never the pointer, as the DIB engine
  excludes it for screen reads too.
- *Indexed leases.* On an 8-bpp palettised lease the pixels are the
  program's indices: the pointer's colours are the nearest entries of the
  program's palette (`W32_DISPLAY_PALETTE` passes it to fbdev; the pointer
  is redrawn after each SetEntries). A software pointer cannot show a colour
  the DAC does not hold.
- *Lifetime.* `display_present.c` begins the state with the lease's
  framebuffer generation once the leased mode is set and ends it in the
  revoke (the pointer's pixels go back first). Outside a lease nothing
  changes: the desktop draws its own software pointer, and CURSOR requests
  without a hardware cursor still answer -EOPNOTSUPP there.
- *Motion.* `fbdev_cursor_track` (the motion-time mover) moves the
  software pointer like the hardware one.

The authorization is the section above, unchanged: only the requests that
carry a shape and a position, from the granting desktop, on the lease's
generation; the software pointer touches only the at most 32x32 pixels it
covers and gives them back unchanged, so the program's frames are never
altered (host test: hiding the pointer after any sequence of frames, moves
and flips leaves exactly the program's frame on every page).

**2. Colour and animated cursors.** New request `CIUKI_ACCEL_CURSOR_ARGB`
(20, the next after `CIUKI_ACCEL_WAIT_MARKER` 19): a straight-alpha ARGB
shape of at most 32x32 at a top-left position, shown at once with
`CIUKI_CURSOR_ARGB_SHOW`. `proc/grants.c` admits it with exactly the rules
of CURSOR_SET/MOVE/SHOW (cursor-only, the lease's desktop, its generation,
never trusted, concealed or lease-less), validates the record and copies the
rows into one kernel page outside every display lock. No display driver
offers a colour hardware cursor (`accel_ops.cursor_limits` is unset
everywhere), so fbdev always draws it with the software pointer; a hardware
cursor that was shown is hidden first, and the next two-colour CURSOR_SET
hands the pointer back to it (the Windows 95 DDK "turn off" / "turn on").
The desktop (`compositor.c` `lease_pointer_shape`) sends a program cursor
image that the two-colour cursor shows exactly (opaque black/white,
transparent, the translucent black shadow) as CURSOR_SET, and any other
(a colour `.cur`, a colour bitmap from CreateIconIndirect, a colour `.ani`
frame) as CURSOR_ARGB; images larger than 32 are sampled to 32, images with
inverting pixels and a kernel that refuses the request (an older kernel)
keep the two-colour reduction. Animated images run on the lease's own clock
(`cursorx_frame`, the desktop's own animation arithmetic): each new frame
is sent, and the desktop's main loop wakes for the next one
(`desk_lease_pointer_turn`, `lease_pointer.next_ns`) without composing
frames.

*8-bit Savage leases.* `accel_cursor` now carries the exact colours
(`foreground_rgb`, `background_rgb`, `exact_rgb`); the Savage owner writes
them to the CR4A/CR4B colour stack on every chip with
`HARDWARE_CURSOR_TRUECOLOR_AT_8BPP` (all but the Savage4), independently of
the DAC palette, and on a Savage4 at 8 bpp the palette index the X server
would pass (fbdev packs the nearest entry of the program's palette). Before,
the packed pixel was re-expanded: on an indexed lease that turned the
palette index into a 3:3:2 colour. **Limit:** the Savage 2D owner, which
provides the hardware cursor, starts only at 16 and 32 bpp
(`owner.c` `mode_supported`); on the T23 an 8-bit lease (Worms
Armageddon's 640x480x8) therefore has no hardware cursor and shows the
software pointer with the nearest palette colours. A cursor-only Savage
owner at 8 bpp is a separate driver item (report, decision 1).

**3. Scaled leases and the routed mouse.** `struct ciuki_pointer_track`
grows to 92 bytes (`CIUKI_POINTER_TRACK_V1_SIZE` 60 still accepted) with
flag `CIUKI_POINTER_TRACK_MAP`: the position, clip and absolute (tablet)
scaling stay in the desktop's coordinate space (`space_width` x
`space_height`), and the pointer's screen point is
`map_x + ((x - origin_x) / divisor) * scale` (C integer division, exactly
`compositor.c` `lease_pointer_map`), minus the hotspot
(`pointer_track_core.h` `ptrack_top_left`). The desktop arms the tracker
with the map on every lease with a shown pointer (identity map included),
also for a relative (non-exclusive DirectInput) reader and for tablets
scaled to a desktop larger than the leased mode, so every motion moves the
pointer at motion time, not once per desktop turn. While
`INPUT_LEASE_ROUTE` carries the mouse, `proc/lease_input.c` already moves the
tracker to the route's position (desktop coordinates); `pointer_track_route`
now also applies the published clip.

**T23 evidence (fx-gamecursor2).**

- `[display] lease-cursor token= software= shapes= colour= shows= hides=
  moves= tracked= draws= restores= excludes= errors= last_error=` (kernel,
  one per lease that set a shape, at the revoke): `software=1` means the
  kernel drew the pointer; `draws`/`restores`/`excludes` count save-under
  work; `errors` must be 0.
- `[desktop] lease-pointer ... cursor=shown|none|unused ... colour= frames=
  ... tracked=` (one per lease, at most 240 characters): `cursor=shown`
  replaces `cursor=hw` (the kernel showed it: hardware or software; the
  kernel record says which); `colour` counts colour shapes, `frames`
  animation frames; `tracked=1` on scaled leases too.
- `[pointer] track moves= refused=` as before: moves keep growing during a
  scaled lease and during a routed one.

Host evidence: `tests/host/lease_cursor_core_test.c`; the fx-gamecursor2
scenarios in `tests/host/display_present_frames_test.c` (software pointer
over direct, damaged, whole and scaled frames, moves, edges, tracker,
capture, colour, revoke; indexed lease; page flips through the engine page
window and the VBE alias); `tests/host/grant_lease_cursor_test.c`
(CURSOR_ARGB admission and copy); `tests/host/pointer_track_route_test.c`
(map); `tests/host/savage2d_test.c` (CR4A/CR4B colours);
`tests/host/desktop/lease_pointer_test.c` (map, software pointer, colour,
animation, fallback); `tests/host/security/logon_service_test.c` (the
60-byte record through the input grant).

## Lease pointer follows the mouse (fx-hlcursor, 2026-11-23)

Directive `fx-hlcursor` (owner 2026-11-23 14:54, upd12p): no pointer in
Half-Life's main menu. The menu of this Half-Life (hl.exe, PE timestamp
1998-11) is the launcher's own `HalfLifeLauncher` window, a 640x480x16
GDI/DirectDraw lease presented by Savage engine page flips; the engine
(hw.dll) never ran in upd12p (no CD in the drive), and the short lease the
directive names as the engine's (token 40126) is the End Task/CD dialog of
the self-test's quit phase.

Trial evidence (upd12p boot 65 and every earlier T23 log): no lease record
ever has a moving pointer (`[desktop] lease-pointer ... moves=0`,
`[display] lease-cursor ... moves<=1 tracked=0`), and no T23 log has a
`[pointer] track` record although the mouse was used (drags and menus in the
same boot). The desktop sent no `CURSOR_MOVE` while its own published tracker
record said armed (kept even after a refusal), relying on the kernel's
motion-time mover alone: the leased pointer stayed where the lease began,
at the leased screen's edge when the desktop pointer was outside 640x480.
In lease 34618 the first two-colour shape was drawn in software (the Savage
owner restarts after the lease's mode set) and the twelve later ones went to
the hardware cursor, which the record did not count; a lease the hardware
cursor showed alone left no record. Quake III's 3D leases: every pointer
request and every post-swap redraw was refused busy by the Mesa client's
parked claim (`errors=2183..9771 draws=0`, desktop `refused=214..238`).

Sources: Windows 3.1 DDK [MoveCursor](https://dos-help.soulsphere.org/ddag31qh.hlp/MoveCursor.html)
("called at mouse-interrupt time, outside of the main thread of Windows
processing"); Windows 95 DDK [Cursor Support](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2807.HTM);
xf86-video-savage 2.3.9 `src/savage_cursor.c` (`third_party/`):
`SavageSetCursorPosition` writes CR46-CR49/CR4E/CR4F, `SavageLoadCursorImage`
the reserved CursorKByte area, `SavageShowCursor` CR45 (no engine state);
its disabled `SavageUseHWCursor` notes that the position cannot be rescaled
on stretched LCD panels ("AGD: HW cursor seems to work fine even with
expansion").

Decisions:

1. **Desktop (USER).** `desk_lease_pointer_tick` publishes the tracker
   state (position, hotspot, clip, map) before any positioned request and
   sends `CURSOR_MOVE` whenever the position it shows changes, whatever the
   tracker reports. fbdev still substitutes an armed tracker's position,
   which is then this turn's or a newer motion's. A working mover makes the
   request redundant, never wrong.
2. **Kernel, parked 3D claim.** During a lease, the desktop's cursor
   requests and the tracker's moves are admitted while a 3D client's claim
   is parked (`lsc_parked_claim`): the hardware cursor by register writes
   under the presenter (no drawing claim); the software pointer keeps the
   new state and writes pixels only under the drawing claim or a parked
   claim that proved its queued commands no longer write the scanout
   (`present_begin_cpu`), never synchronising the client's engine (the CPU
   band writers that borrow the claim did before). A change that cannot be
   drawn yet is drawn at the next frame, flip, include or request
   (`deferred`); a page already current needs no claim (no false errors).
3. **Evidence.** `[display] lease-cursor` is written for every lease with
   pointer activity, followed by `[display] lease-cursor-hw token= hw_shapes=
   hw_shows= hw_hides= hw_moves= hw_tracked= parked= busy= deferred=
   final=none|sw|hw ptrack=P/M/V/R/D promoted= same=` (the hardware cursor's
   share, the pointer showing it at the end, and the motion-time tracker's
   publications/motions/moves/refused/disarms since boot), then
   `[display] lease-cursor-kept token= routed= queued=Q/R busy= lost= stale=`
   (fx-hlmenu4 round 4, its own line so that neither exceeds klog's 256
   bytes): the publications that took the lease route's position, the
   requests kept during the accelerator's start and their replays, and the
   replays refused busy (kept, applied when the drawing claim parks or ends),
   refused otherwise (counted in `errors=`, retried at most three times) and
   the desktop requests answered `-ESTALE` so that it sent its pointer again.

Open (report decision): whether the Savage hardware cursor is visible over
a 640x480 lease on the T23 panel is unproven by any trial; the next trial's
`final=hw` leases answer it. With Graphics acceleration below Full
(`policy_software_cursor`) the lease uses the software pointer throughout.
Why the motion-time mover never moves on the T23 stays open; `ptrack=` in
the record says at which stage it stops.

Host evidence: `tests/host/desktop/lease_pointer_test.c` (dead tracker:
the pointer follows every motion; fails on the code before),
`tests/host/display_present_frames_test.c` `lease_cursor_parked_3d`
(hardware share and final pointer, hardware-only record, both pointers
through a parked 3D claim, pixels only once the scanout is idle, no engine
synchronisation, no errors with nothing to draw).

Merged with fx-glqual (2026-11-23, `docs/validation/fx-glqual.md` decision 5
round 2), which fixed the same parked-claim refusal for Mesa leases: the
admission and pixel rules above stay as they are; a software change the shown
page cannot show yet is owed (`lsc_owe`) and also settled when the 3D owner
parks with its scanout proof or releases the claim (`lsc_settle` in
`fbdev_render3d_park`/`fbdev_render3d_leave`), so a GL game that stops
presenting still shows the pointer where the mouse left it. `deferred` counts
each wait once, and `[display] lease-cursor-owed token= deferred= paid=`
follows the two records when the lease had a wait (`paid`: waits a later
draw settled).

## Reading the routed cursor (fx-cursorshm)

Microsoft documents [GetCursorPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcursorpos)
in screen coordinates. [SetCursorPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursorpos)
and mouse movement both respect [ClipCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor).
A null rectangle releases confinement. [GetPhysicalCursorPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getphysicalcursorpos)
describes physical coordinates. The leased display has one logical screen
and no per-monitor DPI transform. The Windows 98 Resource Kit, chapter 28,
“User” (`wrkc28_8.htm`), describes input arriving asynchronously through
the raw input thread. A queued message can predate the current position.

Wine 10.0 [get_cursor_pos and NtUserSetCursorPos](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/input.c#L669-L720)
read the desktop cursor under [get_shared_desktop's sequence lock](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/winstation.c#L198-L231)
and send a synchronous server request for a warp. The [writer](https://github.com/wine-mirror/wine/blob/wine-10.0/server/file.h#L201-L215)
marks an update odd and completes it even. The [server](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c#L527-L601)
queues motion and confines the existing position when the clip changes.
Wine can ask its host driver for a refresh after 100 ms. CiukiOS owns
the routed input directly and can publish each change at its source.

The existing `CIUKI_INPUT_LEASE_CURSOR_FD` read and warp both enter the
kernel. Keep the warp there, including its window check, motion merge and
raw delta preservation. Even a recentre at the current position can change
the pending messages. Publish the resulting client x/y, route window and
armed state in the holder's read-only queue page with interrupts disabled.
Use the same publication on arm, renewal, relative motion, disarm and
holder replacement. Resolve the current status frame by process slot and
PID on each write. The deferred queue wake cannot provide this ordering.
Apply a changed clip on the active lease before the desktop acknowledges
the pointer request, including a clamp without an intervening mouse event.
The desktop supplies the intersection with the screen. The kernel checks
that the clip fits and the screen-to-client subtraction fits in 32 bits
before publishing. Route admission and publication share IRQ exclusion
so secure attention cannot revoke the route between those operations.

The version 1 queue prefix stays frozen. `CIUKI_W32_QUEUE_CURSOR` starts
at offset `0x820` in the page at `0x7ffe1000`. The next free offset is
`0x834`, before paint clocks at `0x900`. The next queue flag is `0x10`
and the next input pseudo-descriptor is `-5`. Neither is consumed.
Sequence zero identifies a kernel without the record. USER32 retries up
to 64 times until two even sequence reads agree, then uses the descriptor
read; with a snapshot it adds the route window's surface
origin. An inactive record selects the desktop position even if USER still
holds a display lease. A missing record retains the old descriptor read.
Outside a display lease USER continues to use the desktop path. The
kernel's cursor `gets` counter measures only descriptor reads. On images
with this record, `gets`, `get_max_dx` and `get_max_dy` stay 0 and say
nothing about how often the program reads the cursor; recentring drift is
read from `msg_max_dx`/`msg_max_dy`.

Host coverage in `test_lease_input` checks publication before the worker
runs, scaling, clipping, wrap, handoff and revoke. The desktop v3 fixture
checks the ordering of clip changes. The USER32 fixture races the kernel
writer against 20,000 reads across two window origins and exercises the
legacy and desktop paths. `test_hlfps` counts the two reads and two warps
per frame separately.
