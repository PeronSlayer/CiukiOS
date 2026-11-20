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

**Not covered.** A leased mode without a hardware cursor (VESA, a driver
without cursor registers, the software-cursor graphics policy) answers
-EOPNOTSUPP: that lease has no pointer. A kernel software overlay in the
FRAME path (save-under, exclusion while a frame is written, redraw after page
flips and GPU blits) is a separate item. Colour and animated program cursors
are shown as their two-colour reduction (the first animation frame).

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
